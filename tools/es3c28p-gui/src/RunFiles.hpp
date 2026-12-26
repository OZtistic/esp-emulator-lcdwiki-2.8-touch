#pragma once

#include <QByteArray>
#include <QDir>
#include <QtGlobal>
#include <QFileInfo>
#include <QList>
#include <QString>
#include <QStringList>

struct SetupFile {
    QString name;
    QString path;
    bool required = true;
    bool isCard = false;
    bool exists = false;
};

// Source files for the run folder, with their current existence state.
inline QList<SetupFile> setupRunFiles(const QString& repoRoot, const QString& selectedCard) {
    QList<SetupFile> files;
    const QDir root(repoRoot);
    const auto addPath = [&](const QString& path, const QString& name, bool required,
                             bool isCard) {
        SetupFile file;
        file.name = name;
        file.path = path;
        file.required = required;
        file.isCard = isCard;
        file.exists = QFileInfo(path).isFile();
        files.append(file);
    };
    const auto add = [&](const QString& relative, const QString& name) {
        addPath(root.filePath(relative), name, true, false);
    };

    add(QStringLiteral("examples/boards/lcdwiki_es3c28p/board.json"),
        QStringLiteral("board.json"));
    const QStringList parts = {QStringLiteral("ili9341"), QStringLiteral("ft6336g"),
                               QStringLiteral("es8311"), QStringLiteral("ws2812"),
                               QStringLiteral("battery")};
    for (const QString& part : parts) {
        add(QStringLiteral("examples/parts/%1/target/wasm32-unknown-unknown/release/%1.wasm")
                .arg(part),
            part + QStringLiteral(".wasm"));
    }

    const QString card = selectedCard.trimmed();
    if (card.isEmpty()) {
        addPath(root.filePath(QStringLiteral("examples/boards/lcdwiki_es3c28p/card.img")),
                QStringLiteral("card.img"), false, true);
    } else {
        addPath(card, QStringLiteral("card.img"), true, true);
    }
    return files;
}

// Active firmware files in the WSL run folder. These are staged by
// FirmwareLibrary with fixed safe names.
inline QList<SetupFile> activeFirmwareRunFiles(bool hasElf) {
    QList<SetupFile> files;
    SetupFile bin;
    bin.name = QStringLiteral("firmware.bin");
    bin.required = true;
    files.append(bin);
    if (hasElf) {
        SetupFile elf;
        elf.name = QStringLiteral("firmware.elf");
        elf.required = true;
        files.append(elf);
    }
    return files;
}

inline QString shellQuote(const QString& text) {
    QString escaped = text;
    escaped.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QStringLiteral("'") + escaped + QStringLiteral("'");
}

// Shell script that prints each run file missing from the run folder.
inline QString runFolderCheckScript(const QString& runFolder, const QList<SetupFile>& files) {
    QStringList checks;
    for (const SetupFile& file : files) {
        const QString path = shellQuote(runFolder + QLatin1Char('/') + file.name);
        const QString name = shellQuote(file.name);
        checks.append(QStringLiteral("[ -f %1 ] || printf '%s\\n' %2").arg(path, name));
    }
    return checks.join(QStringLiteral("; "));
}

// Shell command that prints the run folder card image size, if it exists.
inline QString runFolderCardSizeScript(const QString& runFolder) {
    const QString path = shellQuote(runFolder + QStringLiteral("/card.img"));
    return QStringLiteral("stat -c 'CARD_SIZE %s' %1 2>/dev/null || true").arg(path);
}

inline qint64 parseRunFolderCardBytes(const QString& output) {
    const QString prefix = QStringLiteral("CARD_SIZE ");
    for (const QString& line : output.split(QLatin1Char('\n'))) {
        const QString text = line.trimmed();
        if (!text.startsWith(prefix)) {
            continue;
        }
        bool ok = false;
        const qint64 bytes = text.mid(prefix.size()).trimmed().toLongLong(&ok);
        if (ok && bytes > 0) {
            return bytes;
        }
    }
    return 0;
}

inline QStringList parseMissingRunFiles(const QString& output) {
    QStringList missing;
    const QString marker = QStringLiteral("CARD_SIZE ");
    for (const QString& line : output.split(QLatin1Char('\n'))) {
        const QString name = line.trimmed();
        if (!name.isEmpty() && !name.startsWith(marker)) {
            missing.append(name);
        }
    }
    return missing;
}

// wsl.exe writes some errors as UTF-16LE. Decode both UTF-16LE and UTF-8 text.
inline QString decodeWslOutput(const QByteArray& bytes) {
    QByteArray data = bytes;
    const bool hasBom = data.startsWith("\xff\xfe");
    if (hasBom) {
        data.remove(0, 2);
    }
    // In ASCII UTF-16LE text every high byte (the odd byte) is zero.
    int zeroHighBytes = 0;
    for (int i = 1; i < data.size(); i += 2) {
        if (data.at(i) == '\0') {
            ++zeroHighBytes;
        }
    }
    const bool utf16le = hasBom || (!data.isEmpty() && zeroHighBytes * 4 >= data.size());
    if (!utf16le) {
        return QString::fromUtf8(data);
    }
    QString text;
    const int units = data.size() / 2;
    text.reserve(units);
    for (int i = 0; i < units; ++i) {
        const quint16 low = uchar(data.at(2 * i));
        const quint16 high = quint16(uchar(data.at(2 * i + 1))) << 8;
        text.append(QChar(quint16(low | high)));
    }
    return text;
}

inline QString runFolderCheckErrorMessage(const QString& distro, const QString& details) {
    const QString cleanDetails = details.trimmed();
    QString message = QStringLiteral("Could not check the run folder in WSL.\n\nDetails:\n");
    message += cleanDetails.isEmpty() ? QStringLiteral("wsl.exe gave no details.")
                                      : cleanDetails;
    message += QStringLiteral(
                   "\n\nHow to fix:\n"
                   "1. Open Setup and check the WSL distro name and run folder.\n"
                   "2. In a terminal, run: wsl.exe -d \"%1\" -- true\n"
                   "3. If that command fails, fix WSL or set the correct distro in Setup.\n"
                   "4. Use Check and copy files in Setup, then press Start again.")
                   .arg(distro);
    return message;
}
