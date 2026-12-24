#include <QAction>
#include <QApplication>
#include <QByteArray>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QCoreApplication>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QHostAddress>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QMetaType>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSet>
#include <QSettings>
#include <QSize>
#include <QSlider>
#include <QSpinBox>
#include <QStatusBar>
#include <QString>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextDocument>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>

#include <cstdio>

#include "DisplayCanvas.hpp"
#include "EmuProcess.hpp"
#include "FrameStore.hpp"
#include "LayoutPreset.hpp"
#include "MainWindow.hpp"

namespace {

int g_checks = 0;
int g_failures = 0;

void check(bool ok, const char* expression, int line) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
    }
}

#define CHECK(expression) check((expression), #expression, __LINE__)

template <typename Predicate>
bool waitUntil(Predicate condition, int timeoutMs = 5000) {
    QElapsedTimer timer;
    timer.start();
    while (!condition()) {
        if (timer.elapsed() > timeoutMs) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return true;
}

void showHidden(QWidget* widget) {
    widget->setAttribute(Qt::WA_DontShowOnScreen, true);
    widget->show();
}

void closeHidden(QWidget* widget) {
    showHidden(widget);
    widget->close();
}

class FakeEmuProcess : public EmuProcess {
public:
    int startCount = 0;
    int stopCount = 0;
    QString lastDistro;
    QString lastRunFolder;
    quint16 lastUartPort = 0;
    quint16 lastControlPort = 0;
    QString lastAudioWavPath;
    QString lastBleHciBackend;

    void start(const QString& distro, const QString& runFolder, quint16 uartPort,
               quint16 controlPort, const QString& audioWavPath,
               const QString& bleHciBackend) override {
        ++startCount;
        lastDistro = distro;
        lastRunFolder = runFolder;
        lastUartPort = uartPort;
        lastControlPort = controlPort;
        lastAudioWavPath = audioWavPath;
        lastBleHciBackend = bleHciBackend;
        QFile wavFile(audioWavPath);
        if (wavFile.open(QIODevice::WriteOnly)) {
            wavFile.close();
        }
        m_running = true;
        emit runningChanged(true);
        emit outputLine(QStringLiteral(
            "[INFO  machine] WiFi SoftAP: WPA2/WPA3 transition enabled (PWE Both) "
            "for SSID 'myssid'"));
    }

    void stop() override {
        if (m_stopping || !m_running) {
            return;
        }
        ++stopCount;
        m_stopping = true;
        emit stoppingChanged(true);
        QTimer::singleShot(10, this, [this] {
            if (!m_stopping) {
                return;
            }
            m_running = false;
            emit runningChanged(false);
            m_stopping = false;
            emit stoppingChanged(false);
        });
    }

    bool isRunning() const override { return m_running; }
    bool isStopping() const override { return m_stopping; }
    bool isActive() const override { return m_running || m_stopping; }
    bool needsRunFolderCheck() const override { return false; }

private:
    bool m_running = false;
    bool m_stopping = false;
};

class FakeTcpServer : public QObject {
public:
    explicit FakeTcpServer(QObject* parent = nullptr) : QObject(parent) {
        connect(&m_server, &QTcpServer::newConnection, this, &FakeTcpServer::onNewConnection);
    }

    bool listen() { return m_server.listen(QHostAddress::LocalHost, 0); }
    quint16 port() const { return m_server.serverPort(); }

    int connections = 0;
    int disconnects = 0;

protected:
    virtual void onPeerConnected(QTcpSocket* socket) = 0;
    QTcpSocket* peer() const { return m_peer; }

private:
    void onNewConnection() {
        while (m_server.hasPendingConnections()) {
            QTcpSocket* socket = m_server.nextPendingConnection();
            if (m_peer) {
                m_peer->disconnect(this);
                m_peer->abort();
                m_peer->deleteLater();
            }
            m_peer = socket;
            ++connections;
            connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
                if (socket != m_peer) {
                    return;
                }
                m_peer = nullptr;
                ++disconnects;
                socket->deleteLater();
            });
            onPeerConnected(socket);
        }
    }

    QTcpServer m_server;
    QTcpSocket* m_peer = nullptr;
};

class FakeControlServer : public FakeTcpServer {
public:
    using FakeTcpServer::FakeTcpServer;

    bool hasCommand(const QString& command) const { return commands.contains(command); }

private:
    static QByteArray replyFor(const QString& command) {
        if (command == QStringLiteral("part display input redraw") ||
            command == QStringLiteral("part display render") ||
            command == QStringLiteral("ping")) {
            return QByteArrayLiteral("ok");
        }
        if (command == QStringLiteral("part battery state")) {
            return QByteArrayLiteral(
                "ok battery_mv=3647 adc_mv=1824 ocv_mv=3700 load_ma=355 drop_mv=53");
        }
        if (command == QStringLiteral("part led state")) {
            return QByteArrayLiteral("ok frames=0 pixels=0");
        }
        if (command == QStringLiteral("part codec state")) {
            return QByteArrayLiteral(
                "ok playing=false level-dbfs=-99 volume-db=0 muted=false "
                "amplifier=true play-hz=16000 record-hz=16000 mic-enabled=true "
                "mic-muted=true tone-hz=0");
        }
        return QByteArrayLiteral("err unknown command");
    }

    void onPeerConnected(QTcpSocket* socket) override {
        m_buffer.clear();
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
            if (socket != peer()) {
                return;
            }
            readCommands();
        });
    }

    void readCommands() {
        QTcpSocket* socket = peer();
        m_buffer.append(socket->readAll());
        for (;;) {
            const qsizetype pos = m_buffer.indexOf('\n');
            if (pos < 0) {
                break;
            }
            QByteArray line = m_buffer.left(pos);
            m_buffer.remove(0, pos + 1);
            while (line.endsWith('\r')) {
                line.chop(1);
            }
            const QString command = QString::fromUtf8(line).trimmed();
            if (command.isEmpty()) {
                continue;
            }
            commands.insert(command);
            socket->write(replyFor(command) + QByteArrayLiteral("\n"));
            socket->flush();
        }
    }

    QByteArray m_buffer;
    QSet<QString> commands;
};

class FakeUartServer : public FakeTcpServer {
public:
    using FakeTcpServer::FakeTcpServer;

private:
    void onPeerConnected(QTcpSocket* socket) override {
        socket->write("STAGE: boot\nSTAGE: ready\n");
        socket->flush();
    }
};

} // namespace

int main(int argc, char** argv) {
    QTemporaryDir settingsDir;
    if (!settingsDir.isValid()) {
        std::fprintf(stderr, "es3c28p-gui-smoke: settings temp folder failed\n");
        return 1;
    }
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDir.path());

    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("OZtistic"));
    QApplication::setApplicationName(QStringLiteral("es3c28p-gui-smoke"));
    qRegisterMetaType<FrameUpdate>("FrameUpdate");

    FakeControlServer startControl;
    FakeUartServer startUart;
    FakeControlServer attachControl;
    FakeUartServer attachUart;
    CHECK(startControl.listen());
    CHECK(startUart.listen());
    CHECK(attachControl.listen());
    CHECK(attachUart.listen());
    if (startControl.port() == 0 || startUart.port() == 0 ||
        attachControl.port() == 0 || attachUart.port() == 0) {
        std::fprintf(stderr, "es3c28p-gui-smoke: fake server start failed\n");
        return 1;
    }

    {
        QSettings store;
        store.setValue(QStringLiteral("connection/host"), QStringLiteral("127.0.0.1"));
        store.setValue(QStringLiteral("connection/uartPort"), startUart.port());
        store.setValue(QStringLiteral("connection/controlPort"), startControl.port());
        store.setValue(QStringLiteral("emulator/wslDistro"), QStringLiteral("SmokeDistro"));
        store.setValue(QStringLiteral("emulator/runFolder"), QStringLiteral("/smoke/run"));
        store.sync();
    }

    FakeEmuProcess* fakeProcess = new FakeEmuProcess();
    MainWindow window(fakeProcess);

    QAction* startAction = window.findChild<QAction*>(QStringLiteral("StartAction"));
    QAction* stopAction = window.findChild<QAction*>(QStringLiteral("StopAction"));
    QLabel* connectionLabel = window.findChild<QLabel*>(QStringLiteral("ConnectionLabel"));
    QLabel* stageLabel = window.findChild<QLabel*>(QStringLiteral("StageLabel"));
    QLabel* frameLabel = window.findChild<QLabel*>(QStringLiteral("FrameLabel"));
    QDockWidget* radioDock = window.findChild<QDockWidget*>(QStringLiteral("RadioDock"));
    QDockWidget* audioDock = window.findChild<QDockWidget*>(QStringLiteral("AudioDock"));
    CHECK(startAction != nullptr);
    CHECK(stopAction != nullptr);
    CHECK(connectionLabel != nullptr);
    CHECK(stageLabel != nullptr);
    CHECK(frameLabel != nullptr);
    CHECK(radioDock != nullptr);
    CHECK(audioDock != nullptr);
    if (!startAction || !stopAction || !connectionLabel || !stageLabel || !frameLabel ||
        !radioDock || !audioDock) {
        return 1;
    }
    const auto dockHasText = [](QDockWidget* dock, const QString& text) {
        if (!dock) {
            return false;
        }
        for (QLabel* label : dock->findChildren<QLabel*>()) {
            if (label->text() == text) {
                return true;
            }
        }
        return false;
    };
    QAction* focusAction = window.findChild<QAction*>(QStringLiteral("FocusAction"));
    QAction* onTopAction = window.findChild<QAction*>(QStringLiteral("AlwaysOnTopAction"));
    QAction* macroResetAction =
        window.findChild<QAction*>(QStringLiteral("MacroResetReadyAction"));
    QAction* macroTapAction =
        window.findChild<QAction*>(QStringLiteral("MacroTapCenterAction"));
    QAction* macroBatteryAction =
        window.findChild<QAction*>(QStringLiteral("MacroBatteryAction"));
    QComboBox* layoutBox = window.findChild<QComboBox*>(QStringLiteral("LayoutPresetBox"));
    QPlainTextEdit* logEdit = window.findChild<QPlainTextEdit*>();
    QPushButton* saveLogButton = window.findChild<QPushButton*>(QStringLiteral("SaveLogButton"));
    QDockWidget* uartLogDock =
        window.findChild<QDockWidget*>(QStringLiteral("UartLogDock"));
    QDockWidget* batteryDock = window.findChild<QDockWidget*>(QStringLiteral("BatteryDock"));
    QDockWidget* sdDock = window.findChild<QDockWidget*>(QStringLiteral("SdCardDock"));
    QDockWidget* ledDock = window.findChild<QDockWidget*>(QStringLiteral("LedDock"));
    QPushButton* landscapeButton =
        window.findChild<QPushButton*>(QStringLiteral("LandscapeButton"));
    CHECK(focusAction != nullptr);
    CHECK(onTopAction != nullptr);
    CHECK(macroResetAction != nullptr);
    CHECK(macroTapAction != nullptr);
    CHECK(macroBatteryAction != nullptr);
    CHECK(layoutBox != nullptr);
    CHECK(logEdit != nullptr);
    CHECK(saveLogButton != nullptr);
    CHECK(uartLogDock != nullptr);
    CHECK(batteryDock != nullptr);
    CHECK(sdDock != nullptr);
    CHECK(ledDock != nullptr);
    CHECK(landscapeButton != nullptr);
    if (!focusAction || !onTopAction || !macroResetAction || !macroTapAction ||
        !macroBatteryAction || !layoutBox || !logEdit || !saveLogButton || !uartLogDock ||
        !batteryDock || !sdDock || !ledDock || !landscapeButton) {
        return 1;
    }
    CHECK(landscapeButton->isCheckable() && !landscapeButton->isChecked());
    CHECK(landscapeButton->text() == QStringLiteral("Rotate to landscape"));
    CHECK(!landscapeButton->toolTip().isEmpty());
    DisplayCanvas* canvas = window.findChild<DisplayCanvas*>();
    CHECK(canvas != nullptr);
    if (canvas) {
        landscapeButton->click();
        CHECK(canvas->landscape() && landscapeButton->isChecked());
        CHECK(landscapeButton->text() == QStringLiteral("Back to portrait"));
        landscapeButton->click();
        CHECK(!canvas->landscape() && !landscapeButton->isChecked());
        CHECK(landscapeButton->text() == QStringLiteral("Rotate to landscape"));
    }

    // The Test tools menu holds the pin and quick test actions.
    QToolButton* testToolsButton =
        window.findChild<QToolButton*>(QStringLiteral("TestToolsButton"));
    QMenu* testToolsMenu = window.findChild<QMenu*>(QStringLiteral("TestToolsMenu"));
    CHECK(testToolsButton != nullptr);
    CHECK(testToolsMenu != nullptr);
    if (testToolsButton) {
        CHECK(testToolsButton->menu() == testToolsMenu);
        CHECK(!testToolsButton->toolTip().isEmpty());
    }
    if (testToolsMenu) {
        const QList<QAction*> menuActions = testToolsMenu->actions();
        CHECK(menuActions.contains(macroResetAction));
        CHECK(menuActions.contains(macroTapAction));
        CHECK(menuActions.contains(macroBatteryAction));
        for (QAction* action : menuActions) {
            if (action->isSeparator()) {
                continue;
            }
            CHECK(!action->toolTip().isEmpty());
        }
    }
    QToolBar* mainToolBar = window.findChild<QToolBar*>(QStringLiteral("MainToolBar"));
    CHECK(mainToolBar != nullptr);
    if (mainToolBar) {
        for (QAction* action : mainToolBar->actions()) {
            if (action->isSeparator() || action->text().isEmpty()) {
                continue;
            }
            CHECK(!action->toolTip().isEmpty());
        }
    }
    for (QWidget* control : window.findChildren<QWidget*>()) {
        if (qobject_cast<QPushButton*>(control) || qobject_cast<QComboBox*>(control) ||
            qobject_cast<QSpinBox*>(control) || qobject_cast<QSlider*>(control) ||
            qobject_cast<QCheckBox*>(control)) {
            CHECK(!control->toolTip().isEmpty());
        }
    }
    CHECK(!logEdit->toolTip().isEmpty());
    if (window.statusBar()) {
        for (QLabel* label : window.statusBar()->findChildren<QLabel*>()) {
            CHECK(!label->toolTip().isEmpty());
        }
    }
    CHECK(layoutBox->currentData().toInt() == int(LayoutPreset::Demo));
    CHECK(!uartLogDock->isHidden() && !batteryDock->isHidden());
    CHECK(radioDock->isHidden() && audioDock->isHidden() && sdDock->isHidden() &&
          ledDock->isHidden());
    CHECK(dockHasText(audioDock, QStringLiteral("Press Start to see the sound values.")));
    CHECK(dockHasText(batteryDock,
                      QStringLiteral("Press Start to see the battery values and set the load.")));
    CHECK(dockHasText(sdDock, QStringLiteral("Press Start to see the SD card.")));
    CHECK(dockHasText(ledDock,
                      QStringLiteral("Press Start to see the LED color and frame count.")));
    CHECK(dockHasText(radioDock,
                      QStringLiteral("Press Start to see Wi-Fi and Bluetooth state.")));

    CHECK(startAction->isEnabled());
    CHECK(!stopAction->isEnabled());
    CHECK(!macroResetAction->isEnabled());
    CHECK(!macroTapAction->isEnabled());
    CHECK(!macroBatteryAction->isEnabled());
    CHECK(connectionLabel->text() == QStringLiteral("Stopped"));

    // Start: fake process launches, control and UART connect, and the dock poll
    // commands reach the fake control server.
    startAction->trigger();
    CHECK(fakeProcess->startCount == 1);
    CHECK(fakeProcess->lastDistro == QStringLiteral("SmokeDistro"));
    CHECK(fakeProcess->lastRunFolder == QStringLiteral("/smoke/run"));
    CHECK(fakeProcess->lastUartPort == startUart.port());
    CHECK(fakeProcess->lastControlPort == startControl.port());
    CHECK(fakeProcess->lastAudioWavPath.endsWith(QStringLiteral(".wav")));
    CHECK(fakeProcess->lastBleHciBackend.isEmpty());
    CHECK(waitUntil([&] {
        return startControl.connections >= 1 && startUart.connections >= 1 &&
               startControl.hasCommand(QStringLiteral("part display input redraw")) &&
               startControl.hasCommand(QStringLiteral("part display render")) &&
               startControl.hasCommand(QStringLiteral("part battery state")) &&
               startControl.hasCommand(QStringLiteral("part led state")) &&
               startControl.hasCommand(QStringLiteral("part codec state")) &&
               startControl.hasCommand(QStringLiteral("ping")) &&
               stageLabel->text() == QStringLiteral("Stage: ready") &&
               dockHasText(radioDock, QStringLiteral("Wi-Fi: SoftAP")) &&
               dockHasText(radioDock, QStringLiteral("SSID: myssid")) &&
               dockHasText(radioDock, 
                   QStringLiteral("Security: WPA2/WPA3 transition enabled (PWE Both)")) &&
               dockHasText(radioDock, QStringLiteral("BLE backend: Built-in virtual controller")) &&
               dockHasText(radioDock, QStringLiteral("BLE state: ELF passed")) &&
               dockHasText(audioDock, QStringLiteral("Live audio: Starting")) &&
               connectionLabel->text() == QStringLiteral("Connected (WSL)");
    }));
    CHECK(!startAction->isEnabled());
    CHECK(stopAction->isEnabled());

    // M3 polish: focus mode, layout presets, always-on-top, and macros.
    CHECK(macroResetAction->isEnabled());
    CHECK(macroTapAction->isEnabled());
    CHECK(macroBatteryAction->isEnabled());
    focusAction->setChecked(true);
    CHECK(radioDock->isHidden() && audioDock->isHidden() && uartLogDock->isHidden() &&
          batteryDock->isHidden() && sdDock->isHidden() && ledDock->isHidden());
    focusAction->setChecked(false);
    CHECK(!uartLogDock->isHidden() && !batteryDock->isHidden());
    CHECK(radioDock->isHidden() && audioDock->isHidden() && sdDock->isHidden() &&
          ledDock->isHidden());

    layoutBox->setCurrentIndex(layoutBox->findData(int(LayoutPreset::DeviceOnly)));
    CHECK(radioDock->isHidden() && audioDock->isHidden() && uartLogDock->isHidden() &&
          batteryDock->isHidden() && sdDock->isHidden() && ledDock->isHidden());
    layoutBox->setCurrentIndex(layoutBox->findData(int(LayoutPreset::Demo)));
    CHECK(!uartLogDock->isHidden() && !batteryDock->isHidden());
    CHECK(radioDock->isHidden() && audioDock->isHidden() && sdDock->isHidden() &&
          ledDock->isHidden());
    layoutBox->setCurrentIndex(layoutBox->findData(int(LayoutPreset::All)));
    CHECK(!radioDock->isHidden() && !audioDock->isHidden() && !uartLogDock->isHidden() &&
          !batteryDock->isHidden() && !sdDock->isHidden() && !ledDock->isHidden());

    window.show();
    CHECK(window.isVisible());
    onTopAction->setChecked(true);
    CHECK(window.windowFlags().testFlag(Qt::WindowStaysOnTopHint));
    CHECK(window.isVisible());
    onTopAction->setChecked(false);
    CHECK(!window.windowFlags().testFlag(Qt::WindowStaysOnTopHint));
    CHECK(window.isVisible());

    macroResetAction->trigger();
    CHECK(waitUntil([&] { return startControl.hasCommand(QStringLiteral("reset")); }));
    CHECK(QMetaObject::invokeMethod(&window, "onUartLine", Qt::DirectConnection,
                                    Q_ARG(QString, QStringLiteral("STAGE: ready"))));
    CHECK(logEdit->toPlainText().contains(QStringLiteral("[gui] macro: reset ready")));
    macroTapAction->trigger();
    CHECK(waitUntil([&] {
        return startControl.hasCommand(QStringLiteral("part touch input down:120,160")) &&
               startControl.hasCommand(QStringLiteral("part touch input up"));
    }));
    macroBatteryAction->trigger();
    CHECK(waitUntil([&] {
        return startControl.hasCommand(
            QStringLiteral("part battery input set:voltage=3.60"));
    }));

    // Battery dock: load readback, auto-moved voltage slider, load controls.
    QSlider* batterySlider =
        batteryDock->findChild<QSlider*>(QStringLiteral("BatteryVoltageSlider"));
    QSpinBox* resistanceBox =
        batteryDock->findChild<QSpinBox*>(QStringLiteral("BatteryResistanceBox"));
    QPushButton* idleButton =
        batteryDock->findChild<QPushButton*>(QStringLiteral("BatteryIdleButton"));
    QPushButton* wifiButton =
        batteryDock->findChild<QPushButton*>(QStringLiteral("BatteryWifiTxButton"));
    CHECK(batterySlider != nullptr);
    CHECK(resistanceBox != nullptr);
    CHECK(idleButton != nullptr);
    CHECK(wifiButton != nullptr);
    CHECK(waitUntil([&] {
        return dockHasText(batteryDock, QStringLiteral("Battery: 3647 mV")) &&
               dockHasText(batteryDock, QStringLiteral("ADC: 1824 mV")) &&
               dockHasText(batteryDock, QStringLiteral("Drop: 53 mV")) &&
               dockHasText(batteryDock, QStringLiteral("Rest: 3.70 V (3700 mV)")) &&
               batterySlider && batterySlider->value() == 3647;
    }));
    if (wifiButton) {
        wifiButton->click();
        CHECK(waitUntil([&] {
            return startControl.hasCommand(
                QStringLiteral("part battery input set:load-ma=355"));
        }));
    }
    if (idleButton) {
        idleButton->click();
        CHECK(waitUntil([&] {
            return startControl.hasCommand(
                QStringLiteral("part battery input set:load-ma=40"));
        }));
    }
    if (resistanceBox) {
        resistanceBox->setValue(200);
        CHECK(waitUntil([&] {
            return startControl.hasCommand(
                QStringLiteral("part battery input set:resistance-mohm=200"));
        }));
    }

    // UART log colour coding: STAGE: ready is bold green; errors are red.
    const auto checkLogBlock = [logEdit](const QString& text, const QColor& color, bool bold) {
        for (QTextBlock block = logEdit->document()->begin(); block.isValid();
             block = block.next()) {
            if (block.text() != text) {
                continue;
            }
            const QTextCharFormat format = block.begin().fragment().charFormat();
            if (format.foreground().color() != color) {
                return false;
            }
            return bold ? format.fontWeight() >= QFont::Bold
                        : format.fontWeight() < QFont::Bold;
        }
        return false;
    };
    CHECK(checkLogBlock(QStringLiteral("STAGE: ready"), QColor(QStringLiteral("#2e7d32")),
                        true));
    CHECK(checkLogBlock(QStringLiteral("STAGE: boot"), QColor(QStringLiteral("#2e7d32")),
                        false));
    CHECK(QMetaObject::invokeMethod(
        &window, "onUartLine", Qt::DirectConnection,
        Q_ARG(QString, QStringLiteral("BATTERY: adc_mv=1850 battery_mv=3700"))));
    CHECK(checkLogBlock(QStringLiteral("BATTERY: adc_mv=1850 battery_mv=3700"),
                        QColor(QStringLiteral("#b25e00")), false));
    CHECK(QMetaObject::invokeMethod(&window, "onUartLine", Qt::DirectConnection,
                                    Q_ARG(QString, QStringLiteral("E (12) test error"))));
    CHECK(checkLogBlock(QStringLiteral("E (12) test error"),
                        QColor(QStringLiteral("#c62828")), true));

    // UART log wraps on screen only; the stored line stays one line.
    CHECK(logEdit->lineWrapMode() == QPlainTextEdit::WidgetWidth);
    const QString longLine = QStringLiteral("LONG ") + QString(400, QLatin1Char('x'));
    CHECK(QMetaObject::invokeMethod(&window, "onUartLine", Qt::DirectConnection,
                                    Q_ARG(QString, longLine)));
    CHECK(logEdit->toPlainText().contains(longLine));

    CHECK(QMetaObject::invokeMethod(
        &window, "onEmuOutput", Qt::DirectConnection,
        Q_ARG(QString, QStringLiteral(
                       "[INFO  periph::radio::ble_hci] BLE: 8 functions intercepted "
                       "(ESP32/C3/S3 controller, VHCI)"))));
    CHECK(waitUntil([&] {
        return dockHasText(radioDock, QStringLiteral("BLE state: 8 functions intercepted"));
    }));
    CHECK(QMetaObject::invokeMethod(&window, "onFrameTiming", Qt::DirectConnection,
                                    Q_ARG(double, 5.0), Q_ARG(double, 1.0),
                                    Q_ARG(int, 0), Q_ARG(int, 47)));
    CHECK(frameLabel->text() == QStringLiteral("Frame: 5.0 ms (47 rows)"));

    // Stop: fake process stops, sockets close, and the window returns to Stopped.
    stopAction->trigger();
    CHECK(fakeProcess->stopCount == 1);
    CHECK(waitUntil([&] {
        return !fakeProcess->isActive() &&
               connectionLabel->text() == QStringLiteral("Stopped") &&
               stageLabel->text() == QStringLiteral("Stage: -") &&
               frameLabel->text() == QStringLiteral("Frame: -") &&
               dockHasText(radioDock, QStringLiteral("Wi-Fi: -")) &&
               dockHasText(radioDock, QStringLiteral("SSID: -")) &&
               dockHasText(radioDock, QStringLiteral("Security: -")) &&
               dockHasText(radioDock, QStringLiteral("BLE backend: -")) &&
               dockHasText(radioDock, QStringLiteral("BLE state: -")) &&
               dockHasText(audioDock, QStringLiteral("Live audio: -")) &&
               !QFileInfo::exists(fakeProcess->lastAudioWavPath) &&
               !macroResetAction->isEnabled() &&
               startAction->isEnabled() && !stopAction->isEnabled() &&
               startControl.disconnects >= 1 && startUart.disconnects >= 1;
    }));

    // Attach: connect to a second fake server pair without starting a process.
    window.attachToHost(QStringLiteral("127.0.0.1"), attachUart.port(), attachControl.port());
    CHECK(fakeProcess->startCount == 1);
    CHECK(waitUntil([&] {
        return attachControl.connections >= 1 && attachUart.connections >= 1 &&
               attachControl.hasCommand(QStringLiteral("part display input redraw")) &&
               attachControl.hasCommand(QStringLiteral("part display render")) &&
               attachControl.hasCommand(QStringLiteral("part battery state")) &&
               attachControl.hasCommand(QStringLiteral("part led state")) &&
               attachControl.hasCommand(QStringLiteral("part codec state")) &&
               stageLabel->text() == QStringLiteral("Stage: ready") &&
               connectionLabel->text() == QStringLiteral("Connected (attached)");
    }));
    CHECK(!startAction->isEnabled());
    CHECK(stopAction->isEnabled());
    {
        QSettings store;
        CHECK(store.value(QStringLiteral("connection/uartPort")).toUInt() == attachUart.port());
        CHECK(store.value(QStringLiteral("connection/controlPort")).toUInt() ==
              attachControl.port());
    }

    // Stop in attached mode disconnects only, with no process stop call.
    stopAction->trigger();
    CHECK(fakeProcess->stopCount == 1);
    CHECK(waitUntil([&] {
        return connectionLabel->text() == QStringLiteral("Stopped") &&
               startAction->isEnabled() && !stopAction->isEnabled() &&
               attachControl.disconnects >= 1 && attachUart.disconnects >= 1;
    }));

    // Layout save: close the shown window and check that the geometry and
    // dock state are written and restored, including a floating dock.
    window.resize(1000, 800);
    if (audioDock) {
        audioDock->setFloating(true);
    }
    showHidden(&window);
    QCoreApplication::processEvents();
    window.close();
    {
        QSettings saved;
        CHECK(!saved.value(QStringLiteral("window/geometry")).toByteArray().isEmpty());
        CHECK(!saved.value(QStringLiteral("window/dockState")).toByteArray().isEmpty());
    }
    {
        FakeEmuProcess* restoredProcess = new FakeEmuProcess();
        MainWindow restored(restoredProcess);
        CHECK(restored.size() == QSize(1000, 800));
        QDockWidget* restoredAudio =
            restored.findChild<QDockWidget*>(QStringLiteral("AudioDock"));
        CHECK(restoredAudio != nullptr);
        if (restoredAudio) {
            CHECK(restoredAudio->isFloating());
        }
        QComboBox* restoredLayout =
            restored.findChild<QComboBox*>(QStringLiteral("LayoutPresetBox"));
        CHECK(restoredLayout != nullptr);
        if (restoredLayout) {
            CHECK(restoredLayout->currentData().toInt() == int(LayoutPreset::All));
        }
        closeHidden(&restored);
    }

    // Invalid saved data must leave the default window size and dock layout.
    {
        QSettings store;
        store.setValue(QStringLiteral("window/geometry"), QByteArrayLiteral("invalid"));
        store.setValue(QStringLiteral("window/dockState"), QByteArrayLiteral("invalid"));
        store.sync();
    }
    {
        FakeEmuProcess* fallbackProcess = new FakeEmuProcess();
        MainWindow fallback(fallbackProcess);
        CHECK(fallback.size() == QSize(1020, 800));
        QDockWidget* audio = fallback.findChild<QDockWidget*>(QStringLiteral("AudioDock"));
        QDockWidget* battery =
            fallback.findChild<QDockWidget*>(QStringLiteral("BatteryDock"));
        QDockWidget* logDock =
            fallback.findChild<QDockWidget*>(QStringLiteral("UartLogDock"));
        CHECK(audio != nullptr);
        CHECK(battery != nullptr);
        CHECK(logDock != nullptr);
        if (audio) {
            CHECK(!audio->isFloating());
            CHECK(fallback.dockWidgetArea(audio) == Qt::LeftDockWidgetArea);
        }
        if (battery) {
            CHECK(fallback.dockWidgetArea(battery) == Qt::RightDockWidgetArea);
        }
        if (logDock) {
            CHECK(fallback.dockWidgetArea(logDock) == Qt::BottomDockWidgetArea);
        }
        QDockWidget* sd =
            fallback.findChild<QDockWidget*>(QStringLiteral("SdCardDock"));
        QDockWidget* radio =
            fallback.findChild<QDockWidget*>(QStringLiteral("RadioDock"));
        CHECK(sd != nullptr && sd->isHidden());
        CHECK(radio != nullptr && radio->isHidden());
        QComboBox* fallbackLayout =
            fallback.findChild<QComboBox*>(QStringLiteral("LayoutPresetBox"));
        CHECK(fallbackLayout != nullptr);
        if (fallbackLayout) {
            CHECK(fallbackLayout->currentData().toInt() == int(LayoutPreset::Demo));
        }
        closeHidden(&fallback);
    }

    // Save timing: close while the process is active must wait for the stop
    // and save the layout only when the close is accepted.
    {
        QSettings store;
        store.remove(QStringLiteral("window/geometry"));
        store.remove(QStringLiteral("window/dockState"));
        store.setValue(QStringLiteral("connection/uartPort"), startUart.port());
        store.setValue(QStringLiteral("connection/controlPort"), startControl.port());
        store.sync();
    }
    {
        const int beforeControl = startControl.connections;
        const int beforeUart = startUart.connections;
        FakeEmuProcess* closeProcess = new FakeEmuProcess();
        MainWindow closingWindow(closeProcess);
        showHidden(&closingWindow);
        QAction* start = closingWindow.findChild<QAction*>(QStringLiteral("StartAction"));
        QLabel* connection =
            closingWindow.findChild<QLabel*>(QStringLiteral("ConnectionLabel"));
        CHECK(start != nullptr);
        CHECK(connection != nullptr);
        if (start && connection) {
            start->trigger();
            CHECK(waitUntil([&] {
                return startControl.connections > beforeControl &&
                       startUart.connections > beforeUart &&
                       connection->text() == QStringLiteral("Connected (WSL)");
            }));
            closingWindow.close();
            CHECK(closeProcess->stopCount == 1);
            CHECK(closingWindow.isVisible());
            QSettings store;
            store.sync();
            CHECK(!store.contains(QStringLiteral("window/geometry")));
            CHECK(!store.contains(QStringLiteral("window/dockState")));
            CHECK(waitUntil([&] {
                if (closeProcess->isActive() || closingWindow.isVisible()) {
                    return false;
                }
                QSettings saved;
                saved.sync();
                return saved.contains(QStringLiteral("window/geometry")) &&
                       saved.contains(QStringLiteral("window/dockState"));
            }));
        }
    }

    // An older saved dock state with no RadioDock must keep the new dock.
    QByteArray oldDockState;
    {
        QMainWindow oldWindow;
        QToolBar* bar = oldWindow.addToolBar(QStringLiteral("Main"));
        bar->setObjectName(QStringLiteral("MainToolBar"));
        const auto addDock = [&](const QString& name, Qt::DockWidgetArea area) {
            QDockWidget* dock = new QDockWidget(name, &oldWindow);
            dock->setObjectName(name);
            oldWindow.addDockWidget(area, dock);
        };
        addDock(QStringLiteral("UartLogDock"), Qt::BottomDockWidgetArea);
        addDock(QStringLiteral("BatteryDock"), Qt::RightDockWidgetArea);
        addDock(QStringLiteral("SdCardDock"), Qt::RightDockWidgetArea);
        addDock(QStringLiteral("LedDock"), Qt::RightDockWidgetArea);
        addDock(QStringLiteral("AudioDock"), Qt::LeftDockWidgetArea);
        oldDockState = oldWindow.saveState();
    }
    {
        QSettings store;
        store.remove(QStringLiteral("window/geometry"));
        store.setValue(QStringLiteral("window/dockState"), oldDockState);
        store.sync();
    }
    {
        FakeEmuProcess* oldStateProcess = new FakeEmuProcess();
        MainWindow oldStateWindow(oldStateProcess);
        QDockWidget* radio = oldStateWindow.findChild<QDockWidget*>(QStringLiteral("RadioDock"));
        CHECK(radio != nullptr);
        if (radio) {
            CHECK(!radio->isFloating());
            CHECK(oldStateWindow.dockWidgetArea(radio) == Qt::LeftDockWidgetArea);
            CHECK(radio->isHidden());
            QComboBox* oldLayout =
                oldStateWindow.findChild<QComboBox*>(QStringLiteral("LayoutPresetBox"));
            CHECK(oldLayout != nullptr);
            if (oldLayout) {
                oldLayout->setCurrentIndex(oldLayout->findData(int(LayoutPreset::All)));
                CHECK(!radio->isHidden());
            }
        }
        closeHidden(&oldStateWindow);
    }

    // Landscape canvas: the picture turns 90 degrees anticlockwise, touch
    // maps back to the portrait panel, and the screenshot is 320 x 240.
    {
        QTemporaryDir shots;
        CHECK(shots.isValid());
        DisplayCanvas canvasWidget;
        FrameUpdate frame;
        frame.width = 240;
        frame.height = 320;
        frame.firstRow = 0;
        frame.rowCount = 320;
        frame.rgba.assign(240 * 320 * 4, '\0');
        const auto setPixel = [&frame](int x, int y, int r, int g, int b) {
            char* p = frame.rgba.data() + (y * 240 + x) * 4;
            p[0] = char(r);
            p[1] = char(g);
            p[2] = char(b);
            p[3] = '\xff';
        };
        setPixel(0, 0, 255, 0, 0);        // portrait top-left
        setPixel(239, 0, 0, 255, 0);      // portrait top-right
        setPixel(239, 319, 0, 0, 255);    // portrait bottom-right
        canvasWidget.applyFrame(frame);
        canvasWidget.setLandscape(true);
        canvasWidget.resize(320, 240);
        int touchX = -1;
        int touchY = -1;
        QObject::connect(&canvasWidget, &DisplayCanvas::touchDown,
                         [&](int x, int y) {
                             touchX = x;
                             touchY = y;
                         });
        const QPointF corner(0.5, 0.5);
        QMouseEvent press(QEvent::MouseButtonPress, corner, corner, Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&canvasWidget, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, corner, corner, Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&canvasWidget, &release);
        // Display top-left is the portrait top-right corner.
        CHECK(touchX == 239 && touchY == 0);
        const QString path = shots.filePath(QStringLiteral("landscape.png"));
        CHECK(canvasWidget.saveScreenshot(path));
        const QImage shot(path);
        CHECK(shot.size() == QSize(320, 240));
        if (shot.size() == QSize(320, 240)) {
            CHECK(shot.pixelColor(0, 0).green() == 255);
            CHECK(shot.pixelColor(0, 239).red() == 255);
            CHECK(shot.pixelColor(319, 0).blue() == 255);
        }
    }

    if (g_failures != 0) {
        std::fprintf(stderr, "es3c28p-gui-smoke: %d of %d checks failed\n", g_failures,
                     g_checks);
        return 1;
    }
    std::printf("es3c28p-gui-smoke: all %d checks passed\n", g_checks);
    return 0;
}
