#pragma once

#include "CollapsibleCard.hpp"
#include "BatteryState.hpp"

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

signals:
    void voltageRequested(int mv);
    void loadRequested(int ma);
    void resistanceRequested(int mohm);

private slots:
    void onSliderChanged(int mv);

private:
    void updateSummary();
    void updateRestLabel();
    void setModelCustom();
    static constexpr int kMinMv = 3000;
    static constexpr int kMaxMv = 4200;
    static constexpr int kDefaultMv = 3700;
    static constexpr int kMaxLoadMa = 400;
    static constexpr int kIdleLoadMa = 40;
    static constexpr int kWifiTxLoadMa = 355;
    static constexpr int kMaxResistanceMohm = 500;
    static constexpr int kMaxSamples = 6;

    QComboBox* m_powerBox = nullptr;
    QComboBox* m_modelBox = nullptr;
    QSlider* m_slider = nullptr;
    QSlider* m_loadSlider = nullptr;
    QSpinBox* m_resistanceBox = nullptr;
    QPushButton* m_idleButton = nullptr;
    QPushButton* m_wifiButton = nullptr;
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
    bool m_applyingModel = false;
    int m_restMv = kDefaultMv;
    int m_lastBatteryMv = -1;
    int m_lastAdcMv = -1;
    int m_lastDropMv = -1;
};
