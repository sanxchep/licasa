#include "imaging/async_decode_response.h"

#include "imaging/async_decode_test_hook.h"
#include "imaging/compute/edit_compute.h"
#include "imaging/image_resource_policy.h"
#include "imaging/nearby_preview_cache.h"
#include "imaging/paired_gate_keeper.h"
#include "imaging/parallel_decode_pair.h"
#include "imaging/preview_decode_support.h"
#include "imaging/still_decode.h"
#ifdef LICASA_HAVE_FAST_TIFF_PREVIEW
#include "imaging/fast_tiff_preview.h"
#endif

#include <QDeadlineTimer>
#include <QDebug>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QQuickTextureFactory>
#include <QThreadPool>

#include <mutex>
#include <utility>

namespace Licasa {
namespace {
// How long a paired preview that started first waits for its full reader to take the gate.
constexpr int kPartnerGateWaitMs = 30;
} // namespace

AsyncDecodeResponse::AsyncDecodeResponse(DecodeRequest request, DecodeAdmission admission,
                                         ImageResourcePolicy& resourcePolicy,
                                         std::shared_ptr<DecodedImageCache> decodedImages,
                                         std::shared_ptr<NearbyPreviewCache> nearbyPreviews)
    : request_(std::move(request)), cancelled_(std::move(admission.cancelled)),
      parallelPair_(std::move(admission.pair)), earlyDecode_(std::move(admission.earlyDecode)),
      priorityNavigationPreview_(admission.navigationPreview), resourcePolicy_(resourcePolicy),
      decodedImages_(std::move(decodedImages)), nearbyPreviews_(std::move(nearbyPreviews))
{
    if (traceDecodePhases()) {
        queuedAt_ = Clock::now();
    }
    setAutoDelete(false);
}

QQuickTextureFactory* AsyncDecodeResponse::textureFactory() const
{
    return image_.isNull() ? nullptr : QQuickTextureFactory::textureFactoryForImage(image_);
}

QString AsyncDecodeResponse::errorString() const { return error_; }

void AsyncDecodeResponse::cancel() { cancelled_->store(true, std::memory_order_relaxed); }

void AsyncDecodeResponse::run()
{
    bool keeperStarted = false;
    const auto startedAt = traceTime();
    const bool priorityPreviewReady =
        !isCancelled() && priorityNavigationPreview_ && tryPriorityPreview();
    if (request_.parallelPreview && parallelPair_) {
        runPairedPreview(priorityPreviewReady);
    } else if (priorityPreviewReady) {
        // A bounded selected preview can be shown while the cancelled old
        // full reader is still retiring from LibRaw.
    } else if (!isCancelled() && request_.speculativeFull && parallelPair_) {
        keeperStarted = runSpeculativeFull();
    } else if (!isCancelled()) {
        const auto waitingAt = traceTime();
        QMutexLocker processingLock(&resourcePolicy_.processingMutex());
        addGateWait(waitingAt);
        if (!isCancelled()) {
            decode(resourcePolicy_.prepareForProcessing());
        }
    }
    if (request_.speculativeFull && parallelPair_ && !keeperStarted) {
        // A cancelled full reader never takes the gate: its preview stops waiting.
        parallelPair_->endFull();
    }
    if (isCancelled()) {
        image_ = {};
    }
    // A cancelled full response can finish while its preview retains admission.
    const bool prewarm = prewarmAfterRawDecode_ && !isCancelled() &&
                         !qEnvironmentVariableIsSet("LICASA_DISABLE_RAW_EDIT_PREWARM");
    if (traceDecodePhases()) {
        tracePhases(startedAt);
    }
    if (prewarm) {
        // Keep driver setup off the serial decoder and the full-detail
        // publication path. The shared compute lock makes this safe if an
        // edit starts before the low-priority task gets a worker.
        QThreadPool::globalInstance()->start(
            [] {
                ImageEditExecution execution;
                warmGpuImageEdits(execution);
            },
            -1);
    }
    // Qt can retire the response as soon as it observes completion. Queue
    // publication on the response's owner thread so it cannot be destroyed
    // by the pixmap reader while this worker is still emitting its signal.
    // This also lets Qt finish registering a very fast/cancelled response.
    QMetaObject::invokeMethod(this, [this] { emit finished(); }, Qt::QueuedConnection);
}

AsyncDecodeResponse::Clock::time_point AsyncDecodeResponse::traceTime()
{
    return traceDecodePhases() ? Clock::now() : Clock::time_point{};
}

// The selected photo's preview, when it can be had without waiting for the processing gate.
// True when it is ready.
bool AsyncDecodeResponse::tryPriorityPreview()
{
    // Prepared neighbors are already charged to the bounded nearby cache.
    // Reusing one needs no decoder or heavy-operation gate.
    const QString suffix = QFileInfo(request_.filePath).suffix().toLower();
    QImage preparedNeighbor = nearbyPreviews_->lookup(request_.filePath);
#ifdef LICASA_HAVE_FAST_PNG_PREVIEW
    if (preparedNeighbor.isNull() && suffix == QStringLiteral("png")) {
#ifdef LICASA_HAVE_FAST_PNG_DECODE
        // The neighbour reader takes about twice as long as our own, which
        // is used for a photo whose raster is kept. Assume a little less.
        const int ownWork = request_.fullFollows ? 650 : 1000;
#else
        constexpr int ownWork = 1000;
#endif
        nearbyPreviews_->waitForActivePng(request_.filePath, cancelled_.get(), ownWork, [this] {
            QMutex& gate = resourcePolicy_.processingMutex();
            const bool free = gate.tryLock();
            if (free) {
                gate.unlock();
            }
            return free;
        });
        if (!isCancelled()) {
            preparedNeighbor = nearbyPreviews_->lookup(request_.filePath);
        }
    }
#endif
    if (!preparedNeighbor.isNull()) {
        decode(resourcePolicy_.maximumImageMegapixels(), std::move(preparedNeighbor));
        return !image_.isNull();
    }

    constexpr int previewMegapixels = 2;
    constexpr quint64 previewPixels = quint64(previewMegapixels) * 1000000;
#ifdef LICASA_HAVE_FAST_TIFF_PREVIEW
    if (PreviewDecodeSupport::isTiffSuffix(suffix)) {
        QImage fastPreview = readFastTiffPreview(request_.filePath, request_.requestedSize,
                                                 previewPixels, 8 * 1024 * 1024, cancelled_.get());
        if (!fastPreview.isNull()) {
            decode(previewMegapixels, std::move(fastPreview));
            return !image_.isNull();
        }
        return false;
    }
#endif
    if (!admitsUngatedPreview(request_.filePath, suffix, previewPixels, cancelled_.get())) {
        return false;
    }
    decode(previewMegapixels);
    if (!image_.isNull() || isCancelled()) {
        return !image_.isNull();
    }
    // If a codec declined the bounded route, retry through the normal
    // resource gate with its usual policy and error reporting.
    error_.clear();
    return false;
}

void AsyncDecodeResponse::runPairedPreview(bool priorityPreviewReady)
{
    bool bypassGate = false;
    int pairedMaximumMegapixels = 0;
    if (!priorityPreviewReady && !isCancelled()) {
        const auto partnerAt = traceTime();
        QMutexLocker pairLock(&parallelPair_->mutex);
        // Started before its requested full reader, this preview would take the gate
        // and full detail would wait for all of it (45-190 ms, about 1 opening in 7).
        // Give the partner a moment to take the gate, then run beside it (N13).
        const QDeadlineTimer partnerDeadline(kPartnerGateWaitMs);
        while (parallelPair_->fullClaimed && !parallelPair_->fullOwnsGate &&
               !parallelPair_->fullEnded && !isCancelled() &&
               parallelPair_->fullGateCondition.wait(&parallelPair_->mutex, partnerDeadline)) {
        }
        addGateWait(partnerAt);
        bypassGate = parallelPair_->fullOwnsGate && !parallelPair_->fullEnded;
        if (bypassGate) {
            pairedMaximumMegapixels = parallelPair_->maximumMegapixels;
            parallelPair_->previewBypassedGate = true;
            bypassedGate_ = true;
        }
    }
    if (!priorityPreviewReady && !isCancelled()) {
        const auto waitingAt = traceTime();
        std::unique_lock<QMutex> processingLock(resourcePolicy_.processingMutex(), std::defer_lock);
        // The full reader can take the processing gate between the
        // pair-state check above and this lock. Recheck that state
        // while waiting so an absent RAW preview does not sit behind
        // its own full decode and add the 200 ms presentation timeout.
        while (!bypassGate && !isCancelled() &&
               !processingLock.try_lock_for(std::chrono::milliseconds(5))) {
            QMutexLocker pairLock(&parallelPair_->mutex);
            if (parallelPair_->fullOwnsGate && !parallelPair_->fullEnded) {
                bypassGate = true;
                pairedMaximumMegapixels = parallelPair_->maximumMegapixels;
                parallelPair_->previewBypassedGate = true;
                bypassedGate_ = true;
            }
        }
        addGateWait(waitingAt);
        if (bypassedGate_) {
            notifyAsyncDecodeTest("preview-bypassed");
        }
        if (!isCancelled()) {
            // The paired full reader owns the heavy gate until this
            // preview ends, including cache publication.
            decode(bypassGate ? pairedMaximumMegapixels : resourcePolicy_.prepareForProcessing());
        }
    }
    if (bypassedGate_) {
        notifyAsyncDecodeTest("preview-before-finish");
    }
    parallelPair_->finishPreview(isCancelled() || !error_.isEmpty());
    if (bypassedGate_) {
        QMutexLocker pairLock(&parallelPair_->mutex);
        while (parallelPair_->fullEnded && parallelPair_->fullOwnsGate) {
            parallelPair_->fullGateCondition.wait(&parallelPair_->mutex);
        }
    }
}

bool AsyncDecodeResponse::runSpeculativeFull()
{
    const auto waitingAt = traceTime();
    PairedGateKeeper keeper(parallelPair_, cancelled_, resourcePolicy_);
    const bool keeperStarted = keeper.start();
    if (!keeperStarted) {
        serializedFallback_ = true;
        parallelPair_->endFull();
        notifyAsyncDecodeTest("serial-full-waiting");
        std::unique_lock<QMutex> gate(resourcePolicy_.processingMutex(), std::defer_lock);
        while (!isCancelled() && !gate.try_lock_for(std::chrono::milliseconds(5))) {
        }
        if (gate.owns_lock() && !isCancelled()) {
            notifyAsyncDecodeTest("serial-full-admitted");
            decode(resourcePolicy_.prepareForProcessing());
        }
    }
    const int maximumMegapixels = keeper.waitForAdmission();
    addGateWait(waitingAt);
    if (maximumMegapixels > 0) {
        notifyAsyncDecodeTest("full-admitted");
        if (!isCancelled()) {
            decode(maximumMegapixels);
        }
        keeper.finishDecode();
    }
    keeper.waitForRelease();
    return keeperStarted;
}

void AsyncDecodeResponse::decode(int maximumMegapixels, QImage prepared)
{
    const StillDecodeContext context{
        request_,
        resourcePolicy_,
        *decodedImages_,
        *nearbyPreviews_,
        earlyDecode_.get(),
        cancelled_.get(),
        request_.speculativeFull && !serializedFallback_ ? parallelPair_.get() : nullptr};
    StillDecodeResult result = decodeStill(context, maximumMegapixels, std::move(prepared));
    // An error from an earlier attempt for this request stays unless this one replaces it.
    if (!result.error.isEmpty()) {
        error_ = std::move(result.error);
    }
    if (result.image.isNull()) {
        return;
    }
    image_ = std::move(result.image);
    prewarmAfterRawDecode_ = request_.rawInteractiveDevelopment && !result.cacheHit;
}

void AsyncDecodeResponse::addGateWait(Clock::time_point waitingAt)
{
    if (traceDecodePhases()) {
        gateWait_ += Clock::now() - waitingAt;
    }
}

void AsyncDecodeResponse::tracePhases(Clock::time_point startedAt) const
{
    const auto finishedAt = Clock::now();
    const auto milliseconds = [](Clock::duration duration) {
        return std::chrono::duration<double, std::milli>(duration).count();
    };
    const char* stage = priorityNavigationPreview_           ? "navigation-preview"
                        : request_.parallelPreview           ? "parallel-preview"
                        : request_.speculativeFull           ? "speculative-full"
                        : request_.rawFastDevelopment        ? "raw-fast"
                        : request_.rawInteractiveDevelopment ? "raw-interactive"
                        : request_.fullDetail                ? "full"
                                                             : "preview";
    qInfo().noquote() << "[Licasa] Decode phases:" << stage
                      << "queue_ms=" << milliseconds(startedAt - queuedAt_)
                      << "gate_ms=" << milliseconds(gateWait_)
                      << "worker_ms=" << milliseconds(finishedAt - startedAt)
                      << "cancelled=" << isCancelled() << "error=" << !error_.isEmpty()
                      << "output=" << image_.size() << "bypassed=" << bypassedGate_;
}

bool AsyncDecodeResponse::isCancelled() const noexcept
{
    return cancelled_->load(std::memory_order_relaxed);
}

} // namespace Licasa
