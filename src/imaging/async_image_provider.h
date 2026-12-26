#pragma once

#include <QMutex>
#include <QQuickAsyncImageProvider>
#include <QSet>
#include <QThreadPool>
#include <QUrl>
#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace Licasa {

class ImageResourcePolicy;
struct DecodedImageCache;
class ParallelDecodePairRegistry;
class EarlyDecode;
struct NearbyPreviewCache;

class AsyncImageProvider final : public QQuickAsyncImageProvider {
  public:
    explicit AsyncImageProvider(ImageResourcePolicy& resourcePolicy);
    ~AsyncImageProvider() override;

    QQuickImageResponse* requestImageResponse(const QString& id,
                                              const QSize& requestedSize) override;
    // Timed image frames use the same single decode worker as still images.
    void enqueueWork(std::function<void()> work);
    // Cancels readers that nothing waits for any more. Those for keptPaths, the files other
    // windows show or are loading, keep running: a cancelled request is not made again.
    void releasePictureResources(bool retainNearbyPreviews = false, const QUrl& nextImage = QUrl(),
                                 const QSet<QString>& keptPaths = {});
    void prepareNearbyPreviews(const QList<QUrl>& urls, const QSize& requestedSize,
                               int maximumImageMemoryMiB);
    qsizetype nearbyPreviewCount() const;
    qsizetype nearbyPreviewBytes() const;
    quint64 nearbyPreviewHitCount() const;
    quint64 decodedBaseCacheHitCount() const;
    bool hasDecodedFullBase(const QUrl& url) const;
    bool hasNearbyPreview(const QUrl& url) const;
    void markParallelPreviewPresented(const QString& pairId);
    // A cold start's decode of the photo it opens: requests for that file wait for it and use
    // its result until the first navigation (N7).
    void setEarlyDecode(std::shared_ptr<EarlyDecode> decode);
    // Qt may retain image providers past QQmlEngine teardown. Drain every
    // reader before the referenced ImageResourcePolicy leaves scope.
    void waitForPendingWork();

  private:
    QThreadPool pool_;
    QThreadPool navigationPreviewPool_;
    QThreadPool nearbyPreviewPool_;
    QThreadPool speculativeFullPool_;
    QThreadPool parallelPreviewPool_;
    ImageResourcePolicy& resourcePolicy_;
    std::shared_ptr<DecodedImageCache> decodedImageCache_;
    std::shared_ptr<NearbyPreviewCache> nearbyPreviewCache_;
    std::unique_ptr<ParallelDecodePairRegistry> pendingPairs_;
    QMutex requestsMutex_;
    struct ActiveRequest {
        QString path;
        std::weak_ptr<std::atomic_bool> cancelled;
    };
    std::vector<ActiveRequest> activeRequests_;
    bool nextNavigationPreview_ = false;
    QString nextNavigationPath_;
    std::shared_ptr<EarlyDecode> earlyDecode_;
};

} // namespace Licasa
