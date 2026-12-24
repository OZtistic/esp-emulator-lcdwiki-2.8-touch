#pragma once

#include <QDateTime>
#include <QFile>
#include <QString>

// Helpers for saving the UART log. The saved text keeps the original lines
// and characters, including lines that wrap on screen.
namespace LogSave {

inline QString defaultLogFileName(const QDateTime& time) {
    return QStringLiteral("es3c28p-uart-%1.log")
        .arg(time.toString(QStringLiteral("yyyyMMdd-HHmmss")));
}

inline bool writeLogFile(const QString& path, const QString& text) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    const QByteArray data = text.toUtf8();
    if (file.write(data) != data.size()) {
        return false;
    }
    return file.flush();
}

} // namespace LogSave
