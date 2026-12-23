#pragma once

#include <QDockWidget>

class QLabel;
class QListWidget;
class QSlider;
class QTimer;

// Battery virtual part controls: cell voltage slider, live readback, samples.
class BatteryDock : public QDockWidget {
    Q_OBJECT
public:
    explicit BatteryDock(QWidget* parent = nullptr);

    void setConnected(bool connected);
    void setReadback(int adcMv, int batteryMv);
    void reset();

signals:
    void voltageRequested(int mv);

private slots:
    void onSliderChanged(int mv);

private:
    static constexpr int kMinMv = 3000;
    static constexpr int kMaxMv = 4200;
    static constexpr int kDefaultMv = 3700;
    static constexpr int kMaxSamples = 6;

    QSlider* m_slider = nullptr;
    QLabel* m_setLabel = nullptr;
    QLabel* m_batteryLabel = nullptr;
    QLabel* m_adcLabel = nullptr;
    QListWidget* m_samples = nullptr;
    QTimer* m_sendTimer = nullptr;
    int m_lastBatteryMv = -1;
    int m_lastAdcMv = -1;
};
