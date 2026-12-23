#include "EmuProcess.hpp"

#include <QCoreApplication>
#include <QProcess>
#include <QStringList>

EmuProcess::EmuProcess(QObject* parent) : QObject(parent) {
    m_process.setProcessChannelMode(QProcess::MergedChannels);
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &EmuProcess::onReadyRead);
    connect(&m_process, &QProcess::finished, this, &EmuProcess::onFinished);
    connect(&m_process, &QProcess::errorOccurred, this, &EmuProcess::onErrorOccurred);
    connect(&m_process, &QProcess::started, this, [this] {
        m_running = true;
        emit runningChanged(true);
    });
}

EmuProcess::~EmuProcess() {
    stop();
}

bool EmuProcess::isRunning() const {
    return m_process.state() != QProcess::NotRunning;
}

void EmuProcess::start(const QString& distro, const QString& runFolder, quint16 uartPort,
                       quint16 controlPort) {
    if (m_process.state() != QProcess::NotRunning) {
        return;
    }
    m_distro = distro;
    m_tag = QStringLiteral("es3c28p-gui-%1").arg(QCoreApplication::applicationPid());
    m_outputBuffer.clear();
    const QString script = QStringLiteral(
                               "cd '%1' && exec -a %2 esp-emu --chip esp32s3 "
                               "--firmware lcdwiki_es3c28p_demo.bin --psram-size 8M "
                               "--cosim-board board.json --uart-tcp 127.0.0.1:%3 "
                               "--control-tcp 127.0.0.1:%4")
                               .arg(runFolder)
                               .arg(m_tag)
                               .arg(uartPort)
                               .arg(controlPort);
    m_process.start(QStringLiteral("wsl.exe"),
                    QStringList{QStringLiteral("-d"), m_distro, QStringLiteral("--"),
                                QStringLiteral("bash"), QStringLiteral("-lc"), script});
}

void EmuProcess::stop() {
    if (m_process.state() == QProcess::NotRunning) {
        if (m_running) {
            m_running = false;
            emit runningChanged(false);
        }
        return;
    }

    // Retry for a short time: Stop can be clicked while WSL is still starting
    // the emulator, before its process name is visible to pkill.
    const QString script = QStringLiteral(
        "for i in {1..40}; do pkill -TERM -f '^%1' >/dev/null 2>&1 && exit 0; "
        "sleep 0.05; done; exit 0")
                               .arg(m_tag);
    QProcess::execute(QStringLiteral("wsl.exe"),
                      QStringList{QStringLiteral("-d"), m_distro, QStringLiteral("--"),
                                  QStringLiteral("bash"), QStringLiteral("-lc"), script});
    if (m_process.state() != QProcess::NotRunning) {
        m_process.waitForFinished(1500);
    }
    if (m_process.state() != QProcess::NotRunning) {
        m_process.kill();
        m_process.waitForFinished(1000);
    }
    if (m_running) {
        m_running = false;
        emit runningChanged(false);
    }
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
}

void EmuProcess::onErrorOccurred(QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) {
        emit outputLine(QStringLiteral("emulator failed to start: %1").arg(m_process.errorString()));
        m_running = false;
        emit runningChanged(false);
    }
}
