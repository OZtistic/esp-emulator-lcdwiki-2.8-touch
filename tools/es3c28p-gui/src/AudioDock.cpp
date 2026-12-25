#include "AudioDock.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>

AudioDock::AudioDock(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("AudioDock"));
    setProperty("card", true);
    setAttribute(Qt::WA_StyledBackground, true);
    setMinimumWidth(240);
    setMaximumWidth(292);

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(13, 11, 13, 13);
    layout->setSpacing(8);

    QHBoxLayout* heading = new QHBoxLayout();
    QLabel* title = new QLabel(tr("Speaker"), this);
    title->setProperty("cardTitle", true);
    QLabel* subtitle = new QLabel(tr("ES8311 · I2S · 0x18"), this);
    subtitle->setProperty("cardSub", true);
    heading->addWidget(title);
    heading->addStretch(1);
    heading->addWidget(subtitle);
    layout->addLayout(heading);

    m_emptyLabel = new QLabel(tr("Press Start to run the demo."), this);
    m_emptyLabel->setWordWrap(true);
    m_emptyLabel->setProperty("muted", true);
    layout->addWidget(m_emptyLabel);

    m_details = new QWidget(this);
    QVBoxLayout* detailsLayout = new QVBoxLayout(m_details);
    detailsLayout->setContentsMargins(0, 0, 0, 0);
    detailsLayout->setSpacing(6);

    const auto addLabel = [this, detailsLayout](QLabel*& field) {
        field = new QLabel(m_details);
        detailsLayout->addWidget(field);
    };
    addLabel(m_stateLabel);
    addLabel(m_levelLabel);
    m_levelBar = new QProgressBar(m_details);
    m_levelBar->setObjectName(QStringLiteral("AudioLevelBar"));
    m_levelBar->setRange(0, 100);
    m_levelBar->setValue(0);
    m_levelBar->setTextVisible(false);
    m_levelBar->setToolTip(tr("Output level meter in dBFS."));
    detailsLayout->addWidget(m_levelBar);
    addLabel(m_volumeLabel);
    addLabel(m_mutedLabel);
    addLabel(m_amplifierLabel);
    addLabel(m_playLabel);
    addLabel(m_recordLabel);
    addLabel(m_micLabel);
    addLabel(m_toneLabel);
    m_levelLabel->setToolTip(tr("Output level in dBFS (decibels below full scale)."));
    m_micLabel->setToolTip(tr("Microphone state. The demo starts with the microphone muted."));

    m_liveLabel = new QLabel(m_details);
    m_liveLabel->setWordWrap(true);
    m_liveLabel->setToolTip(tr("State of sound playback on this computer."));
    detailsLayout->addWidget(m_liveLabel);

    m_micButton = new QPushButton(tr("Mute microphone"), m_details);
    m_micButton->setProperty("small", true);
    m_micButton->setToolTip(tr("Mute or unmute the microphone (ES8311 ADC serial output)."));
    detailsLayout->addWidget(m_micButton);

    QHBoxLayout* toneRow = new QHBoxLayout();
    QLabel* toneLabel = new QLabel(tr("Test tone"), m_details);
    toneRow->addWidget(toneLabel);
    m_toneBox = new QSpinBox(m_details);
    m_toneBox->setRange(0, 8000);
    m_toneBox->setSingleStep(10);
    m_toneBox->setSuffix(QStringLiteral(" Hz"));
    m_toneBox->setSpecialValueText(tr("Off"));
    m_toneBox->setKeyboardTracking(false);
    m_toneBox->setToolTip(tr("Microphone test tone (0 = off, up to 8000 Hz; blocked while muted)."));
    toneRow->addWidget(m_toneBox, 1);
    detailsLayout->addLayout(toneRow);

    layout->addWidget(m_details);
    layout->addStretch(1);

    connect(m_toneBox, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int hz) {
        if (m_toneBox->isEnabled()) {
            emit toneRequested(hz);
        }
    });
    connect(m_micButton, &QPushButton::clicked, this, [this] {
        if (m_micButton->isEnabled()) {
            emit micMuteRequested(!m_micMuted);
        }
    });

    reset();
}

void AudioDock::reset() {
    m_connected = false;
    m_micMuted = false;
    m_details->setVisible(false);
    m_emptyLabel->setVisible(true);
    m_micButton->setEnabled(false);
    m_micButton->setText(tr("Mute microphone"));
    m_toneBox->setEnabled(false);
    const QSignalBlocker blocker(m_toneBox);
    m_toneBox->setValue(0);
    m_stateLabel->setText(tr("State: -"));
    m_levelLabel->setText(tr("Level: -"));
    m_levelBar->setValue(0);
    m_volumeLabel->setText(tr("Volume: -"));
    m_mutedLabel->setText(tr("Muted: -"));
    m_amplifierLabel->setText(tr("Amplifier: -"));
    m_playLabel->setText(tr("Play rate: -"));
    m_recordLabel->setText(tr("Record rate: -"));
    m_micLabel->setText(tr("Microphone: -"));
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
    m_connected = true;
}

void AudioDock::setState(const AudioState& state) {
    m_details->setVisible(true);
    m_emptyLabel->setVisible(false);
    m_stateLabel->setText(state.playing ? tr("State: playing") : tr("State: silent"));
    m_levelLabel->setText(tr("Level: %1 dBFS").arg(state.levelDbfs));
    m_levelBar->setValue(state.playing
                             ? std::clamp((state.levelDbfs + 60) * 100 / 60, 0, 100)
                             : 0);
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
    m_micLabel->setText(state.micEnabled
                            ? (state.micMuted ? tr("Microphone: enabled, muted")
                                              : tr("Microphone: enabled"))
                            : tr("Microphone: off"));
    m_micMuted = state.micMuted;
    m_micButton->setEnabled(m_connected && state.micEnabled);
    m_micButton->setText(state.micMuted ? tr("Unmute microphone") : tr("Mute microphone"));
    m_toneBox->setEnabled(m_connected && !state.micMuted);
    m_toneLabel->setText(state.toneHz > 0 ? tr("Mic tone: %1 Hz").arg(state.toneHz)
                                          : tr("Mic tone: off"));
    if (!m_toneBox->hasFocus() && state.toneHz <= m_toneBox->maximum() &&
        m_toneBox->value() != state.toneHz) {
        const QSignalBlocker blocker(m_toneBox);
        m_toneBox->setValue(state.toneHz);
    }
}
