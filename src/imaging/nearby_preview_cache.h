#pragma once

#include "io/external_file_identity.h"

#include <QDateTime>
#include <QHash>
#include <QImage>
#include <QMutex>
#include <QSet>
#include <QSize>
#include <QStringList>
#include <QUrl>
#include <QWaitCondition>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class QThreadPool;

namespace Licasa {

class ImageResourcePolicy;

// Bounded neighboring rasters are independent of selected-image decoding.
// The provider drains the owning worker pool before releasing this cache.
struct NearbyPreviewCache : std::enable_shared_from_this<NearbyPreviewCache> {
    void cancelActiveHeavyCodec();
    void clear();
    QImage lookup(const QString& path);
    // How long a selected photo waits for a neighbour's read of the same file.
    // Own work is its own decode in thousandths of the neighbour's; it can only
    // start while the processing gate is free. Progress below zero is unknown.
    struct PngWait {
        int progress = -1;
        qint64 waitedMs = 0;
        qint64 stalledMs = 0;
        int ownWork = 1000;
        bool ownWorkCanStart = false;
    };
    static bool worthWaiting(const PngWait& wait);
    void waitForActivePng(const QString& path, const std::atomic_bool* selectedCancelled,
                          int ownWork, const std::function<bool()>& ownWorkCanStart);
    bool setWindow(const QList<QUrl>& urls, const QSize& requested, int memoryMiB);
    void run(ImageResourcePolicy& policy, QThreadPool& pool);
    qsizetype count() const;
    qsizetype retainedBytes() const;
    quint64 hits() const;
    // Thousandths of the active PNG read, or a negative value without one.
    int activePngProgress() const;

    struct FileStamp {
        QString canonicalPath;
        qint64 size = -1;
        QDateTime modified;
        QDateTime changed;
        std::optional<ExternalFileIdentity> nativeIdentity;

        bool isValid() const { return size >= 0 && !canonicalPath.isEmpty(); }
    };

    static FileStamp fileStamp(const QString& path);
    // Replaced only by a test that needs a slow file inspection.
    std::function<FileStamp(const QString&)> inspectFile = fileStamp;

  private:
    static bool sameFileStamp(const FileStamp& left, const FileStamp& right);
    static bool coversRequestedSize(const QSize& prepared, const QSize& requested);
    void cancelActive();

    struct Entry {
        QImage image;
        FileStamp stamp;
        QSize preparedFor;
        quint64 generation = 0;
    };

    mutable QMutex mutex;
    QWaitCondition activeFinished;
    QStringList desired;
    QHash<QString, Entry> entries;
    QSet<QString> attempted;
    QSize requestedSize;
    qsizetype byteLimit = 0;
    qsizetype slotLimit = 0;
    qsizetype bytes = 0;
    quint64 hitCount = 0;
    quint64 entryGeneration = 0;
    std::shared_ptr<std::atomic_bool> activeCancellation;
    std::shared_ptr<std::atomic_int> activeProgress;
    QString activePath;
    QSize activeRequestedSize;
    bool workerRunning = false;
};

} // namespace Licasa
