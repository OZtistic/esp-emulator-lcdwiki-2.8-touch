#include "FirmwareDialog.hpp"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace {

QString compactPath(const QString& path) {
    return path.isEmpty() ? QStringLiteral("-") : path;
}

} // namespace

FirmwareDialog::FirmwareDialog(FirmwareLibrary& library, bool canSwap, bool isAttached,
                               QWidget* parent)
    : QDialog(parent), m_library(library), m_canSwap(canSwap), m_isAttached(isAttached) {
    setObjectName(QStringLiteral("FirmwareDialog"));
    setWindowTitle(tr("Firmware"));
    resize(680, 580);

    QVBoxLayout* root = new QVBoxLayout(this);
    QLabel* intro = new QLabel(
        tr("Load a firmware .bin file, select the active firmware, or swap the running "
           "emulator to another firmware. The matching .elf file is optional."),
        this);
    intro->setWordWrap(true);
    root->addWidget(intro);

    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("FirmwareList"));
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setMinimumHeight(170);
    m_list->setToolTip(tr("Saved firmware entries. Select one to see its paths and status."));
    root->addWidget(m_list, 1);

    QHBoxLayout* fileButtons = new QHBoxLayout();
    fileButtons->setSpacing(6);
    const auto makeButton = [this](const QString& text, const QString& name,
                                   const QString& tip) {
        QPushButton* button = new QPushButton(text, this);
        button->setObjectName(name);
        button->setAutoDefault(false);
        button->setToolTip(tip);
        return button;
    };
    QPushButton* loadButton = makeButton(
        tr("Load .bin..."), QStringLiteral("FirmwareLoadBinButton"),
        tr("Choose a merged firmware .bin file and add it to the list."));
    m_chooseElfButton = makeButton(tr("Choose ELF..."), QStringLiteral("FirmwareChooseElfButton"),
                                   tr("Choose the matching ELF file for the selected custom entry."));
    m_clearElfButton = makeButton(tr("Clear ELF"), QStringLiteral("FirmwareClearElfButton"),
                                  tr("Run the selected custom entry without an ELF file."));
    m_removeButton = makeButton(tr("Remove"), QStringLiteral("FirmwareRemoveButton"),
                                tr("Remove the selected custom firmware entry."));
    fileButtons->addWidget(loadButton);
    fileButtons->addWidget(m_chooseElfButton);
    fileButtons->addWidget(m_clearElfButton);
    fileButtons->addWidget(m_removeButton);
    fileButtons->addStretch(1);
    root->addLayout(fileButtons);

    QGroupBox* detailsBox = new QGroupBox(tr("Selected firmware"), this);
    QVBoxLayout* detailsLayout = new QVBoxLayout(detailsBox);
    m_pathsLabel = new QLabel(detailsBox);
    m_pathsLabel->setObjectName(QStringLiteral("FirmwarePathsLabel"));
    m_pathsLabel->setWordWrap(true);
    m_pathsLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_pathsLabel->setToolTip(tr("Full .bin and .elf paths and file sizes."));
    m_statusLabel = new QLabel(detailsBox);
    m_statusLabel->setObjectName(QStringLiteral("FirmwareStatusLabel"));
    m_statusLabel->setWordWrap(true);
    m_statusLabel->setToolTip(tr("Readiness of the selected firmware files."));
    detailsLayout->addWidget(m_pathsLabel);
    detailsLayout->addWidget(m_statusLabel);
    root->addWidget(detailsBox);

    m_messageLabel = new QLabel(this);
    m_messageLabel->setObjectName(QStringLiteral("FirmwareMessageLabel"));
    m_messageLabel->setProperty("muted", true);
    m_messageLabel->setWordWrap(true);
    m_messageLabel->setToolTip(tr("Result of the last firmware action."));
    root->addWidget(m_messageLabel);

    QLabel* swapNote = new QLabel(
        tr("Attached firmware cannot be changed. Stop and use Start for a local emulator."),
        this);
    swapNote->setObjectName(QStringLiteral("FirmwareSwapNote"));
    swapNote->setProperty("muted", true);
    swapNote->setWordWrap(true);
    swapNote->setVisible(m_isAttached);
    root->addWidget(swapNote);

    QHBoxLayout* actions = new QHBoxLayout();
    actions->addStretch(1);
    m_useButton = makeButton(tr("Use selected"), QStringLiteral("FirmwareUseButton"),
                             tr("Use the selected firmware for the next Start."));
    m_swapButton = makeButton(tr("Swap and restart"), QStringLiteral("FirmwareSwapButton"),
                              tr("Stop the local emulator, stage this firmware, and start it again."));
    m_swapButton->setProperty("accent", true);
    QPushButton* cancelButton = makeButton(tr("Cancel"), QStringLiteral("FirmwareCancelButton"),
                                            tr("Close the Firmware dialog."));
    actions->addWidget(m_useButton);
    actions->addWidget(m_swapButton);
    actions->addWidget(cancelButton);
    root->addLayout(actions);

    connect(m_list, &QListWidget::currentRowChanged, this, [this](int) { updateDetails(); });
    connect(loadButton, &QPushButton::clicked, this, [this] { onLoadBin(); });
    connect(m_chooseElfButton, &QPushButton::clicked, this, [this] { onChooseElf(); });
    connect(m_clearElfButton, &QPushButton::clicked, this, [this] { onClearElf(); });
    connect(m_removeButton, &QPushButton::clicked, this, [this] { onRemove(); });
    connect(m_useButton, &QPushButton::clicked, this, [this] { onUseSelected(); });
    connect(m_swapButton, &QPushButton::clicked, this, [this] { onSwapRestart(); });
    connect(cancelButton, &QPushButton::clicked, this, [this] { reject(); });

    refresh(m_library.selectedId());
}

QString FirmwareDialog::addFirmwareFromPaths(const QString& binPath, const QString& elfPath) {
    const QFileInfo binInfo(binPath);
    if (!binInfo.isFile() || binInfo.size() <= 0) {
        setMessage(tr("Firmware .bin file is missing or empty."));
        return QString();
    }
    if (!elfPath.trimmed().isEmpty()) {
        const QFileInfo elfInfo(elfPath);
        if (!elfInfo.isFile() || elfInfo.size() <= 0) {
            setMessage(tr("Firmware .elf file is missing or empty."));
            return QString();
        }
    }
    if (m_library.customCount() >= FirmwareLibrary::kMaxCustomEntries) {
        setMessage(tr("The firmware list is full (maximum %1 custom entries).")
                       .arg(FirmwareLibrary::kMaxCustomEntries));
        return QString();
    }
    const QString id = m_library.addCustomEntry(binPath, elfPath);
    if (id.isEmpty()) {
        setMessage(tr("Could not add the firmware. Check the file and try again."));
        return QString();
    }
    m_library.setSelectedId(id);
    m_library.save();
    const FirmwareEntry* entry = m_library.find(id);
    refresh(id);
    if (entry) {
        if (entry->elfPath.isEmpty()) {
            setMessage(tr("Loaded %1. Active for the next Start. No ELF file was found.")
                           .arg(entry->name));
        } else {
            setMessage(tr("Loaded %1. Active for the next Start. ELF paired.").arg(entry->name));
        }
    }
    return id;
}

void FirmwareDialog::selectEntry(const QString& id) {
    for (int i = 0; i < m_list->count(); ++i) {
        QListWidgetItem* item = m_list->item(i);
        if (item && item->data(Qt::UserRole).toString() == id) {
            m_list->setCurrentRow(i);
            updateDetails();
            return;
        }
    }
}

QString FirmwareDialog::currentEntryId() const {
    QListWidgetItem* item = m_list->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}

FirmwareDialog::Action FirmwareDialog::action() const {
    return m_action;
}

void FirmwareDialog::refresh(const QString& keepId) {
    const QString wanted = keepId.isEmpty() ? currentEntryId() : keepId;
    QSignalBlocker blocker(m_list);
    m_list->clear();
    const QString selectedId = m_library.selectedId();
    for (const FirmwareEntry& entry : m_library.entries()) {
        QStringList parts;
        parts.append(entry.name);
        if (entry.id == selectedId) {
            parts.append(tr("Active"));
        }
        parts.append(FirmwareLibrary::statusText(entry));
        QListWidgetItem* item = new QListWidgetItem(parts.join(QStringLiteral("  -  ")), m_list);
        item->setData(Qt::UserRole, entry.id);
        item->setToolTip(entry.binPath);
    }
    int chooseRow = 0;
    for (int i = 0; i < m_list->count(); ++i) {
        if (m_list->item(i)->data(Qt::UserRole).toString() == wanted) {
            chooseRow = i;
            break;
        }
    }
    if (m_list->count() > 0) {
        m_list->setCurrentRow(chooseRow);
    }
    updateDetails();
}

void FirmwareDialog::updateDetails() {
    const QString id = currentEntryId();
    const FirmwareEntry* entry = m_library.find(id);
    const bool hasEntry = entry != nullptr;
    const bool custom = hasEntry && !entry->builtin;
    const FirmwareStatus state = hasEntry ? FirmwareLibrary::status(*entry)
                                          : FirmwareStatus::Missing;
    const bool usable = hasEntry &&
                        (state == FirmwareStatus::Ready || state == FirmwareStatus::NoElf);

    m_chooseElfButton->setEnabled(custom);
    m_clearElfButton->setEnabled(custom && !entry->elfPath.trimmed().isEmpty());
    m_removeButton->setEnabled(custom);
    m_useButton->setEnabled(usable);
    m_swapButton->setVisible(m_canSwap || m_isAttached);
    m_swapButton->setEnabled(m_canSwap && usable);

    if (!hasEntry) {
        m_pathsLabel->setText(tr("No firmware entry is selected."));
        m_statusLabel->setText(tr("Status: -"));
        return;
    }

    const QFileInfo binInfo(entry->binPath);
    const QFileInfo elfInfo(entry->elfPath);
    QString paths;
    paths += tr("Name: %1\n").arg(entry->name);
    paths += tr("BIN: %1\n").arg(compactPath(entry->binPath));
    if (binInfo.isFile()) {
        paths += tr("BIN size: %1 bytes\n").arg(binInfo.size());
    }
    paths += tr("ELF: %1\n").arg(compactPath(entry->elfPath));
    if (!entry->elfPath.isEmpty() && elfInfo.isFile()) {
        paths += tr("ELF size: %1 bytes\n").arg(elfInfo.size());
    }
    if (entry->builtin) {
        paths += tr("Built-in entry (cannot be edited or removed)");
    }
    m_pathsLabel->setText(paths.trimmed());
    m_statusLabel->setText(tr("Status: %1").arg(FirmwareLibrary::statusText(*entry)));
}

void FirmwareDialog::setMessage(const QString& text) {
    m_messageLabel->setText(text);
}

void FirmwareDialog::onLoadBin() {
    QString startDir = m_library.repoRoot();
    const QString firmwareDir = QDir(startDir).filePath(QStringLiteral("firmware"));
    if (QFileInfo(firmwareDir).isDir()) {
        startDir = firmwareDir;
    }
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Load firmware .bin"), startDir,
        tr("Firmware flash images (*.bin);;All files (*)"));
    if (!path.isEmpty()) {
        addFirmwareFromPaths(path);
    }
}

void FirmwareDialog::onChooseElf() {
    const FirmwareEntry* entry = m_library.find(currentEntryId());
    if (!entry || entry->builtin) {
        return;
    }
    QString startDir = QFileInfo(entry->binPath).absolutePath();
    if (!entry->elfPath.isEmpty() && QFileInfo(entry->elfPath).absoluteDir().exists()) {
        startDir = QFileInfo(entry->elfPath).absolutePath();
    }
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Choose firmware ELF"), startDir,
        tr("ELF files (*.elf);;All files (*)"));
    if (path.isEmpty()) {
        return;
    }
    const QFileInfo info(path);
    if (!info.isFile() || info.size() <= 0) {
        setMessage(tr("Firmware .elf file is missing or empty."));
        return;
    }
    const QString id = entry->id;
    const QString name = entry->name;
    if (!m_library.setCustomElf(id, path)) {
        setMessage(tr("Could not set the ELF file for this firmware."));
        return;
    }
    m_library.save();
    refresh(id);
    setMessage(tr("ELF file set for %1.").arg(name));
}

void FirmwareDialog::onClearElf() {
    const FirmwareEntry* entry = m_library.find(currentEntryId());
    if (!entry || entry->builtin) {
        return;
    }
    const QString id = entry->id;
    const QString name = entry->name;
    if (!m_library.setCustomElf(id, QString())) {
        setMessage(tr("Could not clear the ELF file for this firmware."));
        return;
    }
    m_library.save();
    refresh(id);
    setMessage(tr("ELF file cleared for %1.").arg(name));
}

void FirmwareDialog::onRemove() {
    const FirmwareEntry* entry = m_library.find(currentEntryId());
    if (!entry || entry->builtin) {
        return;
    }
    const QString name = entry->name;
    if (!m_library.removeEntry(entry->id)) {
        setMessage(tr("Could not remove this firmware entry."));
        return;
    }
    m_library.save();
    refresh(m_library.selectedId());
    setMessage(tr("Removed %1.").arg(name));
}

void FirmwareDialog::onUseSelected() {
    const FirmwareEntry* entry = m_library.find(currentEntryId());
    if (!entry || !FirmwareLibrary::entryError(*entry).isEmpty()) {
        setMessage(tr("The selected firmware files are missing or empty."));
        return;
    }
    m_library.setSelectedId(entry->id);
    m_library.save();
    m_action = Action::UseSelected;
    accept();
}

void FirmwareDialog::onSwapRestart() {
    if (!m_canSwap) {
        return;
    }
    const FirmwareEntry* entry = m_library.find(currentEntryId());
    if (!entry || !FirmwareLibrary::entryError(*entry).isEmpty()) {
        setMessage(tr("The selected firmware files are missing or empty."));
        return;
    }
    m_library.setSelectedId(entry->id);
    m_library.save();
    m_action = Action::SwapRestart;
    accept();
}
