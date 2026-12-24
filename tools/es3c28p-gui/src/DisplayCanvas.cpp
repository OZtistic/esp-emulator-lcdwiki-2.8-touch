#include "DisplayCanvas.hpp"

#include <QFocusEvent>
#include <QHideEvent>
#include <QMouseEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace {
constexpr int kMoveMinGapMs = 10;
}

DisplayCanvas::DisplayCanvas(QWidget* parent) : QWidget(parent) {
    setMinimumSize(240, 320);
    setToolTip(tr("Click or drag on the screen to touch the panel (native 240 x 320 pixels)."));
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setFocusPolicy(Qt::ClickFocus);
    m_moveFlushTimer.setSingleShot(true);
    connect(&m_moveFlushTimer, &QTimer::timeout, this, &DisplayCanvas::flushPendingMove);
}

void DisplayCanvas::applyFrame(const FrameUpdate& frame) {
    const bool sameSize = m_store.hasFrame() &&
                          m_store.image().size() == QSize(frame.width, frame.height);
    m_store.apply(frame);
    if (sameSize && !m_landscape) {
        update(rowRect(frame.firstRow, frame.rowCount, frame.height));
    } else {
        update();
    }
}

void DisplayCanvas::resetFrame() {
    m_paintTimed = false;
    m_store.clear();
    update();
}

void DisplayCanvas::setZoom(Zoom zoom) {
    if (m_zoom == zoom) {
        return;
    }
    m_zoom = zoom;
    update();
}

void DisplayCanvas::setLandscape(bool on) {
    if (m_landscape == on) {
        return;
    }
    endTouch();
    m_landscape = on;
    setMinimumSize(m_landscape ? QSize(320, 240) : QSize(240, 320));
    update();
}

bool DisplayCanvas::saveScreenshot(const QString& path) const {
    const QImage& image = m_store.image();
    if (!m_landscape) {
        return m_store.savePng(path);
    }
    // Save the screen as shown: rotated 90 degrees anticlockwise to 320 x 240.
    QImage out(image.height(), image.width(), image.format());
    out.fill(Qt::black);
    QPainter painter(&out);
    painter.translate(0.0, double(out.height()));
    painter.rotate(-90.0);
    painter.drawImage(0, 0, image);
    painter.end();
    return out.save(path, "PNG");
}

QSize DisplayCanvas::displaySize() const {
    const QSize size = m_store.image().size();
    return m_landscape ? size.transposed() : size;
}

QRectF DisplayCanvas::panelRect() const {
    const QSize size = displaySize();
    if (size.isEmpty()) {
        return {};
    }
    double scale = 1.0;
    switch (m_zoom) {
    case Zoom::Fit:
        scale = std::min(double(width()) / size.width(), double(height()) / size.height());
        break;
    case Zoom::One:
        scale = 1.0;
        break;
    case Zoom::Two:
        scale = 2.0;
        break;
    }
    if (scale <= 0.0) {
        scale = 1.0;
    }
    const double w = size.width() * scale;
    const double h = size.height() * scale;
    return QRectF((width() - w) / 2.0, (height() - h) / 2.0, w, h);
}

QRect DisplayCanvas::rowRect(int firstRow, int rowCount, int height) const {
    const QRectF panel = panelRect();
    if (panel.isEmpty() || height <= 0) {
        return rect();
    }
    const double y0 = panel.top() + panel.height() * firstRow / height;
    const double y1 = panel.top() + panel.height() * (firstRow + rowCount) / height;
    const QRect area(int(std::floor(panel.left())) - 1,
                     int(std::floor(y0)) - 1,
                     int(std::ceil(panel.width())) + 2,
                     int(std::ceil(y1 - y0)) + 2);
    return area.intersected(rect());
}

bool DisplayCanvas::mapToPanel(const QPointF& pos, int* x, int* y, bool* inside) const {
    const QRectF rect = panelRect();
    if (rect.isEmpty()) {
        return false;
    }
    const QImage& image = m_store.image();
    const double u = (pos.x() - rect.left()) / rect.width();
    const double v = (pos.y() - rect.top()) / rect.height();
    if (m_landscape) {
        // The picture is turned 90 degrees anticlockwise: display x runs down
        // the portrait rows, and display y runs back from the right edge.
        *x = std::clamp(int((1.0 - v) * image.width()), 0, image.width() - 1);
        *y = std::clamp(int(u * image.height()), 0, image.height() - 1);
    } else {
        *x = std::clamp(int(u * image.width()), 0, image.width() - 1);
        *y = std::clamp(int(v * image.height()), 0, image.height() - 1);
    }
    if (inside) {
        *inside = rect.contains(pos);
    }
    return true;
}

void DisplayCanvas::paintEvent(QPaintEvent* event) {
    QElapsedTimer timer;
    timer.start();
    {
        QPainter painter(this);
        painter.fillRect(event->rect(), QColor(28, 28, 30));
        painter.setClipRect(event->rect());

        const QRectF panel = panelRect();
        if (!panel.isEmpty()) {
            painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
            const QImage& image = m_store.image();
            const double scale = panel.width() / double(displaySize().width());
            painter.save();
            painter.translate(panel.center());
            if (m_landscape) {
                painter.rotate(-90.0);
            }
            const double w = image.width() * scale;
            const double h = image.height() * scale;
            painter.drawImage(QRectF(-w / 2.0, -h / 2.0, w, h), image);
            painter.restore();

            QPen border(QColor(75, 75, 82));
            border.setWidth(1);
            painter.setPen(border);
            painter.drawRect(panel.adjusted(-0.5, -0.5, 0.5, 0.5));

            if (!m_store.hasFrame()) {
                painter.setPen(QColor(130, 130, 135));
                painter.drawText(panel.toRect(), Qt::AlignCenter,
                                 tr("Press Start to run the demo"));
            }
        }
    }
    if (!m_paintTimed && m_store.hasFrame()) {
        m_paintTimed = true;
        emit firstPaintTimed(double(timer.nsecsElapsed()) / 1.0e6);
    }
}

void DisplayCanvas::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    int x = 0;
    int y = 0;
    bool inside = false;
    if (!mapToPanel(event->position(), &x, &y, &inside) || !inside) {
        return;
    }
    m_touching = true;
    m_hasPendingMove = false;
    m_moveFlushTimer.stop();
    m_lastSentX = x;
    m_lastSentY = y;
    m_lastMoveSent.start();
    grabMouse();
    emit hoverPosition(x, y);
    emit touchDown(x, y);
    event->accept();
}

void DisplayCanvas::mouseMoveEvent(QMouseEvent* event) {
    int x = 0;
    int y = 0;
    bool inside = false;
    if (!mapToPanel(event->position(), &x, &y, &inside)) {
        return;
    }

    if (!m_touching) {
        emit hoverPosition(inside ? x : -1, inside ? y : -1);
        return;
    }

    emit hoverPosition(x, y);
    if (x == m_lastSentX && y == m_lastSentY && !m_hasPendingMove) {
        return;
    }
    if (x == m_pendingX && y == m_pendingY && m_hasPendingMove) {
        return;
    }

    const qint64 sinceLast = m_lastMoveSent.isValid() ? m_lastMoveSent.elapsed() : kMoveMinGapMs;
    if (sinceLast >= kMoveMinGapMs) {
        m_hasPendingMove = false;
        m_moveFlushTimer.stop();
        m_lastSentX = x;
        m_lastSentY = y;
        m_lastMoveSent.restart();
        emit touchMove(x, y);
    } else {
        m_pendingX = x;
        m_pendingY = y;
        m_hasPendingMove = true;
        m_moveFlushTimer.start(int(kMoveMinGapMs - sinceLast));
    }
    event->accept();
}

void DisplayCanvas::flushPendingMove() {
    if (!m_touching || !m_hasPendingMove) {
        return;
    }
    if (m_pendingX == m_lastSentX && m_pendingY == m_lastSentY) {
        m_hasPendingMove = false;
        return;
    }
    m_lastSentX = m_pendingX;
    m_lastSentY = m_pendingY;
    m_hasPendingMove = false;
    m_lastMoveSent.restart();
    emit touchMove(m_lastSentX, m_lastSentY);
}

void DisplayCanvas::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && m_touching) {
        endTouch();
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void DisplayCanvas::focusOutEvent(QFocusEvent* event) {
    endTouch();
    QWidget::focusOutEvent(event);
}

void DisplayCanvas::hideEvent(QHideEvent* event) {
    endTouch();
    QWidget::hideEvent(event);
}

void DisplayCanvas::endTouch() {
    const bool wasTouching = m_touching;
    m_touching = false;
    m_hasPendingMove = false;
    m_moveFlushTimer.stop();
    if (mouseGrabber() == this) {
        releaseMouse();
    }
    if (wasTouching) {
        emit touchUp();
    }
}
