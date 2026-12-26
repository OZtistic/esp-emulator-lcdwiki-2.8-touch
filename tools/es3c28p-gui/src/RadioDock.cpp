#include "RadioDock.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

RadioDock::RadioDock(QWidget* parent)
    : CollapsibleCard(tr("Wi-Fi / Bluetooth"), tr("ESP32-S3 radio"), parent) {
    setObjectName(QStringLiteral("RadioDock"));
    QVBoxLayout* layout = bodyLayout();

    m_emptyLabel = new QLabel(tr("Press Start to run the firmware."), this);
    m_emptyLabel->setWordWrap(true);
    m_emptyLabel->setProperty("muted", true);
    layout->addWidget(m_emptyLabel);

    m_details = new QWidget(this);
    QVBoxLayout* detailsLayout = new QVBoxLayout(m_details);
    detailsLayout->setContentsMargins(0, 0, 0, 0);
    detailsLayout->setSpacing(4);

    m_wifiStateLabel = new QLabel(m_details);
    m_ssidLabel = new QLabel(m_details);
    m_ssidLabel->setToolTip(tr("Wi-Fi network name (SSID)."));
    m_securityLabel = new QLabel(m_details);
    m_securityLabel->setWordWrap(true);
    detailsLayout->addWidget(m_wifiStateLabel);
    detailsLayout->addWidget(m_ssidLabel);
    detailsLayout->addWidget(m_securityLabel);

    m_bleBackendLabel = new QLabel(m_details);
    m_bleBackendLabel->setWordWrap(true);
    m_bleBackendLabel->setToolTip(tr("Bluetooth controller backend used by the emulator."));
    m_bleStateLabel = new QLabel(m_details);
    m_bleStateLabel->setWordWrap(true);
    m_bleStateLabel->setToolTip(tr("Bluetooth state from the firmware ELF."));
    detailsLayout->addWidget(m_bleBackendLabel);
    detailsLayout->addWidget(m_bleStateLabel);

    QLabel* note = new QLabel(
        tr("Wi-Fi comes from the Start output. BLE uses the firmware ELF."), m_details);
    note->setWordWrap(true);
    note->setProperty("muted", true);
    detailsLayout->addWidget(note);

    layout->addWidget(m_details);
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
    const bool showDetails =
        !m_bleBackend.isEmpty() || m_state.wifiSoftAp || !m_state.bleState.isEmpty();
    m_details->setVisible(showDetails);
    m_emptyLabel->setVisible(!showDetails);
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
    if (!showDetails) {
        setSummary(tr("Press Start"));
        return;
    }
    const QString ssid = m_state.wifiSsid.isEmpty() ? tr("-") : m_state.wifiSsid;
    const QString wifi = m_state.wifiSoftAp ? tr("SoftAP %1").arg(ssid) : tr("Wi-Fi -");
    const QString ble = m_state.bleState.isEmpty() ? tr("BLE -") : tr("BLE %1").arg(m_state.bleState);
    setSummary(QStringLiteral("%1 · %2").arg(wifi, ble));
}
