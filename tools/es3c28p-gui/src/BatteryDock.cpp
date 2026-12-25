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

BatteryDock::BatteryDock(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("BatteryDock"));
    setProperty("card", true);
    setAttribute(Qt::WA_StyledBackground, true);
    setMinimumWidth(240);
    setMaximumWidth(292);

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(13, 11, 13, 13);
    layout->setSpacing(8);

    QHBoxLayout* heading = new QHBoxLayout();
    QLabel* title = new QLabel(tr("Battery"), this);
    title->setProperty("cardTitle", true);
    QLabel* subtitle = new QLabel(tr("ADC · GPIO 9"), this);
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

    m_batteryLabel = new QLabel(tr("Battery: -"), m_details);
    m_batteryLabel->setToolTip(tr("Battery terminal voltage with the load applied."));
    m_adcLabel = new QLabel(tr("ADC: -"), m_details);
    m_adcLabel->setToolTip(tr("Voltage on the ADC pin. The divider gives half the cell voltage."));
    m_dropLabel = new QLabel(tr("Drop: -"), m_details);
    m_dropLabel->setToolTip(tr("Voltage drop across the internal resistance."));
    m_setLabel = new QLabel(m_details);
    m_setLabel->setToolTip(tr("Cell rest voltage with no load."));
    QHBoxLayout* readingRow = new QHBoxLayout();
    readingRow->addWidget(m_batteryLabel);
    readingRow->addStretch(1);
    readingRow->addWidget(m_adcLabel);
    detailsLayout->addLayout(readingRow);
    QHBoxLayout* dropRow = new QHBoxLayout();
    dropRow->addWidget(m_dropLabel);
    dropRow->addStretch(1);
    dropRow->addWidget(m_setLabel);
    detailsLayout->addLayout(dropRow);

    QLabel* restLabel = new QLabel(tr("Rest"), m_details);
    restLabel->setProperty("muted", true);
    detailsLayout->addWidget(restLabel);
    m_slider = new QSlider(Qt::Horizontal, m_details);
    m_slider->setObjectName(QStringLiteral("BatteryVoltageSlider"));
    m_slider->setRange(kMinMv, kMaxMv);
    m_slider->setSingleStep(10);
    m_slider->setPageStep(100);
    m_slider->setValue(kDefaultMv);
    m_slider->setToolTip(tr("Cell rest voltage (3.00 to 4.20 V)."));
    detailsLayout->addWidget(m_slider);

    QHBoxLayout* presets = new QHBoxLayout();
    m_idleButton = new QPushButton(tr("Idle 40 mA"), m_details);
    m_idleButton->setObjectName(QStringLiteral("BatteryIdleButton"));
    m_idleButton->setProperty("small", true);
    m_idleButton->setAutoDefault(false);
    m_idleButton->setToolTip(tr("Set the load to 40 mA, like the board at idle."));
    m_wifiButton = new QPushButton(tr("Wi-Fi TX 355 mA"), m_details);
    m_wifiButton->setObjectName(QStringLiteral("BatteryWifiTxButton"));
    m_wifiButton->setProperty("small", true);
    m_wifiButton->setAutoDefault(false);
    m_wifiButton->setToolTip(tr("Set the load to 355 mA, like Wi-Fi transmit current."));
    presets->addWidget(m_idleButton);
    presets->addWidget(m_wifiButton);
    detailsLayout->addLayout(presets);

    m_loadLabel = new QLabel(m_details);
    m_loadLabel->setToolTip(tr("Load current drawn from the battery."));
    detailsLayout->addWidget(m_loadLabel);

    m_loadSlider = new QSlider(Qt::Horizontal, m_details);
    m_loadSlider->setObjectName(QStringLiteral("BatteryLoadSlider"));
    m_loadSlider->setRange(0, kMaxLoadMa);
    m_loadSlider->setSingleStep(5);
    m_loadSlider->setPageStep(50);
    m_loadSlider->setValue(0);
    m_loadSlider->setToolTip(tr("Load current (0 to 400 mA)."));
    detailsLayout->addWidget(m_loadSlider);

    QHBoxLayout* resistanceRow = new QHBoxLayout();
    QLabel* resistanceLabel = new QLabel(tr("Internal resistance"), m_details);
    resistanceLabel->setToolTip(tr("Internal cell resistance used for the load voltage drop."));
    resistanceRow->addWidget(resistanceLabel);
    resistanceRow->addStretch(1);
    m_resistanceBox = new QSpinBox(m_details);
    m_resistanceBox->setObjectName(QStringLiteral("BatteryResistanceBox"));
    m_resistanceBox->setRange(0, kMaxResistanceMohm);
    m_resistanceBox->setSingleStep(10);
    m_resistanceBox->setValue(kDefaultResistanceMohm);
    m_resistanceBox->setSuffix(tr(" mOhm"));
    m_resistanceBox->setToolTip(tr("Internal cell resistance (0 to 500 mOhm)."));
    resistanceRow->addWidget(m_resistanceBox);
    detailsLayout->addLayout(resistanceRow);

    QLabel* samplesLabel = new QLabel(tr("Recent samples (battery / ADC)"), m_details);
    samplesLabel->setProperty("muted", true);
    detailsLayout->addWidget(samplesLabel);
    m_samples = new QListWidget(m_details);
    m_samples->setMaximumHeight(110);
    m_samples->setFocusPolicy(Qt::NoFocus);
    m_samples->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_samples->setToolTip(tr("Recent battery and ADC pin voltage samples, newest first."));
    detailsLayout->addWidget(m_samples);

    layout->addWidget(m_details);
    layout->addStretch(1);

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
    m_details->setVisible(connected);
    m_emptyLabel->setVisible(!connected);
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
