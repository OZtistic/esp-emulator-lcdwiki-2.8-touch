#pragma once

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

struct LedState {
    int frames = 0;
    int pixels = 0;
    QList<QString> colors;
};

// Parse "ok frames=<n> pixels=<n> 0=#rrggbb ..." from `part led state`.
inline bool parseLedState(const QString& reply, LedState* out) {
    const QStringList tokens = reply.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (tokens.isEmpty() || tokens.first() != QStringLiteral("ok")) {
        return false;
    }

    const auto isHexDigit = [](QChar c) {
        const ushort u = c.unicode();
        return (u >= '0' && u <= '9') || (u >= 'a' && u <= 'f') ||
               (u >= 'A' && u <= 'F');
    };

    bool haveFrames = false;
    bool havePixels = false;
    int frames = 0;
    int pixels = 0;
    QMap<int, QString> colors;
    for (qsizetype i = 1; i < tokens.size(); ++i) {
        const QString& token = tokens.at(i);
        const qsizetype eq = token.indexOf(QLatin1Char('='));
        if (eq <= 0) {
            return false;
        }
        const QString key = token.left(eq);
        const QString value = token.mid(eq + 1);
        if (key == QStringLiteral("frames")) {
            bool ok = false;
            frames = value.toInt(&ok);
            if (!ok || frames < 0) {
                return false;
            }
            haveFrames = true;
        } else if (key == QStringLiteral("pixels")) {
            bool ok = false;
            pixels = value.toInt(&ok);
            if (!ok || pixels < 0) {
                return false;
            }
            havePixels = true;
        } else {
            bool indexOk = false;
            const int index = key.toInt(&indexOk);
            if (!indexOk) {
                continue;
            }
            if (index < 0 || value.size() != 7 || value.at(0) != QLatin1Char('#') ||
                colors.contains(index)) {
                return false;
            }
            for (int j = 1; j < 7; ++j) {
                if (!isHexDigit(value.at(j))) {
                    return false;
                }
            }
            colors.insert(index, value.toLower());
        }
    }
    if (!haveFrames || !havePixels || colors.size() != pixels) {
        return false;
    }

    LedState state;
    state.frames = frames;
    state.pixels = pixels;
    for (int i = 0; i < pixels; ++i) {
        const auto it = colors.constFind(i);
        if (it == colors.constEnd()) {
            return false;
        }
        state.colors.append(it.value());
    }
    if (out) {
        *out = state;
    }
    return true;
}
