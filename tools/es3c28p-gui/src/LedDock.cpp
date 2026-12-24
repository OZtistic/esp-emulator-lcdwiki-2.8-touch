#include "LedDock.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

LedDock::LedDock(QWidget* parent) : QDockWidget(tr("LED"), parent) {
    setObjectName(QStringLiteral("LedDock"));
    setAllowedAreas(Qt::AllDockWidgetAreas);
    setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);

    QWidget* panel = new QWidget(this);
    panel->setMinimumWidth(210);
    QVBoxLayout* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(6);

    m_emptyLabel = new QLabel(tr("Press Start to see the LED color and frame count."), panel);
    m_emptyLabel->setWordWrap(true);
    layout->addWidget(m_emptyLabel);

    m_details = new QWidget(panel);
    QVBoxLayout* detailsLayout = new QVBoxLayout(m_details);
    detailsLayout->setContentsMargins(0, 0, 0, 0);
    detailsLayout->setSpacing(6);

    m_stateLabel = new QLabel(m_details);
    m_stateLabel->setToolTip(tr("LED state: no frame, no pixels, or set."));
    detailsLayout->addWidget(m_stateLabel);

    QHBoxLayout* colorRow = new QHBoxLayout();
    colorRow->setSpacing(8);
    m_swatch = new QLabel(m_details);
    m_swatch->setFixedSize(26, 26);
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
    setWidget(panel);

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
        QStringLiteral("background-color: %1; border: 1px solid #707070;").arg(swatchColor));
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
