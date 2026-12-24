#include "LiveAudio.hpp"

#include <QFileInfo>
#include <QString>

#include <algorithm>
#include <cstring>

namespace {

constexpr int kRateReportWaitMs = 2000;

} // namespace

LiveAudioSink::LiveAudioSink(QObject* parent) : QObject(parent) {
    m_timer.setInterval(15);
    connect(&m_timer, &QTimer::timeout, this, &LiveAudioSink::poll);
}

LiveAudioSink::~LiveAudioSink() {
    stop();
}

void LiveAudioSink::start(const QString& wavPath, int fallbackSampleRate) {
    stop();
    m_path = wavPath;
    m_rate.reset(fallbackSampleRate);
    m_file.setFileName(m_path);
    m_nextOffset = 0;
    m_prebufferBytes = 0;
    m_pending.clear();
    m_format = {};
    m_headerOk = false;
    m_placeholderWav = false;
    m_startedPlayback = false;
    m_loggedPlaying = false;
    m_active = true;
    emit statusChanged(tr("Starting"));
    m_timer.start();
}

void LiveAudioSink::releasePlayback() {
    m_timer.stop();
    m_active = false;
    m_headerOk = false;
    m_placeholderWav = false;
    m_startedPlayback = false;
#ifdef Q_OS_WIN
    closeDevice();
#endif
    if (m_file.isOpen()) {
        m_file.close();
    }
    m_pending.clear();
}

void LiveAudioSink::stop() {
    const bool wasActive = m_active;
    releasePlayback();
    if (wasActive) {
        emit statusChanged(tr("-"));
    }
}

void LiveAudioSink::setPlaybackRate(int hz) {
    const bool changed = m_rate.updateFromCodec(hz);
    if (!m_active || !m_headerOk || !m_placeholderWav) {
        return;
    }
#ifdef Q_OS_WIN
    if (!m_device) {
        if (!m_rate.hasReport()) {
            return;
        }
    } else if (!changed) {
        return;
    }
    WavFormat format = m_format;
    format.sampleRate = m_rate.rate();
    if (m_device) {
        closeDevice();
    }
    m_format = format;
    openDevice(format);
#else
    m_format.sampleRate = m_rate.rate();
#endif
}

void LiveAudioSink::fail(const QString& message) {
    releasePlayback();
    emit logMessage(QStringLiteral("live audio: ") + message);
    emit statusChanged(tr("Unavailable"));
}

#ifdef Q_OS_WIN

QString LiveAudioSink::waveOutErrorText(MMRESULT code) {
    wchar_t text[256] = {};
    if (waveOutGetErrorTextW(code, text, 256) == MMSYSERR_NOERROR) {
        return QString::fromWCharArray(text);
    }
    return QStringLiteral("code %1").arg(code);
}

bool LiveAudioSink::openDevice(const WavFormat& format) {
    WAVEFORMATEX waveFormat{};
    waveFormat.wFormatTag = WAVE_FORMAT_PCM;
    waveFormat.nChannels = WORD(format.channels);
    waveFormat.nSamplesPerSec = DWORD(format.sampleRate);
    waveFormat.wBitsPerSample = WORD(format.bits);
    waveFormat.nBlockAlign = WORD(format.blockAlign);
    waveFormat.nAvgBytesPerSec = DWORD(format.sampleRate * format.blockAlign);
    waveFormat.cbSize = 0;

    const MMRESULT result =
        waveOutOpen(&m_device, WAVE_MAPPER, &waveFormat, 0, 0, CALLBACK_NULL);
    if (result != MMSYSERR_NOERROR) {
        m_device = nullptr;
        fail(tr("could not open audio device: %1").arg(waveOutErrorText(result)));
        return false;
    }

    int framesPerBuffer = format.sampleRate * 40 / 1000;
    if (framesPerBuffer < 1) {
        framesPerBuffer = 1;
    }
    const qsizetype chunkBytes = qsizetype(framesPerBuffer) * format.blockAlign;
    m_buffers.clear();
    for (int i = 0; i < 4; ++i) {
        auto buffer = std::make_unique<Buffer>();
        buffer->data = QByteArray(chunkBytes, '\0');
        m_buffers.push_back(std::move(buffer));
    }
    m_queuedCount = 0;
    m_prebufferBytes = qsizetype(format.sampleRate) * format.blockAlign * 60 / 1000;
    if (m_prebufferBytes < format.blockAlign) {
        m_prebufferBytes = format.blockAlign;
    }
    emit logMessage(tr("live audio: opened audio device (%1 Hz, %2 channel(s), 16-bit)")
                        .arg(format.sampleRate)
                        .arg(format.channels));
    return true;
}

void LiveAudioSink::closeDevice() {
    if (m_device) {
        waveOutReset(m_device);
        for (int pass = 0; pass < 10; ++pass) {
            bool remaining = false;
            for (auto& buffer : m_buffers) {
                if (!buffer->prepared) {
                    continue;
                }
                const MMRESULT result =
                    waveOutUnprepareHeader(m_device, &buffer->header, sizeof(WAVEHDR));
                if (result == MMSYSERR_NOERROR) {
                    buffer->prepared = false;
                    buffer->queued = false;
                } else {
                    remaining = true;
                }
            }
            if (!remaining) {
                break;
            }
            Sleep(1);
        }
        waveOutClose(m_device);
        m_device = nullptr;
    }
    m_buffers.clear();
    m_queuedCount = 0;
}

void LiveAudioSink::releaseFinished() {
    if (!m_device) {
        return;
    }
    for (auto& buffer : m_buffers) {
        if (!buffer->queued || (buffer->header.dwFlags & WHDR_DONE) == 0) {
            continue;
        }
        waveOutUnprepareHeader(m_device, &buffer->header, sizeof(WAVEHDR));
        buffer->queued = false;
        buffer->prepared = false;
        --m_queuedCount;
    }
}

bool LiveAudioSink::queueOneBuffer() {
    if (!m_device || m_queuedCount >= int(m_buffers.size())) {
        return false;
    }
    Buffer* freeBuffer = nullptr;
    for (auto& buffer : m_buffers) {
        if (!buffer->queued && !buffer->prepared) {
            freeBuffer = buffer.get();
            break;
        }
    }
    if (!freeBuffer) {
        return false;
    }

    qsizetype bytes = std::min<qsizetype>(m_pending.size(), freeBuffer->data.size());
    bytes -= bytes % m_format.blockAlign;
    if (bytes <= 0) {
        return false;
    }
    std::memcpy(freeBuffer->data.data(), m_pending.constData(), size_t(bytes));
    m_pending.remove(0, bytes);

    std::memset(&freeBuffer->header, 0, sizeof(freeBuffer->header));
    freeBuffer->header.lpData = freeBuffer->data.data();
    freeBuffer->header.dwBufferLength = DWORD(bytes);

    MMRESULT result =
        waveOutPrepareHeader(m_device, &freeBuffer->header, sizeof(WAVEHDR));
    if (result != MMSYSERR_NOERROR) {
        fail(tr("could not prepare audio buffer: %1").arg(waveOutErrorText(result)));
        return false;
    }
    freeBuffer->prepared = true;
    result = waveOutWrite(m_device, &freeBuffer->header, sizeof(WAVEHDR));
    if (result != MMSYSERR_NOERROR) {
        waveOutUnprepareHeader(m_device, &freeBuffer->header, sizeof(WAVEHDR));
        freeBuffer->prepared = false;
        fail(tr("could not play audio buffer: %1").arg(waveOutErrorText(result)));
        return false;
    }
    freeBuffer->queued = true;
    ++m_queuedCount;
    return true;
}

#endif // Q_OS_WIN

void LiveAudioSink::poll() {
    if (!m_active) {
        return;
    }
    if (!m_file.isOpen()) {
        if (!QFileInfo::exists(m_path) || !m_file.open(QIODevice::ReadOnly)) {
            return;
        }
    }

    const qint64 fileSize = m_file.size();
    if (!m_headerOk) {
        if (fileSize < 44) {
            return;
        }
        m_file.seek(0);
        const QByteArray header = m_file.read(4096);
        WavFormat format;
        bool haveFormat = parseWavHeader(header, &format);
        bool placeholderWav = false;
        if (!haveFormat && header.size() >= 44) {
            // esp-emu writes the WAV header only when it closes the file.
            // The placeholder has no format, so use the codec play rate or
            // the fallback rate. The data starts after the 44-byte header.
            bool zeroHeader = true;
            for (int i = 0; i < 44; ++i) {
                if (header.at(i) != 0) {
                    zeroHeader = false;
                    break;
                }
            }
            if (zeroHeader) {
                format = {};
                format.channels = 1;
                format.sampleRate = m_rate.rate();
                format.bits = 16;
                format.blockAlign = 2;
                format.dataOffset = 44;
                haveFormat = true;
                placeholderWav = true;
                m_rateWait.start();
            }
        }
        if (!haveFormat) {
            if (fileSize > 4096) {
                fail(tr("unsupported WAV header"));
            }
            return;
        }
        m_format = format;
        m_headerOk = true;
        m_placeholderWav = placeholderWav;
        m_nextOffset = format.dataOffset;
#ifndef Q_OS_WIN
        fail(tr("audio playback is supported on Windows only"));
        return;
#endif
    }

    if (fileSize > m_nextOffset) {
        const qint64 available = fileSize - m_nextOffset;
        const qint64 toRead = std::min<qint64>(available, 256 * 1024);
        m_file.seek(m_nextOffset);
        const QByteArray data = m_file.read(toRead);
        if (!data.isEmpty()) {
            m_nextOffset += data.size();
            m_pending.append(data);
        }
    }

    if (m_pending.size() > 512 * 1024) {
        const qsizetype drop = m_pending.size() - 256 * 1024;
        m_pending.remove(0, drop - (drop % m_format.blockAlign));
    }

#ifdef Q_OS_WIN
    if (!m_device) {
        if (m_placeholderWav && !m_rate.hasReport() &&
            m_rateWait.elapsed() < kRateReportWaitMs) {
            return;
        }
        if (m_placeholderWav) {
            m_format.sampleRate = m_rate.rate();
        }
        if (!openDevice(m_format)) {
            return;
        }
    }
    releaseFinished();
    if (!m_startedPlayback) {
        if (m_pending.size() < m_prebufferBytes) {
            return;
        }
        m_startedPlayback = true;
    }
    bool wrote = false;
    while (queueOneBuffer()) {
        wrote = true;
    }
    if (wrote && m_queuedCount > 0 && !m_loggedPlaying) {
        m_loggedPlaying = true;
        emit logMessage(tr("live audio: playing (%1 Hz, %2 channel(s), 16-bit)")
                            .arg(m_format.sampleRate)
                            .arg(m_format.channels));
        emit statusChanged(tr("Playing"));
    }
#endif
}
