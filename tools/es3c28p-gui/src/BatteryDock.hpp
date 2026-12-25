#pragma once

#include "CollapsibleCard.hpp"
#include "BatteryState.hpp"

#include <QList>
#include <QString>

class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSlider;
class QSpinBox;
class QTimer;

// Battery card: cell voltage, load current, internal resistance, live
// readback, and samples.
class BatteryDock : public CollapsibleCard {
    Q_OBJECT
public:
    explicit BatteryDock(QWidget* parent = nullptr);

    void setConnected(bool connected);
    void setReadback(const BatteryReading& reading);
    void reset();
    bool usbPowered() const;
    int loadMa() const;
    int restMv() const;
    int resistanceMOhm() const;
    QString samplesCsv() const;
    bool saveSamplesCsv(const QString& path) const;
    bool saveCustomProfile(const QString& name, int mv, int mohm);
    bool deleteCustomProfile(const QString& name);

signals:
    void voltageRequested(int mv);
    void loadRequested(int ma);
    void resistanceRequested(int mohm);
    void powerRequested(bool usbPower);

private slots:
    void onSliderChanged(int mv);
    void onSagStepTimeout();
    void onSagTestTimeout();
    void onSaveSamplesClicked();
    void onSaveProfileClicked();
    void onDeleteProfileClicked();

private:
    void updateSummary();
    void updateRestLabel();
    void updateHealth();
    void setModelCustom();
    void syncModelSelection();
    void applyModelIndex(int index);
    void loadCustomProfiles();
    void persistCustomProfiles() const;
    void rebuildModelBox();
    int modelIndexFor(int mv, int mohm) const;
    int profileIndex(const QString& name) const;
    void startSagTest();
    void cancelSagTest();
    void handleSagReading(const BatteryReading& reading);
    void finishSagTest();
    void stopSagTest();
    void restoreSagSelection();
    void applySagLoad(int ma);
    void updateSagRunningLabel();
    void updateSagResultLabel();
    void updateControlsEnabled();
    struct SagResult {
        int loadMa = 0;
        int dropMv = 0;
        int resistanceMohm = 0;
    };
    struct Sample {
        QString time;
        int batteryMv = 0;
        int adcMv = 0;
        int loadMa = 0;
        QString model;
    };
    struct BatteryProfile {
        QString name;
        int mv = 0;
        int mohm = 0;
    };
    static constexpr int kMinMv = 3000;
    static constexpr int kMaxMv = 4200;
    static constexpr int kDefaultMv = 3700;
    static constexpr int kMaxLoadMa = 400;
    static constexpr int kIdleLoadMa = 40;
    static constexpr int kWifiTxLoadMa = 355;
    static constexpr int kMaxResistanceMohm = 500;
    static constexpr int kMaxSamples = 6;
    static constexpr int kMaxProfiles = 16;
    static constexpr int kMaxProfileNameLength = 40;
    static constexpr int kWarnLowMv = 3300;
    static constexpr int kFaultLowMv = 3000;
    static constexpr int kWarnDropMv = 100;
    static constexpr int kFaultDropMv = 150;

    QComboBox* m_powerBox = nullptr;
    QComboBox* m_modelBox = nullptr;
    QSlider* m_slider = nullptr;
    QSlider* m_loadSlider = nullptr;
    QSpinBox* m_resistanceBox = nullptr;
    QPushButton* m_idleButton = nullptr;
    QPushButton* m_wifiButton = nullptr;
    QPushButton* m_sagButton = nullptr;
    QPushButton* m_saveSamplesButton = nullptr;
    QPushButton* m_saveProfileButton = nullptr;
    QPushButton* m_deleteProfileButton = nullptr;
    QLabel* m_sagLabel = nullptr;
    QLabel* m_statusLabel = nullptr;
    QLabel* m_setLabel = nullptr;
    QLabel* m_loadLabel = nullptr;
    QLabel* m_batteryLabel = nullptr;
    QLabel* m_adcLabel = nullptr;
    QLabel* m_dropLabel = nullptr;
    QLabel* m_emptyLabel = nullptr;
    QWidget* m_details = nullptr;
    QListWidget* m_samples = nullptr;
    QTimer* m_sendTimer = nullptr;
    QTimer* m_loadTimer = nullptr;
    QTimer* m_resistanceTimer = nullptr;
    QTimer* m_sagTimer = nullptr;
    QTimer* m_sagTimeoutTimer = nullptr;
    QList<SagResult> m_sagResults;
    QList<Sample> m_sampleLog;
    QList<BatteryProfile> m_profiles;
    bool m_connected = false;
    bool m_sagActive = false;
    int m_sagIndex = 0;
    int m_sagSavedLoadMa = 0;
    bool m_sagSavedUsbPower = true;
    bool m_applyingModel = false;
    int m_restMv = kDefaultMv;
    bool m_modelPending = false;
    int m_lastBatteryMv = -1;
    int m_lastAdcMv = -1;
    int m_lastDropMv = -1;
    QString m_healthText;
};
