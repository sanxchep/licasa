#pragma once

#include "io/atomic_file_copy.h"

#include <QObject>
#include <QString>
#include <QUrl>

#include <atomic>
#include <memory>

class QThreadPool;

namespace Licasa {

class ImageResourcePolicy;

struct AnimationExportResult {
    QUrl destinationUrl;
    QString errorMessage;
};

// Byte-identical animation-copy primitive. The source is revalidated as an
// animated image at the export boundary, copied from a pinned open descriptor,
// and committed atomically. No frame decode/transcode output is generated.
AnimationExportResult copyAnimationFile(ImageResourcePolicy& resourcePolicy, const QUrl& sourceUrl,
                                        const QUrl& destinationUrl,
                                        const CopyControl& control = {});

// Shared async bridge for animation-copy export. The source URL is an ordinary
// viewer asset path already known to QML; animation authority is revalidated in
// C++ on the worker immediately before any destination is committed.
class AnimationExportService final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(int progress READ progress NOTIFY progressChanged) // Percent copied.

  public:
    explicit AnimationExportService(ImageResourcePolicy& resourcePolicy, QObject* parent = nullptr);
    ~AnimationExportService() override;

    bool busy() const noexcept { return busy_; }
    int progress() const noexcept { return progress_; }

    Q_INVOKABLE bool exportCopy(const QUrl& sourceUrl, const QUrl& destinationUrl);
    // Stops the running copy before it replaces anything; false when none runs.
    // A copy that already replaced its destination still reports success.
    Q_INVOKABLE bool cancel();

  signals:
    void busyChanged();
    void progressChanged();
    void exportCompleted(const QUrl& sourceUrl, const QUrl& destinationUrl);
    void exportFailed(const QUrl& sourceUrl, const QString& message);
    void exportCancelled(const QUrl& sourceUrl);

  private:
    QThreadPool& workerPool();
    void finishExport(const QUrl& sourceUrl, const AnimationExportResult& result);
    void setProgress(int percent);

    std::unique_ptr<QThreadPool> pool_;
    std::shared_ptr<std::atomic_bool> cancel_;
    int progress_ = 0;
    ImageResourcePolicy& resourcePolicy_;
    bool busy_ = false;
};

} // namespace Licasa
