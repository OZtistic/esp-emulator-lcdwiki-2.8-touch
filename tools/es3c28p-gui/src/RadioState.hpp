#pragma once

#include <QString>

struct RadioState {
    bool wifiSoftAp = false;
    QString wifiSsid;
    QString wifiSecurity;
    QString bleState;
};

// Parse the emulator Start log line
// "WiFi SoftAP: <security> for SSID '<ssid>'".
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

// Parse BLE log lines from esp-emu:
// "BLE: <n> functions intercepted (...)" and
// "BLE: no VHCI symbols found (firmware may not use Bluetooth)".
// The emulator prints these lines only when it has a firmware ELF for BLE.
inline bool applyBleLine(const QString& line, RadioState* out) {
    const QString text = line.trimmed();
    const QString marker = QStringLiteral("BLE:");
    const qsizetype pos = text.indexOf(marker);
    if (pos < 0) {
        return false;
    }
    const QString rest = text.mid(pos + marker.size()).trimmed();
    QString state;
    if (rest.startsWith(QStringLiteral("no VHCI symbols found"))) {
        state = QStringLiteral("No BLE symbols in firmware");
    } else if (rest.contains(QStringLiteral("functions intercepted"))) {
        const qsizetype detail = rest.indexOf(QLatin1Char('('));
        state = (detail > 0 ? rest.left(detail) : rest).trimmed();
    } else {
        return false;
    }
    if (out) {
        out->bleState = state;
    }
    return true;
}
