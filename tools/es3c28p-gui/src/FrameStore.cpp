#include "FrameStore.hpp"

#include <cstring>

namespace {
constexpr int kPanelWidth = 240;
constexpr int kPanelHeight = 320;
}

namespace {

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool decodeHex(const QByteArray& hex, qsizetype hexStart, qsizetype bytes, char* dst) {
    for (qsizetype i = 0; i < bytes; ++i) {
        const qsizetype at = hexStart + i * 2;
        if (at + 1 >= hex.size()) {
            return false;
        }
        const int hi = hexValue(hex[at]);
        const int lo = hexValue(hex[at + 1]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        dst[i] = char((hi << 4) | lo);
    }
    return true;
}

} // namespace

RenderReply parseRenderReply(const QByteArray& line) {
    RenderReply reply;
    if (line == "ok") {
        reply.kind = RenderReply::Kind::NoChange;
        return reply;
    }
    if (!line.startsWith("ok ")) {
        reply.error = QStringLiteral("Display render failed: %1")
                          .arg(QString::fromUtf8(line.left(120)));
        return reply;
    }

    // Decode the 8-byte header and the rows straight from the hex text, so a
    // full frame does not need a raw copy and a second pixel copy.
    const QByteArray hex = line.mid(3).trimmed();
    const qsizetype byteCount = hex.size() / 2;
    if (byteCount < 8) {
        reply.error = QStringLiteral("Short display render reply (%1 bytes)").arg(byteCount);
        return reply;
    }
    char header[8];
    if (!decodeHex(hex, 0, 8, header)) {
        reply.error = QStringLiteral("Display render failed: bad hex header");
        return reply;
    }
    const auto u16 = [&header](int offset) {
        return int(quint16(uchar(header[offset]))) |
               (int(quint16(uchar(header[offset + 1]))) << 8);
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
                       byteCount >= needed;
    if (!valid) {
        reply.error = QStringLiteral("Bad display render header: %1x%2 first=%3 rows=%4 bytes=%5")
                          .arg(update.width)
                          .arg(update.height)
                          .arg(update.firstRow)
                          .arg(update.rowCount)
                          .arg(byteCount);
        return reply;
    }
    update.rgba.resize(rowBytes * update.rowCount);
    if (!decodeHex(hex, 16, update.rgba.size(), update.rgba.data())) {
        reply.error = QStringLiteral("Display render failed: bad hex pixels");
        return reply;
    }
    reply.kind = RenderReply::Kind::Frame;
    reply.frame = update;
    return reply;
}

FrameStore::FrameStore()
    : m_image(kPanelWidth, kPanelHeight, QImage::Format_RGBX8888) {
    m_image.fill(Qt::black);
}

void FrameStore::apply(const FrameUpdate& update) {
    const qsizetype rowBytes = qsizetype(update.width) * 4;
    if (m_image.width() != update.width || m_image.height() != update.height) {
        m_image = QImage(update.width, update.height, QImage::Format_RGBX8888);
        m_image.fill(Qt::black);
    }

    const char* src = update.rgba.constData();
    for (int row = 0; row < update.rowCount; ++row) {
        uchar* dst = m_image.scanLine(update.firstRow + row);
        std::memcpy(dst, src + qsizetype(row) * rowBytes, size_t(rowBytes));
    }
    m_hasFrame = true;
}

void FrameStore::clear() {
    m_image.fill(Qt::black);
    m_hasFrame = false;
}

bool FrameStore::savePng(const QString& path) const {
    return m_image.save(path, "PNG");
}
