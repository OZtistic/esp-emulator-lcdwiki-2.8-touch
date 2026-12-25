#pragma once

#include <QWidget>

class QFocusEvent;
class QLabel;
class QMouseEvent;
class QToolButton;
class QVBoxLayout;

class ChevronButton;
class SummaryLabel;

// Base card with a title row, a body that opens from the chevron in the
// bottom-right corner, and a clear, small layout while collapsed.
class CollapsibleCard : public QWidget {
    Q_OBJECT
public:
    explicit CollapsibleCard(const QString& title, const QString& subtitle,
                             QWidget* parent = nullptr);

    QVBoxLayout* bodyLayout() const { return m_bodyLayout; }
    bool isExpanded() const { return m_expanded; }
    bool hasHeightForWidth() const override;
    QSize minimumSizeHint() const override;
    void setSummary(const QString& text);
    void setExpanded(bool expanded);
    void toggleExpanded();

protected:
    void focusInEvent(QFocusEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    void scrollColumn(bool resetToTop);

    QVBoxLayout* m_root = nullptr;
    QVBoxLayout* m_bodyLayout = nullptr;
    QWidget* m_body = nullptr;
    SummaryLabel* m_summary = nullptr;
    ChevronButton* m_chevron = nullptr;
    bool m_expanded = false;
};
