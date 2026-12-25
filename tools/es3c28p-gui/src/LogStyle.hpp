#pragma once

#include <QString>

// Visual style for one UART log line. Only the display changes; the stored
// line text stays the same.
struct LogLineStyle {
    QString color;       // empty = default text colour
    QString background;  // empty = no background
    bool bold = false;
};

inline bool logLineHasErrorWord(const QString& line) {
    const QString lower = line.toLower();
    return lower.contains(QStringLiteral("error")) ||
           lower.contains(QStringLiteral("panic")) ||
           lower.contains(QStringLiteral("assert")) ||
           lower.contains(QStringLiteral("guru meditation")) ||
           lower.contains(QStringLiteral("timed out")) ||
           lower.contains(QStringLiteral("failed")) ||
           lower.contains(QStringLiteral("stalled")) ||
           lower.contains(QStringLiteral("abort"));
}

inline bool logLineHasWarningWord(const QString& line) {
    const QString lower = line.toLower();
    return lower.contains(QStringLiteral("warning")) ||
           line.startsWith(QStringLiteral("W ("));
}

inline LogLineStyle styleForLogLine(const QString& line, bool system) {
    const QString trimmed = line.trimmed();
    if (logLineHasErrorWord(trimmed)) {
        return {QStringLiteral("#ff8080"), QString(), true};
    }
    if (logLineHasWarningWord(trimmed)) {
        return {QStringLiteral("#e8b455"), QString(), false};
    }
    if (system) {
        return {QStringLiteral("#5c6172"), QString(), false};
    }
    if (trimmed.startsWith(QStringLiteral("STAGE:"))) {
        const bool ready = trimmed.mid(6).trimmed() == QStringLiteral("ready");
        return {QStringLiteral("#4fd18b"), QString(), ready};
    }
    if (trimmed.startsWith(QStringLiteral("TOUCH:"))) {
        return {QStringLiteral("#6ea8fe"), QString(), false};
    }
    if (trimmed.startsWith(QStringLiteral("SD:"))) {
        return {QStringLiteral("#c58cff"), QString(), false};
    }
    if (trimmed.startsWith(QStringLiteral("BATTERY:"))) {
        return {QStringLiteral("#ff9d5c"), QString(), false};
    }
    return {};
}
