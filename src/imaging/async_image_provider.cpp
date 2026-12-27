#include "imaging/async_image_provider.h"

#include "imaging/async_decode_response.h"
#include "imaging/compute/edit_compute.h"
#include "imaging/decode_request.h"
#include "imaging/decoded_image_cache.h"
#include "imaging/early_decode.h"
#include "imaging/image_resource_policy.h"
#include "imaging/nearby_preview_cache.h"
#include "imaging/parallel_decode_pair.h"
#include "imaging/still_source_stamp.h"

#include <QFileInfo>
#include <QMutexLocker>

#include <algorithm>
#include <atomic>
#include <utility>

namespace Licasa {

AsyncImageProvider::AsyncImageProvider(ImageResourcePolicy& resourcePolicy)
    : resourcePolicy_(resourcePolicy), decodedImageCache_(std::make_shared<DecodedImageCache>()),
      nearbyPreviewCache_(std::make_shared<NearbyPreviewCache>()),
      pendingPairs_(std::make_unique<ParallelDecodePairRegistry>())
{
    // Ordinary edits/animation work remain serial. Only an explicitly paired
    // bounded preview and admitted full read may overlap.
    pool_.setMaxThreadCount(1);
    pool_.setExpiryTimeout(1000);
    navigationPreviewPool_.setMaxThreadCount(1);
    navigationPreviewPool_.setExpiryTimeout(1000);
    nearbyPreviewPool_.setMaxThreadCount(1);
    nearbyPreviewPool_.setExpiryTimeout(1000);
    speculativeFullPool_.setMaxThreadCount(1);
    speculativeFullPool_.setExpiryTimeout(1000);
    parallelPreviewPool_.setMaxThreadCount(1);
    parallelPreviewPool_.setExpiryTimeout(1000);
}

AsyncImageProvider::~AsyncImageProvider()
{
    // Drain queued retirement work as well as active decodes. Clearing the
    // queue can destroy captured readers on the GUI thread and discard the
    // completion of a cancelled image response.
    waitForPendingWork();
}

void AsyncImageProvider::waitForPendingWork()
{
    pool_.waitForDone();
    navigationPreviewPool_.waitForDone();
    nearbyPreviewPool_.waitForDone();
    parallelPreviewPool_.waitForDone();
    speculativeFullPool_.waitForDone();
}

void AsyncImageProvider::enqueueWork(std::function<void()> work) { pool_.start(std::move(work)); }

void AsyncImageProvider::releasePictureResources(bool retainNearbyPreviews, const QUrl& nextImage,
                                                 const QSet<QString>& keptPaths)
{
    // Navigation can happen while a full RAW reader still owns the processing
    // gate. Cancel its native decode before the next image requests a preview.
    // Keep the already-presented QML texture; only in-flight readers stop.
    {
        QMutexLocker requestsLock(&requestsMutex_);
        const auto released = [&keptPaths](const ActiveRequest& request) {
            if (keptPaths.contains(request.path)) {
                return false;
            }
            if (const auto cancelled = request.cancelled.lock()) {
                cancelled->store(true, std::memory_order_relaxed);
            }
            return true;
        };
        activeRequests_.erase(
            std::remove_if(activeRequests_.begin(), activeRequests_.end(), released),
            activeRequests_.end());
        pendingPairs_->clear(keptPaths);
        // The cold start's photo is left: let its raster go. Joining a reader that is still
        // running would hold the window, so a worker drops the last reference.
        if (earlyDecode_ && !keptPaths.contains(earlyDecode_->path())) {
            earlyDecode_->cancel();
            QThreadPool::globalInstance()->start(
                [retired = std::move(earlyDecode_)]() mutable { retired.reset(); });
        }
        nextNavigationPreview_ = retainNearbyPreviews;
        nextNavigationPath_ =
            retainNearbyPreviews && nextImage.isLocalFile() ? nextImage.toLocalFile() : QString();
    }
    // Keep filling the current neighbor window until the new center is ready.
    // Most prepared entries still overlap after a single navigation step.
    if (!retainNearbyPreviews) {
        nearbyPreviewCache_->clear();
    } else {
        // A selected image has priority over expensive nearby codec work.
        // The completed nearby entries remain available for this navigation.
        nearbyPreviewCache_->cancelActiveHeavyCodec();
    }
    // Decode-cache ownership lives on this serial pool. Release both its CPU
    // raster and GPU staging buffers after earlier image work has finished.
    // Both run after earlier work, which can outlast the next photo's preview:
    // what that preview keeps for its own full request stays.
    const QString kept = retainNearbyPreviews && nextImage.isLocalFile()
                             ? QFileInfo(nextImage.toLocalFile()).absoluteFilePath()
                             : QString();
    pool_.start([cache = decodedImageCache_, kept] {
        cache->clearExcept(kept);
        releaseGpuImageEditBuffers();
    });
    speculativeFullPool_.start([cache = decodedImageCache_, kept] { cache->clearExcept(kept); });
}

void AsyncImageProvider::prepareNearbyPreviews(const QList<QUrl>& urls, const QSize& requestedSize,
                                               int maximumImageMemoryMiB)
{
    if (nearbyPreviewCache_->setWindow(urls, requestedSize, maximumImageMemoryMiB)) {
        nearbyPreviewPool_.start([cache = nearbyPreviewCache_,
                                  this] { cache->run(resourcePolicy_, nearbyPreviewPool_); },
                                 -1);
    }
}

qsizetype AsyncImageProvider::nearbyPreviewCount() const { return nearbyPreviewCache_->count(); }

qsizetype AsyncImageProvider::nearbyPreviewBytes() const
{
    return nearbyPreviewCache_->retainedBytes();
}

quint64 AsyncImageProvider::nearbyPreviewHitCount() const { return nearbyPreviewCache_->hits(); }

quint64 AsyncImageProvider::decodedBaseCacheHitCount() const
{
    QMutexLocker lock(&decodedImageCache_->mutex);
    return decodedImageCache_->hitCount;
}

bool AsyncImageProvider::hasDecodedFullBase(const QUrl& url) const
{
    return url.isLocalFile() &&
           decodedImageCache_->containsFullFor(StillSourceStamp(QFileInfo(url.toLocalFile())),
                                               resourcePolicy_.maximumImageMegapixels());
}

bool AsyncImageProvider::hasNearbyPreview(const QUrl& url) const
{
    return url.isLocalFile() && !nearbyPreviewCache_->lookup(url.toLocalFile()).isNull();
}

void AsyncImageProvider::markParallelPreviewPresented(const QString& pairId)
{
    pendingPairs_->markPresented(pairId);
}

void AsyncImageProvider::setEarlyDecode(std::shared_ptr<EarlyDecode> decode)
{
    QMutexLocker requestsLock(&requestsMutex_);
    earlyDecode_ = std::move(decode);
}

QQuickImageResponse* AsyncImageProvider::requestImageResponse(const QString& id,
                                                              const QSize& requestedSize)
{
    DecodeRequest request = parseDecodeRequest(id, requestedSize);
    DecodeAdmission admission;
    admission.cancelled = std::make_shared<std::atomic_bool>(false);
    {
        QMutexLocker requestsLock(&requestsMutex_);
        if (earlyDecode_ && earlyDecode_->path() == request.filePath) {
            admission.earlyDecode = earlyDecode_;
        }
        // Pair ownership and cancellation admission share the resource-scope
        // boundary. Release cannot clear a new pair but miss its request flag.
        if (!request.pairFingerprint.isEmpty()) {
            admission.pair = pendingPairs_->claim(request.pairId, request.pairFingerprint,
                                                  request.parallelPreview
                                                      ? ParallelDecodePairRegistry::Role::Preview
                                                      : ParallelDecodePairRegistry::Role::Full,
                                                  request.filePath);
        }
        activeRequests_.erase(
            std::remove_if(activeRequests_.begin(), activeRequests_.end(),
                           [](const auto& active) { return active.cancelled.expired(); }),
            activeRequests_.end());
        activeRequests_.push_back({request.filePath, admission.cancelled});
        const bool selectedImage =
            nextNavigationPath_.isEmpty() || request.filePath == nextNavigationPath_;
        if (!request.fullDetail && nextNavigationPreview_ && selectedImage) {
            admission.navigationPreview = true;
            nextNavigationPreview_ = false;
        } else if (request.fullDetail && !(request.speculativeFull && admission.pair) &&
                   selectedImage) {
            // A direct full request is the selected image. Do not save the
            // one-shot preview slot for an unrelated later edit request.
            nextNavigationPreview_ = false;
        }
    }
    // Without a pair, neither half runs beside anything.
    request.parallelPreview = request.parallelPreview && admission.pair;
    request.speculativeFull = request.speculativeFull && admission.pair;
    QThreadPool& pool = request.speculativeFull       ? speculativeFullPool_
                        : admission.navigationPreview ? navigationPreviewPool_
                        : request.parallelPreview     ? parallelPreviewPool_
                                                      : pool_;
    auto* response =
        new AsyncDecodeResponse(std::move(request), std::move(admission), resourcePolicy_,
                                decodedImageCache_, nearbyPreviewCache_);
    pool.start(response);
    return response;
}

} // namespace Licasa
