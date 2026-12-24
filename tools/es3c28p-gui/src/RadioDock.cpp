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

    m_bleBackendLabel = new QLabel(panel);
    m_bleBackendLabel->setWordWrap(true);
    m_bleStateLabel = new QLabel(panel);
    m_bleStateLabel->setWordWrap(true);
    layout->addWidget(m_bleBackendLabel);
    layout->addWidget(m_bleStateLabel);

    QLabel* note = new QLabel(
        tr("Wi-Fi comes from Start output. BLE uses the firmware ELF."), panel);
    note->setWordWrap(true);
    layout->addWidget(note);
    layout->addStretch(1);
    setWidget(panel);
    reset();
}

void RadioDock::reset() {
    m_state = {};
    m_bleBackend.clear();
    refresh();
}

void RadioDock::setBleLaunchState(const QString& backend, const QString& state) {
    m_bleBackend = backend;
    m_state.bleState = state;
    refresh();
}

void RadioDock::applyEmulatorLine(const QString& line) {
    const bool wifiChanged = applyRadioLine(line, &m_state);
    const bool bleChanged = applyBleLine(line, &m_state);
    if (wifiChanged || bleChanged) {
        refresh();
    }
}

void RadioDock::refresh() {
    if (!m_state.wifiSoftAp) {
        m_wifiStateLabel->setText(tr("Wi-Fi: -"));
        m_ssidLabel->setText(tr("SSID: -"));
        m_securityLabel->setText(tr("Security: -"));
    } else {
        m_wifiStateLabel->setText(tr("Wi-Fi: SoftAP"));
        m_ssidLabel->setText(tr("SSID: %1").arg(m_state.wifiSsid));
        m_securityLabel->setText(tr("Security: %1").arg(m_state.wifiSecurity));
    }

    const QString backend = m_bleBackend.isEmpty() ? tr("-") : m_bleBackend;
    const QString bleState = m_state.bleState.isEmpty() ? tr("-") : m_state.bleState;
    m_bleBackendLabel->setText(tr("BLE backend: %1").arg(backend));
    m_bleStateLabel->setText(tr("BLE state: %1").arg(bleState));
}
