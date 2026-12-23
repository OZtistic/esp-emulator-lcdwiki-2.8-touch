#pragma once

#include <QString>

struct Settings {
    QString host = QStringLiteral("127.0.0.1");
    quint16 uartPort = 5555;
    quint16 controlPort = 5556;
    QString wslDistro = QStringLiteral("Debian");
    QString runFolder = QStringLiteral("/home/agent/esp-emu-run/es3c28p");
    QString cardImage;

    void load();
    void save() const;
};
