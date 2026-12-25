#include "WireOverlay.hpp"

#include <QDateTime>
#include <QEvent>
#include <QPainter>
#include <QPainterPath>

#include "Theme.hpp"

namespace {
constexpr double kPenWidth = 1.5;
constexpr double kDashOnPx = 5.0;
constexpr double kDashOffPx = 7.0;
constexpr int kFlowPeriodMs = 500;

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
    m_timer.setInterval(16);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        const qint64 now = nowMs();
        for (auto it = m_pulses.begin(); it != m_pulses.end();) {
            if (now - it.value().started >= it.value().ms) {
                it = m_pulses.erase(it);
            } else {
                ++it;
            }
        }
        if (m_pulses.isEmpty()) {
            m_timer.stop();
        }
        update();
    });
}

void WireOverlay::setBoard(QWidget* board) {
    m_board = board;
    if (m_board) {
        m_board->installEventFilter(this);
    }
    raise();
    update();
}

void WireOverlay::addWire(const QString& name, QWidget* card, bool left, double fraction) {
    if (!card) {
        return;
    }
    card->installEventFilter(this);
    m_wires.append({name, card, left, fraction});
    raise();
    update();
}

void WireOverlay::pulse(const QString& name, int ms) {
    for (const Wire& wire : m_wires) {
        if (wire.name == name) {
            m_pulses.insert(name, {nowMs(), ms});
            if (!m_timer.isActive()) {
                m_timer.start();
            }
            update();
            return;
        }
    }
}

bool WireOverlay::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Resize || event->type() == QEvent::Move ||
        event->type() == QEvent::Show) {
        if (watched == m_stage && m_stage) {
            setGeometry(m_stage->rect());
            raise();
        }
        update();
    }
    return QWidget::eventFilter(watched, event);
}

void WireOverlay::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    if (!m_stage || !m_board || !m_board->isVisible()) {
        return;
    }
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QPoint boardPos = m_board->mapTo(m_stage, QPoint(0, 0));
    const QSize boardSize = m_board->size();
    if (boardSize.isEmpty()) {
        return;
    }
    const qint64 now = nowMs();
    for (const Wire& wire : m_wires) {
        if (!wire.card || !wire.card->isVisible()) {
            continue;
        }
        const QSize cardSize = wire.card->size();
        if (cardSize.isEmpty()) {
            continue;
        }
        const QPoint cardPos = wire.card->mapTo(m_stage, QPoint(0, 0));
        const double x1 = wire.left ? cardPos.x() + cardSize.width() : cardPos.x();
        const double y1 = cardPos.y() + cardSize.height() * 0.5;
        const double x2 = wire.left ? boardPos.x() : boardPos.x() + boardSize.width();
        const double y2 = boardPos.y() + boardSize.height() * wire.fraction;
        const double mid = (x1 + x2) / 2.0;

        QPainterPath path(QPointF(x1, y1));
        path.cubicTo(QPointF(mid, y1), QPointF(mid, y2), QPointF(x2, y2));

        const auto it = m_pulses.constFind(wire.name);
        const bool active = it != m_pulses.constEnd() && now - it.value().started < it.value().ms;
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
        painter.strokePath(path, pen);
    }
}
