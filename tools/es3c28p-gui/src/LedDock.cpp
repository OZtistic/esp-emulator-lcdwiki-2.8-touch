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

    m_stateLabel = new QLabel(panel);
    layout->addWidget(m_stateLabel);

    QHBoxLayout* colorRow = new QHBoxLayout();
    colorRow->setSpacing(8);
    m_swatch = new QLabel(panel);
    m_swatch->setFixedSize(26, 26);
    m_colorLabel = new QLabel(panel);
    colorRow->addWidget(m_swatch);
    colorRow->addWidget(m_colorLabel, 1);
    layout->addLayout(colorRow);

    m_framesLabel = new QLabel(panel);
    m_pixelsLabel = new QLabel(panel);
    layout->addWidget(m_framesLabel);
    layout->addWidget(m_pixelsLabel);
    layout->addStretch(1);
    setWidget(panel);

    reset();
}

void LedDock::reset() {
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
