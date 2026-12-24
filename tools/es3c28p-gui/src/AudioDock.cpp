#include "AudioDock.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

AudioDock::AudioDock(QWidget* parent) : QDockWidget(tr("Audio"), parent) {
    setObjectName(QStringLiteral("AudioDock"));
    setAllowedAreas(Qt::AllDockWidgetAreas);
    setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);

    QWidget* panel = new QWidget(this);
    panel->setMinimumWidth(210);
    QVBoxLayout* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(6);

    m_stateLabel = new QLabel(panel);
    m_levelLabel = new QLabel(panel);
    m_volumeLabel = new QLabel(panel);
    m_mutedLabel = new QLabel(panel);
    m_amplifierLabel = new QLabel(panel);
    m_playLabel = new QLabel(panel);
    m_recordLabel = new QLabel(panel);
    m_toneLabel = new QLabel(panel);
    layout->addWidget(m_stateLabel);
    layout->addWidget(m_levelLabel);
    layout->addWidget(m_volumeLabel);
    layout->addWidget(m_mutedLabel);
    layout->addWidget(m_amplifierLabel);
    layout->addWidget(m_playLabel);
    layout->addWidget(m_recordLabel);
    layout->addWidget(m_toneLabel);

    m_liveLabel = new QLabel(panel);
    m_liveLabel->setWordWrap(true);
    layout->addWidget(m_liveLabel);

    QHBoxLayout* toneRow = new QHBoxLayout();
    toneRow->addWidget(new QLabel(tr("Test tone"), panel));
    m_toneBox = new QSpinBox(panel);
    m_toneBox->setRange(0, 8000);
    m_toneBox->setSingleStep(10);
    m_toneBox->setSuffix(QStringLiteral(" Hz"));
    m_toneBox->setSpecialValueText(tr("Off"));
    m_toneBox->setKeyboardTracking(false);
    m_toneBox->setToolTip(tr("Microphone test tone (0 = off, up to 8000 Hz)"));
    toneRow->addWidget(m_toneBox, 1);
    layout->addLayout(toneRow);
    layout->addStretch(1);
    setWidget(panel);

    connect(m_toneBox, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int hz) {
        if (m_toneBox->isEnabled()) {
            emit toneRequested(hz);
        }
    });

    reset();
}

void AudioDock::reset() {
    m_toneBox->setEnabled(false);
    const QSignalBlocker blocker(m_toneBox);
    m_toneBox->setValue(0);
    m_stateLabel->setText(tr("State: -"));
    m_levelLabel->setText(tr("Level: -"));
    m_volumeLabel->setText(tr("Volume: -"));
    m_mutedLabel->setText(tr("Muted: -"));
    m_amplifierLabel->setText(tr("Amplifier: -"));
    m_playLabel->setText(tr("Play rate: -"));
    m_recordLabel->setText(tr("Record rate: -"));
    m_toneLabel->setText(tr("Mic tone: -"));
    m_liveLabel->setText(tr("Live audio: -"));
}

void AudioDock::setLiveStatus(const QString& status) {
    m_liveLabel->setText(tr("Live audio: %1").arg(status));
}

void AudioDock::setConnected(bool connected) {
    if (!connected) {
        reset();
        return;
    }
    m_toneBox->setEnabled(true);
}

void AudioDock::setState(const AudioState& state) {
    m_stateLabel->setText(state.playing ? tr("State: playing") : tr("State: silent"));
    m_levelLabel->setText(tr("Level: %1 dBFS").arg(state.levelDbfs));
    m_volumeLabel->setText(
        tr("Volume: %1 dB").arg(QString::number(state.volumeDb, 'f', 1)));
    m_mutedLabel->setText(state.muted ? tr("Muted: yes") : tr("Muted: no"));
    m_amplifierLabel->setText(state.amplifier ? tr("Amplifier: on")
                                              : tr("Amplifier: off"));
    m_playLabel->setText(state.playHz > 0 ? tr("Play rate: %1 Hz").arg(state.playHz)
                                          : tr("Play rate: off"));
    m_recordLabel->setText(state.recordHz > 0
                               ? tr("Record rate: %1 Hz").arg(state.recordHz)
                               : tr("Record rate: off"));
    m_toneLabel->setText(state.toneHz > 0 ? tr("Mic tone: %1 Hz").arg(state.toneHz)
                                          : tr("Mic tone: off"));
    if (!m_toneBox->hasFocus() && state.toneHz <= m_toneBox->maximum() &&
        m_toneBox->value() != state.toneHz) {
        const QSignalBlocker blocker(m_toneBox);
        m_toneBox->setValue(state.toneHz);
    }
}
