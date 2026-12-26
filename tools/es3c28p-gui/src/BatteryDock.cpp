#include "BatteryDock.hpp"

#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStyle>
#include <QStringList>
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

} // namespace

BatteryDock::BatteryDock(QWidget* parent)
    : CollapsibleCard(tr("Battery"), tr("ADC · GPIO 9"), parent) {
    setObjectName(QStringLiteral("BatteryDock"));
    loadCustomProfiles();
    QVBoxLayout* layout = bodyLayout();

    m_emptyLabel = new QLabel(tr("Press Start to run the firmware."), this);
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

    m_statusLabel = new QLabel(tr("Status: -"), m_details);
    m_statusLabel->setObjectName(QStringLiteral("BatteryStatus"));
    m_statusLabel->setToolTip(
        tr("Battery health: warning at 3.30 V or lower, or 100 mV or more drop; "
           "fault at 3.00 V or lower, or 150 mV or more drop."));
    detailsLayout->addWidget(m_statusLabel);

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
    rebuildModelBox();
    m_modelBox->setToolTip(tr("Battery model preset or saved profile. Sets rest voltage and internal resistance. The selector follows reported values and shows Custom when they do not match a preset or saved profile."));
    modelRow->addWidget(modelLabel);
    modelRow->addWidget(m_modelBox, 1);
    detailsLayout->addLayout(modelRow);

    QHBoxLayout* profileRow = new QHBoxLayout();
    profileRow->setSpacing(6);
    m_saveProfileButton = new QPushButton(tr("Save profile..."), m_details);
    m_saveProfileButton->setObjectName(QStringLiteral("BatterySaveProfileButton"));
    m_saveProfileButton->setProperty("small", true);
    m_saveProfileButton->setAutoDefault(false);
    m_saveProfileButton->setToolTip(tr("Save the current rest voltage and internal resistance as a named profile in settings."));
    m_deleteProfileButton = new QPushButton(tr("Delete profile"), m_details);
    m_deleteProfileButton->setObjectName(QStringLiteral("BatteryDeleteProfileButton"));
    m_deleteProfileButton->setProperty("small", true);
    m_deleteProfileButton->setAutoDefault(false);
    m_deleteProfileButton->setToolTip(tr("Delete the selected saved battery profile from settings."));
    profileRow->addWidget(m_saveProfileButton);
    profileRow->addWidget(m_deleteProfileButton);
    profileRow->addStretch(1);
    detailsLayout->addLayout(profileRow);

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

    QHBoxLayout* samplesHeader = new QHBoxLayout();
    samplesHeader->setSpacing(6);
    QLabel* samplesLabel = new QLabel(tr("Recent samples (battery / ADC)"), m_details);
    samplesLabel->setProperty("muted", true);
    m_saveSamplesButton = new QPushButton(tr("Save CSV..."), m_details);
    m_saveSamplesButton->setObjectName(QStringLiteral("BatterySaveSamplesButton"));
    m_saveSamplesButton->setProperty("small", true);
    m_saveSamplesButton->setAutoDefault(false);
    m_saveSamplesButton->setToolTip(tr("Save all battery samples from this run as CSV: time, battery mV, ADC mV, load mA, and selected model."));
    samplesHeader->addWidget(samplesLabel);
    samplesHeader->addStretch(1);
    samplesHeader->addWidget(m_saveSamplesButton);
    detailsLayout->addLayout(samplesHeader);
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
                applyModelIndex(index);
                updateControlsEnabled();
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
    connect(m_saveSamplesButton, &QPushButton::clicked, this, &BatteryDock::onSaveSamplesClicked);
    connect(m_saveProfileButton, &QPushButton::clicked, this, &BatteryDock::onSaveProfileClicked);
    connect(m_deleteProfileButton, &QPushButton::clicked, this, &BatteryDock::onDeleteProfileClicked);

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

QString BatteryDock::samplesCsv() const {
    const auto field = [](const QString& value) {
        if (!value.contains(QLatin1Char(',')) && !value.contains(QLatin1Char('"')) &&
            !value.contains(QLatin1Char('\n')) && !value.contains(QLatin1Char('\r'))) {
            return value;
        }
        QString quoted = value;
        quoted.replace(QStringLiteral("\""), QStringLiteral("\"\""));
        return QStringLiteral("\"") + quoted + QStringLiteral("\"");
    };
    QString out = QStringLiteral("time,battery_mv,adc_mv,load_ma,model\n");
    for (const Sample& sample : m_sampleLog) {
        out += field(sample.time) + QLatin1Char(',') +
               QString::number(sample.batteryMv) + QLatin1Char(',') +
               QString::number(sample.adcMv) + QLatin1Char(',') +
               QString::number(sample.loadMa) + QLatin1Char(',') +
               field(sample.model) + QLatin1Char('\n');
    }
    return out;
}

bool BatteryDock::saveSamplesCsv(const QString& path) const {
    if (path.isEmpty()) {
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    const QByteArray bytes = samplesCsv().toUtf8();
    if (file.write(bytes) != bytes.size()) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}

int BatteryDock::profileIndex(const QString& name) const {
    for (int i = 0; i < m_profiles.size(); ++i) {
        if (m_profiles[i].name == name) {
            return i;
        }
    }
    return -1;
}

int BatteryDock::modelIndexFor(int mv, int mohm) const {
    for (int i = 0; i < kModelCount; ++i) {
        if (kBatteryModels[i].mv == mv && kBatteryModels[i].mohm == mohm) {
            return i;
        }
    }
    for (int i = 0; i < m_profiles.size(); ++i) {
        if (m_profiles[i].mv == mv && m_profiles[i].mohm == mohm) {
            return kModelCount + i;
        }
    }
    return kModelCount + int(m_profiles.size());
}

void BatteryDock::loadCustomProfiles() {
    m_profiles.clear();
    QSettings store;
    const int count = store.beginReadArray(QStringLiteral("battery/profiles"));
    for (int i = 0; i < count && m_profiles.size() < kMaxProfiles; ++i) {
        store.setArrayIndex(i);
        const QString name = store.value(QStringLiteral("name")).toString().trimmed();
        const int mv = store.value(QStringLiteral("mv"), -1).toInt();
        const int mohm = store.value(QStringLiteral("mohm"), -1).toInt();
        if (name.isEmpty() || name.size() > kMaxProfileNameLength || mv < kMinMv ||
            mv > kMaxMv || mohm < 0 || mohm > kMaxResistanceMohm ||
            profileIndex(name) >= 0 || name == tr("Custom")) {
            continue;
        }
        bool reserved = false;
        for (const BatteryModel& model : kBatteryModels) {
            if (name == tr(model.label)) {
                reserved = true;
                break;
            }
        }
        if (!reserved) {
            m_profiles.append({name, mv, mohm});
        }
    }
    store.endArray();
}

void BatteryDock::persistCustomProfiles() const {
    QSettings store;
    store.remove(QStringLiteral("battery/profiles"));
    store.beginWriteArray(QStringLiteral("battery/profiles"));
    for (int i = 0; i < m_profiles.size(); ++i) {
        store.setArrayIndex(i);
        store.setValue(QStringLiteral("name"), m_profiles[i].name);
        store.setValue(QStringLiteral("mv"), m_profiles[i].mv);
        store.setValue(QStringLiteral("mohm"), m_profiles[i].mohm);
    }
    store.endArray();
    store.sync();
}

void BatteryDock::rebuildModelBox() {
    if (!m_modelBox) {
        return;
    }
    const QSignalBlocker blocker(m_modelBox);
    m_modelBox->clear();
    for (const BatteryModel& model : kBatteryModels) {
        m_modelBox->addItem(tr(model.label));
    }
    for (const BatteryProfile& profile : m_profiles) {
        m_modelBox->addItem(profile.name);
        m_modelBox->setItemData(m_modelBox->count() - 1,
                                tr("%1 mV / %2 mOhm").arg(profile.mv).arg(profile.mohm),
                                Qt::ToolTipRole);
    }
    m_modelBox->addItem(tr("Custom"));
    if (m_deleteProfileButton) {
        const int index = m_modelBox->currentIndex();
        const bool customSelected =
            index >= kModelCount && index < kModelCount + m_profiles.size();
        m_deleteProfileButton->setEnabled(m_connected && !m_sagActive && customSelected);
    }
}

bool BatteryDock::saveCustomProfile(const QString& name, int mv, int mohm) {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty() || trimmed.size() > kMaxProfileNameLength || mv < kMinMv ||
        mv > kMaxMv || mohm < 0 || mohm > kMaxResistanceMohm || trimmed == tr("Custom")) {
        return false;
    }
    for (const BatteryModel& model : kBatteryModels) {
        if (trimmed == tr(model.label)) {
            return false;
        }
    }
    int index = profileIndex(trimmed);
    if (index >= 0) {
        m_profiles[index].mv = mv;
        m_profiles[index].mohm = mohm;
    } else {
        if (m_profiles.size() >= kMaxProfiles) {
            return false;
        }
        m_profiles.append({trimmed, mv, mohm});
        index = m_profiles.size() - 1;
    }
    persistCustomProfiles();
    m_applyingModel = true;
    if (m_restMv != mv) {
        m_slider->setValue(mv);
    } else {
        updateRestLabel();
    }
    if (m_resistanceBox->value() != mohm) {
        m_resistanceBox->setValue(mohm);
    }
    m_applyingModel = false;
    rebuildModelBox();
    {
        const QSignalBlocker blocker(m_modelBox);
        m_modelBox->setCurrentIndex(kModelCount + index);
    }
    updateControlsEnabled();
    return true;
}

bool BatteryDock::deleteCustomProfile(const QString& name) {
    const QString trimmed = name.trimmed();
    const int index = profileIndex(trimmed);
    if (index < 0) {
        return false;
    }
    QString selectedProfile;
    const int current = m_modelBox->currentIndex();
    if (current >= kModelCount && current < kModelCount + m_profiles.size()) {
        selectedProfile = m_profiles[current - kModelCount].name;
    }
    m_profiles.removeAt(index);
    persistCustomProfiles();
    rebuildModelBox();
    int nextIndex;
    if (!selectedProfile.isEmpty() && selectedProfile != trimmed &&
        profileIndex(selectedProfile) >= 0) {
        nextIndex = kModelCount + profileIndex(selectedProfile);
    } else {
        nextIndex = modelIndexFor(m_restMv, m_resistanceBox->value());
    }
    nextIndex = qBound(0, nextIndex, m_modelBox->count() - 1);
    {
        const QSignalBlocker blocker(m_modelBox);
        m_modelBox->setCurrentIndex(nextIndex);
    }
    updateControlsEnabled();
    return true;
}

void BatteryDock::applyModelIndex(int index) {
    if (index < 0) {
        return;
    }
    int mv = 0;
    int mohm = 0;
    if (index < kModelCount) {
        mv = kBatteryModels[index].mv;
        mohm = kBatteryModels[index].mohm;
    } else if (index - kModelCount < m_profiles.size()) {
        const BatteryProfile& profile = m_profiles[index - kModelCount];
        mv = profile.mv;
        mohm = profile.mohm;
    } else {
        return;
    }
    m_applyingModel = true;
    m_slider->setValue(mv);
    m_resistanceBox->setValue(mohm);
    m_applyingModel = false;
}

void BatteryDock::updateHealth() {
    if (!m_statusLabel) {
        return;
    }
    const bool hasReading = m_lastBatteryMv >= 0 && m_lastAdcMv >= 0;
    const bool lowVoltage = hasReading && m_lastBatteryMv <= kWarnLowMv;
    const bool faultVoltage = hasReading && m_lastBatteryMv <= kFaultLowMv;
    const bool highDrop = hasReading && m_lastDropMv >= kWarnDropMv;
    const bool faultDrop = hasReading && m_lastDropMv >= kFaultDropMv;
    QStringList reasons;
    if (lowVoltage) {
        reasons.append(tr("low cell voltage"));
    }
    if (highDrop) {
        reasons.append(tr("high voltage drop"));
    }
    QString text;
    QString property;
    m_healthText.clear();
    if (!hasReading) {
        text = tr("Status: -");
    } else if (reasons.isEmpty()) {
        text = tr("Status: OK");
        property = QStringLiteral("ok");
    } else {
        const bool fault = faultVoltage || faultDrop;
        m_healthText = (fault ? tr("Fault: ") : tr("Warning: ")) +
                       reasons.join(QStringLiteral(", "));
        text = m_healthText;
        property = fault ? QStringLiteral("fault") : QStringLiteral("warning");
    }
    if (m_statusLabel->text() != text) {
        m_statusLabel->setText(text);
    }
    if (m_statusLabel->property("batteryHealth").toString() != property) {
        m_statusLabel->setProperty("batteryHealth", property);
        m_statusLabel->style()->unpolish(m_statusLabel);
        m_statusLabel->style()->polish(m_statusLabel);
    }
}

void BatteryDock::updateSummary() {
    updateHealth();
    if (m_lastBatteryMv < 0 || m_lastAdcMv < 0) {
        return;
    }
    const QString source = m_powerBox->currentIndex() == 1 ? tr("Battery") : tr("USB power");
    QString summary = tr("%1 · %2 mV · ADC %3 mV · %4 mA")
                          .arg(source)
                          .arg(m_lastBatteryMv)
                          .arg(m_lastAdcMv)
                          .arg(m_loadSlider->value());
    if (!m_healthText.isEmpty()) {
        summary = m_healthText + QStringLiteral(" · ") + summary;
    }
    setSummary(summary);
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
    const int current = m_modelBox->currentIndex();
    bool currentMatches = false;
    if (current >= 0 && current < kModelCount) {
        currentMatches = kBatteryModels[current].mv == m_restMv &&
                         kBatteryModels[current].mohm == m_resistanceBox->value();
    } else {
        const int profile = current - kModelCount;
        if (profile >= 0 && profile < m_profiles.size()) {
            currentMatches = m_profiles[profile].mv == m_restMv &&
                             m_profiles[profile].mohm == m_resistanceBox->value();
        }
    }
    // Keep a matching selected preset or profile, even when both have the
    // same pair of values. Otherwise the selector jumps to the preset.
    const int index = currentMatches
        ? current
        : modelIndexFor(m_restMv, m_resistanceBox->value());
    if (m_modelBox->currentIndex() != index) {
        const QSignalBlocker blocker(m_modelBox);
        m_modelBox->setCurrentIndex(index);
    }
    updateControlsEnabled();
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
    m_saveSamplesButton->setEnabled(enabled);
    m_saveProfileButton->setEnabled(enabled);
    const int modelIndex = m_modelBox->currentIndex();
    const bool customSelected =
        modelIndex >= kModelCount && modelIndex < kModelCount + m_profiles.size();
    m_deleteProfileButton->setEnabled(enabled && customSelected);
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
        m_sampleLog.clear();
        m_lastBatteryMv = -1;
        m_lastAdcMv = -1;
        m_lastDropMv = -1;
        updateHealth();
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

void BatteryDock::onSaveSamplesClicked() {
    if (!m_connected) {
        return;
    }
    QString dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (dir.isEmpty()) {
        dir = QDir::homePath();
    }
    const QString defaultPath = QDir(dir).filePath(
        tr("battery-samples-%1.csv")
            .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"))));
    QString path = QFileDialog::getSaveFileName(this, tr("Save battery samples"),
                                                defaultPath,
                                                tr("CSV files (*.csv);;All files (*)"));
    if (path.isEmpty()) {
        return;
    }
    if (QFileInfo(path).suffix().isEmpty()) {
        path += QStringLiteral(".csv");
    }
    if (!saveSamplesCsv(path)) {
        QMessageBox::warning(this, tr("Save battery samples"),
                             tr("Could not save %1.").arg(path));
    }
}

void BatteryDock::onSaveProfileClicked() {
    if (!m_connected) {
        return;
    }
    bool ok = false;
    const QString suggestion =
        tr("Custom %1 mV %2 mOhm").arg(m_restMv).arg(m_resistanceBox->value());
    const QString name = QInputDialog::getText(this, tr("Save battery profile"),
                                               tr("Profile name:"), QLineEdit::Normal,
                                               suggestion, &ok)
                             .trimmed();
    if (!ok) {
        return;
    }
    if (!saveCustomProfile(name, m_restMv, m_resistanceBox->value())) {
        QMessageBox::warning(
            this, tr("Save battery profile"),
            tr("Enter a new name up to %1 characters (not a preset or Custom). "
               "Voltage must be %2 to %3 mV and resistance %4 to %5 mOhm. "
               "At most %6 profiles are saved.")
                .arg(kMaxProfileNameLength)
                .arg(kMinMv)
                .arg(kMaxMv)
                .arg(0)
                .arg(kMaxResistanceMohm)
                .arg(kMaxProfiles));
    }
}

void BatteryDock::onDeleteProfileClicked() {
    const int index = m_modelBox->currentIndex();
    if (index < kModelCount || index >= kModelCount + m_profiles.size()) {
        return;
    }
    const QString name = m_profiles[index - kModelCount].name;
    if (QMessageBox::question(this, tr("Delete battery profile"),
                              tr("Delete \"%1\"?").arg(name)) != QMessageBox::Yes) {
        return;
    }
    deleteCustomProfile(name);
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
        const QDateTime sampleTime = QDateTime::currentDateTime();
        const QString sampleModel = m_modelBox ? m_modelBox->currentText() : QString();
        m_sampleLog.append({sampleTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")),
                            reading.batteryMv, reading.adcMv, reading.loadMa, sampleModel});
        const QString sample =
            QStringLiteral("%1  %2 / %3 mV")
                .arg(sampleTime.toString(QStringLiteral("HH:mm:ss")))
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
