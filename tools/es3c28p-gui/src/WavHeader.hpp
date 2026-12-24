#pragma once

#include <QByteArray>
#include <QtGlobal>

inline bool isValidWavSampleRate(int sampleRate) {
    return sampleRate >= 1000 && sampleRate <= 384000;
}

struct WavFormat {
    int channels = 0;
    int sampleRate = 0;
    int bits = 0;
    int blockAlign = 0;
    qsizetype dataOffset = 0;

    bool isValid() const {
        return channels > 0 && channels <= 8 && isValidWavSampleRate(sampleRate) &&
               bits == 16 && blockAlign == channels * bits / 8;
    }
};

namespace WavHeaderDetail {

inline quint16 readLe16(const QByteArray& bytes, qsizetype offset) {
    return quint16(quint8(bytes.at(offset)) | (quint16(quint8(bytes.at(offset + 1))) << 8));
}

inline quint32 readLe32(const QByteArray& bytes, qsizetype offset) {
    return quint32(quint8(bytes.at(offset))) |
           (quint32(quint8(bytes.at(offset + 1))) << 8) |
           (quint32(quint8(bytes.at(offset + 2))) << 16) |
           (quint32(quint8(bytes.at(offset + 3))) << 24);
}

} // namespace WavHeaderDetail

// Parse the RIFF header of a PCM WAV file as it grows. Returns false until the
// fmt and data chunk headers are both present. The data size may still change.
inline bool parseWavHeader(const QByteArray& bytes, WavFormat* out) {
    using namespace WavHeaderDetail;
    if (bytes.size() < 12 || !bytes.startsWith(QByteArrayLiteral("RIFF")) ||
        bytes.mid(8, 4) != QByteArrayLiteral("WAVE")) {
        return false;
    }

    WavFormat format;
    bool haveFormat = false;
    qsizetype pos = 12;
    while (pos + 8 <= bytes.size()) {
        const QByteArray id = bytes.mid(pos, 4);
        const quint32 chunkSize = readLe32(bytes, pos + 4);
        if (chunkSize > 0x7fffffffu) {
            return false;
        }
        const qsizetype payload = pos + 8;
        if (id == QByteArrayLiteral("fmt ")) {
            if (chunkSize < 16 || payload + 16 > bytes.size()) {
                return false;
            }
            const quint16 formatTag = readLe16(bytes, payload);
            if (formatTag != 1) {
                return false;
            }
            format.channels = int(readLe16(bytes, payload + 2));
            format.sampleRate = int(readLe32(bytes, payload + 4));
            format.blockAlign = int(readLe16(bytes, payload + 12));
            format.bits = int(readLe16(bytes, payload + 14));
            if (!format.isValid()) {
                return false;
            }
            haveFormat = true;
        } else if (id == QByteArrayLiteral("data")) {
            if (!haveFormat) {
                return false;
            }
            format.dataOffset = payload;
            if (out) {
                *out = format;
            }
            return true;
        }
        const qint64 next = qint64(payload) + chunkSize + (chunkSize & 1u);
        if (next <= pos || next > bytes.size()) {
            return false;
        }
        pos = qsizetype(next);
    }
    return false;
}
