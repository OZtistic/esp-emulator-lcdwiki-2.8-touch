#include "EmuControlClient.hpp"

#include <QTcpSocket>
#include <QTimer>

namespace {
constexpr int kRetryMs = 150;
constexpr int kReconnectMs = 250;
constexpr int kErrorPollMs = 50;
constexpr int kPingPeriodMs = 1000;
constexpr int kReplyTimeoutMs = 3000;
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
    connect(m_pingTimer, &QTimer::timeout, this, &EmuControlClient::onPingTimer);

    m_replyTimer = new QTimer(this);
    m_replyTimer->setSingleShot(true);
    connect(m_replyTimer, &QTimer::timeout, this, &EmuControlClient::onReplyTimeout);
}

void EmuControlClient::resetSessionState() {
    m_renderQueued = false;
    m_pingDue = false;
    m_deferredRenderDelayMs = -1;
    m_poll.reset();
    m_pending.clear();
    m_readBuffer.clear();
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
    if (m_replyTimer) {
        m_replyTimer->stop();
    }
    const bool wasConnected = m_connected;
    m_connected = false;
    resetSessionState();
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
    resetSessionState();
    if (m_retryTimer) {
        m_retryTimer->stop();
    }
    emit connectedChanged(true);
    // Ask the display part for all rows, so a fresh or re-attached window
    // does not stay black.
    writeCommand(Pending::Kind::Other, QStringLiteral("redraw"),
                 QStringLiteral("part display input redraw"));
    requestRender();
    // The first ping waits for the first render reply because the render
    // request is still pending here.
    m_pingDue = true;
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
        m_poll.startBurst();
        if (m_renderTimer) {
            m_renderTimer->stop();
        }
        requestRender();
    }
}

void EmuControlClient::onPingTimer() {
    if (!m_connected) {
        return;
    }
    m_pingDue = true;
    trySendPing();
}

void EmuControlClient::trySendPing() {
    if (!m_connected || !m_pingDue || !m_pending.isEmpty()) {
        return;
    }
    m_pingDue = false;
    writeCommand(Pending::Kind::Ping, QStringLiteral("ping"), QStringLiteral("ping"));
}

void EmuControlClient::restartReplyTimer() {
    if (m_replyTimer) {
        m_replyTimer->start(kReplyTimeoutMs);
    }
}

void EmuControlClient::onReplyTimeout() {
    if (!m_connected) {
        return;
    }
    const QString reason = tr("Control reply timed out after %1 ms").arg(kReplyTimeoutMs);
    emit errorText(reason);
    emit stalled(reason);
    if (m_socket) {
        m_socket->abort();
    }
}

void EmuControlClient::requestRender() {
    if (!m_connected) {
        return;
    }
    if (m_pingDue) {
        m_deferredRenderDelayMs = 0;
        trySendPing();
        return;
    }
    if (m_renderQueued) {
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
    const bool wasEmpty = m_pending.isEmpty();
    Pending pending;
    pending.kind = kind;
    pending.label = label;
    pending.timer.start();
    m_pending.enqueue(pending);
    if (wasEmpty) {
        restartReplyTimer();
    }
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
    emit replyReceived();
    if (m_pending.isEmpty()) {
        if (m_replyTimer) {
            m_replyTimer->stop();
        }
    } else {
        restartReplyTimer();
    }
    const double elapsedMs = double(pending.timer.nsecsElapsed()) / 1.0e6;

    if (pending.kind == Pending::Kind::Render) {
        m_renderQueued = false;
        QElapsedTimer decodeTimer;
        decodeTimer.start();
        const RenderReply reply = parseRenderReply(line);
        const double decodeMs = double(decodeTimer.nsecsElapsed()) / 1.0e6;
        int nextDelayMs = kErrorPollMs;
        if (reply.kind == RenderReply::Kind::NoChange) {
            nextDelayMs = m_poll.onNoChange();
        } else if (reply.kind == RenderReply::Kind::Frame) {
            nextDelayMs = m_poll.onFrameChanged();
            emit frameTiming(elapsedMs, decodeMs, reply.frame.firstRow, reply.frame.rowCount);
            emit frameUpdate(reply.frame);
        } else {
            emit errorText(reply.error);
        }
        if (m_pingDue) {
            m_deferredRenderDelayMs = nextDelayMs;
            trySendPing();
        } else {
            scheduleNextRender(nextDelayMs);
        }
        return;
    }

    if (pending.kind == Pending::Kind::Ping) {
        if (line == "ok") {
            emit pingMeasured(elapsedMs);
        } else {
            emit errorText(tr("Ping failed: %1").arg(QString::fromUtf8(line.left(120))));
        }
        if (m_pingTimer) {
            m_pingTimer->start(kPingPeriodMs);
        }
        if (m_deferredRenderDelayMs >= 0) {
            const int delayMs = m_deferredRenderDelayMs;
            m_deferredRenderDelayMs = -1;
            scheduleNextRender(delayMs);
        }
        return;
    }

    emit commandReply(pending.label, QString::fromUtf8(line));
    if (line.startsWith("err")) {
        emit errorText(tr("Control command failed (%1): %2")
                           .arg(pending.label, QString::fromUtf8(line.left(160))));
    }
    trySendPing();
}
