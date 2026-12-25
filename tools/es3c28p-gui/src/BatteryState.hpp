#pragma once

#include <QString>
#include <QStringList>

struct BatteryReading {
    int adcMv = 0;
    int batteryMv = 0;
    int ocvMv = 0;
    int loadMa = 0;
    int dropMv = 0;
    int resistanceMOhm = -1;
};

// Parse "ok adc_mv=<n> battery_mv=<n>" from `part battery state`, plus the
// optional fields ocv_mv, load_ma, drop_mv, and resistance_mohm from the
// newer part. resistanceMOhm stays -1 when the reply does not include it.
inline bool parseBatteryState(const QString& line, BatteryReading* out) {
    const QStringList tokens = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (tokens.isEmpty() || tokens.first() != QStringLiteral("ok")) {
        return false;
    }

    const auto readValue = [](const QString& token, qsizetype prefixLength, int minValue,
                             int* value) {
        bool ok = false;
        const int parsed = token.mid(prefixLength).toInt(&ok);
        if (!ok || parsed < minValue) {
            return false;
        }
        *value = parsed;
        return true;
    };

    BatteryReading reading;
    bool haveAdc = false;
    bool haveBattery = false;
    for (qsizetype i = 1; i < tokens.size(); ++i) {
        const QString& token = tokens.at(i);
        if (token.startsWith(QStringLiteral("adc_mv="))) {
            if (!readValue(token, 7, 1, &reading.adcMv)) {
                return false;
            }
            haveAdc = true;
        } else if (token.startsWith(QStringLiteral("battery_mv="))) {
            if (!readValue(token, 11, 1, &reading.batteryMv)) {
                return false;
            }
            haveBattery = true;
        } else if (token.startsWith(QStringLiteral("ocv_mv="))) {
            if (!readValue(token, 7, 1, &reading.ocvMv)) {
                return false;
            }
        } else if (token.startsWith(QStringLiteral("load_ma="))) {
            if (!readValue(token, 8, 0, &reading.loadMa)) {
                return false;
            }
        } else if (token.startsWith(QStringLiteral("drop_mv="))) {
            if (!readValue(token, 8, 0, &reading.dropMv)) {
                return false;
            }
        } else if (token.startsWith(QStringLiteral("resistance_mohm="))) {
            if (!readValue(token, 16, 0, &reading.resistanceMOhm)) {
                return false;
            }
        }
    }
    if (!haveAdc || !haveBattery) {
        return false;
    }
    if (out) {
        *out = reading;
    }
    return true;
}
