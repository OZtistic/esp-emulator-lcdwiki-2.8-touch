#pragma once

#include <QString>

enum class BleController {
    Builtin = 0,
    ExternalTcp = 1,
    ExternalAdapter = 2,
};

struct Settings {
    QString host = QStringLiteral("127.0.0.1");
    quint16 uartPort = 5555;
    quint16 controlPort = 5556;
    QString wslDistro = QStringLiteral("Debian");
    QString runFolder = QStringLiteral("/home/agent/esp-emu-run/es3c28p");
    QString cardImage;
    BleController bleController = BleController::Builtin;
    QString bleHost = QStringLiteral("127.0.0.1");
    quint16 blePort = 9544;
    QString bleAdapter = QStringLiteral("hci0");

    QString bleHciBackend() const;
    QString bleBackendLabel() const;
    void load();
    void save() const;
};
