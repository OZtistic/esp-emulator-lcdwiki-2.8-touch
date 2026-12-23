#include "FrameStore.hpp"

#include <cstring>

namespace {
constexpr int kPanelWidth = 240;
constexpr int kPanelHeight = 320;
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
