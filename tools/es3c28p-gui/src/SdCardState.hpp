#pragma once

#include <QString>
#include <QStringList>

struct SdCardState {
    enum class Mount { Unknown, Mounted, NoCard };

    Mount mount = Mount::Unknown;
    int sizeMiB = 0;
    QStringList files;
    QString note;
};

// Emulator startup error when the SD image file is missing from the run folder.
inline bool isMissingSdImageError(const QString& line) {
    return line.contains(QStringLiteral("card.img: No such file or directory"));
}

inline void setSdCardNoCard(SdCardState* state, const QString& note) {
    if (!state) {
        return;
    }
    state->mount = SdCardState::Mount::NoCard;
    state->sizeMiB = 0;
    state->files.clear();
    state->note = note;
}

inline void setSdCardUnknown(SdCardState* state, const QString& note) {
    if (!state) {
        return;
    }
    *state = {};
    state->note = note;
}

inline bool isPrintableSdFileName(const QString& name) {
    if (name.isEmpty()) {
        return false;
    }
    for (const QChar ch : name) {
        const QChar::Category category = ch.category();
        if (ch == QChar(0xfffd) || category == QChar::Other_Control ||
            category == QChar::Other_Format || category == QChar::Other_Surrogate ||
            category == QChar::Other_NotAssigned ||
            category == QChar::Separator_Line ||
            category == QChar::Separator_Paragraph) {
            return false;
        }
    }
    return true;
}

// The board file puts the card in SDMMC slot 1. These control commands
// change the card without help from the loaded firmware.
inline QString sdEjectCommand() {
    return QStringLiteral("sd eject");
}

inline QString sdInsertCommand() {
    return QStringLiteral("sd insert card.img,slot=1");
}

// Apply one optional SD status line from firmware UART output.
inline bool applySdCardLine(const QString& line, SdCardState* state) {
    if (!state) {
        return false;
    }
    const QStringList tokens = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (tokens.size() < 2 || tokens.first() != QStringLiteral("SD:")) {
        return false;
    }

    if (tokens.at(1) == QStringLiteral("mounted")) {
        if (tokens.size() != 4 || tokens.at(3) != QStringLiteral("MiB")) {
            return false;
        }
        bool ok = false;
        const int mib = tokens.at(2).toInt(&ok);
        if (!ok || mib < 0) {
            return false;
        }
        state->mount = SdCardState::Mount::Mounted;
        state->sizeMiB = mib;
        state->files.clear();
        state->note.clear();
        return true;
    }
    if (tokens.at(1) == QStringLiteral("no") && tokens.size() >= 3 &&
        tokens.at(2) == QStringLiteral("card")) {
        setSdCardNoCard(state, QStringLiteral("Card image is invalid or unreadable."));
        return true;
    }
    if (tokens.at(1) == QStringLiteral("file") && tokens.size() >= 3) {
        if (state->mount != SdCardState::Mount::Mounted) {
            return false;
        }
        const QString rawName = line.mid(9);
        if (!isPrintableSdFileName(rawName)) {
            state->note = QStringLiteral(
                "Card root looks corrupt: non-printable file names skipped.");
            return true;
        }
        const QString name = rawName.trimmed();
        if (name.isEmpty()) {
            return false;
        }
        if (!state->files.contains(name)) {
            state->files.append(name);
        }
        return true;
    }
    if (tokens.at(1) == QStringLiteral("could") && tokens.size() >= 4 &&
        tokens.at(2) == QStringLiteral("not") && tokens.at(3) == QStringLiteral("list")) {
        state->note = line.mid(4).trimmed();
        return true;
    }
    return false;
}
