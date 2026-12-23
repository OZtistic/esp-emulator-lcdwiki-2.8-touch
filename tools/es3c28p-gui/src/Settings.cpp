#include "Settings.hpp"

#include <QSettings>

void Settings::load() {
    QSettings store;
    host = store.value(QStringLiteral("connection/host"), host).toString();
    uartPort = quint16(store.value(QStringLiteral("connection/uartPort"), uartPort).toUInt());
    controlPort = quint16(store.value(QStringLiteral("connection/controlPort"), controlPort).toUInt());
    wslDistro = store.value(QStringLiteral("emulator/wslDistro"), wslDistro).toString();
    runFolder = store.value(QStringLiteral("emulator/runFolder"), runFolder).toString();
    cardImage = store.value(QStringLiteral("emulator/cardImage"), cardImage).toString();
}

void Settings::save() const {
    QSettings store;
    store.setValue(QStringLiteral("connection/host"), host);
    store.setValue(QStringLiteral("connection/uartPort"), uartPort);
    store.setValue(QStringLiteral("connection/controlPort"), controlPort);
    store.setValue(QStringLiteral("emulator/wslDistro"), wslDistro);
    store.setValue(QStringLiteral("emulator/runFolder"), runFolder);
    store.setValue(QStringLiteral("emulator/cardImage"), cardImage);
}
