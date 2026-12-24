#include "RadioDock.hpp"

#include <QLabel>
#include <QVBoxLayout>

RadioDock::RadioDock(QWidget* parent) : QDockWidget(tr("Wi-Fi / Bluetooth"), parent) {
    setObjectName(QStringLiteral("RadioDock"));
    setAllowedAreas(Qt::AllDockWidgetAreas);
    setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);

    QWidget* panel = new QWidget(this);
    panel->setMinimumWidth(210);
    QVBoxLayout* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(4);

    m_wifiStateLabel = new QLabel(panel);
    m_ssidLabel = new QLabel(panel);
    m_securityLabel = new QLabel(panel);
    m_securityLabel->setWordWrap(true);
    layout->addWidget(m_wifiStateLabel);
    layout->addWidget(m_ssidLabel);
    layout->addWidget(m_securityLabel);

    QLabel* bluetoothLabel = new QLabel(tr("Bluetooth: not reported"), panel);
    layout->addWidget(bluetoothLabel);

    QLabel* note = new QLabel(
        tr("Wi-Fi SoftAP details come from Start output only. "
           "The emulator does not report Bluetooth state."),
        panel);
    note->setWordWrap(true);
    layout->addWidget(note);
    layout->addStretch(1);
    setWidget(panel);
    reset();
}

void RadioDock::reset() {
    m_state = {};
    refresh();
}

void RadioDock::applyEmulatorLine(const QString& line) {
    if (applyRadioLine(line, &m_state)) {
        refresh();
    }
}

void RadioDock::refresh() {
    if (!m_state.wifiSoftAp) {
        m_wifiStateLabel->setText(tr("Wi-Fi: -"));
        m_ssidLabel->setText(tr("SSID: -"));
        m_securityLabel->setText(tr("Security: -"));
        return;
    }
    m_wifiStateLabel->setText(tr("Wi-Fi: SoftAP"));
    m_ssidLabel->setText(tr("SSID: %1").arg(m_state.wifiSsid));
    m_securityLabel->setText(tr("Security: %1").arg(m_state.wifiSecurity));
}
