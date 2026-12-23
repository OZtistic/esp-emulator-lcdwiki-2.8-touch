#include "FrameStore.hpp"

#include <cstring>

namespace {
constexpr int kPanelWidth = 240;
constexpr int kPanelHeight = 320;
}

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

    const QByteArray raw = QByteArray::fromHex(line.mid(3).trimmed());
    if (raw.size() < 8) {
        reply.error = QStringLiteral("Short display render reply (%1 bytes)").arg(raw.size());
        return reply;
    }
    const auto u16 = [&raw](int offset) {
        return int(quint16(uchar(raw[offset]))) |
               (int(quint16(uchar(raw[offset + 1]))) << 8);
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
                       raw.size() >= needed;
    if (!valid) {
        reply.error = QStringLiteral("Bad display render header: %1x%2 first=%3 rows=%4 bytes=%5")
                          .arg(update.width)
                          .arg(update.height)
                          .arg(update.firstRow)
                          .arg(update.rowCount)
                          .arg(raw.size());
        return reply;
    }
    update.rgba = raw.mid(8, rowBytes * update.rowCount);
    reply.kind = RenderReply::Kind::Frame;
    reply.frame = update;
    return reply;
}

FrameStore::FrameStore()
    : m_image(kPanelWidth, kPanelHeight, QImage::Format_RGBA8888) {
    m_image.fill(Qt::black);
}

void FrameStore::apply(const FrameUpdate& update) {
    const qsizetype rowBytes = qsizetype(update.width) * 4;
    if (m_image.width() != update.width || m_image.height() != update.height) {
        m_image = QImage(update.width, update.height, QImage::Format_RGBA8888);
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
