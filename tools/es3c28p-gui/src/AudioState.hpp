#pragma once

#include <QString>
#include <QStringList>

#include <cmath>

struct AudioState {
    bool playing = false;
    int levelDbfs = -99;
    double volumeDb = 0.0;
    bool muted = false;
    bool amplifier = false;
    int playHz = 0;
    int recordHz = 0;
    bool micEnabled = false;
    bool micMuted = false;
    int toneHz = 0;
};

// Parse "ok playing=<bool> level-dbfs=<n> volume-db=<n> muted=<bool>
// amplifier=<bool> play-hz=<n> record-hz=<n> mic-enabled=<bool>
// mic-muted=<bool> tone-hz=<n>" from `part codec state`.
inline bool parseAudioState(const QString& reply, AudioState* out) {
    const QStringList tokens = reply.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (tokens.isEmpty() || tokens.first() != QStringLiteral("ok")) {
        return false;
    }

    const auto parseBool = [](const QString& value, bool* result) {
        if (value == QStringLiteral("true")) {
            *result = true;
            return true;
        }
        if (value == QStringLiteral("false")) {
            *result = false;
            return true;
        }
        return false;
    };
    const auto parseInt = [](const QString& value, int min, int max, int* result) {
        bool ok = false;
        const int parsed = value.toInt(&ok);
        if (!ok || parsed < min || parsed > max) {
            return false;
        }
        *result = parsed;
        return true;
    };

    AudioState state;
    unsigned seen = 0;
    const auto first = [&seen](unsigned bit) {
        if ((seen & bit) != 0) {
            return false;
        }
        seen |= bit;
        return true;
    };
    for (qsizetype i = 1; i < tokens.size(); ++i) {
        const QString& token = tokens.at(i);
        const qsizetype eq = token.indexOf(QLatin1Char('='));
        if (eq <= 0) {
            return false;
        }
        const QString key = token.left(eq);
        const QString value = token.mid(eq + 1);

        if (key == QStringLiteral("playing")) {
            if (!first(1u << 0) || !parseBool(value, &state.playing)) {
                return false;
            }
        } else if (key == QStringLiteral("level-dbfs")) {
            if (!first(1u << 1) || !parseInt(value, -200, 0, &state.levelDbfs)) {
                return false;
            }
        } else if (key == QStringLiteral("volume-db")) {
            if (!first(1u << 2)) {
                return false;
            }
            bool ok = false;
            const double parsed = value.toDouble(&ok);
            if (!ok || !std::isfinite(parsed) || parsed < -120.0 || parsed > 40.0) {
                return false;
            }
            state.volumeDb = parsed;
        } else if (key == QStringLiteral("muted")) {
            if (!first(1u << 3) || !parseBool(value, &state.muted)) {
                return false;
            }
        } else if (key == QStringLiteral("amplifier")) {
            if (!first(1u << 4) || !parseBool(value, &state.amplifier)) {
                return false;
            }
        } else if (key == QStringLiteral("play-hz")) {
            if (!first(1u << 5) || !parseInt(value, 0, 384000, &state.playHz)) {
                return false;
            }
        } else if (key == QStringLiteral("record-hz")) {
            if (!first(1u << 6) || !parseInt(value, 0, 384000, &state.recordHz)) {
                return false;
            }
        } else if (key == QStringLiteral("mic-enabled")) {
            if (!first(1u << 8) || !parseBool(value, &state.micEnabled)) {
                return false;
            }
        } else if (key == QStringLiteral("mic-muted")) {
            if (!first(1u << 9) || !parseBool(value, &state.micMuted)) {
                return false;
            }
        } else if (key == QStringLiteral("tone-hz")) {
            if (!first(1u << 7) || !parseInt(value, 0, 20000, &state.toneHz)) {
                return false;
            }
        }
    }
    if (seen != 0x3FFu) {
        return false;
    }
    if (out) {
        *out = state;
    }
    return true;
}
