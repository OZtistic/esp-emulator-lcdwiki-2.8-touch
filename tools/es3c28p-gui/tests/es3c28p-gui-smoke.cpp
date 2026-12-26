#include <QAction>
#include <QApplication>
#include <QByteArray>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QCoreApplication>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QEvent>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QHostAddress>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QProgressBar>
#include <QMenu>
#include <QMessageBox>
#include <QMetaType>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSettings>
#include <QSize>
#include <QSlider>
#include <QSpinBox>
#include <QString>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextDocument>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <cstdio>

#include "BatteryDock.hpp"
#include "CollapsibleCard.hpp"
#include "DisplayCanvas.hpp"
#include "EmuProcess.hpp"
#include "FirmwareDialog.hpp"
#include "FirmwareLibrary.hpp"
#include "FrameStore.hpp"
#include "MainWindow.hpp"
#include "SdCardDock.hpp"
#include "SdCardState.hpp"
#include "WireOverlay.hpp"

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
    bool lastHasElf = false;
    int cardProbeCount = 0;
    QString lastCardProbeDistro;
    QString lastCardProbeFolder;
    qint64 cardProbeBytes = 6LL * 1024 * 1024;
    bool holdCardProbes = false;
    QList<std::function<void(qint64)>> pendingCardProbes;

    void start(const QString& distro, const QString& runFolder, quint16 uartPort,
               quint16 controlPort, const QString& audioWavPath,
               const QString& bleHciBackend, bool hasElf) override {
        ++startCount;
        lastDistro = distro;
        lastRunFolder = runFolder;
        lastUartPort = uartPort;
        lastControlPort = controlPort;
        lastAudioWavPath = audioWavPath;
        lastBleHciBackend = bleHciBackend;
        lastHasElf = hasElf;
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
    void probeRunFolderCardSize(const QString& distro, const QString& runFolder,
                                QObject* receiver,
                                const std::function<void(qint64)>& callback) override {
        ++cardProbeCount;
        lastCardProbeDistro = distro;
        lastCardProbeFolder = runFolder;
        const qint64 bytes = cardProbeBytes;
        if (holdCardProbes) {
            pendingCardProbes.append(callback);
            return;
        }
        QTimer::singleShot(0, receiver ? receiver : this, [callback, bytes] {
            if (callback) {
                callback(bytes);
            }
        });
    }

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
    int commandCount(const QString& command) const { return commandLog.count(command); }

private:
    QByteArray replyFor(const QString& command) const {
        if (command == QStringLiteral("part display input redraw") ||
            command == QStringLiteral("part display render") ||
            command == QStringLiteral("ping")) {
            return QByteArrayLiteral("ok");
        }
        if (command == QStringLiteral("part battery state")) {
            const int dropMv = m_batteryUsbPower
                                   ? 0
                                   : (m_batteryLoadMa * m_batteryResistanceMohm / 1000);
            const int batteryMv = m_batteryOcvMv - dropMv;
            const int adcMv = (batteryMv + 1) / 2;
            const int loadMa = m_batteryUsbPower ? 0 : m_batteryLoadMa;
            return QStringLiteral(
                       "ok battery_mv=%1 adc_mv=%2 ocv_mv=%3 load_ma=%4 drop_mv=%5 "
                       "usb_power=%6 resistance_mohm=%7")
                .arg(batteryMv)
                .arg(adcMv)
                .arg(m_batteryOcvMv)
                .arg(loadMa)
                .arg(dropMv)
                .arg(m_batteryUsbPower ? QStringLiteral("true") : QStringLiteral("false"))
                .arg(m_batteryResistanceMohm)
                .toUtf8();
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
        if (command.startsWith(QStringLiteral("sd eject")) ||
            command.startsWith(QStringLiteral("sd insert"))) {
            return QByteArrayLiteral("ok");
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
            const QString loadPrefix = QStringLiteral("part battery input set:load-ma=");
            if (command.startsWith(loadPrefix)) {
                m_batteryLoadMa = command.mid(loadPrefix.size()).toInt();
            }
            const QString powerPrefix = QStringLiteral("part battery input set:usb-power=");
            if (command.startsWith(powerPrefix)) {
                m_batteryUsbPower = command.mid(powerPrefix.size()).toInt() != 0;
            }
            const QString voltagePrefix = QStringLiteral("part battery input set:voltage=");
            if (command.startsWith(voltagePrefix)) {
                m_batteryOcvMv = int(command.mid(voltagePrefix.size()).toDouble() * 1000.0 + 0.5);
            }
            const QString resistancePrefix =
                QStringLiteral("part battery input set:resistance-mohm=");
            if (command.startsWith(resistancePrefix)) {
                m_batteryResistanceMohm = command.mid(resistancePrefix.size()).toInt();
            }
            commands.insert(command);
            commandLog.append(command);
            socket->write(replyFor(command) + QByteArrayLiteral("\n"));
            socket->flush();
        }
    }

    QByteArray m_buffer;
    QSet<QString> commands;
    QStringList commandLog;
    int m_batteryLoadMa = 0;
    int m_batteryOcvMv = 3700;
    int m_batteryResistanceMohm = 150;
    bool m_batteryUsbPower = true;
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

// Shrinks a filler on the next posted layout event. This models a card whose
// content gets shorter after the column bottom margin is set, as happens when
// wrapped text gets its final width.
class LayoutShrinkFilter : public QObject {
public:
    explicit LayoutShrinkFilter(QWidget* filler) : m_filler(filler) {}
    bool shrunk() const { return m_shrunk; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::LayoutRequest && !m_shrunk) {
            m_shrunk = true;
            m_filler->setFixedHeight(0);
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QWidget* m_filler = nullptr;
    bool m_shrunk = false;
};

} // namespace

int main(int argc, char** argv) {
    QTemporaryDir settingsDir;
    if (!settingsDir.isValid()) {
        std::fprintf(stderr, "es3c28p-gui-smoke: settings temp folder failed\n");
        return 1;
    }
    QTemporaryDir firmwareDir;
    if (!firmwareDir.isValid()) {
        std::fprintf(stderr, "es3c28p-gui-smoke: firmware temp folder failed\n");
        return 1;
    }
    const auto makeFirmwareFile = [](const QString& path) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly)) {
            return false;
        }
        file.write(QByteArrayLiteral("firmware"));
        file.close();
        return true;
    };
    const QString smokeDemoBin = firmwareDir.filePath(QStringLiteral("smoke-demo.bin"));
    const QString smokeDemoElf = firmwareDir.filePath(QStringLiteral("smoke-demo.elf"));
    const QString smokeCoreBin = firmwareDir.filePath(QStringLiteral("smoke-coremark.bin"));
    const QString smokeCoreElf = firmwareDir.filePath(QStringLiteral("smoke-coremark.elf"));
    const QString smokeBareBin = firmwareDir.filePath(QStringLiteral("smoke-bare.bin"));
    const QString smokeMissingBin = firmwareDir.filePath(QStringLiteral("missing-smoke.bin"));
    const QString smokeMissingElfBin =
        firmwareDir.filePath(QStringLiteral("missing-smoke-elf.bin"));
    const QString smokeMissingElf =
        firmwareDir.filePath(QStringLiteral("missing-smoke-elf.elf"));
    if (!makeFirmwareFile(smokeDemoBin) || !makeFirmwareFile(smokeDemoElf) ||
        !makeFirmwareFile(smokeCoreBin) || !makeFirmwareFile(smokeCoreElf) ||
        !makeFirmwareFile(smokeBareBin) || !makeFirmwareFile(smokeMissingElfBin)) {
        std::fprintf(stderr, "es3c28p-gui-smoke: firmware temp files failed\n");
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
        store.remove(QStringLiteral("firmware/customEntries"));
        store.beginWriteArray(QStringLiteral("firmware/customEntries"), 8);
        store.setArrayIndex(0);
        store.setValue(QStringLiteral("id"), QStringLiteral("custom-smoke-demo"));
        store.setValue(QStringLiteral("name"), QStringLiteral("Smoke Demo"));
        store.setValue(QStringLiteral("binPath"), smokeDemoBin);
        store.setValue(QStringLiteral("elfPath"), smokeDemoElf);
        store.setArrayIndex(1);
        store.setValue(QStringLiteral("id"), QStringLiteral("custom-smoke-coremark"));
        store.setValue(QStringLiteral("name"), QStringLiteral("Smoke CoreMark"));
        store.setValue(QStringLiteral("binPath"), smokeCoreBin);
        store.setValue(QStringLiteral("elfPath"), smokeCoreElf);
        store.setArrayIndex(2);
        store.setValue(QStringLiteral("id"), QStringLiteral("custom-smoke-bare"));
        store.setValue(QStringLiteral("name"), QStringLiteral("Smoke Bare"));
        store.setValue(QStringLiteral("binPath"), smokeBareBin);
        store.setValue(QStringLiteral("elfPath"), QString());
        store.setArrayIndex(3);
        store.setValue(QStringLiteral("id"), QStringLiteral("custom-smoke-missing"));
        store.setValue(QStringLiteral("name"), QStringLiteral("Smoke Missing"));
        store.setValue(QStringLiteral("binPath"), smokeMissingBin);
        store.setValue(QStringLiteral("elfPath"), QString());
        store.setArrayIndex(4);
        store.setValue(QStringLiteral("id"), QStringLiteral("custom-smoke-missing-elf"));
        store.setValue(QStringLiteral("name"), QStringLiteral("Smoke Missing ELF"));
        store.setValue(QStringLiteral("binPath"), smokeMissingElfBin);
        store.setValue(QStringLiteral("elfPath"), smokeMissingElf);
        store.setArrayIndex(5);
        store.setValue(QStringLiteral("id"),
                       QStringLiteral("custom-smoke-dialog-missing-elf"));
        store.setValue(QStringLiteral("name"), QStringLiteral("Smoke Dialog Missing ELF"));
        store.setValue(QStringLiteral("binPath"), smokeBareBin);
        store.setValue(QStringLiteral("elfPath"), smokeMissingElf);
        store.setArrayIndex(6);
        store.setValue(QStringLiteral("id"), QStringLiteral("custom-smoke-long-name"));
        store.setValue(QStringLiteral("name"), QStringLiteral("coremark_es3c28p"));
        store.setValue(QStringLiteral("binPath"), smokeBareBin);
        store.setValue(QStringLiteral("elfPath"), QString());
        store.setArrayIndex(7);
        store.setValue(QStringLiteral("id"), QStringLiteral("custom-smoke-long-dup"));
        store.setValue(QStringLiteral("name"), QStringLiteral("coremark_es3c28p (2)"));
        store.setValue(QStringLiteral("binPath"), smokeBareBin);
        store.setValue(QStringLiteral("elfPath"), QString());
        store.endArray();
        store.setValue(QStringLiteral("firmware/selectedId"),
                       QStringLiteral("custom-smoke-demo"));
        store.sync();
    }

    FakeEmuProcess* fakeProcess = new FakeEmuProcess();
    MainWindow window(fakeProcess);

    QAction* startAction = window.findChild<QAction*>(QStringLiteral("StartAction"));
    QAction* stopAction = window.findChild<QAction*>(QStringLiteral("StopAction"));
    QLabel* connectionLabel = window.findChild<QLabel*>(QStringLiteral("ConnectionLabel"));
    QLabel* stageLabel = window.findChild<QLabel*>(QStringLiteral("StageLabel"));
    QLabel* frameLabel = window.findChild<QLabel*>(QStringLiteral("FrameLabel"));
    QWidget* radioCard = window.findChild<QWidget*>(QStringLiteral("RadioDock"));
    QWidget* audioCard = window.findChild<QWidget*>(QStringLiteral("AudioDock"));
    QWidget* batteryCard = window.findChild<QWidget*>(QStringLiteral("BatteryDock"));
    SdCardDock* sdCard = window.findChild<SdCardDock*>(QStringLiteral("SdCardDock"));
    QWidget* ledCard = window.findChild<QWidget*>(QStringLiteral("LedDock"));
    QWidget* displayCard = window.findChild<QWidget*>(QStringLiteral("DisplayCard"));
    QWidget* touchCard = window.findChild<QWidget*>(QStringLiteral("TouchCard"));
    QWidget* boardBody = window.findChild<QWidget*>(QStringLiteral("BoardBody"));
    QWidget* topBar = window.findChild<QWidget*>(QStringLiteral("TopBar"));
    QWidget* consolePanel = window.findChild<QWidget*>(QStringLiteral("ConsolePanel"));
    QLabel* touchLabel = window.findChild<QLabel*>(QStringLiteral("TouchLabel"));
    QLabel* touchLatencyLabel =
        window.findChild<QLabel*>(QStringLiteral("TouchLatencyLabel"));
    QLabel* pingLabel = window.findChild<QLabel*>(QStringLiteral("PingLabel"));
    QLabel* lastLineLabel = window.findChild<QLabel*>(QStringLiteral("LastLineLabel"));
    CHECK(startAction != nullptr);
    CHECK(stopAction != nullptr);
    CHECK(connectionLabel != nullptr);
    CHECK(stageLabel != nullptr);
    CHECK(frameLabel != nullptr);
    CHECK(touchLabel != nullptr);
    CHECK(touchLatencyLabel != nullptr);
    CHECK(pingLabel != nullptr);
    CHECK(lastLineLabel != nullptr);
    CHECK(radioCard != nullptr);
    CHECK(audioCard != nullptr);
    CHECK(batteryCard != nullptr);
    CHECK(sdCard != nullptr);
    CHECK(ledCard != nullptr);
    CHECK(displayCard != nullptr);
    CHECK(touchCard != nullptr);
    CHECK(boardBody != nullptr);
    CHECK(topBar != nullptr);
    CHECK(consolePanel != nullptr);
    if (!startAction || !stopAction || !connectionLabel || !stageLabel || !frameLabel ||
        !touchLabel || !touchLatencyLabel || !pingLabel || !lastLineLabel || !radioCard ||
        !audioCard || !batteryCard || !sdCard || !ledCard || !displayCard || !touchCard ||
        !boardBody || !topBar || !consolePanel) {
        return 1;
    }
    const auto widgetHasText = [](QWidget* widget, const QString& text) {
        if (!widget) {
            return false;
        }
        for (QLabel* label : widget->findChildren<QLabel*>()) {
            if (label->text() == text) {
                return true;
            }
        }
        return false;
    };
    const auto cardSummary = [](QWidget* card) {
        if (!card) {
            return QString();
        }
        QLabel* label = card->findChild<QLabel*>(QStringLiteral("CardSummary"));
        return label ? label->toolTip() : QString();
    };
    const auto clickNextMessageButton = [](const QString& text) {
        QTimer* timer = new QTimer();
        timer->setInterval(10);
        QObject::connect(timer, &QTimer::timeout, timer, [timer, text]() {
            QMessageBox* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!box) {
                return;
            }
            for (QAbstractButton* button : box->buttons()) {
                if (button->text() == text) {
                    timer->stop();
                    timer->deleteLater();
                    button->click();
                    return;
                }
            }
        });
        timer->start();
    };
    QAction* onTopAction = window.findChild<QAction*>(QStringLiteral("AlwaysOnTopAction"));
    QAction* macroResetAction =
        window.findChild<QAction*>(QStringLiteral("MacroResetReadyAction"));
    QAction* macroTapAction =
        window.findChild<QAction*>(QStringLiteral("MacroTapCenterAction"));
    QAction* macroBatteryAction =
        window.findChild<QAction*>(QStringLiteral("MacroBatteryAction"));
    QAction* setupAction = window.findChild<QAction*>(QStringLiteral("SetupAction"));
    QAction* attachAction = window.findChild<QAction*>(QStringLiteral("AttachAction"));
    QAction* firmwareAction = window.findChild<QAction*>(QStringLiteral("FirmwareAction"));
    QToolButton* firmwareButton =
        window.findChild<QToolButton*>(QStringLiteral("FirmwareButton"));
    QAction* enLowAction = window.findChild<QAction*>(QStringLiteral("EnLowAction"));
    QAction* enHighAction = window.findChild<QAction*>(QStringLiteral("EnHighAction"));
    QPlainTextEdit* logEdit = window.findChild<QPlainTextEdit*>(QStringLiteral("UartLog"));
    QPushButton* saveLogButton = window.findChild<QPushButton*>(QStringLiteral("SaveLogButton"));
    QPushButton* clearLogButton = window.findChild<QPushButton*>(QStringLiteral("ClearLogButton"));
    QPushButton* pauseLogButton = window.findChild<QPushButton*>(QStringLiteral("PauseLogButton"));
    QPushButton* wrapLogButton = window.findChild<QPushButton*>(QStringLiteral("WrapLogButton"));
    QPushButton* landscapeButton =
        window.findChild<QPushButton*>(QStringLiteral("LandscapeButton"));
    QPushButton* zoomFitButton = window.findChild<QPushButton*>(QStringLiteral("ZoomFitButton"));
    QPushButton* zoomOneButton = window.findChild<QPushButton*>(QStringLiteral("ZoomOneButton"));
    QPushButton* zoomTwoButton = window.findChild<QPushButton*>(QStringLiteral("ZoomTwoButton"));
    QToolButton* startButton = window.findChild<QToolButton*>(QStringLiteral("StartButton"));
    QToolButton* stopButton = window.findChild<QToolButton*>(QStringLiteral("StopButton"));
    QToolButton* resetChipButton =
        window.findChild<QToolButton*>(QStringLiteral("ResetChipButton"));
    QToolButton* restartReadyButton =
        window.findChild<QToolButton*>(QStringLiteral("RestartReadyButton"));
    QToolButton* emulatorMenuButton =
        window.findChild<QToolButton*>(QStringLiteral("EmulatorMenuButton"));
    QMenu* emulatorMenu = window.findChild<QMenu*>(QStringLiteral("EmulatorMenu"));
    WireOverlay* wires = window.findChild<WireOverlay*>(QStringLiteral("WireOverlay"));
    CHECK(onTopAction != nullptr);
    CHECK(macroResetAction != nullptr);
    CHECK(macroTapAction != nullptr);
    CHECK(macroBatteryAction != nullptr);
    CHECK(setupAction != nullptr);
    CHECK(attachAction != nullptr);
    CHECK(firmwareAction != nullptr);
    CHECK(firmwareButton != nullptr);
    CHECK(enLowAction != nullptr);
    CHECK(enHighAction != nullptr);
    CHECK(logEdit != nullptr);
    CHECK(saveLogButton != nullptr);
    CHECK(clearLogButton != nullptr);
    CHECK(pauseLogButton != nullptr);
    CHECK(wrapLogButton != nullptr);
    CHECK(landscapeButton != nullptr);
    CHECK(zoomFitButton != nullptr);
    CHECK(zoomOneButton != nullptr);
    CHECK(zoomTwoButton != nullptr);
    CHECK(startButton != nullptr);
    CHECK(stopButton != nullptr);
    CHECK(resetChipButton != nullptr);
    CHECK(restartReadyButton != nullptr);
    CHECK(emulatorMenuButton != nullptr);
    CHECK(emulatorMenu != nullptr);
    CHECK(wires != nullptr);
    if (!onTopAction || !macroResetAction || !macroTapAction || !macroBatteryAction ||
        !setupAction || !attachAction || !firmwareAction || !firmwareButton ||
        !enLowAction || !enHighAction || !logEdit ||
        !saveLogButton || !clearLogButton || !pauseLogButton || !wrapLogButton ||
        !landscapeButton || !zoomFitButton || !zoomOneButton || !zoomTwoButton ||
        !startButton || !stopButton || !resetChipButton || !restartReadyButton ||
        !emulatorMenuButton || !emulatorMenu || !wires) {
        return 1;
    }
    CHECK(window.findChildren<QDockWidget*>().isEmpty());
    CHECK(wires->wireCount() == 7);
    CHECK(startButton->defaultAction() == startAction);
    CHECK(stopButton->defaultAction() == stopAction);
    CHECK(firmwareButton->defaultAction() == firmwareAction);
    CHECK(!firmwareButton->toolTip().isEmpty());
    CHECK(firmwareAction->text() == QStringLiteral("Firmware: Smoke Demo"));
    CHECK(window.selectFirmware(QStringLiteral("custom-smoke-long-name")));
    CHECK(firmwareAction->text() == QStringLiteral("Firmware: coremark_es3c28p"));
    CHECK(window.selectFirmware(QStringLiteral("custom-smoke-long-dup")));
    CHECK(firmwareAction->text() == QStringLiteral("Firmware: coremark_es... (2)"));
    CHECK(firmwareButton->toolTip().contains(QStringLiteral("coremark_es3c28p (2)")));
    CHECK(window.selectFirmware(QStringLiteral("custom-smoke-demo")));
    CHECK(firmwareAction->text() == QStringLiteral("Firmware: Smoke Demo"));
    CHECK(resetChipButton->defaultAction() ==
          window.findChild<QAction*>(QStringLiteral("ResetChipAction")));
    CHECK(restartReadyButton->defaultAction() == macroResetAction);
    CHECK(zoomFitButton->isCheckable() && zoomFitButton->isChecked());
    CHECK(zoomOneButton->isCheckable() && !zoomOneButton->isChecked());
    CHECK(zoomTwoButton->isCheckable() && !zoomTwoButton->isChecked());
    CHECK(wrapLogButton->isCheckable() && wrapLogButton->isChecked());
    CHECK(pauseLogButton->isCheckable() && !pauseLogButton->isChecked());
    CHECK(macroResetAction->text() == QStringLiteral("Restart + ready"));
    CHECK(window.findChild<QComboBox*>(QStringLiteral("LayoutPresetBox")) == nullptr);
    CHECK(window.findChild<QAction*>(QStringLiteral("FocusAction")) == nullptr);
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
        zoomOneButton->click();
        CHECK(canvas->zoom() == DisplayCanvas::Zoom::One && zoomOneButton->isChecked() &&
              !zoomFitButton->isChecked());
        zoomTwoButton->click();
        CHECK(canvas->zoom() == DisplayCanvas::Zoom::Two && zoomTwoButton->isChecked());
        zoomFitButton->click();
        CHECK(canvas->zoom() == DisplayCanvas::Zoom::Fit && zoomFitButton->isChecked());
    }

    // The Emulator menu holds Setup, Attach, and Always on top.
    CHECK(emulatorMenuButton->menu() == emulatorMenu);
    CHECK(!emulatorMenuButton->toolTip().isEmpty());
    CHECK(emulatorMenu->actions().contains(setupAction));
    CHECK(emulatorMenu->actions().contains(attachAction));
    CHECK(emulatorMenu->actions().contains(onTopAction));
    for (QAction* action : emulatorMenu->actions()) {
        if (action->isSeparator()) {
            continue;
        }
        CHECK(!action->toolTip().isEmpty());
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
        CHECK(menuActions.contains(enLowAction));
        CHECK(menuActions.contains(enHighAction));
        CHECK(menuActions.contains(macroTapAction));
        CHECK(menuActions.contains(macroBatteryAction));
        CHECK(!menuActions.contains(macroResetAction));
        for (QAction* action : menuActions) {
            if (action->isSeparator()) {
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
    for (QLabel* label : window.findChildren<QLabel*>()) {
        if (label->property("pill").toBool()) {
            CHECK(!label->toolTip().isEmpty());
        }
    }

    // Fixed web-like layout: all cards are always shown, with titles and subtitles.
    CHECK(!audioCard->isHidden() && !ledCard->isHidden() && !batteryCard->isHidden() &&
          !radioCard->isHidden() && !sdCard->isHidden() && !displayCard->isHidden() &&
          !touchCard->isHidden() && !boardBody->isHidden() && !consolePanel->isHidden());
    CHECK(widgetHasText(audioCard, QStringLiteral("Speaker")));
    CHECK(widgetHasText(audioCard, QStringLiteral("ES8311 · I2S · 0x18")));
    CHECK(widgetHasText(ledCard, QStringLiteral("LED")));
    CHECK(widgetHasText(ledCard, QStringLiteral("WS2812 · GPIO 42")));
    CHECK(widgetHasText(batteryCard, QStringLiteral("Battery")));
    CHECK(widgetHasText(batteryCard, QStringLiteral("ADC · GPIO 9")));
    CHECK(widgetHasText(radioCard, QStringLiteral("Wi-Fi / Bluetooth")));
    CHECK(widgetHasText(radioCard, QStringLiteral("ESP32-S3 radio")));
    CHECK(widgetHasText(sdCard, QStringLiteral("Storage")));
    CHECK(widgetHasText(sdCard, QStringLiteral("SD card · slot 1")));
    CHECK(widgetHasText(displayCard, QStringLiteral("Display")));
    CHECK(widgetHasText(displayCard, QStringLiteral("ILI9341 · SPI")));
    CHECK(widgetHasText(touchCard, QStringLiteral("Touch")));
    CHECK(widgetHasText(touchCard, QStringLiteral("FT6336G · I2C")));
    const QString emptyText = QStringLiteral("Press Start to run the firmware.");
    CHECK(widgetHasText(audioCard, emptyText));
    CHECK(widgetHasText(batteryCard, emptyText));
    CHECK(widgetHasText(sdCard, emptyText));
    CHECK(widgetHasText(ledCard, emptyText));
    CHECK(widgetHasText(radioCard, emptyText));
    CHECK(widgetHasText(displayCard, emptyText));
    CHECK(widgetHasText(touchCard, emptyText));
    CHECK(lastLineLabel->text().isEmpty());

    CHECK(startAction->isEnabled());
    CHECK(!stopAction->isEnabled());
    CHECK(!macroResetAction->isEnabled());
    CHECK(!macroTapAction->isEnabled());
    CHECK(!macroBatteryAction->isEnabled());
    CHECK(connectionLabel->text() == QStringLiteral("Stopped"));

    // Start: fake process launches, control and UART connect, and the card poll
    // commands reach the fake control server.
    startAction->trigger();
    CHECK(fakeProcess->startCount == 1);
    CHECK(fakeProcess->lastDistro == QStringLiteral("SmokeDistro"));
    CHECK(fakeProcess->lastRunFolder == QStringLiteral("/smoke/run"));
    CHECK(fakeProcess->lastUartPort == startUart.port());
    CHECK(fakeProcess->lastControlPort == startControl.port());
    CHECK(fakeProcess->lastAudioWavPath.endsWith(QStringLiteral(".wav")));
    CHECK(fakeProcess->lastBleHciBackend.isEmpty());
    CHECK(fakeProcess->lastHasElf);
    CHECK(waitUntil([&] {
        return startControl.connections >= 1 && startUart.connections >= 1 &&
               startControl.hasCommand(QStringLiteral("part display input redraw")) &&
               startControl.hasCommand(QStringLiteral("part display render")) &&
               startControl.hasCommand(QStringLiteral("part battery state")) &&
               startControl.hasCommand(QStringLiteral("part battery input set:usb-power=1")) &&
               startControl.hasCommand(QStringLiteral("part battery input set:voltage=3.70")) &&
               startControl.hasCommand(QStringLiteral("part battery input set:resistance-mohm=150")) &&
               startControl.hasCommand(QStringLiteral("part battery input set:load-ma=0")) &&
               startControl.hasCommand(QStringLiteral("part led state")) &&
               startControl.hasCommand(QStringLiteral("part codec state")) &&
               startControl.hasCommand(QStringLiteral("ping")) &&
               stageLabel->text() == QStringLiteral("Stage: ready") &&
               widgetHasText(radioCard, QStringLiteral("Wi-Fi: SoftAP")) &&
               widgetHasText(radioCard, QStringLiteral("SSID: myssid")) &&
               widgetHasText(radioCard, 
                   QStringLiteral("Security: WPA2/WPA3 transition enabled (PWE Both)")) &&
               widgetHasText(radioCard, QStringLiteral("BLE backend: Built-in virtual controller")) &&
               widgetHasText(radioCard, QStringLiteral("BLE state: ELF passed")) &&
               widgetHasText(audioCard, QStringLiteral("Live audio: Starting")) &&
               connectionLabel->text() == QStringLiteral("Connected (WSL)");
    }));
    CHECK(!startAction->isEnabled());
    CHECK(stopAction->isEnabled());
    CHECK(waitUntil([&] {
        return cardSummary(audioCard) == QStringLiteral("silent · -99 dBFS · 0.0 dB · unmuted") &&
               cardSummary(ledCard) == QStringLiteral("no frame · - · frames 0") &&
               cardSummary(batteryCard) == QStringLiteral("USB power · 3700 mV · ADC 1850 mV · 0 mA") &&
               cardSummary(radioCard) == QStringLiteral("SoftAP myssid · BLE ELF passed") &&
               cardSummary(displayCard) == QStringLiteral("240×320 · no frame") &&
               cardSummary(touchCard) == QStringLiteral("- · - ms") &&
               cardSummary(sdCard) == QStringLiteral("Inserted · card.img");
    }));
    CHECK(wires->isActive(QStringLiteral("battery")));

    // Storage card controls use the control channel, so they work for any
    // loaded firmware without SD lines on the UART.
    {
        QPushButton* sdEjectButton =
            window.findChild<QPushButton*>(QStringLiteral("SdEjectButton"));
        QPushButton* sdInsertButton =
            window.findChild<QPushButton*>(QStringLiteral("SdInsertButton"));
        CHECK(sdEjectButton != nullptr && sdInsertButton != nullptr);
        if (sdEjectButton && sdInsertButton) {
            CHECK(sdEjectButton->isEnabled() && !sdInsertButton->isEnabled());
            sdEjectButton->click();
            CHECK(waitUntil([&] {
                return startControl.hasCommand(sdEjectCommand()) &&
                       cardSummary(sdCard) == QStringLiteral("Ejected · card.img") &&
                       sdInsertButton->isEnabled() && !sdEjectButton->isEnabled();
            }));
            sdInsertButton->click();
            CHECK(waitUntil([&] {
                return startControl.hasCommand(sdInsertCommand()) &&
                       cardSummary(sdCard) == QStringLiteral("Inserted · card.img") &&
                       sdEjectButton->isEnabled() && !sdInsertButton->isEnabled();
            }));
            CHECK(widgetHasText(sdCard, QStringLiteral("Card image: card.img (size unknown)")));
            CHECK(widgetHasText(sdCard, QStringLiteral("Card: inserted in slot 1")));

            CHECK(QMetaObject::invokeMethod(
                &window, "onControlCommandReply", Qt::DirectConnection,
                Q_ARG(QString, sdEjectCommand()), Q_ARG(QString, QStringLiteral("err: test"))));
            CHECK(cardSummary(sdCard) == QStringLiteral("Inserted · card.img"));
            CHECK(sdEjectButton->isEnabled() && !sdInsertButton->isEnabled());

            CHECK(QMetaObject::invokeMethod(
                &window, "onUartConnected", Qt::DirectConnection, Q_ARG(bool, false)));
            CHECK(cardSummary(sdCard) == QStringLiteral("Inserted · card.img"));
            CHECK(widgetHasText(sdCard, QStringLiteral("Card: inserted in slot 1")));
            CHECK(sdEjectButton->isEnabled() && !sdInsertButton->isEnabled());
            CHECK(QMetaObject::invokeMethod(
                &window, "onUartConnected", Qt::DirectConnection, Q_ARG(bool, true)));

            sdCard->setCardImageBytes(4LL * 1024 * 1024);
            CHECK(cardSummary(sdCard) == QStringLiteral("Inserted · card.img · 4.0 MiB"));
            CHECK(widgetHasText(sdCard, QStringLiteral("Card image: card.img (4.0 MiB)")));

            // A missing size clears the old size instead of showing it again.
            sdCard->setCardImageBytes(0);
            CHECK(cardSummary(sdCard) == QStringLiteral("Inserted · card.img"));
            CHECK(widgetHasText(sdCard, QStringLiteral("Card image: card.img (size unknown)")));
            sdCard->setCardImageBytes(4LL * 1024 * 1024);
            sdCard->setMissingImage();
            CHECK(widgetHasText(sdCard, QStringLiteral("Card image: card.img (size unknown)")));
        }
    }

    // Always-on-top and macros stay usable in the fixed layout.
    CHECK(macroResetAction->isEnabled());
    CHECK(macroTapAction->isEnabled());
    CHECK(macroBatteryAction->isEnabled());

    window.show();
    CHECK(window.isVisible());
    CHECK(window.findChildren<QDockWidget*>().isEmpty());
    CHECK(topBar->mapTo(&window, QPoint(0, 0)).y() == 0);
    const QPoint audioPos = audioCard->mapTo(&window, QPoint(0, 0));
    const QPoint boardPos = boardBody->mapTo(&window, QPoint(0, 0));
    const QPoint displayPos = displayCard->mapTo(&window, QPoint(0, 0));
    const QPoint consolePos = consolePanel->mapTo(&window, QPoint(0, 0));
    CHECK(audioPos.x() + audioCard->width() <= boardPos.x());
    CHECK(displayPos.x() >= boardPos.x() + boardBody->width());
    CHECK(consolePos.y() >= boardPos.y() + boardBody->height());
    CHECK(audioPos.y() >= topBar->height());

    const QList<CollapsibleCard*> cards = window.findChildren<CollapsibleCard*>();
    CHECK(cards.size() == 7);
    for (CollapsibleCard* card : cards) {
        CHECK(!card->isExpanded());
        QLabel* summary = card->findChild<QLabel*>(QStringLiteral("CardSummary"));
        CHECK(summary != nullptr);
        if (summary) {
            CHECK(summary->property("cardSummary").toBool());
            CHECK(!summary->isHidden());
        }
        QToolButton* chevron =
            card->findChild<QToolButton*>(QStringLiteral("CardChevron"));
        CHECK(chevron != nullptr);
        if (chevron) {
            CHECK(!chevron->toolTip().isEmpty());
            const QPointF localPoint(20, 20);
            const QPointF globalPoint = card->mapToGlobal(localPoint);
            QMouseEvent press(QEvent::MouseButtonPress, localPoint, globalPoint,
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent release(QEvent::MouseButtonRelease, localPoint, globalPoint,
                                Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(card, &press);
            QCoreApplication::sendEvent(card, &release);
            CHECK(!card->isExpanded());
            chevron->click();
            CHECK(card->isExpanded());
            CHECK(chevron->toolTip() == QStringLiteral("Collapse card"));
            CHECK(summary && summary->isHidden());
            chevron->click();
            CHECK(!card->isExpanded());
            CHECK(chevron->toolTip() == QStringLiteral("Expand card"));
            CHECK(summary && !summary->isHidden());
        }
    }
    QCoreApplication::processEvents();
    const QList<QScrollArea*> columnScrolls =
        window.findChildren<QScrollArea*>(QStringLiteral("CardColumnScroll"));
    CHECK(columnScrolls.size() == 2);
    for (QScrollArea* scroll : columnScrolls) {
        CHECK(scroll->verticalScrollBarPolicy() == Qt::ScrollBarAsNeeded);
        CHECK(scroll->horizontalScrollBarPolicy() == Qt::ScrollBarAlwaysOff);
        CHECK(scroll->verticalScrollBar()->width() == 0);
        CHECK(scroll->viewport()->objectName() == QStringLiteral("CardColumnViewport"));
        CHECK(scroll->viewport()->styleSheet().isEmpty());
    }
    for (CollapsibleCard* card : cards) {
        card->setExpanded(true);
    }
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();
    for (CollapsibleCard* card : cards) {
        CHECK(card->height() >= card->sizeHint().height());
    }
    QScrollArea* overflowScroll = nullptr;
    for (QScrollArea* scroll : columnScrolls) {
        if (scroll->verticalScrollBar()->maximum() > 0) {
            overflowScroll = scroll;
            break;
        }
    }
    CHECK(overflowScroll != nullptr);
    if (overflowScroll) {
        QScrollBar* bar = overflowScroll->verticalScrollBar();
        CHECK(bar->width() == 0);
        const int before = bar->value();
        const int contentBefore = overflowScroll->widget()->y();
        const QPointF viewportPos(20, 20);
        QWheelEvent wheel(viewportPos,
                          overflowScroll->viewport()->mapToGlobal(viewportPos),
                          QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(overflowScroll->viewport(), &wheel);
        QCoreApplication::processEvents();
        CHECK(bar->value() > before);
        CHECK(overflowScroll->widget()->y() < contentBefore);
    }
    CollapsibleCard* audioCardBase =
        window.findChild<CollapsibleCard*>(QStringLiteral("AudioDock"));
    QScrollArea* audioScroll = nullptr;
    if (audioCardBase) {
        for (QScrollArea* scroll : columnScrolls) {
            if (scroll->widget() && scroll->widget()->isAncestorOf(audioCardBase)) {
                audioScroll = scroll;
                break;
            }
        }
    }
    CHECK(audioCardBase != nullptr);
    CHECK(audioScroll != nullptr);
    if (audioCardBase && audioScroll) {
        QScrollBar* bar = audioScroll->verticalScrollBar();
        bar->setValue(bar->maximum());
        QCoreApplication::processEvents();
        CHECK(bar->value() > 0);
        const QPointF localPoint(20, 20);
        const QPointF globalPoint = audioCardBase->mapToGlobal(localPoint);
        QMouseEvent press(QEvent::MouseButtonPress, localPoint, globalPoint,
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease, localPoint, globalPoint,
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(audioCardBase, &press);
        QCoreApplication::sendEvent(audioCardBase, &release);
        QCoreApplication::processEvents();
        QCoreApplication::processEvents();
        CHECK(bar->value() == 0);
        CHECK(audioCardBase->mapTo(audioScroll->viewport(), QPoint(0, 0)).y() == 0);
    }
    CollapsibleCard* batteryCardBase =
        window.findChild<CollapsibleCard*>(QStringLiteral("BatteryDock"));
    QToolButton* batteryChevron =
        batteryCardBase ? batteryCardBase->findChild<QToolButton*>(
                              QStringLiteral("CardChevron"))
                        : nullptr;
    CHECK(batteryCardBase != nullptr);
    CHECK(batteryChevron != nullptr);
    if (batteryCardBase && batteryChevron && audioScroll) {
        for (CollapsibleCard* card : cards) {
            card->setExpanded(false);
        }
        QCoreApplication::processEvents();
        batteryChevron->click();
        CHECK(batteryCardBase->isExpanded());
        CHECK(batteryCardBase->height() >= batteryCardBase->sizeHint().height());
        CHECK(audioScroll->verticalScrollBar()->value() > 0);
        CHECK(batteryCardBase->mapTo(audioScroll->viewport(), QPoint(0, 0)).y() == 0);
        QCoreApplication::processEvents();
        CHECK(batteryCardBase->mapTo(audioScroll->viewport(), QPoint(0, 0)).y() == 0);
        const int batteryTop =
            batteryCardBase->mapTo(audioScroll->widget(), QPoint(0, 0)).y();
        for (CollapsibleCard* card : cards) {
            if (card == batteryCardBase ||
                !audioScroll->widget()->isAncestorOf(card) ||
                card->mapTo(audioScroll->widget(), QPoint(0, 0)).y() >= batteryTop) {
                continue;
            }
            CHECK(card->mapTo(audioScroll->viewport(), QPoint(0, card->height())).y() <= 0);
        }
        batteryChevron->click();
        CHECK(!batteryCardBase->isExpanded());
        QCoreApplication::processEvents();
    }
    for (CollapsibleCard* card : cards) {
        card->setExpanded(false);
    }
    QCoreApplication::processEvents();
    CollapsibleCard* sdCardBase =
        window.findChild<CollapsibleCard*>(QStringLiteral("SdCardDock"));
    QToolButton* sdChevron =
        sdCardBase ? sdCardBase->findChild<QToolButton*>(QStringLiteral("CardChevron")) : nullptr;
    QScrollArea* sdScroll = nullptr;
    for (QScrollArea* scroll : columnScrolls) {
        if (sdCardBase && scroll->widget() && scroll->widget()->isAncestorOf(sdCardBase)) {
            sdScroll = scroll;
            break;
        }
    }
    CHECK(sdCardBase != nullptr);
    CHECK(sdChevron != nullptr);
    CHECK(sdScroll != nullptr);
    if (sdCardBase && sdChevron && sdScroll) {
        sdChevron->click();
        CHECK(sdCardBase->isExpanded());
        CHECK(sdCardBase->mapTo(sdScroll->viewport(), QPoint(0, 0)).y() == 0);
        QCoreApplication::processEvents();
        CHECK(sdCardBase->mapTo(sdScroll->viewport(), QPoint(0, 0)).y() == 0);
        sdChevron->click();
        CHECK(!sdCardBase->isExpanded());
        QCoreApplication::processEvents();

        // A card that gets shorter after the margin is set must still align to
        // the top. A tall filler shrinks on the next posted layout event, like
        // wrapped text that gets its final width.
        QWidget* filler = new QWidget(sdCardBase);
        filler->setFixedHeight(480);
        sdCardBase->bodyLayout()->addWidget(filler);
        QCoreApplication::processEvents();
        sdChevron->click();
        CHECK(sdCardBase->isExpanded());
        QCoreApplication::processEvents();
        CHECK(sdScroll->verticalScrollBar()->maximum() > 0);
        const int tallHeight = sdCardBase->height();
        sdChevron->click();
        CHECK(!sdCardBase->isExpanded());
        QCoreApplication::processEvents();
        LayoutShrinkFilter shrinkFilter(filler);
        sdScroll->widget()->installEventFilter(&shrinkFilter);
        QCoreApplication::postEvent(sdScroll->widget(), new QEvent(QEvent::LayoutRequest));
        sdChevron->click();
        CHECK(sdCardBase->isExpanded());
        CHECK(shrinkFilter.shrunk());
        CHECK(waitUntil([&] { return sdCardBase->height() < tallHeight; }));
        CHECK(sdCardBase->mapTo(sdScroll->viewport(), QPoint(0, 0)).y() == 0);
        sdChevron->click();
        CHECK(!sdCardBase->isExpanded());
        sdScroll->widget()->removeEventFilter(&shrinkFilter);
        sdCardBase->bodyLayout()->removeWidget(filler);
        delete filler;
        QCoreApplication::processEvents();
    }

    // Collapsing a card returns its column to the top, so a hidden expanded
    // card cannot lock the view on the last clicked card. Check both columns.
    {
        CollapsibleCard* touchCardBase =
            window.findChild<CollapsibleCard*>(QStringLiteral("TouchCard"));
        CollapsibleCard* displayCardBase =
            window.findChild<CollapsibleCard*>(QStringLiteral("DisplayCard"));
        QToolButton* touchChevron = touchCardBase
            ? touchCardBase->findChild<QToolButton*>(QStringLiteral("CardChevron")) : nullptr;
        QToolButton* displayChevron = displayCardBase
            ? displayCardBase->findChild<QToolButton*>(QStringLiteral("CardChevron")) : nullptr;
        CHECK(touchCardBase != nullptr && touchChevron != nullptr);
        CHECK(displayCardBase != nullptr && displayChevron != nullptr);
        if (touchCardBase && touchChevron && displayCardBase && displayChevron &&
            sdCardBase && sdChevron && sdScroll) {
            touchChevron->click();
            CHECK(touchCardBase->isExpanded());
            sdChevron->click();
            CHECK(sdCardBase->isExpanded());
            sdChevron->click();
            CHECK(!sdCardBase->isExpanded());
            CHECK(touchCardBase->isExpanded());
            CHECK(sdScroll->verticalScrollBar()->value() == 0);
            CHECK(sdScroll->verticalScrollBar()->maximum() == 0);
            CHECK(displayCardBase->mapTo(sdScroll->viewport(), QPoint(0, 0)).y() >= 0);
            CHECK(touchCardBase->mapTo(sdScroll->viewport(), QPoint(0, 0)).y() >= 0);
            CHECK(sdCardBase->mapTo(sdScroll->viewport(), QPoint(0, 0)).y() >= 0);
            touchChevron->click();
            CHECK(!touchCardBase->isExpanded());
            CHECK(sdScroll->verticalScrollBar()->value() == 0);
            CHECK(sdScroll->verticalScrollBar()->maximum() == 0);

            // Open all three right cards, then close them from the middle up.
            displayChevron->click();
            touchChevron->click();
            sdChevron->click();
            CHECK(displayCardBase->isExpanded() && touchCardBase->isExpanded() &&
                  sdCardBase->isExpanded());
            touchChevron->click();
            CHECK(!touchCardBase->isExpanded());
            CHECK(sdScroll->verticalScrollBar()->value() == 0);
            displayChevron->click();
            CHECK(!displayCardBase->isExpanded());
            CHECK(sdScroll->verticalScrollBar()->value() == 0);
            sdChevron->click();
            CHECK(!sdCardBase->isExpanded());
            CHECK(sdScroll->verticalScrollBar()->value() == 0);
            CHECK(sdScroll->verticalScrollBar()->maximum() == 0);
            CHECK(displayCardBase->mapTo(sdScroll->viewport(), QPoint(0, 0)).y() >= 0 &&
                  touchCardBase->mapTo(sdScroll->viewport(), QPoint(0, 0)).y() >= 0 &&
                  sdCardBase->mapTo(sdScroll->viewport(), QPoint(0, 0)).y() >= 0);
        }

        CollapsibleCard* ledCardBase =
            window.findChild<CollapsibleCard*>(QStringLiteral("LedDock"));
        CollapsibleCard* radioCardBase =
            window.findChild<CollapsibleCard*>(QStringLiteral("RadioDock"));
        QToolButton* ledChevron = ledCardBase
            ? ledCardBase->findChild<QToolButton*>(QStringLiteral("CardChevron")) : nullptr;
        QToolButton* radioChevron = radioCardBase
            ? radioCardBase->findChild<QToolButton*>(QStringLiteral("CardChevron")) : nullptr;
        CHECK(ledCardBase != nullptr && ledChevron != nullptr);
        CHECK(radioCardBase != nullptr && radioChevron != nullptr);
        if (ledCardBase && ledChevron && radioCardBase && radioChevron && audioScroll) {
            ledChevron->click();
            CHECK(ledCardBase->isExpanded());
            radioChevron->click();
            CHECK(radioCardBase->isExpanded());
            radioChevron->click();
            CHECK(!radioCardBase->isExpanded());
            CHECK(ledCardBase->isExpanded());
            CHECK(audioScroll->verticalScrollBar()->value() == 0);
            CHECK(audioScroll->verticalScrollBar()->maximum() == 0);
            CHECK(ledCardBase->mapTo(audioScroll->viewport(), QPoint(0, 0)).y() >= 0);
            CHECK(radioCardBase->mapTo(audioScroll->viewport(), QPoint(0, 0)).y() >= 0);
            ledChevron->click();
            CHECK(!ledCardBase->isExpanded());
            CHECK(audioScroll->verticalScrollBar()->value() == 0);
            CHECK(audioScroll->verticalScrollBar()->maximum() == 0);

            // Open all four left cards, then close them from the bottom up.
            QToolButton* audioChevron = audioCardBase
                ? audioCardBase->findChild<QToolButton*>(QStringLiteral("CardChevron"))
                : nullptr;
            CHECK(audioChevron != nullptr);
            if (audioChevron && audioCardBase && batteryCardBase && batteryChevron) {
                audioChevron->click();
                ledChevron->click();
                batteryChevron->click();
                radioChevron->click();
                CHECK(audioCardBase->isExpanded() && ledCardBase->isExpanded() &&
                      batteryCardBase->isExpanded() && radioCardBase->isExpanded());
                radioChevron->click();
                CHECK(!radioCardBase->isExpanded());
                CHECK(audioScroll->verticalScrollBar()->value() == 0);
                batteryChevron->click();
                CHECK(!batteryCardBase->isExpanded());
                CHECK(audioScroll->verticalScrollBar()->value() == 0);
                ledChevron->click();
                CHECK(!ledCardBase->isExpanded());
                CHECK(audioScroll->verticalScrollBar()->value() == 0);
                audioChevron->click();
                CHECK(!audioCardBase->isExpanded());
                CHECK(audioScroll->verticalScrollBar()->value() == 0);
                CHECK(audioScroll->verticalScrollBar()->maximum() == 0);
                CHECK(audioCardBase->mapTo(audioScroll->viewport(), QPoint(0, 0)).y() >= 0 &&
                      ledCardBase->mapTo(audioScroll->viewport(), QPoint(0, 0)).y() >= 0 &&
                      batteryCardBase->mapTo(audioScroll->viewport(), QPoint(0, 0)).y() >= 0 &&
                      radioCardBase->mapTo(audioScroll->viewport(), QPoint(0, 0)).y() >= 0);
            }
        }
    }
    onTopAction->setChecked(true);
    CHECK(window.windowFlags().testFlag(Qt::WindowStaysOnTopHint));
    CHECK(window.isVisible());
    onTopAction->setChecked(false);
    CHECK(!window.windowFlags().testFlag(Qt::WindowStaysOnTopHint));
    CHECK(window.isVisible());

    // Card column controls keep their dark background. Transparent column
    // layers must not remove the fill from their child controls.
    {
        QWidget fieldHost;
        showHidden(&fieldHost);
        fieldHost.resize(320, 340);
        QScrollArea fieldScroll(&fieldHost);
        fieldScroll.setObjectName(QStringLiteral("CardColumnScroll"));
        fieldScroll.viewport()->setObjectName(QStringLiteral("CardColumnViewport"));
        fieldScroll.setWidgetResizable(true);
        fieldScroll.resize(292, 320);
        QWidget fieldContent;
        fieldContent.setObjectName(QStringLiteral("CardColumnContent"));
        QVBoxLayout fieldLayout(&fieldContent);
        QComboBox fieldCombo;
        fieldCombo.addItem(QStringLiteral("USB powered"));
        QSpinBox fieldSpin;
        fieldSpin.setValue(150);
        fieldSpin.setSuffix(QStringLiteral(" mOhm"));
        QPushButton fieldButton(QStringLiteral("Run sag test"));
        QListWidget fieldList;
        fieldList.setMinimumHeight(40);
        QProgressBar fieldBar;
        fieldLayout.addWidget(&fieldCombo);
        fieldLayout.addWidget(&fieldSpin);
        fieldLayout.addWidget(&fieldButton);
        fieldLayout.addWidget(&fieldList);
        fieldLayout.addWidget(&fieldBar);
        fieldScroll.setWidget(&fieldContent);
        QCoreApplication::processEvents();
        const auto checkBackground = [](QWidget* field, const QColor& color) {
            CHECK(field->width() > 70 && field->height() >= 4);
            QImage image(field->size(), QImage::Format_ARGB32);
            image.fill(Qt::transparent);
            field->render(&image);
            CHECK(image.pixelColor(field->width() - 35, field->height() / 2) == color);
        };
        const QColor fieldColor(QStringLiteral("#1d2029"));
        checkBackground(&fieldCombo, fieldColor);
        checkBackground(&fieldSpin, fieldColor);
        checkBackground(&fieldButton, fieldColor);
        checkBackground(&fieldList, QColor(QStringLiteral("#0a0b0e")));
        checkBackground(&fieldBar, fieldColor);
        closeHidden(&fieldHost);
    }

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

    // Battery card: load readback, auto-moved voltage slider, load controls.
    QSlider* batterySlider =
        batteryCard->findChild<QSlider*>(QStringLiteral("BatteryVoltageSlider"));
    QSpinBox* resistanceBox =
        batteryCard->findChild<QSpinBox*>(QStringLiteral("BatteryResistanceBox"));
    QPushButton* idleButton =
        batteryCard->findChild<QPushButton*>(QStringLiteral("BatteryIdleButton"));
    QPushButton* wifiButton =
        batteryCard->findChild<QPushButton*>(QStringLiteral("BatteryWifiTxButton"));
    QComboBox* powerBox =
        batteryCard->findChild<QComboBox*>(QStringLiteral("BatteryPowerBox"));
    QComboBox* modelBox =
        batteryCard->findChild<QComboBox*>(QStringLiteral("BatteryModelBox"));
    QPushButton* sagButton =
        batteryCard->findChild<QPushButton*>(QStringLiteral("BatterySagTestButton"));
    QLabel* sagLabel =
        batteryCard->findChild<QLabel*>(QStringLiteral("BatterySagResult"));
    CHECK(batterySlider != nullptr);
    CHECK(resistanceBox != nullptr);
    CHECK(idleButton != nullptr);
    CHECK(wifiButton != nullptr);
    CHECK(powerBox != nullptr && powerBox->count() == 2);
    CHECK(modelBox != nullptr && modelBox->count() == 5);
    CHECK(sagButton != nullptr);
    CHECK(sagLabel != nullptr);
    CHECK(sagLabel && sagLabel->text() == QStringLiteral("Sag test: not run"));
    if (powerBox) {
        CHECK(powerBox->currentText() == QStringLiteral("USB powered"));
        CHECK(waitUntil([&] {
            return startControl.hasCommand(
                QStringLiteral("part battery input set:usb-power=1"));
        }));
    }
    CHECK(waitUntil([&] {
        return widgetHasText(batteryCard, QStringLiteral("Battery: 3600 mV")) &&
               widgetHasText(batteryCard, QStringLiteral("ADC: 1800 mV")) &&
               widgetHasText(batteryCard, QStringLiteral("Drop: 0 mV")) &&
               widgetHasText(batteryCard, QStringLiteral("Rest: 3.60 V (3600 mV)")) &&
               batterySlider && batterySlider->value() == 3600;
    }));
    if (modelBox) {
        modelBox->setCurrentIndex(1);
        CHECK(waitUntil([&] {
            return startControl.hasCommand(
                       QStringLiteral("part battery input set:voltage=4.20")) &&
                   modelBox->currentIndex() == 1 &&
                   widgetHasText(batteryCard, QStringLiteral("Rest: 4.20 V (4200 mV)"));
        }));
    }
    if (wifiButton) {
        wifiButton->click();
        CHECK(waitUntil([&] {
            return startControl.hasCommand(
                       QStringLiteral("part battery input set:load-ma=355")) &&
                   cardSummary(batteryCard) ==
                       QStringLiteral("USB power · 4200 mV · ADC 2100 mV · 355 mA") &&
                   widgetHasText(batteryCard, QStringLiteral("Drop: 0 mV"));
        }));
    }
    if (powerBox) {
        // Battery power makes the cell carry the 355 mA load and the drop.
        powerBox->setCurrentIndex(1);
        CHECK(waitUntil([&] {
            return startControl.hasCommand(
                       QStringLiteral("part battery input set:usb-power=0")) &&
                   cardSummary(batteryCard) ==
                       QStringLiteral("Battery · 4147 mV · ADC 2074 mV · 355 mA") &&
                   widgetHasText(batteryCard, QStringLiteral("Battery: 4147 mV")) &&
                   widgetHasText(batteryCard, QStringLiteral("ADC: 2074 mV")) &&
                   widgetHasText(batteryCard, QStringLiteral("Drop: 53 mV")) &&
                   batterySlider && batterySlider->value() == 4147;
        }));
        // USB power supplies the load, so the cell returns to rest.
        powerBox->setCurrentIndex(0);
        CHECK(waitUntil([&] {
            return startControl.hasCommand(
                       QStringLiteral("part battery input set:usb-power=1")) &&
                   cardSummary(batteryCard) ==
                       QStringLiteral("USB power · 4200 mV · ADC 2100 mV · 355 mA") &&
                   widgetHasText(batteryCard, QStringLiteral("Battery: 4200 mV")) &&
                   widgetHasText(batteryCard, QStringLiteral("ADC: 2100 mV")) &&
                   widgetHasText(batteryCard, QStringLiteral("Drop: 0 mV")) &&
                   batterySlider && batterySlider->value() == 4200;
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
                       QStringLiteral("part battery input set:resistance-mohm=200")) &&
                   modelBox && modelBox->currentText() == QStringLiteral("Custom");
        }));
    }

    // Sag test applies load steps on Battery power, shows measured drop and
    // internal resistance, then restores the saved Power and load.
    if (sagButton && sagLabel && powerBox && modelBox && resistanceBox) {
        CHECK(sagButton->isEnabled());
        const int load160Count = startControl.commandCount(
            QStringLiteral("part battery input set:load-ma=160"));
        const int load355Count = startControl.commandCount(
            QStringLiteral("part battery input set:load-ma=355"));
        sagButton->click();
        CHECK(!sagButton->isEnabled());
        CHECK(sagLabel->text() == QStringLiteral("Sag test: running 40 mA..."));
        CHECK(waitUntil([&] {
            return sagLabel->text() ==
                       QStringLiteral("Sag test: 3 load steps\n"
                                      "40 mA: drop 8 mV, 200 mOhm\n"
                                      "160 mA: drop 32 mV, 200 mOhm\n"
                                      "355 mA: drop 71 mV, 200 mOhm") &&
                   startControl.commandCount(
                       QStringLiteral("part battery input set:load-ma=160")) ==
                       load160Count + 1 &&
                   startControl.commandCount(
                       QStringLiteral("part battery input set:load-ma=355")) ==
                       load355Count + 1 &&
                   powerBox->currentIndex() == 0 && powerBox->isEnabled() &&
                   sagButton->isEnabled() &&
                   startControl.hasCommand(
                       QStringLiteral("part battery input set:usb-power=0")) &&
                   cardSummary(batteryCard) ==
                       QStringLiteral("USB power · 4200 mV · ADC 2100 mV · 40 mA") &&
                   widgetHasText(batteryCard, QStringLiteral("Battery: 4200 mV")) &&
                   widgetHasText(batteryCard, QStringLiteral("Drop: 0 mV")) &&
                   widgetHasText(batteryCard, QStringLiteral("Load: 40 mA"));
        }));
        CHECK(modelBox->currentText() == QStringLiteral("Custom"));
    }

    // BatteryDock reset restores all controls and the rest label even when the
    // slider does not move during reset.
    {
        BatteryDock dock;
        dock.setConnected(true);
        QSlider* dockSlider =
            dock.findChild<QSlider*>(QStringLiteral("BatteryVoltageSlider"));
        QSpinBox* dockResistance =
            dock.findChild<QSpinBox*>(QStringLiteral("BatteryResistanceBox"));
        QComboBox* dockModel =
            dock.findChild<QComboBox*>(QStringLiteral("BatteryModelBox"));
        QComboBox* dockPower =
            dock.findChild<QComboBox*>(QStringLiteral("BatteryPowerBox"));
        CHECK(dockSlider != nullptr && dockResistance != nullptr &&
              dockModel != nullptr && dockPower != nullptr);
        if (dockSlider && dockResistance && dockModel && dockPower) {
            // A pending model change keeps the selected controls and Custom
            // through an older state reply.
            dockModel->setCurrentIndex(1);
            CHECK(dockSlider->value() == 4200);
            CHECK(dockResistance->value() == 150);
            CHECK(dock.restMv() == 4200);
            CHECK(dock.resistanceMOhm() == 150);
            dockSlider->setValue(3700);
            CHECK(dockModel->currentText() == QStringLiteral("Custom"));
            CHECK(dock.restMv() == 3700);
            BatteryReading reading;
            reading.batteryMv = 3700;
            reading.adcMv = 1850;
            reading.ocvMv = 4200;
            reading.dropMv = 0;
            reading.resistanceMOhm = 150;
            dock.setReadback(reading);
            CHECK(widgetHasText(&dock, QStringLiteral("Rest: 3.70 V (3700 mV)")));
            CHECK(dockSlider->value() == 3700);
            CHECK(dockModel->currentText() == QStringLiteral("Custom"));
            CHECK(dock.restMv() == 3700);
            reading.ocvMv = 3700;
            dock.setReadback(reading);
            CHECK(dockModel->currentIndex() == 0);
            // A transient reply with old resistance does not make a newly
            // selected model preset show Custom.
            dockModel->setCurrentIndex(3);
            CHECK(dockResistance->value() == 500);
            reading.resistanceMOhm = 150;
            dock.setReadback(reading);
            CHECK(dockResistance->value() == 500);
            CHECK(dockModel->currentIndex() == 3);
            CHECK(dock.resistanceMOhm() == 500);
            reading.resistanceMOhm = 500;
            dock.setReadback(reading);
            CHECK(dockModel->currentIndex() == 3);
            // Reported resistance and rest voltage sync the controls and
            // model selector to the matching preset or Custom.
            reading.batteryMv = 4200;
            reading.adcMv = 2100;
            reading.ocvMv = 4200;
            reading.resistanceMOhm = 200;
            dock.setReadback(reading);
            CHECK(dockResistance->value() == 200);
            CHECK(dockModel->currentText() == QStringLiteral("Custom"));
            CHECK(widgetHasText(&dock, QStringLiteral("Rest: 4.20 V (4200 mV)")));
            reading.batteryMv = 3700;
            reading.adcMv = 1850;
            reading.ocvMv = 3700;
            reading.resistanceMOhm = 500;
            dock.setReadback(reading);
            CHECK(dockResistance->value() == 500);
            CHECK(dockModel->currentIndex() == 3);
            CHECK(widgetHasText(&dock, QStringLiteral("Rest: 3.70 V (3700 mV)")));
            dockPower->setCurrentIndex(1);
            dockResistance->setValue(200);
            dock.reset();
            CHECK(dockPower->currentIndex() == 0);
            CHECK(dockModel->currentIndex() == 0);
            CHECK(dockSlider->value() == 3700);
            CHECK(dockResistance->value() == 150);
            CHECK(widgetHasText(&dock, QStringLiteral("Rest: 3.70 V (3700 mV)")));
            CHECK(cardSummary(&dock) == QStringLiteral("Press Start"));
        }
    }
    // Battery samples export as CSV with time, voltages, load, and model.
    {
        BatteryDock csvDock;
        csvDock.setConnected(true);
        QPushButton* csvButton = csvDock.findChild<QPushButton*>(
            QStringLiteral("BatterySaveSamplesButton"));
        CHECK(csvButton != nullptr);
        CHECK(csvButton && csvButton->isEnabled());
        BatteryReading csvReading;
        csvReading.batteryMv = 3694;
        csvReading.adcMv = 1847;
        csvReading.ocvMv = 3700;
        csvReading.loadMa = 40;
        csvReading.dropMv = 6;
        csvReading.resistanceMOhm = 150;
        csvDock.setReadback(csvReading);
        const QString quotedName = QStringLiteral("Aged, \"cell\"");
        CHECK(csvDock.saveCustomProfile(quotedName, 4100, 320));
        BatteryReading quotedReading;
        quotedReading.batteryMv = 4100;
        quotedReading.adcMv = 2050;
        quotedReading.ocvMv = 4100;
        quotedReading.dropMv = 0;
        quotedReading.resistanceMOhm = 320;
        csvDock.setReadback(quotedReading);
        const QString csv = csvDock.samplesCsv();
        CHECK(csv.startsWith(QStringLiteral("time,battery_mv,adc_mv,load_ma,model\n")));
        CHECK(csv.contains(QStringLiteral(",3694,1847,40,1S Li-ion 3.7 V\n")));
        CHECK(csv.contains(QStringLiteral(",4100,2050,0,\"Aged, \"\"cell\"\"\"\n")));
        CHECK(csvDock.deleteCustomProfile(quotedName));
        QTemporaryDir csvDir;
        CHECK(csvDir.isValid());
        const QString csvPath = csvDir.filePath(QStringLiteral("samples.csv"));
        CHECK(csvDock.saveSamplesCsv(csvPath));
        QFile csvFile(csvPath);
        CHECK(csvFile.open(QIODevice::ReadOnly));
        CHECK(QString::fromUtf8(csvFile.readAll()) == csv);
        csvDock.setConnected(false);
        CHECK(csvButton && !csvButton->isEnabled());
        CHECK(csvDock.samplesCsv() ==
              QStringLiteral("time,battery_mv,adc_mv,load_ma,model\n"));
    }
    // Low cell voltage and high voltage drop show warning and fault states in
    // the card status and summary line.
    {
        BatteryDock healthDock;
        healthDock.setConnected(true);
        QLabel* status = healthDock.findChild<QLabel*>(QStringLiteral("BatteryStatus"));
        CHECK(status != nullptr);
        if (status) {
            BatteryReading reading;
            reading.batteryMv = 3700;
            reading.adcMv = 1850;
            reading.ocvMv = 3700;
            reading.dropMv = 0;
            reading.resistanceMOhm = 150;
            healthDock.setReadback(reading);
            CHECK(status->text() == QStringLiteral("Status: OK"));
            CHECK(status->property("batteryHealth").toString() == QStringLiteral("ok"));
            reading.batteryMv = 3301;
            reading.adcMv = 1650;
            reading.ocvMv = 3301;
            reading.dropMv = 99;
            healthDock.setReadback(reading);
            CHECK(status->text() == QStringLiteral("Status: OK"));
            reading.batteryMv = 3300;
            reading.adcMv = 1650;
            reading.ocvMv = 3300;
            reading.dropMv = 0;
            healthDock.setReadback(reading);
            CHECK(status->text() == QStringLiteral("Warning: low cell voltage"));
            CHECK(status->property("batteryHealth").toString() == QStringLiteral("warning"));
            CHECK(cardSummary(&healthDock).startsWith(
                QStringLiteral("Warning: low cell voltage · ")));
            reading.batteryMv = 3001;
            reading.adcMv = 1500;
            reading.ocvMv = 3001;
            healthDock.setReadback(reading);
            CHECK(status->text() == QStringLiteral("Warning: low cell voltage"));
            reading.batteryMv = 3000;
            reading.adcMv = 1500;
            reading.ocvMv = 3000;
            healthDock.setReadback(reading);
            CHECK(status->text() == QStringLiteral("Fault: low cell voltage"));
            CHECK(status->property("batteryHealth").toString() == QStringLiteral("fault"));
            CHECK(cardSummary(&healthDock).startsWith(
                QStringLiteral("Fault: low cell voltage · ")));
            reading.batteryMv = 3700;
            reading.adcMv = 1850;
            reading.ocvMv = 3700;
            reading.dropMv = 99;
            healthDock.setReadback(reading);
            CHECK(status->text() == QStringLiteral("Status: OK"));
            reading.dropMv = 100;
            healthDock.setReadback(reading);
            CHECK(status->text() == QStringLiteral("Warning: high voltage drop"));
            CHECK(cardSummary(&healthDock).startsWith(
                QStringLiteral("Warning: high voltage drop · ")));
            reading.dropMv = 149;
            healthDock.setReadback(reading);
            CHECK(status->text() == QStringLiteral("Warning: high voltage drop"));
            reading.dropMv = 150;
            healthDock.setReadback(reading);
            CHECK(status->text() == QStringLiteral("Fault: high voltage drop"));
            reading.batteryMv = 3200;
            reading.adcMv = 1600;
            reading.ocvMv = 3200;
            healthDock.setReadback(reading);
            CHECK(status->text() ==
                  QStringLiteral("Fault: low cell voltage, high voltage drop"));
            CHECK(cardSummary(&healthDock).startsWith(
                QStringLiteral("Fault: low cell voltage, high voltage drop · ")));
            healthDock.reset();
            CHECK(status->text() == QStringLiteral("Status: -"));
            CHECK(status->property("batteryHealth").toString().isEmpty());
            CHECK(cardSummary(&healthDock) == QStringLiteral("Press Start"));
        }
    }
    // Saved Custom battery profiles persist in settings, apply their pair, and
    // stay saved across reset until deleted.
    {
        const QString profileName = QStringLiteral("Aged 4200 test");
        {
            BatteryDock profileDock;
            profileDock.setConnected(true);
            QComboBox* profileModel =
                profileDock.findChild<QComboBox*>(QStringLiteral("BatteryModelBox"));
            QSlider* profileVoltage =
                profileDock.findChild<QSlider*>(QStringLiteral("BatteryVoltageSlider"));
            QSpinBox* profileResistance =
                profileDock.findChild<QSpinBox*>(QStringLiteral("BatteryResistanceBox"));
            QPushButton* saveProfile =
                profileDock.findChild<QPushButton*>(QStringLiteral("BatterySaveProfileButton"));
            QPushButton* deleteProfile =
                profileDock.findChild<QPushButton*>(QStringLiteral("BatteryDeleteProfileButton"));
            CHECK(profileModel && profileVoltage && profileResistance);
            CHECK(saveProfile && deleteProfile);
            CHECK(profileDock.saveCustomProfile(profileName, 4100, 320));
            if (profileModel && profileVoltage && profileResistance) {
                CHECK(profileModel->count() == 6);
                CHECK(profileModel->findText(profileName) == 4);
                CHECK(profileModel->currentText() == profileName);
                CHECK(profileVoltage->value() == 4100);
                CHECK(profileResistance->value() == 320);
            }
            CHECK(!profileDock.saveCustomProfile(QString(), 4100, 320));
            CHECK(!profileDock.saveCustomProfile(QStringLiteral("Custom"), 4100, 320));
            CHECK(!profileDock.saveCustomProfile(QStringLiteral("1S Li-ion 3.7 V"), 4100, 320));
            CHECK(!profileDock.saveCustomProfile(QStringLiteral("Bad range"), 2900, 320));
        }
        {
            BatteryDock reloaded;
            reloaded.setConnected(true);
            QComboBox* reloadedModel =
                reloaded.findChild<QComboBox*>(QStringLiteral("BatteryModelBox"));
            QSlider* reloadedVoltage =
                reloaded.findChild<QSlider*>(QStringLiteral("BatteryVoltageSlider"));
            QSpinBox* reloadedResistance =
                reloaded.findChild<QSpinBox*>(QStringLiteral("BatteryResistanceBox"));
            CHECK(reloadedModel && reloadedVoltage && reloadedResistance);
            if (reloadedModel && reloadedVoltage && reloadedResistance) {
                CHECK(reloadedModel->findText(profileName) == 4);
                CHECK(reloadedModel->currentIndex() == 0);
                reloadedModel->setCurrentIndex(4);
                CHECK(reloadedVoltage->value() == 4100);
                CHECK(reloadedResistance->value() == 320);
                reloaded.reset();
                CHECK(reloadedModel->findText(profileName) == 4);
                CHECK(reloadedModel->currentIndex() == 0);
                CHECK(reloadedVoltage->value() == 3700);
                CHECK(reloadedResistance->value() == 150);
                reloaded.setConnected(true);
                BatteryReading profileReading;
                profileReading.batteryMv = 4100;
                profileReading.adcMv = 2050;
                profileReading.ocvMv = 4100;
                profileReading.dropMv = 0;
                profileReading.resistanceMOhm = 320;
                reloaded.setReadback(profileReading);
                CHECK(reloadedModel->currentText() == profileName);
                CHECK(reloaded.saveCustomProfile(profileName, 4050, 280));
                CHECK(reloadedModel->count() == 6);
                CHECK(reloadedModel->currentText() == profileName);
                CHECK(reloadedVoltage->value() == 4050);
                CHECK(reloadedResistance->value() == 280);
                CHECK(reloaded.deleteCustomProfile(profileName));
                CHECK(reloadedModel->findText(profileName) < 0);
                CHECK(reloadedModel->count() == 5);
            }
        }
        {
            BatteryDock matching;
            matching.setConnected(true);
            QComboBox* matchingModel =
                matching.findChild<QComboBox*>(QStringLiteral("BatteryModelBox"));
            QPushButton* matchingDelete =
                matching.findChild<QPushButton*>(QStringLiteral("BatteryDeleteProfileButton"));
            const QString matchName = QStringLiteral("Preset match test");
            CHECK(matching.saveCustomProfile(matchName, 3700, 500));
            CHECK(matchingModel && matchingDelete);
            if (matchingModel && matchingDelete) {
                CHECK(matchingModel->currentText() == matchName);
                CHECK(matchingDelete->isEnabled());
                const int profileIndex = matchingModel->findText(matchName);
                CHECK(profileIndex == 4);
                BatteryReading reading;
                reading.batteryMv = 3700;
                reading.adcMv = 1850;
                reading.ocvMv = 3700;
                reading.dropMv = 0;
                reading.resistanceMOhm = 500;
                matching.setReadback(reading);
                CHECK(matchingModel->currentText() == matchName);
                CHECK(matchingDelete->isEnabled());
                matchingModel->setCurrentIndex(3);
                matching.setReadback(reading);
                CHECK(matchingModel->currentIndex() == 3);
                CHECK(matchingModel->currentText() == QStringLiteral("1S Li-ion 500 mOhm"));
                CHECK(!matchingDelete->isEnabled());
                matchingModel->setCurrentIndex(profileIndex);
                matching.setReadback(reading);
                CHECK(matchingModel->currentText() == matchName);
                CHECK(matchingDelete->isEnabled());
                CHECK(matching.deleteCustomProfile(matchName));
                CHECK(matchingModel->findText(matchName) < 0);
                CHECK(matchingModel->currentIndex() == 3);
                CHECK(!matchingDelete->isEnabled());
            }
        }
        BatteryDock clean;
        QComboBox* cleanModel =
            clean.findChild<QComboBox*>(QStringLiteral("BatteryModelBox"));
        CHECK(cleanModel && cleanModel->findText(profileName) < 0);
    }
    // Sag test restores the saved Power and load on timeout and disconnect.
    {
        BatteryDock sagDock;
        sagDock.setConnected(true);
        QComboBox* sagPower =
            sagDock.findChild<QComboBox*>(QStringLiteral("BatteryPowerBox"));
        QSlider* sagLoad =
            sagDock.findChild<QSlider*>(QStringLiteral("BatteryLoadSlider"));
        QPushButton* sagRun = sagDock.findChild<QPushButton*>(
            QStringLiteral("BatterySagTestButton"));
        QLabel* sagResult =
            sagDock.findChild<QLabel*>(QStringLiteral("BatterySagResult"));
        CHECK(sagPower != nullptr && sagLoad != nullptr && sagRun != nullptr &&
              sagResult != nullptr);
        if (sagPower && sagLoad && sagRun && sagResult) {
            sagPower->setCurrentIndex(1);
            sagLoad->setValue(85);
            QList<int> timeoutLoads;
            QList<bool> timeoutPowers;
            QObject::connect(&sagDock, &BatteryDock::loadRequested,
                             [&](int ma) { timeoutLoads.append(ma); });
            QObject::connect(&sagDock, &BatteryDock::powerRequested,
                             [&](bool usb) { timeoutPowers.append(usb); });
            sagRun->click();
            CHECK(!sagRun->isEnabled());
            CHECK(sagResult->text() == QStringLiteral("Sag test: running 40 mA..."));
            CHECK(sagLoad->value() == 40);
            CHECK(widgetHasText(&sagDock, QStringLiteral("Load: 40 mA")));
            timeoutLoads.clear();
            timeoutPowers.clear();
            CHECK(QMetaObject::invokeMethod(&sagDock, "onSagTestTimeout",
                                            Qt::DirectConnection));
            CHECK(sagResult->text() == QStringLiteral("Sag test: timed out"));
            CHECK((timeoutLoads == QList<int>{85}));
            CHECK((timeoutPowers == QList<bool>{false}));
            CHECK(sagPower->currentIndex() == 1);
            CHECK(sagLoad->value() == 85);
            CHECK(widgetHasText(&sagDock, QStringLiteral("Load: 85 mA")));
            CHECK(sagRun->isEnabled());
            // A disconnect in the middle stops the test and restores the
            // controls for the next connection.
            sagRun->click();
            CHECK(sagLoad->value() == 40);
            sagDock.setConnected(false);
            CHECK(sagResult->text() == QStringLiteral("Sag test: stopped"));
            CHECK(sagPower->currentIndex() == 1);
            CHECK(sagLoad->value() == 85);
            CHECK(widgetHasText(&sagDock, QStringLiteral("Load: 85 mA")));
            CHECK(!sagRun->isEnabled());
            sagDock.setConnected(true);
            CHECK(sagRun->isEnabled());
        }
    }
    // Sag test sends the selected model values, ignores stale replies, records
    // all three steps, restores Power and load with commands, and reset stops
    // a running test.
    {
        BatteryDock flowDock;
        flowDock.setConnected(true);
        QComboBox* flowPower =
            flowDock.findChild<QComboBox*>(QStringLiteral("BatteryPowerBox"));
        QComboBox* flowModel =
            flowDock.findChild<QComboBox*>(QStringLiteral("BatteryModelBox"));
        QSlider* flowLoad =
            flowDock.findChild<QSlider*>(QStringLiteral("BatteryLoadSlider"));
        QSpinBox* flowResistance =
            flowDock.findChild<QSpinBox*>(QStringLiteral("BatteryResistanceBox"));
        QPushButton* flowRun =
            flowDock.findChild<QPushButton*>(QStringLiteral("BatterySagTestButton"));
        QLabel* flowResult =
            flowDock.findChild<QLabel*>(QStringLiteral("BatterySagResult"));
        CHECK(flowPower && flowModel && flowLoad && flowResistance && flowRun && flowResult);
        if (flowPower && flowModel && flowLoad && flowResistance && flowRun && flowResult) {
            QList<int> loads;
            QList<int> voltages;
            QList<int> resistances;
            QList<bool> powers;
            QObject::connect(&flowDock, &BatteryDock::loadRequested,
                             [&](int ma) { loads.append(ma); });
            QObject::connect(&flowDock, &BatteryDock::voltageRequested,
                             [&](int mv) { voltages.append(mv); });
            QObject::connect(&flowDock, &BatteryDock::resistanceRequested,
                             [&](int mohm) { resistances.append(mohm); });
            QObject::connect(&flowDock, &BatteryDock::powerRequested,
                             [&](bool usb) { powers.append(usb); });
            flowPower->setCurrentIndex(1);
            flowLoad->setValue(85);
            flowModel->setCurrentIndex(1);
            flowResistance->setValue(200);
            loads.clear();
            voltages.clear();
            resistances.clear();
            powers.clear();
            flowRun->click();
            CHECK(!flowRun->isEnabled());
            CHECK((loads == QList<int>{0, 40}));
            CHECK((voltages == QList<int>{4200}));
            CHECK((resistances == QList<int>{200}));
            CHECK((powers == QList<bool>{false}));
            // Stale replies with the wrong load, rest voltage, or resistance
            // do not become a test step.
            BatteryReading reading;
            reading.batteryMv = 4129;
            reading.adcMv = 2065;
            reading.ocvMv = 4200;
            reading.loadMa = 160;
            reading.dropMv = 71;
            reading.resistanceMOhm = 200;
            flowDock.setReadback(reading);
            CHECK(flowResult->text() == QStringLiteral("Sag test: running 40 mA..."));
            reading.loadMa = 40;
            reading.ocvMv = 4100;
            flowDock.setReadback(reading);
            CHECK(flowResult->text() == QStringLiteral("Sag test: running 40 mA..."));
            reading.ocvMv = 4200;
            reading.resistanceMOhm = 150;
            flowDock.setReadback(reading);
            CHECK(flowResult->text() == QStringLiteral("Sag test: running 40 mA..."));
            reading = BatteryReading{};
            reading.batteryMv = 4192;
            reading.adcMv = 2096;
            reading.ocvMv = 4200;
            reading.loadMa = 40;
            reading.dropMv = 8;
            reading.resistanceMOhm = 200;
            flowDock.setReadback(reading);
            CHECK(flowResult->text() == QStringLiteral("Sag test: running 160 mA..."));
            CHECK(QMetaObject::invokeMethod(&flowDock, "onSagStepTimeout",
                                            Qt::DirectConnection));
            CHECK(loads.last() == 160);
            // A part reply without the optional model fields uses drop_mv.
            reading = BatteryReading{};
            reading.batteryMv = 4168;
            reading.adcMv = 2084;
            reading.loadMa = 160;
            reading.dropMv = 32;
            reading.resistanceMOhm = -1;
            flowDock.setReadback(reading);
            CHECK(flowResult->text() == QStringLiteral("Sag test: running 355 mA..."));
            CHECK(QMetaObject::invokeMethod(&flowDock, "onSagStepTimeout",
                                            Qt::DirectConnection));
            CHECK(loads.last() == 355);
            reading = BatteryReading{};
            reading.batteryMv = 4129;
            reading.adcMv = 2065;
            reading.ocvMv = 4200;
            reading.loadMa = 355;
            reading.dropMv = 71;
            reading.resistanceMOhm = 200;
            flowDock.setReadback(reading);
            CHECK(flowResult->text() ==
                  QStringLiteral("Sag test: 3 load steps\n"
                                 "40 mA: drop 8 mV, 200 mOhm\n"
                                 "160 mA: drop 32 mV, 200 mOhm\n"
                                 "355 mA: drop 71 mV, 200 mOhm"));
            CHECK(flowRun->isEnabled());
            CHECK(flowPower->currentIndex() == 1);
            CHECK(flowLoad->value() == 85);
            CHECK(widgetHasText(&flowDock, QStringLiteral("Load: 85 mA")));
            CHECK((loads == QList<int>{0, 40, 160, 355, 85}));
            CHECK((voltages == QList<int>{4200}));
            CHECK((resistances == QList<int>{200}));
            CHECK((powers == QList<bool>{false, false}));
            // Reset stops a running test and clears the result label and controls.
            flowRun->click();
            CHECK(!flowRun->isEnabled());
            flowDock.reset();
            CHECK(!flowRun->isEnabled());
            CHECK(flowResult->text() == QStringLiteral("Sag test: not run"));
            CHECK(flowPower->currentIndex() == 0);
            CHECK(flowLoad->value() == 0);
            CHECK(flowResistance->value() == 150);
        }
    }
    // A disconnected card cannot start a sag test.
    {
        BatteryDock offlineDock;
        QPushButton* offlineRun =
            offlineDock.findChild<QPushButton*>(QStringLiteral("BatterySagTestButton"));
        QLabel* offlineResult =
            offlineDock.findChild<QLabel*>(QStringLiteral("BatterySagResult"));
        CHECK(offlineRun && offlineResult);
        if (offlineRun && offlineResult) {
            CHECK(!offlineRun->isEnabled());
            offlineRun->click();
            CHECK(offlineResult->text() == QStringLiteral("Sag test: not run"));
        }
    }
    // Wire animation timer runs while a wire is held or pulsing, and stops
    // when both are clear.
    {
        WireOverlay testWires(nullptr);
        QWidget testCard;
        testWires.addWire(QStringLiteral("battery"), &testCard, true);
        const auto spin = [](int ms) {
            QElapsedTimer timer;
            timer.start();
            while (timer.elapsed() < ms) {
                QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            }
        };
        CHECK(!testWires.isAnimating());
        testWires.setActive(QStringLiteral("battery"), true);
        CHECK(testWires.isAnimating());
        CHECK(testWires.frameIntervalMs() == 50);
        testWires.pulse(QStringLiteral("battery"), 30);
        CHECK(testWires.frameIntervalMs() == 16);
        spin(50);
        CHECK(testWires.isAnimating());
        CHECK(testWires.frameIntervalMs() == 50);
        testWires.setActive(QStringLiteral("battery"), false);
        CHECK(!testWires.isAnimating());
        testWires.pulse(QStringLiteral("battery"), 20);
        CHECK(testWires.isAnimating());
        spin(50);
        CHECK(!testWires.isAnimating());
        testWires.setActive(QStringLiteral("battery"), true);
        testWires.setActive(QStringLiteral("battery"), false);
        CHECK(!testWires.isAnimating());
    }
    // The battery wire stays active for the whole emulator session, even at
    // 0 mA load.
    CHECK(wires->isActive(QStringLiteral("battery")));
    QSlider* batteryLoadSlider =
        batteryCard->findChild<QSlider*>(QStringLiteral("BatteryLoadSlider"));
    CHECK(batteryLoadSlider != nullptr);
    if (batteryLoadSlider) {
        batteryLoadSlider->setValue(0);
        CHECK(waitUntil([&] {
            return startControl.hasCommand(
                QStringLiteral("part battery input set:load-ma=0"));
        }));
    }
    CHECK(QMetaObject::invokeMethod(
        &window, "onControlCommandReply", Qt::DirectConnection,
        Q_ARG(QString, QStringLiteral("part battery state")),
        Q_ARG(QString, QStringLiteral(
                       "ok battery_mv=4200 adc_mv=2100 ocv_mv=4200 load_ma=0 drop_mv=0 "
                       "usb_power=true resistance_mohm=200"))));
    CHECK(wires->isActive(QStringLiteral("battery")));

    // Reset chip, Restart + ready, and EN low return the battery wire to the
    // default state and keep readback from relighting it. Reset, EN high, and
    // Restart + ready resend the selected model and Power setting.
    QAction* resetChipAction = window.findChild<QAction*>(QStringLiteral("ResetChipAction"));
    CHECK(resetChipAction != nullptr);
    if (resetChipAction) {
        const int voltageCount =
            startControl.commandCount(QStringLiteral("part battery input set:voltage=4.20"));
        const int resistanceCount =
            startControl.commandCount(QStringLiteral("part battery input set:resistance-mohm=200"));
        const int powerCount =
            startControl.commandCount(QStringLiteral("part battery input set:usb-power=1"));
        const int loadCount =
            startControl.commandCount(QStringLiteral("part battery input set:load-ma=0"));
        resetChipAction->trigger();
        CHECK(!wires->isActive(QStringLiteral("battery")));
        CHECK(waitUntil([&] {
            return startControl.hasCommand(QStringLiteral("reset")) &&
                   startControl.commandCount(
                       QStringLiteral("part battery input set:voltage=4.20")) == voltageCount + 1 &&
                   startControl.commandCount(
                       QStringLiteral("part battery input set:resistance-mohm=200")) ==
                       resistanceCount + 1 &&
                   startControl.commandCount(
                       QStringLiteral("part battery input set:usb-power=1")) ==
                       powerCount + 1 &&
                   startControl.commandCount(
                       QStringLiteral("part battery input set:load-ma=0")) ==
                       loadCount + 1;
        }));
        CHECK(QMetaObject::invokeMethod(
            &window, "onControlCommandReply", Qt::DirectConnection,
            Q_ARG(QString, QStringLiteral("part battery state")),
            Q_ARG(QString, QStringLiteral(
                           "ok battery_mv=3600 adc_mv=1800 ocv_mv=3600 load_ma=0 drop_mv=0 "
                           "usb_power=true resistance_mohm=200"))));
        CHECK(!wires->isActive(QStringLiteral("battery")));
    }
    enLowAction->trigger();
    CHECK(!wires->isActive(QStringLiteral("battery")));
    CHECK(QMetaObject::invokeMethod(
        &window, "onControlCommandReply", Qt::DirectConnection,
        Q_ARG(QString, QStringLiteral("part battery state")),
        Q_ARG(QString, QStringLiteral(
                       "ok battery_mv=3550 adc_mv=1775 ocv_mv=3550 load_ma=0 drop_mv=0 "
                       "usb_power=true resistance_mohm=200"))));
    CHECK(!wires->isActive(QStringLiteral("battery")));
    if (modelBox) {
        const int voltageCount =
            startControl.commandCount(QStringLiteral("part battery input set:voltage=3.70"));
        const int resistanceCount =
            startControl.commandCount(QStringLiteral("part battery input set:resistance-mohm=500"));
        modelBox->setCurrentIndex(3);
        CHECK(waitUntil([&] {
            return startControl.commandCount(
                       QStringLiteral("part battery input set:voltage=3.70")) == voltageCount + 1 &&
                   startControl.commandCount(
                       QStringLiteral("part battery input set:resistance-mohm=500")) ==
                       resistanceCount + 1 &&
                   modelBox->currentIndex() == 3;
        }));
    }
    const int enVoltageCount =
        startControl.commandCount(QStringLiteral("part battery input set:voltage=3.70"));
    const int enResistanceCount =
        startControl.commandCount(QStringLiteral("part battery input set:resistance-mohm=500"));
    const int enPowerCount =
        startControl.commandCount(QStringLiteral("part battery input set:usb-power=1"));
    enHighAction->trigger();
    CHECK(waitUntil([&] {
        return startControl.hasCommand(QStringLiteral("en high")) &&
               startControl.commandCount(
                   QStringLiteral("part battery input set:voltage=3.70")) == enVoltageCount + 1 &&
               startControl.commandCount(
                   QStringLiteral("part battery input set:resistance-mohm=500")) ==
                   enResistanceCount + 1 &&
               startControl.commandCount(
                   QStringLiteral("part battery input set:usb-power=1")) ==
                   enPowerCount + 1;
    }));
    CHECK(QMetaObject::invokeMethod(
        &window, "onControlCommandReply", Qt::DirectConnection,
        Q_ARG(QString, QStringLiteral("part battery state")),
        Q_ARG(QString, QStringLiteral(
                       "ok battery_mv=3540 adc_mv=1770 ocv_mv=3540 load_ma=0 drop_mv=0 "
                       "usb_power=true resistance_mohm=500"))));
    CHECK(wires->isActive(QStringLiteral("battery")));
    const int readyVoltageCount =
        startControl.commandCount(QStringLiteral("part battery input set:voltage=3.54"));
    const int readyResistanceCount =
        startControl.commandCount(QStringLiteral("part battery input set:resistance-mohm=500"));
    const int readyPowerCount =
        startControl.commandCount(QStringLiteral("part battery input set:usb-power=1"));
    macroResetAction->trigger();
    CHECK(!wires->isActive(QStringLiteral("battery")));
    CHECK(waitUntil([&] {
        return startControl.commandCount(
                   QStringLiteral("part battery input set:voltage=3.54")) == readyVoltageCount + 1 &&
               startControl.commandCount(
                   QStringLiteral("part battery input set:resistance-mohm=500")) ==
                   readyResistanceCount + 1 &&
               startControl.commandCount(
                   QStringLiteral("part battery input set:usb-power=1")) ==
                   readyPowerCount + 1;
    }));
    CHECK(QMetaObject::invokeMethod(&window, "onUartLine", Qt::DirectConnection,
                                    Q_ARG(QString, QStringLiteral("STAGE: ready"))));
    CHECK(logEdit->toPlainText().contains(QStringLiteral("[gui] macro: reset ready")));
    CHECK(!wires->isActive(QStringLiteral("battery")));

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
    CHECK(checkLogBlock(QStringLiteral("STAGE: ready"), QColor(QStringLiteral("#4fd18b")),
                        true));
    CHECK(checkLogBlock(QStringLiteral("STAGE: boot"), QColor(QStringLiteral("#4fd18b")),
                        false));
    CHECK(QMetaObject::invokeMethod(
        &window, "onUartLine", Qt::DirectConnection,
        Q_ARG(QString, QStringLiteral("BATTERY: adc_mv=1850 battery_mv=3700"))));
    CHECK(checkLogBlock(QStringLiteral("BATTERY: adc_mv=1850 battery_mv=3700"),
                        QColor(QStringLiteral("#ff9d5c")), false));
    CHECK(QMetaObject::invokeMethod(&window, "onUartLine", Qt::DirectConnection,
                                    Q_ARG(QString, QStringLiteral("E (12) test error"))));
    CHECK(checkLogBlock(QStringLiteral("E (12) test error"),
                        QColor(QStringLiteral("#ff8080")), true));
    CHECK(lastLineLabel->text().contains(QStringLiteral("E (12) test error")));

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
        return widgetHasText(radioCard, QStringLiteral("BLE state: 8 functions intercepted"));
    }));
    CHECK(QMetaObject::invokeMethod(&window, "onFrameTiming", Qt::DirectConnection,
                                    Q_ARG(double, 5.0), Q_ARG(double, 1.0),
                                    Q_ARG(int, 0), Q_ARG(int, 47)));
    CHECK(frameLabel->text() == QStringLiteral("Frame: 5.0 ms (47 rows)"));
    CHECK(cardSummary(displayCard) == QStringLiteral("240×320 · frame 5.0 ms"));
    CHECK(cardSummary(radioCard) == QStringLiteral("SoftAP myssid · BLE 8 functions intercepted"));

    // Storage summary follows the SD card state and file count.
    CHECK(QMetaObject::invokeMethod(&window, "onUartLine", Qt::DirectConnection,
                                    Q_ARG(QString, QStringLiteral("SD: mounted 16 MiB"))));
    CHECK(QMetaObject::invokeMethod(&window, "onUartLine", Qt::DirectConnection,
                                    Q_ARG(QString, QStringLiteral("SD: file hello.txt"))));
    CHECK(QMetaObject::invokeMethod(&window, "onUartLine", Qt::DirectConnection,
                                    Q_ARG(QString, QStringLiteral("SD: file notes.txt"))));
    CHECK(cardSummary(sdCard) == QStringLiteral("Mounted: yes · 16 MiB · 2 files"));

    // Touch summary shows the last panel point and the touch-to-log time.
    CHECK(QMetaObject::invokeMethod(&window, "onTouchDown", Qt::DirectConnection,
                                    Q_ARG(int, 120), Q_ARG(int, 160)));
    CHECK(cardSummary(touchCard).startsWith(QStringLiteral("120,160 · ")));
    CHECK(QMetaObject::invokeMethod(&window, "onUartLine", Qt::DirectConnection,
                                    Q_ARG(QString, QStringLiteral("TOUCH: x=120 y=160"))));
    CHECK(waitUntil([&] {
        const QString summary = cardSummary(touchCard);
        return summary.startsWith(QStringLiteral("120,160 · ")) &&
               !summary.contains(QStringLiteral("- ms"));
    }));

    // Closed cards with summary lines fit at the default and minimum sizes.
    for (const QSize& size : {QSize(1120, 860), QSize(1000, 640)}) {
        window.resize(size);
        QCoreApplication::processEvents();
        QCoreApplication::processEvents();
        CHECK(window.size() == size);
        for (QScrollArea* scroll : columnScrolls) {
            CHECK(scroll->verticalScrollBar()->maximum() == 0);
        }
        for (CollapsibleCard* card : cards) {
            CHECK(card->width() == 292);
            QLabel* summary = card->findChild<QLabel*>(QStringLiteral("CardSummary"));
            CHECK(summary != nullptr && !summary->isHidden());
            if (summary) {
                CHECK(!summary->wordWrap());
                CHECK(summary->height() < 2 * summary->fontMetrics().height());
            }
        }
    }

    // Firmware swap while running: missing files block, missing ELF can be
    // cleared, a bin-only entry starts without ELF, and valid swaps work.
    {
        CHECK(window.selectFirmware(QStringLiteral("custom-smoke-coremark")));
        CHECK(firmwareAction->text() == QStringLiteral("Firmware: Smoke CoreMark"));
        CHECK(!window.selectFirmware(QStringLiteral("does-not-exist")));
        CHECK(QMetaObject::invokeMethod(&window, "swapFirmwareNow", Qt::DirectConnection));
        CHECK(logEdit->toPlainText().contains(
            QStringLiteral("[gui] swapping firmware: Smoke CoreMark")));
        CHECK(waitUntil([&] {
            return fakeProcess->stopCount == 1 && fakeProcess->startCount == 2 &&
                   fakeProcess->lastHasElf &&
                   connectionLabel->text() == QStringLiteral("Connected (WSL)");
        }));
        CHECK(window.selectFirmware(QStringLiteral("custom-smoke-demo")));
        CHECK(firmwareAction->text() == QStringLiteral("Firmware: Smoke Demo"));
        CHECK(QMetaObject::invokeMethod(&window, "swapFirmwareNow", Qt::DirectConnection));
        CHECK(logEdit->toPlainText().contains(
            QStringLiteral("[gui] swapping firmware: Smoke Demo")));
        CHECK(waitUntil([&] {
            return fakeProcess->stopCount == 2 && fakeProcess->startCount == 3 &&
                   fakeProcess->lastHasElf &&
                   connectionLabel->text() == QStringLiteral("Connected (WSL)");
        }));

        // Missing .bin blocks Swap without stopping the running emulator.
        CHECK(window.selectFirmware(QStringLiteral("custom-smoke-missing")));
        clickNextMessageButton(QStringLiteral("Close"));
        CHECK(QMetaObject::invokeMethod(&window, "swapFirmwareNow", Qt::DirectConnection));
        CHECK(fakeProcess->stopCount == 2 && fakeProcess->startCount == 3);
        CHECK(connectionLabel->text() == QStringLiteral("Connected (WSL)"));

        // A missing ELF offers Clear ELF. The first attempt stays blocked,
        // then the bin-only entry starts without --elf.
        CHECK(window.selectFirmware(QStringLiteral("custom-smoke-missing-elf")));
        clickNextMessageButton(QStringLiteral("Clear ELF"));
        CHECK(QMetaObject::invokeMethod(&window, "swapFirmwareNow", Qt::DirectConnection));
        CHECK(fakeProcess->stopCount == 2 && fakeProcess->startCount == 3);
        CHECK(logEdit->toPlainText().contains(
            QStringLiteral("[gui] ELF cleared: Smoke Missing ELF")));
        CHECK(QMetaObject::invokeMethod(&window, "swapFirmwareNow", Qt::DirectConnection));
        CHECK(waitUntil([&] {
            return fakeProcess->stopCount == 3 && fakeProcess->startCount == 4 &&
                   !fakeProcess->lastHasElf &&
                   connectionLabel->text() == QStringLiteral("Connected (WSL)") &&
                   widgetHasText(radioCard, QStringLiteral("Wi-Fi: SoftAP")) &&
                   widgetHasText(radioCard, QStringLiteral("SSID: myssid")) &&
                   widgetHasText(radioCard, QStringLiteral("BLE state: No ELF")) &&
                   cardSummary(radioCard) == QStringLiteral("SoftAP myssid · BLE No ELF");
        }));

        CHECK(window.selectFirmware(QStringLiteral("custom-smoke-demo")));
        CHECK(firmwareAction->text() == QStringLiteral("Firmware: Smoke Demo"));
        CHECK(QMetaObject::invokeMethod(&window, "swapFirmwareNow", Qt::DirectConnection));
        CHECK(logEdit->toPlainText().contains(
            QStringLiteral("[gui] swapping firmware: Smoke Demo")));
        CHECK(waitUntil([&] {
            return fakeProcess->stopCount == 4 && fakeProcess->startCount == 5 &&
                   fakeProcess->lastHasElf &&
                   connectionLabel->text() == QStringLiteral("Connected (WSL)") &&
                   widgetHasText(radioCard, QStringLiteral("BLE state: ELF passed")) &&
                   cardSummary(radioCard) == QStringLiteral("SoftAP myssid · BLE ELF passed");
        }));
    }

    // Firmware dialog: status, built-in protection, ELF pairing, remove, and
    // attach/stopped swap button states.
    {
        FirmwareLibrary dialogLibrary;
        dialogLibrary.load(QString());
        CHECK(dialogLibrary.entries().size() == 10);
        CHECK(dialogLibrary.selectedId() == QStringLiteral("custom-smoke-demo"));
        FirmwareDialog dialog(dialogLibrary, true, false);
        QListWidget* firmwareList =
            dialog.findChild<QListWidget*>(QStringLiteral("FirmwareList"));
        QPushButton* useButton =
            dialog.findChild<QPushButton*>(QStringLiteral("FirmwareUseButton"));
        QPushButton* swapButton =
            dialog.findChild<QPushButton*>(QStringLiteral("FirmwareSwapButton"));
        QPushButton* removeButton =
            dialog.findChild<QPushButton*>(QStringLiteral("FirmwareRemoveButton"));
        QPushButton* chooseElfButton =
            dialog.findChild<QPushButton*>(QStringLiteral("FirmwareChooseElfButton"));
        QPushButton* clearElfButton =
            dialog.findChild<QPushButton*>(QStringLiteral("FirmwareClearElfButton"));
        QLabel* pathsLabel =
            dialog.findChild<QLabel*>(QStringLiteral("FirmwarePathsLabel"));
        QLabel* statusLabel =
            dialog.findChild<QLabel*>(QStringLiteral("FirmwareStatusLabel"));
        CHECK(firmwareList != nullptr && firmwareList->count() == 10);
        CHECK(useButton && swapButton && removeButton && chooseElfButton && clearElfButton);
        CHECK(pathsLabel && statusLabel);
        if (useButton && swapButton && removeButton && chooseElfButton && clearElfButton &&
            pathsLabel && statusLabel) {
            dialog.selectEntry(QStringLiteral("custom-smoke-demo"));
            CHECK(dialog.currentEntryId() == QStringLiteral("custom-smoke-demo"));
            CHECK(useButton->isEnabled());
            CHECK(!swapButton->isHidden() && swapButton->isEnabled());
            CHECK(removeButton->isEnabled());
            CHECK(chooseElfButton->isEnabled());
            CHECK(clearElfButton->isEnabled());
            CHECK(pathsLabel->text().contains(smokeDemoBin));
            CHECK(statusLabel->text() == QStringLiteral("Status: Ready"));

            dialog.selectEntry(QStringLiteral("custom-smoke-bare"));
            CHECK(useButton->isEnabled());
            CHECK(statusLabel->text() == QStringLiteral("Status: No ELF"));
            CHECK(!clearElfButton->isEnabled());

            dialog.selectEntry(FirmwareLibrary::demoId());
            CHECK(!removeButton->isEnabled());
            CHECK(!chooseElfButton->isEnabled());
            CHECK(!clearElfButton->isEnabled());

            dialog.selectEntry(QStringLiteral("custom-smoke-missing"));
            CHECK(!useButton->isEnabled());
            CHECK(!swapButton->isEnabled());
            CHECK(statusLabel->text() == QStringLiteral("Status: Missing"));
            CHECK(!clearElfButton->isEnabled());

            dialog.selectEntry(QStringLiteral("custom-smoke-dialog-missing-elf"));
            CHECK(!useButton->isEnabled());
            CHECK(!swapButton->isEnabled());
            CHECK(statusLabel->text() == QStringLiteral("Status: Missing"));
            CHECK(clearElfButton->isEnabled());
            clearElfButton->click();
            CHECK(statusLabel->text() == QStringLiteral("Status: No ELF"));
            CHECK(useButton->isEnabled());
            CHECK(swapButton->isEnabled());

            const QString pairDir = firmwareDir.filePath(QStringLiteral("dlg-pair"));
            const QString pairBin = pairDir + QStringLiteral("/Dlg Firmware.bin");
            CHECK(makeFirmwareFile(pairBin));
            CHECK(makeFirmwareFile(pairDir + QStringLiteral("/build/Dlg Firmware.elf")));
            const QString addedId = dialog.addFirmwareFromPaths(pairBin);
            CHECK(!addedId.isEmpty());
            CHECK(dialogLibrary.find(addedId) != nullptr);
            if (const FirmwareEntry* added = dialogLibrary.find(addedId)) {
                CHECK(added->name == QStringLiteral("Dlg Firmware"));
                CHECK(!added->elfPath.isEmpty());
                CHECK(FirmwareLibrary::status(*added) == FirmwareStatus::Ready);
            }
            CHECK(dialog.currentEntryId() == addedId);
            CHECK(dialogLibrary.selectedId() == addedId);
            removeButton->click();
            CHECK(dialogLibrary.find(addedId) == nullptr);
            CHECK(dialogLibrary.selectedId().isEmpty());
            CHECK(dialogLibrary.selectedEntry() == nullptr);

            dialog.selectEntry(QStringLiteral("custom-smoke-coremark"));
            swapButton->click();
            CHECK(dialog.action() == FirmwareDialog::Action::SwapRestart);
            CHECK(dialogLibrary.selectedId() == QStringLiteral("custom-smoke-coremark"));
        }

        FirmwareDialog attachedDialog(dialogLibrary, false, true);
        QPushButton* attachedSwap =
            attachedDialog.findChild<QPushButton*>(QStringLiteral("FirmwareSwapButton"));
        QLabel* attachedNote =
            attachedDialog.findChild<QLabel*>(QStringLiteral("FirmwareSwapNote"));
        CHECK(attachedSwap != nullptr && attachedNote != nullptr);
        if (attachedSwap && attachedNote) {
            CHECK(!attachedSwap->isHidden());
            CHECK(!attachedSwap->isEnabled());
            CHECK(!attachedNote->isHidden());
        }
        FirmwareDialog stoppedDialog(dialogLibrary, false, false);
        QPushButton* stoppedSwap =
            stoppedDialog.findChild<QPushButton*>(QStringLiteral("FirmwareSwapButton"));
        CHECK(stoppedSwap != nullptr && stoppedSwap->isHidden());
        CHECK(stoppedDialog.findChild<QPushButton*>(
                  QStringLiteral("FirmwareUseButton")));

        // Restore the smoke demo selection for the rest of the test.
        CHECK(dialogLibrary.setSelectedId(QStringLiteral("custom-smoke-demo")));
        dialogLibrary.save();
    }

    // Stop: fake process stops, sockets close, and the window returns to Stopped.
    stopAction->trigger();
    CHECK(fakeProcess->stopCount == 5);
    CHECK(waitUntil([&] {
        return !fakeProcess->isActive() &&
               connectionLabel->text() == QStringLiteral("Stopped") &&
               stageLabel->text() == QStringLiteral("Stage: -") &&
               frameLabel->text() == QStringLiteral("Frame: -") &&
               widgetHasText(radioCard, QStringLiteral("Wi-Fi: -")) &&
               widgetHasText(radioCard, QStringLiteral("SSID: -")) &&
               widgetHasText(radioCard, QStringLiteral("Security: -")) &&
               widgetHasText(radioCard, QStringLiteral("BLE backend: -")) &&
               widgetHasText(radioCard, QStringLiteral("BLE state: -")) &&
               widgetHasText(audioCard, QStringLiteral("Live audio: -")) &&
               !QFileInfo::exists(fakeProcess->lastAudioWavPath) &&
               !macroResetAction->isEnabled() &&
               startAction->isEnabled() && !stopAction->isEnabled() &&
               startControl.disconnects >= 1 && startUart.disconnects >= 1;
    }));
    CHECK(waitUntil([&] { return !wires->isActive(QStringLiteral("battery")); }));
    CHECK(QMetaObject::invokeMethod(
        &window, "onControlCommandReply", Qt::DirectConnection,
        Q_ARG(QString, QStringLiteral("part battery state")),
        Q_ARG(QString, QStringLiteral(
                       "ok battery_mv=3600 adc_mv=1800 ocv_mv=3600 load_ma=0 drop_mv=0"))));
    CHECK(!wires->isActive(QStringLiteral("battery")));
    for (CollapsibleCard* card : cards) {
        CHECK(cardSummary(card) == QStringLiteral("Press Start"));
    }

    // Missing firmware blocks Start and keeps the window stopped.
    CHECK(window.selectFirmware(QStringLiteral("custom-smoke-missing")));
    clickNextMessageButton(QStringLiteral("Close"));
    startAction->trigger();
    CHECK(fakeProcess->startCount == 5);
    CHECK(connectionLabel->text() == QStringLiteral("Stopped"));
    CHECK(startAction->isEnabled());
    CHECK(window.selectFirmware(QStringLiteral("custom-smoke-demo")));

    // A late Attach size result after Stop must not change the card.
    fakeProcess->holdCardProbes = true;
    fakeProcess->cardProbeBytes = 9LL * 1024 * 1024;
    window.attachToHost(QStringLiteral("127.0.0.1"), attachUart.port(), attachControl.port());
    CHECK(fakeProcess->cardProbeCount == 1);
    CHECK(fakeProcess->pendingCardProbes.size() == 1);
    CHECK(waitUntil([&] {
        return connectionLabel->text() == QStringLiteral("Connected (attached)") &&
               attachControl.connections >= 1 && attachUart.connections >= 1;
    }));
    stopAction->trigger();
    CHECK(waitUntil([&] {
        return connectionLabel->text() == QStringLiteral("Stopped") &&
               cardSummary(sdCard) == QStringLiteral("Press Start") &&
               attachControl.disconnects >= 1 && attachUart.disconnects >= 1;
    }));
    if (!fakeProcess->pendingCardProbes.isEmpty()) {
        const std::function<void(qint64)> late = fakeProcess->pendingCardProbes.takeFirst();
        if (late) {
            late(9LL * 1024 * 1024);
        }
    }
    CHECK(cardSummary(sdCard) == QStringLiteral("Press Start"));
    CHECK(widgetHasText(sdCard, QStringLiteral("Card image: card.img (size unknown)")));
    // A late result from an older Attach must not change a newer Attach.
    fakeProcess->holdCardProbes = true;
    fakeProcess->cardProbeBytes = 8LL * 1024 * 1024;
    window.attachToHost(QStringLiteral("127.0.0.1"), attachUart.port(), attachControl.port());
    CHECK(fakeProcess->cardProbeCount == 2);
    CHECK(fakeProcess->pendingCardProbes.size() == 1);
    const std::function<void(qint64)> olderLate =
        fakeProcess->pendingCardProbes.takeFirst();
    CHECK(olderLate != nullptr);
    CHECK(waitUntil([&] {
        return connectionLabel->text() == QStringLiteral("Connected (attached)") &&
               attachControl.connections >= 1 && attachUart.connections >= 1;
    }));
    fakeProcess->holdCardProbes = false;
    fakeProcess->cardProbeBytes = 6LL * 1024 * 1024;

    // Attach reads the run-folder card.img size, even when Setup has no card
    // image and the card size is unknown before Attach.
    CHECK(widgetHasText(sdCard, QStringLiteral("Card image: card.img (size unknown)")));
    window.attachToHost(QStringLiteral("127.0.0.1"), attachUart.port(), attachControl.port());
    CHECK(fakeProcess->startCount == 5);
    CHECK(fakeProcess->cardProbeCount == 3);
    CHECK(fakeProcess->lastCardProbeDistro == QStringLiteral("SmokeDistro"));
    CHECK(fakeProcess->lastCardProbeFolder == QStringLiteral("/smoke/run"));
    CHECK(waitUntil([&] {
        return attachControl.connections >= 1 && attachUart.connections >= 1 &&
               attachControl.hasCommand(QStringLiteral("part display input redraw")) &&
               attachControl.hasCommand(QStringLiteral("part display render")) &&
               attachControl.hasCommand(QStringLiteral("part battery state")) &&
               attachControl.hasCommand(QStringLiteral("part battery input set:usb-power=1")) &&
               attachControl.hasCommand(QStringLiteral("part battery input set:voltage=3.70")) &&
               attachControl.hasCommand(QStringLiteral("part battery input set:resistance-mohm=150")) &&
               attachControl.hasCommand(QStringLiteral("part battery input set:load-ma=0")) &&
               attachControl.hasCommand(QStringLiteral("part led state")) &&
               attachControl.hasCommand(QStringLiteral("part codec state")) &&
               stageLabel->text() == QStringLiteral("Stage: ready") &&
               connectionLabel->text() == QStringLiteral("Connected (attached)") &&
               cardSummary(sdCard) == QStringLiteral("Inserted · card.img · 6.0 MiB") &&
               widgetHasText(sdCard, QStringLiteral("Card image: card.img (6.0 MiB)"));
    }));
    if (olderLate) {
        olderLate(8LL * 1024 * 1024);
    }
    CHECK(cardSummary(sdCard) == QStringLiteral("Inserted · card.img · 6.0 MiB"));
    CHECK(widgetHasText(sdCard, QStringLiteral("Card image: card.img (6.0 MiB)")));
    CHECK(waitUntil([&] { return wires->isActive(QStringLiteral("battery")); }));
    CHECK(powerBox && powerBox->currentIndex() == 0);
    CHECK(modelBox && modelBox->currentIndex() == 0);
    CHECK(resistanceBox && resistanceBox->value() == 150);
    if (modelBox && batterySlider && resistanceBox) {
        const int voltageCount =
            attachControl.commandCount(QStringLiteral("part battery input set:voltage=3.00"));
        const int resistanceCount =
            attachControl.commandCount(QStringLiteral("part battery input set:resistance-mohm=150"));
        modelBox->setCurrentIndex(2);
        CHECK(waitUntil([&] {
            return attachControl.commandCount(
                       QStringLiteral("part battery input set:voltage=3.00")) == voltageCount + 1 &&
                   attachControl.commandCount(
                       QStringLiteral("part battery input set:resistance-mohm=150")) ==
                       resistanceCount &&
                   modelBox->currentIndex() == 2 &&
                   batterySlider->value() == 3000;
        }));
        if (powerBox) {
            const int batteryPowerCount = attachControl.commandCount(
                QStringLiteral("part battery input set:usb-power=0"));
            powerBox->setCurrentIndex(1);
            CHECK(waitUntil([&] {
                return attachControl.commandCount(
                           QStringLiteral("part battery input set:usb-power=0")) ==
                       batteryPowerCount + 1;
            }));
        }
        if (batteryLoadSlider) {
            const int loadCount = attachControl.commandCount(
                QStringLiteral("part battery input set:load-ma=40"));
            batteryLoadSlider->setValue(40);
            CHECK(waitUntil([&] {
                return attachControl.commandCount(
                           QStringLiteral("part battery input set:load-ma=40")) ==
                       loadCount + 1;
            }));
        }
        // Control reconnect keeps the selected model, Power setting, and load,
        // and resends their values.
        const int reconnectPowerCount = attachControl.commandCount(
            QStringLiteral("part battery input set:usb-power=0"));
        const int reconnectLoadCount = attachControl.commandCount(
            QStringLiteral("part battery input set:load-ma=40"));
        CHECK(QMetaObject::invokeMethod(&window, "onControlConnected", Qt::DirectConnection,
                                        Q_ARG(bool, false)));
        CHECK(QMetaObject::invokeMethod(&window, "onControlConnected", Qt::DirectConnection,
                                        Q_ARG(bool, true)));
        CHECK(waitUntil([&] {
            return attachControl.commandCount(
                       QStringLiteral("part battery input set:voltage=3.00")) == voltageCount + 2 &&
                   attachControl.commandCount(
                       QStringLiteral("part battery input set:resistance-mohm=150")) ==
                       resistanceCount + 1 &&
                   attachControl.commandCount(
                       QStringLiteral("part battery input set:usb-power=0")) ==
                       reconnectPowerCount + 1 &&
                   attachControl.commandCount(
                       QStringLiteral("part battery input set:load-ma=40")) ==
                       reconnectLoadCount + 1 &&
                   modelBox->currentIndex() == 2 &&
                   batterySlider->value() == 3000 &&
                   powerBox && powerBox->currentIndex() == 1 &&
                   batteryLoadSlider && batteryLoadSlider->value() == 40 &&
                   wires->isActive(QStringLiteral("battery"));
        }));
    }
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
    CHECK(fakeProcess->stopCount == 5);
    CHECK(waitUntil([&] {
        return connectionLabel->text() == QStringLiteral("Stopped") &&
               startAction->isEnabled() && !stopAction->isEnabled() &&
               attachControl.disconnects >= 1 && attachUart.disconnects >= 1;
    }));
    CHECK(waitUntil([&] { return !wires->isActive(QStringLiteral("battery")); }));

    // Late replies after Stop do not change Battery, LED, codec, or display state.
    CHECK(cardSummary(batteryCard) == QStringLiteral("Press Start"));
    CHECK(cardSummary(ledCard) == QStringLiteral("Press Start"));
    CHECK(cardSummary(audioCard) == QStringLiteral("Press Start"));
    CHECK(cardSummary(displayCard) == QStringLiteral("Press Start"));
    CHECK(QMetaObject::invokeMethod(
        &window, "onControlCommandReply", Qt::DirectConnection,
        Q_ARG(QString, QStringLiteral("part battery state")),
        Q_ARG(QString, QStringLiteral(
                       "ok battery_mv=3550 adc_mv=1775 ocv_mv=3550 load_ma=0 drop_mv=0 "
                       "usb_power=true resistance_mohm=150"))));
    CHECK(QMetaObject::invokeMethod(
        &window, "onControlCommandReply", Qt::DirectConnection,
        Q_ARG(QString, QStringLiteral("part led state")),
        Q_ARG(QString, QStringLiteral("ok frames=7 pixels=3 0=#ff0000"))));
    CHECK(QMetaObject::invokeMethod(
        &window, "onControlCommandReply", Qt::DirectConnection,
        Q_ARG(QString, QStringLiteral("part codec state")),
        Q_ARG(QString, QStringLiteral(
                       "ok playing=true level-dbfs=-12 volume-db=-3 muted=false "
                       "amplifier=true play-hz=16000 record-hz=16000 mic-enabled=true "
                       "mic-muted=false tone-hz=440"))));
    CHECK(cardSummary(batteryCard) == QStringLiteral("Press Start"));
    CHECK(cardSummary(ledCard) == QStringLiteral("Press Start"));
    CHECK(cardSummary(audioCard) == QStringLiteral("Press Start"));
    CHECK(!wires->isActive(QStringLiteral("battery")));
    CHECK(widgetHasText(ledCard, QStringLiteral("Press Start to run the firmware.")));
    CHECK(widgetHasText(audioCard, QStringLiteral("Press Start to run the firmware.")));
    CHECK(frameLabel->text() == QStringLiteral("Frame: -"));
    CHECK(QMetaObject::invokeMethod(
        &window, "onFrameTiming", Qt::DirectConnection,
        Q_ARG(double, 99.0), Q_ARG(double, 1.0), Q_ARG(int, 0), Q_ARG(int, 320)));
    CHECK(cardSummary(displayCard) == QStringLiteral("Press Start"));
    CHECK(frameLabel->text() == QStringLiteral("Frame: -"));
    FrameUpdate lateFrame;
    lateFrame.width = 2;
    lateFrame.height = 2;
    lateFrame.firstRow = 0;
    lateFrame.rowCount = 2;
    lateFrame.rgba = QByteArray(2 * 2 * 4, '\0');
    CHECK(canvas != nullptr);
    CHECK(QMetaObject::invokeMethod(
        &window, "onFrameUpdate", Qt::DirectConnection,
        Q_ARG(FrameUpdate, lateFrame)));
    CHECK(canvas && !canvas->hasFrame());

    // Geometry save: close the shown window and check that the geometry is
    // written and restored. The layout itself is fixed.
    window.resize(1000, 800);
    showHidden(&window);
    QCoreApplication::processEvents();
    window.close();
    {
        QSettings saved;
        CHECK(!saved.value(QStringLiteral("window/geometry")).toByteArray().isEmpty());
        CHECK(!saved.contains(QStringLiteral("window/dockState")));
    }
    {
        FakeEmuProcess* restoredProcess = new FakeEmuProcess();
        MainWindow restored(restoredProcess);
        CHECK(restored.size() == QSize(1000, 800));
        QWidget* restoredAudio = restored.findChild<QWidget*>(QStringLiteral("AudioDock"));
        CHECK(restoredAudio != nullptr);
        CHECK(restored.findChildren<QDockWidget*>().isEmpty());
        WireOverlay* restoredWires =
            restored.findChild<WireOverlay*>(QStringLiteral("WireOverlay"));
        CHECK(restoredWires != nullptr && restoredWires->wireCount() == 7);
        closeHidden(&restored);
    }

    // Invalid saved data must leave the default window size and fixed layout.
    {
        QSettings store;
        store.setValue(QStringLiteral("window/geometry"), QByteArrayLiteral("invalid"));
        store.sync();
    }
    {
        FakeEmuProcess* fallbackProcess = new FakeEmuProcess();
        MainWindow fallback(fallbackProcess);
        CHECK(fallback.size() == QSize(1120, 860));
        QWidget* audio = fallback.findChild<QWidget*>(QStringLiteral("AudioDock"));
        QWidget* battery = fallback.findChild<QWidget*>(QStringLiteral("BatteryDock"));
        QWidget* radio = fallback.findChild<QWidget*>(QStringLiteral("RadioDock"));
        QWidget* sd = fallback.findChild<QWidget*>(QStringLiteral("SdCardDock"));
        QWidget* display = fallback.findChild<QWidget*>(QStringLiteral("DisplayCard"));
        CHECK(audio != nullptr && !audio->isHidden());
        CHECK(battery != nullptr && !battery->isHidden());
        CHECK(radio != nullptr && !radio->isHidden());
        CHECK(sd != nullptr && !sd->isHidden());
        CHECK(display != nullptr && !display->isHidden());
        CHECK(fallback.findChildren<QDockWidget*>().isEmpty());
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
            CHECK(waitUntil([&] {
                if (closeProcess->isActive() || closingWindow.isVisible()) {
                    return false;
                }
                QSettings saved;
                saved.sync();
                return saved.contains(QStringLiteral("window/geometry"));
            }));
        }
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
