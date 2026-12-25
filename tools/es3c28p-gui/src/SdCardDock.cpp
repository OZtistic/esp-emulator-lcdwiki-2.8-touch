#include "SdCardDock.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QVBoxLayout>

SdCardDock::SdCardDock(QWidget* parent)
    : CollapsibleCard(tr("Storage"), tr("SD card · slot 1"), parent) {
    setObjectName(QStringLiteral("SdCardDock"));
    QVBoxLayout* layout = bodyLayout();

    m_emptyLabel = new QLabel(tr("Press Start to run the demo."), this);
    m_emptyLabel->setWordWrap(true);
    m_emptyLabel->setProperty("muted", true);
    layout->addWidget(m_emptyLabel);

    m_details = new QWidget(this);
    QVBoxLayout* detailsLayout = new QVBoxLayout(m_details);
    detailsLayout->setContentsMargins(0, 0, 0, 0);
    detailsLayout->setSpacing(6);

    m_mountLabel = new QLabel(m_details);
    m_mountLabel->setToolTip(tr("Whether the firmware mounted the SD card."));
    m_sizeLabel = new QLabel(m_details);
    m_sizeLabel->setToolTip(tr("Size of the SD card image."));
    m_noteLabel = new QLabel(m_details);
    m_noteLabel->setWordWrap(true);
    m_noteLabel->setProperty("muted", true);
    m_noteLabel->setToolTip(tr("SD card message from the firmware."));
    detailsLayout->addWidget(m_mountLabel);
    detailsLayout->addWidget(m_sizeLabel);
    detailsLayout->addWidget(m_noteLabel);

    QLabel* filesLabel = new QLabel(tr("Root files"), m_details);
    filesLabel->setProperty("muted", true);
    detailsLayout->addWidget(filesLabel);
    m_files = new QListWidget(m_details);
    m_files->setMaximumHeight(150);
    m_files->setFocusPolicy(Qt::NoFocus);
    m_files->setToolTip(tr("Files found on the mounted SD card."));
    detailsLayout->addWidget(m_files);

    layout->addWidget(m_details);

    reset();
}

void SdCardDock::reset() {
    m_state = {};
    m_active = false;
    refresh();
}

void SdCardDock::applyLine(const QString& line) {
    if (applySdCardLine(line, &m_state)) {
        m_active = true;
        refresh();
    }
}

void SdCardDock::setMissingImage() {
    setSdCardNoCard(&m_state, tr("card.img is missing from the run folder."));
    m_active = true;
    refresh();
}

void SdCardDock::setResetPrompt() {
    if (m_state.mount != SdCardState::Mount::Unknown) {
        return;
    }
    setSdCardUnknown(&m_state, tr("Press Reset chip to read the SD card."));
    m_active = true;
    refresh();
}

void SdCardDock::refresh() {
    m_details->setVisible(m_active);
    m_emptyLabel->setVisible(!m_active);
    switch (m_state.mount) {
    case SdCardState::Mount::Unknown:
        m_mountLabel->setText(tr("Mounted: -"));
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
    if (!m_active) {
        setSummary(tr("Press Start"));
        return;
    }
    QString mountText = tr("Mounted: -");
    if (m_state.mount == SdCardState::Mount::Mounted) {
        mountText = tr("Mounted: yes");
    } else if (m_state.mount == SdCardState::Mount::NoCard) {
        mountText = tr("Mounted: no");
    }
    const bool mounted = m_state.mount == SdCardState::Mount::Mounted;
    const QString sizeText = mounted ? tr("%1 MiB").arg(m_state.sizeMiB) : tr("-");
    const int fileCount = m_state.files.size();
    const QString filesText =
        fileCount == 1 ? tr("1 file") : tr("%1 files").arg(fileCount);
    setSummary(QStringLiteral("%1 · %2 · %3").arg(mountText, sizeText, filesText));
}
