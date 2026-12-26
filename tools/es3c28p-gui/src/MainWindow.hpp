#pragma once

#include <QElapsedTimer>
#include <QMainWindow>
#include <QString>

#include "FirmwareLibrary.hpp"
#include "FrameStore.hpp"
#include "Settings.hpp"

class QAction;
class QCloseEvent;
class QLabel;
class QPlainTextEdit;
class QProcess;
class QPushButton;
class QThread;
class QTimer;
class QWidget;

class AudioDock;
class BatteryDock;
class CollapsibleCard;
class DisplayCanvas;
class LedDock;
class RadioDock;
class SdCardDock;
class EmuControlClient;
class EmuProcess;
class EmuUartClient;
class LiveAudioSink;
class WireOverlay;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    // used by the smoke test with a fake process and fake servers
    explicit MainWindow(EmuProcess* process, QWidget* parent = nullptr);
    ~MainWindow() override;

    void attachToHost(const QString& host, quint16 uartPort, quint16 controlPort);
    bool selectFirmware(const QString& id);

protected:
    void closeEvent(QCloseEvent* event) override;

private slots:
    void onStartClicked();
    void onStopClicked();
    void onAttachClicked();
    void onSetupClicked();
    void onFirmwareClicked();
    void startFirmwareSwap();
    void swapFirmwareNow();
    void onResetClicked();
    void onEnLowClicked();
    void onEnHighClicked();
    void onScreenshotClicked();
    void onSaveLogClicked();
    void onAlwaysOnTopToggled(bool on);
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
    void onBatteryPowerRequested(bool usbPower);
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
    void setupWorkers();
    void connectClients(const QString& host, quint16 uartPort, quint16 controlPort);
    void disconnectClients();
    void sendControl(const QString& command);
    void appendLogLine(const QString& line, bool system = false);
    void updateActions();
    void updateConnectionLabel();
    void resetRunLabels();
    void updateTouchSummary();
    void clearRunState();
    void clearBatteryWire(bool suppressReadback);
    void setState(SessionState state);
    void maybeFinishClose();
    void requestBatteryState();
    void resendBatterySettings();
    void requestLedState();
    void requestAudioState();
    void updateFirmwareLabel();
    void updateSdCardInfo();
    void readRunFolderCardSizeForAttach();
    void tryStartPendingSwap();
    bool validateSelectedFirmware();
    bool showFirmwareMessage(const QString& message, bool offerClearElf = false);
    void startEmulator(bool hasElf);
    void finishRunFolderCheck(QProcess* probe, bool cancel);
    void cancelRunFolderCheck();
    void showRunFolderCheckError(const QString& details);
    bool processRunning() const;
    void showRunFilesMessage(const QString& message);

    Settings m_settings;
    FirmwareLibrary m_firmware;

    EmuProcess* m_process = nullptr;
    QThread* m_controlThread = nullptr;
    EmuControlClient* m_control = nullptr;
    QThread* m_uartThread = nullptr;
    EmuUartClient* m_uart = nullptr;

    DisplayCanvas* m_canvas = nullptr;
    LiveAudioSink* m_liveAudio = nullptr;
    QPlainTextEdit* m_log = nullptr;
    QPushButton* m_pauseButton = nullptr;
    QLabel* m_lastLineLabel = nullptr;
    AudioDock* m_audioDock = nullptr;
    BatteryDock* m_batteryDock = nullptr;
    LedDock* m_ledDock = nullptr;
    RadioDock* m_radioDock = nullptr;
    SdCardDock* m_sdDock = nullptr;
    CollapsibleCard* m_displayCard = nullptr;
    CollapsibleCard* m_touchCard = nullptr;
    QLabel* m_displayNote = nullptr;
    QLabel* m_touchNote = nullptr;
    QWidget* m_boardBody = nullptr;
    WireOverlay* m_wires = nullptr;
    QPushButton* m_zoomFit = nullptr;
    QPushButton* m_zoomOne = nullptr;
    QPushButton* m_zoomTwo = nullptr;

    QAction* m_startAction = nullptr;
    QAction* m_stopAction = nullptr;
    QAction* m_attachAction = nullptr;
    QAction* m_setupAction = nullptr;
    QAction* m_firmwareAction = nullptr;
    QAction* m_resetAction = nullptr;
    QAction* m_enLowAction = nullptr;
    QAction* m_enHighAction = nullptr;
    QAction* m_screenshotAction = nullptr;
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
    QString m_audioWavPath;
    bool m_controlConnected = false;
    bool m_uartConnected = false;
    bool m_attachedMode = false;
    bool m_swapPending = false;
    bool m_swapStartPending = false;
    bool m_batteryWireSuppressed = false;
    bool m_closing = false;
    bool m_touchPending = false;
    bool m_pingLogged = false;
    bool m_awaitingReplyAfterStall = false;
    bool m_paintLogged = false;
    bool m_waitingForReady = false;
    int m_attachCardSizeRequest = 0;
    QElapsedTimer m_touchTimer;
    QString m_touchPoint;
    double m_touchLatencyMs = -1.0;
    int m_frameWidth = 240;
    int m_frameHeight = 320;
    int m_frameCount = 0;
};
