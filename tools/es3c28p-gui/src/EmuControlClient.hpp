#pragma once

#include <QAbstractSocket>
#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QQueue>
#include <QString>

#include "FrameStore.hpp"
#include "RenderPoll.hpp"

class QTcpSocket;
class QTimer;

// Control channel worker: one persistent TCP socket, one command in flight per line.
class EmuControlClient : public QObject {
    Q_OBJECT
public:
    explicit EmuControlClient(QObject* parent = nullptr);
    ~EmuControlClient() override;

public slots:
    void connectToHost(const QString& host, quint16 port);
    void disconnectFromHost();
    void sendCommand(const QString& command);

signals:
    void connectedChanged(bool connected);
    void statusText(const QString& text);
    void errorText(const QString& text);
    void frameUpdate(FrameUpdate update);
    void frameTiming(double ms, double decodeMs, int firstRow, int rowCount);
    void pingMeasured(double ms);
    void stalled(const QString& reason);
    void replyReceived();
    void commandReply(const QString& command, const QString& reply);

private slots:
    void onConnected();
    void onDisconnected();
    void onErrorOccurred(QAbstractSocket::SocketError error);
    void onReadyRead();
    void tryConnectNow();
    void requestRender();
    void onPingTimer();
    void onReplyTimeout();

private:
    struct Pending {
        enum class Kind { Render, Ping, Other };
        Kind kind = Kind::Other;
        QString label;
        QElapsedTimer timer;
    };

    void ensureSocket();
    void resetSessionState();
    void closeSession();
    void writeCommand(Pending::Kind kind, const QString& label, const QString& line);
    void handleLine(const QByteArray& line);
    void scheduleNextRender(int delayMs);
    void trySendPing();
    void restartReplyTimer();

    QTcpSocket* m_socket = nullptr;
    QTimer* m_retryTimer = nullptr;
    QTimer* m_renderTimer = nullptr;
    QTimer* m_pingTimer = nullptr;
    QTimer* m_replyTimer = nullptr;
    QByteArray m_readBuffer;
    QQueue<Pending> m_pending;
    QString m_host;
    quint16 m_port = 0;
    bool m_wantConnected = false;
    bool m_connected = false;
    bool m_renderQueued = false;
    bool m_pingDue = false;
    // Delay of the render poll that waits for a pending ping. -1 means none.
    int m_deferredRenderDelayMs = -1;
    RenderPoll m_poll;
};
