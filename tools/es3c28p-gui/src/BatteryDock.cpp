#include "BatteryDock.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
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
    m_dropLabel = new QLabel(tr("Drop: -"), panel);
    m_setLabel = new QLabel(panel);
    QHBoxLayout* readingRow = new QHBoxLayout();
    readingRow->addWidget(m_batteryLabel);
    readingRow->addStretch(1);
    readingRow->addWidget(m_adcLabel);
    layout->addLayout(readingRow);
    QHBoxLayout* dropRow = new QHBoxLayout();
    dropRow->addWidget(m_dropLabel);
    dropRow->addStretch(1);
    dropRow->addWidget(m_setLabel);
    layout->addLayout(dropRow);

    m_slider = new QSlider(Qt::Horizontal, panel);
    m_slider->setObjectName(QStringLiteral("BatteryVoltageSlider"));
    m_slider->setRange(kMinMv, kMaxMv);
    m_slider->setSingleStep(10);
    m_slider->setPageStep(100);
    m_slider->setValue(kDefaultMv);
    m_slider->setTickPosition(QSlider::TicksBelow);
    m_slider->setTickInterval(200);
    m_slider->setToolTip(tr("Cell rest voltage (3.00 to 4.20 V)"));
    layout->addWidget(m_slider);

    QHBoxLayout* presets = new QHBoxLayout();
    m_idleButton = new QPushButton(tr("Idle 40 mA"), panel);
    m_idleButton->setObjectName(QStringLiteral("BatteryIdleButton"));
    m_idleButton->setAutoDefault(false);
    m_wifiButton = new QPushButton(tr("Wi-Fi TX 355 mA"), panel);
    m_wifiButton->setObjectName(QStringLiteral("BatteryWifiTxButton"));
    m_wifiButton->setAutoDefault(false);
    presets->addWidget(m_idleButton);
    presets->addWidget(m_wifiButton);
    layout->addLayout(presets);

    m_loadLabel = new QLabel(panel);
    layout->addWidget(m_loadLabel);

    m_loadSlider = new QSlider(Qt::Horizontal, panel);
    m_loadSlider->setObjectName(QStringLiteral("BatteryLoadSlider"));
    m_loadSlider->setRange(0, kMaxLoadMa);
    m_loadSlider->setSingleStep(5);
    m_loadSlider->setPageStep(50);
    m_loadSlider->setValue(0);
    m_loadSlider->setTickPosition(QSlider::TicksBelow);
    m_loadSlider->setTickInterval(100);
    m_loadSlider->setToolTip(tr("Load current (0 to 400 mA)"));
    layout->addWidget(m_loadSlider);

    QHBoxLayout* resistanceRow = new QHBoxLayout();
    resistanceRow->addWidget(new QLabel(tr("Internal resistance"), panel));
    resistanceRow->addStretch(1);
    m_resistanceBox = new QSpinBox(panel);
    m_resistanceBox->setObjectName(QStringLiteral("BatteryResistanceBox"));
    m_resistanceBox->setRange(0, kMaxResistanceMohm);
    m_resistanceBox->setSingleStep(10);
    m_resistanceBox->setValue(kDefaultResistanceMohm);
    m_resistanceBox->setSuffix(tr(" mOhm"));
    resistanceRow->addWidget(m_resistanceBox);
    layout->addLayout(resistanceRow);

    layout->addWidget(new QLabel(tr("Recent samples (battery / ADC)"), panel));
    m_samples = new QListWidget(panel);
    m_samples->setMaximumHeight(110);
    m_samples->setFocusPolicy(Qt::NoFocus);
    m_samples->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layout->addWidget(m_samples);
    layout->addStretch(1);
    setWidget(panel);

    const auto makeSendTimer = [this](auto send) {
        QTimer* timer = new QTimer(this);
        timer->setSingleShot(true);
        timer->setInterval(120);
        connect(timer, &QTimer::timeout, this, send);
        return timer;
    };
    m_sendTimer = makeSendTimer([this] { emit voltageRequested(m_slider->value()); });
    m_loadTimer = makeSendTimer([this] { emit loadRequested(m_loadSlider->value()); });
    m_resistanceTimer =
        makeSendTimer([this] { emit resistanceRequested(m_resistanceBox->value()); });

    connect(m_slider, &QSlider::valueChanged, this, &BatteryDock::onSliderChanged);
    connect(m_loadSlider, &QSlider::valueChanged, this, [this](int ma) {
        m_loadLabel->setText(tr("Load: %1 mA").arg(ma));
        if (m_loadSlider->isEnabled()) {
            m_loadTimer->start();
        }
    });
    connect(m_resistanceBox, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int) {
                if (m_resistanceBox->isEnabled()) {
                    m_resistanceTimer->start();
                }
            });
    connect(m_idleButton, &QPushButton::clicked, this, [this] {
        m_loadSlider->setValue(kIdleLoadMa);
    });
    connect(m_wifiButton, &QPushButton::clicked, this, [this] {
        m_loadSlider->setValue(kWifiTxLoadMa);
    });

    setConnected(false);
    onSliderChanged(m_slider->value());
    m_loadLabel->setText(tr("Load: %1 mA").arg(m_loadSlider->value()));
}

void BatteryDock::onSliderChanged(int mv) {
    m_restMv = mv;
    m_setLabel->setText(tr("Rest: %1 V (%2 mV)")
                            .arg(QString::number(mv / 1000.0, 'f', 2))
                            .arg(mv));
    if (m_slider->isEnabled()) {
        m_sendTimer->start();
    }
}

void BatteryDock::setConnected(bool connected) {
    m_slider->setEnabled(connected);
    m_loadSlider->setEnabled(connected);
    m_resistanceBox->setEnabled(connected);
    m_idleButton->setEnabled(connected);
    m_wifiButton->setEnabled(connected);
    if (!connected) {
        m_sendTimer->stop();
        m_loadTimer->stop();
        m_resistanceTimer->stop();
        m_batteryLabel->setText(tr("Battery: -"));
        m_adcLabel->setText(tr("ADC: -"));
        m_dropLabel->setText(tr("Drop: -"));
        m_samples->clear();
        m_lastBatteryMv = -1;
        m_lastAdcMv = -1;
        m_lastDropMv = -1;
    }
}

void BatteryDock::reset() {
    setConnected(false);
    m_slider->setValue(kDefaultMv);
    m_loadSlider->setValue(0);
    m_resistanceBox->setValue(kDefaultResistanceMohm);
}

void BatteryDock::setReadback(const BatteryReading& reading) {
    if (reading.batteryMv == m_lastBatteryMv && reading.adcMv == m_lastAdcMv &&
        reading.dropMv == m_lastDropMv) {
        return;
    }
    m_lastBatteryMv = reading.batteryMv;
    m_lastAdcMv = reading.adcMv;
    m_lastDropMv = reading.dropMv;
    m_batteryLabel->setText(tr("Battery: %1 mV").arg(reading.batteryMv));
    m_adcLabel->setText(tr("ADC: %1 mV").arg(reading.adcMv));
    m_dropLabel->setText(tr("Drop: %1 mV").arg(reading.dropMv));
    if (reading.ocvMv > 0 && reading.ocvMv != m_restMv) {
        m_restMv = reading.ocvMv;
        m_setLabel->setText(tr("Rest: %1 V (%2 mV)")
                                .arg(QString::number(m_restMv / 1000.0, 'f', 2))
                                .arg(m_restMv));
    }
    // Move the slider to the loaded terminal voltage. The blocker stops this
    // move from sending the loaded value back as a new rest voltage.
    if (m_slider->isEnabled() && !m_slider->isSliderDown() &&
        m_slider->value() != reading.batteryMv) {
        const QSignalBlocker blocker(m_slider);
        m_slider->setValue(reading.batteryMv);
    }
    const QString sample =
        QStringLiteral("%1  %2 / %3 mV")
            .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")))
            .arg(reading.batteryMv)
            .arg(reading.adcMv);
    m_samples->insertItem(0, sample);
    while (m_samples->count() > kMaxSamples) {
        delete m_samples->takeItem(m_samples->count() - 1);
    }
}
