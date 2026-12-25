#pragma once

#include "CollapsibleCard.hpp"
#include "RadioState.hpp"

class QLabel;

// Wi-Fi / Bluetooth card: SoftAP details and BLE backend and state.
class RadioDock : public CollapsibleCard {
    Q_OBJECT
public:
    explicit RadioDock(QWidget* parent = nullptr);

    void reset();
    void setBleLaunchState(const QString& backend, const QString& state);
    void applyEmulatorLine(const QString& line);

private:
    void refresh();

    RadioState m_state;
    QString m_bleBackend;
    QLabel* m_wifiStateLabel = nullptr;
    QLabel* m_ssidLabel = nullptr;
    QLabel* m_securityLabel = nullptr;
    QLabel* m_bleBackendLabel = nullptr;
    QLabel* m_bleStateLabel = nullptr;
    QLabel* m_emptyLabel = nullptr;
    QWidget* m_details = nullptr;
};
