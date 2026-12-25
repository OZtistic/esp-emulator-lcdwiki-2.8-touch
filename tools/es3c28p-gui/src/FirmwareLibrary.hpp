#pragma once

#include <QList>
#include <QString>

struct FirmwareEntry {
    QString id;
    QString name;
    QString binPath;
    QString elfPath;
    bool builtin = false;
};

enum class FirmwareStatus {
    Ready,
    NoElf,
    Missing,
};

// Saved firmware entries, active selection, validation, and WSL staging.
class FirmwareLibrary {
public:
    static constexpr int kMaxCustomEntries = 16;

    static QString demoId();
    static QString coremarkId();
    static QString compactButtonName(const QString& name);
    static QString stagedBinName();
    static QString stagedElfName();

    void load(const QString& repoRoot);
    void save() const;
    QString repoRoot() const;

    const QList<FirmwareEntry>& entries() const;
    const FirmwareEntry* find(const QString& id) const;
    const FirmwareEntry* selectedEntry() const;
    QString selectedId() const;
    bool setSelectedId(const QString& id);

    int customCount() const;
    QString addCustomEntry(const QString& binPath, const QString& elfPath = QString());
    bool setCustomElf(const QString& id, const QString& elfPath);
    bool removeEntry(const QString& id);

    static QString findMatchingElf(const QString& binPath);
    static FirmwareStatus status(const FirmwareEntry& entry);
    static QString statusText(const FirmwareEntry& entry);
    static bool hasMissingElf(const FirmwareEntry& entry);
    static QString entryError(const FirmwareEntry& entry);
    static QString stageScript(const QString& runFolder, const FirmwareEntry& entry);

private:
    static QString shellQuote(const QString& text);
    static bool isNonEmptyFile(const QString& path);
    static QString normalizePath(const QString& path);
    QString uniqueName(const QString& baseName) const;

    QString m_repoRoot;
    QList<FirmwareEntry> m_entries;
    QString m_selectedId;
};
