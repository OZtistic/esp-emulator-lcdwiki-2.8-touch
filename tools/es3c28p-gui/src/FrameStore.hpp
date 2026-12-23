#pragma once

#include <QByteArray>
#include <QImage>
#include <QMetaType>
#include <QString>

// One display update from `part display render`: changed rows as RGBA.
struct FrameUpdate {
    QByteArray rgba;
    int firstRow = 0;
    int rowCount = 0;
    int width = 0;
    int height = 0;
};

Q_DECLARE_METATYPE(FrameUpdate)

// Reply to `part display render`: no change, a checked frame update, or an error.
struct RenderReply {
    enum class Kind { NoChange, Frame, Error };
    Kind kind = Kind::Error;
    FrameUpdate frame;
    QString error;
};

RenderReply parseRenderReply(const QByteArray& line);

// Full panel image, built up from changed rows. Used by the canvas.
// The caller must pass an update that EmuControlClient already checked.
class FrameStore {
public:
    FrameStore();

    void apply(const FrameUpdate& update);
    void clear();
    const QImage& image() const { return m_image; }
    bool hasFrame() const { return m_hasFrame; }
    bool savePng(const QString& path) const;

private:
    QImage m_image;
    bool m_hasFrame = false;
};
