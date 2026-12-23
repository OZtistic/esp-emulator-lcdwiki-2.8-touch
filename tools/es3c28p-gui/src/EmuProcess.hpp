#pragma once

#include <QByteArray>
#include <QObject>
#include <QProcess>
#include <QString>

// Starts and stops esp-emu in WSL. The Linux process is named
// es3c28p-gui-<app pid> so Stop only kills the instance this app started.
class EmuProcess : public QObject {
    Q_OBJECT
public:
    explicit EmuProcess(QObject* parent = nullptr);
    ~EmuProcess() override;

    void start(const QString& distro, const QString& runFolder, quint16 uartPort,
               quint16 controlPort);
    void stop();
    bool isRunning() const;

signals:
    void runningChanged(bool running);
    void outputLine(const QString& line);

private slots:
    void onReadyRead();
    void onFinished(int exitCode, QProcess::ExitStatus status);
    void onErrorOccurred(QProcess::ProcessError error);

private:
    QProcess m_process;
    QByteArray m_outputBuffer;
    QString m_distro = QStringLiteral("Debian");
    QString m_tag;
    bool m_running = false;
};
