#pragma once

#include <QElapsedTimer>
#include <QList>
#include <QMainWindow>
#include <QString>

#include "FrameStore.hpp"
#include "LayoutPreset.hpp"
#include "Settings.hpp"

class QAction;
class QCheckBox;
class QCloseEvent;
class QComboBox;
class QDockWidget;
class QLabel;
class QPlainTextEdit;
class QProcess;
class QThread;
class QTimer;

class AudioDock;
class BatteryDock;
class DisplayCanvas;
class LedDock;
class RadioDock;
class SdCardDock;
class EmuControlClient;
class EmuProcess;
class EmuUartClient;
class LiveAudioSink;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    // used by the smoke test with a fake process and fake servers
    explicit MainWindow(EmuProcess* process, QWidget* parent = nullptr);
    ~MainWindow() override;

    void attachToHost(const QString& host, quint16 uartPort, quint16 controlPort);

protected:
    void closeEvent(QCloseEvent* event) override;

private slots:
    void onStartClicked();
    void onStopClicked();
    void onAttachClicked();
    void onSetupClicked();
    void onResetClicked();
    void onEnLowClicked();
    void onEnHighClicked();
    void onScreenshotClicked();
    void onSaveLogClicked();
    void onZoomChanged(int index);
    void onFocusModeToggled(bool on);
    void onAlwaysOnTopToggled(bool on);
    void onLayoutPresetChanged(int index);
    void onMacroResetReady();
    void onMacroTapCenter();
    void onMacroBattery();
    void onTapReleaseTimeout();
    void onReadyTimeout();
    void onControlConnected(bool connected);
    void onControlStatus(const QString& text);
    void onControlError(const QString& text);
    void onControlStalled(const QString& reason);
    void onControlReply();
    void onControlCommandReply(const QString& command, const QString& reply);
    void onFirstPaintTimed(double ms);
    void onBatteryVoltageRequested(int mv);
    void onBatteryLoadRequested(int ma);
    void onBatteryResistanceRequested(int mohm);
    void onAudioToneRequested(int hz);
    void onAudioMicMuteRequested(bool muted);
    void onStateTimeout();
    void onFrameUpdate(const FrameUpdate& update);
    void onFrameTiming(double ms, double decodeMs, int firstRow, int rowCount);
    void onPingMeasured(double ms);
    void onUartConnected(bool connected);
    void onUartLine(const QString& line);
    void onEmuRunning(bool running);
    void onEmuStopping(bool stopping);
    void onEmuOutput(const QString& line);
    void onTouchDown(int x, int y);
    void onTouchMove(int x, int y);
    void onTouchUp();
    void onHoverPosition(int x, int y);

private:
    enum class SessionState { Stopped, Starting, Connected, Stalled, Stopping, Failed };

    void setupUi();
    void restoreWindowLayout();
    void saveWindowLayout();
    void applyLayoutPreset(LayoutPreset preset);
    void setupWorkers();
    void connectClients(const QString& host, quint16 uartPort, quint16 controlPort);
    void disconnectClients();
    void sendControl(const QString& command);
    void appendLogLine(const QString& line, bool system = false);
    void updateActions();
    void updateConnectionLabel();
    void resetRunLabels();
    void clearRunState();
    void setState(SessionState state);
    void maybeFinishClose();
    void requestBatteryState();
    void requestLedState();
    void requestAudioState();
    void startEmulator();
    void finishRunFolderCheck(QProcess* probe, bool cancel);
    void cancelRunFolderCheck();
    void showRunFolderCheckError();
    bool processRunning() const;
    bool checkEspEmu(const QString& distro);
    void showRunFilesMessage(const QString& message);

    Settings m_settings;

    EmuProcess* m_process = nullptr;
    QThread* m_controlThread = nullptr;
    EmuControlClient* m_control = nullptr;
    QThread* m_uartThread = nullptr;
    EmuUartClient* m_uart = nullptr;

    DisplayCanvas* m_canvas = nullptr;
    LiveAudioSink* m_liveAudio = nullptr;
    QPlainTextEdit* m_log = nullptr;
    QDockWidget* m_logDock = nullptr;
    QCheckBox* m_pauseBox = nullptr;
    AudioDock* m_audioDock = nullptr;
    BatteryDock* m_batteryDock = nullptr;
    LedDock* m_ledDock = nullptr;
    RadioDock* m_radioDock = nullptr;
    SdCardDock* m_sdDock = nullptr;

    QAction* m_startAction = nullptr;
    QAction* m_stopAction = nullptr;
    QAction* m_attachAction = nullptr;
    QAction* m_setupAction = nullptr;
    QAction* m_resetAction = nullptr;
    QAction* m_enLowAction = nullptr;
    QAction* m_enHighAction = nullptr;
    QAction* m_screenshotAction = nullptr;
    QComboBox* m_zoomBox = nullptr;
    QComboBox* m_layoutBox = nullptr;
    QAction* m_focusAction = nullptr;
    QAction* m_onTopAction = nullptr;
    QAction* m_macroResetAction = nullptr;
    QAction* m_macroTapAction = nullptr;
    QAction* m_macroBatteryAction = nullptr;

    QLabel* m_connLabel = nullptr;
    QLabel* m_stageLabel = nullptr;
    QLabel* m_touchLabel = nullptr;
    QLabel* m_touchLatencyLabel = nullptr;
    QLabel* m_pingLabel = nullptr;
    QLabel* m_frameLabel = nullptr;
    QTimer* m_startTimer = nullptr;
    QTimer* m_startCheckTimer = nullptr;
    QTimer* m_pollTimer = nullptr;
    QProcess* m_startCheckProcess = nullptr;
    QTimer* m_tapReleaseTimer = nullptr;
    QTimer* m_readyTimer = nullptr;

    SessionState m_state = SessionState::Stopped;
    QList<bool> m_focusSavedVisible;
    QString m_audioWavPath;
    bool m_controlConnected = false;
    bool m_uartConnected = false;
    bool m_attachedMode = false;
    bool m_closing = false;
    bool m_touchPending = false;
    bool m_pingLogged = false;
    bool m_awaitingReplyAfterStall = false;
    bool m_paintLogged = false;
    bool m_waitingForReady = false;
    QElapsedTimer m_touchTimer;
    int m_frameCount = 0;
};
