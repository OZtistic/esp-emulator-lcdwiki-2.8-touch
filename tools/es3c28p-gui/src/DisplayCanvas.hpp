#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QTimer>
#include <QWidget>

#include "FrameStore.hpp"

class QFocusEvent;
class QHideEvent;
class QMouseEvent;
class QPaintEvent;

// The LCD panel: paints the emulated frame and turns the mouse into touch.
class DisplayCanvas : public QWidget {
    Q_OBJECT
public:
    enum class Zoom { Fit, One, Two };

    explicit DisplayCanvas(QWidget* parent = nullptr);

    void applyFrame(const FrameUpdate& frame);
    void resetFrame();
    void setZoom(Zoom zoom);
    Zoom zoom() const { return m_zoom; }
    void setLandscape(bool on);
    bool landscape() const { return m_landscape; }
    const QImage& image() const { return m_store.image(); }
    bool hasFrame() const { return m_store.hasFrame(); }
    bool saveScreenshot(const QString& path) const;

signals:
    void touchDown(int x, int y);
    void touchMove(int x, int y);
    void touchUp();
    void hoverPosition(int x, int y);
    void firstPaintTimed(double ms);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    QSize displaySize() const;
    QRectF panelRect() const;
    QRect rowRect(int firstRow, int rowCount, int height) const;
    bool mapToPanel(const QPointF& pos, int* x, int* y, bool* inside) const;
    void endTouch();
    void flushPendingMove();

    FrameStore m_store;
    Zoom m_zoom = Zoom::Fit;
    bool m_landscape = false;
    bool m_touching = false;
    int m_lastSentX = -1;
    int m_lastSentY = -1;
    int m_pendingX = -1;
    int m_pendingY = -1;
    bool m_hasPendingMove = false;
    QElapsedTimer m_lastMoveSent;
    QTimer m_moveFlushTimer;
    bool m_paintTimed = false;
};
