#pragma once

#include <QAbstractSocket>
#include <QByteArray>
#include <QObject>
#include <QString>

class QTcpSocket;
class QTimer;

// UART0 log worker: persistent TCP socket, split into lines.
class EmuUartClient : public QObject {
    Q_OBJECT
public:
    explicit EmuUartClient(QObject* parent = nullptr);
    ~EmuUartClient() override;

public slots:
    void connectToHost(const QString& host, quint16 port);
    void disconnectFromHost();

signals:
    void connectedChanged(bool connected);
    void lineReceived(const QString& line);

private slots:
    void onConnected();
    void onDisconnected();
    void onErrorOccurred(QAbstractSocket::SocketError error);
    void onReadyRead();
    void tryConnectNow();

private:
    void ensureSocket();
    void closeSocket();

    QTcpSocket* m_socket = nullptr;
    QTimer* m_retryTimer = nullptr;
    QByteArray m_buffer;
    QString m_host;
    quint16 m_port = 0;
    bool m_wantConnected = false;
    bool m_connected = false;
};
