#include "EmuProcessCommand.hpp"

#include <QDir>
#include <QStringList>

namespace {

QString shellQuote(const QString& text) {
    QString escaped = text;
    escaped.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + escaped + QLatin1Char('\'');
}

} // namespace

namespace EmuProcessCommand {

QString tagForPid(qint64 pid) {
    return QStringLiteral("es3c28p-gui-%1").arg(pid);
}

QString wslPath(const QString& windowsPath) {
    QString path = QDir::fromNativeSeparators(windowsPath);
    if (path.size() >= 2 && path.at(1) == QLatin1Char(':')) {
        const QChar drive = path.at(0).toLower();
        QString rest = path.mid(2);
        if (!rest.startsWith(QLatin1Char('/'))) {
            rest.prepend(QLatin1Char('/'));
        }
        return QStringLiteral("/mnt/%1").arg(drive) + rest;
    }
    return path;
}

QString startScript(const QString& tag, const QString& runFolder, quint16 uartPort,
                    quint16 controlPort, const QString& audioWavPath,
                    const QString& bleHciBackend, bool hasElf) {
    QString partWavArgument;
    if (!audioWavPath.isEmpty()) {
        partWavArgument = QStringLiteral(" --part-wav ") +
                          shellQuote(QStringLiteral("codec=") + wslPath(audioWavPath));
    }
    QString bleArgument;
    if (!bleHciBackend.trimmed().isEmpty()) {
        bleArgument = QStringLiteral(" --ble-hci ") + shellQuote(bleHciBackend.trimmed());
    }
    const QString elfArgument =
        hasElf ? QStringLiteral(" --elf firmware.elf") : QString();
    return QStringLiteral(
               "command -v esp-emu >/dev/null 2>&1 || "
               "{ echo 'esp-emu not found in WSL; use Setup to check it' >&2; exit 127; }; "
               "cd %1 && exec -a %2 esp-emu --chip esp32s3 "
               "--firmware firmware.bin%3 "
               "--psram-size 8M --cosim-board board.json --uart-tcp 127.0.0.1:%4 "
               "--control-tcp 127.0.0.1:%5%6%7")
        .arg(shellQuote(runFolder))
        .arg(tag)
        .arg(elfArgument)
        .arg(uartPort)
        .arg(controlPort)
        .arg(bleArgument)
        .arg(partWavArgument);
}

QString stopScript(const QString& tag) {
    // Retry for a short time: Stop can be clicked while WSL is still starting
    // the emulator, before its process name is visible to pkill.
    return QStringLiteral(
               "for i in {1..40}; do pkill -TERM -f '^%1' >/dev/null 2>&1 && exit 0; "
               "sleep 0.05; done; exit 0")
        .arg(tag);
}

QStringList wslArguments(const QString& distro, const QString& script) {
    return QStringList{QStringLiteral("-d"), distro, QStringLiteral("--"),
                       QStringLiteral("bash"), QStringLiteral("-lc"), script};
}

}
