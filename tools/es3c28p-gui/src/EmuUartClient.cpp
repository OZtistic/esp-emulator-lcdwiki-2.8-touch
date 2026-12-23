#include "EmuUartClient.hpp"

#include <QTcpSocket>
#include <QTimer>

namespace {
constexpr int kRetryMs = 150;
constexpr int kReconnectMs = 250;
}

EmuUartClient::EmuUartClient(QObject* parent) : QObject(parent) {}

EmuUartClient::~EmuUartClient() = default;

void EmuUartClient::ensureSocket() {
    if (m_socket) {
        return;
    }
    m_socket = new QTcpSocket(this);
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    connect(m_socket, &QTcpSocket::connected, this, &EmuUartClient::onConnected);
    connect(m_socket, &QTcpSocket::disconnected, this, &EmuUartClient::onDisconnected);
    connect(m_socket, &QTcpSocket::readyRead, this, &EmuUartClient::onReadyRead);
    connect(m_socket, &QTcpSocket::errorOccurred, this, &EmuUartClient::onErrorOccurred);

    m_retryTimer = new QTimer(this);
    m_retryTimer->setSingleShot(true);
    connect(m_retryTimer, &QTimer::timeout, this, &EmuUartClient::tryConnectNow);
}

void EmuUartClient::closeSocket() {
    if (m_retryTimer) {
        m_retryTimer->stop();
    }
    m_buffer.clear();
    const bool wasConnected = m_connected;
    m_connected = false;
    if (m_socket && m_socket->state() != QAbstractSocket::UnconnectedState) {
        m_socket->abort();
    }
    if (wasConnected) {
        emit connectedChanged(false);
    }
}

void EmuUartClient::connectToHost(const QString& host, quint16 port) {
    ensureSocket();
    m_wantConnected = false;
    closeSocket();
    m_host = host;
    m_port = port;
    m_wantConnected = true;
    tryConnectNow();
}

void EmuUartClient::disconnectFromHost() {
    m_wantConnected = false;
    closeSocket();
}

void EmuUartClient::tryConnectNow() {
    if (!m_wantConnected || m_connected || !m_socket) {
        return;
    }
    if (m_socket->state() != QAbstractSocket::UnconnectedState) {
        return;
    }
    m_socket->connectToHost(m_host, m_port);
}

void EmuUartClient::onConnected() {
    m_connected = true;
    if (m_retryTimer) {
        m_retryTimer->stop();
    }
    m_buffer.clear();
    if (m_socket) {
        m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    }
    emit connectedChanged(true);
}

void EmuUartClient::onDisconnected() {
    closeSocket();
    if (m_wantConnected && m_retryTimer) {
        m_retryTimer->start(kReconnectMs);
    }
}

void EmuUartClient::onErrorOccurred(QAbstractSocket::SocketError error) {
    if (m_connected) {
        return;
    }
    if (m_wantConnected && m_retryTimer && !m_retryTimer->isActive() &&
        error != QAbstractSocket::RemoteHostClosedError) {
        m_retryTimer->start(kRetryMs);
    }
}

void EmuUartClient::onReadyRead() {
    if (!m_socket) {
        return;
    }
    m_buffer.append(m_socket->readAll());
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
        if (!line.isEmpty()) {
            emit lineReceived(QString::fromUtf8(line));
        }
    }
    if (m_buffer.size() > (1 << 20)) {
        m_buffer.clear();
    }
}
