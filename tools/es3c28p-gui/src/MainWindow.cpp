#include "MainWindow.hpp"

#include <QAbstractItemView>
#include <QAction>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QListWidget>
#include <QMessageBox>
#include <QMenu>
#include <QMetaObject>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTextOption>
#include <QThread>
#include <QToolButton>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>

#include "AudioDock.hpp"
#include "AudioState.hpp"
#include "BatteryDock.hpp"
#include "BatteryState.hpp"
#include "LedDock.hpp"
#include "LedState.hpp"
#include "LiveAudio.hpp"
#include "LogSave.hpp"
#include "LogStyle.hpp"
#include "Macros.hpp"
#include "RadioDock.hpp"
#include "RunFiles.hpp"
#include "SdCardDock.hpp"
#include "DisplayCanvas.hpp"
#include "EmuControlClient.hpp"
#include "EmuProcess.hpp"
#include "EmuProcessCommand.hpp"
#include "EmuUartClient.hpp"

namespace {

QString findRepoRoot() {
    QDir dir(QCoreApplication::applicationDirPath());
    for (int i = 0; i < 8; ++i) {
        if (QFileInfo::exists(dir.filePath(
                QStringLiteral("examples/boards/lcdwiki_es3c28p/board.json")))) {
            return dir.absolutePath();
        }
        if (!dir.cdUp()) {
            break;
        }
    }
    return {};
}

} // namespace

MainWindow::MainWindow(QWidget* parent) : MainWindow(static_cast<EmuProcess*>(nullptr), parent) {}

MainWindow::MainWindow(EmuProcess* process, QWidget* parent)
    : QMainWindow(parent), m_process(process ? process : new EmuProcess(this)) {
    if (process) {
        process->setParent(this);
    }
    m_settings.load();
    setupUi();
    m_liveAudio = new LiveAudioSink(this);
    connect(m_liveAudio, &LiveAudioSink::logMessage, this,
            [this](const QString& line) {
                appendLogLine(QStringLiteral("[gui] ") + line, true);
            });
    connect(m_liveAudio, &LiveAudioSink::statusChanged, m_audioDock,
            &AudioDock::setLiveStatus);
    restoreWindowLayout();
    setupWorkers();
    m_startTimer = new QTimer(this);
    m_startTimer->setSingleShot(true);
    connect(m_startTimer, &QTimer::timeout, this, &MainWindow::onStateTimeout);
    m_startCheckTimer = new QTimer(this);
    m_startCheckTimer->setSingleShot(true);
    connect(m_startCheckTimer, &QTimer::timeout, this, [this] {
        if (!m_startCheckProcess) {
            return;
        }
        finishRunFolderCheck(m_startCheckProcess, true);
        updateConnectionLabel();
        updateActions();
        showRunFolderCheckError();
    });
    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(500);
    connect(m_pollTimer, &QTimer::timeout, this, [this] {
        requestBatteryState();
        requestLedState();
        requestAudioState();
    });
    m_tapReleaseTimer = new QTimer(this);
    m_tapReleaseTimer->setSingleShot(true);
    m_tapReleaseTimer->setInterval(80);
    connect(m_tapReleaseTimer, &QTimer::timeout, this, &MainWindow::onTapReleaseTimeout);
    m_readyTimer = new QTimer(this);
    m_readyTimer->setSingleShot(true);
    m_readyTimer->setInterval(15000);
    connect(m_readyTimer, &QTimer::timeout, this, &MainWindow::onReadyTimeout);
    connect(m_process, &EmuProcess::runningChanged, this, &MainWindow::onEmuRunning);
    connect(m_process, &EmuProcess::stoppingChanged, this, &MainWindow::onEmuStopping);
    connect(m_process, &EmuProcess::outputLine, this, &MainWindow::onEmuOutput);
    clearRunState();
    updateConnectionLabel();
    updateActions();
}

MainWindow::~MainWindow() {
    if (m_liveAudio) {
        m_liveAudio->stop();
    }
    if (!m_audioWavPath.isEmpty()) {
        QFile::remove(m_audioWavPath);
    }
    cancelRunFolderCheck();
    if (m_control) {
        QMetaObject::invokeMethod(
            m_control, [client = m_control] { client->disconnectFromHost(); },
            Qt::BlockingQueuedConnection);
    }
    if (m_uart) {
        QMetaObject::invokeMethod(
            m_uart, [client = m_uart] { client->disconnectFromHost(); },
            Qt::BlockingQueuedConnection);
    }
    if (m_controlThread) {
        m_controlThread->quit();
        m_controlThread->wait();
    }
    if (m_uartThread) {
        m_uartThread->quit();
        m_uartThread->wait();
    }
}

void MainWindow::closeEvent(QCloseEvent* event) {
    cancelRunFolderCheck();
    if (m_startTimer) {
        m_startTimer->stop();
    }
    if (m_process && m_process->isActive()) {
        m_closing = true;
        if (m_process->isRunning() && !m_process->isStopping()) {
            disconnectClients();
            m_process->stop();
        }
        updateConnectionLabel();
        updateActions();
        event->ignore();
        return;
    }
    m_closing = false;
    disconnectClients();
    saveWindowLayout();
    event->accept();
}

void MainWindow::setupUi() {
    setWindowTitle(tr("ES3C28P Emulator"));
    m_canvas = new DisplayCanvas(this);
    QWidget* screenStage = new QWidget(this);
    QVBoxLayout* screenLayout = new QVBoxLayout(screenStage);
    screenLayout->setContentsMargins(0, 0, 0, 0);
    screenLayout->setSpacing(0);
    screenLayout->addWidget(m_canvas, 1);
    QHBoxLayout* screenBar = new QHBoxLayout();
    screenBar->setContentsMargins(0, 6, 0, 8);
    screenBar->addStretch(1);
    QPushButton* landscapeButton = new QPushButton(screenStage);
    landscapeButton->setObjectName(QStringLiteral("LandscapeButton"));
    landscapeButton->setCheckable(true);
    landscapeButton->setAutoDefault(false);
    landscapeButton->setFocusPolicy(Qt::NoFocus);
    const auto updateLandscapeButton = [landscapeButton](bool on) {
        landscapeButton->setText(on ? tr("Back to portrait") : tr("Rotate to landscape"));
        landscapeButton->setToolTip(
            on ? tr("Turn the picture 90 degrees clockwise back to portrait (240 x 320).")
               : tr("Turn the picture 90 degrees anticlockwise to landscape (320 x 240)."));
    };
    updateLandscapeButton(false);
    screenBar->addWidget(landscapeButton);
    screenBar->addStretch(1);
    screenLayout->addLayout(screenBar);
    setCentralWidget(screenStage);
    connect(landscapeButton, &QPushButton::toggled, this, [this, updateLandscapeButton](bool on) {
        m_canvas->setLandscape(on);
        updateLandscapeButton(on);
    });

    QToolBar* toolbar = addToolBar(tr("Main"));
    toolbar->setObjectName(QStringLiteral("MainToolBar"));
    toolbar->setMovable(false);
    toolbar->setToolButtonStyle(Qt::ToolButtonTextOnly);

    m_startAction = toolbar->addAction(tr("Start"));
    m_startAction->setObjectName(QStringLiteral("StartAction"));
    m_startAction->setToolTip(tr("Start the emulator in WSL and connect."));
    m_stopAction = toolbar->addAction(tr("Stop"));
    m_stopAction->setObjectName(QStringLiteral("StopAction"));
    m_stopAction->setToolTip(tr("Stop the local emulator and disconnect."));
    toolbar->addSeparator();
    m_setupAction = toolbar->addAction(tr("Setup..."));
    m_setupAction->setObjectName(QStringLiteral("SetupAction"));
    m_setupAction->setToolTip(tr("Edit the WSL connection, card image, and files to copy."));
    m_attachAction = toolbar->addAction(tr("Attach..."));
    m_attachAction->setObjectName(QStringLiteral("AttachAction"));
    m_attachAction->setToolTip(tr("Connect to an emulator that is already running."));
    toolbar->addSeparator();
    m_resetAction = toolbar->addAction(tr("Reset chip"));
    m_resetAction->setObjectName(QStringLiteral("ResetChipAction"));
    m_resetAction->setToolTip(tr("Reset the chip. The firmware starts again."));

    m_enLowAction = new QAction(tr("EN low"), this);
    m_enLowAction->setObjectName(QStringLiteral("EnLowAction"));
    m_enLowAction->setToolTip(tr("Drive the chip enable pin low. The chip stays in reset."));
    m_enHighAction = new QAction(tr("EN high"), this);
    m_enHighAction->setObjectName(QStringLiteral("EnHighAction"));
    m_enHighAction->setToolTip(tr("Drive the chip enable pin high. The chip runs."));
    m_macroResetAction = new QAction(tr("Reset + ready"), this);
    m_macroResetAction->setObjectName(QStringLiteral("MacroResetReadyAction"));
    m_macroResetAction->setToolTip(tr("Reset the chip and wait for the STAGE: ready line."));
    m_macroTapAction = new QAction(tr("Tap center"), this);
    m_macroTapAction->setObjectName(QStringLiteral("MacroTapCenterAction"));
    m_macroTapAction->setToolTip(tr("Send a touch tap at panel point 120, 160."));
    m_macroBatteryAction = new QAction(tr("Battery 3.6 V"), this);
    m_macroBatteryAction->setObjectName(QStringLiteral("MacroBatteryAction"));
    m_macroBatteryAction->setToolTip(tr("Set the battery rest voltage to 3.60 V and read it back."));
    QToolButton* testToolsButton = new QToolButton(toolbar);
    testToolsButton->setObjectName(QStringLiteral("TestToolsButton"));
    testToolsButton->setText(tr("Test tools"));
    testToolsButton->setToolTip(tr("Chip pin and quick test actions."));
    testToolsButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    testToolsButton->setPopupMode(QToolButton::InstantPopup);
    testToolsButton->setFocusPolicy(Qt::NoFocus);
    QMenu* testToolsMenu = new QMenu(testToolsButton);
    testToolsMenu->setObjectName(QStringLiteral("TestToolsMenu"));
    testToolsMenu->addAction(m_enLowAction);
    testToolsMenu->addAction(m_enHighAction);
    testToolsMenu->addSeparator();
    testToolsMenu->addAction(m_macroResetAction);
    testToolsMenu->addAction(m_macroTapAction);
    testToolsMenu->addAction(m_macroBatteryAction);
    testToolsButton->setMenu(testToolsMenu);
    toolbar->addWidget(testToolsButton);
    toolbar->addSeparator();

    m_screenshotAction = toolbar->addAction(tr("Save screen PNG..."));
    m_screenshotAction->setObjectName(QStringLiteral("ScreenshotAction"));
    m_screenshotAction->setToolTip(
        tr("Save the screen as a PNG image in the shown orientation."));
    toolbar->addSeparator();
    QLabel* zoomLabel = new QLabel(tr(" Zoom: "), toolbar);
    toolbar->addWidget(zoomLabel);
    m_zoomBox = new QComboBox(toolbar);
    m_zoomBox->setObjectName(QStringLiteral("ZoomBox"));
    m_zoomBox->setToolTip(tr("How large to show the screen: Fit, 1x, or 2x."));
    m_zoomBox->addItem(tr("Fit"), int(DisplayCanvas::Zoom::Fit));
    m_zoomBox->addItem(QStringLiteral("1x"), int(DisplayCanvas::Zoom::One));
    m_zoomBox->addItem(QStringLiteral("2x"), int(DisplayCanvas::Zoom::Two));
    m_zoomBox->setFocusPolicy(Qt::NoFocus);
    toolbar->addWidget(m_zoomBox);
    toolbar->addSeparator();
    QLabel* layoutLabel = new QLabel(tr(" Layout: "), toolbar);
    toolbar->addWidget(layoutLabel);
    m_layoutBox = new QComboBox(toolbar);
    m_layoutBox->setObjectName(QStringLiteral("LayoutPresetBox"));
    m_layoutBox->setToolTip(
        tr("Which panels to show: screen only, demo panels (log and battery), or all panels."));
    m_layoutBox->addItem(tr("Screen only"), int(LayoutPreset::DeviceOnly));
    m_layoutBox->addItem(tr("Demo panels"), int(LayoutPreset::Demo));
    m_layoutBox->addItem(tr("All panels"), int(LayoutPreset::All));
    m_layoutBox->setCurrentIndex(m_layoutBox->findData(int(LayoutPreset::Demo)));
    m_layoutBox->setFocusPolicy(Qt::NoFocus);
    toolbar->addWidget(m_layoutBox);
    m_focusAction = toolbar->addAction(tr("Focus mode"));
    m_focusAction->setObjectName(QStringLiteral("FocusAction"));
    m_focusAction->setCheckable(true);
    m_focusAction->setToolTip(tr("Hide all panels so only the screen shows. Click again to show them."));
    m_onTopAction = toolbar->addAction(tr("Always on top"));
    m_onTopAction->setObjectName(QStringLiteral("AlwaysOnTopAction"));
    m_onTopAction->setCheckable(true);
    m_onTopAction->setToolTip(tr("Keep the window above other windows."));

    m_log = new QPlainTextEdit(this);
    m_log->setToolTip(tr("UART log from the firmware and the app."));
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(5000);
    // Wrap only on screen. The stored lines and saved text stay unchanged.
    m_log->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    m_log->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    QFont mono(QStringLiteral("Consolas"));
    mono.setStyleHint(QFont::Monospace);
    mono.setPointSize(9);
    m_log->setFont(mono);

    QWidget* logPanel = new QWidget(this);
    QVBoxLayout* logLayout = new QVBoxLayout(logPanel);
    logLayout->setContentsMargins(4, 4, 4, 4);
    logLayout->setSpacing(4);
    QHBoxLayout* logBar = new QHBoxLayout();
    m_pauseBox = new QCheckBox(tr("Pause log"), logPanel);
    m_pauseBox->setToolTip(tr("Stop new firmware log lines on screen. App messages still show."));
    QPushButton* clearButton = new QPushButton(tr("Clear"), logPanel);
    clearButton->setAutoDefault(false);
    clearButton->setToolTip(tr("Remove all log lines."));
    QPushButton* saveLogButton = new QPushButton(tr("Save..."), logPanel);
    saveLogButton->setObjectName(QStringLiteral("SaveLogButton"));
    saveLogButton->setAutoDefault(false);
    saveLogButton->setToolTip(tr("Save the UART log to a text file."));
    logBar->addWidget(m_pauseBox);
    logBar->addWidget(clearButton);
    logBar->addWidget(saveLogButton);
    logBar->addStretch(1);
    logLayout->addLayout(logBar);
    logLayout->addWidget(m_log);

    m_logDock = new QDockWidget(tr("UART log"), this);
    m_logDock->setObjectName(QStringLiteral("UartLogDock"));
    m_logDock->setAllowedAreas(Qt::AllDockWidgetAreas);
    m_logDock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);
    m_logDock->setWidget(logPanel);
    addDockWidget(Qt::BottomDockWidgetArea, m_logDock);

    m_batteryDock = new BatteryDock(this);
    addDockWidget(Qt::RightDockWidgetArea, m_batteryDock);
    m_sdDock = new SdCardDock(this);
    addDockWidget(Qt::RightDockWidgetArea, m_sdDock);
    splitDockWidget(m_batteryDock, m_sdDock, Qt::Vertical);
    m_ledDock = new LedDock(this);
    addDockWidget(Qt::RightDockWidgetArea, m_ledDock);
    splitDockWidget(m_sdDock, m_ledDock, Qt::Vertical);
    resizeDocks({m_batteryDock, m_sdDock, m_ledDock}, {230, 230, 230}, Qt::Horizontal);
    m_audioDock = new AudioDock(this);
    addDockWidget(Qt::LeftDockWidgetArea, m_audioDock);
    connect(m_audioDock, &AudioDock::toneRequested, this, &MainWindow::onAudioToneRequested);
    connect(m_audioDock, &AudioDock::micMuteRequested, this, &MainWindow::onAudioMicMuteRequested);
    m_radioDock = new RadioDock(this);
    addDockWidget(Qt::LeftDockWidgetArea, m_radioDock);
    splitDockWidget(m_audioDock, m_radioDock, Qt::Vertical);
    connect(m_batteryDock, &BatteryDock::voltageRequested, this,
            &MainWindow::onBatteryVoltageRequested);
    connect(m_batteryDock, &BatteryDock::loadRequested, this,
            &MainWindow::onBatteryLoadRequested);
    connect(m_batteryDock, &BatteryDock::resistanceRequested, this,
            &MainWindow::onBatteryResistanceRequested);

    m_connLabel = new QLabel(tr("Stopped"), this);
    m_connLabel->setObjectName(QStringLiteral("ConnectionLabel"));
    m_connLabel->setMinimumWidth(180);
    m_connLabel->setToolTip(tr("Emulator session state. Press Start to launch the emulator."));
    m_stageLabel = new QLabel(tr("Stage: -"), this);
    m_stageLabel->setObjectName(QStringLiteral("StageLabel"));
    m_stageLabel->setMinimumWidth(120);
    m_stageLabel->setToolTip(tr("Last STAGE line from the firmware, for example Stage: ready."));
    m_touchLabel = new QLabel(tr("Panel: -"), this);
    m_touchLabel->setMinimumWidth(100);
    m_touchLabel->setToolTip(tr("Last touch point on the panel, in panel pixels (240 x 320)."));
    m_touchLatencyLabel = new QLabel(tr("Touch to log: -"), this);
    m_touchLatencyLabel->setMinimumWidth(130);
    m_touchLatencyLabel->setToolTip(tr("Time from a touch to the firmware TOUCH log line."));
    m_pingLabel = new QLabel(tr("Ping: -"), this);
    m_pingLabel->setMinimumWidth(90);
    m_pingLabel->setToolTip(tr("Round-trip time for a control link ping reply."));
    m_frameLabel = new QLabel(tr("Frame: -"), this);
    m_frameLabel->setObjectName(QStringLiteral("FrameLabel"));
    m_frameLabel->setMinimumWidth(170);
    m_frameLabel->setToolTip(tr("Time and row count of the last screen frame."));

    statusBar()->addWidget(m_connLabel, 1);
    statusBar()->addPermanentWidget(m_stageLabel);
    statusBar()->addPermanentWidget(m_pingLabel);
    statusBar()->addPermanentWidget(m_frameLabel);
    statusBar()->addPermanentWidget(m_touchLabel);
    statusBar()->addPermanentWidget(m_touchLatencyLabel);

    connect(clearButton, &QPushButton::clicked, m_log, &QPlainTextEdit::clear);
    connect(saveLogButton, &QPushButton::clicked, this, &MainWindow::onSaveLogClicked);
    connect(m_startAction, &QAction::triggered, this, &MainWindow::onStartClicked);
    connect(m_stopAction, &QAction::triggered, this, &MainWindow::onStopClicked);
    connect(m_attachAction, &QAction::triggered, this, &MainWindow::onAttachClicked);
    connect(m_setupAction, &QAction::triggered, this, &MainWindow::onSetupClicked);
    connect(m_resetAction, &QAction::triggered, this, &MainWindow::onResetClicked);
    connect(m_enLowAction, &QAction::triggered, this, &MainWindow::onEnLowClicked);
    connect(m_enHighAction, &QAction::triggered, this, &MainWindow::onEnHighClicked);
    connect(m_screenshotAction, &QAction::triggered, this, &MainWindow::onScreenshotClicked);
    connect(m_zoomBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &MainWindow::onZoomChanged);
    connect(m_layoutBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &MainWindow::onLayoutPresetChanged);
    connect(m_focusAction, &QAction::toggled, this, &MainWindow::onFocusModeToggled);
    connect(m_onTopAction, &QAction::toggled, this, &MainWindow::onAlwaysOnTopToggled);
    connect(m_macroResetAction, &QAction::triggered, this, &MainWindow::onMacroResetReady);
    connect(m_macroTapAction, &QAction::triggered, this, &MainWindow::onMacroTapCenter);
    connect(m_macroBatteryAction, &QAction::triggered, this, &MainWindow::onMacroBattery);
    connect(m_canvas, &DisplayCanvas::touchDown, this, &MainWindow::onTouchDown);
    connect(m_canvas, &DisplayCanvas::touchMove, this, &MainWindow::onTouchMove);
    connect(m_canvas, &DisplayCanvas::touchUp, this, &MainWindow::onTouchUp);
    connect(m_canvas, &DisplayCanvas::hoverPosition, this, &MainWindow::onHoverPosition);

    // A calm start view: the screen, UART log, and Battery dock. A saved
    // window layout still wins when the window restores its state.
    applyLayoutPreset(LayoutPreset::Demo);

    // Wide enough for the full toolbar; narrower windows show the overflow chevron.
    resize(1020, 800);
    resizeDocks({m_logDock}, {200}, Qt::Vertical);
    m_log->setFocusPolicy(Qt::ClickFocus);
}

void MainWindow::restoreWindowLayout() {
    QSettings store;
    const QByteArray geometry =
        store.value(QStringLiteral("window/geometry")).toByteArray();
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
    }
    const QByteArray dockState =
        store.value(QStringLiteral("window/dockState")).toByteArray();
    if (!dockState.isEmpty() && restoreState(dockState) && m_layoutBox) {
        const bool logShown = m_logDock && !m_logDock->isHidden();
        const bool batteryShown = m_batteryDock && !m_batteryDock->isHidden();
        int visibleCount = logShown ? 1 : 0;
        visibleCount += batteryShown ? 1 : 0;
        QDockWidget* extraDocks[] = {m_sdDock, m_ledDock, m_audioDock, m_radioDock};
        for (QDockWidget* dock : extraDocks) {
            if (dock && !dock->isHidden()) {
                ++visibleCount;
            }
        }
        int preset = -1;
        if (visibleCount == 0) {
            preset = int(LayoutPreset::DeviceOnly);
        } else if (visibleCount == 6) {
            preset = int(LayoutPreset::All);
        } else if (visibleCount == 2 && logShown && batteryShown) {
            preset = int(LayoutPreset::Demo);
        }
        const int index = preset < 0 ? -1 : m_layoutBox->findData(preset);
        if (index >= 0) {
            const QSignalBlocker blocker(m_layoutBox);
            m_layoutBox->setCurrentIndex(index);
        }
    }
}

void MainWindow::saveWindowLayout() {
    QSettings store;
    store.setValue(QStringLiteral("window/geometry"), saveGeometry());
    store.setValue(QStringLiteral("window/dockState"), saveState());
}

void MainWindow::setupWorkers() {
    m_controlThread = new QThread(this);
    m_control = new EmuControlClient();
    m_control->moveToThread(m_controlThread);
    connect(m_controlThread, &QThread::finished, m_control, &QObject::deleteLater);
    connect(m_control, &EmuControlClient::connectedChanged, this, &MainWindow::onControlConnected);
    connect(m_control, &EmuControlClient::statusText, this, &MainWindow::onControlStatus);
    connect(m_control, &EmuControlClient::errorText, this, &MainWindow::onControlError);
    connect(m_control, &EmuControlClient::stalled, this, &MainWindow::onControlStalled);
    connect(m_control, &EmuControlClient::replyReceived, this, &MainWindow::onControlReply);
    connect(m_control, &EmuControlClient::commandReply, this, &MainWindow::onControlCommandReply);
    connect(m_control, &EmuControlClient::frameUpdate, this, &MainWindow::onFrameUpdate);
    connect(m_control, &EmuControlClient::frameTiming, this, &MainWindow::onFrameTiming);
    connect(m_control, &EmuControlClient::pingMeasured, this, &MainWindow::onPingMeasured);
    connect(m_canvas, &DisplayCanvas::firstPaintTimed, this, &MainWindow::onFirstPaintTimed);
    m_controlThread->start();

    m_uartThread = new QThread(this);
    m_uart = new EmuUartClient();
    m_uart->moveToThread(m_uartThread);
    connect(m_uartThread, &QThread::finished, m_uart, &QObject::deleteLater);
    connect(m_uart, &EmuUartClient::connectedChanged, this, &MainWindow::onUartConnected);
    connect(m_uart, &EmuUartClient::lineReceived, this, &MainWindow::onUartLine);
    m_uartThread->start();
}

void MainWindow::connectClients(const QString& host, quint16 uartPort, quint16 controlPort) {
    if (m_control) {
        QMetaObject::invokeMethod(
            m_control,
            [client = m_control, host, controlPort] { client->connectToHost(host, controlPort); },
            Qt::QueuedConnection);
    }
    if (m_uart) {
        QMetaObject::invokeMethod(
            m_uart, [client = m_uart, host, uartPort] { client->connectToHost(host, uartPort); },
            Qt::QueuedConnection);
    }
}

void MainWindow::disconnectClients() {
    if (m_control) {
        QMetaObject::invokeMethod(
            m_control, [client = m_control] { client->disconnectFromHost(); },
            Qt::QueuedConnection);
    }
    if (m_uart) {
        QMetaObject::invokeMethod(
            m_uart, [client = m_uart] { client->disconnectFromHost(); },
            Qt::QueuedConnection);
    }
}

void MainWindow::sendControl(const QString& command) {
    if (!m_controlConnected || !m_control) {
        return;
    }
    QMetaObject::invokeMethod(
        m_control, [client = m_control, command] { client->sendCommand(command); },
        Qt::QueuedConnection);
}

void MainWindow::appendLogLine(const QString& line, bool system) {
    if (!m_log) {
        return;
    }
    if (m_pauseBox->isChecked() && !system) {
        return;
    }
    QScrollBar* bar = m_log->verticalScrollBar();
    const bool atBottom = bar->value() >= bar->maximum() - 2;
    const LogLineStyle style = styleForLogLine(line, system);
    if (style.color.isEmpty()) {
        m_log->appendPlainText(line);
    } else {
        QString spanStyle = QStringLiteral("color:%1;").arg(style.color);
        if (!style.background.isEmpty()) {
            spanStyle += QStringLiteral("background-color:%1;").arg(style.background);
        }
        if (style.bold) {
            spanStyle += QStringLiteral("font-weight:bold;");
        }
        m_log->appendHtml(QStringLiteral("<span style=\"%1\">%2</span>")
                              .arg(spanStyle, line.toHtmlEscaped()));
    }
    if (atBottom) {
        bar->setValue(bar->maximum());
    }
}

bool MainWindow::processRunning() const {
    return m_process && m_process->isActive();
}

void MainWindow::updateActions() {
    const bool active = processRunning();
    const bool stopping = m_process && m_process->isStopping();
    const bool checking = m_startCheckProcess != nullptr;
    const bool idle = !active && !m_controlConnected && !m_uartConnected && !m_attachedMode;
    m_startAction->setEnabled(idle && !stopping && !checking);
    m_stopAction->setEnabled((active && !stopping) || m_controlConnected ||
                             m_uartConnected || m_attachedMode || checking);
    m_attachAction->setEnabled(!checking);
    m_setupAction->setEnabled(idle && !stopping && !checking);
    m_resetAction->setEnabled(m_controlConnected);
    m_enLowAction->setEnabled(m_controlConnected);
    m_enHighAction->setEnabled(m_controlConnected);
    m_macroResetAction->setEnabled(m_controlConnected);
    m_macroTapAction->setEnabled(m_controlConnected);
    m_macroBatteryAction->setEnabled(m_controlConnected);
    m_screenshotAction->setEnabled(m_canvas && m_canvas->hasFrame());
}

void MainWindow::setState(SessionState state) {
    m_state = state;
    updateConnectionLabel();
    updateActions();
}

void MainWindow::updateConnectionLabel() {
    if (m_startCheckProcess) {
        m_connLabel->setText(tr("Checking run files..."));
        return;
    }
    QString text;
    switch (m_state) {
    case SessionState::Stopped:
        text = tr("Stopped");
        break;
    case SessionState::Starting:
        text = m_attachedMode ? tr("Attaching...") : tr("Starting emulator...");
        break;
    case SessionState::Connected:
        if (m_controlConnected && m_uartConnected) {
            text = m_attachedMode ? tr("Connected (attached)") : tr("Connected (WSL)");
        } else if (m_controlConnected || m_uartConnected) {
            text = m_attachedMode ? tr("Connected (attached), waiting for links...")
                                  : tr("Connected, waiting for links...");
        } else {
            text = tr("Connected");
        }
        break;
    case SessionState::Stalled:
        text = tr("Stalled, retrying control...");
        break;
    case SessionState::Stopping:
        text = tr("Stopping emulator...");
        break;
    case SessionState::Failed:
        text = tr("Failed");
        break;
    }
    m_connLabel->setText(text);
}

void MainWindow::resetRunLabels() {
    m_stageLabel->setText(tr("Stage: -"));
    m_touchLabel->setText(tr("Panel: -"));
    m_touchLatencyLabel->setText(tr("Touch to log: -"));
    m_pingLabel->setText(tr("Ping: -"));
    m_frameLabel->setText(tr("Frame: -"));
}

void MainWindow::clearRunState() {
    if (m_canvas) {
        m_canvas->resetFrame();
    }
    if (m_log) {
        m_log->clear();
    }
    resetRunLabels();
    m_pollTimer->stop();
    if (m_batteryDock) {
        m_batteryDock->reset();
    }
    if (m_ledDock) {
        m_ledDock->reset();
    }
    if (m_liveAudio) {
        m_liveAudio->stop();
    }
    m_audioDock->reset();
    m_radioDock->reset();
    if (m_sdDock) {
        m_sdDock->reset();
    }
    if (m_tapReleaseTimer) {
        m_tapReleaseTimer->stop();
    }
    if (m_readyTimer) {
        m_readyTimer->stop();
    }
    m_touchPending = false;
    m_waitingForReady = false;
    m_pingLogged = false;
    m_paintLogged = false;
    m_awaitingReplyAfterStall = false;
    m_frameCount = 0;
}

void MainWindow::startEmulator() {
    m_attachedMode = false;
    clearRunState();
    m_radioDock->setBleLaunchState(m_settings.bleBackendLabel(), tr("ELF passed"));
    m_audioWavPath = QDir(QDir::tempPath())
                         .filePath(QStringLiteral("es3c28p-gui-audio-%1.wav")
                                       .arg(QCoreApplication::applicationPid()));
    QFile::remove(m_audioWavPath);
    if (m_liveAudio) {
        m_liveAudio->start(m_audioWavPath);
    }
    setState(SessionState::Starting);
    m_startTimer->start(15000);
    m_process->start(m_settings.wslDistro, m_settings.runFolder, m_settings.uartPort,
                     m_settings.controlPort, m_audioWavPath, m_settings.bleHciBackend());
    connectClients(QStringLiteral("127.0.0.1"), m_settings.uartPort, m_settings.controlPort);
}

void MainWindow::onStartClicked() {
    if (processRunning() || m_controlConnected || m_uartConnected || m_attachedMode ||
        m_startCheckProcess) {
        return;
    }
    const QString distro = m_settings.wslDistro.trimmed();
    const QString runFolder = m_settings.runFolder.trimmed();
    if (distro.isEmpty() || runFolder.isEmpty()) {
        showRunFilesMessage(tr("Set the WSL distro and run folder in Setup."));
        return;
    }
    if (!m_process->needsRunFolderCheck()) {
        startEmulator();
        return;
    }
    const QList<SetupFile> files = setupRunFiles(findRepoRoot(), m_settings.cardImage);
    const QString script = runFolderCheckScript(runFolder, files);
    QProcess* probe = new QProcess(this);
    m_startCheckProcess = probe;
    connect(probe, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, probe](int exitCode, QProcess::ExitStatus exitStatus) {
                if (m_startCheckProcess != probe) {
                    return;
                }
                const QByteArray output = probe->readAllStandardOutput();
                const bool ok = exitStatus == QProcess::NormalExit && exitCode == 0;
                finishRunFolderCheck(probe, false);
                updateConnectionLabel();
                updateActions();
                if (!ok) {
                    showRunFolderCheckError();
                    return;
                }
                const QStringList missing =
                    parseMissingRunFiles(QString::fromLocal8Bit(output));
                if (!missing.isEmpty()) {
                    showRunFilesMessage(
                        tr("The run folder is missing these files:\n%1\n\n"
                           "Use Setup to copy the files.")
                            .arg(missing.join(QLatin1Char('\n'))));
                    return;
                }
                startEmulator();
            });
    connect(probe, &QProcess::errorOccurred, this,
            [this, probe](QProcess::ProcessError error) {
                if (m_startCheckProcess != probe || error != QProcess::FailedToStart) {
                    return;
                }
                finishRunFolderCheck(probe, false);
                updateConnectionLabel();
                updateActions();
                showRunFolderCheckError();
            });
    updateConnectionLabel();
    updateActions();
    m_startCheckTimer->start(15000);
    probe->start(QStringLiteral("wsl.exe"),
                 EmuProcessCommand::wslArguments(distro, script));
}

void MainWindow::finishRunFolderCheck(QProcess* probe, bool cancel) {
    m_startCheckTimer->stop();
    m_startCheckProcess = nullptr;
    if (cancel) {
        probe->disconnect(this);
        if (probe->state() != QProcess::NotRunning) {
            probe->kill();
            probe->waitForFinished(500);
        }
    }
    probe->deleteLater();
}

void MainWindow::cancelRunFolderCheck() {
    if (m_startCheckProcess) {
        finishRunFolderCheck(m_startCheckProcess, true);
    }
}

void MainWindow::onStopClicked() {
    resetRunLabels();
    m_radioDock->reset();
    if (m_startCheckProcess) {
        cancelRunFolderCheck();
        setState(SessionState::Stopped);
        return;
    }
    m_startTimer->stop();
    m_attachedMode = false;
    if (m_liveAudio) {
        m_liveAudio->stop();
    }
    disconnectClients();
    if (m_process && m_process->isRunning()) {
        m_process->stop();
    } else if (m_process && !m_process->isStopping()) {
        setState(SessionState::Stopped);
    } else {
        updateConnectionLabel();
        updateActions();
    }
}

void MainWindow::onAttachClicked() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Attach to running emulator"));
    QVBoxLayout* dialogLayout = new QVBoxLayout(&dialog);
    QLabel* help = new QLabel(
        tr("Connect to an emulator that is already running. Keep the default ports "
           "when it runs on this computer."),
        &dialog);
    help->setWordWrap(true);
    dialogLayout->addWidget(help);
    QFormLayout* layout = new QFormLayout();
    dialogLayout->addLayout(layout);
    QLineEdit* hostEdit = new QLineEdit(m_settings.host, &dialog);
    hostEdit->setToolTip(tr("Host name or IP address of the running emulator."));
    QSpinBox* uartSpin = new QSpinBox(&dialog);
    uartSpin->setToolTip(tr("TCP port for the firmware log text (default 5555)."));
    QSpinBox* controlSpin = new QSpinBox(&dialog);
    controlSpin->setToolTip(tr("TCP port for emulator control commands (default 5556)."));
    uartSpin->setRange(1, 65535);
    controlSpin->setRange(1, 65535);
    uartSpin->setValue(m_settings.uartPort);
    controlSpin->setValue(m_settings.controlPort);
    layout->addRow(tr("Host"), hostEdit);
    layout->addRow(tr("UART log port"), uartSpin);
    layout->addRow(tr("Control port"), controlSpin);
    QDialogButtonBox* buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialogLayout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    attachToHost(hostEdit->text(), quint16(uartSpin->value()), quint16(controlSpin->value()));
}

void MainWindow::attachToHost(const QString& host, quint16 uartPort, quint16 controlPort) {
    m_settings.host = host.trimmed();
    if (m_settings.host.isEmpty()) {
        m_settings.host = QStringLiteral("127.0.0.1");
    }
    m_settings.uartPort = uartPort;
    m_settings.controlPort = controlPort;
    m_settings.save();

    m_attachedMode = true;
    if (processRunning()) {
        m_process->stop();
    }
    disconnectClients();
    clearRunState();
    connectClients(m_settings.host, m_settings.uartPort, m_settings.controlPort);
    setState(SessionState::Starting);
    m_startTimer->start(15000);
}

void MainWindow::onSetupClicked() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Emulator setup"));
    dialog.resize(680, 740);
    QVBoxLayout* rootLayout = new QVBoxLayout(&dialog);

    QGroupBox* connectionBox = new QGroupBox(tr("Connection"), &dialog);
    QFormLayout* connectionLayout = new QFormLayout(connectionBox);
    QLineEdit* distroEdit = new QLineEdit(m_settings.wslDistro, connectionBox);
    distroEdit->setToolTip(tr("Name of the WSL distribution that runs esp-emu, for example Debian."));
    QLineEdit* folderEdit = new QLineEdit(m_settings.runFolder, connectionBox);
    folderEdit->setToolTip(tr("Folder in WSL where Start copies and runs the files."));
    QLineEdit* cardEdit = new QLineEdit(m_settings.cardImage, connectionBox);
    cardEdit->setPlaceholderText(tr("Optional: repo card.img"));
    cardEdit->setToolTip(tr("Optional FAT card image. Leave empty to use the repo card.img."));
    QComboBox* bleCombo = new QComboBox(connectionBox);
    bleCombo->setToolTip(tr("Bluetooth controller backend used by the emulator."));
    bleCombo->addItem(tr("Built-in virtual controller"), int(BleController::Builtin));
    bleCombo->addItem(tr("External controller (TCP)"), int(BleController::ExternalTcp));
    bleCombo->addItem(tr("External Linux adapter"), int(BleController::ExternalAdapter));
    const int bleIndex = bleCombo->findData(int(m_settings.bleController));
    bleCombo->setCurrentIndex(bleIndex >= 0 ? bleIndex : 0);
    QLineEdit* bleHostEdit = new QLineEdit(m_settings.bleHost, connectionBox);
    bleHostEdit->setPlaceholderText(QStringLiteral("127.0.0.1"));
    bleHostEdit->setToolTip(tr("Host name or IP address of the external Bluetooth controller."));
    QSpinBox* blePortSpin = new QSpinBox(connectionBox);
    blePortSpin->setRange(1, 65535);
    blePortSpin->setValue(m_settings.blePort == 0 ? 9544 : m_settings.blePort);
    blePortSpin->setToolTip(tr("TCP port of the external Bluetooth controller."));
    QLineEdit* bleAdapterEdit = new QLineEdit(m_settings.bleAdapter, connectionBox);
    bleAdapterEdit->setPlaceholderText(QStringLiteral("hci0"));
    bleAdapterEdit->setToolTip(tr("Linux adapter name for the external Bluetooth adapter."));
    QWidget* bleTcpRow = new QWidget(connectionBox);
    QHBoxLayout* bleTcpLayout = new QHBoxLayout(bleTcpRow);
    bleTcpLayout->setContentsMargins(0, 0, 0, 0);
    bleTcpLayout->addWidget(bleHostEdit, 1);
    bleTcpLayout->addWidget(new QLabel(QStringLiteral(":"), bleTcpRow));
    bleTcpLayout->addWidget(blePortSpin);
    const auto updateBleFields = [&]() {
        const int mode = bleCombo->currentData().toInt();
        bleTcpRow->setEnabled(mode == int(BleController::ExternalTcp));
        bleAdapterEdit->setEnabled(mode == int(BleController::ExternalAdapter));
    };
    connect(bleCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), &dialog,
            [&](int) { updateBleFields(); });
    updateBleFields();
    QPushButton* cardBrowse = new QPushButton(tr("Browse..."), connectionBox);
    cardBrowse->setAutoDefault(false);
    cardBrowse->setToolTip(tr("Choose a FAT card image file."));
    QWidget* cardRow = new QWidget(connectionBox);
    QHBoxLayout* cardLayout = new QHBoxLayout(cardRow);
    cardLayout->setContentsMargins(0, 0, 0, 0);
    cardLayout->addWidget(cardEdit, 1);
    cardLayout->addWidget(cardBrowse);
    connectionLayout->addRow(tr("WSL distro"), distroEdit);
    connectionLayout->addRow(tr("Run folder"), folderEdit);
    connectionLayout->addRow(tr("Card image"), cardRow);
    connectionLayout->addRow(tr("Bluetooth controller"), bleCombo);
    connectionLayout->addRow(tr("Bluetooth TCP host:port"), bleTcpRow);
    connectionLayout->addRow(tr("Bluetooth adapter"), bleAdapterEdit);
    rootLayout->addWidget(connectionBox);

    QGroupBox* filesBox = new QGroupBox(tr("Run files"), &dialog);
    QVBoxLayout* filesLayout = new QVBoxLayout(filesBox);
    QLabel* filesLabel = new QLabel(tr("Files to copy"), filesBox);
    filesLayout->addWidget(filesLabel);
    QListWidget* fileList = new QListWidget(filesBox);
    fileList->setSelectionMode(QAbstractItemView::NoSelection);
    fileList->setFocusPolicy(Qt::NoFocus);
    fileList->setMaximumHeight(190);
    fileList->setToolTip(tr("Source files for the run folder. Hover a row to see its path."));
    filesLayout->addWidget(fileList);
    QLabel* fileSummary = new QLabel(filesBox);
    fileSummary->setWordWrap(true);
    filesLayout->addWidget(fileSummary);

    QLabel* status = new QLabel(
        tr("Press Check and copy files to check esp-emu and fill the run folder before Start."),
        filesBox);
    status->setWordWrap(true);
    status->setToolTip(tr("Result of the last file check and copy."));
    QPushButton* copyCheckButton = new QPushButton(tr("Check and copy files"), filesBox);
    copyCheckButton->setObjectName(QStringLiteral("SetupCheckAndCopyButton"));
    copyCheckButton->setAutoDefault(false);
    copyCheckButton->setToolTip(
        tr("Copy the run files to the run folder, then check that esp-emu is installed in WSL."));
    QHBoxLayout* actionRow = new QHBoxLayout();
    actionRow->addWidget(copyCheckButton);
    actionRow->addStretch(1);
    filesLayout->addLayout(actionRow);
    filesLayout->addWidget(status);
    rootLayout->addWidget(filesBox);
    rootLayout->addStretch(1);
    QDialogButtonBox* buttons =
        new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    rootLayout->addWidget(buttons);

    connect(cardBrowse, &QPushButton::clicked, &dialog, [&] {
        QString startDir = QDir(findRepoRoot())
                               .filePath(QStringLiteral("examples/boards/lcdwiki_es3c28p"));
        const QString current = cardEdit->text().trimmed();
        if (!current.isEmpty()) {
            const QFileInfo info(current);
            if (info.absoluteDir().exists()) {
                startDir = info.absolutePath();
            }
        }
        const QString path = QFileDialog::getOpenFileName(
            &dialog, tr("Choose SD card image"), startDir,
            tr("Card images (*.img);;All files (*)"));
        if (!path.isEmpty()) {
            cardEdit->setText(path);
        }
    });

    const auto updateFileChecklist = [&]() {
        const QList<SetupFile> files = setupRunFiles(findRepoRoot(), cardEdit->text().trimmed());
        fileList->clear();
        int requiredTotal = 0;
        int requiredFound = 0;
        bool haveCard = false;
        bool cardExists = false;
        bool cardRequired = false;
        for (const SetupFile& file : files) {
            QString text = file.name;
            if (file.exists) {
                text += tr(" - found");
            } else if (file.required) {
                text += tr(" - missing");
            } else {
                text += tr(" - missing (optional)");
            }
            QListWidgetItem* item = new QListWidgetItem(text, fileList);
            item->setToolTip(file.path);
            if (file.isCard) {
                haveCard = true;
                cardExists = file.exists;
                cardRequired = file.required;
            } else {
                ++requiredTotal;
                if (file.exists) {
                    ++requiredFound;
                }
            }
        }
        QString summary = tr("Required files: %1 of %2 found.")
                              .arg(requiredFound)
                              .arg(requiredTotal);
        if (haveCard) {
            if (cardExists) {
                summary += QLatin1Char(' ') + tr("Card image: found.");
            } else if (cardRequired) {
                summary += QLatin1Char(' ') + tr("Card image: missing.");
            } else {
                summary += QLatin1Char(' ') + tr("Card image: missing (optional).");
            }
        }
        fileSummary->setText(summary);
    };
    updateFileChecklist();
    connect(cardEdit, &QLineEdit::textChanged, &dialog, [&] { updateFileChecklist(); });

    const auto checkAndCopy = [&]() {
        updateFileChecklist();
        const QString distro = distroEdit->text().trimmed();
        const QString runFolder = folderEdit->text().trimmed();
        if (distro.isEmpty() || runFolder.isEmpty()) {
            status->setText(tr("Enter a WSL distro and a run folder."));
            return;
        }
        const QString selectedCard = cardEdit->text().trimmed();
        if (!selectedCard.isEmpty() && !QFileInfo(selectedCard).isFile()) {
            status->setText(tr("Card image not found: %1").arg(selectedCard));
            return;
        }
        const QList<SetupFile> files = setupRunFiles(findRepoRoot(), selectedCard);
        QStringList missing;
        QStringList optionalMissing;
        int copied = 0;
        QString script = QStringLiteral("set -e\nmkdir -p %1\n").arg(shellQuote(runFolder));
        for (const SetupFile& file : files) {
            if (!file.exists) {
                if (file.required) {
                    missing.append(file.name);
                } else {
                    optionalMissing.append(file.name);
                }
                continue;
            }
            const QString destination = runFolder + QLatin1Char('/') + file.name;
            script += QStringLiteral("cp \"$(wslpath -u %1)\" %2\n")
                          .arg(shellQuote(file.path), shellQuote(destination));
            script += QStringLiteral("test -f %1 || { echo 'missing after copy: %2' >&2; exit 1; }\n")
                          .arg(shellQuote(destination), file.name);
            ++copied;
        }
        if (!missing.isEmpty()) {
            status->setText(tr("Missing source files: %1").arg(missing.join(QStringLiteral(", "))));
            return;
        }
        script += QStringLiteral("echo copied %1 files\n").arg(copied);
        QProcess copyProcess;
        copyProcess.start(QStringLiteral("wsl.exe"),
                          EmuProcessCommand::wslArguments(distro, script));
        if (!copyProcess.waitForFinished(20000) ||
            copyProcess.exitStatus() != QProcess::NormalExit || copyProcess.exitCode() != 0) {
            copyProcess.kill();
            status->setText(tr("Copy failed or copied files are missing. Check the WSL distro and run folder."));
            return;
        }
        QString message = tr("Copied and verified %1 files to %2.")
                              .arg(copied)
                              .arg(runFolder);
        if (!optionalMissing.isEmpty()) {
            message += QLatin1Char(' ') +
                       tr("Not copied (missing): %1.")
                           .arg(optionalMissing.join(QStringLiteral(", ")));
        }
        const bool found = checkEspEmu(distro);
        message += QLatin1Char('\n') +
                   (found ? tr("esp-emu found in WSL distro '%1'.").arg(distro)
                          : tr("esp-emu not found in WSL distro '%1'.").arg(distro));
        status->setText(message);
    };
    connect(copyCheckButton, &QPushButton::clicked, &dialog, [&] { checkAndCopy(); });

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const QString distro = distroEdit->text().trimmed();
    const QString runFolder = folderEdit->text().trimmed();
    if (!distro.isEmpty()) {
        m_settings.wslDistro = distro;
    }
    if (!runFolder.isEmpty()) {
        m_settings.runFolder = runFolder;
    }
    m_settings.cardImage = cardEdit->text().trimmed();
    m_settings.bleController = static_cast<BleController>(bleCombo->currentData().toInt());
    m_settings.bleHost = bleHostEdit->text().trimmed();
    if (m_settings.bleHost.isEmpty()) {
        m_settings.bleHost = QStringLiteral("127.0.0.1");
    }
    m_settings.blePort = quint16(blePortSpin->value());
    m_settings.bleAdapter = bleAdapterEdit->text().trimmed();
    if (m_settings.bleAdapter.isEmpty()) {
        m_settings.bleAdapter = QStringLiteral("hci0");
    }
    m_settings.save();
}

void MainWindow::showRunFolderCheckError() {
    showRunFilesMessage(tr("Could not check the run folder in WSL.\n\n"
                           "Check the WSL distro and run folder in Setup."));
}

void MainWindow::showRunFilesMessage(const QString& message) {
    QMessageBox box(this);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(tr("Start check"));
    box.setTextFormat(Qt::PlainText);
    box.setText(message);
    QPushButton* setupButton = box.addButton(tr("Open Setup"), QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Close);
    box.exec();
    if (box.clickedButton() == setupButton) {
        onSetupClicked();
    }
}

bool MainWindow::checkEspEmu(const QString& distro) {
    if (distro.isEmpty()) {
        return false;
    }
    QProcess probe;
    probe.start(QStringLiteral("wsl.exe"),
                EmuProcessCommand::wslArguments(distro, QStringLiteral("command -v esp-emu")));
    if (!probe.waitForFinished(15000)) {
        probe.kill();
        probe.waitForFinished(500);
        appendLogLine(tr("[gui] esp-emu check timed out"), true);
        return false;
    }
    const QByteArray out = probe.readAllStandardOutput().trimmed();
    const QByteArray err = probe.readAllStandardError().trimmed();
    const bool ok = probe.exitStatus() == QProcess::NormalExit && probe.exitCode() == 0 &&
                    !out.isEmpty();
    if (!ok) {
        appendLogLine(tr("[gui] esp-emu check failed (exit %1): %2 %3")
                          .arg(probe.exitCode())
                          .arg(QString::fromLocal8Bit(out))
                          .arg(QString::fromLocal8Bit(err)),
                      true);
    }
    return ok;
}

void MainWindow::onResetClicked() {
    sendControl(QStringLiteral("reset"));
    appendLogLine(tr("[gui] reset"), true);
}

void MainWindow::onEnLowClicked() {
    sendControl(QStringLiteral("en low"));
    appendLogLine(tr("[gui] en low"), true);
}

void MainWindow::onEnHighClicked() {
    sendControl(QStringLiteral("en high"));
    appendLogLine(tr("[gui] en high"), true);
}

void MainWindow::onScreenshotClicked() {
    if (!m_canvas || !m_canvas->hasFrame()) {
        return;
    }
    QString dir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (dir.isEmpty()) {
        dir = QDir::homePath();
    }
    const QString defaultPath =
        QDir(dir).filePath(QStringLiteral("es3c28p-%1.png")
                               .arg(QDateTime::currentDateTime().toString(
                                   QStringLiteral("yyyyMMdd-HHmmss"))));
    QString path = QFileDialog::getSaveFileName(this, tr("Save screenshot"), defaultPath,
                                                tr("PNG image (*.png)"));
    if (path.isEmpty()) {
        return;
    }
    if (!path.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive)) {
        path += QStringLiteral(".png");
    }
    if (m_canvas->saveScreenshot(path)) {
        appendLogLine(QStringLiteral("[gui] screenshot saved: %1").arg(path), true);
    } else {
        appendLogLine(QStringLiteral("[gui] screenshot failed: %1").arg(path), true);
    }
}

void MainWindow::onSaveLogClicked() {
    if (!m_log) {
        return;
    }
    QString dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (dir.isEmpty()) {
        dir = QDir::homePath();
    }
    const QString defaultPath =
        QDir(dir).filePath(LogSave::defaultLogFileName(QDateTime::currentDateTime()));
    QString path = QFileDialog::getSaveFileName(
        this, tr("Save UART log"), defaultPath,
        tr("Log files (*.log *.txt);;All files (*)"));
    if (path.isEmpty()) {
        return;
    }
    if (QFileInfo(path).suffix().isEmpty()) {
        path += QStringLiteral(".log");
    }
    if (LogSave::writeLogFile(path, m_log->toPlainText())) {
        appendLogLine(QStringLiteral("[gui] log saved: %1").arg(path), true);
    } else {
        appendLogLine(QStringLiteral("[gui] log save failed: %1").arg(path), true);
    }
}

void MainWindow::onZoomChanged(int index) {
    if (!m_canvas || index < 0) {
        return;
    }
    m_canvas->setZoom(static_cast<DisplayCanvas::Zoom>(m_zoomBox->itemData(index).toInt()));
}

void MainWindow::onControlConnected(bool connected) {
    if (m_controlConnected == connected) {
        return;
    }
    m_controlConnected = connected;
    if (connected) {
        m_startTimer->stop();
        m_pingLabel->setText(tr("Ping: ..."));
        m_batteryDock->setConnected(true);
        m_audioDock->setConnected(true);
        m_pollTimer->start();
        requestBatteryState();
        requestLedState();
        requestAudioState();
        if (m_attachedMode && m_sdDock) {
            m_sdDock->setResetPrompt();
        }
        appendLogLine(tr("[gui] control connected"), true);
        if (!m_awaitingReplyAfterStall) {
            setState(SessionState::Connected);
        } else {
            updateConnectionLabel();
            updateActions();
        }
        return;
    }
    m_touchPending = false;
    m_waitingForReady = false;
    if (m_readyTimer) {
        m_readyTimer->stop();
    }
    m_pollTimer->stop();
    m_batteryDock->setConnected(false);
    if (m_ledDock) {
        m_ledDock->reset();
    }
    m_audioDock->setConnected(false);
    m_pingLabel->setText(tr("Ping: -"));
    appendLogLine(tr("[gui] control disconnected"), true);
    if (m_state == SessionState::Connected) {
        setState(SessionState::Stalled);
    } else {
        updateConnectionLabel();
        updateActions();
    }
}

void MainWindow::onControlStatus(const QString& text) {
    appendLogLine(QStringLiteral("[gui] ") + text, true);
}

void MainWindow::onControlError(const QString& text) {
    appendLogLine(QStringLiteral("[gui] error: ") + text, true);
}

void MainWindow::onControlStalled(const QString& reason) {
    appendLogLine(tr("[gui] control stalled: %1").arg(reason), true);
    m_awaitingReplyAfterStall = true;
    setState(SessionState::Stalled);
}

void MainWindow::onControlReply() {
    if (!m_awaitingReplyAfterStall) {
        return;
    }
    m_awaitingReplyAfterStall = false;
    if (m_controlConnected && m_state == SessionState::Stalled) {
        setState(SessionState::Connected);
    } else {
        updateConnectionLabel();
        updateActions();
    }
}

void MainWindow::onControlCommandReply(const QString& command, const QString& reply) {
    if (command == QStringLiteral("part battery state")) {
        BatteryReading reading;
        if (m_batteryDock && parseBatteryState(reply, &reading)) {
            m_batteryDock->setReadback(reading);
        }
        return;
    }
    if (command == QStringLiteral("part led state") && m_ledDock) {
        LedState state;
        if (parseLedState(reply, &state)) {
            m_ledDock->setState(state);
        }
        return;
    }
    if (command == QStringLiteral("part codec state")) {
        AudioState state;
        if (parseAudioState(reply, &state)) {
            m_audioDock->setState(state);
            if (m_liveAudio) {
                m_liveAudio->setPlaybackRate(state.playHz);
            }
        }
    }
}

void MainWindow::onBatteryVoltageRequested(int mv) {
    if (!m_controlConnected) {
        return;
    }
    sendControl(Macros::batterySetCommand(mv));
    requestBatteryState();
}

void MainWindow::onBatteryLoadRequested(int ma) {
    if (!m_controlConnected) {
        return;
    }
    sendControl(QStringLiteral("part battery input set:load-ma=") + QString::number(ma));
    requestBatteryState();
}

void MainWindow::onBatteryResistanceRequested(int mohm) {
    if (!m_controlConnected) {
        return;
    }
    sendControl(QStringLiteral("part battery input set:resistance-mohm=") +
                QString::number(mohm));
    requestBatteryState();
}

void MainWindow::onAudioToneRequested(int hz) {
    if (!m_controlConnected) {
        return;
    }
    sendControl(QStringLiteral("part codec input set:tone-hz=") + QString::number(hz));
    requestAudioState();
}

void MainWindow::onAudioMicMuteRequested(bool muted) {
    if (!m_controlConnected) {
        return;
    }
    sendControl(QStringLiteral("part codec input set:mic-muted=%1").arg(muted ? 1 : 0));
    requestAudioState();
}

void MainWindow::requestBatteryState() {
    if (m_controlConnected) {
        sendControl(QStringLiteral("part battery state"));
    }
}

void MainWindow::requestLedState() {
    if (m_controlConnected) {
        sendControl(QStringLiteral("part led state"));
    }
}

void MainWindow::requestAudioState() {
    if (m_controlConnected) {
        sendControl(QStringLiteral("part codec state"));
    }
}

void MainWindow::onFirstPaintTimed(double ms) {
    if (m_paintLogged) {
        return;
    }
    m_paintLogged = true;
    appendLogLine(QStringLiteral("[gui] first paint: %1 ms").arg(ms, 0, 'f', 2), true);
}

void MainWindow::onStateTimeout() {
    if (m_state != SessionState::Starting) {
        return;
    }
    appendLogLine(tr("[gui] error: start timed out after 15 s"), true);
    disconnectClients();
    m_attachedMode = false;
    setState(SessionState::Failed);
    if (m_process && m_process->isRunning()) {
        m_process->stop();
    }
}

void MainWindow::onFrameUpdate(const FrameUpdate& update) {
    if (!m_canvas) {
        return;
    }
    const bool hadFrame = m_canvas->hasFrame();
    m_canvas->applyFrame(update);
    if (!hadFrame && m_canvas->hasFrame()) {
        updateActions();
    }
}

void MainWindow::onFrameTiming(double ms, double decodeMs, int firstRow, int rowCount) {
    m_frameLabel->setText(
        tr("Frame: %1 ms (%2 rows)").arg(ms, 0, 'f', 1).arg(rowCount));
    if (m_frameCount == 0) {
        appendLogLine(
            QStringLiteral("[gui] first frame: %1 ms (decode %2 ms, %3 rows, first row %4)")
                .arg(ms, 0, 'f', 1)
                .arg(decodeMs, 0, 'f', 2)
                .arg(rowCount)
                .arg(firstRow),
            true);
    }
    ++m_frameCount;
}

void MainWindow::onPingMeasured(double ms) {
    m_pingLabel->setText(tr("Ping: %1 ms").arg(ms, 0, 'f', 2));
    if (!m_pingLogged && m_frameCount > 0) {
        m_pingLogged = true;
        appendLogLine(QStringLiteral("[gui] first ping: %1 ms").arg(ms, 0, 'f', 2), true);
    }
}

void MainWindow::onUartConnected(bool connected) {
    if (m_uartConnected == connected) {
        return;
    }
    m_uartConnected = connected;
    if (connected) {
        appendLogLine(tr("[gui] UART connected"), true);
    } else {
        if (m_sdDock) {
            m_sdDock->reset();
        }
        appendLogLine(tr("[gui] UART disconnected"), true);
    }
    updateConnectionLabel();
    updateActions();
}

void MainWindow::onUartLine(const QString& line) {
    appendLogLine(line, false);
    if (m_sdDock) {
        m_sdDock->applyLine(line);
    }
    if (line.startsWith(QStringLiteral("STAGE:"))) {
        m_stageLabel->setText(QStringLiteral("Stage: ") + line.mid(6).trimmed());
    }
    if (m_waitingForReady && Macros::isReadyLine(line)) {
        m_waitingForReady = false;
        m_readyTimer->stop();
        appendLogLine(tr("[gui] macro: reset ready"), true);
    }
    if (line.startsWith(QStringLiteral("TOUCH: x=")) && m_touchPending &&
        m_touchTimer.isValid() && m_touchTimer.elapsed() < 5000) {
        const double ms = double(m_touchTimer.nsecsElapsed()) / 1.0e6;
        m_touchLatencyLabel->setText(tr("Touch to log: %1 ms").arg(ms, 0, 'f', 1));
        appendLogLine(QStringLiteral("[gui] touch to firmware log: %1 ms").arg(ms, 0, 'f', 1),
                      true);
        m_touchPending = false;
    }
}

void MainWindow::onEmuRunning(bool running) {
    if (!running) {
        m_radioDock->reset();
        if (m_liveAudio) {
            m_liveAudio->stop();
        }
        if (!m_audioWavPath.isEmpty()) {
            QFile::remove(m_audioWavPath);
            m_audioWavPath.clear();
        }
        if (!m_attachedMode) {
            disconnectClients();
        }
        const bool stopping = m_process && m_process->isStopping();
        if (!stopping &&
            (m_state == SessionState::Starting || m_state == SessionState::Connected ||
             m_state == SessionState::Stalled)) {
            setState(SessionState::Failed);
        }
    }
    updateConnectionLabel();
    updateActions();
}

void MainWindow::onEmuStopping(bool stopping) {
    if (stopping) {
        if (m_state != SessionState::Failed) {
            setState(SessionState::Stopping);
        }
    } else {
        if (m_state == SessionState::Stopping) {
            setState(SessionState::Stopped);
        } else {
            updateConnectionLabel();
            updateActions();
        }
        maybeFinishClose();
    }
}

void MainWindow::maybeFinishClose() {
    if (m_closing && m_process && !m_process->isActive()) {
        close();
    }
}

void MainWindow::onEmuOutput(const QString& line) {
    if (line.trimmed().isEmpty()) {
        return;
    }
    appendLogLine(QStringLiteral("[emu] ") + line, true);
    m_radioDock->applyEmulatorLine(line);
    if (m_sdDock && isMissingSdImageError(line)) {
        m_sdDock->setMissingImage();
    }
}

void MainWindow::onTouchDown(int x, int y) {
    m_touchLabel->setText(QStringLiteral("Panel: %1,%2").arg(x).arg(y));
    if (!m_controlConnected) {
        return;
    }
    m_touchTimer.start();
    m_touchPending = true;
    sendControl(QStringLiteral("part touch input down:%1,%2").arg(x).arg(y));
}

void MainWindow::onTouchMove(int x, int y) {
    m_touchLabel->setText(QStringLiteral("Panel: %1,%2").arg(x).arg(y));
    if (m_controlConnected) {
        sendControl(QStringLiteral("part touch input move:%1,%2").arg(x).arg(y));
    }
}

void MainWindow::onTouchUp() {
    if (m_controlConnected) {
        sendControl(QStringLiteral("part touch input up"));
    }
}

void MainWindow::onHoverPosition(int x, int y) {
    if (x >= 0 && y >= 0) {
        m_touchLabel->setText(QStringLiteral("Panel: %1,%2").arg(x).arg(y));
    } else {
        m_touchLabel->setText(tr("Panel: -"));
    }
}

void MainWindow::onFocusModeToggled(bool on) {
    const QList<QDockWidget*> docks = {m_logDock,  m_batteryDock, m_sdDock,
                                       m_ledDock, m_audioDock,  m_radioDock};
    if (on) {
        m_focusSavedVisible.clear();
        for (QDockWidget* dock : docks) {
            m_focusSavedVisible.append(dock && !dock->isHidden());
        }
        for (QDockWidget* dock : docks) {
            if (dock) {
                dock->hide();
            }
        }
    } else {
        for (int i = 0; i < docks.size() && i < m_focusSavedVisible.size(); ++i) {
            if (docks.at(i) && m_focusSavedVisible.at(i)) {
                docks.at(i)->show();
            }
        }
    }
}

void MainWindow::onAlwaysOnTopToggled(bool on) {
    const bool wasVisible = isVisible();
    setWindowFlag(Qt::WindowStaysOnTopHint, on);
    if (wasVisible) {
        show();
    }
}

void MainWindow::onLayoutPresetChanged(int index) {
    if (index < 0) {
        return;
    }
    applyLayoutPreset(static_cast<LayoutPreset>(m_layoutBox->itemData(index).toInt()));
}

void MainWindow::applyLayoutPreset(LayoutPreset preset) {
    if (m_focusAction && m_focusAction->isChecked()) {
        m_focusAction->setChecked(false);
    }
    const DockVisibility visible = layoutPresetDocks(preset);
    const auto apply = [](QDockWidget* dock, bool wantShow) {
        if (!dock) {
            return;
        }
        if (!wantShow) {
            dock->hide();
            return;
        }
        if (dock->isFloating()) {
            dock->setFloating(false);
        }
        dock->show();
    };
    apply(m_logDock, visible.log);
    apply(m_batteryDock, visible.battery);
    apply(m_sdDock, visible.sd);
    apply(m_ledDock, visible.led);
    apply(m_audioDock, visible.audio);
    apply(m_radioDock, visible.radio);
}

void MainWindow::onMacroResetReady() {
    if (!m_controlConnected) {
        return;
    }
    sendControl(QStringLiteral("reset"));
    appendLogLine(tr("[gui] macro: reset, waiting for STAGE: ready"), true);
    m_waitingForReady = true;
    m_readyTimer->start();
}

void MainWindow::onReadyTimeout() {
    if (!m_waitingForReady) {
        return;
    }
    m_waitingForReady = false;
    appendLogLine(tr("[gui] macro: timed out waiting for STAGE: ready"), true);
}

void MainWindow::onMacroTapCenter() {
    if (!m_controlConnected) {
        return;
    }
    sendControl(Macros::tapDownCommand());
    appendLogLine(tr("[gui] macro: tap center"), true);
    m_tapReleaseTimer->start();
}

void MainWindow::onTapReleaseTimeout() {
    sendControl(Macros::tapUpCommand());
}

void MainWindow::onMacroBattery() {
    if (!m_controlConnected) {
        return;
    }
    sendControl(Macros::batterySetCommand(3600));
    requestBatteryState();
    appendLogLine(tr("[gui] macro: battery 3.60 V"), true);
}
