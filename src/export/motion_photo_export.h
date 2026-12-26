#pragma once

#include "io/atomic_file_copy.h"
#include "media/photo_asset_probe.h"

#include <QObject>
#include <QUrl>

#include <atomic>
#include <memory>

class QThreadPool;

namespace Licasa {

struct MotionPhotoExportResult {
    QUrl destinationUrl;
    QString errorMessage;
};

// Native byte-copy primitive for an already-validated Motion Photo authority.
// It writes only the validated motion component, never the still/container
// bytes surrounding an embedded video payload. The destination is committed
// atomically and the source remains read-only throughout the operation.
MotionPhotoExportResult copyMotionPhotoComponent(const PhotoAssetInfo& asset,
                                                 const QUrl& destinationUrl,
                                                 const CopyControl& control = {});

// Per-window export bridge. setAsset()/clearAsset() are C++-only authority
// handoffs from PhotoAssetProbe. QML will eventually receive only capability,
// busy state and the destination action; it never receives source paths, byte
// ranges, MIME metadata or media-backend objects.
class MotionPhotoExportService final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString suggestedSuffix READ suggestedSuffix NOTIFY suggestedSuffixChanged)
    Q_PROPERTY(int progress READ progress NOTIFY progressChanged) // Percent copied.

  public:
    explicit MotionPhotoExportService(QObject* parent = nullptr);
    ~MotionPhotoExportService() override;

    void setAsset(const PhotoAssetInfo& asset);
    void clearAsset();

    bool available() const noexcept { return available_; }
    bool busy() const noexcept { return busy_; }
    QString suggestedSuffix() const { return suggestedSuffix_; }
    int progress() const noexcept { return progress_; }

    Q_INVOKABLE bool exportCopy(const QUrl& destinationUrl);
    // Stops the running copy before it replaces anything; false when none runs.
    // A copy that already replaced its destination still reports success.
    Q_INVOKABLE bool cancel();

  signals:
    void availableChanged();
    void busyChanged();
    void suggestedSuffixChanged();
    void progressChanged();
    void exportCompleted(const QUrl& sourceUrl, const QUrl& destinationUrl);
    void exportFailed(const QUrl& sourceUrl, const QString& message);
    void exportCancelled(const QUrl& sourceUrl);

  private:
    QThreadPool& workerPool();
    void finishExport(const QUrl& sourceUrl, const MotionPhotoExportResult& result);
    void setProgress(int percent);

    std::unique_ptr<QThreadPool> pool_;
    std::shared_ptr<std::atomic_bool> cancel_;
    int progress_ = 0;
    QUrl sourceUrl_;
    QString suggestedSuffix_;
    bool available_ = false;
    bool busy_ = false;
};

} // namespace Licasa
