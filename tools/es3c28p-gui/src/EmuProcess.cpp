#include "EmuProcess.hpp"

#include "EmuProcessCommand.hpp"
#include "RunFiles.hpp"

#include <QCoreApplication>
#include <QProcess>
#include <QSharedPointer>
#include <QStringList>
#include <QTimer>

EmuProcess::EmuProcess(QObject* parent) : QObject(parent) {
    m_process.setProcessChannelMode(QProcess::MergedChannels);
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &EmuProcess::onReadyRead);
    connect(&m_process, &QProcess::finished, this, &EmuProcess::onFinished);
    connect(&m_process, &QProcess::errorOccurred, this, &EmuProcess::onErrorOccurred);
    connect(&m_process, &QProcess::started, this, [this] {
        if (m_stopping) {
            return;
        }
        m_running = true;
        emit runningChanged(true);
    });

    m_graceTimer.setSingleShot(true);
    connect(&m_graceTimer, &QTimer::timeout, this, &EmuProcess::onGraceTimeout);
    m_stopWatchdog.setSingleShot(true);
    connect(&m_stopWatchdog, &QTimer::timeout, this, &EmuProcess::onStopWatchdog);
}

EmuProcess::~EmuProcess() {
    m_graceTimer.stop();
    m_stopWatchdog.stop();
    if (m_stopProcess) {
        m_stopProcess->disconnect(this);
        if (m_stopProcess->state() != QProcess::NotRunning) {
            m_stopProcess->kill();
            m_stopProcess->waitForFinished(500);
        }
        delete m_stopProcess;
        m_stopProcess = nullptr;
    }
    if (m_process.state() != QProcess::NotRunning) {
        // Fallback only for exit paths that skip MainWindow::closeEvent().
        QProcess::execute(QStringLiteral("wsl.exe"),
                          EmuProcessCommand::wslArguments(m_distro,
                                                          EmuProcessCommand::stopScript(m_tag)));
        if (m_process.state() != QProcess::NotRunning) {
            m_process.kill();
            m_process.waitForFinished(1000);
        }
    }
}

bool EmuProcess::isRunning() const {
    return m_process.state() != QProcess::NotRunning;
}

bool EmuProcess::isStopping() const {
    return m_stopping;
}

bool EmuProcess::isActive() const {
    return m_process.state() != QProcess::NotRunning || m_stopping;
}

bool EmuProcess::needsRunFolderCheck() const {
    return true;
}

void EmuProcess::probeRunFolderCardSize(const QString& distro, const QString& runFolder,
                                        QObject* receiver,
                                        const std::function<void(qint64)>& callback) {
    const QString cleanDistro = distro.trimmed();
    const QString cleanFolder = runFolder.trimmed();
    if (cleanDistro.isEmpty() || cleanFolder.isEmpty()) {
        return;
    }
    QProcess* probe = new QProcess(receiver ? receiver : this);
    QSharedPointer<bool> done = QSharedPointer<bool>::create(false);
    const auto finish = [probe, callback, done](qint64 bytes) {
        if (*done) {
            return;
        }
        *done = true;
        probe->deleteLater();
        if (callback) {
            callback(bytes);
        }
    };
    connect(probe, &QProcess::finished, probe,
            [probe, finish](int exitCode, QProcess::ExitStatus status) {
                const QString output = decodeWslOutput(probe->readAllStandardOutput());
                finish(status == QProcess::NormalExit && exitCode == 0
                           ? parseRunFolderCardBytes(output)
                           : 0);
            });
    connect(probe, &QProcess::errorOccurred, probe,
            [finish](QProcess::ProcessError error) {
                if (error == QProcess::FailedToStart) {
                    finish(0);
                }
            });
    // Match the Start run-folder check timeout.
    QTimer::singleShot(30000, probe, [probe, finish] {
        if (probe->state() != QProcess::NotRunning) {
            probe->kill();
        }
        finish(0);
    });
    probe->start(QStringLiteral("wsl.exe"),
                 EmuProcessCommand::wslArguments(cleanDistro,
                                                 runFolderCardSizeScript(cleanFolder)));
}

void EmuProcess::start(const QString& distro, const QString& runFolder, quint16 uartPort,
                       quint16 controlPort, const QString& audioWavPath,
                       const QString& bleHciBackend, bool hasElf) {
    if (m_process.state() != QProcess::NotRunning || m_stopping) {
        return;
    }
    m_distro = distro;
    m_tag = EmuProcessCommand::tagForPid(QCoreApplication::applicationPid());
    m_outputBuffer.clear();
    m_stopHelperDone = false;
    const QString script = EmuProcessCommand::startScript(
        m_tag, runFolder, uartPort, controlPort, audioWavPath, bleHciBackend, hasElf);
    m_process.start(QStringLiteral("wsl.exe"), EmuProcessCommand::wslArguments(m_distro, script));
}

void EmuProcess::stop() {
    if (m_stopping) {
        return;
    }
    if (m_process.state() == QProcess::NotRunning) {
        if (m_running) {
            m_running = false;
            emit runningChanged(false);
        }
        return;
    }

    m_stopping = true;
    m_stopHelperDone = false;
    emit stoppingChanged(true);
    startStopHelper();
    m_stopWatchdog.start(8000);
}

void EmuProcess::startStopHelper() {
    QProcess* helper = new QProcess(this);
    m_stopProcess = helper;
    helper->setProcessChannelMode(QProcess::MergedChannels);
    connect(helper, &QProcess::finished, this,
            [this, helper](int exitCode, QProcess::ExitStatus status) {
                if (helper != m_stopProcess) {
                    return;
                }
                m_stopProcess = nullptr;
                helper->deleteLater();
                onStopHelperDone(exitCode, status, false);
            });
    connect(helper, &QProcess::errorOccurred, this,
            [this, helper](QProcess::ProcessError error) {
                if (helper != m_stopProcess || error != QProcess::FailedToStart) {
                    return;
                }
                const QString message = helper->errorString();
                m_stopProcess = nullptr;
                helper->deleteLater();
                emit outputLine(QStringLiteral("stop helper failed to start: %1").arg(message));
                onStopHelperDone(-1, QProcess::CrashExit, true);
            });
    connect(helper, &QProcess::readyReadStandardOutput, this, [this, helper] {
        if (helper != m_stopProcess) {
            return;
        }
        const QString text = QString::fromUtf8(helper->readAllStandardOutput()).trimmed();
        if (!text.isEmpty()) {
            emit outputLine(QStringLiteral("[stop] ") + text);
        }
    });
    helper->start(QStringLiteral("wsl.exe"),
                  EmuProcessCommand::wslArguments(m_distro, EmuProcessCommand::stopScript(m_tag)));
}

void EmuProcess::onStopHelperDone(int exitCode, QProcess::ExitStatus status,
                                  bool failedToStart) {
    if (!m_stopping || m_stopHelperDone) {
        return;
    }
    m_stopHelperDone = true;
    m_stopWatchdog.stop();
    if (!failedToStart && (status != QProcess::NormalExit || exitCode != 0)) {
        emit outputLine(QStringLiteral("stop helper exited (code %1, %2)")
                            .arg(exitCode)
                            .arg(status == QProcess::NormalExit ? QStringLiteral("normal")
                                                                : QStringLiteral("crashed")));
    }
    if (m_process.state() == QProcess::NotRunning) {
        finishStop();
    } else {
        // pkill has run; give the WSL start process a moment to finish.
        m_graceTimer.start(300);
    }
}

void EmuProcess::onGraceTimeout() {
    if (!m_stopping || m_process.state() == QProcess::NotRunning) {
        return;
    }
    emit outputLine(QStringLiteral("emulator did not exit after stop; killing it"));
    m_process.kill();
}

void EmuProcess::onStopWatchdog() {
    if (!m_stopping) {
        return;
    }
    emit outputLine(QStringLiteral("stop helper timed out; stopping emulator"));
    if (m_stopProcess) {
        QProcess* helper = m_stopProcess;
        m_stopProcess = nullptr;
        helper->disconnect(this);
        if (helper->state() != QProcess::NotRunning) {
            helper->kill();
        }
        helper->deleteLater();
    }
    m_stopHelperDone = true;
    if (m_process.state() != QProcess::NotRunning) {
        m_process.kill();
    } else {
        finishStop();
    }
}

void EmuProcess::finishStop() {
    if (!m_stopping) {
        return;
    }
    m_graceTimer.stop();
    m_stopWatchdog.stop();
    if (m_stopProcess) {
        QProcess* helper = m_stopProcess;
        m_stopProcess = nullptr;
        helper->disconnect(this);
        if (helper->state() != QProcess::NotRunning) {
            helper->kill();
        }
        helper->deleteLater();
    }
    m_stopHelperDone = false;
    m_stopping = false;
    emit stoppingChanged(false);
}

void EmuProcess::onReadyRead() {
    m_outputBuffer.append(m_process.readAllStandardOutput());
    for (;;) {
        const qsizetype pos = m_outputBuffer.indexOf('\n');
        if (pos < 0) {
            break;
        }
        QByteArray line = m_outputBuffer.left(pos);
        m_outputBuffer.remove(0, pos + 1);
        while (line.endsWith('\r')) {
            line.chop(1);
        }
        if (!line.isEmpty()) {
            emit outputLine(QString::fromUtf8(line));
        }
    }
    if (m_outputBuffer.size() > (1 << 16)) {
        m_outputBuffer.clear();
    }
}

void EmuProcess::onFinished(int exitCode, QProcess::ExitStatus status) {
    onReadyRead();
    if (!m_outputBuffer.isEmpty()) {
        const QString rest = QString::fromUtf8(m_outputBuffer).trimmed();
        m_outputBuffer.clear();
        if (!rest.isEmpty()) {
            emit outputLine(rest);
        }
    }
    const bool wasRunning = m_running;
    m_running = false;
    emit outputLine(QStringLiteral("emulator exited (code %1, %2)")
                        .arg(exitCode)
                        .arg(status == QProcess::NormalExit ? QStringLiteral("normal")
                                                            : QStringLiteral("crashed")));
    if (wasRunning) {
        emit runningChanged(false);
    }
    if (m_stopping && m_stopHelperDone) {
        finishStop();
    }
}

void EmuProcess::onErrorOccurred(QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) {
        emit outputLine(QStringLiteral("emulator failed to start: %1").arg(m_process.errorString()));
        m_running = false;
        emit runningChanged(false);
        if (m_stopping) {
            m_stopHelperDone = true;
            finishStop();
        }
    }
}
