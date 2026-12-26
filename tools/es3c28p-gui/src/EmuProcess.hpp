#pragma once

#include <QByteArray>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QTimer>

#include <functional>

// Starts and stops esp-emu in WSL. The Linux process is named
// es3c28p-gui-<app pid> so Stop only kills the instance this app started.
class EmuProcess : public QObject {
    Q_OBJECT
public:
    explicit EmuProcess(QObject* parent = nullptr);
    ~EmuProcess() override;

    virtual void start(const QString& distro, const QString& runFolder, quint16 uartPort,
                       quint16 controlPort, const QString& audioWavPath,
                       const QString& bleHciBackend, bool hasElf = true);
    // Starts the WSL stop helper and returns at once. stoppingChanged(false)
    // follows when the helper and the emulator process have both finished.
    virtual void stop();
    virtual bool isRunning() const;
    virtual bool isStopping() const;
    virtual bool isActive() const;
    virtual bool needsRunFolderCheck() const;
    // Reads the card.img size in a WSL run folder. The callback gets 0 if the
    // size cannot be read. Test fakes can override this method.
    virtual void probeRunFolderCardSize(const QString& distro, const QString& runFolder,
                                        QObject* receiver,
                                        const std::function<void(qint64)>& callback);

signals:
    void runningChanged(bool running);
    void stoppingChanged(bool stopping);
    void outputLine(const QString& line);

private slots:
    void onReadyRead();
    void onFinished(int exitCode, QProcess::ExitStatus status);
    void onErrorOccurred(QProcess::ProcessError error);
    void onGraceTimeout();
    void onStopWatchdog();

private:
    void startStopHelper();
    void onStopHelperDone(int exitCode, QProcess::ExitStatus status, bool failedToStart);
    void finishStop();

    QProcess m_process;
    QProcess* m_stopProcess = nullptr;
    QTimer m_graceTimer;
    QTimer m_stopWatchdog;
    QByteArray m_outputBuffer;
    QString m_distro = QStringLiteral("Debian");
    QString m_tag;
    bool m_running = false;
    bool m_stopping = false;
    bool m_stopHelperDone = false;
};
