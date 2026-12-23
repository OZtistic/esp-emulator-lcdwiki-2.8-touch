#pragma once

#include <QDir>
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
    add(QStringLiteral("firmware/lcdwiki_es3c28p_demo/lcdwiki_es3c28p_demo.bin"),
        QStringLiteral("lcdwiki_es3c28p_demo.bin"));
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
