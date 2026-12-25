#pragma once

#include <QString>
#include <QStringList>

// Command strings used by EmuProcess to start and stop esp-emu in WSL.
namespace EmuProcessCommand {

// Linux process name that lets Stop target only this app instance.
QString tagForPid(qint64 pid);

QString startScript(const QString& tag, const QString& runFolder, quint16 uartPort,
                    quint16 controlPort, const QString& audioWavPath,
                    const QString& bleHciBackend = QString(), bool hasElf = true);

// Convert a Windows path to the WSL /mnt/<drive> path form.
QString wslPath(const QString& windowsPath);

QString stopScript(const QString& tag);

QStringList wslArguments(const QString& distro, const QString& script);

}
