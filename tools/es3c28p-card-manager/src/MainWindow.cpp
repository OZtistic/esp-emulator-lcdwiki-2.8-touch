#include "MainWindow.hpp"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace {

QString formatBytes(quint64 bytes) {
    if (bytes >= 1024ull * 1024 * 1024) {
        return QString::number(double(bytes) / (1024.0 * 1024.0 * 1024.0), 'f', 2) +
               QStringLiteral(" GiB");
    }
    if (bytes >= 1024ull * 1024) {
        return QString::number(double(bytes) / (1024.0 * 1024.0), 'f', 1) + QStringLiteral(" MiB");
    }
    if (bytes >= 1024) {
        return QString::number(double(bytes) / 1024.0, 'f', 1) + QStringLiteral(" KiB");
    }
    return QString::number(bytes) + QStringLiteral(" B");
}

QString documentsDir() {
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

} // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle(tr("ES3C28P SD Card Manager"));
    resize(900, 580);

    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto* topBar = new QWidget(central);
    topBar->setObjectName(QStringLiteral("TopBar"));
    auto* topLayout = new QHBoxLayout(topBar);
    topLayout->setContentsMargins(14, 10, 14, 10);
    topLayout->setSpacing(8);
    auto* brand = new QLabel(tr("SD Card Manager"), topBar);
    brand->setProperty("brand", true);
    auto* newButton = new QPushButton(tr("New image..."), topBar);
    newButton->setProperty("accent", true);
    newButton->setToolTip(tr("Make a new FAT32 card image."));
    auto* openButton = new QPushButton(tr("Open image..."), topBar);
    openButton->setToolTip(tr("Open an existing FAT32 card image."));
    m_closeButton = new QPushButton(tr("Close image"), topBar);
    m_closeButton->setToolTip(tr("Close the current card image."));
    m_imageLabel = new QLabel(tr("No image open"), topBar);
    m_imageLabel->setProperty("muted", true);
    topLayout->addWidget(brand);
    topLayout->addSpacing(8);
    topLayout->addWidget(newButton);
    topLayout->addWidget(openButton);
    topLayout->addWidget(m_closeButton);
    topLayout->addSpacing(12);
    topLayout->addWidget(m_imageLabel, 1);
    layout->addWidget(topBar);

    auto* body = new QWidget(central);
    auto* bodyLayout = new QVBoxLayout(body);
    bodyLayout->setContentsMargins(14, 10, 14, 12);
    bodyLayout->setSpacing(8);

    m_infoLabel = new QLabel(body);
    m_infoLabel->setProperty("muted", true);
    bodyLayout->addWidget(m_infoLabel);

    auto* navLayout = new QHBoxLayout();
    navLayout->setSpacing(8);
    m_upButton = new QPushButton(tr("Up"), body);
    m_upButton->setToolTip(tr("Go to the parent folder."));
    m_pathLabel = new QLabel(QStringLiteral("/"), body);
    m_pathLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_refreshButton = new QPushButton(tr("Refresh"), body);
    m_refreshButton->setToolTip(tr("Read the current folder again."));
    m_addFilesButton = new QPushButton(tr("Add files..."), body);
    m_addFilesButton->setProperty("accent", true);
    m_addFilesButton->setToolTip(tr("Copy files from Windows into the current folder."));
    m_newFolderButton = new QPushButton(tr("New folder"), body);
    m_newFolderButton->setToolTip(tr("Make a folder in the current folder."));
    m_extractButton = new QPushButton(tr("Extract..."), body);
    m_extractButton->setToolTip(tr("Copy the selected items to a Windows folder."));
    m_deleteButton = new QPushButton(tr("Delete"), body);
    m_deleteButton->setToolTip(tr("Delete the selected items from the card image."));
    navLayout->addWidget(m_upButton);
    navLayout->addWidget(new QLabel(tr("Folder:"), body));
    navLayout->addWidget(m_pathLabel, 1);
    navLayout->addWidget(m_refreshButton);
    navLayout->addWidget(m_addFilesButton);
    navLayout->addWidget(m_newFolderButton);
    navLayout->addWidget(m_extractButton);
    navLayout->addWidget(m_deleteButton);
    bodyLayout->addLayout(navLayout);

    m_table = new QTableWidget(0, 3, body);
    m_table->setHorizontalHeaderLabels({tr("Name"), tr("Type"), tr("Size")});
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_table->verticalHeader()->setVisible(false);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setShowGrid(false);
    m_table->setToolTip(tr("Double-click a folder to open it."));
    bodyLayout->addWidget(m_table, 1);

    m_statusLabel = new QLabel(body);
    m_statusLabel->setProperty("muted", true);
    bodyLayout->addWidget(m_statusLabel);

    layout->addWidget(body, 1);
    setCentralWidget(central);

    connect(newButton, &QPushButton::clicked, this, &MainWindow::newImage);
    connect(openButton, &QPushButton::clicked, this, &MainWindow::openImage);
    connect(m_closeButton, &QPushButton::clicked, this, &MainWindow::closeImage);
    connect(m_upButton, &QPushButton::clicked, this, &MainWindow::goUp);
    connect(m_refreshButton, &QPushButton::clicked, this, &MainWindow::refresh);
    connect(m_addFilesButton, &QPushButton::clicked, this, &MainWindow::addFiles);
    connect(m_newFolderButton, &QPushButton::clicked, this, &MainWindow::makeFolder);
    connect(m_extractButton, &QPushButton::clicked, this, &MainWindow::extractSelected);
    connect(m_deleteButton, &QPushButton::clicked, this, &MainWindow::deleteSelected);
    connect(m_table, &QTableWidget::cellDoubleClicked, this,
            [this](int, int) { openSelectedFolder(); });
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &MainWindow::updateButtons);

    refresh();
}

QString MainWindow::entryPath(const QString& name) const {
    return m_dir.isEmpty() ? name : m_dir + QLatin1Char('/') + name;
}

void MainWindow::updateButtons() {
    const bool open = m_image.isOpen();
    m_closeButton->setEnabled(open);
    m_upButton->setEnabled(open && !m_dir.isEmpty());
    m_addFilesButton->setEnabled(open);
    m_newFolderButton->setEnabled(open);
    m_refreshButton->setEnabled(open);
    const bool hasSelection =
        open && !m_table->selectionModel()->selectedRows().isEmpty();
    m_extractButton->setEnabled(hasSelection);
    m_deleteButton->setEnabled(hasSelection);
}

void MainWindow::refresh() {
    m_table->setRowCount(0);
    m_pathLabel->setText(QStringLiteral("/") + m_dir);
    if (!m_image.isOpen()) {
        m_imageLabel->setText(tr("No image open"));
        m_infoLabel->setText(tr("Press New image or Open image to start."));
        m_statusLabel->clear();
        updateButtons();
        return;
    }

    m_imageLabel->setText(QDir::toNativeSeparators(m_image.path()));
    m_infoLabel->setText(tr("FAT32 \u00b7 label %1 \u00b7 size %2 \u00b7 free %3")
                             .arg(m_image.label(), formatBytes(m_image.totalBytes()),
                                  formatBytes(m_image.freeBytes())));
    QVector<FatEntry> entries;
    QString error;
    if (!m_image.list(m_dir, &entries, &error)) {
        if (!m_dir.isEmpty()) {
            m_dir.clear();
            refresh();
            return;
        }
        m_statusLabel->setText(error);
        updateButtons();
        return;
    }
    std::sort(entries.begin(), entries.end(), [](const FatEntry& a, const FatEntry& b) {
        if (a.isDir != b.isDir) {
            return a.isDir;
        }
        return QString::compare(a.name, b.name, Qt::CaseInsensitive) < 0;
    });
    const int count = int(entries.size());
    m_table->setRowCount(count);
    for (int row = 0; row < count; ++row) {
        const FatEntry& entry = entries.at(row);
        auto* nameItem = new QTableWidgetItem(entry.name);
        nameItem->setData(Qt::UserRole, entry.isDir);
        m_table->setItem(row, 0, nameItem);
        m_table->setItem(row, 1, new QTableWidgetItem(entry.isDir ? tr("Folder") : tr("File")));
        auto* sizeItem = new QTableWidgetItem(
            entry.isDir ? QStringLiteral("-") : formatBytes(entry.size));
        sizeItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_table->setItem(row, 2, sizeItem);
    }
    m_statusLabel->setText(tr("%1 item(s)").arg(count));
    updateButtons();
}

void MainWindow::newImage() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("New FAT32 card image"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* form = new QFormLayout();

    auto* pathRow = new QHBoxLayout();
    auto* pathEdit = new QLineEdit(
        QDir(documentsDir()).filePath(QStringLiteral("card.img")), &dialog);
    auto* browse = new QPushButton(tr("Browse..."), &dialog);
    browse->setToolTip(tr("Choose where to save the new image."));
    pathRow->addWidget(pathEdit, 1);
    pathRow->addWidget(browse);
    auto* pathWidget = new QWidget(&dialog);
    pathWidget->setLayout(pathRow);
    form->addRow(tr("File"), pathWidget);

    auto* sizeSpin = new QSpinBox(&dialog);
    sizeSpin->setRange(33, 1024);
    sizeSpin->setValue(64);
    sizeSpin->setSuffix(QStringLiteral(" MiB"));
    sizeSpin->setToolTip(tr("Image size. FAT32 needs at least 33 MiB."));
    form->addRow(tr("Size"), sizeSpin);

    auto* labelEdit = new QLineEdit(QStringLiteral("ES3C28P"), &dialog);
    labelEdit->setMaxLength(11);
    labelEdit->setToolTip(tr("Volume label, up to 11 characters."));
    form->addRow(tr("Volume label"), labelEdit);
    layout->addLayout(form);

    auto* buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(browse, &QPushButton::clicked, &dialog, [&]() {
        const QString picked = QFileDialog::getSaveFileName(
            &dialog, tr("Save card image as"), pathEdit->text(),
            tr("Card images (*.img);;All files (*)"));
        if (!picked.isEmpty()) {
            pathEdit->setText(picked);
        }
    });

    while (dialog.exec() == QDialog::Accepted) {
        const QString path = pathEdit->text().trimmed();
        if (path.isEmpty()) {
            QMessageBox::warning(&dialog, tr("New image"), tr("Choose a file path for the image."));
            continue;
        }
        QString error;
        const quint64 bytes = quint64(sizeSpin->value()) * 1024ull * 1024ull;
        if (!Fat32Image::create(path, bytes, labelEdit->text(), &error)) {
            QMessageBox::warning(&dialog, tr("New image"), error);
            continue;
        }
        if (!m_image.open(path, &error)) {
            QMessageBox::warning(&dialog, tr("New image"), error);
            return;
        }
        m_dir.clear();
        refresh();
        m_statusLabel->setText(tr("New image made: %1").arg(QDir::toNativeSeparators(path)));
        return;
    }
}

void MainWindow::openImage() {
    const QString start = m_image.isOpen() ? QFileInfo(m_image.path()).absolutePath()
                                            : documentsDir();
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Open FAT32 card image"), start,
        tr("Card images (*.img *.bin);;All files (*)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    // Check the file first, so a bad pick keeps the current image open.
    Fat32Image probe;
    if (!probe.open(path, &error)) {
        QMessageBox::warning(this, tr("Open image"), error);
        return;
    }
    probe.close();
    if (!m_image.open(path, &error)) {
        QMessageBox::warning(this, tr("Open image"), error);
        refresh();
        return;
    }
    m_dir.clear();
    refresh();
    m_statusLabel->setText(tr("Image open: %1").arg(QDir::toNativeSeparators(path)));
}

void MainWindow::closeImage() {
    m_image.close();
    m_dir.clear();
    refresh();
}

void MainWindow::openSelectedFolder() {
    const int row = m_table->currentRow();
    if (!m_image.isOpen() || row < 0) {
        return;
    }
    const QTableWidgetItem* nameItem = m_table->item(row, 0);
    if (!nameItem || !nameItem->data(Qt::UserRole).toBool()) {
        return;
    }
    m_dir = entryPath(nameItem->text());
    refresh();
}

void MainWindow::goUp() {
    const int pos = int(m_dir.lastIndexOf(QLatin1Char('/')));
    m_dir = pos < 0 ? QString() : m_dir.left(pos);
    refresh();
}

void MainWindow::addFiles() {
    if (!m_image.isOpen()) {
        return;
    }
    const QStringList files = QFileDialog::getOpenFileNames(
        this, tr("Add files to the card"), documentsDir(), tr("All files (*)"));
    if (files.isEmpty()) {
        return;
    }
    QStringList errors;
    for (const QString& file : files) {
        const QString name = QFileInfo(file).fileName();
        QString error;
        if (!m_image.addFile(m_dir, name, file, &error)) {
            errors.append(name + QStringLiteral(": ") + error);
        }
    }
    refresh();
    if (!errors.isEmpty()) {
        QMessageBox::warning(this, tr("Add files"), errors.join(QLatin1Char('\n')));
    } else {
        m_statusLabel->setText(tr("Added %1 file(s).").arg(files.size()));
    }
}

void MainWindow::makeFolder() {
    if (!m_image.isOpen()) {
        return;
    }
    bool ok = false;
    const QString name = QInputDialog::getText(
        this, tr("New folder"), tr("Folder name:"), QLineEdit::Normal, QString(), &ok);
    if (!ok) {
        return;
    }
    QString error;
    if (!m_image.makeDir(m_dir, name.trimmed(), &error)) {
        QMessageBox::warning(this, tr("New folder"), error);
        return;
    }
    refresh();
    m_statusLabel->setText(tr("Folder made: %1").arg(name.trimmed()));
}

void MainWindow::extractSelected() {
    if (!m_image.isOpen()) {
        return;
    }
    QStringList names;
    const QModelIndexList rows = m_table->selectionModel()->selectedRows();
    for (const QModelIndex& index : rows) {
        const QTableWidgetItem* item = m_table->item(index.row(), 0);
        if (item) {
            names.append(item->text());
        }
    }
    if (names.isEmpty()) {
        return;
    }
    const QString target = QFileDialog::getExistingDirectory(
        this, tr("Extract to folder"), documentsDir());
    if (target.isEmpty()) {
        return;
    }
    QStringList errors;
    for (const QString& name : names) {
        QString error;
        if (!m_image.extract(entryPath(name), target, &error)) {
            errors.append(name + QStringLiteral(": ") + error);
        }
    }
    if (!errors.isEmpty()) {
        QMessageBox::warning(this, tr("Extract"), errors.join(QLatin1Char('\n')));
    } else {
        m_statusLabel->setText(tr("Extracted %1 item(s).").arg(names.size()));
    }
}

void MainWindow::deleteSelected() {
    if (!m_image.isOpen()) {
        return;
    }
    QStringList names;
    const QModelIndexList rows = m_table->selectionModel()->selectedRows();
    for (const QModelIndex& index : rows) {
        const QTableWidgetItem* item = m_table->item(index.row(), 0);
        if (item) {
            names.append(item->text());
        }
    }
    if (names.isEmpty()) {
        return;
    }
    const auto answer = QMessageBox::question(
        this, tr("Delete"),
        tr("Delete %1 selected item(s)? This cannot be undone.").arg(names.size()),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) {
        return;
    }
    QStringList errors;
    for (const QString& name : names) {
        QString error;
        if (!m_image.remove(entryPath(name), &error)) {
            errors.append(name + QStringLiteral(": ") + error);
        }
    }
    refresh();
    if (!errors.isEmpty()) {
        QMessageBox::warning(this, tr("Delete"), errors.join(QLatin1Char('\n')));
    } else {
        m_statusLabel->setText(tr("Deleted %1 item(s).").arg(names.size()));
    }
}
