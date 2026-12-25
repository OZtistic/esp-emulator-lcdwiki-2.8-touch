#pragma once

#include "CollapsibleCard.hpp"
#include "LedState.hpp"

class QLabel;

// LED card: WS2812 state from the firmware: frames, pixels, and color.
class LedDock : public CollapsibleCard {
    Q_OBJECT
public:
    explicit LedDock(QWidget* parent = nullptr);

    void reset();
    void setState(const LedState& state);

private:
    void setColor(const QString& color);

    QLabel* m_stateLabel = nullptr;
    QLabel* m_swatch = nullptr;
    QLabel* m_colorLabel = nullptr;
    QLabel* m_framesLabel = nullptr;
    QLabel* m_pixelsLabel = nullptr;
    QLabel* m_emptyLabel = nullptr;
    QWidget* m_details = nullptr;
};
