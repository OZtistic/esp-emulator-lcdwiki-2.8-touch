#pragma once

#include <QString>

struct RadioState {
    bool wifiSoftAp = false;
    QString wifiSsid;
    QString wifiSecurity;
};

// Parse the emulator Start log line
// "WiFi SoftAP: <security> for SSID '<ssid>'".
// The emulator exposes no Bluetooth state and no radio control command.
inline bool applyRadioLine(const QString& line, RadioState* out) {
    const QString text = line.trimmed();
    const QString apMarker = QStringLiteral("WiFi SoftAP:");
    const qsizetype apPos = text.indexOf(apMarker);
    if (apPos < 0) {
        return false;
    }
    const QString rest = text.mid(apPos + apMarker.size()).trimmed();
    const QString ssidMarker = QStringLiteral(" for SSID '");
    const qsizetype ssidPos = rest.lastIndexOf(ssidMarker);
    if (ssidPos <= 0) {
        return false;
    }
    const QString security = rest.left(ssidPos).trimmed();
    const QString tail = rest.mid(ssidPos + ssidMarker.size());
    if (security.isEmpty() || tail.size() < 2 || !tail.endsWith(QLatin1Char('\''))) {
        return false;
    }
    const QString ssid = tail.left(tail.size() - 1);
    if (out) {
        out->wifiSoftAp = true;
        out->wifiSsid = ssid;
        out->wifiSecurity = security;
    }
    return true;
}
