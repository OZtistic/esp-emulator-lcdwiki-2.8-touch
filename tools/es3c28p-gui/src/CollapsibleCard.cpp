#include "CollapsibleCard.hpp"

#include <QColor>
#include <QCoreApplication>
#include <QEvent>
#include <QFocusEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>
#include <QVBoxLayout>

#include "Theme.hpp"

class ChevronButton : public QToolButton {
public:
    explicit ChevronButton(QWidget* parent = nullptr) : QToolButton(parent) {
        setCursor(Qt::PointingHandCursor);
        setFixedSize(24, 20);
        setFocusPolicy(Qt::NoFocus);
    }

    void setUp(bool up) {
        m_up = up;
        update();
    }

protected:
    void paintEvent(QPaintEvent* event) override {
        Q_UNUSED(event);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QColor color(underMouse() ? QString::fromLatin1(Theme::kAccent)
                                        : QStringLiteral("#8a8fa1"));
        QPen pen(color);
        pen.setWidthF(1.6);
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        painter.setPen(pen);

        const QPointF center = QRectF(rect()).center();
        const double halfWidth = 4.5;
        const double halfHeight = 2.6;
        const double tip = m_up ? -halfHeight : halfHeight;
        QPainterPath path(QPointF(center.x() - halfWidth, center.y() - tip));
        path.lineTo(QPointF(center.x(), center.y() + tip));
        path.lineTo(QPointF(center.x() + halfWidth, center.y() - tip));
        painter.drawPath(path);
    }

private:
    bool m_up = false;
};

// One-line summary shown while a card is closed. Long text is cut with "..."
// and the full text stays in the tooltip.
class SummaryLabel : public QLabel {
public:
    explicit SummaryLabel(QWidget* parent = nullptr) : QLabel(parent) {
        setWordWrap(false);
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        setMinimumWidth(0);
    }

    void setSummary(const QString& text) {
        m_fullText = text;
        setToolTip(text);
        updateElided();
    }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QLabel::resizeEvent(event);
        updateElided();
    }

private:
    void updateElided() {
        const int available = width();
        const QString shown = available > 0
            ? fontMetrics().elidedText(m_fullText, Qt::ElideRight, available)
            : m_fullText;
        if (QLabel::text() != shown) {
            QLabel::setText(shown);
        }
    }

    QString m_fullText;
};

CollapsibleCard::CollapsibleCard(const QString& title, const QString& subtitle,
                                 QWidget* parent)
    : QWidget(parent) {
    setProperty("card", true);
    setAttribute(Qt::WA_StyledBackground, true);
    setMinimumWidth(240);
    setMaximumWidth(292);
    // Keep at least the full size hint height so a card cannot be squeezed;
    // the column scrolls instead when expanded cards make it taller.
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    setFocusPolicy(Qt::ClickFocus);

    m_root = new QVBoxLayout(this);
    m_root->setContentsMargins(13, 11, 13, 10);
    m_root->setSpacing(8);

    QHBoxLayout* heading = new QHBoxLayout();
    heading->setSpacing(8);
    QLabel* titleLabel = new QLabel(title, this);
    titleLabel->setProperty("cardTitle", true);
    titleLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    QLabel* subtitleLabel = new QLabel(subtitle, this);
    subtitleLabel->setProperty("cardSub", true);
    subtitleLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    heading->addWidget(titleLabel);
    heading->addStretch(1);
    heading->addWidget(subtitleLabel);
    m_root->addLayout(heading);

    m_summary = new SummaryLabel(this);
    m_summary->setObjectName(QStringLiteral("CardSummary"));
    m_summary->setProperty("cardSummary", true);
    m_summary->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_root->addWidget(m_summary);
    setSummary(tr("Press Start"));

    m_body = new QWidget(this);
    m_bodyLayout = new QVBoxLayout(m_body);
    m_bodyLayout->setContentsMargins(0, 0, 0, 0);
    m_bodyLayout->setSpacing(8);
    m_root->addWidget(m_body);

    QHBoxLayout* footer = new QHBoxLayout();
    footer->setContentsMargins(0, 0, 0, 0);
    footer->addStretch(1);
    m_chevron = new ChevronButton(this);
    m_chevron->setObjectName(QStringLiteral("CardChevron"));
    footer->addWidget(m_chevron);
    m_root->addLayout(footer);

    connect(m_chevron, &QToolButton::clicked, this, &CollapsibleCard::toggleExpanded);
    setExpanded(false);
}

void CollapsibleCard::setSummary(const QString& text) {
    m_summary->setSummary(text);
}

bool CollapsibleCard::hasHeightForWidth() const {
    return false;
}

QSize CollapsibleCard::minimumSizeHint() const {
    return sizeHint();
}

void CollapsibleCard::setExpanded(bool expanded) {
    if (m_expanded == expanded && m_body->isHidden() == !expanded) {
        return;
    }
    m_expanded = expanded;
    m_body->setVisible(expanded);
    m_summary->setVisible(!expanded);
    if (expanded) {
        m_root->setContentsMargins(13, 11, 13, 10);
        m_root->setSpacing(8);
    } else {
        m_root->setContentsMargins(13, 7, 13, 6);
        m_root->setSpacing(3);
    }
    m_chevron->setUp(expanded);
    m_chevron->setToolTip(expanded ? tr("Collapse card") : tr("Expand card"));
    updateGeometry();
}

void CollapsibleCard::toggleExpanded() {
    const bool collapsing = m_expanded;
    setExpanded(!m_expanded);
    scrollColumn(collapsing);
}

void CollapsibleCard::focusInEvent(QFocusEvent* event) {
    QWidget::focusInEvent(event);
    scrollColumn(false);
}

void CollapsibleCard::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        setFocus(Qt::MouseFocusReason);
        scrollColumn(false);
    }
    QWidget::mousePressEvent(event);
}

void CollapsibleCard::scrollColumn(bool resetToTop) {
    QWidget* ancestor = parentWidget();
    QScrollArea* area = nullptr;
    while (ancestor) {
        area = qobject_cast<QScrollArea*>(ancestor);
        if (area) {
            break;
        }
        ancestor = ancestor->parentWidget();
    }
    if (!area || !area->widget()) {
        return;
    }
    QWidget* content = area->widget();
    QLayout* contentLayout = content->layout();
    m_bodyLayout->activate();
    if (QLayout* cardLayout = layout()) {
        cardLayout->activate();
    }
    if (contentLayout) {
        contentLayout->activate();
    }
    const auto flushLayouts = [&] {
        QCoreApplication::sendPostedEvents(this, QEvent::LayoutRequest);
        QCoreApplication::sendPostedEvents(m_body, QEvent::LayoutRequest);
        QCoreApplication::sendPostedEvents(content, QEvent::LayoutRequest);
        QCoreApplication::sendPostedEvents(area->viewport(), QEvent::LayoutRequest);
        QCoreApplication::sendPostedEvents(area, QEvent::LayoutRequest);
    };
    flushLayouts();
    const bool alignCard = !resetToTop && m_expanded;
    if (contentLayout) {
        const QMargins margins = contentLayout->contentsMargins();
        int bottomMargin = margins.bottom();
        // Layout flush can change the card height. Repeat until the margin
        // matches the settled height, with a small bound against loops.
        for (int pass = 0; pass < 4; ++pass) {
            flushLayouts();
            const int target = alignCard
                ? qMax(0, area->viewport()->height() - height()) : 0;
            if (target == bottomMargin) {
                break;
            }
            contentLayout->setContentsMargins(margins.left(), margins.top(),
                                              margins.right(), target);
            contentLayout->activate();
            bottomMargin = target;
        }
    }
    flushLayouts();
    const int cardTop = mapTo(content, QPoint(0, 0)).y();
    area->verticalScrollBar()->setValue(resetToTop ? 0 : cardTop);
}
