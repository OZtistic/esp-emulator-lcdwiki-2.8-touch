#pragma once

#include <QDockWidget>

#include "RadioState.hpp"

class QLabel;

// Wi-Fi SoftAP details from the emulator Start output and Bluetooth status.
class RadioDock : public QDockWidget {
    Q_OBJECT
public:
    explicit RadioDock(QWidget* parent = nullptr);

    void reset();
    void applyEmulatorLine(const QString& line);

private:
    void refresh();

    RadioState m_state;
    QLabel* m_wifiStateLabel = nullptr;
    QLabel* m_ssidLabel = nullptr;
    QLabel* m_securityLabel = nullptr;
};
