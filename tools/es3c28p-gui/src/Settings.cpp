#include "Settings.hpp"

#include <QSettings>

QString Settings::bleHciBackend() const {
    switch (bleController) {
    case BleController::ExternalTcp: {
        const QString hostValue =
            bleHost.trimmed().isEmpty() ? QStringLiteral("127.0.0.1") : bleHost.trimmed();
        const quint16 port = blePort == 0 ? 9544 : blePort;
        return QStringLiteral("tcp:%1:%2").arg(hostValue).arg(port);
    }
    case BleController::ExternalAdapter: {
        const QString adapter =
            bleAdapter.trimmed().isEmpty() ? QStringLiteral("hci0") : bleAdapter.trimmed();
        return adapter;
    }
    case BleController::Builtin:
    default:
        return {};
    }
}

QString Settings::bleBackendLabel() const {
    switch (bleController) {
    case BleController::ExternalTcp:
        return QStringLiteral("External controller (%1)").arg(bleHciBackend());
    case BleController::ExternalAdapter:
        return QStringLiteral("External adapter (%1)").arg(bleHciBackend());
    case BleController::Builtin:
    default:
        return QStringLiteral("Built-in virtual controller");
    }
}

void Settings::load() {
    QSettings store;
    host = store.value(QStringLiteral("connection/host"), host).toString();
    uartPort = quint16(store.value(QStringLiteral("connection/uartPort"), uartPort).toUInt());
    controlPort = quint16(store.value(QStringLiteral("connection/controlPort"), controlPort).toUInt());
    wslDistro = store.value(QStringLiteral("emulator/wslDistro"), wslDistro).toString();
    runFolder = store.value(QStringLiteral("emulator/runFolder"), runFolder).toString();
    cardImage = store.value(QStringLiteral("emulator/cardImage"), cardImage).toString();
    int controller = store.value(QStringLiteral("ble/controller"), int(bleController)).toInt();
    if (controller < int(BleController::Builtin) || controller > int(BleController::ExternalAdapter)) {
        controller = int(BleController::Builtin);
    }
    bleController = static_cast<BleController>(controller);
    bleHost = store.value(QStringLiteral("ble/host"), bleHost).toString();
    blePort = quint16(store.value(QStringLiteral("ble/port"), blePort).toUInt());
    bleAdapter = store.value(QStringLiteral("ble/adapter"), bleAdapter).toString();
}

void Settings::save() const {
    QSettings store;
    store.setValue(QStringLiteral("connection/host"), host);
    store.setValue(QStringLiteral("connection/uartPort"), uartPort);
    store.setValue(QStringLiteral("connection/controlPort"), controlPort);
    store.setValue(QStringLiteral("emulator/wslDistro"), wslDistro);
    store.setValue(QStringLiteral("emulator/runFolder"), runFolder);
    store.setValue(QStringLiteral("emulator/cardImage"), cardImage);
    store.setValue(QStringLiteral("ble/controller"), int(bleController));
    store.setValue(QStringLiteral("ble/host"), bleHost);
    store.setValue(QStringLiteral("ble/port"), blePort);
    store.setValue(QStringLiteral("ble/adapter"), bleAdapter);
}
