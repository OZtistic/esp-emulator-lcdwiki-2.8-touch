#include "Fat32Image.hpp"

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QIODevice>
#include <QSet>

#include <cstring>

namespace {

constexpr quint32 kSectorBytes = 512;
constexpr quint32 kReservedSectors = 32;
constexpr quint32 kNumFats = 2;
constexpr quint32 kFsinfoSector = 1;
constexpr quint32 kBackupBootSector = 6;
constexpr quint32 kRootCluster = 2;
constexpr quint32 kMinClusters = 65525;
constexpr quint32 kMaxClusters = 0x0FFFFFF4;
constexpr quint32 kEoc = 0x0FFFFFFF;
constexpr quint32 kEocMin = 0x0FFFFFF8;
constexpr quint32 kFatMask = 0x0FFFFFFF;
constexpr quint32 kDirEntryBytes = 32;
constexpr quint32 kFatEntryBytes = 4;
constexpr quint8 kAttrVolumeId = 0x08;
constexpr quint8 kAttrDirectory = 0x10;
constexpr quint8 kAttrArchive = 0x20;
constexpr quint8 kAttrLfn = 0x0F;
constexpr char kShortAllowedChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789$%'-_@~`!(){}^#&";

quint16 get16(const char* p) {
    return quint16(quint8(p[0])) | quint16(quint16(quint8(p[1])) << 8);
}

quint32 get32(const char* p) {
    return quint32(get16(p)) | (quint32(get16(p + 2)) << 16);
}

void put16(char* p, quint16 value) {
    p[0] = char(value & 0xFF);
    p[1] = char((value >> 8) & 0xFF);
}

void put32(char* p, quint32 value) {
    p[0] = char(value & 0xFF);
    p[1] = char((value >> 8) & 0xFF);
    p[2] = char((value >> 16) & 0xFF);
    p[3] = char((value >> 24) & 0xFF);
}

char byteChar(unsigned value) {
    return static_cast<char>(static_cast<unsigned char>(value));
}

bool setError(QString* error, const QString& text) {
    if (error) {
        *error = text;
    }
    return false;
}

bool isShortAllowed(QChar ch) {
    const ushort value = ch.unicode();
    if (value >= 128) {
        return false;
    }
    const char c = char(value);
    for (const char* p = kShortAllowedChars; *p != '\0'; ++p) {
        if (*p == c) {
            return true;
        }
    }
    return false;
}

QStringList splitPath(const QString& path) {
    QString clean = path;
    clean.replace(QLatin1Char('\\'), QLatin1Char('/'));
    return clean.split(QLatin1Char('/'), Qt::SkipEmptyParts);
}

void dosDateTime(quint16* date, quint16* time) {
    const QDateTime now = QDateTime::currentDateTime();
    const QDate d = now.date();
    const QTime t = now.time();
    int year = d.year() - 1980;
    if (year < 0) {
        year = 0;
    }
    if (year > 127) {
        year = 127;
    }
    *date = quint16((year << 9) | (d.month() << 5) | d.day());
    *time = quint16((t.hour() << 11) | (t.minute() << 5) | (t.second() / 2));
}

quint8 lfnChecksum(const char* shortName) {
    quint8 sum = 0;
    for (int i = 0; i < 11; ++i) {
        sum = quint8(((sum & 1) != 0 ? 0x80 : 0) + (sum >> 1) + quint8(shortName[i]));
    }
    return sum;
}

QByteArray padShortName(const QString& base, const QString& ext) {
    QByteArray out(11, ' ');
    const int baseLen = int(base.size());
    for (int i = 0; i < baseLen && i < 8; ++i) {
        out[i] = base.at(i).toLatin1();
    }
    const int extLen = int(ext.size());
    for (int i = 0; i < extLen && i < 3; ++i) {
        out[8 + i] = ext.at(i).toLatin1();
    }
    return out;
}

QString cleanShortPart(const QString& text, int maxLen) {
    QString out;
    const int len = int(text.size());
    for (int i = 0; i < len && out.size() < maxLen; ++i) {
        const QChar ch = text.at(i);
        if (ch.unicode() >= 128) {
            out.append(QLatin1Char('_'));
            continue;
        }
        const QChar up = ch.toUpper();
        out.append(isShortAllowed(up) ? up : QChar(QLatin1Char('_')));
    }
    return out;
}

void makeShortName(const QString& name, const QSet<QByteArray>& used, QByteArray* shortName,
                   bool* needsLfn) {
    const int firstDot = int(name.indexOf(QLatin1Char('.')));
    const int lastDot = int(name.lastIndexOf(QLatin1Char('.')));
    QString base;
    QString ext;
    if (lastDot > 0) {
        base = name.left(lastDot);
        ext = name.mid(lastDot + 1);
    } else {
        base = name;
    }

    bool simple = lastDot <= 0 || firstDot == lastDot;
    if (firstDot == 0 || base.isEmpty() || base.size() > 8 || ext.size() > 3) {
        simple = false;
    }
    if (simple) {
        const int baseLen = int(base.size());
        for (int i = 0; i < baseLen && simple; ++i) {
            if (!isShortAllowed(base.at(i))) {
                simple = false;
            }
        }
        const int extLen = int(ext.size());
        for (int i = 0; i < extLen && simple; ++i) {
            if (!isShortAllowed(ext.at(i))) {
                simple = false;
            }
        }
    }
    if (simple) {
        const QByteArray raw = padShortName(base, ext);
        if (!used.contains(raw)) {
            *shortName = raw;
            *needsLfn = false;
            return;
        }
    }

    QString cleanBase = cleanShortPart(base, 8);
    if (cleanBase.isEmpty()) {
        cleanBase = QStringLiteral("_");
    }
    const QString cleanExt = cleanShortPart(ext, 3);
    for (int n = 1; n < 1000000; ++n) {
        const QString tail = QStringLiteral("~") + QString::number(n);
        QString basePart = cleanBase.left(8 - int(tail.size()));
        if (basePart.isEmpty()) {
            basePart = QStringLiteral("_");
        }
        const QByteArray raw = padShortName(basePart + tail, cleanExt);
        if (!used.contains(raw)) {
            *shortName = raw;
            *needsLfn = true;
            return;
        }
    }
    *shortName = padShortName(QStringLiteral("FILE~1"), cleanExt);
    *needsLfn = true;
}

QByteArray makeLfnEntry(quint8 sequence, const char* shortName, const QString& name, int part) {
    static const int kCharOffsets[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
    QByteArray entry(32, '\0');
    entry[0] = char(sequence);
    entry[11] = char(kAttrLfn);
    entry[12] = 0;
    entry[13] = char(lfnChecksum(shortName));
    entry[26] = 0;
    entry[27] = 0;
    const int nameLen = int(name.size());
    char* data = entry.data();
    for (int i = 0; i < 13; ++i) {
        const int index = part * 13 + i;
        quint16 value = 0xFFFF;
        if (index < nameLen) {
            value = name.at(index).unicode();
        } else if (index == nameLen) {
            value = 0x0000;
        }
        put16(data + kCharOffsets[i], value);
    }
    return entry;
}

QString shortEntryName(const char* raw, quint8 ntRes) {
    QByteArray base(raw, 8);
    while (base.endsWith(' ')) {
        base.chop(1);
    }
    QByteArray ext(raw + 8, 3);
    while (ext.endsWith(' ')) {
        ext.chop(1);
    }
    QString name = QString::fromLatin1(base);
    if ((ntRes & 0x08) != 0) {
        name = name.toLower();
    }
    if (!ext.isEmpty()) {
        QString extText = QString::fromLatin1(ext);
        if ((ntRes & 0x10) != 0) {
            extText = extText.toLower();
        }
        name += QLatin1Char('.') + extText;
    }
    return name;
}

QByteArray makeShortDirEntry(const QByteArray& short11, quint8 attr, quint32 firstCluster,
                             quint32 size) {
    QByteArray entry(32, '\0');
    for (int i = 0; i < 11; ++i) {
        entry[i] = short11[i];
    }
    entry[11] = char(attr);
    entry[12] = 0;
    quint16 date = 0;
    quint16 time = 0;
    dosDateTime(&date, &time);
    char* data = entry.data();
    put16(data + 14, time);
    put16(data + 16, date);
    put16(data + 18, date);
    put16(data + 20, quint16((firstCluster >> 16) & 0xFFFF));
    put16(data + 22, time);
    put16(data + 24, date);
    put16(data + 26, quint16(firstCluster & 0xFFFF));
    put32(data + 28, size);
    return entry;
}

// False when Windows rejects the name as a file or folder name.
bool isSafeWindowsName(const QString& name) {
    if (name.isEmpty() || name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' '))) {
        return false;
    }
    for (const QChar ch : name) {
        const ushort value = ch.unicode();
        if (value < 0x20) {
            return false;
        }
        switch (value) {
        case '<':
        case '>':
        case ':':
        case '"':
        case '/':
        case '\\':
        case '|':
        case '?':
        case '*':
            return false;
        default:
            break;
        }
    }
    QString base = name;
    const int dot = int(base.indexOf(QLatin1Char('.')));
    if (dot >= 0) {
        base = base.left(dot);
    }
    while (base.endsWith(QLatin1Char(' ')) || base.endsWith(QLatin1Char('.'))) {
        base.chop(1);
    }
    base = base.toUpper();
    static const char* const kReserved[] = {
        "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5",
        "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4",
        "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    for (const char* reserved : kReserved) {
        if (base == QLatin1String(reserved)) {
            return false;
        }
    }
    return true;
}

} // namespace

Fat32Image::~Fat32Image() {
    close();
}

bool Fat32Image::create(const QString& path, quint64 sizeBytes, const QString& label,
                        QString* error) {
    if (error) {
        error->clear();
    }
    const quint64 totalSectors = sizeBytes / kSectorBytes;
    if (totalSectors == 0 || totalSectors > 0xFFFFFFF0ull) {
        return setError(error,
                        QStringLiteral("The image size must be at least 33 MiB and at most 2 TiB."));
    }

    quint32 spc = 0;
    quint32 fatSize = 0;
    quint64 dataStart = 0;
    quint32 clusterCount = 0;
    for (quint32 candidate = 1; candidate <= 128; candidate <<= 1) {
        if (totalSectors <= kReservedSectors) {
            break;
        }
        quint64 fat = 1;
        quint64 clusters = 0;
        for (int pass = 0; pass < 64; ++pass) {
            if (totalSectors <= kReservedSectors + quint64(kNumFats) * fat) {
                clusters = 0;
                break;
            }
            const quint64 dataSectors = totalSectors - kReservedSectors - quint64(kNumFats) * fat;
            clusters = dataSectors / candidate;
            const quint64 need = (clusters + 2 + 127) / 128;
            // Use the first FAT size that fits the cluster count. A larger
            // FAT gives fewer clusters, so the loop only moves up.
            if (need <= fat) {
                break;
            }
            fat = need;
            if (pass == 63) {
                clusters = 0;
            }
        }
        if (clusters >= kMinClusters && clusters <= kMaxClusters && fat <= 0xFFFFFFFFull) {
            spc = candidate;
            fatSize = quint32(fat);
            dataStart = kReservedSectors + quint64(kNumFats) * fatSize;
            clusterCount = quint32((totalSectors - dataStart) / spc);
            break;
        }
    }
    if (spc == 0) {
        return setError(error,
                        QStringLiteral("The image size must be at least 33 MiB and at most 2 TiB."));
    }
    if (clusterCount < 2) {
        return setError(error, QStringLiteral("The image has no room for a root folder."));
    }

    QString cleanLabel = label.trimmed().toUpper();
    QString label11;
    for (const QChar ch : cleanLabel) {
        if (label11.size() >= 11) {
            break;
        }
        label11.append(isShortAllowed(ch) ? ch : QChar(QLatin1Char('_')));
    }
    while (label11.size() < 11) {
        label11.append(QLatin1Char(' '));
    }
    if (label11.trimmed().isEmpty()) {
        label11 = QStringLiteral("NO NAME    ");
    }

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return setError(error, QStringLiteral("Cannot create the image file: ") + file.errorString());
    }
    if (!file.resize(qint64(totalSectors * kSectorBytes))) {
        const QString why = file.errorString();
        file.close();
        QFile::remove(path);
        return setError(error, QStringLiteral("Cannot size the image file: ") + why);
    }

    const auto writeAt = [&file](quint64 offset, const char* data, quint64 size) {
        if (!file.seek(qint64(offset))) {
            return false;
        }
        return file.write(data, qint64(size)) == qint64(size);
    };

    char boot[kSectorBytes] = {};
    boot[0] = byteChar(0xEB);
    boot[1] = char(0x58);
    boot[2] = byteChar(0x90);
    std::memcpy(boot + 3, "MSWIN4.1", 8);
    put16(boot + 11, quint16(kSectorBytes));
    boot[13] = char(spc);
    put16(boot + 14, quint16(kReservedSectors));
    boot[16] = char(kNumFats);
    put16(boot + 17, 0);
    put16(boot + 19, 0);
    boot[21] = byteChar(0xF8);
    put16(boot + 22, 0);
    put16(boot + 24, 63);
    put16(boot + 26, 255);
    put32(boot + 28, 0);
    put32(boot + 32, quint32(totalSectors));
    put32(boot + 36, fatSize);
    put32(boot + 40, 0);
    put32(boot + 42, 0);
    put32(boot + 44, kRootCluster);
    put16(boot + 48, quint16(kFsinfoSector));
    put16(boot + 50, quint16(kBackupBootSector));
    boot[64] = byteChar(0x80);
    boot[65] = 0;
    boot[66] = char(0x29);
    put32(boot + 67, 0x45533343u);
    const QByteArray labelBytes = label11.toLatin1();
    std::memcpy(boot + 71, labelBytes.constData(), 11);
    std::memcpy(boot + 82, "FAT32   ", 8);
    boot[510] = char(0x55);
    boot[511] = byteChar(0xAA);

    char info[kSectorBytes] = {};
    put32(info, 0x41615252u);
    put32(info + 484, 0x61417272u);
    put32(info + 488, clusterCount - 1);
    put32(info + 492, 3);
    put32(info + 508, 0xAA550000u);

    char fatHead[kSectorBytes] = {};
    put32(fatHead, 0x0FFFFFF8u);
    put32(fatHead + 4, 0x0FFFFFFFu);
    put32(fatHead + 8, kEoc);

    const QByteArray zeroData(int(quint64(spc) * kSectorBytes), '\0');

    const auto sectorBytes = [](quint64 sector) { return sector * kSectorBytes; };
    bool ok = writeAt(0, boot, kSectorBytes) &&
              writeAt(sectorBytes(kFsinfoSector), info, kSectorBytes);
    if (ok && totalSectors > kBackupBootSector + 1) {
        ok = writeAt(sectorBytes(kBackupBootSector), boot, kSectorBytes) &&
             writeAt(sectorBytes(kBackupBootSector + 1), info, kSectorBytes);
    }
    for (quint32 copy = 0; ok && copy < kNumFats; ++copy) {
        const quint64 fatAt = quint64(kReservedSectors + copy * fatSize) * kSectorBytes;
        ok = writeAt(fatAt, fatHead, kSectorBytes);
    }
    if (ok) {
        // The root volume-label entry must match the boot sector label.
        QByteArray rootData = zeroData;
        std::memcpy(rootData.data(), labelBytes.constData(), 11);
        rootData[11] = byteChar(kAttrVolumeId);
        ok = writeAt(sectorBytes(dataStart), rootData.constData(),
                     quint64(rootData.size()));
    }
    if (ok && !file.flush()) {
        ok = false;
    }
    file.close();
    if (!ok) {
        QFile::remove(path);
        return setError(error, QStringLiteral("Cannot write the new image file."));
    }
    return true;
}

bool Fat32Image::open(const QString& path, QString* error) {
    if (error) {
        error->clear();
    }
    close();
    m_file.setFileName(path);
    if (!m_file.open(QIODevice::ReadWrite)) {
        const QString why = m_file.errorString();
        m_file.setFileName(QString());
        return setError(error, QStringLiteral("Cannot open the image for reading and writing: ") +
                                   why);
    }
    m_path = path;
    const auto reject = [&](const QString& text) {
        close();
        return setError(error, text);
    };

    const qint64 fileBytes = m_file.size();
    if (fileBytes < qint64(kSectorBytes)) {
        return reject(QStringLiteral("The file is too small to be a disk image."));
    }
    char boot[kSectorBytes];
    if (!readBytes(0, boot, kSectorBytes)) {
        return reject(QStringLiteral("Cannot read the boot sector."));
    }
    if (quint8(boot[510]) != 0x55 || quint8(boot[511]) != 0xAA) {
        return reject(QStringLiteral("This file is not a disk image (no boot signature)."));
    }
    if (get16(boot + 11) != kSectorBytes) {
        return reject(QStringLiteral("Only FAT32 images with 512-byte sectors are supported."));
    }
    const quint32 spc = quint8(boot[13]);
    if (spc == 0 || spc > 128 || (spc & (spc - 1)) != 0) {
        return reject(QStringLiteral("The image has an invalid cluster size."));
    }
    const quint32 reserved = get16(boot + 14);
    const quint32 numFats = quint8(boot[16]);
    const quint32 rootEntries = get16(boot + 17);
    const quint32 fatSize16 = get16(boot + 22);
    const quint32 total16 = get16(boot + 19);
    const quint32 total32 = get32(boot + 32);
    const quint32 fatSize32 = get32(boot + 36);
    const quint64 totalSectors = total32 != 0 ? quint64(total32) : quint64(total16);
    const quint32 rootCluster = get32(boot + 44);
    const QByteArray fsType = QByteArray(boot + 82, 8).trimmed();
    if (rootEntries != 0 || fatSize16 != 0 || fatSize32 == 0 ||
        (!fsType.isEmpty() && !fsType.startsWith("FAT32"))) {
        return reject(QStringLiteral("This image is not FAT32."));
    }
    if (reserved == 0 || numFats == 0 || rootCluster < 2 || totalSectors == 0) {
        return reject(QStringLiteral("The FAT32 boot sector is not valid."));
    }
    const quint64 dataStart = quint64(reserved) + quint64(numFats) * fatSize32;
    if (totalSectors <= dataStart) {
        return reject(QStringLiteral("The FAT32 boot sector is not valid."));
    }
    const quint64 clusterCount64 = (totalSectors - dataStart) / spc;
    if (clusterCount64 < kMinClusters || clusterCount64 > kMaxClusters) {
        return reject(QStringLiteral("This image is not FAT32 (it has %1 clusters).")
                          .arg(clusterCount64));
    }
    if (quint64(fileBytes) < totalSectors * kSectorBytes) {
        return reject(QStringLiteral("The image file is shorter than its FAT32 size."));
    }

    m_sectorsPerCluster = spc;
    m_reservedSectors = reserved;
    m_numFats = numFats;
    m_fatSizeSectors = fatSize32;
    m_rootCluster = rootCluster;
    m_totalSectors = totalSectors;
    m_dataStartSector = dataStart;
    m_clusterCount = quint32(clusterCount64);
    const quint32 fsinfo = get16(boot + 48);
    m_fsinfoSector = (fsinfo >= 1 && fsinfo < reserved) ? fsinfo : 1;
    m_label = QString::fromLatin1(QByteArray(boot + 71, 11)).trimmed();
    if (m_label.isEmpty()) {
        m_label = QStringLiteral("NO NAME");
    }

    QVector<quint32> rootChain;
    QString chainError;
    if (!readChain(m_rootCluster, &rootChain, &chainError)) {
        return reject(chainError.isEmpty() ? QStringLiteral("The root folder is not valid.")
                                           : chainError);
    }

    m_freeClusters = 0;
    m_nextFree = 0;
    const quint32 entryCount = m_clusterCount + 2;
    const quint32 entriesPerChunk = 16384;
    QByteArray chunk;
    for (quint32 start = 2; start < entryCount; start += entriesPerChunk) {
        const quint32 count = qMin<quint32>(entriesPerChunk, entryCount - start);
        chunk.resize(int(count) * 4);
        if (!readBytes(fatOffset(0) + quint64(start) * kFatEntryBytes, chunk.data(),
                       quint64(count) * kFatEntryBytes)) {
            return reject(QStringLiteral("Cannot read the FAT."));
        }
        for (quint32 i = 0; i < count; ++i) {
            if ((get32(chunk.constData() + int(i) * 4) & kFatMask) == 0) {
                ++m_freeClusters;
                if (m_nextFree == 0) {
                    m_nextFree = start + i;
                }
            }
        }
    }
    if (m_nextFree == 0) {
        m_nextFree = 2;
    }
    return true;
}

void Fat32Image::close() {
    if (m_file.isOpen()) {
        m_file.flush();
        m_file.close();
    }
    m_path.clear();
    m_label.clear();
    m_sectorsPerCluster = 0;
    m_reservedSectors = 0;
    m_numFats = 0;
    m_fatSizeSectors = 0;
    m_rootCluster = 0;
    m_totalSectors = 0;
    m_dataStartSector = 0;
    m_clusterCount = 0;
    m_fsinfoSector = 0;
    m_freeClusters = 0;
    m_nextFree = 2;
}

bool Fat32Image::isOpen() const {
    return m_file.isOpen();
}

quint64 Fat32Image::totalBytes() const {
    return m_totalSectors * kSectorBytes;
}

quint64 Fat32Image::freeBytes() const {
    return quint64(m_freeClusters) * clusterBytes();
}

quint32 Fat32Image::clusterBytes() const {
    return m_sectorsPerCluster * kSectorBytes;
}

quint32 Fat32Image::entriesPerCluster() const {
    return clusterBytes() / kDirEntryBytes;
}

quint64 Fat32Image::sectorOffset(quint64 sector) const {
    return sector * kSectorBytes;
}

quint64 Fat32Image::clusterOffset(quint32 cluster) const {
    return sectorOffset(m_dataStartSector + quint64(cluster - 2) * m_sectorsPerCluster);
}

quint64 Fat32Image::fatOffset(quint32 copy) const {
    return sectorOffset(quint64(m_reservedSectors) + quint64(copy) * m_fatSizeSectors);
}

bool Fat32Image::readBytes(quint64 offset, char* data, quint64 size) const {
    if (!m_file.isOpen() || !m_file.seek(qint64(offset))) {
        return false;
    }
    quint64 done = 0;
    while (done < size) {
        const qint64 got = m_file.read(data + done, qint64(size - done));
        if (got <= 0) {
            return false;
        }
        done += quint64(got);
    }
    return true;
}

bool Fat32Image::writeBytes(quint64 offset, const char* data, quint64 size) {
    if (!m_file.isOpen() || !m_file.seek(qint64(offset))) {
        return false;
    }
    quint64 done = 0;
    while (done < size) {
        const qint64 put = m_file.write(data + done, qint64(size - done));
        if (put <= 0) {
            return false;
        }
        done += quint64(put);
    }
    return true;
}

bool Fat32Image::fatValue(quint32 cluster, quint32* value, QString* error) const {
    char raw[kFatEntryBytes];
    if (!readBytes(fatOffset(0) + quint64(cluster) * kFatEntryBytes, raw, kFatEntryBytes)) {
        return setError(error, QStringLiteral("Cannot read the FAT."));
    }
    *value = get32(raw) & kFatMask;
    return true;
}

bool Fat32Image::setFatValue(quint32 cluster, quint32 value, QString* error) {
    char raw[kFatEntryBytes];
    put32(raw, value & kFatMask);
    for (quint32 copy = 0; copy < m_numFats; ++copy) {
        if (!writeBytes(fatOffset(copy) + quint64(cluster) * kFatEntryBytes, raw,
                        kFatEntryBytes)) {
            return setError(error, QStringLiteral("Cannot write the FAT."));
        }
    }
    return true;
}

bool Fat32Image::readChain(quint32 first, QVector<quint32>* chain, QString* error) const {
    chain->clear();
    if (first == 0) {
        return true;
    }
    const quint32 maxCluster = m_clusterCount + 1;
    QSet<quint32> seen;
    quint32 cluster = first;
    while (true) {
        if (cluster < 2 || cluster > maxCluster || seen.contains(cluster)) {
            return setError(error, QStringLiteral("The file or folder has a bad cluster link."));
        }
        seen.insert(cluster);
        chain->append(cluster);
        quint32 next = 0;
        if (!fatValue(cluster, &next, error)) {
            return false;
        }
        if (next >= kEocMin) {
            break;
        }
        if (next == 0) {
            return setError(error, QStringLiteral("The file or folder chain ends too early."));
        }
        cluster = next;
    }
    return true;
}

bool Fat32Image::allocateChain(quint32 count, QVector<quint32>* chain, QString* error) {
    chain->clear();
    if (count == 0) {
        return true;
    }
    if (count > m_freeClusters) {
        return setError(error, QStringLiteral("Not enough free space on the card image."));
    }
    const quint32 maxCluster = m_clusterCount + 1;
    QVector<quint32> found;
    found.reserve(int(count));
    quint32 cluster = m_nextFree;
    if (cluster < 2 || cluster > maxCluster) {
        cluster = 2;
    }
    for (quint64 step = 0; step < m_clusterCount && found.size() < int(count); ++step) {
        quint32 value = 0;
        if (!fatValue(cluster, &value, error)) {
            return false;
        }
        if (value == 0) {
            found.append(cluster);
        }
        ++cluster;
        if (cluster > maxCluster) {
            cluster = 2;
        }
    }
    if (found.size() != int(count)) {
        return setError(error, QStringLiteral("Not enough free space on the card image."));
    }
    const int foundCount = int(found.size());
    for (int i = 0; i < foundCount; ++i) {
        const quint32 next = (i + 1 < foundCount) ? found.at(i + 1) : kEoc;
        if (!setFatValue(found.at(i), next, error)) {
            for (int j = 0; j < i; ++j) {
                setFatValue(found.at(j), 0, nullptr);
            }
            return false;
        }
    }
    m_freeClusters -= quint32(foundCount);
    m_nextFree = cluster;
    if (!writeFsinfo(error)) {
        for (const quint32 item : found) {
            setFatValue(item, 0, nullptr);
        }
        m_freeClusters += quint32(foundCount);
        return false;
    }
    *chain = found;
    return true;
}

bool Fat32Image::freeChain(const QVector<quint32>& chain, QString* error) {
    if (chain.isEmpty()) {
        return true;
    }
    for (const quint32 cluster : chain) {
        if (!setFatValue(cluster, 0, error)) {
            return false;
        }
        ++m_freeClusters;
        if (m_nextFree < 2 || cluster < m_nextFree) {
            m_nextFree = cluster;
        }
    }
    return writeFsinfo(error);
}

bool Fat32Image::writeFsinfo(QString* error) {
    char info[kSectorBytes] = {};
    put32(info, 0x41615252u);
    put32(info + 484, 0x61417272u);
    put32(info + 488, m_freeClusters);
    put32(info + 492, m_nextFree);
    put32(info + 508, 0xAA550000u);
    if (!writeBytes(sectorOffset(m_fsinfoSector), info, kSectorBytes)) {
        return setError(error, QStringLiteral("Cannot write the FSInfo sector."));
    }
    if (m_fsinfoSector == 1 && m_reservedSectors > kBackupBootSector + 1) {
        if (!writeBytes(sectorOffset(kBackupBootSector + 1), info, kSectorBytes)) {
            return setError(error, QStringLiteral("Cannot write the backup FSInfo sector."));
        }
    }
    return true;
}

bool Fat32Image::zeroCluster(quint32 cluster, QString* error) {
    const QByteArray zeros(int(clusterBytes()), '\0');
    if (!writeBytes(clusterOffset(cluster), zeros.constData(), quint64(zeros.size()))) {
        return setError(error, QStringLiteral("Cannot write the card image data."));
    }
    return true;
}

bool Fat32Image::readDirRecords(const QVector<quint32>& clusters, QVector<DirRecord>* records,
                                QString* error) const {
    records->clear();
    const int epc = int(entriesPerCluster());
    const int totalSlots = int(clusters.size()) * epc;
    QString lfnName;
    quint8 lfnExpectedSum = 0;
    int lfnStartSlot = 0;
    int lfnNext = 0;
    bool lfnValid = false;
    const auto resetLfn = [&]() {
        lfnName.clear();
        lfnStartSlot = 0;
        lfnNext = 0;
        lfnValid = false;
    };
    static const int kCharOffsets[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
    for (int slot = 0; slot < totalSlots; ++slot) {
        char raw[kDirEntryBytes];
        if (!readBytes(clusterOffset(clusters.at(slot / epc)) +
                           quint64(slot % epc) * kDirEntryBytes,
                       raw, kDirEntryBytes)) {
            return setError(error, QStringLiteral("Cannot read the folder data."));
        }
        const quint8 first = quint8(raw[0]);
        if (first == 0x00) {
            break;
        }
        if (first == 0xE5) {
            resetLfn();
            continue;
        }
        const quint8 attr = quint8(raw[11]);
        if ((attr & 0x3Fu) == kAttrLfn) {
            const int ord = first & 0x1F;
            if (ord < 1 || ord > 20) {
                resetLfn();
                continue;
            }
            if ((first & 0x40) != 0) {
                lfnName.clear();
                lfnStartSlot = slot;
                lfnNext = ord;
                lfnValid = true;
                lfnExpectedSum = quint8(raw[13]);
            }
            if (!lfnValid || ord != lfnNext) {
                resetLfn();
                continue;
            }
            QString part;
            bool ended = false;
            for (int i = 0; i < 13; ++i) {
                const quint16 value = get16(raw + kCharOffsets[i]);
                if (value == 0x0000) {
                    ended = true;
                    continue;
                }
                if (value == 0xFFFF || ended) {
                    continue;
                }
                part.append(QChar(value));
            }
            lfnName = part + lfnName;
            --lfnNext;
            continue;
        }

        const QByteArray shortRaw(raw, 11);
        const bool lfnMatch = lfnValid && lfnNext == 0 &&
                              lfnChecksum(shortRaw.constData()) == lfnExpectedSum;
        const int slotCount = lfnMatch ? (slot - lfnStartSlot + 1) : 1;
        const int startSlot = lfnMatch ? lfnStartSlot : slot;
        const QString name =
            lfnMatch ? lfnName : shortEntryName(shortRaw.constData(), quint8(raw[12]));
        resetLfn();
        if ((attr & kAttrVolumeId) != 0) {
            continue;
        }
        if (name == QStringLiteral(".") || name == QStringLiteral("..")) {
            continue;
        }
        DirRecord rec;
        rec.name = name;
        rec.shortName = shortRaw;
        rec.isDir = (attr & kAttrDirectory) != 0;
        rec.firstCluster = (quint32(get16(raw + 20)) << 16) | quint32(get16(raw + 26));
        rec.size = get32(raw + 28);
        rec.firstSlot = startSlot;
        rec.slotCount = slotCount;
        records->append(rec);
    }
    return true;
}

bool Fat32Image::resolveDir(const QString& path, quint32* dirCluster,
                            QVector<quint32>* clusters, QString* error) const {
    if (!isOpen()) {
        return setError(error, QStringLiteral("No image is open."));
    }
    quint32 current = m_rootCluster;
    const QStringList parts = splitPath(path);
    for (const QString& part : parts) {
        QVector<quint32> chain;
        if (!readChain(current, &chain, error)) {
            return false;
        }
        QVector<DirRecord> records;
        if (!readDirRecords(chain, &records, error)) {
            return false;
        }
        bool found = false;
        for (const DirRecord& rec : records) {
            if (rec.isDir && rec.name.compare(part, Qt::CaseInsensitive) == 0) {
                current = rec.firstCluster;
                found = true;
                break;
            }
        }
        if (!found) {
            return setError(error, QStringLiteral("Folder not found: ") + part);
        }
        if (current < 2 || current > m_clusterCount + 1) {
            return setError(error, QStringLiteral("The folder points outside the image."));
        }
    }
    if (dirCluster) {
        *dirCluster = current;
    }
    if (clusters && !readChain(current, clusters, error)) {
        return false;
    }
    return true;
}

bool Fat32Image::resolveEntry(const QString& path, QVector<quint32>* parentClusters,
                              DirRecord* record, QString* error) const {
    if (!isOpen()) {
        return setError(error, QStringLiteral("No image is open."));
    }
    const QStringList parts = splitPath(path);
    if (parts.isEmpty()) {
        return setError(error, QStringLiteral("The folder root is not a file."));
    }
    const QString parent = parts.size() == 1
                               ? QString()
                               : parts.mid(0, int(parts.size()) - 1).join(QLatin1Char('/'));
    quint32 parentCluster = 0;
    QVector<quint32> chain;
    if (!resolveDir(parent, &parentCluster, &chain, error)) {
        return false;
    }
    QVector<DirRecord> records;
    if (!readDirRecords(chain, &records, error)) {
        return false;
    }
    for (const DirRecord& rec : records) {
        if (rec.name.compare(parts.last(), Qt::CaseInsensitive) == 0) {
            if (parentClusters) {
                *parentClusters = chain;
            }
            if (record) {
                *record = rec;
            }
            return true;
        }
    }
    return setError(error, QStringLiteral("Not found: ") + parts.last());
}

bool Fat32Image::readEntryAt(const QVector<quint32>& clusters, int slot, QByteArray* entry,
                             QString* error) const {
    const int epc = int(entriesPerCluster());
    const int clusterIndex = slot / epc;
    if (slot < 0 || clusterIndex < 0 || clusterIndex >= int(clusters.size())) {
        return setError(error, QStringLiteral("The folder entry is outside the folder data."));
    }
    const quint64 offset =
        clusterOffset(clusters.at(clusterIndex)) + quint64(slot % epc) * kDirEntryBytes;
    entry->resize(int(kDirEntryBytes));
    if (!readBytes(offset, entry->data(), kDirEntryBytes)) {
        return setError(error, QStringLiteral("Cannot read the folder entry."));
    }
    return true;
}

bool Fat32Image::writeEntryAt(const QVector<quint32>& clusters, int slot,
                              const QByteArray& entry, QString* error) {
    const int epc = int(entriesPerCluster());
    const int clusterIndex = slot / epc;
    if (slot < 0 || clusterIndex < 0 || clusterIndex >= int(clusters.size())) {
        return setError(error, QStringLiteral("The folder entry is outside the folder data."));
    }
    const quint64 offset =
        clusterOffset(clusters.at(clusterIndex)) + quint64(slot % epc) * kDirEntryBytes;
    if (!writeBytes(offset, entry.constData(), kDirEntryBytes)) {
        return setError(error, QStringLiteral("Cannot write the folder entry."));
    }
    return true;
}

bool Fat32Image::findFreeSlots(QVector<quint32>* clusters, int need, int* firstSlot,
                               int* oldEndSlot, QString* error) {
    const int epc = int(entriesPerCluster());
    int totalSlots = int(clusters->size()) * epc;
    int endSlot = -1;
    for (int slot = 0; slot < totalSlots; ++slot) {
        QByteArray entry;
        if (!readEntryAt(*clusters, slot, &entry, error)) {
            return false;
        }
        if (entry.at(0) == 0x00) {
            endSlot = slot;
            break;
        }
    }
    if (endSlot < 0) {
        endSlot = totalSlots;
    }
    int runStart = -1;
    int runLength = 0;
    // A free slot is a deleted entry or any slot at or after the end marker.
    for (int slot = 0; slot < endSlot + need; ++slot) {
        bool freeSlot = slot >= endSlot;
        if (!freeSlot) {
            QByteArray entry;
            if (!readEntryAt(*clusters, slot, &entry, error)) {
                return false;
            }
            freeSlot = entry.at(0) == byteChar(0xE5);
        }
        if (freeSlot) {
            if (runLength == 0) {
                runStart = slot;
            }
            ++runLength;
            if (runLength >= need) {
                break;
            }
        } else {
            runStart = -1;
            runLength = 0;
        }
    }
    if (runStart < 0 || runLength < need) {
        runStart = endSlot;
    }

    while (int(clusters->size()) * epc < runStart + need) {
        QVector<quint32> extra;
        if (!allocateChain(1, &extra, error)) {
            return false;
        }
        const quint32 newCluster = extra.first();
        if (!zeroCluster(newCluster, error)) {
            freeChain(extra, nullptr);
            return false;
        }
        if (!setFatValue(clusters->last(), newCluster, error)) {
            freeChain(extra, nullptr);
            return false;
        }
        clusters->append(newCluster);
    }
    *firstSlot = runStart;
    if (oldEndSlot) {
        *oldEndSlot = endSlot;
    }
    return true;
}

bool Fat32Image::appendDirectoryEntry(QVector<quint32>* clusters, const QString& name, bool isDir,
                                      quint32 firstCluster, quint32 size, QString* error) {
    QVector<DirRecord> records;
    if (!readDirRecords(*clusters, &records, error)) {
        return false;
    }
    QSet<QByteArray> used;
    for (const DirRecord& rec : records) {
        if (rec.name.compare(name, Qt::CaseInsensitive) == 0) {
            return setError(error,
                            QStringLiteral("An item named '%1' already exists.").arg(name));
        }
        used.insert(rec.shortName);
    }
    QByteArray shortName;
    bool needsLfn = false;
    makeShortName(name, used, &shortName, &needsLfn);
    const int nameLen = int(name.size());
    const int lfnCount = needsLfn ? (nameLen + 12) / 13 : 0;
    const int need = lfnCount + 1;
    int firstSlot = 0;
    int oldEnd = 0;
    if (!findFreeSlots(clusters, need, &firstSlot, &oldEnd, error)) {
        return false;
    }
    QVector<QByteArray> entries;
    for (int seq = lfnCount; seq >= 1; --seq) {
        const quint8 sequence =
            quint8(seq | (seq == lfnCount ? 0x40 : 0));
        entries.append(makeLfnEntry(sequence, shortName.constData(), name, seq - 1));
    }
    entries.append(makeShortDirEntry(shortName, isDir ? kAttrDirectory : kAttrArchive,
                                     firstCluster, size));
    const int entryCount = int(entries.size());
    for (int i = 0; i < entryCount; ++i) {
        if (!writeEntryAt(*clusters, firstSlot + i, entries.at(i), error)) {
            // Mark the entries that were already written as deleted.
            for (int j = 0; j < i; ++j) {
                QByteArray undo;
                if (readEntryAt(*clusters, firstSlot + j, &undo, nullptr)) {
                    undo[0] = byteChar(0xE5);
                    writeEntryAt(*clusters, firstSlot + j, undo, nullptr);
                }
            }
            return false;
        }
    }
    // A zero end marker hides anything left in the slots past the old end.
    const int after = firstSlot + need;
    const int totalSlots = int(clusters->size()) * int(entriesPerCluster());
    if (after >= oldEnd && after < totalSlots) {
        const QByteArray zero(int(kDirEntryBytes), '\0');
        if (!writeEntryAt(*clusters, after, zero, error)) {
            return false;
        }
    }
    return true;
}

bool Fat32Image::list(const QString& dir, QVector<FatEntry>* entries, QString* error) const {
    if (error) {
        error->clear();
    }
    entries->clear();
    QVector<quint32> clusters;
    if (!resolveDir(dir, nullptr, &clusters, error)) {
        return false;
    }
    QVector<DirRecord> records;
    if (!readDirRecords(clusters, &records, error)) {
        return false;
    }
    for (const DirRecord& rec : records) {
        FatEntry entry;
        entry.name = rec.name;
        entry.isDir = rec.isDir;
        entry.size = rec.size;
        entries->append(entry);
    }
    return true;
}

bool Fat32Image::readFile(const QString& file, QByteArray* data, QString* error) const {
    if (!isOpen()) {
        return setError(error, QStringLiteral("No image is open."));
    }
    QVector<quint32> parentClusters;
    DirRecord rec;
    if (!resolveEntry(file, &parentClusters, &rec, error)) {
        return false;
    }
    if (rec.isDir) {
        return setError(error, QStringLiteral("'%1' is a folder.").arg(rec.name));
    }
    data->clear();
    if (rec.size == 0) {
        return true;
    }
    const quint64 cbytes = clusterBytes();
    QVector<quint32> chain;
    if (!readChain(rec.firstCluster, &chain, error)) {
        return false;
    }
    if (quint64(chain.size()) * cbytes < rec.size) {
        return setError(error, QStringLiteral("The file data is shorter than its size."));
    }
    if (rec.size <= 64ull * 1024 * 1024) {
        data->reserve(qsizetype(rec.size));
    }
    quint64 remaining = rec.size;
    QByteArray buffer;
    for (const quint32 cluster : chain) {
        if (remaining == 0) {
            break;
        }
        const quint64 amount = qMin<quint64>(cbytes, remaining);
        buffer.resize(int(amount));
        if (!readBytes(clusterOffset(cluster), buffer.data(), amount)) {
            return setError(error, QStringLiteral("Cannot read the file data."));
        }
        data->append(buffer);
        remaining -= amount;
    }
    if (remaining != 0) {
        return setError(error, QStringLiteral("The file data is shorter than its size."));
    }
    return true;
}

bool Fat32Image::addFile(const QString& dir, const QString& name, const QString& sourcePath,
                         QString* error) {
    if (error) {
        error->clear();
    }
    QFile source(sourcePath);
    if (!source.open(QIODevice::ReadOnly)) {
        return setError(error, QStringLiteral("Cannot open the source file: ") + sourcePath);
    }
    return addFileFromSource(dir, name, &source, quint64(source.size()), error);
}

bool Fat32Image::addFileData(const QString& dir, const QString& name, const QByteArray& data,
                             QString* error) {
    if (error) {
        error->clear();
    }
    QBuffer buffer;
    buffer.setData(data);
    if (!buffer.open(QIODevice::ReadOnly)) {
        return setError(error, QStringLiteral("Cannot read the file data."));
    }
    return addFileFromSource(dir, name, &buffer, quint64(data.size()), error);
}

bool Fat32Image::addFileFromSource(const QString& dir, const QString& name, QIODevice* source,
                                   quint64 size, QString* error) {
    if (!isOpen()) {
        return setError(error, QStringLiteral("No image is open."));
    }
    if (!isValidName(name, error)) {
        return false;
    }
    if (size > 0xFFFFFFFFull) {
        return setError(error, QStringLiteral("A FAT32 file cannot be larger than 4 GiB."));
    }
    QVector<quint32> parentClusters;
    if (!resolveDir(dir, nullptr, &parentClusters, error)) {
        return false;
    }
    QVector<DirRecord> records;
    if (!readDirRecords(parentClusters, &records, error)) {
        return false;
    }
    for (const DirRecord& rec : records) {
        if (rec.name.compare(name, Qt::CaseInsensitive) == 0) {
            return setError(error,
                            QStringLiteral("An item named '%1' already exists.").arg(name));
        }
    }
    const quint64 cbytes = clusterBytes();
    const quint64 needed = size == 0 ? 0 : (size + cbytes - 1) / cbytes;
    if (needed > m_freeClusters) {
        return setError(error, QStringLiteral("Not enough free space on the card image."));
    }
    QVector<quint32> chain;
    if (needed > 0) {
        if (!allocateChain(quint32(needed), &chain, error)) {
            return false;
        }
        QByteArray buffer(int(cbytes), '\0');
        quint64 remaining = size;
        for (const quint32 cluster : chain) {
            const quint64 amount = qMin<quint64>(cbytes, remaining);
            qint64 got = 0;
            while (quint64(got) < amount) {
                const qint64 n = source->read(buffer.data() + got, qint64(amount - quint64(got)));
                if (n <= 0) {
                    break;
                }
                got += n;
            }
            if (quint64(got) != amount) {
                freeChain(chain, nullptr);
                return setError(error, QStringLiteral("Cannot read the source file."));
            }
            if (amount < cbytes) {
                std::memset(buffer.data() + amount, 0, size_t(cbytes - amount));
            }
            if (!writeBytes(clusterOffset(cluster), buffer.constData(), cbytes)) {
                freeChain(chain, nullptr);
                return setError(error, QStringLiteral("Cannot write the card image data."));
            }
            remaining -= amount;
        }
    }
    if (!appendDirectoryEntry(&parentClusters, name, false,
                              chain.isEmpty() ? 0 : chain.first(), quint32(size), error)) {
        freeChain(chain, nullptr);
        return false;
    }
    return true;
}

bool Fat32Image::makeDir(const QString& dir, const QString& name, QString* error) {
    if (error) {
        error->clear();
    }
    if (!isOpen()) {
        return setError(error, QStringLiteral("No image is open."));
    }
    if (!isValidName(name, error)) {
        return false;
    }
    quint32 parentCluster = 0;
    QVector<quint32> parentClusters;
    if (!resolveDir(dir, &parentCluster, &parentClusters, error)) {
        return false;
    }
    QVector<DirRecord> records;
    if (!readDirRecords(parentClusters, &records, error)) {
        return false;
    }
    for (const DirRecord& rec : records) {
        if (rec.name.compare(name, Qt::CaseInsensitive) == 0) {
            return setError(error,
                            QStringLiteral("An item named '%1' already exists.").arg(name));
        }
    }
    QVector<quint32> chain;
    if (!allocateChain(1, &chain, error)) {
        return false;
    }
    const quint32 newCluster = chain.first();
    if (!zeroCluster(newCluster, error)) {
        freeChain(chain, nullptr);
        return false;
    }
    QByteArray dotName(11, ' ');
    dotName[0] = '.';
    QByteArray dotDotName(11, ' ');
    dotDotName[0] = '.';
    dotDotName[1] = '.';
    const QByteArray dotEntry = makeShortDirEntry(dotName, kAttrDirectory, newCluster, 0);
    const quint32 parentValue = parentCluster == m_rootCluster ? 0 : parentCluster;
    const QByteArray dotDotEntry =
        makeShortDirEntry(dotDotName, kAttrDirectory, parentValue, 0);
    if (!writeBytes(clusterOffset(newCluster), dotEntry.constData(), kDirEntryBytes) ||
        !writeBytes(clusterOffset(newCluster) + kDirEntryBytes, dotDotEntry.constData(),
                    kDirEntryBytes)) {
        freeChain(chain, nullptr);
        return setError(error, QStringLiteral("Cannot write the new folder."));
    }
    if (!appendDirectoryEntry(&parentClusters, name, true, newCluster, 0, error)) {
        freeChain(chain, nullptr);
        return false;
    }
    return true;
}

bool Fat32Image::remove(const QString& path, QString* error) {
    if (error) {
        error->clear();
    }
    if (!isOpen()) {
        return setError(error, QStringLiteral("No image is open."));
    }
    const QStringList parts = splitPath(path);
    if (parts.isEmpty()) {
        return setError(error, QStringLiteral("The image root cannot be removed."));
    }
    const QString dir = parts.size() == 1
                            ? QString()
                            : parts.mid(0, int(parts.size()) - 1).join(QLatin1Char('/'));
    return removeChild(dir, parts.last(), error);
}

bool Fat32Image::removeChild(const QString& dirPath, const QString& name, QString* error) {
    const QString fullPath = dirPath.isEmpty() ? name : dirPath + QLatin1Char('/') + name;
    QVector<quint32> parentClusters;
    DirRecord rec;
    if (!resolveEntry(fullPath, &parentClusters, &rec, error)) {
        return false;
    }
    const QString childPath =
        dirPath.isEmpty() ? rec.name : dirPath + QLatin1Char('/') + rec.name;
    if (rec.isDir) {
        QVector<quint32> childChain;
        if (!readChain(rec.firstCluster, &childChain, error)) {
            return false;
        }
        QVector<DirRecord> children;
        if (!readDirRecords(childChain, &children, error)) {
            return false;
        }
        for (const DirRecord& child : children) {
            if (!removeChild(childPath, child.name, error)) {
                return false;
            }
        }
    }
    // Remove the entry before freeing its clusters, so a failed entry write
    // cannot leave a live entry that points at free clusters.
    for (int i = 0; i < rec.slotCount; ++i) {
        QByteArray entry;
        if (!readEntryAt(parentClusters, rec.firstSlot + i, &entry, error)) {
            return false;
        }
        entry[0] = byteChar(0xE5);
        if (!writeEntryAt(parentClusters, rec.firstSlot + i, entry, error)) {
            return false;
        }
    }
    if (rec.firstCluster >= 2) {
        QVector<quint32> chain;
        if (!readChain(rec.firstCluster, &chain, error)) {
            return false;
        }
        if (!freeChain(chain, error)) {
            return false;
        }
    }
    return true;
}

bool Fat32Image::extract(const QString& path, const QString& targetDir, QString* error) const {
    if (!isOpen()) {
        return setError(error, QStringLiteral("No image is open."));
    }
    const QStringList parts = splitPath(path);
    if (parts.isEmpty()) {
        return setError(error, QStringLiteral("The image root cannot be extracted."));
    }
    const QString dir = parts.size() == 1
                            ? QString()
                            : parts.mid(0, int(parts.size()) - 1).join(QLatin1Char('/'));
    return extractEntry(dir, parts.last(), targetDir, error);
}

bool Fat32Image::extractEntry(const QString& dirPath, const QString& name,
                              const QString& targetDir, QString* error) const {
    const QString fullPath = dirPath.isEmpty() ? name : dirPath + QLatin1Char('/') + name;
    QVector<quint32> parentClusters;
    DirRecord rec;
    if (!resolveEntry(fullPath, &parentClusters, &rec, error)) {
        return false;
    }
    if (!isSafeWindowsName(rec.name)) {
        return setError(error, QStringLiteral("Cannot extract '%1': the name is not valid on Windows.")
                                   .arg(rec.name));
    }
    const QDir target(targetDir);
    if (!target.exists()) {
        return setError(error, QStringLiteral("The target folder does not exist: ") + targetDir);
    }
    if (!rec.isDir) {
        QByteArray data;
        if (!readFile(fullPath, &data, error)) {
            return false;
        }
        const QString outPath = target.filePath(rec.name);
        QFile out(outPath);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return setError(error,
                            QStringLiteral("Cannot write %1: %2").arg(outPath, out.errorString()));
        }
        if (out.write(data) != data.size() || !out.flush()) {
            out.close();
            QFile::remove(outPath);
            return setError(error, QStringLiteral("Cannot write %1.").arg(outPath));
        }
        out.close();
        return true;
    }
    const QString outDir = target.filePath(rec.name);
    if (!QDir().mkpath(outDir)) {
        return setError(error, QStringLiteral("Cannot create the folder %1.").arg(outDir));
    }
    QVector<quint32> childChain;
    if (!readChain(rec.firstCluster, &childChain, error)) {
        return false;
    }
    QVector<DirRecord> children;
    if (!readDirRecords(childChain, &children, error)) {
        return false;
    }
    for (const DirRecord& child : children) {
        if (!extractEntry(fullPath, child.name, outDir, error)) {
            return false;
        }
    }
    return true;
}

bool Fat32Image::isValidName(const QString& name, QString* reason) {
    const auto bad = [&](const QString& text) {
        if (reason) {
            *reason = text;
        }
        return false;
    };
    if (name.isEmpty()) {
        return bad(QStringLiteral("The name is empty."));
    }
    if (name.size() > 255) {
        return bad(QStringLiteral("The name is longer than 255 characters."));
    }
    if (name == QStringLiteral(".") || name == QStringLiteral("..")) {
        return bad(QStringLiteral("The name is reserved."));
    }
    if (name.trimmed().isEmpty()) {
        return bad(QStringLiteral("The name is only spaces."));
    }
    if (!isSafeWindowsName(name)) {
        return bad(QStringLiteral("The name is not valid on Windows."));
    }
    return true;
}
