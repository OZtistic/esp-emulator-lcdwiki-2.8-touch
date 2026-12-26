#include "SdCardDock.hpp"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

SdCardDock::SdCardDock(QWidget* parent)
    : CollapsibleCard(tr("Storage"), tr("SD card · slot 1"), parent) {
    setObjectName(QStringLiteral("SdCardDock"));
    QVBoxLayout* layout = bodyLayout();

    m_emptyLabel = new QLabel(tr("Press Start to run the firmware."), this);
    m_emptyLabel->setWordWrap(true);
    m_emptyLabel->setProperty("muted", true);
    layout->addWidget(m_emptyLabel);

    m_details = new QWidget(this);
    QVBoxLayout* detailsLayout = new QVBoxLayout(m_details);
    detailsLayout->setContentsMargins(0, 0, 0, 0);
    detailsLayout->setSpacing(6);

    m_imageLabel = new QLabel(m_details);
    m_imageLabel->setWordWrap(true);
    m_imageLabel->setToolTip(
        tr("SD card image file from Setup. Setup copies it to the run folder as card.img."));
    m_presentLabel = new QLabel(m_details);
    m_presentLabel->setToolTip(tr("Whether the card is in slot 1 right now."));
    m_mountLabel = new QLabel(m_details);
    m_mountLabel->setToolTip(
        tr("Mount report from the firmware UART (optional). Not all firmware prints it."));
    m_sizeLabel = new QLabel(m_details);
    m_sizeLabel->setToolTip(tr("Size of the SD card image."));
    m_noteLabel = new QLabel(m_details);
    m_noteLabel->setWordWrap(true);
    m_noteLabel->setProperty("muted", true);
    m_noteLabel->setToolTip(tr("SD card message from the app or the firmware."));
    detailsLayout->addWidget(m_imageLabel);
    detailsLayout->addWidget(m_presentLabel);
    detailsLayout->addWidget(m_mountLabel);
    detailsLayout->addWidget(m_sizeLabel);
    detailsLayout->addWidget(m_noteLabel);

    QHBoxLayout* cardButtons = new QHBoxLayout();
    cardButtons->setSpacing(6);
    m_ejectButton = new QPushButton(tr("Eject card"), m_details);
    m_ejectButton->setObjectName(QStringLiteral("SdEjectButton"));
    m_ejectButton->setProperty("small", true);
    m_ejectButton->setToolTip(tr("Take the SD card out of slot 1 while the emulator runs."));
    m_insertButton = new QPushButton(tr("Insert card"), m_details);
    m_insertButton->setObjectName(QStringLiteral("SdInsertButton"));
    m_insertButton->setProperty("small", true);
    m_insertButton->setToolTip(
        tr("Put card.img in slot 1. Press Reset chip if the firmware does not mount it."));
    cardButtons->addWidget(m_ejectButton);
    cardButtons->addWidget(m_insertButton);
    cardButtons->addStretch(1);
    detailsLayout->addLayout(cardButtons);

    QLabel* filesLabel = new QLabel(tr("Root files"), m_details);
    filesLabel->setProperty("muted", true);
    detailsLayout->addWidget(filesLabel);
    m_files = new QListWidget(m_details);
    m_files->setMaximumHeight(150);
    m_files->setFocusPolicy(Qt::NoFocus);
    m_files->setToolTip(tr("Files found on the mounted SD card, when the firmware reports them."));
    detailsLayout->addWidget(m_files);

    layout->addWidget(m_details);

    connect(m_ejectButton, &QPushButton::clicked, this, &SdCardDock::ejectRequested);
    connect(m_insertButton, &QPushButton::clicked, this, &SdCardDock::insertRequested);

    reset();
}

void SdCardDock::reset() {
    m_state = {};
    m_active = false;
    m_controlConnected = false;
    m_cardInserted = true;
    refresh();
}

void SdCardDock::setCardImage(const QString& path) {
    const QString clean = path.trimmed();
    const QFileInfo info(clean);
    m_imageName = clean.isEmpty() || info.fileName().isEmpty()
        ? QStringLiteral("card.img")
        : info.fileName();
    m_imageFound = info.isFile() && info.size() > 0;
    m_imageBytes = m_imageFound ? info.size() : 0;
    refresh();
}

void SdCardDock::setCardImageBytes(qint64 bytes) {
    m_imageName = QStringLiteral("card.img");
    m_imageFound = bytes > 0;
    m_imageBytes = m_imageFound ? bytes : 0;
    refresh();
}

void SdCardDock::setControlConnected(bool connected) {
    m_controlConnected = connected;
    if (connected) {
        m_active = true;
    }
    refresh();
}

void SdCardDock::applyLine(const QString& line) {
    if (applySdCardLine(line, &m_state)) {
        m_active = true;
        refresh();
    }
}

void SdCardDock::setCardInserted(bool inserted, const QString& note) {
    m_cardInserted = inserted;
    m_state = {};
    m_state.note = note;
    m_active = true;
    refresh();
}

void SdCardDock::setMissingImage() {
    setSdCardNoCard(&m_state, tr("card.img is missing from the run folder."));
    m_imageFound = false;
    m_imageBytes = 0;
    m_cardInserted = false;
    m_active = true;
    refresh();
}

void SdCardDock::setResetPrompt() {
    if (m_state.mount != SdCardState::Mount::Unknown) {
        return;
    }
    setSdCardUnknown(&m_state, tr("Attached to a running emulator. Press Reset chip to read the card."));
    m_active = true;
    refresh();
}

QString SdCardDock::imageSizeText() const {
    if (!m_imageFound) {
        return {};
    }
    return tr("%1 MiB").arg(double(m_imageBytes) / (1024.0 * 1024.0), 0, 'f', 1);
}

void SdCardDock::refresh() {
    m_details->setVisible(m_active);
    m_emptyLabel->setVisible(!m_active);
    if (m_imageFound) {
        m_imageLabel->setText(tr("Card image: %1 (%2)").arg(m_imageName, imageSizeText()));
    } else {
        m_imageLabel->setText(tr("Card image: %1 (size unknown)").arg(m_imageName));
    }
    m_presentLabel->setText(m_cardInserted ? tr("Card: inserted in slot 1")
                                           : tr("Card: ejected"));
    switch (m_state.mount) {
    case SdCardState::Mount::Unknown:
        m_mountLabel->setText(tr("Firmware mount: -"));
        m_sizeLabel->setText(tr("Card size: -"));
        break;
    case SdCardState::Mount::Mounted:
        m_mountLabel->setText(tr("Mounted: yes"));
        m_sizeLabel->setText(tr("Card size: %1 MiB").arg(m_state.sizeMiB));
        break;
    case SdCardState::Mount::NoCard:
        m_mountLabel->setText(tr("Mounted: no"));
        m_sizeLabel->setText(tr("Card size: -"));
        break;
    }
    m_noteLabel->setText(m_state.note);
    m_noteLabel->setVisible(!m_state.note.isEmpty());
    m_files->clear();
    if (m_state.mount == SdCardState::Mount::Mounted) {
        m_files->addItems(m_state.files);
    }
    const bool canControl = m_active && m_controlConnected;
    m_ejectButton->setEnabled(canControl && m_cardInserted);
    m_insertButton->setEnabled(canControl && !m_cardInserted);
    if (!m_active) {
        setSummary(tr("Press Start"));
        return;
    }
    if (m_state.mount == SdCardState::Mount::Mounted) {
        const int fileCount = m_state.files.size();
        const QString filesText =
            fileCount == 1 ? tr("1 file") : tr("%1 files").arg(fileCount);
        setSummary(QStringLiteral("Mounted: yes · %1 MiB · %2")
                       .arg(m_state.sizeMiB)
                       .arg(filesText));
        return;
    }
    if (m_state.mount == SdCardState::Mount::NoCard) {
        setSummary(tr("Mounted: no · - · 0 files"));
        return;
    }
    const QString stateText = m_cardInserted ? tr("Inserted") : tr("Ejected");
    const QString sizeText = imageSizeText();
    setSummary(sizeText.isEmpty()
                   ? QStringLiteral("%1 · %2").arg(stateText, m_imageName)
                   : QStringLiteral("%1 · %2 · %3").arg(stateText, m_imageName, sizeText));
}
