#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QVector>
#include <QTemporaryDir>

#include <cstdio>

#include "Fat32Image.hpp"

namespace {

int g_checks = 0;
int g_failures = 0;

void check(bool ok, const char* expression, int line) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
    }
}

#define CHECK(expression) check((expression), #expression, __LINE__)

quint16 get16(const char* p) {
    return quint16(quint8(p[0])) | quint16(quint16(quint8(p[1])) << 8);
}

quint32 get32(const char* p) {
    return quint32(get16(p)) | (quint32(get16(p + 2)) << 16);
}

QByteArray readAt(const QString& path, quint64 offset, quint64 size) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || !file.seek(qint64(offset))) {
        return {};
    }
    return file.read(qint64(size));
}

bool hasEntry(const QVector<FatEntry>& entries, const QString& name, bool* isDir = nullptr,
              quint32* size = nullptr) {
    for (const FatEntry& entry : entries) {
        if (entry.name == name) {
            if (isDir) {
                *isDir = entry.isDir;
            }
            if (size) {
                *size = entry.size;
            }
            return true;
        }
    }
    return false;
}

void testCreateAndOpen() {
    QTemporaryDir temp;
    CHECK(temp.isValid());
    if (!temp.isValid()) {
        return;
    }

    const QString path = temp.filePath(QStringLiteral("new.img"));
    const quint64 size64 = 64ull * 1024 * 1024;
    QString error;
    CHECK(Fat32Image::create(path, size64, QStringLiteral("es3c28p"), &error));
    CHECK(error.isEmpty());
    CHECK(QFileInfo(path).size() == qint64(size64));

    const QByteArray boot = readAt(path, 0, 512);
    CHECK(boot.size() == 512);
    CHECK(quint8(boot.at(510)) == 0x55 && quint8(boot.at(511)) == 0xAA);
    CHECK(get16(boot.constData() + 11) == 512);
    CHECK(boot.at(13) == 1);
    CHECK(get16(boot.constData() + 14) == 32);
    CHECK(boot.at(16) == 2);
    CHECK(get16(boot.constData() + 17) == 0);
    CHECK(get16(boot.constData() + 22) == 0);
    CHECK(get32(boot.constData() + 32) == quint32(size64 / 512));
    const quint32 fatSize = get32(boot.constData() + 36);
    CHECK(fatSize > 0);
    CHECK(get32(boot.constData() + 44) == 2);
    CHECK(get16(boot.constData() + 48) == 1);
    CHECK(get16(boot.constData() + 50) == 6);
    CHECK(quint8(boot.at(66)) == 0x29);
    CHECK(QString::fromLatin1(boot.mid(71, 11)).trimmed() == QStringLiteral("ES3C28P"));
    CHECK(boot.mid(82, 8) == QByteArrayLiteral("FAT32   "));

    const QByteArray info = readAt(path, 512, 512);
    CHECK(get32(info.constData()) == 0x41615252u);
    CHECK(get32(info.constData() + 484) == 0x61417272u);
    CHECK(get32(info.constData() + 508) == 0xAA550000u);
    const QByteArray backupBoot = readAt(path, 6 * 512, 512);
    CHECK(backupBoot == boot);
    const QByteArray backupInfo = readAt(path, 7 * 512, 512);
    CHECK(backupInfo == info);

    const quint64 dataStart = (32ull + 2ull * fatSize) * 512ull;
    const QByteArray rootLabel = readAt(path, dataStart, 32);
    CHECK(rootLabel.size() == 32);
    CHECK(quint8(rootLabel.at(11)) == 0x08);
    CHECK(rootLabel.left(11) == QByteArrayLiteral("ES3C28P    "));
    CHECK(rootLabel.mid(12) == QByteArray(20, '\0'));
    const quint32 clusterCount = quint32((size64 / 512 - 32 - 2ull * fatSize));
    const quint32 freeBefore = get32(info.constData() + 488);
    CHECK(freeBefore == clusterCount - 1u);

    Fat32Image image;
    CHECK(image.open(path, &error));
    CHECK(image.isOpen());
    CHECK(image.path() == path);
    CHECK(image.label() == QStringLiteral("ES3C28P"));
    CHECK(image.totalBytes() == size64);
    CHECK(image.clusterBytes() == 512);
    CHECK(image.freeBytes() == quint64(clusterCount - 1u) * 512ull);
    CHECK(image.freeBytes() == size64 - dataStart - 512ull + fatSize * 0ull);
    QVector<FatEntry> entries;
    CHECK(image.list(QString(), &entries, &error));
    CHECK(entries.isEmpty());
    image.close();
    CHECK(!image.isOpen());

    // A folder path that does not exist reports an error.
    CHECK(image.open(path, &error));
    CHECK(!image.list(QStringLiteral("missing"), &entries, &error));
    CHECK(error.contains(QStringLiteral("Folder not found")));
    image.close();

    // Too small for FAT32.
    const QString small = temp.filePath(QStringLiteral("small.img"));
    CHECK(!Fat32Image::create(small, 4ull * 1024 * 1024, QStringLiteral("X"), &error));
    CHECK(error.contains(QStringLiteral("33 MiB")));
    CHECK(!QFile::exists(small));

    // Not an image at all.
    const QString text = temp.filePath(QStringLiteral("text.img"));
    {
        QFile file(text);
        CHECK(file.open(QIODevice::WriteOnly));
        file.write(QByteArray(4096, 'a'));
    }
    CHECK(!image.open(text, &error));
    CHECK(error.contains(QStringLiteral("boot signature")));

    // Truncated image.
    const QString cut = temp.filePath(QStringLiteral("cut.img"));
    {
        QFile in(path);
        QFile out(cut);
        CHECK(in.open(QIODevice::ReadOnly));
        CHECK(out.open(QIODevice::WriteOnly));
        out.write(in.read(1024 * 1024));
    }
    CHECK(!image.open(cut, &error));
    CHECK(error.contains(QStringLiteral("shorter")));

    CHECK(!image.open(temp.filePath(QStringLiteral("missing.img")), &error));
    CHECK(!image.isOpen());
}

void testFilesAndFolders() {
    QTemporaryDir temp;
    CHECK(temp.isValid());
    if (!temp.isValid()) {
        return;
    }
    const QString path = temp.filePath(QStringLiteral("card.img"));
    QString error;
    CHECK(Fat32Image::create(path, 64ull * 1024 * 1024, QStringLiteral("DATA"), &error));
    Fat32Image image;
    CHECK(image.open(path, &error));
    if (!image.isOpen()) {
        return;
    }
    const quint64 startFree = image.freeBytes();
    QVector<FatEntry> entries;

    // Short uppercase name needs no LFN and uses one data cluster.
    const QByteArray hello = QByteArrayLiteral("hello\n");
    CHECK(image.addFileData(QString(), QStringLiteral("HELLO.TXT"), hello, &error));
    CHECK(error.isEmpty());
    CHECK(image.freeBytes() == startFree - 512);
    CHECK(image.list(QString(), &entries, &error));
    CHECK(entries.size() == 1);
    CHECK(hasEntry(entries, QStringLiteral("HELLO.TXT")));
    QByteArray back;
    CHECK(image.readFile(QStringLiteral("HELLO.TXT"), &back, &error));
    CHECK(back == hello);
    CHECK(image.readFile(QStringLiteral("hello.txt"), &back, &error));
    CHECK(back == hello);
    const quint64 beforeDuplicate = image.freeBytes();
    CHECK(!image.addFileData(QString(), QStringLiteral("hello.txt"), hello, &error));
    CHECK(error.contains(QStringLiteral("already exists")));
    CHECK(image.freeBytes() == beforeDuplicate);

    // Long name with mixed case gets a short alias and LFN entries.
    QByteArray big;
    big.reserve(70000);
    for (int i = 0; i < 70000; ++i) {
        big.append(char('A' + (i % 26)));
    }
    CHECK(image.addFileData(QString(), QStringLiteral("My Long File Name.txt"), big, &error));
    CHECK(image.list(QString(), &entries, &error));
    CHECK(entries.size() == 2);
    quint32 longSize = 0;
    CHECK(hasEntry(entries, QStringLiteral("My Long File Name.txt"), nullptr, &longSize));
    CHECK(longSize == 70000u);
    CHECK(image.readFile(QStringLiteral("My Long File Name.txt"), &back, &error));
    CHECK(back == big);

    // Check the on-disk layout of the long name in the root cluster.
    const QByteArray boot = readAt(path, 0, 512);
    const quint32 fatSize = get32(boot.constData() + 36);
    const quint64 rootOffset = (32ull + 2ull * fatSize) * 512ull;
    const QByteArray root = readAt(path, rootOffset, 512);
    int foundShort = -1;
    for (int slot = 0; slot < 16; ++slot) {
        const char* raw = root.constData() + slot * 32;
        if ((quint8(raw[11]) & 0x3F) == 0x20 && get32(raw + 28) == 70000u) {
            foundShort = slot;
            CHECK(get32(raw + 26) >= 3u);
            break;
        }
    }
    CHECK(foundShort >= 3);
    if (foundShort >= 3) {
        const QByteArray shortName = root.mid(foundShort * 32, 11);
        CHECK(shortName.mid(8, 3) == QByteArrayLiteral("TXT"));
        CHECK(shortName.contains('~'));
        const QByteArray lfn1 = root.mid((foundShort - 1) * 32, 32);
        const QByteArray lfn2 = root.mid((foundShort - 2) * 32, 32);
        CHECK(quint8(lfn1.at(0)) == 0x01);
        CHECK(quint8(lfn2.at(0)) == 0x42);
        CHECK(quint8(lfn1.at(11)) == 0x0F);
        CHECK(quint8(lfn2.at(11)) == 0x0F);
    }

    // A similar long name gets a different short alias.
    CHECK(image.addFileData(QString(), QStringLiteral("My Long File Name 2.txt"),
                            QByteArrayLiteral("second"), &error));
    CHECK(image.list(QString(), &entries, &error));
    CHECK(hasEntry(entries, QStringLiteral("My Long File Name.txt")));
    CHECK(hasEntry(entries, QStringLiteral("My Long File Name 2.txt")));
    CHECK(image.readFile(QStringLiteral("My Long File Name 2.txt"), &back, &error));
    CHECK(back == QByteArrayLiteral("second"));

    // Unicode name keeps its exact characters.
    CHECK(image.addFileData(QString(), QStringLiteral("caf\u00e9.txt"),
                            QByteArrayLiteral("coffee"), &error));
    CHECK(image.list(QString(), &entries, &error));
    CHECK(hasEntry(entries, QStringLiteral("caf\u00e9.txt")));
    CHECK(image.readFile(QStringLiteral("caf\u00e9.txt"), &back, &error));
    CHECK(back == QByteArrayLiteral("coffee"));

    // Folders, nested files, and the dot entries.
    const quint64 beforeFolder = image.freeBytes();
    CHECK(image.makeDir(QString(), QStringLiteral("sub folder"), &error));
    CHECK(image.freeBytes() == beforeFolder - 512);
    CHECK(image.list(QString(), &entries, &error));
    bool isDir = false;
    CHECK(hasEntry(entries, QStringLiteral("sub folder"), &isDir));
    CHECK(isDir);
    CHECK(image.makeDir(QStringLiteral("sub folder"), QStringLiteral("deep level"), &error));
    CHECK(image.addFileData(QStringLiteral("sub folder"),
                            QStringLiteral("readme.md"),
                            QByteArrayLiteral("# notes\n"), &error));
    CHECK(image.addFileData(QStringLiteral("sub folder/deep level"),
                            QStringLiteral("x.txt"),
                            QByteArrayLiteral("deep"), &error));
    CHECK(image.list(QStringLiteral("sub folder"), &entries, &error));
    CHECK(entries.size() == 2);
    CHECK(hasEntry(entries, QStringLiteral("readme.md")));
    CHECK(hasEntry(entries, QStringLiteral("deep level"), &isDir));
    CHECK(isDir);
    CHECK(image.readFile(QStringLiteral("sub folder/readme.md"), &back, &error));
    CHECK(back == QByteArrayLiteral("# notes\n"));
    CHECK(image.readFile(QStringLiteral("SUB FOLDER/DEEP LEVEL/x.txt"), &back, &error));
    CHECK(back == QByteArrayLiteral("deep"));
    CHECK(image.list(QStringLiteral("sub folder/readme.md"), &entries, &error) == false);
    CHECK(!image.readFile(QStringLiteral("sub folder"), &back, &error));
    CHECK(error.contains(QStringLiteral("folder")));

    // Extract a folder and a file to Windows.
    const QString outDir = temp.filePath(QStringLiteral("out"));
    CHECK(QDir().mkpath(outDir));
    CHECK(image.extract(QStringLiteral("sub folder"), outDir, &error));
    QFile extracted(QDir(outDir).filePath(QStringLiteral("sub folder/deep level/x.txt")));
    CHECK(extracted.open(QIODevice::ReadOnly));
    CHECK(extracted.readAll() == QByteArrayLiteral("deep"));
    extracted.close();
    CHECK(image.extract(QStringLiteral("HELLO.TXT"), outDir, &error));
    QFile extractedHello(QDir(outDir).filePath(QStringLiteral("HELLO.TXT")));
    CHECK(extractedHello.open(QIODevice::ReadOnly));
    CHECK(extractedHello.readAll() == hello);
    extractedHello.close();

    // Delete a file, then reuse the space and the name.
    const quint64 beforeDelete = image.freeBytes();
    CHECK(image.remove(QStringLiteral("HELLO.TXT"), &error));
    CHECK(image.freeBytes() == beforeDelete + 512);
    CHECK(image.list(QString(), &entries, &error));
    CHECK(!hasEntry(entries, QStringLiteral("HELLO.TXT")));
    CHECK(!image.readFile(QStringLiteral("HELLO.TXT"), &back, &error));
    CHECK(image.addFileData(QString(), QStringLiteral("HELLO.TXT"), QByteArrayLiteral("again"),
                            &error));
    CHECK(image.list(QString(), &entries, &error));
    int helloCount = 0;
    for (const FatEntry& entry : entries) {
        if (entry.name.compare(QStringLiteral("HELLO.TXT"), Qt::CaseInsensitive) == 0) {
            ++helloCount;
        }
    }
    CHECK(helloCount == 1);

    // Delete and re-add a long name: no stale LFN entries remain.
    CHECK(image.remove(QStringLiteral("My Long File Name.txt"), &error));
    CHECK(image.addFileData(QString(), QStringLiteral("My Long File Name.txt"),
                            QByteArrayLiteral("new long"), &error));
    CHECK(image.list(QString(), &entries, &error));
    int longCount = 0;
    for (const FatEntry& entry : entries) {
        if (entry.name == QStringLiteral("My Long File Name.txt")) {
            ++longCount;
        }
    }
    CHECK(longCount == 1);
    CHECK(image.readFile(QStringLiteral("My Long File Name.txt"), &back, &error));
    CHECK(back == QByteArrayLiteral("new long"));

    // Delete a folder with its contents, and all space comes back.
    const quint64 beforeSub = image.freeBytes();
    CHECK(image.remove(QStringLiteral("sub folder"), &error));
    CHECK(image.list(QString(), &entries, &error));
    CHECK(!hasEntry(entries, QStringLiteral("sub folder")));
    CHECK(!image.readFile(QStringLiteral("sub folder/readme.md"), &back, &error));
    CHECK(image.list(QStringLiteral("sub folder"), &entries, &error) == false);
    CHECK(image.freeBytes() >= beforeSub);
    CHECK(!image.remove(QString(), &error));

    // Reopen the image file: contents and free space persist.
    const quint64 freeBeforeClose = image.freeBytes();
    image.close();
    CHECK(image.open(path, &error));
    CHECK(image.freeBytes() == freeBeforeClose);
    CHECK(image.list(QString(), &entries, &error));
    CHECK(hasEntry(entries, QStringLiteral("My Long File Name.txt")));
    CHECK(hasEntry(entries, QStringLiteral("caf\u00e9.txt")));
    CHECK(hasEntry(entries, QStringLiteral("HELLO.TXT")));
    CHECK(image.readFile(QStringLiteral("HELLO.TXT"), &back, &error));
    CHECK(back == QByteArrayLiteral("again"));
    image.close();
}

void testLimitsAndGrowth() {
    QTemporaryDir temp;
    CHECK(temp.isValid());
    if (!temp.isValid()) {
        return;
    }
    const QString path = temp.filePath(QStringLiteral("small.img"));
    QString error;
    CHECK(Fat32Image::create(path, 33ull * 1024 * 1024, QStringLiteral("SMALL"), &error));
    Fat32Image image;
    CHECK(image.open(path, &error));
    if (!image.isOpen()) {
        return;
    }
    QVector<FatEntry> entries;
    CHECK(image.list(QString(), &entries, &error));

    // A file larger than the free space fails and leaves the image unchanged.
    const quint64 freeBefore = image.freeBytes();
    QByteArray huge(int(freeBefore) + 4096, 'x');
    CHECK(!image.addFileData(QString(), QStringLiteral("huge.bin"), huge, &error));
    CHECK(error.contains(QStringLiteral("Not enough free space")));
    CHECK(image.freeBytes() == freeBefore);
    CHECK(image.list(QString(), &entries, &error));
    CHECK(entries.isEmpty());

    // Bad names are rejected.
    const QStringList badNames = {
        QString(),       QStringLiteral("."),         QStringLiteral(".."),
        QStringLiteral("   "),                        QStringLiteral("bad/name"),
        QStringLiteral("bad\\name"),                  QStringLiteral("bad:name"),
        QStringLiteral("bad*name"),                   QStringLiteral("bad?name"),
        QStringLiteral("bad\"name"),                  QStringLiteral("bad<name"),
        QStringLiteral("bad>name"),                   QStringLiteral("bad|name"),
        QStringLiteral("trailing."),                  QStringLiteral("trailing "),
        QStringLiteral("tab\tname")};
    for (const QString& badName : badNames) {
        CHECK(!Fat32Image::isValidName(badName));
        CHECK(!image.addFileData(QString(), badName, QByteArrayLiteral("x"), &error));
    }
    CHECK(Fat32Image::isValidName(        QStringLiteral("good name.txt")));
    const QStringList reservedNames = {
        QStringLiteral("CON"),       QStringLiteral("con.txt"), QStringLiteral("NUL"),
        QStringLiteral("COM1.log"),  QStringLiteral("lpt9"),    QStringLiteral("AUX .txt"),
        QStringLiteral("PRN.tar.gz")};
    for (const QString& reserved : reservedNames) {
        CHECK(!Fat32Image::isValidName(reserved));
        CHECK(!image.addFileData(QString(), reserved, QByteArrayLiteral("x"), &error));
    }
    CHECK(Fat32Image::isValidName(QStringLiteral("UPPER.TXT")));
    CHECK(image.list(QString(), &entries, &error));
    CHECK(entries.isEmpty());

    // A folder with many long-named files grows past one cluster.
    const quint64 beforeMany = image.freeBytes();
    CHECK(image.makeDir(QString(), QStringLiteral("many"), &error));
    for (int i = 0; i < 30; ++i) {
        const QString name = QStringLiteral("file number %1 with long name.txt").arg(i);
        const QByteArray content = QByteArrayLiteral("data ") + QByteArray::number(i);
        CHECK(image.addFileData(QStringLiteral("many"), name, content, &error));
    }
    CHECK(image.list(QStringLiteral("many"), &entries, &error));
    CHECK(entries.size() == 30);
    for (int i = 0; i < 30; ++i) {
        const QString name = QStringLiteral("file number %1 with long name.txt").arg(i);
        QByteArray back;
        CHECK(image.readFile(QStringLiteral("many/") + name, &back, &error));
        CHECK(back == QByteArrayLiteral("data ") + QByteArray::number(i));
    }
    // The folder uses more than one cluster now.
    CHECK(image.freeBytes() < beforeMany - 512 - 30 * 512);
    CHECK(image.remove(QStringLiteral("many"), &error));
    // The root folder did not grow, so free space returns to beforeMany.
    CHECK(image.freeBytes() == beforeMany);
    image.close();
}

void testSlotReuseAndWindowsNames() {
    QTemporaryDir temp;
    CHECK(temp.isValid());
    if (!temp.isValid()) {
        return;
    }
    const QString path = temp.filePath(QStringLiteral("slots.img"));
    QString error;
    CHECK(Fat32Image::create(path, 64ull * 1024 * 1024, QStringLiteral("SLOTS"), &error));
    Fat32Image image;
    CHECK(image.open(path, &error));
    if (!image.isOpen()) {
        return;
    }
    QVector<FatEntry> entries;
    CHECK(image.makeDir(QString(), QStringLiteral("slots"), &error));
    // Long names use 3 slots each, so 5 files do not fit in one cluster.
    const QStringList names = {
        QStringLiteral("first long file name.txt"),
        QStringLiteral("second long file name.txt"),
        QStringLiteral("third long file name.txt"),
        QStringLiteral("fourth long file name.txt"),
        QStringLiteral("fifth long file name.txt")};
    for (const QString& name : names) {
        CHECK(image.addFileData(QStringLiteral("slots"), name, name.toUtf8(), &error));
    }
    CHECK(image.remove(QStringLiteral("slots/") + names.at(1), &error));
    CHECK(image.remove(QStringLiteral("slots/") + names.at(3), &error));
    const QStringList added = {QStringLiteral("sixth long file name.txt"),
                               QStringLiteral("seventh long file name.txt")};
    for (const QString& name : added) {
        CHECK(image.addFileData(QStringLiteral("slots"), name, name.toUtf8(), &error));
    }
    image.close();
    CHECK(image.open(path, &error));
    CHECK(image.list(QStringLiteral("slots"), &entries, &error));
    CHECK(entries.size() == 5);
    for (const QString& name : names) {
        const bool shouldExist = name != names.at(1) && name != names.at(3);
        CHECK(hasEntry(entries, name) == shouldExist);
    }
    for (const QString& name : added) {
        CHECK(hasEntry(entries, name));
        QByteArray back;
        CHECK(image.readFile(QStringLiteral("slots/") + name, &back, &error));
        CHECK(back == name.toUtf8());
    }
    image.close();

    // A reserved Windows device name in an existing image cannot be extracted.
    const QString devPath = temp.filePath(QStringLiteral("dev.img"));
    CHECK(Fat32Image::create(devPath, 33ull * 1024 * 1024, QStringLiteral("DEV"), &error));
    CHECK(image.open(devPath, &error));
    CHECK(image.addFileData(QString(), QStringLiteral("OK.TXT"), QByteArrayLiteral("x"),
                            &error));
    image.close();
    const QByteArray boot = readAt(devPath, 0, 512);
    const quint32 fatSize = get32(boot.constData() + 36);
    const quint64 rootOffset = (32ull + 2ull * fatSize) * 512ull;
    QFile raw(devPath);
    CHECK(raw.open(QIODevice::ReadWrite));
    CHECK(raw.seek(qint64(rootOffset)));
    QByteArray root = raw.read(512);
    const int pos = int(root.indexOf(QByteArrayLiteral("OK      TXT")));
    CHECK(pos >= 0);
    if (pos >= 0) {
        root.replace(pos, 11, QByteArrayLiteral("CON     TXT"));
        CHECK(raw.seek(qint64(rootOffset)));
        CHECK(raw.write(root) == root.size());
        raw.close();
        CHECK(image.open(devPath, &error));
        CHECK(image.list(QString(), &entries, &error));
        CHECK(hasEntry(entries, QStringLiteral("CON.TXT")));
        const QString outDir = temp.filePath(QStringLiteral("out"));
        CHECK(QDir().mkpath(outDir));
        CHECK(!image.extract(QStringLiteral("CON.TXT"), outDir, &error));
        CHECK(error.contains(QStringLiteral("not valid on Windows")));
        CHECK(!QFile::exists(QDir(outDir).filePath(QStringLiteral("CON.TXT"))));
        image.close();
    } else {
        raw.close();
    }
}

int writeCheckImage(const QString& path) {
    QString error;
    if (!Fat32Image::create(path, 64ull * 1024 * 1024, QStringLiteral("ES3C28P"), &error)) {
        std::fprintf(stderr, "es3c28p-card-tests: create failed: %s\n", qPrintable(error));
        return 1;
    }
    Fat32Image image;
    if (!image.open(path, &error)) {
        std::fprintf(stderr, "es3c28p-card-tests: open failed: %s\n", qPrintable(error));
        return 1;
    }
    bool ok = true;
    ok = ok && image.makeDir(QString(), QStringLiteral("pictures"), &error);
    ok = ok && image.makeDir(QStringLiteral("pictures"), QStringLiteral("deep level"), &error);
    ok = ok && image.addFileData(QString(), QStringLiteral("hello.txt"),
                                 QByteArrayLiteral("hello from the SD card manager\n"), &error);
    ok = ok && image.addFileData(QString(), QStringLiteral("ES3C28P Long File Name.txt"),
                                 QByteArrayLiteral("long name content\n"), &error);
    ok = ok && image.addFileData(QStringLiteral("pictures"), QStringLiteral("note.txt"),
                                 QByteArrayLiteral("a note in the folder\n"), &error);
    ok = ok && image.addFileData(QStringLiteral("pictures/deep level"), QStringLiteral("x.txt"),
                                 QByteArrayLiteral("deep\n"), &error);
    ok = ok && image.addFileData(QString(), QStringLiteral("caf\u00e9.txt"),
                                 QByteArrayLiteral("coffee\n"), &error);
    ok = ok && image.addFileData(QString(), QStringLiteral("delete-me.txt"),
                                 QByteArrayLiteral("gone\n"), &error);
    ok = ok && image.remove(QStringLiteral("delete-me.txt"), &error);
    ok = ok && image.makeDir(QString(), QStringLiteral("many"), &error);
    for (int i = 0; ok && i < 30; ++i) {
        const QString name = QStringLiteral("file number %1 with long name.txt").arg(i);
        ok = image.addFileData(QStringLiteral("many"), name,
                               QByteArrayLiteral("data ") + QByteArray::number(i), &error);
    }
    ok = ok && image.remove(QStringLiteral("many/file number 3 with long name.txt"), &error);
    ok = ok && image.remove(QStringLiteral("many/file number 4 with long name.txt"), &error);
    image.close();
    if (!ok) {
        std::fprintf(stderr, "es3c28p-card-tests: check image failed: %s\n", qPrintable(error));
        return 1;
    }
    std::printf("es3c28p-card-tests: check image written: %s\n", qPrintable(path));
    return 0;
}

} // namespace

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    if (argc == 3 && QString::fromLocal8Bit(argv[1]) == QStringLiteral("--write-check-image")) {
        return writeCheckImage(QString::fromLocal8Bit(argv[2]));
    }

    testCreateAndOpen();
    testFilesAndFolders();
    testLimitsAndGrowth();
    testSlotReuseAndWindowsNames();

    if (g_failures == 0) {
        std::printf("es3c28p-card-tests: all %d checks passed\n", g_checks);
        return 0;
    }
    std::fprintf(stderr, "es3c28p-card-tests: %d of %d checks failed\n", g_failures, g_checks);
    return 1;
}
