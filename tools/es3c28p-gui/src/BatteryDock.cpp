#include "BatteryDock.hpp"

#include <QComboBox>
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
#include <QtGlobal>

namespace {

struct BatteryModel {
    const char* label;
    int mv;
    int mohm;
};

constexpr BatteryModel kBatteryModels[] = {
    {QT_TR_NOOP("1S Li-ion 3.7 V"), 3700, 150},
    {QT_TR_NOOP("1S Li-ion 4.2 V"), 4200, 150},
    {QT_TR_NOOP("1S Li-ion 3.0 V"), 3000, 150},
    {QT_TR_NOOP("1S Li-ion 500 mOhm"), 3700, 500},
};

constexpr int kModelCount = int(sizeof(kBatteryModels) / sizeof(kBatteryModels[0]));

constexpr int kSagLoadSteps[] = {40, 160, 355};
constexpr int kSagStepCount = int(sizeof(kSagLoadSteps) / sizeof(kSagLoadSteps[0]));
constexpr int kSagStepMs = 80;
constexpr int kSagTimeoutMs = 2000;

// The preset index for this rest voltage and resistance, or Custom.
int modelIndexFor(int mv, int mohm) {
    for (int i = 0; i < kModelCount; ++i) {
        if (kBatteryModels[i].mv == mv && kBatteryModels[i].mohm == mohm) {
            return i;
        }
    }
    return kModelCount;
}

} // namespace

BatteryDock::BatteryDock(QWidget* parent)
    : CollapsibleCard(tr("Battery"), tr("ADC · GPIO 9"), parent) {
    setObjectName(QStringLiteral("BatteryDock"));
    QVBoxLayout* layout = bodyLayout();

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

    QHBoxLayout* powerRow = new QHBoxLayout();
    QLabel* powerLabel = new QLabel(tr("Power"), m_details);
    powerLabel->setProperty("muted", true);
    m_powerBox = new QComboBox(m_details);
    m_powerBox->setObjectName(QStringLiteral("BatteryPowerBox"));
    m_powerBox->addItems({tr("USB powered"), tr("Battery")});
    m_powerBox->setToolTip(tr("Power source. USB powered supplies the load, so the battery has no load drop. Battery makes the cell carry the load."));
    powerRow->addWidget(powerLabel);
    powerRow->addWidget(m_powerBox, 1);
    detailsLayout->addLayout(powerRow);

    QHBoxLayout* modelRow = new QHBoxLayout();
    QLabel* modelLabel = new QLabel(tr("Battery model"), m_details);
    modelLabel->setProperty("muted", true);
    m_modelBox = new QComboBox(m_details);
    m_modelBox->setObjectName(QStringLiteral("BatteryModelBox"));
    for (const BatteryModel& model : kBatteryModels) {
        m_modelBox->addItem(tr(model.label));
    }
    m_modelBox->addItem(tr("Custom"));
    m_modelBox->setToolTip(tr("Battery model preset. Sets rest voltage and internal resistance. The selector follows reported values and shows Custom when they do not match a preset."));
    modelRow->addWidget(modelLabel);
    modelRow->addWidget(m_modelBox, 1);
    detailsLayout->addLayout(modelRow);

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
    m_loadLabel->setToolTip(tr("System load current. The battery carries it when Power is Battery."));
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
    m_resistanceBox->setValue(kBatteryModels[0].mohm);
    m_resistanceBox->setSuffix(tr(" mOhm"));
    m_resistanceBox->setToolTip(tr("Internal cell resistance (0 to 500 mOhm)."));
    resistanceRow->addWidget(m_resistanceBox);
    detailsLayout->addLayout(resistanceRow);

    m_sagButton = new QPushButton(tr("Run sag test"), m_details);
    m_sagButton->setObjectName(QStringLiteral("BatterySagTestButton"));
    m_sagButton->setProperty("small", true);
    m_sagButton->setAutoDefault(false);
    m_sagButton->setToolTip(tr("Apply 40, 160, and 355 mA load steps on Battery power with the selected model. Shows the measured voltage drop and internal resistance."));
    detailsLayout->addWidget(m_sagButton);
    m_sagLabel = new QLabel(tr("Sag test: not run"), m_details);
    m_sagLabel->setObjectName(QStringLiteral("BatterySagResult"));
    m_sagLabel->setWordWrap(true);
    m_sagLabel->setProperty("muted", true);
    m_sagLabel->setToolTip(tr("Measured voltage drop and internal resistance from the last sag test."));
    detailsLayout->addWidget(m_sagLabel);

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

    const auto makeSendTimer = [this](auto send) {
        QTimer* timer = new QTimer(this);
        timer->setSingleShot(true);
        timer->setInterval(120);
        connect(timer, &QTimer::timeout, this, send);
        return timer;
    };
    m_sendTimer = makeSendTimer([this] { emit voltageRequested(m_restMv); });
    m_loadTimer = makeSendTimer([this] { emit loadRequested(m_loadSlider->value()); });
    m_resistanceTimer =
        makeSendTimer([this] { emit resistanceRequested(m_resistanceBox->value()); });
    m_sagTimer = new QTimer(this);
    m_sagTimer->setSingleShot(true);
    m_sagTimer->setInterval(kSagStepMs);
    connect(m_sagTimer, &QTimer::timeout, this, &BatteryDock::onSagStepTimeout);
    m_sagTimeoutTimer = new QTimer(this);
    m_sagTimeoutTimer->setSingleShot(true);
    m_sagTimeoutTimer->setInterval(kSagTimeoutMs);
    connect(m_sagTimeoutTimer, &QTimer::timeout, this, &BatteryDock::onSagTestTimeout);

    connect(m_powerBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int index) {
                updateSummary();
                emit powerRequested(index == 0);
            });
    connect(m_modelBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int index) {
                if (index < 0 || index >= m_modelBox->count() - 1) {
                    return;
                }
                const BatteryModel& model = kBatteryModels[index];
                m_applyingModel = true;
                m_slider->setValue(model.mv);
                m_resistanceBox->setValue(model.mohm);
                m_applyingModel = false;
            });
    connect(m_slider, &QSlider::valueChanged, this, &BatteryDock::onSliderChanged);
    connect(m_loadSlider, &QSlider::valueChanged, this, [this](int ma) {
        m_loadLabel->setText(tr("Load: %1 mA").arg(ma));
        updateSummary();
        if (m_loadSlider->isEnabled()) {
            m_loadTimer->start();
        }
    });
    connect(m_resistanceBox, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int) {
                if (!m_applyingModel) {
                    setModelCustom();
                }
                if (m_resistanceBox->isEnabled()) {
                    m_modelPending = true;
                    m_resistanceTimer->start();
                }
            });
    connect(m_idleButton, &QPushButton::clicked, this, [this] {
        m_loadSlider->setValue(kIdleLoadMa);
    });
    connect(m_wifiButton, &QPushButton::clicked, this, [this] {
        m_loadSlider->setValue(kWifiTxLoadMa);
    });
    connect(m_sagButton, &QPushButton::clicked, this, &BatteryDock::startSagTest);

    setConnected(false);
    m_applyingModel = true;
    onSliderChanged(m_slider->value());
    m_loadLabel->setText(tr("Load: %1 mA").arg(m_loadSlider->value()));
    m_applyingModel = false;
}

bool BatteryDock::usbPowered() const {
    return !m_powerBox || m_powerBox->currentIndex() == 0;
}

int BatteryDock::loadMa() const {
    return m_loadSlider ? m_loadSlider->value() : 0;
}

int BatteryDock::restMv() const {
    return m_restMv;
}

int BatteryDock::resistanceMOhm() const {
    return m_resistanceBox ? m_resistanceBox->value() : kBatteryModels[0].mohm;
}

void BatteryDock::updateSummary() {
    if (m_lastBatteryMv < 0 || m_lastAdcMv < 0) {
        return;
    }
    const QString source = m_powerBox->currentIndex() == 1 ? tr("Battery") : tr("USB power");
    setSummary(tr("%1 · %2 mV · ADC %3 mV · %4 mA")
                   .arg(source)
                   .arg(m_lastBatteryMv)
                   .arg(m_lastAdcMv)
                   .arg(m_loadSlider->value()));
}

void BatteryDock::setModelCustom() {
    const int customIndex = m_modelBox->count() - 1;
    if (m_modelBox->currentIndex() == customIndex) {
        return;
    }
    const QSignalBlocker blocker(m_modelBox);
    m_modelBox->setCurrentIndex(customIndex);
}

void BatteryDock::syncModelSelection() {
    if (!m_modelBox || !m_resistanceBox) {
        return;
    }
    const int index = modelIndexFor(m_restMv, m_resistanceBox->value());
    if (m_modelBox->currentIndex() != index) {
        const QSignalBlocker blocker(m_modelBox);
        m_modelBox->setCurrentIndex(index);
    }
}

void BatteryDock::updateRestLabel() {
    m_setLabel->setText(tr("Rest: %1 V (%2 mV)")
                            .arg(QString::number(m_restMv / 1000.0, 'f', 2))
                            .arg(m_restMv));
}

void BatteryDock::onSliderChanged(int mv) {
    m_restMv = mv;
    updateRestLabel();
    if (!m_applyingModel) {
        setModelCustom();
    }
    if (m_slider->isEnabled()) {
        m_modelPending = true;
        m_sendTimer->start();
    }
}

void BatteryDock::updateControlsEnabled() {
    const bool enabled = m_connected && !m_sagActive;
    m_powerBox->setEnabled(enabled);
    m_modelBox->setEnabled(enabled);
    m_slider->setEnabled(enabled);
    m_loadSlider->setEnabled(enabled);
    m_resistanceBox->setEnabled(enabled);
    m_idleButton->setEnabled(enabled);
    m_wifiButton->setEnabled(enabled);
    m_sagButton->setEnabled(enabled);
}

void BatteryDock::setConnected(bool connected) {
    m_connected = connected;
    m_details->setVisible(connected);
    m_emptyLabel->setVisible(!connected);
    if (!connected) {
        cancelSagTest();
        m_sendTimer->stop();
        m_loadTimer->stop();
        m_resistanceTimer->stop();
        m_modelPending = false;
        m_batteryLabel->setText(tr("Battery: -"));
        m_adcLabel->setText(tr("ADC: -"));
        m_dropLabel->setText(tr("Drop: -"));
        m_samples->clear();
        m_lastBatteryMv = -1;
        m_lastAdcMv = -1;
        m_lastDropMv = -1;
        setSummary(tr("Press Start"));
    }
    updateControlsEnabled();
}

void BatteryDock::reset() {
    setConnected(false);
    {
        const QSignalBlocker powerBlock(m_powerBox);
        m_powerBox->setCurrentIndex(0);
        const QSignalBlocker modelBlock(m_modelBox);
        m_modelBox->setCurrentIndex(0);
    }
    m_applyingModel = true;
    m_restMv = kBatteryModels[0].mv;
    m_slider->setValue(m_restMv);
    updateRestLabel();
    m_loadSlider->setValue(0);
    m_resistanceBox->setValue(kBatteryModels[0].mohm);
    m_applyingModel = false;
    m_modelPending = false;
    m_sagResults.clear();
    m_sagLabel->setText(tr("Sag test: not run"));
}

void BatteryDock::applySagLoad(int ma) {
    {
        const QSignalBlocker blocker(m_loadSlider);
        m_loadSlider->setValue(ma);
    }
    m_loadLabel->setText(tr("Load: %1 mA").arg(ma));
    updateSummary();
    emit loadRequested(ma);
}

void BatteryDock::updateSagRunningLabel() {
    const int index = qBound(0, m_sagIndex, kSagStepCount - 1);
    m_sagLabel->setText(tr("Sag test: running %1 mA...").arg(kSagLoadSteps[index]));
}

void BatteryDock::updateSagResultLabel() {
    QString text = tr("Sag test: %1 load steps").arg(m_sagResults.size());
    for (const SagResult& result : m_sagResults) {
        text += QStringLiteral("\n%1 mA: drop %2 mV, %3 mOhm")
                    .arg(result.loadMa)
                    .arg(result.dropMv)
                    .arg(result.resistanceMohm);
    }
    m_sagLabel->setText(text);
}

void BatteryDock::startSagTest() {
    if (!m_connected || m_sagActive) {
        return;
    }
    m_sagActive = true;
    m_sagResults.clear();
    m_sagIndex = 0;
    m_sagSavedLoadMa = m_loadSlider->value();
    m_sagSavedUsbPower = usbPowered();
    m_sendTimer->stop();
    m_loadTimer->stop();
    m_resistanceTimer->stop();
    m_sagTimer->stop();
    m_sagTimeoutTimer->stop();
    m_modelPending = true;
    updateControlsEnabled();
    updateSagRunningLabel();
    // Stop any old load first so old state replies cannot match a test step.
    emit loadRequested(0);
    emit voltageRequested(m_restMv);
    emit resistanceRequested(m_resistanceBox->value());
    {
        const QSignalBlocker blocker(m_powerBox);
        m_powerBox->setCurrentIndex(1);
    }
    updateSummary();
    emit powerRequested(false);
    applySagLoad(kSagLoadSteps[0]);
    m_sagTimeoutTimer->start();
}

void BatteryDock::onSagStepTimeout() {
    if (!m_sagActive) {
        return;
    }
    updateSagRunningLabel();
    applySagLoad(kSagLoadSteps[m_sagIndex]);
}

void BatteryDock::onSagTestTimeout() {
    if (!m_sagActive) {
        return;
    }
    cancelSagTest();
    m_sagLabel->setText(tr("Sag test: timed out"));
}

void BatteryDock::handleSagReading(const BatteryReading& reading) {
    if (!m_sagActive) {
        return;
    }
    const int expectedLoad = kSagLoadSteps[m_sagIndex];
    if (reading.loadMa != expectedLoad) {
        return;
    }
    if (reading.ocvMv > 0 && reading.ocvMv != m_restMv) {
        return;
    }
    if (reading.resistanceMOhm >= 0 &&
        qBound(0, reading.resistanceMOhm, kMaxResistanceMohm) !=
            m_resistanceBox->value()) {
        return;
    }
    const int dropMv =
        reading.ocvMv > 0 ? qMax(0, reading.ocvMv - reading.batteryMv) : reading.dropMv;
    const int resistanceMohm = qRound((dropMv * 1000.0) / expectedLoad);
    m_sagResults.append({expectedLoad, dropMv, resistanceMohm});
    ++m_sagIndex;
    if (m_sagIndex < kSagStepCount) {
        m_sagTimeoutTimer->start();
        updateSagRunningLabel();
        m_sagTimer->start();
    } else {
        finishSagTest();
    }
}

void BatteryDock::restoreSagSelection() {
    {
        const QSignalBlocker blocker(m_loadSlider);
        m_loadSlider->setValue(m_sagSavedLoadMa);
    }
    m_loadLabel->setText(tr("Load: %1 mA").arg(m_sagSavedLoadMa));
    {
        const QSignalBlocker blocker(m_powerBox);
        m_powerBox->setCurrentIndex(m_sagSavedUsbPower ? 0 : 1);
    }
    updateSummary();
}

void BatteryDock::stopSagTest() {
    m_sagTimer->stop();
    m_sagTimeoutTimer->stop();
    m_sagActive = false;
    restoreSagSelection();
    updateControlsEnabled();
    if (m_connected) {
        emit powerRequested(m_sagSavedUsbPower);
        emit loadRequested(m_sagSavedLoadMa);
    }
}

void BatteryDock::finishSagTest() {
    stopSagTest();
    updateSagResultLabel();
}

void BatteryDock::cancelSagTest() {
    if (!m_sagActive) {
        return;
    }
    stopSagTest();
    m_sagResults.clear();
    m_sagLabel->setText(tr("Sag test: stopped"));
}

void BatteryDock::setReadback(const BatteryReading& reading) {
    const bool hasResistance = reading.resistanceMOhm >= 0;
    const int reportedResistance =
        hasResistance ? qBound(0, reading.resistanceMOhm, kMaxResistanceMohm) : 0;
    const bool modelMatches =
        (reading.ocvMv <= 0 || reading.ocvMv == m_restMv) &&
        (!hasResistance || reportedResistance == m_resistanceBox->value());
    if (m_modelPending && modelMatches) {
        m_modelPending = false;
    }
    // Keep the selected model fixed during a sag test. Otherwise a stale
    // reply can overwrite the controls before handleSagReading checks it.
    if (!m_modelPending && !m_sagActive) {
        if (reading.ocvMv > 0 && reading.ocvMv != m_restMv) {
            m_restMv = reading.ocvMv;
            updateRestLabel();
        }
        if (hasResistance && m_resistanceBox->value() != reportedResistance) {
            const QSignalBlocker blocker(m_resistanceBox);
            m_resistanceBox->setValue(reportedResistance);
        }
        syncModelSelection();
    }
    if (reading.batteryMv != m_lastBatteryMv || reading.adcMv != m_lastAdcMv ||
        reading.dropMv != m_lastDropMv) {
        m_lastBatteryMv = reading.batteryMv;
        m_lastAdcMv = reading.adcMv;
        m_lastDropMv = reading.dropMv;
        m_batteryLabel->setText(tr("Battery: %1 mV").arg(reading.batteryMv));
        m_adcLabel->setText(tr("ADC: %1 mV").arg(reading.adcMv));
        m_dropLabel->setText(tr("Drop: %1 mV").arg(reading.dropMv));
        // Move the slider to the loaded terminal voltage. The blocker stops this
        // move from sending the loaded value back as a new rest voltage.
        if (!m_modelPending && m_slider->isEnabled() && !m_slider->isSliderDown() &&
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
    updateSummary();
    if (m_sagActive) {
        handleSagReading(reading);
    }
}
