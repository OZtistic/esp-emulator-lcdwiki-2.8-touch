#include "MainWindow.hpp"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMetaObject>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSharedPointer>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTextOption>
#include <QThread>
#include <QToolButton>
#include <QTimer>
#include <QVBoxLayout>

#include "AudioDock.hpp"
#include "AudioState.hpp"
#include "CollapsibleCard.hpp"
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
#include "FirmwareDialog.hpp"
#include "EmuControlClient.hpp"
#include "EmuProcess.hpp"
#include "EmuProcessCommand.hpp"
#include "EmuUartClient.hpp"
#include "Theme.hpp"
#include "WireOverlay.hpp"

namespace {

constexpr int kRunFolderCheckTimeoutSeconds = 30;
constexpr int kRunFolderCheckTimeoutMs = kRunFolderCheckTimeoutSeconds * 1000;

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
    m_firmware.load(findRepoRoot());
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
        showRunFolderCheckError(tr("Timed out after %1 s. wsl.exe did not answer.")
                                    .arg(kRunFolderCheckTimeoutSeconds));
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
    ++m_attachCardSizeRequest;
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
    m_swapPending = false;
    m_swapStartPending = false;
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
    if (qApp) {
        qApp->setStyleSheet(Theme::styleSheet());
    }
    setWindowTitle(tr("ES3C28P Emulator"));

    // --- actions -----------------------------------------------------------------

    m_startAction = new QAction(tr("Start"), this);
    m_startAction->setObjectName(QStringLiteral("StartAction"));
    m_startAction->setToolTip(tr("Start the emulator in WSL and connect."));
    m_stopAction = new QAction(tr("Stop"), this);
    m_stopAction->setObjectName(QStringLiteral("StopAction"));
    m_stopAction->setToolTip(tr("Stop the local emulator and disconnect."));
    m_setupAction = new QAction(tr("Setup..."), this);
    m_setupAction->setObjectName(QStringLiteral("SetupAction"));
    m_setupAction->setToolTip(tr("Edit the WSL connection, card image, and base run files."));
    m_firmwareAction = new QAction(tr("Firmware"), this);
    m_firmwareAction->setObjectName(QStringLiteral("FirmwareAction"));
    m_firmwareAction->setToolTip(tr("Load, select, or swap firmware."));
    m_attachAction = new QAction(tr("Attach..."), this);
    m_attachAction->setObjectName(QStringLiteral("AttachAction"));
    m_attachAction->setToolTip(tr("Connect to an emulator that is already running."));
    m_resetAction = new QAction(tr("Reset chip"), this);
    m_resetAction->setObjectName(QStringLiteral("ResetChipAction"));
    m_resetAction->setToolTip(tr("Reset the chip. The firmware starts again."));
    m_enLowAction = new QAction(tr("EN low"), this);
    m_enLowAction->setObjectName(QStringLiteral("EnLowAction"));
    m_enLowAction->setToolTip(tr("Drive the chip enable pin low. The chip stays in reset."));
    m_enHighAction = new QAction(tr("EN high"), this);
    m_enHighAction->setObjectName(QStringLiteral("EnHighAction"));
    m_enHighAction->setToolTip(tr("Drive the chip enable pin high. The chip runs."));
    m_macroResetAction = new QAction(tr("Restart + ready"), this);
    m_macroResetAction->setObjectName(QStringLiteral("MacroResetReadyAction"));
    m_macroResetAction->setToolTip(
        tr("Restart the chip and wait for the STAGE: ready line (15 s timeout)."));
    m_macroTapAction = new QAction(tr("Tap center"), this);
    m_macroTapAction->setObjectName(QStringLiteral("MacroTapCenterAction"));
    m_macroTapAction->setToolTip(tr("Send a touch tap at panel point 120, 160."));
    m_macroBatteryAction = new QAction(tr("Battery 3.6 V"), this);
    m_macroBatteryAction->setObjectName(QStringLiteral("MacroBatteryAction"));
    m_macroBatteryAction->setToolTip(tr("Set the battery rest voltage to 3.60 V and read it back."));
    m_screenshotAction = new QAction(tr("Save screen PNG..."), this);
    m_screenshotAction->setObjectName(QStringLiteral("ScreenshotAction"));
    m_screenshotAction->setToolTip(
        tr("Save the screen as a PNG image in the shown orientation."));
    m_onTopAction = new QAction(tr("Always on top"), this);
    m_onTopAction->setObjectName(QStringLiteral("AlwaysOnTopAction"));
    m_onTopAction->setCheckable(true);
    m_onTopAction->setToolTip(tr("Keep the window above other windows."));

    const auto makeToolButton = [this](QAction* action, const QString& name, bool accent = false) {
        QToolButton* button = new QToolButton(this);
        button->setObjectName(name);
        button->setDefaultAction(action);
        button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        button->setFocusPolicy(Qt::NoFocus);
        if (accent) {
            button->setProperty("accent", true);
        }
        return button;
    };

    // --- top bar: brand, buttons, menus, and status pills --------------------------

    QWidget* topBar = new QWidget(this);
    topBar->setObjectName(QStringLiteral("TopBar"));
    topBar->setAttribute(Qt::WA_StyledBackground, true);
    QVBoxLayout* topLayout = new QVBoxLayout(topBar);
    topLayout->setContentsMargins(12, 8, 12, 8);
    topLayout->setSpacing(8);

    QHBoxLayout* topRow = new QHBoxLayout();
    topRow->setSpacing(8);
    QLabel* brand = new QLabel(
        QStringLiteral("ESP-<span style=\"color:%1\">ES3C28P</span>")
            .arg(QLatin1String(Theme::kAccent)),
        topBar);
    brand->setProperty("brand", true);
    brand->setTextFormat(Qt::RichText);
    topRow->addWidget(brand);
    QLabel* tag = new QLabel(tr("ESP32-S3 firmware, running in WSL"), topBar);
    tag->setProperty("tag", true);
    tag->setMinimumWidth(0);
    tag->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    topRow->addWidget(tag, 1);
    topRow->addWidget(makeToolButton(m_startAction, QStringLiteral("StartButton"), true));
    topRow->addWidget(makeToolButton(m_stopAction, QStringLiteral("StopButton")));
    topRow->addWidget(makeToolButton(m_resetAction, QStringLiteral("ResetChipButton")));
    topRow->addWidget(makeToolButton(m_macroResetAction, QStringLiteral("RestartReadyButton")));
    topRow->addWidget(makeToolButton(m_firmwareAction, QStringLiteral("FirmwareButton")));

    QToolButton* emulatorButton = new QToolButton(topBar);
    emulatorButton->setObjectName(QStringLiteral("EmulatorMenuButton"));
    emulatorButton->setText(tr("Emulator ▾"));
    emulatorButton->setToolTip(tr("Setup, Attach, and window options."));
    emulatorButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    emulatorButton->setPopupMode(QToolButton::InstantPopup);
    emulatorButton->setFocusPolicy(Qt::NoFocus);
    QMenu* emulatorMenu = new QMenu(emulatorButton);
    emulatorMenu->setObjectName(QStringLiteral("EmulatorMenu"));
    emulatorMenu->addAction(m_setupAction);
    emulatorMenu->addAction(m_attachAction);
    emulatorMenu->addSeparator();
    emulatorMenu->addAction(m_onTopAction);
    emulatorButton->setMenu(emulatorMenu);
    topRow->addWidget(emulatorButton);

    QToolButton* testToolsButton = new QToolButton(topBar);
    testToolsButton->setObjectName(QStringLiteral("TestToolsButton"));
    testToolsButton->setText(tr("Test tools ▾"));
    testToolsButton->setToolTip(tr("Chip pin and quick test actions."));
    testToolsButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    testToolsButton->setPopupMode(QToolButton::InstantPopup);
    testToolsButton->setFocusPolicy(Qt::NoFocus);
    QMenu* testToolsMenu = new QMenu(testToolsButton);
    testToolsMenu->setObjectName(QStringLiteral("TestToolsMenu"));
    testToolsMenu->addAction(m_enLowAction);
    testToolsMenu->addAction(m_enHighAction);
    testToolsMenu->addSeparator();
    testToolsMenu->addAction(m_macroTapAction);
    testToolsMenu->addAction(m_macroBatteryAction);
    testToolsButton->setMenu(testToolsMenu);
    topRow->addWidget(testToolsButton);
    topLayout->addLayout(topRow);

    QHBoxLayout* pillRow = new QHBoxLayout();
    pillRow->setSpacing(8);
    const auto makePill = [topBar, pillRow](const QString& name, const QString& text,
                                            const QString& tip) {
        QLabel* label = new QLabel(text, topBar);
        label->setObjectName(name);
        label->setProperty("pill", true);
        label->setToolTip(tip);
        pillRow->addWidget(label);
        return label;
    };
    m_connLabel = makePill(QStringLiteral("ConnectionLabel"), tr("Stopped"),
                           tr("Emulator session state. Press Start to launch the emulator."));
    m_connLabel->setMinimumWidth(150);
    m_stageLabel = makePill(QStringLiteral("StageLabel"), tr("Stage: -"),
                            tr("Last STAGE line from the firmware, for example Stage: ready."));
    m_touchLabel = makePill(QStringLiteral("TouchLabel"), tr("Panel: -"),
                            tr("Last touch point on the panel, in panel pixels (240 x 320)."));
    m_touchLatencyLabel = makePill(QStringLiteral("TouchLatencyLabel"), tr("Touch to log: -"),
                                   tr("Time from a touch to the firmware TOUCH log line."));
    m_pingLabel = makePill(QStringLiteral("PingLabel"), tr("Ping: -"),
                           tr("Round-trip time for a control link ping reply."));
    m_frameLabel = makePill(QStringLiteral("FrameLabel"), tr("Frame: -"),
                            tr("Time and row count of the last screen frame."));
    pillRow->addStretch(1);
    topLayout->addLayout(pillRow);

    // --- stage: left cards, board, right cards, with wires in the gaps ------------

    QWidget* stageArea = new QWidget(this);
    stageArea->setObjectName(QStringLiteral("BoardStage"));
    stageArea->setAttribute(Qt::WA_StyledBackground, true);
    QGridLayout* stageGrid = new QGridLayout(stageArea);
    stageGrid->setContentsMargins(20, 26, 20, 18);
    stageGrid->setHorizontalSpacing(64);
    stageGrid->setVerticalSpacing(0);
    stageGrid->setColumnStretch(1, 1);

    const auto makeCardColumnScroll = [stageArea](const QString& name) {
        QScrollArea* scroll = new QScrollArea(stageArea);
        scroll->setObjectName(name);
        scroll->setWidgetResizable(true);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scroll->setFixedWidth(292);
        scroll->viewport()->setObjectName(QStringLiteral("CardColumnViewport"));
        return scroll;
    };
    QScrollArea* leftScroll = makeCardColumnScroll(QStringLiteral("CardColumnScroll"));
    QWidget* leftColumn = new QWidget(leftScroll);
    leftColumn->setObjectName(QStringLiteral("CardColumnContent"));
    QVBoxLayout* leftLayout = new QVBoxLayout(leftColumn);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(12);
    leftLayout->addStretch(1);
    m_audioDock = new AudioDock(leftColumn);
    m_ledDock = new LedDock(leftColumn);
    m_batteryDock = new BatteryDock(leftColumn);
    m_radioDock = new RadioDock(leftColumn);
    leftLayout->addWidget(m_audioDock);
    leftLayout->addWidget(m_ledDock);
    leftLayout->addWidget(m_batteryDock);
    leftLayout->addWidget(m_radioDock);
    leftLayout->addStretch(1);
    leftScroll->setWidget(leftColumn);

    QWidget* deviceColumn = new QWidget(stageArea);
    QVBoxLayout* deviceLayout = new QVBoxLayout(deviceColumn);
    deviceLayout->setContentsMargins(0, 0, 0, 0);
    deviceLayout->setSpacing(12);
    deviceLayout->addStretch(1);

    m_boardBody = new QWidget(deviceColumn);
    m_boardBody->setObjectName(QStringLiteral("BoardBody"));
    m_boardBody->setAttribute(Qt::WA_StyledBackground, true);
    QVBoxLayout* bodyLayout = new QVBoxLayout(m_boardBody);
    bodyLayout->setContentsMargins(13, 13, 13, 13);
    bodyLayout->setSpacing(0);
    m_canvas = new DisplayCanvas(m_boardBody);
    bodyLayout->addWidget(m_canvas);
    deviceLayout->addWidget(m_boardBody, 0, Qt::AlignHCenter);

    QHBoxLayout* under = new QHBoxLayout();
    under->setSpacing(8);
    under->addStretch(1);
    const auto makeSmallButton = [deviceColumn](const QString& text, const QString& name) {
        QPushButton* button = new QPushButton(text, deviceColumn);
        button->setObjectName(name);
        button->setProperty("small", true);
        button->setAutoDefault(false);
        button->setFocusPolicy(Qt::NoFocus);
        button->setCheckable(true);
        return button;
    };
    m_zoomFit = makeSmallButton(tr("Fit"), QStringLiteral("ZoomFitButton"));
    m_zoomFit->setToolTip(tr("Fit the screen to the stage."));
    m_zoomOne = makeSmallButton(QStringLiteral("1x"), QStringLiteral("ZoomOneButton"));
    m_zoomOne->setToolTip(tr("Show the screen at 1x (240 × 320)."));
    m_zoomTwo = makeSmallButton(QStringLiteral("2x"), QStringLiteral("ZoomTwoButton"));
    m_zoomTwo->setToolTip(tr("Show the screen at 2x (480 × 640)."));
    m_zoomFit->setChecked(true);
    under->addWidget(m_zoomFit);
    under->addWidget(m_zoomOne);
    under->addWidget(m_zoomTwo);
    QPushButton* landscapeButton = makeSmallButton(tr("Rotate to landscape"),
                                                   QStringLiteral("LandscapeButton"));
    landscapeButton->setToolTip(tr("Turn the picture 90 degrees anticlockwise to landscape (320 x 240)."));
    const auto updateLandscapeButton = [landscapeButton](bool on) {
        landscapeButton->setText(on ? tr("Back to portrait") : tr("Rotate to landscape"));
        landscapeButton->setToolTip(
            on ? tr("Turn the picture 90 degrees clockwise back to portrait (240 x 320).")
               : tr("Turn the picture 90 degrees anticlockwise to landscape (320 x 240)."));
    };
    updateLandscapeButton(false);
    under->addWidget(landscapeButton);
    under->addStretch(1);
    deviceLayout->addLayout(under);
    QLabel* hint = new QLabel(tr("Click or drag to touch the panel."), deviceColumn);
    hint->setProperty("hint", true);
    hint->setAlignment(Qt::AlignCenter);
    deviceLayout->addWidget(hint);
    deviceLayout->addStretch(1);

    QScrollArea* rightScroll = makeCardColumnScroll(QStringLiteral("CardColumnScroll"));
    QWidget* rightColumn = new QWidget(rightScroll);
    rightColumn->setObjectName(QStringLiteral("CardColumnContent"));
    QVBoxLayout* rightLayout = new QVBoxLayout(rightColumn);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(12);
    rightLayout->addStretch(1);

    const auto makeCard = [rightColumn, rightLayout](
                              const QString& name, const QString& titleText,
                              const QString& subText, QAction* action,
                              const QString& actionName, QLabel*& note) {
        CollapsibleCard* card = new CollapsibleCard(titleText, subText, rightColumn);
        card->setObjectName(name);
        if (action) {
            QToolButton* button = new QToolButton(card);
            button->setObjectName(actionName);
            button->setDefaultAction(action);
            button->setToolButtonStyle(Qt::ToolButtonTextOnly);
            button->setFocusPolicy(Qt::NoFocus);
            card->bodyLayout()->addWidget(button);
        }
        note = new QLabel(tr("Press Start to run the firmware."), card);
        note->setProperty("muted", true);
        note->setWordWrap(true);
        card->bodyLayout()->addWidget(note);
        rightLayout->addWidget(card);
        return card;
    };

    m_displayCard = makeCard(
        QStringLiteral("DisplayCard"), tr("Display"), tr("ILI9341 · SPI"),
        m_screenshotAction, QStringLiteral("ScreenshotButton"), m_displayNote);
    m_touchCard = makeCard(
        QStringLiteral("TouchCard"), tr("Touch"), tr("FT6336G · I2C"),
        m_macroTapAction, QStringLiteral("TapCenterButton"), m_touchNote);

    m_sdDock = new SdCardDock(rightColumn);
    updateSdCardInfo();
    rightLayout->addWidget(m_sdDock);
    rightLayout->addStretch(1);
    rightScroll->setWidget(rightColumn);

    stageGrid->setRowStretch(0, 1);
    stageGrid->addWidget(leftScroll, 0, 0);
    stageGrid->addWidget(deviceColumn, 0, 1, Qt::AlignVCenter);
    stageGrid->addWidget(rightScroll, 0, 2);

    m_wires = new WireOverlay(stageArea, stageArea);
    m_wires->setBoard(m_boardBody);
    m_wires->addWire(QStringLiteral("codec"), m_audioDock, true);
    m_wires->addWire(QStringLiteral("led"), m_ledDock, true);
    m_wires->addWire(QStringLiteral("battery"), m_batteryDock, true);
    m_wires->addWire(QStringLiteral("radio"), m_radioDock, true);
    m_wires->addWire(QStringLiteral("display"), m_displayCard, false);
    m_wires->addWire(QStringLiteral("touch"), m_touchCard, false);
    m_wires->addWire(QStringLiteral("sd"), m_sdDock, false);

    // --- console ------------------------------------------------------------------

    QWidget* consolePanel = new QWidget(this);
    consolePanel->setObjectName(QStringLiteral("ConsolePanel"));
    consolePanel->setAttribute(Qt::WA_StyledBackground, true);
    QVBoxLayout* consoleLayout = new QVBoxLayout(consolePanel);
    consoleLayout->setContentsMargins(0, 0, 0, 0);
    consoleLayout->setSpacing(0);

    QHBoxLayout* consoleBar = new QHBoxLayout();
    consoleBar->setContentsMargins(20, 6, 20, 6);
    consoleBar->setSpacing(6);
    QLabel* consoleTitle = new QLabel(tr("Console"), consolePanel);
    consoleTitle->setProperty("muted", true);
    consoleBar->addWidget(consoleTitle);
    m_lastLineLabel = new QLabel(consolePanel);
    m_lastLineLabel->setObjectName(QStringLiteral("LastLineLabel"));
    m_lastLineLabel->setProperty("muted", true);
    m_lastLineLabel->setMinimumWidth(0);
    m_lastLineLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    consoleBar->addWidget(m_lastLineLabel, 1);
    const auto makeConsoleButton = [consolePanel](const QString& text, const QString& name,
                                                  const QString& tip) {
        QPushButton* button = new QPushButton(text, consolePanel);
        button->setObjectName(name);
        button->setProperty("small", true);
        button->setAutoDefault(false);
        button->setFocusPolicy(Qt::NoFocus);
        button->setToolTip(tip);
        return button;
    };
    QPushButton* wrapButton = makeConsoleButton(tr("Wrap"), QStringLiteral("WrapLogButton"),
                                                tr("Turn line wrap on or off."));
    wrapButton->setCheckable(true);
    wrapButton->setChecked(true);
    m_pauseButton = makeConsoleButton(tr("Pause log"), QStringLiteral("PauseLogButton"),
                                      tr("Pause or resume new log lines on screen."));
    m_pauseButton->setCheckable(true);
    QPushButton* clearButton = makeConsoleButton(tr("Clear"), QStringLiteral("ClearLogButton"),
                                                 tr("Remove all log lines."));
    QPushButton* saveLogButton = makeConsoleButton(tr("Save..."), QStringLiteral("SaveLogButton"),
                                                   tr("Save the UART log to a text file."));
    consoleBar->addWidget(wrapButton);
    consoleBar->addWidget(m_pauseButton);
    consoleBar->addWidget(clearButton);
    consoleBar->addWidget(saveLogButton);
    consoleLayout->addLayout(consoleBar);

    m_log = new QPlainTextEdit(consolePanel);
    m_log->setObjectName(QStringLiteral("UartLog"));
    m_log->setToolTip(tr("UART log from the firmware and the app."));
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(5000);
    m_log->setMinimumHeight(140);
    m_log->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    m_log->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    QFont mono(QStringLiteral("Consolas"));
    mono.setStyleHint(QFont::Monospace);
    mono.setPointSize(9);
    m_log->setFont(mono);
    m_log->setFocusPolicy(Qt::ClickFocus);
    consoleLayout->addWidget(m_log, 1);

    QWidget* root = new QWidget(this);
    root->setObjectName(QStringLiteral("CentralRoot"));
    QVBoxLayout* rootLayout = new QVBoxLayout(root);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);
    rootLayout->addWidget(topBar);
    rootLayout->addWidget(stageArea, 1);
    rootLayout->addWidget(consolePanel);
    setCentralWidget(root);

    // --- connections --------------------------------------------------------------

    connect(landscapeButton, &QPushButton::toggled, this, [this, updateLandscapeButton](bool on) {
        m_canvas->setLandscape(on);
        updateLandscapeButton(on);
    });
    QButtonGroup* zoomGroup = new QButtonGroup(this);
    zoomGroup->setExclusive(true);
    zoomGroup->addButton(m_zoomFit, int(DisplayCanvas::Zoom::Fit));
    zoomGroup->addButton(m_zoomOne, int(DisplayCanvas::Zoom::One));
    zoomGroup->addButton(m_zoomTwo, int(DisplayCanvas::Zoom::Two));
    connect(zoomGroup, &QButtonGroup::idClicked, this, [this](int id) {
        if (m_canvas) {
            m_canvas->setZoom(static_cast<DisplayCanvas::Zoom>(id));
        }
    });
    connect(wrapButton, &QPushButton::toggled, this, [this](bool on) {
        if (m_log) {
            m_log->setLineWrapMode(on ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
        }
    });
    connect(clearButton, &QPushButton::clicked, this, [this] {
        if (m_log) {
            m_log->clear();
        }
        if (m_lastLineLabel) {
            m_lastLineLabel->clear();
        }
    });
    connect(saveLogButton, &QPushButton::clicked, this, &MainWindow::onSaveLogClicked);
    connect(m_startAction, &QAction::triggered, this, &MainWindow::onStartClicked);
    connect(m_stopAction, &QAction::triggered, this, &MainWindow::onStopClicked);
    connect(m_attachAction, &QAction::triggered, this, &MainWindow::onAttachClicked);
    connect(m_setupAction, &QAction::triggered, this, &MainWindow::onSetupClicked);
    connect(m_firmwareAction, &QAction::triggered, this, &MainWindow::onFirmwareClicked);
    connect(m_resetAction, &QAction::triggered, this, &MainWindow::onResetClicked);
    connect(m_enLowAction, &QAction::triggered, this, &MainWindow::onEnLowClicked);
    connect(m_enHighAction, &QAction::triggered, this, &MainWindow::onEnHighClicked);
    connect(m_screenshotAction, &QAction::triggered, this, &MainWindow::onScreenshotClicked);
    connect(m_onTopAction, &QAction::toggled, this, &MainWindow::onAlwaysOnTopToggled);
    connect(m_macroResetAction, &QAction::triggered, this, &MainWindow::onMacroResetReady);
    connect(m_macroTapAction, &QAction::triggered, this, &MainWindow::onMacroTapCenter);
    connect(m_macroBatteryAction, &QAction::triggered, this, &MainWindow::onMacroBattery);
    connect(m_audioDock, &AudioDock::toneRequested, this, &MainWindow::onAudioToneRequested);
    connect(m_audioDock, &AudioDock::micMuteRequested, this, &MainWindow::onAudioMicMuteRequested);
    connect(m_batteryDock, &BatteryDock::voltageRequested, this,
            &MainWindow::onBatteryVoltageRequested);
    connect(m_batteryDock, &BatteryDock::loadRequested, this,
            &MainWindow::onBatteryLoadRequested);
    connect(m_batteryDock, &BatteryDock::resistanceRequested, this,
            &MainWindow::onBatteryResistanceRequested);
    connect(m_batteryDock, &BatteryDock::powerRequested, this,
            &MainWindow::onBatteryPowerRequested);
    connect(m_sdDock, &SdCardDock::ejectRequested, this, [this] {
        if (m_controlConnected) {
            sendControl(sdEjectCommand());
        }
    });
    connect(m_sdDock, &SdCardDock::insertRequested, this, [this] {
        if (m_controlConnected) {
            sendControl(sdInsertCommand());
        }
    });
    connect(m_canvas, &DisplayCanvas::touchDown, this, &MainWindow::onTouchDown);
    connect(m_canvas, &DisplayCanvas::touchMove, this, &MainWindow::onTouchMove);
    connect(m_canvas, &DisplayCanvas::touchUp, this, &MainWindow::onTouchUp);
    connect(m_canvas, &DisplayCanvas::hoverPosition, this, &MainWindow::onHoverPosition);

    resize(1120, 860);
    setMinimumSize(1000, 640);
    updateFirmwareLabel();
}

void MainWindow::restoreWindowLayout() {
    QSettings store;
    const QByteArray geometry =
        store.value(QStringLiteral("window/geometry")).toByteArray();
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
    }
}

void MainWindow::saveWindowLayout() {
    QSettings store;
    store.setValue(QStringLiteral("window/geometry"), saveGeometry());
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
    if (m_pauseButton && m_pauseButton->isChecked() && !system) {
        return;
    }
    if (m_lastLineLabel) {
        m_lastLineLabel->setText(QStringLiteral("· ") + line);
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
    const bool swapping = m_swapPending || m_swapStartPending;
    const bool idle = !active && !m_controlConnected && !m_uartConnected && !m_attachedMode;
    m_startAction->setEnabled(idle && !stopping && !checking && !swapping);
    m_stopAction->setEnabled((active && !stopping) || m_controlConnected ||
                             m_uartConnected || m_attachedMode || checking);
    m_attachAction->setEnabled(!checking);
    m_setupAction->setEnabled(idle && !stopping && !checking);
    m_firmwareAction->setEnabled(!stopping && !checking && !swapping);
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
    m_touchPoint.clear();
    m_touchLatencyMs = -1.0;
    m_frameWidth = 240;
    m_frameHeight = 320;
    if (m_displayCard) {
        m_displayCard->setSummary(tr("Press Start"));
    }
    if (m_touchCard) {
        m_touchCard->setSummary(tr("Press Start"));
    }
}

void MainWindow::updateTouchSummary() {
    if (!m_touchCard) {
        return;
    }
    const QString point = m_touchPoint.isEmpty() ? tr("-") : m_touchPoint;
    const QString latency = m_touchLatencyMs >= 0.0
        ? tr("%1 ms").arg(m_touchLatencyMs, 0, 'f', 1)
        : tr("- ms");
    m_touchCard->setSummary(QStringLiteral("%1 · %2").arg(point, latency));
}

void MainWindow::clearRunState() {
    ++m_attachCardSizeRequest;
    if (m_canvas) {
        m_canvas->resetFrame();
    }
    if (m_log) {
        m_log->clear();
    }
    if (m_lastLineLabel) {
        m_lastLineLabel->clear();
    }
    if (m_displayNote) {
        m_displayNote->setText(tr("Press Start to run the firmware."));
    }
    if (m_touchNote) {
        m_touchNote->setText(tr("Press Start to run the firmware."));
    }
    resetRunLabels();
    m_pollTimer->stop();
    if (m_batteryDock) {
        m_batteryDock->reset();
    }
    clearBatteryWire(false);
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

void MainWindow::clearBatteryWire(bool suppressReadback) {
    m_batteryWireSuppressed = suppressReadback;
    if (m_wires) {
        m_wires->setActive(QStringLiteral("battery"), false);
    }
}

void MainWindow::startEmulator(bool hasElf) {
    m_attachedMode = false;
    clearRunState();
    m_radioDock->setBleLaunchState(m_settings.bleBackendLabel(),
                                   hasElf ? tr("ELF passed") : tr("No ELF"));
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
                     m_settings.controlPort, m_audioWavPath, m_settings.bleHciBackend(), hasElf);
    connectClients(QStringLiteral("127.0.0.1"), m_settings.uartPort, m_settings.controlPort);
}

void MainWindow::updateFirmwareLabel() {
    const FirmwareEntry* entry = m_firmware.selectedEntry();
    const QString fullName = entry ? entry->name : tr("None");
    if (m_firmwareAction) {
        m_firmwareAction->setText(
            tr("Firmware: %1").arg(FirmwareLibrary::compactButtonName(fullName)));
        m_firmwareAction->setToolTip(
            tr("Selected firmware: %1. Open to load, select, or swap firmware.").arg(fullName));
    }
}

void MainWindow::updateSdCardInfo() {
    if (!m_sdDock) {
        return;
    }
    QString path = m_settings.cardImage.trimmed();
    if (path.isEmpty()) {
        path = QDir(findRepoRoot())
                   .filePath(QStringLiteral("examples/boards/lcdwiki_es3c28p/card.img"));
    }
    m_sdDock->setCardImage(path);
}

void MainWindow::readRunFolderCardSizeForAttach() {
    if (!m_process || !m_sdDock) {
        return;
    }
    const int request = ++m_attachCardSizeRequest;
    m_process->probeRunFolderCardSize(
        m_settings.wslDistro, m_settings.runFolder, this,
        [this, request](qint64 bytes) {
            if (request != m_attachCardSizeRequest || !m_attachedMode || !m_sdDock) {
                return;
            }
            m_sdDock->setCardImageBytes(bytes);
        });
}

bool MainWindow::validateSelectedFirmware() {
    const FirmwareEntry* entry = m_firmware.selectedEntry();
    if (!entry) {
        showFirmwareMessage(tr("No firmware is selected. Open Firmware to load a .bin file."));
        return false;
    }
    const QString error = FirmwareLibrary::entryError(*entry);
    if (!error.isEmpty()) {
        const QString entryId = entry->id;
        const QString entryName = entry->name;
        const bool canClearElf = !entry->builtin && FirmwareLibrary::hasMissingElf(*entry);
        QString message = tr("The selected firmware cannot be used:\n%1").arg(error);
        if (canClearElf) {
            message += tr("\n\nUse Clear ELF to run it without an ELF file.");
        }
        if (showFirmwareMessage(message, canClearElf) &&
            m_firmware.setCustomElf(entryId, QString())) {
            m_firmware.save();
            updateFirmwareLabel();
            appendLogLine(tr("[gui] ELF cleared: %1").arg(entryName), true);
        }
        return false;
    }
    return true;
}

bool MainWindow::showFirmwareMessage(const QString& message, bool offerClearElf) {
    QMessageBox box(this);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(tr("Firmware"));
    box.setTextFormat(Qt::PlainText);
    box.setText(message);
    QPushButton* firmwareButton = box.addButton(tr("Open Firmware"), QMessageBox::AcceptRole);
    QPushButton* clearButton = nullptr;
    if (offerClearElf) {
        clearButton = box.addButton(tr("Clear ELF"), QMessageBox::ActionRole);
    }
    box.addButton(QMessageBox::Close);
    box.exec();
    if (box.clickedButton() == firmwareButton) {
        onFirmwareClicked();
        return false;
    }
    return clearButton && box.clickedButton() == clearButton;
}

bool MainWindow::selectFirmware(const QString& id) {
    if (!m_firmware.setSelectedId(id)) {
        return false;
    }
    m_firmware.save();
    updateFirmwareLabel();
    return true;
}

void MainWindow::onFirmwareClicked() {
    const bool localRunning = m_process && m_process->isRunning() && !m_attachedMode &&
                              !m_process->isStopping() && !m_startCheckProcess &&
                              m_state != SessionState::Starting &&
                              m_state != SessionState::Stopping;
    FirmwareDialog dialog(m_firmware, localRunning, m_attachedMode, this);
    const int result = dialog.exec();
    updateFirmwareLabel();
    updateActions();
    if (result != QDialog::Accepted) {
        return;
    }
    if (dialog.action() == FirmwareDialog::Action::UseSelected) {
        const FirmwareEntry* entry = m_firmware.selectedEntry();
        appendLogLine(tr("[gui] firmware selected: %1")
                          .arg(entry ? entry->name : QStringLiteral("-")),
                      true);
    } else if (dialog.action() == FirmwareDialog::Action::SwapRestart) {
        startFirmwareSwap();
    }
}

void MainWindow::startFirmwareSwap() {
    if (m_attachedMode || !m_process || !m_process->isRunning() || m_process->isStopping() ||
        m_startCheckProcess || m_swapPending) {
        return;
    }
    if (!validateSelectedFirmware()) {
        return;
    }
    const FirmwareEntry* entry = m_firmware.selectedEntry();
    const QString name = entry ? entry->name : QStringLiteral("-");
    const QMessageBox::StandardButton answer = QMessageBox::question(
        this, tr("Swap firmware"), tr("Stop the emulator and start %1?").arg(name),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) {
        appendLogLine(tr("[gui] firmware swap cancelled; selection used on next Start"),
                      true);
        return;
    }
    swapFirmwareNow();
}

void MainWindow::swapFirmwareNow() {
    if (m_attachedMode || !m_process || !m_process->isRunning() || m_process->isStopping() ||
        m_startCheckProcess || m_swapPending || m_swapStartPending) {
        return;
    }
    if (!validateSelectedFirmware()) {
        return;
    }
    const FirmwareEntry* entry = m_firmware.selectedEntry();
    appendLogLine(
        tr("[gui] swapping firmware: %1").arg(entry ? entry->name : QStringLiteral("-")),
        true);
    m_swapPending = true;
    onStopClicked();
}

void MainWindow::tryStartPendingSwap() {
    if (!m_swapStartPending || m_closing) {
        return;
    }
    if (processRunning() || m_controlConnected || m_uartConnected || m_attachedMode ||
        m_startCheckProcess) {
        return;
    }
    m_swapStartPending = false;
    onStartClicked();
}

void MainWindow::onStartClicked() {
    if (processRunning() || m_controlConnected || m_uartConnected || m_attachedMode ||
        m_startCheckProcess) {
        return;
    }
    if (!validateSelectedFirmware()) {
        return;
    }
    const FirmwareEntry* selected = m_firmware.selectedEntry();
    const bool hasElf = selected && !selected->elfPath.trimmed().isEmpty();
    const QString selectedName = selected ? selected->name : QString();
    const QString distro = m_settings.wslDistro.trimmed();
    const QString runFolder = m_settings.runFolder.trimmed();
    if (distro.isEmpty() || runFolder.isEmpty()) {
        showRunFilesMessage(tr("Set the WSL distro and run folder in Setup."));
        return;
    }
    if (!m_process->needsRunFolderCheck()) {
        startEmulator(hasElf);
        return;
    }
    QList<SetupFile> files = setupRunFiles(findRepoRoot(), m_settings.cardImage);
    files += activeFirmwareRunFiles(hasElf);
    QString script = FirmwareLibrary::stageScript(runFolder, *selected);
    script += QLatin1Char('\n') + runFolderCheckScript(runFolder, files);
    script += QLatin1Char('\n') + runFolderCardSizeScript(runFolder);
    QProcess* probe = new QProcess(this);
    m_startCheckProcess = probe;
    connect(probe, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, probe, hasElf, selectedName](int exitCode, QProcess::ExitStatus exitStatus) {
                if (m_startCheckProcess != probe) {
                    return;
                }
                const QByteArray output = probe->readAllStandardOutput();
                const QByteArray errorOutput = probe->readAllStandardError();
                const bool ok = exitStatus == QProcess::NormalExit && exitCode == 0;
                finishRunFolderCheck(probe, false);
                updateConnectionLabel();
                updateActions();
                if (!ok) {
                    QString details =
                        exitStatus != QProcess::NormalExit
                            ? tr("wsl.exe stopped abnormally (exit code %1).").arg(exitCode)
                            : tr("wsl.exe exit code %1.").arg(exitCode);
                    const QString errorText = decodeWslOutput(errorOutput).trimmed();
                    const QString outputText = decodeWslOutput(output).trimmed();
                    if (!errorText.isEmpty()) {
                        details += QLatin1Char('\n') + errorText;
                    }
                    if (!outputText.isEmpty() && outputText != errorText) {
                        details += QLatin1Char('\n') + outputText;
                    }
                    if (errorText.isEmpty() && outputText.isEmpty()) {
                        details += QLatin1Char('\n') + tr("wsl.exe printed no output.");
                    }
                    showRunFolderCheckError(details);
                    return;
                }
                const QString outputText = decodeWslOutput(output);
                if (m_sdDock) {
                    m_sdDock->setCardImageBytes(parseRunFolderCardBytes(outputText));
                }
                const QStringList missing = parseMissingRunFiles(outputText);
                if (!missing.isEmpty()) {
                    showRunFilesMessage(
                        tr("The run folder is missing these files:\n%1\n\n"
                           "Use Setup to copy the base files, then try Start again.")
                            .arg(missing.join(QLatin1Char('\n'))));
                    return;
                }
                appendLogLine(QStringLiteral("[gui] firmware staged: %1").arg(selectedName), true);
                startEmulator(hasElf);
            });
    connect(probe, &QProcess::errorOccurred, this,
            [this, probe](QProcess::ProcessError error) {
                if (m_startCheckProcess != probe || error != QProcess::FailedToStart) {
                    return;
                }
                const QString details =
                    tr("wsl.exe could not start: %1").arg(probe->errorString());
                finishRunFolderCheck(probe, false);
                updateConnectionLabel();
                updateActions();
                showRunFolderCheckError(details);
            });
    updateConnectionLabel();
    updateActions();
    m_startCheckTimer->start(kRunFolderCheckTimeoutMs);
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
    readRunFolderCardSizeForAttach();
    connectClients(m_settings.host, m_settings.uartPort, m_settings.controlPort);
    setState(SessionState::Starting);
    m_startTimer->start(15000);
}

void MainWindow::onSetupClicked() {
    // Block Save, Cancel, Esc, and the window close button while the copy
    // or the esp-emu check runs, so a copy cannot stop halfway.
    class SetupDialog : public QDialog {
    public:
        using QDialog::QDialog;
        bool busy = false;
        void accept() override {
            if (!busy) {
                QDialog::accept();
            }
        }
        void reject() override {
            if (!busy) {
                QDialog::reject();
            }
        }
    };
    SetupDialog dialog(this);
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
    QProgressBar* progressBar = new QProgressBar(filesBox);
    progressBar->setObjectName(QStringLiteral("SetupProgressBar"));
    progressBar->setRange(0, 100);
    progressBar->setValue(0);
    progressBar->setTextVisible(false);
    progressBar->setToolTip(tr("Progress of the file copy and the esp-emu check."));
    filesLayout->addWidget(progressBar);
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

    const auto setBusy = [&](bool busy) {
        dialog.busy = busy;
        copyCheckButton->setEnabled(!busy);
        buttons->setEnabled(!busy);
    };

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
            script += QStringLiteral("printf 'copy %s\\n' %1\n").arg(shellQuote(file.name));
            ++copied;
        }
        if (!missing.isEmpty()) {
            status->setText(tr("Missing source files: %1").arg(missing.join(QStringLiteral(", "))));
            return;
        }
        script += QStringLiteral("echo copied %1 files\n").arg(copied);

        // The copy and the esp-emu check run on QProcess, so this function
        // returns at once. Keep the values they need in shared state.
        struct CopyState {
            QString distro;
            QString runFolder;
            QStringList optionalMissing;
            int copied = 0;
            int totalSteps = 0;
            int copySteps = 0;
            QString copyBuffer;
            bool copyTimedOut = false;
            bool checkTimedOut = false;
        };
        auto state = QSharedPointer<CopyState>::create();
        state->distro = distro;
        state->runFolder = runFolder;
        state->optionalMissing = optionalMissing;
        state->copied = copied;
        state->totalSteps = copied + 1;

        progressBar->setRange(0, state->totalSteps);
        progressBar->setValue(0);
        setBusy(true);
        status->setText(tr("Copying %1 files to the run folder in WSL...").arg(copied));

        QProcess* copyProcess = new QProcess(&dialog);
        QTimer* copyTimer = new QTimer(copyProcess);
        copyTimer->setSingleShot(true);
        connect(copyTimer, &QTimer::timeout, copyProcess, [copyProcess, state] {
            state->copyTimedOut = true;
            copyProcess->kill();
        });
        connect(copyProcess, &QProcess::readyReadStandardOutput, &dialog,
                [&, copyProcess, state]() {
                    state->copyBuffer +=
                        QString::fromLocal8Bit(copyProcess->readAllStandardOutput());
                    for (;;) {
                        const qsizetype pos = state->copyBuffer.indexOf(QLatin1Char('\n'));
                        if (pos < 0) {
                            break;
                        }
                        const QString line = state->copyBuffer.left(pos).trimmed();
                        state->copyBuffer.remove(0, pos + 1);
                        if (line.startsWith(QStringLiteral("copy ")) &&
                            state->copySteps < state->copied) {
                            ++state->copySteps;
                            progressBar->setValue(state->copySteps);
                            status->setText(
                                tr("Copying files to the run folder in WSL... %1 of %2")
                                    .arg(state->copySteps)
                                    .arg(state->copied));
                        }
                    }
                });
        connect(copyProcess, &QProcess::errorOccurred, &dialog,
                [&, copyProcess](QProcess::ProcessError error) {
                    if (error != QProcess::FailedToStart) {
                        return;
                    }
                    copyProcess->deleteLater();
                    setBusy(false);
                    status->setText(tr("Copy failed: could not run wsl.exe."));
                });
        connect(copyProcess, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                &dialog, [&, copyProcess, state](int exitCode, QProcess::ExitStatus exitStatus) {
                    copyProcess->deleteLater();
                    if (exitStatus != QProcess::NormalExit || exitCode != 0) {
                        setBusy(false);
                        status->setText(
                            state->copyTimedOut
                                ? tr("Copy timed out after 20 s. Check the WSL distro and "
                                     "run folder.")
                                : tr("Copy failed or copied files are missing. Check the "
                                     "WSL distro and run folder."));
                        return;
                    }
                    progressBar->setValue(state->copied);
                    QString message = tr("Copied and verified %1 files to %2.")
                                          .arg(state->copied)
                                          .arg(state->runFolder);
                    if (!state->optionalMissing.isEmpty()) {
                        message += QLatin1Char(' ') +
                                   tr("Not copied (missing): %1.")
                                       .arg(state->optionalMissing.join(QStringLiteral(", ")));
                    }
                    status->setText(tr("Checking esp-emu in WSL..."));

                    QProcess* checkProcess = new QProcess(&dialog);
                    QTimer* checkTimer = new QTimer(checkProcess);
                    checkTimer->setSingleShot(true);
                    connect(checkTimer, &QTimer::timeout, checkProcess,
                            [checkProcess, state] {
                                state->checkTimedOut = true;
                                checkProcess->kill();
                            });
                    checkTimer->start(15000);
                    const auto finishCheck = [&, checkProcess, state, message](bool started) {
                        checkProcess->deleteLater();
                        bool ok = false;
                        if (started) {
                            const QByteArray out =
                                checkProcess->readAllStandardOutput().trimmed();
                            const QByteArray err =
                                checkProcess->readAllStandardError().trimmed();
                            ok = checkProcess->exitStatus() == QProcess::NormalExit &&
                                 checkProcess->exitCode() == 0 && !out.isEmpty();
                            if (!ok) {
                                if (state->checkTimedOut) {
                                    appendLogLine(tr("[gui] esp-emu check timed out"), true);
                                } else {
                                    appendLogLine(
                                        tr("[gui] esp-emu check failed (exit %1): %2 %3")
                                            .arg(checkProcess->exitCode())
                                            .arg(QString::fromLocal8Bit(out))
                                            .arg(QString::fromLocal8Bit(err)),
                                        true);
                                }
                            }
                        } else {
                            appendLogLine(
                                tr("[gui] esp-emu check failed: could not run wsl.exe"),
                                true);
                        }
                        status->setText(
                            message + QLatin1Char('\n') +
                            (ok ? tr("esp-emu found in WSL distro '%1'.").arg(state->distro)
                                : tr("esp-emu not found in WSL distro '%1'.")
                                      .arg(state->distro)));
                        progressBar->setValue(state->totalSteps);
                        setBusy(false);
                    };
                    connect(checkProcess,
                            QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                            &dialog, [finishCheck](int, QProcess::ExitStatus) {
                                finishCheck(true);
                            });
                    connect(checkProcess, &QProcess::errorOccurred, &dialog,
                            [finishCheck](QProcess::ProcessError error) {
                                if (error == QProcess::FailedToStart) {
                                    finishCheck(false);
                                }
                            });
                    checkProcess->start(
                        QStringLiteral("wsl.exe"),
                        EmuProcessCommand::wslArguments(
                            state->distro, QStringLiteral("command -v esp-emu")));
                });
        copyTimer->start(20000);
        copyProcess->start(QStringLiteral("wsl.exe"),
                           EmuProcessCommand::wslArguments(state->distro, script));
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
    updateSdCardInfo();
}

void MainWindow::showRunFolderCheckError(const QString& details) {
    showRunFilesMessage(
        runFolderCheckErrorMessage(m_settings.wslDistro.trimmed(), details));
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

void MainWindow::onResetClicked() {
    sendControl(QStringLiteral("reset"));
    appendLogLine(tr("[gui] reset"), true);
    clearBatteryWire(true);
    resendBatterySettings();
    if (m_wires) {
        m_wires->pulse(QStringLiteral("display"));
    }
}

void MainWindow::onEnLowClicked() {
    sendControl(QStringLiteral("en low"));
    appendLogLine(tr("[gui] en low"), true);
    clearBatteryWire(true);
}

void MainWindow::onEnHighClicked() {
    sendControl(QStringLiteral("en high"));
    appendLogLine(tr("[gui] en high"), true);
    m_batteryWireSuppressed = false;
    resendBatterySettings();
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
        if (m_sdDock) {
            m_sdDock->setControlConnected(true);
        }
        if (m_touchNote) {
            m_touchNote->setText(tr("Ready. Click or drag the panel to tap."));
        }
        m_touchPoint.clear();
        m_touchLatencyMs = -1.0;
        updateTouchSummary();
        if (m_displayCard) {
            m_displayCard->setSummary(tr("%1×%2 · no frame").arg(m_frameWidth).arg(m_frameHeight));
        }
        m_pollTimer->start();
        m_batteryWireSuppressed = false;
        resendBatterySettings();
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
    clearBatteryWire(false);
    if (m_ledDock) {
        m_ledDock->reset();
    }
    if (m_sdDock) {
        m_sdDock->reset();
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
    tryStartPendingSwap();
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
    if (!m_controlConnected) {
        return;
    }
    if (command == sdEjectCommand() || command == sdInsertCommand()) {
        if (!reply.trimmed().startsWith(QStringLiteral("ok"))) {
            return;
        }
        const bool ejected = command == sdEjectCommand();
        if (m_sdDock) {
            m_sdDock->setCardInserted(
                !ejected, ejected ? tr("Card ejected. Insert it and press Reset chip to mount it.")
                                  : tr("Card inserted. Press Reset chip if the firmware does not mount it."));
        }
        if (m_wires) {
            m_wires->pulse(QStringLiteral("sd"));
        }
        appendLogLine(ejected ? tr("[gui] sd card ejected") : tr("[gui] sd card inserted"), true);
        return;
    }
    if (command == QStringLiteral("part battery state")) {
        BatteryReading reading;
        if (m_batteryDock && parseBatteryState(reply, &reading)) {
            m_batteryDock->setReadback(reading);
            if (m_wires && !m_batteryWireSuppressed) {
                m_wires->setActive(QStringLiteral("battery"), true);
            }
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
            if (m_wires && state.playing) {
                // The web page polls codec state every 250 ms with a 400 ms
                // pulse, so the wire stays lit while sound plays. This app
                // polls every 500 ms, so use a slightly longer pulse.
                m_wires->pulse(QStringLiteral("codec"), 550);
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
    if (m_wires) {
        m_wires->pulse(QStringLiteral("battery"));
    }
}

void MainWindow::onBatteryLoadRequested(int ma) {
    if (!m_controlConnected) {
        return;
    }
    sendControl(Macros::batteryLoadCommand(ma));
    requestBatteryState();
    if (m_wires) {
        m_wires->pulse(QStringLiteral("battery"));
    }
}

void MainWindow::onBatteryResistanceRequested(int mohm) {
    if (!m_controlConnected) {
        return;
    }
    sendControl(Macros::batteryResistanceCommand(mohm));
    requestBatteryState();
    if (m_wires) {
        m_wires->pulse(QStringLiteral("battery"));
    }
}

void MainWindow::onBatteryPowerRequested(bool usbPower) {
    if (!m_controlConnected) {
        return;
    }
    sendControl(Macros::batteryPowerCommand(usbPower));
    requestBatteryState();
    if (m_wires) {
        m_wires->pulse(QStringLiteral("battery"));
    }
}

void MainWindow::onAudioToneRequested(int hz) {
    if (!m_controlConnected) {
        return;
    }
    sendControl(QStringLiteral("part codec input set:tone-hz=") + QString::number(hz));
    requestAudioState();
    if (m_wires) {
        m_wires->pulse(QStringLiteral("codec"));
    }
}

void MainWindow::onAudioMicMuteRequested(bool muted) {
    if (!m_controlConnected) {
        return;
    }
    sendControl(QStringLiteral("part codec input set:mic-muted=%1").arg(muted ? 1 : 0));
    requestAudioState();
    if (m_wires) {
        m_wires->pulse(QStringLiteral("codec"));
    }
}

void MainWindow::requestBatteryState() {
    if (m_controlConnected) {
        sendControl(QStringLiteral("part battery state"));
    }
}

void MainWindow::resendBatterySettings() {
    if (!m_controlConnected || !m_batteryDock) {
        return;
    }
    sendControl(Macros::batterySetCommand(m_batteryDock->restMv()));
    sendControl(Macros::batteryResistanceCommand(m_batteryDock->resistanceMOhm()));
    sendControl(Macros::batteryPowerCommand(m_batteryDock->usbPowered()));
    sendControl(Macros::batteryLoadCommand(m_batteryDock->loadMa()));
    requestBatteryState();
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
    if (!m_controlConnected || !m_canvas) {
        return;
    }
    const bool hadFrame = m_canvas->hasFrame();
    m_canvas->applyFrame(update);
    if (!hadFrame && m_canvas->hasFrame()) {
        updateActions();
    }
    if (update.width > 0 && update.height > 0) {
        m_frameWidth = update.width;
        m_frameHeight = update.height;
    }
    if (update.rowCount > 0 && m_displayNote) {
        m_displayNote->setText(tr("Ready. Drag the panel to touch the display."));
    }
}

void MainWindow::onFrameTiming(double ms, double decodeMs, int firstRow, int rowCount) {
    if (!m_controlConnected) {
        return;
    }
    m_frameLabel->setText(
        tr("Frame: %1 ms (%2 rows)").arg(ms, 0, 'f', 1).arg(rowCount));
    if (m_displayCard) {
        m_displayCard->setSummary(tr("%1×%2 · frame %3 ms")
                                     .arg(m_frameWidth)
                                     .arg(m_frameHeight)
                                     .arg(ms, 0, 'f', 1));
    }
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
        appendLogLine(tr("[gui] UART disconnected"), true);
    }
    updateConnectionLabel();
    updateActions();
    tryStartPendingSwap();
}

void MainWindow::onUartLine(const QString& line) {
    appendLogLine(line, false);
    if (m_sdDock) {
        m_sdDock->applyLine(line);
    }
    if (m_wires && line.startsWith(QStringLiteral("SD:"))) {
        m_wires->pulse(QStringLiteral("sd"));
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
        m_touchLatencyMs = ms;
        updateTouchSummary();
        appendLogLine(QStringLiteral("[gui] touch to firmware log: %1 ms").arg(ms, 0, 'f', 1),
                      true);
        m_touchPending = false;
    }
}

void MainWindow::onEmuRunning(bool running) {
    if (!running) {
        clearBatteryWire(false);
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
        const bool startSwap = m_swapPending && !m_closing;
        m_swapPending = false;
        if (startSwap) {
            m_swapStartPending = true;
        }
        if (m_state == SessionState::Stopping) {
            setState(SessionState::Stopped);
        } else {
            updateConnectionLabel();
            updateActions();
        }
        maybeFinishClose();
        tryStartPendingSwap();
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
    if (m_wires && (line.contains(QStringLiteral("SoftAP")) ||
                    line.contains(QStringLiteral("BLE")))) {
        m_wires->pulse(QStringLiteral("radio"));
    }
    if (m_sdDock && isMissingSdImageError(line)) {
        m_sdDock->setMissingImage();
    }
}

void MainWindow::onTouchDown(int x, int y) {
    m_touchLabel->setText(QStringLiteral("Panel: %1,%2").arg(x).arg(y));
    m_touchPoint = QStringLiteral("%1,%2").arg(x).arg(y);
    updateTouchSummary();
    if (!m_controlConnected) {
        return;
    }
    if (m_wires) {
        m_wires->pulse(QStringLiteral("touch"));
    }
    m_touchTimer.start();
    m_touchPending = true;
    sendControl(QStringLiteral("part touch input down:%1,%2").arg(x).arg(y));
}

void MainWindow::onTouchMove(int x, int y) {
    m_touchLabel->setText(QStringLiteral("Panel: %1,%2").arg(x).arg(y));
    m_touchPoint = QStringLiteral("%1,%2").arg(x).arg(y);
    updateTouchSummary();
    if (m_controlConnected) {
        if (m_wires) {
            m_wires->pulse(QStringLiteral("touch"));
        }
        sendControl(QStringLiteral("part touch input move:%1,%2").arg(x).arg(y));
    }
}

void MainWindow::onTouchUp() {
    if (m_controlConnected) {
        if (m_wires) {
            m_wires->pulse(QStringLiteral("touch"));
        }
        sendControl(QStringLiteral("part touch input up"));
    }
}

void MainWindow::onHoverPosition(int x, int y) {
    if (x >= 0 && y >= 0) {
        m_touchLabel->setText(QStringLiteral("Panel: %1,%2").arg(x).arg(y));
        m_touchPoint = QStringLiteral("%1,%2").arg(x).arg(y);
    } else {
        m_touchLabel->setText(tr("Panel: -"));
        m_touchPoint.clear();
    }
    updateTouchSummary();
}

void MainWindow::onAlwaysOnTopToggled(bool on) {
    const bool wasVisible = isVisible();
    setWindowFlag(Qt::WindowStaysOnTopHint, on);
    if (wasVisible) {
        show();
    }
}

void MainWindow::onMacroResetReady() {
    if (!m_controlConnected) {
        return;
    }
    sendControl(QStringLiteral("reset"));
    appendLogLine(tr("[gui] macro: reset, waiting for STAGE: ready"), true);
    clearBatteryWire(true);
    resendBatterySettings();
    if (m_wires) {
        m_wires->pulse(QStringLiteral("display"));
    }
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
    if (m_wires) {
        m_wires->pulse(QStringLiteral("touch"));
    }
    m_tapReleaseTimer->start();
}

void MainWindow::onTapReleaseTimeout() {
    sendControl(Macros::tapUpCommand());
    if (m_wires) {
        m_wires->pulse(QStringLiteral("touch"));
    }
}

void MainWindow::onMacroBattery() {
    if (!m_controlConnected) {
        return;
    }
    sendControl(Macros::batterySetCommand(3600));
    requestBatteryState();
    if (m_wires) {
        m_wires->pulse(QStringLiteral("battery"));
    }
    appendLogLine(tr("[gui] macro: battery 3.60 V"), true);
}
