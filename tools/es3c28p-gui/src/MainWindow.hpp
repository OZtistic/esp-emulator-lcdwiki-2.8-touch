#pragma once

#include <QElapsedTimer>
#include <QMainWindow>
#include <QString>

#include "FrameStore.hpp"
#include "Settings.hpp"

class QAction;
class QCheckBox;
class QCloseEvent;
class QComboBox;
class QDockWidget;
class QLabel;
class QPlainTextEdit;
class QThread;

class DisplayCanvas;
class EmuControlClient;
class EmuProcess;
class EmuUartClient;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

protected:
    void closeEvent(QCloseEvent* event) override;

private slots:
    void onStartClicked();
    void onStopClicked();
    void onAttachClicked();
    void onResetClicked();
    void onEnLowClicked();
    void onEnHighClicked();
    void onScreenshotClicked();
    void onZoomChanged(int index);
    void onControlConnected(bool connected);
    void onControlStatus(const QString& text);
    void onControlError(const QString& text);
    void onFrameUpdate(const FrameUpdate& update);
    void onFrameTiming(double ms, int firstRow, int rowCount);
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
    void setupUi();
    void setupWorkers();
    void connectClients(const QString& host, quint16 uartPort, quint16 controlPort);
    void disconnectClients();
    void sendControl(const QString& command);
    void appendLogLine(const QString& line, bool system = false);
    void updateActions();
    void updateConnectionLabel();
    void clearRunState();
    void maybeFinishClose();
    bool processRunning() const;

    Settings m_settings;

    EmuProcess* m_process = nullptr;
    QThread* m_controlThread = nullptr;
    EmuControlClient* m_control = nullptr;
    QThread* m_uartThread = nullptr;
    EmuUartClient* m_uart = nullptr;

    DisplayCanvas* m_canvas = nullptr;
    QPlainTextEdit* m_log = nullptr;
    QDockWidget* m_logDock = nullptr;
    QCheckBox* m_pauseBox = nullptr;

    QAction* m_startAction = nullptr;
    QAction* m_stopAction = nullptr;
    QAction* m_attachAction = nullptr;
    QAction* m_resetAction = nullptr;
    QAction* m_enLowAction = nullptr;
    QAction* m_enHighAction = nullptr;
    QAction* m_screenshotAction = nullptr;
    QComboBox* m_zoomBox = nullptr;

    QLabel* m_connLabel = nullptr;
    QLabel* m_stageLabel = nullptr;
    QLabel* m_touchLabel = nullptr;
    QLabel* m_touchLatencyLabel = nullptr;
    QLabel* m_pingLabel = nullptr;
    QLabel* m_frameLabel = nullptr;

    bool m_controlConnected = false;
    bool m_uartConnected = false;
    bool m_attachedMode = false;
    bool m_closing = false;
    bool m_touchPending = false;
    bool m_pingLogged = false;
    QElapsedTimer m_touchTimer;
    int m_frameCount = 0;
};
