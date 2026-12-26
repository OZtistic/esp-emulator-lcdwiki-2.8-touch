#pragma once

#include <QByteArray>
#include <QFile>
#include <QString>
#include <QVector>

// One file or folder in a folder of a FAT32 image.
struct FatEntry {
    QString name;
    bool isDir = false;
    quint32 size = 0;
};

// Reads and changes files in a FAT32 disk image with 512-byte sectors.
// Paths are relative to the image root, with '/' between names.
class Fat32Image {
public:
    Fat32Image() = default;
    ~Fat32Image();
    Fat32Image(const Fat32Image&) = delete;
    Fat32Image& operator=(const Fat32Image&) = delete;

    // Makes a new empty FAT32 image. Returns false on a size or file error.
    static bool create(const QString& path, quint64 sizeBytes, const QString& label,
                       QString* error);

    bool open(const QString& path, QString* error);
    void close();
    bool isOpen() const;

    QString path() const { return m_path; }
    QString label() const { return m_label; }
    quint64 totalBytes() const;
    quint64 freeBytes() const;
    quint32 clusterBytes() const;

    bool list(const QString& dir, QVector<FatEntry>* entries, QString* error) const;
    bool readFile(const QString& file, QByteArray* data, QString* error) const;
    bool addFile(const QString& dir, const QString& name, const QString& sourcePath,
                 QString* error);
    bool addFileData(const QString& dir, const QString& name, const QByteArray& data,
                     QString* error);
    bool makeDir(const QString& dir, const QString& name, QString* error);
    bool remove(const QString& path, QString* error);
    // Copies one file or folder, with its contents, to a Windows folder.
    bool extract(const QString& path, const QString& targetDir, QString* error) const;

    // True when name fits the FAT long file name rules and the Windows rules.
    static bool isValidName(const QString& name, QString* reason = nullptr);

private:
    struct DirRecord {
        QString name;
        QByteArray shortName;
        bool isDir = false;
        quint32 size = 0;
        quint32 firstCluster = 0;
        int firstSlot = 0;
        int slotCount = 0;
    };

    bool readBytes(quint64 offset, char* data, quint64 size) const;
    bool writeBytes(quint64 offset, const char* data, quint64 size);
    quint64 sectorOffset(quint64 sector) const;
    quint64 clusterOffset(quint32 cluster) const;
    quint32 entriesPerCluster() const;
    quint64 fatOffset(quint32 copy) const;

    bool fatValue(quint32 cluster, quint32* value, QString* error) const;
    bool setFatValue(quint32 cluster, quint32 value, QString* error);
    bool readChain(quint32 first, QVector<quint32>* chain, QString* error) const;
    bool allocateChain(quint32 count, QVector<quint32>* chain, QString* error);
    bool freeChain(const QVector<quint32>& chain, QString* error);
    bool writeFsinfo(QString* error);
    bool zeroCluster(quint32 cluster, QString* error);

    bool readDirRecords(const QVector<quint32>& clusters, QVector<DirRecord>* records,
                        QString* error) const;
    bool resolveDir(const QString& path, quint32* dirCluster, QVector<quint32>* clusters,
                    QString* error) const;
    bool resolveEntry(const QString& path, QVector<quint32>* parentClusters,
                      DirRecord* record, QString* error) const;
    bool readEntryAt(const QVector<quint32>& clusters, int slot, QByteArray* entry,
                     QString* error) const;
    bool writeEntryAt(const QVector<quint32>& clusters, int slot, const QByteArray& entry,
                      QString* error);
    bool findFreeSlots(QVector<quint32>* clusters, int need, int* firstSlot, int* oldEndSlot,
                       QString* error);
    bool appendDirectoryEntry(QVector<quint32>* clusters, const QString& name, bool isDir,
                              quint32 firstCluster, quint32 size, QString* error);
    bool addFileFromSource(const QString& dir, const QString& name, QIODevice* source,
                           quint64 size, QString* error);
    bool removeChild(const QString& dirPath, const QString& name, QString* error);
    bool extractEntry(const QString& dirPath, const QString& name, const QString& targetDir,
                      QString* error) const;

    mutable QFile m_file;
    QString m_path;
    QString m_label;
    quint32 m_sectorsPerCluster = 0;
    quint32 m_reservedSectors = 0;
    quint32 m_numFats = 0;
    quint32 m_fatSizeSectors = 0;
    quint32 m_rootCluster = 0;
    quint64 m_totalSectors = 0;
    quint64 m_dataStartSector = 0;
    quint32 m_clusterCount = 0;
    quint32 m_fsinfoSector = 0;
    quint32 m_freeClusters = 0;
    quint32 m_nextFree = 2;
};
