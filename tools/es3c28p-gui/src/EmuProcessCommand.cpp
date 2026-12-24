#include "EmuProcessCommand.hpp"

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

QString startScript(const QString& tag, const QString& runFolder, quint16 uartPort,
                    quint16 controlPort, const QString& bleHciBackend) {
    QString bleArgument;
    if (!bleHciBackend.trimmed().isEmpty()) {
        bleArgument = QStringLiteral(" --ble-hci ") + shellQuote(bleHciBackend.trimmed());
    }
    return QStringLiteral(
               "command -v esp-emu >/dev/null 2>&1 || "
               "{ echo 'esp-emu not found in WSL; use Setup to check it' >&2; exit 127; }; "
               "cd '%1' && exec -a %2 esp-emu --chip esp32s3 "
               "--firmware lcdwiki_es3c28p_demo.bin --elf lcdwiki_es3c28p_demo.elf "
               "--psram-size 8M --cosim-board board.json "
               "--uart-tcp 127.0.0.1:%3 --control-tcp 127.0.0.1:%4%5")
        .arg(runFolder)
        .arg(tag)
        .arg(uartPort)
        .arg(controlPort)
        .arg(bleArgument);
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
