#include "EmuControlClient.hpp"

#include <QTcpSocket>
#include <QTimer>

namespace {
constexpr int kRetryMs = 150;
constexpr int kReconnectMs = 250;
constexpr int kIdlePollMs = 25;
constexpr int kFastPollMs = 5;
constexpr int kFastPolls = 40;
constexpr int kErrorPollMs = 50;
constexpr int kPingPeriodMs = 1000;
constexpr int kPingRetryMs = 5;
constexpr int kPingMaxRetries = 5;
}

EmuControlClient::EmuControlClient(QObject* parent) : QObject(parent) {}

EmuControlClient::~EmuControlClient() = default;

void EmuControlClient::ensureSocket() {
    if (m_socket) {
        return;
    }

    m_socket = new QTcpSocket(this);
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    connect(m_socket, &QTcpSocket::connected, this, &EmuControlClient::onConnected);
    connect(m_socket, &QTcpSocket::disconnected, this, &EmuControlClient::onDisconnected);
    connect(m_socket, &QTcpSocket::readyRead, this, &EmuControlClient::onReadyRead);
    connect(m_socket, &QTcpSocket::errorOccurred, this, &EmuControlClient::onErrorOccurred);

    m_retryTimer = new QTimer(this);
    m_retryTimer->setSingleShot(true);
    connect(m_retryTimer, &QTimer::timeout, this, &EmuControlClient::tryConnectNow);

    m_renderTimer = new QTimer(this);
    m_renderTimer->setSingleShot(true);
    connect(m_renderTimer, &QTimer::timeout, this, &EmuControlClient::requestRender);

    m_pingTimer = new QTimer(this);
    m_pingTimer->setSingleShot(true);
    connect(m_pingTimer, &QTimer::timeout, this, &EmuControlClient::sendPing);
}

void EmuControlClient::closeSession() {
    if (m_retryTimer) {
        m_retryTimer->stop();
    }
    if (m_renderTimer) {
        m_renderTimer->stop();
    }
    if (m_pingTimer) {
        m_pingTimer->stop();
    }
    const bool wasConnected = m_connected;
    m_connected = false;
    m_renderQueued = false;
    m_fastPollsRemaining = 0;
    m_pingRetries = 0;
    m_pending.clear();
    m_readBuffer.clear();
    if (m_socket && m_socket->state() != QAbstractSocket::UnconnectedState) {
        m_socket->abort();
    }
    if (wasConnected) {
        emit connectedChanged(false);
    }
}

void EmuControlClient::connectToHost(const QString& host, quint16 port) {
    ensureSocket();
    m_wantConnected = false;
    closeSession();
    m_host = host;
    m_port = port;
    m_wantConnected = true;
    tryConnectNow();
}

void EmuControlClient::disconnectFromHost() {
    m_wantConnected = false;
    closeSession();
}

void EmuControlClient::tryConnectNow() {
    if (!m_wantConnected || m_connected || !m_socket) {
        return;
    }
    if (m_socket->state() != QAbstractSocket::UnconnectedState) {
        return;
    }
    m_socket->connectToHost(m_host, m_port);
}

void EmuControlClient::onConnected() {
    m_connected = true;
    m_pending.clear();
    m_readBuffer.clear();
    m_renderQueued = false;
    m_pingRetries = 0;
    m_fastPollsRemaining = 0;
    if (m_retryTimer) {
        m_retryTimer->stop();
    }
    if (m_socket) {
        m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    }
    emit connectedChanged(true);
    requestRender();
    sendPing();
}

void EmuControlClient::onDisconnected() {
    closeSession();
    if (m_wantConnected && m_retryTimer) {
        emit statusText(tr("Control connection lost, retrying..."));
        m_retryTimer->start(kReconnectMs);
    }
}

void EmuControlClient::onErrorOccurred(QAbstractSocket::SocketError error) {
    if (!m_connected) {
        if (m_wantConnected && m_retryTimer && !m_retryTimer->isActive()) {
            if (error != QAbstractSocket::RemoteHostClosedError) {
                m_retryTimer->start(kRetryMs);
            }
        }
        return;
    }
    emit errorText(m_socket ? m_socket->errorString() : tr("Control socket error"));
}

void EmuControlClient::onReadyRead() {
    if (!m_socket) {
        return;
    }
    m_readBuffer.append(m_socket->readAll());
    for (;;) {
        const qsizetype pos = m_readBuffer.indexOf('\n');
        if (pos < 0) {
            break;
        }
        QByteArray line = m_readBuffer.left(pos);
        m_readBuffer.remove(0, pos + 1);
        while (line.endsWith('\r')) {
            line.chop(1);
        }
        handleLine(line);
    }
}

void EmuControlClient::sendCommand(const QString& command) {
    if (!m_connected || command.isEmpty()) {
        return;
    }
    QString clean = command;
    clean.replace('\n', ' ');
    clean.replace('\r', ' ');
    writeCommand(Pending::Kind::Other, clean, clean);
    if (clean.startsWith(QStringLiteral("part touch input"))) {
        m_fastPollsRemaining = kFastPolls;
        if (m_renderTimer) {
            m_renderTimer->stop();
        }
        requestRender();
    }
}

void EmuControlClient::sendPing() {
    if (!m_connected) {
        return;
    }
    if (!m_pending.isEmpty() && m_pingRetries < kPingMaxRetries) {
        ++m_pingRetries;
        if (m_pingTimer) {
            m_pingTimer->start(kPingRetryMs);
        }
        return;
    }
    m_pingRetries = 0;
    writeCommand(Pending::Kind::Ping, QStringLiteral("ping"), QStringLiteral("ping"));
}

void EmuControlClient::requestRender() {
    if (!m_connected || m_renderQueued) {
        return;
    }
    m_renderQueued = true;
    writeCommand(Pending::Kind::Render, QStringLiteral("render"),
                 QStringLiteral("part display render"));
}

void EmuControlClient::scheduleNextRender(int delayMs) {
    if (!m_connected || !m_renderTimer) {
        return;
    }
    m_renderTimer->start(delayMs);
}

void EmuControlClient::writeCommand(Pending::Kind kind, const QString& label, const QString& line) {
    if (!m_socket || !m_connected) {
        return;
    }
    Pending pending;
    pending.kind = kind;
    pending.label = label;
    pending.timer.start();
    m_pending.enqueue(pending);
    m_socket->write(line.toUtf8());
    m_socket->write("\n");
    m_socket->flush();
}

void EmuControlClient::handleLine(const QByteArray& line) {
    if (m_pending.isEmpty()) {
        emit errorText(tr("Unexpected control reply: %1").arg(QString::fromUtf8(line.left(120))));
        return;
    }
    const Pending pending = m_pending.dequeue();
    const double elapsedMs = double(pending.timer.nsecsElapsed()) / 1.0e6;

    if (pending.kind == Pending::Kind::Render) {
        m_renderQueued = false;
        if (line == "ok") {
            if (m_fastPollsRemaining > 0) {
                --m_fastPollsRemaining;
                scheduleNextRender(kFastPollMs);
            } else {
                scheduleNextRender(kIdlePollMs);
            }
            return;
        }
        if (line.startsWith("ok ")) {
            const QByteArray raw = QByteArray::fromHex(line.mid(3).trimmed());
            if (raw.size() < 8) {
                emit errorText(tr("Short display render reply (%1 bytes)").arg(raw.size()));
                scheduleNextRender(kErrorPollMs);
                return;
            }
            const auto u16 = [&raw](int offset) {
                return int(quint16(uchar(raw[offset]))) |
                       (int(quint16(uchar(raw[offset + 1]))) << 8);
            };
            FrameUpdate update;
            update.firstRow = u16(0);
            update.rowCount = u16(2);
            update.width = u16(4);
            update.height = u16(6);
            const qsizetype rowBytes = qsizetype(update.width) * 4;
            const qsizetype needed = 8 + rowBytes * update.rowCount;
            const bool valid = update.width > 0 && update.height > 0 &&
                               update.rowCount > 0 && update.firstRow >= 0 &&
                               update.firstRow + update.rowCount <= update.height &&
                               raw.size() >= needed;
            if (!valid) {
                emit errorText(tr("Bad display render header: %1x%2 first=%3 rows=%4 bytes=%5")
                                   .arg(update.width)
                                   .arg(update.height)
                                   .arg(update.firstRow)
                                   .arg(update.rowCount)
                                   .arg(raw.size()));
                scheduleNextRender(kErrorPollMs);
                return;
            }
            update.rgba = raw.mid(8, rowBytes * update.rowCount);
            m_fastPollsRemaining = kFastPolls;
            emit frameTiming(elapsedMs, update.firstRow, update.rowCount);
            emit frameUpdate(update);
            scheduleNextRender(0);
            return;
        }
        emit errorText(tr("Display render failed: %1").arg(QString::fromUtf8(line.left(120))));
        scheduleNextRender(kErrorPollMs);
        return;
    }

    if (pending.kind == Pending::Kind::Ping) {
        if (line == "ok") {
            emit pingMeasured(elapsedMs);
        } else {
            emit errorText(tr("Ping failed: %1").arg(QString::fromUtf8(line.left(120))));
        }
        m_pingRetries = 0;
        if (m_pingTimer) {
            m_pingTimer->start(kPingPeriodMs);
        }
        return;
    }

    if (line.startsWith("err")) {
        emit errorText(tr("Control command failed (%1): %2")
                           .arg(pending.label, QString::fromUtf8(line.left(160))));
    }
}
