#include "LedDock.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

LedDock::LedDock(QWidget* parent)
    : CollapsibleCard(tr("LED"), tr("WS2812 · GPIO 42"), parent) {
    setObjectName(QStringLiteral("LedDock"));
    QVBoxLayout* layout = bodyLayout();

    m_emptyLabel = new QLabel(tr("Press Start to run the firmware."), this);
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

    reset();
}

void LedDock::reset() {
    m_details->setVisible(false);
    m_emptyLabel->setVisible(true);
    m_stateLabel->setText(tr("State: -"));
    setColor({});
    m_framesLabel->setText(tr("Frames: -"));
    m_pixelsLabel->setText(tr("Pixels: -"));
    setSummary(tr("Press Start"));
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
    QString stateText;
    if (state.frames == 0) {
        stateText = tr("no frame");
    } else if (state.pixels == 0) {
        stateText = tr("no pixels");
    } else {
        stateText = tr("set");
    }
    m_stateLabel->setText(tr("State: %1").arg(stateText));
    m_framesLabel->setText(tr("Frames: %1").arg(state.frames));
    m_pixelsLabel->setText(tr("Pixels: %1").arg(state.pixels));
    const QString color = state.colors.value(0);
    setColor(color);
    setSummary(tr("%1 · %2 · frames %3")
                   .arg(stateText, color.isEmpty() ? QStringLiteral("-") : color)
                   .arg(state.frames));
}
