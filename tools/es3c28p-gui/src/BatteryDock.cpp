#include "BatteryDock.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QSlider>
#include <QTime>
#include <QTimer>
#include <QVBoxLayout>

BatteryDock::BatteryDock(QWidget* parent) : QDockWidget(tr("Battery"), parent) {
    setObjectName(QStringLiteral("BatteryDock"));
    setAllowedAreas(Qt::AllDockWidgetAreas);
    setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);

    QWidget* panel = new QWidget(this);
    panel->setMinimumWidth(210);
    QVBoxLayout* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(6);

    m_batteryLabel = new QLabel(tr("Battery: -"), panel);
    m_adcLabel = new QLabel(tr("ADC: -"), panel);
    m_setLabel = new QLabel(panel);
    layout->addWidget(m_batteryLabel);
    layout->addWidget(m_adcLabel);
    layout->addWidget(m_setLabel);

    m_slider = new QSlider(Qt::Horizontal, panel);
    m_slider->setRange(kMinMv, kMaxMv);
    m_slider->setSingleStep(10);
    m_slider->setPageStep(100);
    m_slider->setValue(kDefaultMv);
    m_slider->setTickPosition(QSlider::TicksBelow);
    m_slider->setTickInterval(200);
    m_slider->setToolTip(tr("Battery cell voltage (3.00 to 4.20 V)"));
    layout->addWidget(m_slider);

    QHBoxLayout* range = new QHBoxLayout();
    range->addWidget(new QLabel(QStringLiteral("3.0 V"), panel));
    range->addStretch(1);
    range->addWidget(new QLabel(QStringLiteral("4.2 V"), panel));
    layout->addLayout(range);

    layout->addWidget(new QLabel(tr("Recent samples (battery / ADC)"), panel));
    m_samples = new QListWidget(panel);
    m_samples->setMaximumHeight(110);
    m_samples->setFocusPolicy(Qt::NoFocus);
    m_samples->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layout->addWidget(m_samples);
    layout->addStretch(1);
    setWidget(panel);

    m_sendTimer = new QTimer(this);
    m_sendTimer->setSingleShot(true);
    m_sendTimer->setInterval(120);
    connect(m_sendTimer, &QTimer::timeout, this, [this] {
        emit voltageRequested(m_slider->value());
    });
    connect(m_slider, &QSlider::valueChanged, this, &BatteryDock::onSliderChanged);

    setConnected(false);
    onSliderChanged(m_slider->value());
}

void BatteryDock::onSliderChanged(int mv) {
    m_setLabel->setText(tr("Set: %1 V (%2 mV)")
                            .arg(QString::number(mv / 1000.0, 'f', 2))
                            .arg(mv));
    if (m_slider->isEnabled()) {
        m_sendTimer->start();
    }
}

void BatteryDock::setConnected(bool connected) {
    m_slider->setEnabled(connected);
    if (!connected) {
        m_sendTimer->stop();
        m_batteryLabel->setText(tr("Battery: -"));
        m_adcLabel->setText(tr("ADC: -"));
        m_samples->clear();
        m_lastBatteryMv = -1;
        m_lastAdcMv = -1;
    }
}

void BatteryDock::reset() {
    setConnected(false);
    m_slider->setValue(kDefaultMv);
}

void BatteryDock::setReadback(int adcMv, int batteryMv) {
    if (batteryMv == m_lastBatteryMv && adcMv == m_lastAdcMv) {
        return;
    }
    m_lastBatteryMv = batteryMv;
    m_lastAdcMv = adcMv;
    m_batteryLabel->setText(tr("Battery: %1 mV").arg(batteryMv));
    m_adcLabel->setText(tr("ADC: %1 mV").arg(adcMv));
    const QString sample =
        QStringLiteral("%1  %2 / %3 mV")
            .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")))
            .arg(batteryMv)
            .arg(adcMv);
    m_samples->insertItem(0, sample);
    while (m_samples->count() > kMaxSamples) {
        delete m_samples->takeItem(m_samples->count() - 1);
    }
}
