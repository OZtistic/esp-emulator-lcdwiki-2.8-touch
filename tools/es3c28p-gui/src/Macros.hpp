#pragma once

#include <QString>

// Top bar macro actions (WRAPPER-PLAN.md M3 item 1).
namespace Macros {

inline constexpr int kTapCenterX = 120;
inline constexpr int kTapCenterY = 160;

inline QString tapDownCommand() {
    return QStringLiteral("part touch input down:%1,%2").arg(kTapCenterX).arg(kTapCenterY);
}

inline QString tapUpCommand() {
    return QStringLiteral("part touch input up");
}

inline QString batterySetCommand(int mv) {
    return QStringLiteral("part battery input set:voltage=") +
           QString::number(mv / 1000.0, 'f', 2);
}

inline bool isReadyLine(const QString& line) {
    return line.startsWith(QStringLiteral("STAGE:")) &&
           line.mid(6).trimmed() == QStringLiteral("ready");
}

} // namespace Macros
