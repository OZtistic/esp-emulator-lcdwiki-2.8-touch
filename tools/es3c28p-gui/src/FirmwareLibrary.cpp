#include "FirmwareLibrary.hpp"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QUuid>

namespace {

constexpr const char* kSettingsArray = "firmware/customEntries";
constexpr const char* kSettingsSelected = "firmware/selectedId";

} // namespace

QString FirmwareLibrary::demoId() {
    return QStringLiteral("builtin-demo");
}

QString FirmwareLibrary::coremarkId() {
    return QStringLiteral("builtin-coremark");
}

QString FirmwareLibrary::compactButtonName(const QString& name) {
    constexpr qsizetype kMaxLength = 18;
    if (name.size() <= kMaxLength) {
        return name;
    }
    QString suffix;
    const qsizetype open = name.lastIndexOf(QStringLiteral(" ("));
    if (open > 0 && name.endsWith(QLatin1Char(')'))) {
        const QString number = name.mid(open + 2, name.size() - open - 3);
        bool ok = false;
        const int value = number.toInt(&ok);
        if (ok && value > 0 && QString::number(value) == number) {
            suffix = name.mid(open);
        }
    }
    const qsizetype baseBudget = kMaxLength - 3 - suffix.size();
    return name.left(baseBudget).trimmed() + QStringLiteral("...") + suffix;
}

QString FirmwareLibrary::stagedBinName() {
    return QStringLiteral("firmware.bin");
}

QString FirmwareLibrary::stagedElfName() {
    return QStringLiteral("firmware.elf");
}

void FirmwareLibrary::load(const QString& repoRoot) {
    m_repoRoot = QDir::cleanPath(repoRoot);
    m_entries.clear();
    const QDir root(m_repoRoot);

    FirmwareEntry demo;
    demo.id = demoId();
    demo.name = QStringLiteral("ES3C28P Demo");
    demo.binPath = root.filePath(QStringLiteral(
        "firmware/lcdwiki_es3c28p_demo/lcdwiki_es3c28p_demo.bin"));
    demo.elfPath = root.filePath(QStringLiteral(
        "firmware/lcdwiki_es3c28p_demo/build/lcdwiki_es3c28p_demo.elf"));
    demo.builtin = true;
    m_entries.append(demo);

    FirmwareEntry coremark;
    coremark.id = coremarkId();
    coremark.name = QStringLiteral("CoreMark");
    coremark.binPath = root.filePath(QStringLiteral(
        "firmware/coremark_es3c28p/coremark_es3c28p.bin"));
    coremark.elfPath = root.filePath(QStringLiteral(
        "firmware/coremark_es3c28p/build/coremark_es3c28p.elf"));
    coremark.builtin = true;
    m_entries.append(coremark);

    QSettings store;
    const int count = qMin(store.beginReadArray(QLatin1String(kSettingsArray)),
                           kMaxCustomEntries);
    for (int i = 0; i < count; ++i) {
        store.setArrayIndex(i);
        FirmwareEntry entry;
        entry.id = store.value(QStringLiteral("id")).toString().trimmed();
        entry.name = store.value(QStringLiteral("name")).toString().trimmed();
        entry.binPath = store.value(QStringLiteral("binPath")).toString().trimmed();
        entry.elfPath = store.value(QStringLiteral("elfPath")).toString().trimmed();
        entry.builtin = false;
        if (entry.id.isEmpty() || entry.id == demoId() || entry.id == coremarkId() ||
            find(entry.id)) {
            entry.id = QStringLiteral("custom-") +
                       QUuid::createUuid().toString(QUuid::WithoutBraces);
        }
        if (entry.name.isEmpty()) {
            entry.name = QStringLiteral("Firmware");
        }
        if (entry.binPath.isEmpty()) {
            continue;
        }
        m_entries.append(entry);
    }
    store.endArray();

    m_selectedId = store.value(QLatin1String(kSettingsSelected)).toString().trimmed();
    if (!find(m_selectedId)) {
        m_selectedId = demoId();
    }
}

void FirmwareLibrary::save() const {
    QSettings store;
    store.remove(QLatin1String(kSettingsArray));
    QList<const FirmwareEntry*> custom;
    for (const FirmwareEntry& entry : m_entries) {
        if (!entry.builtin) {
            custom.append(&entry);
        }
    }
    store.beginWriteArray(QLatin1String(kSettingsArray), custom.size());
    for (int i = 0; i < custom.size(); ++i) {
        store.setArrayIndex(i);
        store.setValue(QStringLiteral("id"), custom.at(i)->id);
        store.setValue(QStringLiteral("name"), custom.at(i)->name);
        store.setValue(QStringLiteral("binPath"), custom.at(i)->binPath);
        store.setValue(QStringLiteral("elfPath"), custom.at(i)->elfPath);
    }
    store.endArray();
    store.setValue(QLatin1String(kSettingsSelected), m_selectedId);
}

QString FirmwareLibrary::repoRoot() const {
    return m_repoRoot;
}

const QList<FirmwareEntry>& FirmwareLibrary::entries() const {
    return m_entries;
}

const FirmwareEntry* FirmwareLibrary::find(const QString& id) const {
    for (const FirmwareEntry& entry : m_entries) {
        if (entry.id == id) {
            return &entry;
        }
    }
    return nullptr;
}

const FirmwareEntry* FirmwareLibrary::selectedEntry() const {
    return find(m_selectedId);
}

QString FirmwareLibrary::selectedId() const {
    return m_selectedId;
}

bool FirmwareLibrary::setSelectedId(const QString& id) {
    if (!find(id)) {
        return false;
    }
    m_selectedId = id;
    return true;
}

int FirmwareLibrary::customCount() const {
    int count = 0;
    for (const FirmwareEntry& entry : m_entries) {
        if (!entry.builtin) {
            ++count;
        }
    }
    return count;
}

QString FirmwareLibrary::addCustomEntry(const QString& binPath, const QString& elfPath) {
    if (customCount() >= kMaxCustomEntries) {
        return QString();
    }
    const QString bin = normalizePath(binPath);
    if (!isNonEmptyFile(bin)) {
        return QString();
    }
    QString elf = elfPath.trimmed();
    if (elf.isEmpty()) {
        elf = findMatchingElf(bin);
    } else {
        elf = normalizePath(elf);
        if (!isNonEmptyFile(elf)) {
            return QString();
        }
    }

    FirmwareEntry entry;
    entry.id = QStringLiteral("custom-") +
               QUuid::createUuid().toString(QUuid::WithoutBraces);
    entry.name = uniqueName(QFileInfo(bin).completeBaseName());
    entry.binPath = bin;
    entry.elfPath = elf;
    entry.builtin = false;
    m_entries.append(entry);
    return entry.id;
}

bool FirmwareLibrary::setCustomElf(const QString& id, const QString& elfPath) {
    for (FirmwareEntry& entry : m_entries) {
        if (entry.id != id) {
            continue;
        }
        if (entry.builtin) {
            return false;
        }
        const QString path = elfPath.trimmed();
        entry.elfPath = path.isEmpty() ? QString() : normalizePath(path);
        return true;
    }
    return false;
}

bool FirmwareLibrary::removeEntry(const QString& id) {
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries.at(i).id != id) {
            continue;
        }
        if (m_entries.at(i).builtin) {
            return false;
        }
        const bool wasSelected = m_selectedId == id;
        m_entries.removeAt(i);
        if (wasSelected) {
            m_selectedId = find(demoId()) ? demoId() : m_entries.value(0).id;
        }
        return true;
    }
    return false;
}

QString FirmwareLibrary::findMatchingElf(const QString& binPath) {
    const QFileInfo info(binPath);
    const QDir dir = info.absoluteDir();
    const QString base = info.completeBaseName();
    if (base.isEmpty()) {
        return QString();
    }
    const QString sameDir = dir.filePath(base + QStringLiteral(".elf"));
    if (isNonEmptyFile(sameDir)) {
        return QDir::cleanPath(sameDir);
    }
    const QString buildDir = dir.filePath(QStringLiteral("build/") + base + QStringLiteral(".elf"));
    if (isNonEmptyFile(buildDir)) {
        return QDir::cleanPath(buildDir);
    }
    return QString();
}

FirmwareStatus FirmwareLibrary::status(const FirmwareEntry& entry) {
    if (!entryError(entry).isEmpty()) {
        return FirmwareStatus::Missing;
    }
    return entry.elfPath.trimmed().isEmpty() ? FirmwareStatus::NoElf : FirmwareStatus::Ready;
}

QString FirmwareLibrary::statusText(const FirmwareEntry& entry) {
    switch (status(entry)) {
    case FirmwareStatus::Ready:
        return QStringLiteral("Ready");
    case FirmwareStatus::NoElf:
        return QStringLiteral("No ELF");
    case FirmwareStatus::Missing:
    default:
        return QStringLiteral("Missing");
    }
}

bool FirmwareLibrary::hasMissingElf(const FirmwareEntry& entry) {
    const QString path = entry.elfPath.trimmed();
    return !path.isEmpty() && !isNonEmptyFile(path);
}

QString FirmwareLibrary::entryError(const FirmwareEntry& entry) {
    if (entry.binPath.trimmed().isEmpty()) {
        return QStringLiteral("No firmware .bin file is selected.");
    }
    if (!isNonEmptyFile(entry.binPath)) {
        return QStringLiteral("Firmware .bin file is missing or empty: %1").arg(entry.binPath);
    }
    if (hasMissingElf(entry)) {
        return QStringLiteral("Firmware .elf file is missing or empty: %1")
            .arg(entry.elfPath);
    }
    return QString();
}

QString FirmwareLibrary::stageScript(const QString& runFolder, const FirmwareEntry& entry) {
    const QDir dir(runFolder);
    const QString binTmp = shellQuote(dir.filePath(stagedBinName() + QStringLiteral(".tmp")));
    const QString binFinal = shellQuote(dir.filePath(stagedBinName()));
    const QString elfTmp = shellQuote(dir.filePath(stagedElfName() + QStringLiteral(".tmp")));
    const QString elfFinal = shellQuote(dir.filePath(stagedElfName()));
    const bool hasElf = !entry.elfPath.trimmed().isEmpty();

    QString script;
    script += QStringLiteral("set -e\n");
    script += QStringLiteral("mkdir -p %1\n").arg(shellQuote(runFolder));
    script += QStringLiteral("cp \"$(wslpath -u %1)\" %2\n")
                  .arg(shellQuote(entry.binPath), binTmp);
    if (hasElf) {
        script += QStringLiteral("cp \"$(wslpath -u %1)\" %2\n")
                      .arg(shellQuote(entry.elfPath), elfTmp);
    }
    script += QStringLiteral("test -s %1\n").arg(binTmp);
    if (hasElf) {
        script += QStringLiteral("test -s %1\n").arg(elfTmp);
    }
    script += QStringLiteral("mv -f %1 %2\n").arg(binTmp, binFinal);
    if (hasElf) {
        script += QStringLiteral("mv -f %1 %2\n").arg(elfTmp, elfFinal);
    } else {
        script += QStringLiteral("rm -f %1 %2\n").arg(elfTmp, elfFinal);
    }
    script += QStringLiteral("test -s %1\n").arg(binFinal);
    if (hasElf) {
        script += QStringLiteral("test -s %1\n").arg(elfFinal);
    }
    return script;
}

QString FirmwareLibrary::shellQuote(const QString& text) {
    QString escaped = text;
    escaped.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + escaped + QLatin1Char('\'');
}

bool FirmwareLibrary::isNonEmptyFile(const QString& path) {
    const QFileInfo info(path);
    return info.isFile() && info.size() > 0;
}

QString FirmwareLibrary::normalizePath(const QString& path) {
    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty()) {
        return QString();
    }
    return QDir::cleanPath(QFileInfo(trimmed).absoluteFilePath());
}

QString FirmwareLibrary::uniqueName(const QString& baseName) const {
    QString base = baseName.trimmed();
    if (base.isEmpty()) {
        base = QStringLiteral("Firmware");
    }
    const auto nameExists = [this](const QString& name) {
        for (const FirmwareEntry& entry : m_entries) {
            if (entry.name.compare(name, Qt::CaseInsensitive) == 0) {
                return true;
            }
        }
        return false;
    };
    if (!nameExists(base)) {
        return base;
    }
    for (int number = 2; number < 10000; ++number) {
        const QString candidate = QStringLiteral("%1 (%2)").arg(base).arg(number);
        if (!nameExists(candidate)) {
            return candidate;
        }
    }
    return base;
}
