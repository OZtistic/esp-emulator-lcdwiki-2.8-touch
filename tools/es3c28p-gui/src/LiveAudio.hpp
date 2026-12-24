#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QFile>
#include <QObject>
#include <QString>
#include <QTimer>

#include <memory>
#include <vector>

#include "LiveAudioRate.hpp"

#ifdef Q_OS_WIN
#include <windows.h>
#include <mmsystem.h>
#endif

// Plays the ES8311 speaker WAV from `--part-wav codec=<file>` on the default
// Windows audio device while the file grows.
class LiveAudioSink : public QObject {
    Q_OBJECT
public:
    explicit LiveAudioSink(QObject* parent = nullptr);
    ~LiveAudioSink() override;

    // fallbackSampleRate is used if no valid `part codec state` play rate
    // arrives after the placeholder WAV appears.
    void start(const QString& wavPath, int fallbackSampleRate = 16000);
    void setPlaybackRate(int hz);
    void stop();

signals:
    void statusChanged(const QString& status);
    void logMessage(const QString& line);

private slots:
    void poll();

private:
    void releasePlayback();
    void fail(const QString& message);
#ifdef Q_OS_WIN
    bool openDevice(const WavFormat& format);
    void closeDevice();
    void releaseFinished();
    bool queueOneBuffer();
    static QString waveOutErrorText(MMRESULT code);

    struct Buffer {
        QByteArray data;
        WAVEHDR header{};
        bool prepared = false;
        bool queued = false;
    };
    HWAVEOUT m_device = nullptr;
    std::vector<std::unique_ptr<Buffer>> m_buffers;
    int m_queuedCount = 0;
#endif
    QTimer m_timer;
    QString m_path;
    QFile m_file;
    WavFormat m_format;
    QByteArray m_pending;
    qsizetype m_nextOffset = 0;
    qsizetype m_prebufferBytes = 0;
    LiveAudioRate m_rate;
    QElapsedTimer m_rateWait;
    bool m_active = false;
    bool m_headerOk = false;
    bool m_placeholderWav = false;
    bool m_startedPlayback = false;
    bool m_loggedPlaying = false;
};
