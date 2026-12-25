#include "WireOverlay.hpp"

#include <QDateTime>
#include <QEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QScrollBar>

#include "Theme.hpp"

namespace {
constexpr double kPenWidth = 1.5;
constexpr double kDashOnPx = 5.0;
constexpr double kDashOffPx = 7.0;
constexpr int kFlowPeriodMs = 500;
constexpr int kHoldFrameMs = 50;
constexpr int kPulseFrameMs = 16;

qint64 nowMs() {
    return QDateTime::currentMSecsSinceEpoch();
}
} // namespace

WireOverlay::WireOverlay(QWidget* stage, QWidget* parent) : QWidget(parent), m_stage(stage) {
    setObjectName(QStringLiteral("WireOverlay"));
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    if (m_stage) {
        m_stage->installEventFilter(this);
        setGeometry(m_stage->rect());
    }
    m_timer.setInterval(kHoldFrameMs);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        const qint64 now = nowMs();
        bool pulseEnded = false;
        for (auto it = m_pulses.begin(); it != m_pulses.end();) {
            if (now - it.value().started >= it.value().ms) {
                it = m_pulses.erase(it);
                pulseEnded = true;
            } else {
                ++it;
            }
        }
        updateTimer();
        if (pulseEnded) {
            // Repaint the full overlay once so a wire whose pulse just ended
            // returns to its dim look, even when it is not otherwise active.
            update();
            return;
        }
        // Repaint only the area of wires whose dashes are moving. If no
        // active wire is visible, there is nothing to repaint.
        const QRect dirty = animatedBounds();
        if (dirty.isValid()) {
            update(dirty);
        }
    });
}

void WireOverlay::updateTimer() {
    const bool needed = !m_active.isEmpty() || !m_pulses.isEmpty();
    const int interval = m_pulses.isEmpty() ? kHoldFrameMs : kPulseFrameMs;
    if (m_timer.interval() != interval) {
        m_timer.setInterval(interval);
    }
    if (needed == m_timer.isActive()) {
        return;
    }
    if (needed) {
        m_timer.start();
    } else {
        m_timer.stop();
    }
}

void WireOverlay::setBoard(QWidget* board) {
    m_board = board;
    if (m_board) {
        m_board->installEventFilter(this);
    }
    raise();
    update();
}

void WireOverlay::addWire(const QString& name, QWidget* card, bool left) {
    if (!card) {
        return;
    }
    card->installEventFilter(this);
    QWidget* clip = nullptr;
    QWidget* ancestor = card->parentWidget();
    while (ancestor) {
        if (QScrollArea* area = qobject_cast<QScrollArea*>(ancestor)) {
            clip = area->viewport();
            clip->installEventFilter(this);
            if (area->widget()) {
                area->widget()->installEventFilter(this);
            }
            QScrollBar* bar = area->verticalScrollBar();
            if (!m_scrollBars.contains(bar)) {
                m_scrollBars.insert(bar);
                connect(bar, &QScrollBar::valueChanged, this, [this] { update(); });
            }
            break;
        }
        ancestor = ancestor->parentWidget();
    }
    m_wires.append({name, card, clip, left});
    raise();
    update();
}

void WireOverlay::pulse(const QString& name, int ms) {
    for (const Wire& wire : m_wires) {
        if (wire.name == name) {
            m_pulses.insert(name, {nowMs(), ms});
            updateTimer();
            update();
            return;
        }
    }
}

void WireOverlay::setActive(const QString& name, bool active) {
    if (active) {
        if (m_active.contains(name)) {
            return;
        }
        m_active.insert(name);
    } else {
        const bool wasHeld = m_active.remove(name);
        const bool hadPulse = m_pulses.remove(name);
        if (!wasHeld && !hadPulse) {
            return;
        }
    }
    updateTimer();
    update();
}

bool WireOverlay::isActive(const QString& name) const {
    if (m_active.contains(name)) {
        return true;
    }
    const auto it = m_pulses.constFind(name);
    return it != m_pulses.constEnd() && nowMs() - it.value().started < it.value().ms;
}

bool WireOverlay::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Resize || event->type() == QEvent::Move ||
        event->type() == QEvent::Show || event->type() == QEvent::LayoutRequest) {
        if (watched == m_stage && m_stage) {
            setGeometry(m_stage->rect());
            raise();
        }
        update();
    }
    return QWidget::eventFilter(watched, event);
}

QList<WireOverlay::WirePath> WireOverlay::visibleWirePaths() const {
    QList<WirePath> result;
    if (!m_stage || !m_board || !m_board->isVisible()) {
        return result;
    }
    const QPoint boardPos = m_board->mapTo(m_stage, QPoint(0, 0));
    const QSize boardSize = m_board->size();
    if (boardSize.isEmpty()) {
        return result;
    }
    struct VisibleWire {
        const Wire* wire = nullptr;
        QRect cardRect;
        QRect visibleCard;
    };
    QList<VisibleWire> visibleWires;
    int leftCount = 0;
    int rightCount = 0;
    for (const Wire& wire : m_wires) {
        if (!wire.card || !wire.card->isVisible()) {
            continue;
        }
        const QSize cardSize = wire.card->size();
        if (cardSize.isEmpty()) {
            continue;
        }
        const QPoint cardPos = wire.card->mapTo(m_stage, QPoint(0, 0));
        const QRect cardRect(cardPos, cardSize);
        QRect clipRect = rect();
        if (wire.clip) {
            clipRect = QRect(wire.clip->mapTo(m_stage, QPoint(0, 0)), wire.clip->size());
        }
        const QRect visibleCard = cardRect.intersected(clipRect);
        if (visibleCard.isEmpty()) {
            continue;
        }
        visibleWires.append({&wire, cardRect, visibleCard});
        if (wire.left) {
            ++leftCount;
        } else {
            ++rightCount;
        }
    }

    int leftSeen = 0;
    int rightSeen = 0;
    for (const VisibleWire& item : visibleWires) {
        const Wire& wire = *item.wire;
        const int index = wire.left ? leftSeen++ : rightSeen++;
        const int count = wire.left ? leftCount : rightCount;
        const double boardFraction = 0.2 + (0.6 * (index + 0.5)) / count;
        const double x1 = wire.left ? item.cardRect.x() + item.cardRect.width()
                                     : item.cardRect.x();
        const double y1 = item.visibleCard.top() + item.visibleCard.height() * 0.5;
        const double x2 = wire.left ? boardPos.x() : boardPos.x() + boardSize.width();
        const double y2 = boardPos.y() + boardSize.height() * boardFraction;
        const double mid = (x1 + x2) / 2.0;

        QPainterPath path(QPointF(x1, y1));
        path.cubicTo(QPointF(mid, y1), QPointF(mid, y2), QPointF(x2, y2));
        WirePath itemPath;
        itemPath.wire = &wire;
        itemPath.path = path;
        itemPath.bounds = path.boundingRect()
                              .adjusted(-4.0, -4.0, 4.0, 4.0)
                              .toAlignedRect()
                              .intersected(rect());
        result.append(itemPath);
    }
    return result;
}

QRect WireOverlay::animatedBounds() const {
    QRect bounds;
    if (!m_stage || !m_board || !m_board->isVisible()) {
        return bounds;
    }
    const qint64 now = nowMs();
    const QList<WirePath> paths = visibleWirePaths();
    for (const WirePath& item : paths) {
        if (!item.wire) {
            continue;
        }
        bool active = m_active.contains(item.wire->name);
        if (!active) {
            const auto it = m_pulses.constFind(item.wire->name);
            active = it != m_pulses.constEnd() && now - it.value().started < it.value().ms;
        }
        if (active && !item.bounds.isEmpty()) {
            bounds = bounds.isNull() ? item.bounds : bounds.united(item.bounds);
        }
    }
    return bounds;
}

void WireOverlay::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    if (!m_stage || !m_board || !m_board->isVisible()) {
        return;
    }
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const qint64 now = nowMs();
    const QList<WirePath> paths = visibleWirePaths();
    for (const WirePath& item : paths) {
        if (!item.wire) {
            continue;
        }
        const Wire& wire = *item.wire;
        const auto it = m_pulses.constFind(wire.name);
        const bool active = m_active.contains(wire.name) ||
            (it != m_pulses.constEnd() && now - it.value().started < it.value().ms);
        QPen pen(QColor(active ? Theme::kAccent : Theme::kLine));
        pen.setWidthF(kPenWidth);
        pen.setCapStyle(Qt::FlatCap);
        if (active) {
            // Same look as the web page: 5 px dash, 7 px gap, one 12 px step
            // each 500 ms. Qt measures the pattern and offset in pen widths.
            pen.setStyle(Qt::CustomDashLine);
            pen.setDashPattern({kDashOnPx / kPenWidth, kDashOffPx / kPenWidth});
            const double cycle = double(now % kFlowPeriodMs) / kFlowPeriodMs;
            pen.setDashOffset(-cycle * ((kDashOnPx + kDashOffPx) / kPenWidth));
        }
        painter.strokePath(item.path, pen);
    }
}
