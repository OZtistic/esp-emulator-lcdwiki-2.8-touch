#include "SdCardDock.hpp"

#include <QLabel>
#include <QListWidget>
#include <QVBoxLayout>

SdCardDock::SdCardDock(QWidget* parent) : QDockWidget(tr("SD card"), parent) {
    setObjectName(QStringLiteral("SdCardDock"));
    setAllowedAreas(Qt::AllDockWidgetAreas);
    setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);

    QWidget* panel = new QWidget(this);
    panel->setMinimumWidth(210);
    QVBoxLayout* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(6);

    m_mountLabel = new QLabel(panel);
    m_sizeLabel = new QLabel(panel);
    m_noteLabel = new QLabel(panel);
    m_noteLabel->setWordWrap(true);
    layout->addWidget(m_mountLabel);
    layout->addWidget(m_sizeLabel);
    layout->addWidget(m_noteLabel);

    layout->addWidget(new QLabel(tr("Root files"), panel));
    m_files = new QListWidget(panel);
    m_files->setMaximumHeight(150);
    m_files->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(m_files);
    layout->addStretch(1);
    setWidget(panel);

    reset();
}

void SdCardDock::reset() {
    m_state = {};
    refresh();
}

void SdCardDock::applyLine(const QString& line) {
    if (applySdCardLine(line, &m_state)) {
        refresh();
    }
}

void SdCardDock::setMissingImage() {
    setSdCardNoCard(&m_state, tr("card.img is missing from the run folder."));
    refresh();
}

void SdCardDock::setResetPrompt() {
    if (m_state.mount != SdCardState::Mount::Unknown) {
        return;
    }
    setSdCardUnknown(&m_state, tr("Press Reset to read the SD card."));
    refresh();
}

void SdCardDock::refresh() {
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
}
