#pragma once

#include "CollapsibleCard.hpp"
#include "AudioState.hpp"

class QLabel;
class QProgressBar;
class QPushButton;
class QSpinBox;

// Speaker card: ES8311 audio codec state, microphone mute control and test tone.
class AudioDock : public CollapsibleCard {
    Q_OBJECT
public:
    explicit AudioDock(QWidget* parent = nullptr);

    void setConnected(bool connected);
    void setState(const AudioState& state);
    void setLiveStatus(const QString& status);
    void reset();

signals:
    void toneRequested(int hz);
    void micMuteRequested(bool muted);

private:
    QLabel* m_stateLabel = nullptr;
    QLabel* m_levelLabel = nullptr;
    QProgressBar* m_levelBar = nullptr;
    QLabel* m_volumeLabel = nullptr;
    QLabel* m_mutedLabel = nullptr;
    QLabel* m_amplifierLabel = nullptr;
    QLabel* m_playLabel = nullptr;
    QLabel* m_recordLabel = nullptr;
    QLabel* m_micLabel = nullptr;
    QLabel* m_toneLabel = nullptr;
    QLabel* m_liveLabel = nullptr;
    QLabel* m_emptyLabel = nullptr;
    QWidget* m_details = nullptr;
    QSpinBox* m_toneBox = nullptr;
    QPushButton* m_micButton = nullptr;
    bool m_connected = false;
    bool m_micMuted = false;
};
