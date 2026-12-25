#include "LedDock.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

LedDock::LedDock(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("LedDock"));
    setProperty("card", true);
    setAttribute(Qt::WA_StyledBackground, true);
    setMinimumWidth(240);
    setMaximumWidth(292);

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(13, 11, 13, 13);
    layout->setSpacing(8);

    QHBoxLayout* heading = new QHBoxLayout();
    QLabel* title = new QLabel(tr("LED"), this);
    title->setProperty("cardTitle", true);
    QLabel* subtitle = new QLabel(tr("WS2812 · GPIO 42"), this);
    subtitle->setProperty("cardSub", true);
    heading->addWidget(title);
    heading->addStretch(1);
    heading->addWidget(subtitle);
    layout->addLayout(heading);

    m_emptyLabel = new QLabel(tr("Press Start to run the demo."), this);
    m_emptyLabel->setWordWrap(true);
    m_emptyLabel->setProperty("muted", true);
    layout->addWidget(m_emptyLabel);

    m_details = new QWidget(this);
    QVBoxLayout* detailsLayout = new QVBoxLayout(m_details);
    detailsLayout->setContentsMargins(0, 0, 0, 0);
    detailsLayout->setSpacing(6);

    m_stateLabel = new QLabel(m_details);
    m_stateLabel->setToolTip(tr("LED state: no frame, no pixels, or set."));
    detailsLayout->addWidget(m_stateLabel);

    QHBoxLayout* colorRow = new QHBoxLayout();
    colorRow->setSpacing(8);
    m_swatch = new QLabel(m_details);
    m_swatch->setFixedSize(22, 22);
    m_swatch->setToolTip(tr("Latest LED color."));
    m_colorLabel = new QLabel(m_details);
    m_colorLabel->setToolTip(tr("Latest LED color as #rrggbb."));
    colorRow->addWidget(m_swatch);
    colorRow->addWidget(m_colorLabel, 1);
    detailsLayout->addLayout(colorRow);

    m_framesLabel = new QLabel(m_details);
    m_pixelsLabel = new QLabel(m_details);
    detailsLayout->addWidget(m_framesLabel);
    detailsLayout->addWidget(m_pixelsLabel);

    layout->addWidget(m_details);
    layout->addStretch(1);

    reset();
}

void LedDock::reset() {
    m_details->setVisible(false);
    m_emptyLabel->setVisible(true);
    m_stateLabel->setText(tr("State: -"));
    setColor({});
    m_framesLabel->setText(tr("Frames: -"));
    m_pixelsLabel->setText(tr("Pixels: -"));
}

void LedDock::setColor(const QString& color) {
    const QString swatchColor = color.isEmpty() ? QStringLiteral("#303030") : color;
    m_swatch->setStyleSheet(
        QStringLiteral("background-color: %1; border: 1px solid #707070; border-radius: 4px;")
            .arg(swatchColor));
    m_colorLabel->setText(color.isEmpty() ? tr("Color: -") : tr("Color: %1").arg(color));
}

void LedDock::setState(const LedState& state) {
    m_details->setVisible(true);
    m_emptyLabel->setVisible(false);
    if (state.frames == 0) {
        m_stateLabel->setText(tr("State: no frame"));
    } else if (state.pixels == 0) {
        m_stateLabel->setText(tr("State: no pixels"));
    } else {
        m_stateLabel->setText(tr("State: set"));
    }
    m_framesLabel->setText(tr("Frames: %1").arg(state.frames));
    m_pixelsLabel->setText(tr("Pixels: %1").arg(state.pixels));
    setColor(state.colors.value(0));
}
