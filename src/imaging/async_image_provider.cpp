#include "imaging/async_image_provider.h"
#include "imaging/compressed_input.h"
#include "imaging/compute/edit_compute.h"
#include "imaging/display_color.h"
#include "imaging/early_decode.h"
#include "imaging/fast_pnm_preview.h"
#include "imaging/fast_xpm_decode.h"
#ifdef LICASA_HAVE_FAST_SVGZ_INPUT
#include "imaging/fast_svgz_input.h"
#endif
#include "imaging/image_decode_contract.h"
#include "imaging/image_edit_pipeline.h"
#include "imaging/image_processing.h"
#include "imaging/image_resource_policy.h"
#include "imaging/nearby_preview_cache.h"
#include "imaging/parallel_decode_pair.h"
#include "imaging/parallel_smooth_scale.h"
#include "imaging/preview_decode_support.h"
#include "imaging/still_source_stamp.h"
#ifdef LICASA_HAVE_FAST_PNG_PREVIEW
#include "imaging/fast_png_preview.h"
#endif
#ifdef LICASA_HAVE_FAST_PNG_DECODE
#include "imaging/fast_png_decode.h"
#endif
#ifdef LICASA_HAVE_FAST_WEBP_PREVIEW
#include "imaging/fast_webp_preview.h"
#endif
#ifdef LICASA_HAVE_FAST_TIFF_PREVIEW
#include "imaging/fast_tiff_preview.h"
#endif
#ifdef LICASA_EARLY_PROGRESSIVE_JPEG
#include "imaging/progressive_jpeg_preview.h"
#endif
#include <QBuffer>
#include <QColorSpace>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDeadlineTimer>
#include <QDebug>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QMutexLocker>
#include <QQuickTextureFactory>
#include <QUrlQuery>
#include <QWaitCondition>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <optional>
#include <system_error>
#include <thread>
#include <utility>

namespace Licasa {
static std::atomic<std::function<void(const char*)>*> asyncDecodeTestHook{nullptr};

void setAsyncDecodeTestHook(std::function<void(const char*)>* hook)
{
    asyncDecodeTestHook.store(hook, std::memory_order_release);
}

namespace {
using namespace PreviewDecodeSupport;

void notifyAsyncDecodeTest(const char* phase)
{
    if (auto* hook = asyncDecodeTestHook.load(std::memory_order_acquire)) {
        (*hook)(phase);
    }
}

} // namespace

struct DecodedImageCache {
    static QSize normalizedRequestedSize(const QSize& requested)
    {
        return requested.width() > 0 && requested.height() > 0 ? requested : QSize();
    }

    QMutex mutex;
    std::optional<StillSourceStamp> source;
    QSize requestedSize;
    int maximumMegapixels = 0;
    bool fullDetail = false;
    bool rawFastDevelopment = false;
    bool oneShot = false;
    QImage image;
    quint64 hitCount = 0;

    bool matchesFile(const StillSourceStamp& file, int megapixels) const
    {
        return !image.isNull() && source && source->matches(file) &&
               maximumMegapixels == megapixels;
    }

    bool preserveFullFor(const StillSourceStamp& file, int megapixels)
    {
        QMutexLocker lock(&mutex);
        return fullDetail && matchesFile(file, megapixels);
    }

    bool containsFullFor(const StillSourceStamp& file, int megapixels)
    {
        QMutexLocker lock(&mutex);
        return fullDetail && !rawFastDevelopment && requestedSize.isEmpty() &&
               matchesFile(file, megapixels);
    }

    QImage lookup(const StillSourceStamp& file, const QSize& requested, int megapixels, bool full,
                  bool rawFast)
    {
        QMutexLocker lock(&mutex);
        if (matchesFile(file, megapixels) && requestedSize == normalizedRequestedSize(requested) &&
            fullDetail == full && rawFastDevelopment == rawFast) {
            ++hitCount;
            return oneShot ? std::exchange(image, QImage()) : image;
        }
        return {};
    }

    bool store(const StillSourceStamp& file, const QSize& requested, int megapixels, bool full,
               bool rawFast, const QImage& decoded, const std::atomic_bool* cancelled)
    {
        notifyAsyncDecodeTest("cache-before-lock");
        QMutexLocker lock(&mutex);
        // A late preview edit must not evict the full sensor base that later
        // full-detail edits need. This can race with the speculative reader.
        if (cancelled->load(std::memory_order_relaxed) ||
            (!full && fullDetail && matchesFile(file, megapixels)) || !file.isCurrent()) {
            return false;
        }
        source = file;
        requestedSize = normalizedRequestedSize(requested);
        maximumMegapixels = megapixels;
        fullDetail = full;
        rawFastDevelopment = rawFast;
        oneShot =
            quint64(decoded.sizeInBytes()) > ImageDecodeContract::maximumDecodedBaseCacheBytes;
        image = decoded;
        return true;
    }

    void clearExcept(const QString& path)
    {
        QMutexLocker lock(&mutex);
        if (path.isEmpty() || !source || source->path != path) {
            clearLocked();
        }
    }

    void clear()
    {
        QMutexLocker lock(&mutex);
        clearLocked();
    }

    void clearLocked()
    {
        source.reset();
        requestedSize = {};
        maximumMegapixels = 0;
        fullDetail = false;
        rawFastDevelopment = false;
        oneShot = false;
        image = {};
    }
};

namespace {
constexpr qsizetype kMaximumDecodedBaseCacheBytes =
    qsizetype(ImageDecodeContract::maximumDecodedBaseCacheBytes);

// The raster of an ordinary photo, held only while its preview is made.
constexpr quint64 kMaximumPassingPngBytes = 64ULL * 1024 * 1024;
// A fullscreen preview of a 16:9 photo on a 4K screen, with the request's margin.
constexpr qsizetype kMaximumFastPreviewBytes = 48 * 1024 * 1024;
// How long a paired preview that started first waits for its full reader to take the gate.
constexpr int kPartnerGateWaitMs = 30;

// The keeper holds admission until the bypassing preview has finished, even
// when the cancelled full response has already retired.
struct PairedGateKeeper {
    QMutex mutex;
    QWaitCondition changed;
    bool launchResolved = false;
    bool launchAllowed = false;
    bool admitted = false;
    bool decodeFinished = false;
    bool stopped = false;
    int maximumMegapixels = 0;
};

bool traceDecodeCache() { return qEnvironmentVariableIsSet("LICASA_TRACE_DECODE_CACHE"); }

bool queryBooleanValue(const QUrlQuery& query, const QString& key, bool defaultValue)
{
    if (!query.hasQueryItem(key)) {
        return defaultValue;
    }

    const QString value = query.queryItemValue(key).trimmed().toLower();
    return value == QStringLiteral("1") || value == QStringLiteral("true") ||
           value == QStringLiteral("yes") || value == QStringLiteral("on");
}

void reportEditBackendChange(const QString& backend)
{
    // Paired preview and full responses may report from different worker pools.
    static QMutex backendMutex;
    static QString lastReportedBackend;
    QMutexLocker lock(&backendMutex);
    if (backend != lastReportedBackend) {
        lastReportedBackend = backend;
        qInfo().noquote() << "[Licasa] Image edit backend:" << backend;
    }
}

class AsyncDecodeResponse final : public QQuickImageResponse, public QRunnable {
  public:
    AsyncDecodeResponse(QString filePath, QSize requestedSize, ImageEditParameters editParameters,
                        bool colorManagedRendering, bool fullDetail, bool rawFastDevelopment,
                        bool rawInteractiveDevelopment, bool editWarmupRequested,
                        bool parallelPreview, bool speculativeFull,
                        std::shared_ptr<ParallelDecodePair> parallelPair,
                        ImageResourcePolicy& resourcePolicy,
                        std::shared_ptr<DecodedImageCache> decodedImageCache,
                        std::shared_ptr<NearbyPreviewCache> nearbyPreviewCache,
                        std::shared_ptr<std::atomic_bool> cancelled, bool priorityNavigationPreview,
                        bool fullBaseHandoff, bool fullFollows,
                        std::shared_ptr<EarlyDecode> earlyDecode)
        : filePath_(std::move(filePath)), requestedSize_(requestedSize),
          editParameters_(std::move(editParameters)), colorManagedRendering_(colorManagedRendering),
          fullDetail_(fullDetail), rawFastDevelopment_(rawFastDevelopment),
          rawInteractiveDevelopment_(rawInteractiveDevelopment),
          editWarmupRequested_(editWarmupRequested), parallelPreview_(parallelPreview),
          speculativeFull_(speculativeFull), parallelPair_(std::move(parallelPair)),
          resourcePolicy_(resourcePolicy), decodedImageCache_(std::move(decodedImageCache)),
          nearbyPreviewCache_(std::move(nearbyPreviewCache)), cancelled_(std::move(cancelled)),
          priorityNavigationPreview_(priorityNavigationPreview), fullBaseHandoff_(fullBaseHandoff),
          fullFollows_(fullFollows), earlyDecode_(std::move(earlyDecode))
    {
        if (traceDecodePhases()) {
            queuedAt_ = Clock::now();
        }
        setAutoDelete(false);
    }

    QQuickTextureFactory* textureFactory() const override
    {
        return image_.isNull() ? nullptr : QQuickTextureFactory::textureFactoryForImage(image_);
    }

    QString errorString() const override { return error_; }

    void cancel() override { cancelled_->store(true, std::memory_order_relaxed); }

    void run() override
    {
        bool keeperStarted = false;
        const bool tracing = traceDecodePhases();
        const auto startedAt = tracing ? Clock::now() : Clock::time_point{};
        Clock::duration gateWait{};
        const auto recordGateWait = [&](Clock::time_point waitingAt) {
            if (tracing) {
                gateWait += Clock::now() - waitingAt;
            }
        };
        const bool priorityPreviewReady =
            !isCancelled() && priorityNavigationPreview_ && tryPriorityPreview();
        if (parallelPreview_ && parallelPair_) {
            bool bypassGate = false;
            int pairedMaximumMegapixels = 0;
            if (!priorityPreviewReady && !isCancelled()) {
                const auto partnerAt = tracing ? Clock::now() : Clock::time_point{};
                QMutexLocker pairLock(&parallelPair_->mutex);
                // Started before its requested full reader, this preview would take the gate
                // and full detail would wait for all of it (45-190 ms, about 1 opening in 7).
                // Give the partner a moment to take the gate, then run beside it (N13).
                const QDeadlineTimer partnerDeadline(kPartnerGateWaitMs);
                while (
                    parallelPair_->fullClaimed && !parallelPair_->fullOwnsGate &&
                    !parallelPair_->fullEnded && !isCancelled() &&
                    parallelPair_->fullGateCondition.wait(&parallelPair_->mutex, partnerDeadline)) {
                }
                recordGateWait(partnerAt);
                bypassGate = parallelPair_->fullOwnsGate && !parallelPair_->fullEnded;
                if (bypassGate) {
                    pairedMaximumMegapixels = parallelPair_->maximumMegapixels;
                    parallelPair_->previewBypassedGate = true;
                    bypassedGate_ = true;
                }
            }
            if (!priorityPreviewReady && !isCancelled()) {
                const auto waitingAt = tracing ? Clock::now() : Clock::time_point{};
                std::unique_lock<QMutex> processingLock(resourcePolicy_.processingMutex(),
                                                        std::defer_lock);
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
                recordGateWait(waitingAt);
                if (bypassedGate_) {
                    notifyAsyncDecodeTest("preview-bypassed");
                }
                if (!isCancelled()) {
                    // The paired full reader owns the heavy gate until this
                    // preview ends, including cache publication.
                    decodeImage(bypassGate ? pairedMaximumMegapixels
                                           : resourcePolicy_.prepareForProcessing());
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
        } else if (priorityPreviewReady) {
            // A bounded selected preview can be shown while the cancelled old
            // full reader is still retiring from LibRaw.
        } else if (!isCancelled() && speculativeFull_ && parallelPair_) {
            const auto waitingAt = tracing ? Clock::now() : Clock::time_point{};
            const auto keeper = std::make_shared<PairedGateKeeper>();
            const auto pair = parallelPair_;
            const auto cancelled = cancelled_;
            auto* policy = &resourcePolicy_;
            try {
                notifyAsyncDecodeTest("keeper-before-create");
                std::thread keeperThread([keeper, pair, cancelled, policy] {
                    {
                        QMutexLocker lock(&keeper->mutex);
                        while (!keeper->launchResolved) {
                            keeper->changed.wait(&keeper->mutex);
                        }
                        if (!keeper->launchAllowed) {
                            notifyAsyncDecodeTest("keeper-launch-aborted");
                            keeper->stopped = true;
                            keeper->changed.wakeAll();
                            return;
                        }
                    }
                    std::unique_lock<QMutex> gate(policy->processingMutex(), std::defer_lock);
                    notifyAsyncDecodeTest("keeper-waiting");
                    while (!cancelled->load(std::memory_order_relaxed) &&
                           !gate.try_lock_for(std::chrono::milliseconds(5))) {
                    }
                    if (!gate.owns_lock()) {
                        pair->endFull();
                        QMutexLocker lock(&keeper->mutex);
                        keeper->stopped = true;
                        keeper->changed.wakeAll();
                        return;
                    }
                    const int maximumMegapixels = policy->prepareForProcessing();
                    {
                        QMutexLocker lock(&pair->mutex);
                        pair->maximumMegapixels = maximumMegapixels;
                        pair->fullOwnsGate = true;
                        pair->fullGateCondition.wakeAll();
                    }
                    {
                        QMutexLocker lock(&keeper->mutex);
                        keeper->maximumMegapixels = maximumMegapixels;
                        keeper->admitted = true;
                        keeper->changed.wakeAll();
                        while (!keeper->decodeFinished) {
                            keeper->changed.wait(&keeper->mutex);
                        }
                    }
                    {
                        QMutexLocker lock(&pair->mutex);
                        pair->fullEnded = true;
                        pair->fullGateCondition.wakeAll();
                        while (pair->previewBypassedGate && !pair->previewFinished) {
                            pair->previewFinishedCondition.wait(&pair->mutex);
                        }
                    }
                    gate.unlock();
                    {
                        QMutexLocker lock(&pair->mutex);
                        pair->fullOwnsGate = false;
                        pair->fullGateCondition.wakeAll();
                    }
                    {
                        QMutexLocker lock(&keeper->mutex);
                        keeper->stopped = true;
                        keeper->changed.wakeAll();
                    }
                });
                try {
                    notifyAsyncDecodeTest("keeper-before-detach");
                    keeperThread.detach();
                } catch (...) {
                    {
                        QMutexLocker lock(&keeper->mutex);
                        keeper->launchResolved = true;
                        keeper->changed.wakeAll();
                    }
                    if (keeperThread.joinable()) {
                        keeperThread.join();
                    } else {
                        QMutexLocker lock(&keeper->mutex);
                        while (!keeper->stopped) {
                            keeper->changed.wait(&keeper->mutex);
                        }
                    }
                    throw;
                }
                {
                    QMutexLocker lock(&keeper->mutex);
                    keeper->launchAllowed = true;
                    keeper->launchResolved = true;
                    keeper->changed.wakeAll();
                }
                keeperStarted = true;
            } catch (const std::system_error&) {
                serializedFallback_ = true;
                pair->endFull();
                notifyAsyncDecodeTest("serial-full-waiting");
                std::unique_lock<QMutex> gate(policy->processingMutex(), std::defer_lock);
                while (!isCancelled() && !gate.try_lock_for(std::chrono::milliseconds(5))) {
                }
                if (gate.owns_lock() && !isCancelled()) {
                    notifyAsyncDecodeTest("serial-full-admitted");
                    decodeImage(policy->prepareForProcessing());
                }
                QMutexLocker lock(&keeper->mutex);
                keeper->stopped = true;
            }
            int maximumMegapixels = 0;
            {
                QMutexLocker lock(&keeper->mutex);
                while (!keeper->admitted && !keeper->stopped) {
                    keeper->changed.wait(&keeper->mutex);
                }
                maximumMegapixels = keeper->maximumMegapixels;
            }
            recordGateWait(waitingAt);
            if (maximumMegapixels > 0) {
                notifyAsyncDecodeTest("full-admitted");
                if (!isCancelled()) {
                    decodeImage(maximumMegapixels);
                }
                {
                    QMutexLocker lock(&parallelPair_->mutex);
                    parallelPair_->fullEnded = true;
                    parallelPair_->fullGateCondition.wakeAll();
                }
                QMutexLocker lock(&keeper->mutex);
                keeper->decodeFinished = true;
                keeper->changed.wakeAll();
            }
            bool previewKeepsKeeperAlive = false;
            {
                QMutexLocker pairLock(&parallelPair_->mutex);
                while (parallelPair_->previewBypassedGate && !parallelPair_->previewFinished &&
                       !isCancelled()) {
                    notifyAsyncDecodeTest("full-waiting");
                    parallelPair_->previewFinishedCondition.wait(&parallelPair_->mutex, 20);
                }
                previewKeepsKeeperAlive = isCancelled() && parallelPair_->previewBypassedGate &&
                                          !parallelPair_->previewFinished;
            }
            if (!previewKeepsKeeperAlive) {
                QMutexLocker lock(&keeper->mutex);
                while (!keeper->stopped) {
                    keeper->changed.wait(&keeper->mutex);
                }
            }
        } else if (!isCancelled()) {
            const auto waitingAt = tracing ? Clock::now() : Clock::time_point{};
            QMutexLocker processingLock(&resourcePolicy_.processingMutex());
            recordGateWait(waitingAt);
            if (!isCancelled()) {
                decodeImage(resourcePolicy_.prepareForProcessing());
            }
        }
        if (speculativeFull_ && parallelPair_ && !keeperStarted) {
            // A cancelled full reader never takes the gate: its preview stops waiting.
            parallelPair_->endFull();
        }
        if (isCancelled()) {
            image_ = {};
        }
        // A cancelled full response can finish while its preview retains admission.
        const bool prewarm = prewarmAfterRawDecode_ && !isCancelled() &&
                             !qEnvironmentVariableIsSet("LICASA_DISABLE_RAW_EDIT_PREWARM");
        if (tracing) {
            const auto finishedAt = Clock::now();
            const auto milliseconds = [](Clock::duration duration) {
                return std::chrono::duration<double, std::milli>(duration).count();
            };
            const char* stage = priorityNavigationPreview_   ? "navigation-preview"
                                : parallelPreview_           ? "parallel-preview"
                                : speculativeFull_           ? "speculative-full"
                                : rawFastDevelopment_        ? "raw-fast"
                                : rawInteractiveDevelopment_ ? "raw-interactive"
                                : fullDetail_                ? "full"
                                                             : "preview";
            qInfo().noquote() << "[Licasa] Decode phases:" << stage
                              << "queue_ms=" << milliseconds(startedAt - queuedAt_)
                              << "gate_ms=" << milliseconds(gateWait)
                              << "worker_ms=" << milliseconds(finishedAt - startedAt)
                              << "cancelled=" << isCancelled() << "error=" << !error_.isEmpty()
                              << "output=" << image_.size() << "bypassed=" << bypassedGate_;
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

  private:
    using Clock = std::chrono::steady_clock;

    static bool traceDecodePhases()
    {
        static const bool enabled = qEnvironmentVariableIsSet("LICASA_TRACE_DECODE_PHASES");
        return enabled;
    }

    bool tryPriorityPreview()
    {
        // Prepared neighbors are already charged to the bounded nearby cache.
        // Reusing one needs no decoder or heavy-operation gate.
        const QString suffix = QFileInfo(filePath_).suffix().toLower();
        QImage preparedNeighbor = nearbyPreviewCache_->lookup(filePath_);
#ifdef LICASA_HAVE_FAST_PNG_PREVIEW
        if (preparedNeighbor.isNull() && suffix == QStringLiteral("png")) {
#ifdef LICASA_HAVE_FAST_PNG_DECODE
            // The neighbour reader takes about twice as long as our own, which
            // is used for a photo whose raster is kept. Assume a little less.
            const int ownWork = fullFollows_ ? 650 : 1000;
#else
            constexpr int ownWork = 1000;
#endif
            nearbyPreviewCache_->waitForActivePng(filePath_, cancelled_.get(), ownWork, [this] {
                QMutex& gate = resourcePolicy_.processingMutex();
                const bool free = gate.tryLock();
                if (free) {
                    gate.unlock();
                }
                return free;
            });
            if (!isCancelled()) {
                preparedNeighbor = nearbyPreviewCache_->lookup(filePath_);
            }
        }
#endif
        if (!preparedNeighbor.isNull()) {
            decodeImage(resourcePolicy_.maximumImageMegapixels(), std::move(preparedNeighbor));
            return !image_.isNull();
        }

        constexpr int previewMegapixels = 2;
        constexpr quint64 previewPixels = quint64(previewMegapixels) * 1000000;
        const bool jpeg = isJpegSuffix(suffix);
        const bool smallRaster = suffix == QStringLiteral("png") ||
                                 suffix == QStringLiteral("bmp") ||
                                 suffix == QStringLiteral("webp");
        const bool raw = isRawSuffix(suffix);
#ifdef LICASA_HAVE_FAST_TIFF_PREVIEW
        if (isTiffSuffix(suffix)) {
            QImage fastPreview = readFastTiffPreview(filePath_, requestedSize_, previewPixels,
                                                     8 * 1024 * 1024, cancelled_.get());
            if (!fastPreview.isNull()) {
                decodeImage(previewMegapixels, std::move(fastPreview));
                return !image_.isNull();
            }
            return false;
        }
#endif
        if (!jpeg && !smallRaster && !raw) {
            return false;
        }

        bool safe = false;
        {
            if (!inflatesWithinLimit(filePath_)) {
                return false;
            }
            QImageReader reader(filePath_);
            ImageDecodeContract::configure(reader, previewPixels, cancelled_.get());
            if (!reader.canRead() || isCancelled()) {
                return false;
            }
            const QSize source = ImageDecodeContract::rasterSize(reader);
            const QSize embedded = reader.device()
                                       ->property(ImageDecodeContract::embeddedPreviewSizeProperty)
                                       .toSize();
            const bool scalableEmbeddedJpeg =
                reader.device()
                    ->property(ImageDecodeContract::scalableEmbeddedJpegProperty)
                    .toBool();
            const bool boundedSource = ImageDecodeContract::allows(source, previewPixels);
            safe =
                (jpeg && (boundedSource || reader.supportsOption(QImageIOHandler::ScaledSize))) ||
                (smallRaster && boundedSource) ||
                (raw &&
                 (ImageDecodeContract::allows(embedded, previewPixels) || scalableEmbeddedJpeg));
        }
        if (!safe) {
            return false;
        }

        decodeImage(previewMegapixels);
        if (!image_.isNull() || isCancelled()) {
            return !image_.isNull();
        }
        // If a codec declined the bounded route, retry through the normal
        // resource gate with its usual policy and error reporting.
        error_.clear();
        return false;
    }

    void decodeImage(int maximumMegapixels, QImage preparedNeighbor = {})
    {
        const quint64 maximumPixels = ImageProcessing::pixelsForMegapixels(maximumMegapixels);
        const quint64 maximumFullBaseBytes =
            fullBaseHandoff_ || fullFollows_ ? ImageDecodeContract::maximumFullBaseHandoffBytes
                                             : ImageDecodeContract::maximumDecodedBaseCacheBytes;
        // A scaled PNG or tiled HEIF read needs no raster. While the previous photo is
        // still shown, keeping a very large one would raise the peak too far.
        const quint64 streamedBaseBytes = fullBaseHandoff_
                                              ? ImageDecodeContract::maximumFullBaseHandoffBytes
                                              : ImageDecodeContract::maximumDecodedBaseCacheBytes;
        const QFileInfo fileInfo(filePath_);
        if (!fileInfo.exists() || !fileInfo.isFile()) {
            error_ = QCoreApplication::translate("AsyncImageProvider", "File not found: %1")
                         .arg(filePath_);
            return;
        }
        // Cached pixels are keyed by the file as it was before anything read it.
        const StillSourceStamp source(fileInfo);

        QImage image = std::move(preparedNeighbor);
        // A cold start may already be decoding this photo while the interface is built (N7):
        // wait for it and use what it made instead of decoding the file again.
        if (image.isNull() && earlyDecode_ && !rawFastDevelopment_ && !rawInteractiveDevelopment_) {
            const auto early = earlyDecode_->result(cancelled_.get());
            // Only the file this request found.
#if defined(Q_OS_UNIX)
            const bool sameFile = early && source.identity == early->identity;
#else
            const bool sameFile = false;
#endif
            // Within the user's current image limit, as a decode of this request would be.
            if (sameFile && ImageDecodeContract::allows(early->full.size(),
                                                        resourcePolicy_.maximumImagePixels())) {
                if (fullDetail_) {
                    image = early->full;
                    decodedImageCache_->store(source, QSize(), maximumMegapixels, true, false,
                                              image, cancelled_.get());
                } else {
                    QSize wanted = early->full.size();
                    const QSize bounded = boundedPreviewSize(requestedSize_, maximumPixels);
                    if (bounded.isValid() &&
                        (wanted.width() > bounded.width() || wanted.height() > bounded.height())) {
                        wanted.scale(bounded, Qt::KeepAspectRatio);
                    }
                    image = wanted == early->full.size()
                                ? early->full
                                : ImageDecodeContract::smoothScaled(early->full, wanted);
                }
                if (!image.isNull()) {
                    earlyDecode_->countAdoption();
                    if (traceDecodePhases()) {
                        qInfo().noquote() << "[Licasa] Early decode adopted:" << image.size();
                    }
                }
            }
        }
        if (image.isNull() && !fullDetail_) {
            image = nearbyPreviewCache_->lookup(filePath_);
        }
        if (image.isNull() && !parallelPreview_) {
            image = decodedImageCache_->lookup(source, requestedSize_, maximumMegapixels,
                                               fullDetail_, rawFastDevelopment_);
        }
#ifdef LICASA_HAVE_FAST_TIFF_PREVIEW
        if (image.isNull() && !fullDetail_ && !isCancelled()) {
            const QString suffix = fileInfo.suffix().toLower();
            if (isTiffSuffix(suffix)) {
                image = readFastTiffPreview(filePath_, requestedSize_, maximumPixels,
                                            8 * 1024 * 1024, cancelled_.get());
            }
        }
#endif
        const bool decodedCacheHit = !image.isNull();
        if (decodedCacheHit) {
            if (traceDecodeCache()) {
                qInfo().noquote()
                    << QStringLiteral("[Licasa] Decoded base cache hit: %1 MiB (%2x%3, %4)")
                           .arg(double(image.sizeInBytes()) / (1024.0 * 1024.0), 0, 'f', 1)
                           .arg(image.width())
                           .arg(image.height())
                           .arg(fullDetail_ ? QStringLiteral("full") : QStringLiteral("preview"));
            }
        } else {
            // Do not retain a stale large base raster while LibRaw or another
            // decoder allocates the next one. The active scene-graph texture is
            // independent of this CPU-side edit cache.
            if (!parallelPreview_ &&
                (fullDetail_ || !decodedImageCache_->preserveFullFor(source, maximumMegapixels))) {
                decodedImageCache_->clear();
            }
            const QString suffix = fileInfo.suffix().toLower();
            QBuffer svgInput;
#ifdef LICASA_HAVE_FAST_SVGZ_INPUT
            // Qt's SVGZ handler already loads a byte array without a filename
            // base URL. Keep that same renderer/input semantics, but avoid its
            // compressed readAll and growing zlib inflation buffer on large files.
            if (suffix == QStringLiteral("svgz") && fileInfo.size() >= 16 * 1024 * 1024 &&
                QImageReader::supportedImageFormats().contains(QByteArrayLiteral("svg"))) {
                const QByteArray document =
                    readFastSvgzInput(filePath_, 512ULL * 1024 * 1024, cancelled_.get());
                if (!document.isEmpty()) {
                    svgInput.setData(document);
                    svgInput.open(QIODevice::ReadOnly);
                }
            }
#endif
            // What the fast path above inflated, it has measured.
            if (!svgInput.isOpen() && !inflatesWithinLimit(filePath_)) {
                error_ = QCoreApplication::translate("ImageProcessing",
                                                     "The image could not be decoded.");
                return;
            }
            QImageReader reader(filePath_);
            if (svgInput.isOpen()) {
                reader.setDevice(&svgInput);
                reader.setFormat(QByteArrayLiteral("svg"));
            }
            ImageDecodeContract::configure(reader, maximumPixels, cancelled_.get(), fullDetail_,
                                           rawFastDevelopment_, rawInteractiveDevelopment_);
            const bool retainDecodedFullBase =
                !fullDetail_ && !parallelPreview_ && !rawFastDevelopment_ &&
                (suffix == QStringLiteral("heic") || suffix == QStringLiteral("heif") ||
                 suffix == QStringLiteral("hif") || suffix == QStringLiteral("heics") ||
                 suffix == QStringLiteral("heifs") || suffix == QStringLiteral("jxl") ||
                 suffix == QStringLiteral("avif") || suffix == QStringLiteral("avifs"));
            if (retainDecodedFullBase && reader.device()) {
                reader.device()->setProperty(ImageDecodeContract::retainFullBaseProperty, true);
                reader.device()->setProperty(ImageDecodeContract::fullBaseByteLimitProperty,
                                             QVariant::fromValue(maximumFullBaseBytes));
                if (fullFollows_) {
                    reader.device()->setProperty(ImageDecodeContract::tiledBaseByteLimitProperty,
                                                 QVariant::fromValue(streamedBaseBytes));
                }
            }
            if (speculativeFull_ && !serializedFallback_ && parallelPair_ && reader.device()) {
                reader.device()->setProperty(ImageDecodeContract::previewPresentedProperty,
                                             QVariant::fromValue(reinterpret_cast<quintptr>(
                                                 &parallelPair_->previewPresented)));
            }
            if (reader.device() && reader.device()
                                       ->property(ImageDecodeContract::previewPresentedProperty)
                                       .isValid()) {
                notifyAsyncDecodeTest("reader-preview-property-present");
            }
            reader.setAutoTransform(true);

            if (!reader.canRead()) {
                if (!isCancelled()) {
                    error_ = ImageProcessing::readerErrorOrFallback(reader);
                }
                return;
            }

            if (speculativeFull_ && !serializedFallback_) {
                // Two readers may allocate concurrently. Reserve room for two
                // conservative full-raster estimates under the one image budget.
                // Unknown dimensions and near-limit images use the serial path.
                const QSize dimensions = ImageDecodeContract::rasterSize(reader);
                const QSize sensor =
                    reader.device()->property(ImageDecodeContract::sensorSizeProperty).toSize();
                const auto fitsPair = [maximumPixels](const QSize& size) {
                    return ImageDecodeContract::allows(size, maximumPixels / 2);
                };
                if (!fitsPair(dimensions) || (sensor.isValid() && !fitsPair(sensor))) {
                    error_ = QCoreApplication::translate(
                        "AsyncImageProvider", "Parallel decoding exceeds the image memory budget.");
                    return;
                }
            }

            if (!configurePreview(reader, maximumMegapixels, maximumPixels) || isCancelled()) {
                return;
            }

            // Some readers decode every pixel for a scaled preview as well. Decode
            // those once, scale the preview here and keep the raster for the full
            // request which follows. A small navigation preview runs with its own
            // pixel limit, so the raster is stored under the limit of that request.
            const int fullBaseMegapixels = resourcePolicy_.maximumImageMegapixels();
            bool rasterKept = false;
            // A PNG keeps a raster of up to 512 MiB after Next as well: a 100 MP one is shown in
            // full about 750 ms sooner for a peak of about 1 GiB instead of 0.65 (owner's N15).
            const auto fitsFullBase = [&](const QSize& size) {
                return ImageDecodeContract::allows(size, resourcePolicy_.maximumImagePixels()) &&
                       ImageDecodeContract::allows(size, maximumFullBaseBytes / 4);
            };
            const bool keepsRaster =
                fullFollows_ && !fullDetail_ && !parallelPreview_ && !rawFastDevelopment_ &&
                !rawInteractiveDevelopment_ && reader.scaledSize().isValid() &&
                reader.transformation() == QImageIOHandler::TransformationNone &&
                fitsFullBase(ImageDecodeContract::rasterSize(reader));

            // The streaming filter needs no raster, but Qt's read and scale are two to three
            // times faster: when full detail takes the raster, read the file once.
            if (!keepsRaster && !fullDetail_ && !parallelPreview_ && !rawFastDevelopment_ &&
                !rawInteractiveDevelopment_ &&
                (suffix == QStringLiteral("ppm") || suffix == QStringLiteral("pnm")) &&
                reader.format() == QByteArrayLiteral("ppm") && reader.scaledSize().isValid() &&
                reader.transformation() == QImageIOHandler::TransformationNone) {
                image = readFastPnmPreview(filePath_, reader.scaledSize(), maximumPixels,
                                           8 * 1024 * 1024, cancelled_.get());
                if (isCancelled()) {
                    return;
                }
            }

#ifdef LICASA_HAVE_FAST_WEBP_PREVIEW
            const bool onePassWebpBase = suffix == QStringLiteral("webp") &&
                                         ImageDecodeContract::boundedRasterFullBase(
                                             reader.size(), maximumPixels, 400ULL * 1024 * 1024) &&
                                         fastWebpBaseEligible(filePath_);
            // After Next a lossy preview alone is up to 33 ms quicker, but full detail then
            // decodes again: keeping the raster halves it and lowers the peak (owner's N19).
            const bool keepsWebpRaster = keepsRaster && suffix == QStringLiteral("webp");
            if (!fullDetail_ && (!parallelPreview_ || onePassWebpBase) && !rawFastDevelopment_ &&
                !rawInteractiveDevelopment_ && suffix == QStringLiteral("webp") &&
                reader.scaledSize().isValid() &&
                reader.transformation() == QImageIOHandler::TransformationNone) {
                QImage fullBase;
                image = readFastWebpPreview(
                    filePath_, reader.scaledSize(),
                    keepsWebpRaster ? resourcePolicy_.maximumImagePixels() : maximumPixels,
                    kMaximumFastPreviewBytes, cancelled_.get(),
                    onePassWebpBase || keepsWebpRaster ? &fullBase : nullptr, 400 * 1024 * 1024);
                if (!image.isNull() && !fullBase.isNull() && !isCancelled()) {
                    // A large, complex WebP spends nearly as long on its
                    // scaled preview as on full decode. Keep that one full
                    // raster through the immediate full-detail promotion.
                    // This is limited to an admitted 400 MiB source. QML
                    // serializes this range so the full request consumes it.
                    rasterKept = decodedImageCache_->store(
                        source, QSize(), keepsWebpRaster ? fullBaseMegapixels : maximumMegapixels,
                        true, false, fullBase, cancelled_.get());
                }
            }
            if (fullDetail_ && suffix == QStringLiteral("webp") &&
                reader.transformation() == QImageIOHandler::TransformationNone) {
                image = readFastWebpFull(filePath_, maximumPixels, cancelled_.get());
            }
#endif
            // A cancelled fast path returns no image. Qt's readers cannot be
            // interrupted, and the next request waits for this worker.
            if (isCancelled()) {
                return;
            }
            // A preview which needed no scaling is the full raster itself. Some
            // readers no longer report the size once they have read the image.
            const QSize native = ImageDecodeContract::rasterSize(reader);
            const bool keepsNativeRaster =
                fullFollows_ && !fullDetail_ && !parallelPreview_ && !rawFastDevelopment_ &&
                !rawInteractiveDevelopment_ && !reader.scaledSize().isValid() &&
                !isRawSuffix(suffix) && fitsFullBase(native) &&
                (isJpegSuffix(suffix) || suffix == QStringLiteral("png") ||
                 suffix == QStringLiteral("webp") ||
                 !reader.supportsOption(QImageIOHandler::ScaledSize)) &&
                (!reader.supportsAnimation() || reader.imageCount() == 1);
            const bool keepsReaderRaster =
                keepsRaster && suffix != QStringLiteral("webp") &&
                previewDecodesEveryPixel(reader, suffix) &&
                (!reader.supportsAnimation() || reader.imageCount() == 1);

            const bool qtReusePngBase =
                !fullDetail_ && !parallelPreview_ && !rawFastDevelopment_ &&
                !rawInteractiveDevelopment_ && suffix == QStringLiteral("png") &&
                reader.scaledSize().isValid() &&
                reader.transformation() == QImageIOHandler::TransformationNone &&
                (!reader.supportsAnimation() || reader.imageCount() == 1) &&
                ImageDecodeContract::reusablePngFullBase(reader.size(), reader.imageFormat(),
                                                         maximumPixels);
            // SVG's scaled read still parses/decompresses embedded images in
            // full. Render one admitted base, then hand it to full promotion
            // instead of repeating that work in a second SVG reader.
            const bool qtReuseSvgBase =
                !fullDetail_ && !parallelPreview_ && !rawFastDevelopment_ &&
                !rawInteractiveDevelopment_ &&
                (suffix == QStringLiteral("svg") || suffix == QStringLiteral("svgz")) &&
                reader.scaledSize().isValid() &&
                ImageDecodeContract::boundedRasterFullBase(reader.size(), maximumPixels,
                                                           maximumFullBaseBytes);
            const bool qtReuseXpmBase =
                !fullDetail_ && !parallelPreview_ && suffix == QStringLiteral("xpm") &&
                reader.scaledSize().isValid() &&
                ImageDecodeContract::boundedRasterFullBase(reader.size(), maximumPixels,
                                                           maximumFullBaseBytes);
            if (image.isNull() && suffix == QStringLiteral("xpm")) {
                QImage base =
                    readFastXpm(filePath_, maximumPixels,
                                ImageDecodeContract::maximumFullBaseHandoffBytes, cancelled_.get());
                if (!base.isNull() && base.size() == reader.size() && !isCancelled()) {
                    image = reader.scaledSize().isValid()
                                ? parallelSmoothScale(base, reader.scaledSize())
                                : base;
                    if (qtReuseXpmBase && !image.isNull()) {
                        decodedImageCache_->store(source, QSize(), maximumMegapixels, true, false,
                                                  base, cancelled_.get());
                    }
                }
            }
            bool fastPngBase = false;
#ifdef LICASA_HAVE_FAST_PNG_PREVIEW
            fastPngBase = !fullDetail_ && !parallelPreview_ && !rawFastDevelopment_ &&
                          !rawInteractiveDevelopment_ && suffix == QStringLiteral("png") &&
                          reader.scaledSize().isValid() &&
                          reader.transformation() == QImageIOHandler::TransformationNone &&
                          ImageDecodeContract::boundedRasterFullBase(reader.size(), maximumPixels,
                                                                     streamedBaseBytes) &&
                          fastPngBaseEligible(filePath_, maximumPixels, streamedBaseBytes);
#endif

#ifdef LICASA_EARLY_PROGRESSIVE_JPEG
            const QString extension = fileInfo.suffix().toLower();
            if (!fullDetail_ && !rawFastDevelopment_ && !rawInteractiveDevelopment_ &&
                isJpegSuffix(extension) && reader.scaledSize().isValid() &&
                reader.transformation() == QImageIOHandler::TransformationNone) {
                // A navigation preview bounds its output with a small limit of its
                // own. The photo itself is admitted by the owner's.
                image = readEarlyProgressiveJpegPreview(filePath_, reader.scaledSize(),
                                                        resourcePolicy_.maximumImagePixels(),
                                                        cancelled_.get());
            }
#endif
#ifdef LICASA_HAVE_FAST_PNG_DECODE
            // The whole-file reader is quicker and gives a smoothly scaled preview.
            fastPngBase = fastPngBase && !keepsReaderRaster;
#endif
            if (image.isNull() && fastPngBase) {
#ifdef LICASA_HAVE_FAST_PNG_PREVIEW
                FastPngPreview decoded =
                    readFastPngPreview(filePath_, reader.scaledSize(), maximumPixels,
                                       8 * 1024 * 1024, cancelled_.get(), streamedBaseBytes);
                if (!decoded.preview.isNull() && !decoded.fullBase.isNull() && !isCancelled()) {
                    image = std::move(decoded.preview);
                    const bool stored =
                        decodedImageCache_->store(source, QSize(), maximumMegapixels, true, false,
                                                  decoded.fullBase, cancelled_.get());
                    if (traceDecodeCache() && stored) {
                        qInfo().noquote()
                            << QStringLiteral("[Licasa] Decoded full PNG base retained from "
                                              "fast preview: %1 MiB (%2x%3)")
                                   .arg(double(decoded.fullBase.sizeInBytes()) / (1024.0 * 1024.0),
                                        0, 'f', 1)
                                   .arg(decoded.fullBase.width())
                                   .arg(decoded.fullBase.height());
                    }
                }
#endif
            }
            if (image.isNull() && (qtReusePngBase || fastPngBase || qtReuseSvgBase ||
                                   qtReuseXpmBase || keepsReaderRaster)) {
                const QSize previewSize = reader.scaledSize();
                const QSize sourceSize = ImageDecodeContract::rasterSize(reader);
                reader.setScaledSize(QSize());
                QImage fullBase = keepsReaderRaster ? readPng(reader, suffix) : QImage();
                if (fullBase.isNull() && !isCancelled()) {
                    fullBase = ImageDecodeContract::readRaster(reader);
                }
                if (!fullBase.isNull() && !isCancelled()) {
                    // Tag what the full stage would tag, so both publish one raster.
                    if (!fullBase.colorSpace().isValid() &&
                        (!keepsReaderRaster || suffix == QStringLiteral("png"))) {
                        fullBase.setColorSpace(QColorSpace::SRgb);
                    }
                    image = (qtReuseSvgBase || qtReuseXpmBase)
                                ? parallelSmoothScale(fullBase, previewSize)
                                : ImageDecodeContract::smoothScaled(fullBase, previewSize);
                    if (!image.isNull() && !isCancelled() && fullBase.size() == sourceSize &&
                        fullBase.sizeInBytes() > 0 &&
                        quint64(fullBase.sizeInBytes()) <= maximumFullBaseBytes) {
                        const bool stored = decodedImageCache_->store(
                            source, QSize(),
                            keepsReaderRaster ? fullBaseMegapixels : maximumMegapixels, true, false,
                            fullBase, cancelled_.get());
                        rasterKept = stored;
                        if (traceDecodeCache() && stored) {
                            qInfo().noquote()
                                << QStringLiteral("[Licasa] Decoded full raster base retained from "
                                                  "preview: %1 MiB (%2x%3)")
                                       .arg(double(fullBase.sizeInBytes()) / (1024.0 * 1024.0), 0,
                                            'f', 1)
                                       .arg(fullBase.width())
                                       .arg(fullBase.height());
                        }
                    }
                }
            } else if (image.isNull()) {
                const QSize previewSize = reader.scaledSize();
                if (fullDetail_ || keepsNativeRaster) {
                    image = readPng(reader, suffix);
                } else if (!parallelPreview_ && previewSize.isValid() &&
                           ImageDecodeContract::allows(native, kMaximumPassingPngBytes / 4)) {
                    // Scale it here and let go: nothing is kept for this photo.
                    const QImage decoded = readPng(reader, suffix);
                    if (!decoded.isNull()) {
                        image = decoded.scaled(previewSize, Qt::IgnoreAspectRatio,
                                               Qt::SmoothTransformation);
                    }
                }
                if (image.isNull() && !isCancelled()) {
                    image = ImageDecodeContract::readRaster(reader);
                }
            }
            if (isCancelled()) {
                return;
            }
            if (image.isNull()) {
                error_ = ImageProcessing::readerErrorOrFallback(reader);
                return;
            }
            // Unprofiled PNG pixels are treated as sRGB by the display path.
            // Tag before cache publication, while the raster is still owned
            // here, so a later full/edit request does not detach a huge copy.
            if (suffix == QStringLiteral("png") && !image.colorSpace().isValid()) {
                image.setColorSpace(QColorSpace::SRgb);
            }
            if (!ImageDecodeContract::allows(image.size(), maximumPixels)) {
                image = {};
                error_ = ImageProcessing::imageLimitError(maximumMegapixels);
                return;
            }
            if (retainDecodedFullBase && reader.device()) {
                const QImage fullBase = reader.device()
                                            ->property(ImageDecodeContract::decodedFullBaseProperty)
                                            .value<QImage>();
                if (!fullBase.isNull() && fullBase.sizeInBytes() > 0 &&
                    quint64(fullBase.sizeInBytes()) <= maximumFullBaseBytes &&
                    ImageDecodeContract::allows(fullBase.size(), maximumPixels) &&
                    fullBase.size() == reader.size()) {
                    const bool stored =
                        decodedImageCache_->store(source, QSize(), maximumMegapixels, true, false,
                                                  fullBase, cancelled_.get());
                    if (traceDecodeCache() && stored) {
                        qInfo().noquote()
                            << QStringLiteral("[Licasa] Decoded full base retained from preview: "
                                              "%1 MiB (%2x%3)")
                                   .arg(double(fullBase.sizeInBytes()) / (1024.0 * 1024.0), 0, 'f',
                                        1)
                                   .arg(fullBase.width())
                                   .arg(fullBase.height());
                    }
                }
            }
            // Cache by retained bytes, not megapixels. Camera RAWs commonly
            // exceed 16 MP while their decoded RGB8 base raster is still a
            // modest 50-100 MiB. Keeping that immutable base means a slider
            // request after full-detail promotion does not reopen, unpack and
            // demosaic the RAW again. QImage is implicitly shared, so the cache
            // does not duplicate the raster until the edit path detaches it.
            if (keepsNativeRaster && !rasterKept &&
                (image.size() == native || image.size() == native.transposed()) &&
                quint64(image.sizeInBytes()) <= maximumFullBaseBytes) {
                rasterKept = decodedImageCache_->store(source, QSize(), fullBaseMegapixels, true,
                                                       false, image, cancelled_.get());
            }
            if (!parallelPreview_ && !rasterKept && image.sizeInBytes() > 0 &&
                image.sizeInBytes() <= kMaximumDecodedBaseCacheBytes) {
                const bool stored = decodedImageCache_->store(
                    source, requestedSize_, maximumMegapixels, fullDetail_, rawFastDevelopment_,
                    image, cancelled_.get());
                if (traceDecodeCache() && stored) {
                    qInfo().noquote()
                        << QStringLiteral("[Licasa] Decoded base cached: %1 MiB (%2x%3, %4)")
                               .arg(double(image.sizeInBytes()) / (1024.0 * 1024.0), 0, 'f', 1)
                               .arg(image.width())
                               .arg(image.height())
                               .arg(fullDetail_ ? QStringLiteral("full")
                                                : QStringLiteral("preview"));
                }
            } else if (!rasterKept && traceDecodeCache()) {
                qInfo().noquote() << QStringLiteral(
                                         "[Licasa] Decoded base not cached: %1 MiB exceeds %2 MiB")
                                         .arg(double(image.sizeInBytes()) / (1024.0 * 1024.0), 0,
                                              'f', 1)
                                         .arg(kMaximumDecodedBaseCacheBytes / (1024 * 1024));
            }
        }

        if (editWarmupRequested_ && !editParameters_.hasColorAdjustments() &&
            editParameters_.sharpen <= 0.0 && !isCancelled()) {
            ImageEditExecution warmupExecution;
            warmGpuImageEdits(warmupExecution);
        }

        ImageEditExecution editExecution;
        if (!applyImageEdits(image, editParameters_, cancelled_.get(), &editExecution)) {
            image = {};
            if (!isCancelled()) {
                error_ = QCoreApplication::translate("AsyncImageProvider",
                                                     "The image could not be processed safely.");
            }
            return;
        }
        if (editParameters_.hasColorAdjustments() || editParameters_.sharpen > 0.0) {
            reportEditBackendChange(editExecution.detail);
        }
        if (isCancelled()) {
            image = {};
            return;
        }

        // Keep the edit math identical to the save pipeline, then perform the
        // display-only color conversion as the final preview step.
        if (colorManagedRendering_) {
            convertToDisplayColorSpace(image);
        }

        image_ = std::move(image);
        prewarmAfterRawDecode_ = rawInteractiveDevelopment_ && !decodedCacheHit && !image_.isNull();
    }

    QImage readPng(const QImageReader& reader, const QString& suffix) const
    {
#ifdef LICASA_HAVE_FAST_PNG_DECODE
        if (suffix == QStringLiteral("png") &&
            reader.transformation() == QImageIOHandler::TransformationNone) {
            return readFastPng(filePath_, resourcePolicy_.maximumImagePixels(), cancelled_.get());
        }
#else
        Q_UNUSED(reader);
        Q_UNUSED(suffix);
#endif
        return {};
    }

    // True when a scaled read costs a full decode, so keeping the raster is free.
    static bool previewDecodesEveryPixel(const QImageReader& reader, const QString& suffix)
    {
        const QSize size = reader.size();
        const QSize scaled = reader.scaledSize();
        if (isJpegSuffix(suffix)) {
            // Qt asks libjpeg for a reduced decode only from half size down.
            return scaled.width() > 0 && scaled.height() > 0 &&
                   std::min(size.width() / scaled.width(), size.height() / scaled.height()) < 2;
        }
        return suffix == QStringLiteral("png") ||
               !reader.supportsOption(QImageIOHandler::ScaledSize);
    }

    bool configurePreview(QImageReader& reader, int maximumMegapixels, quint64 maximumPixels)
    {
        QSize expectedDecodeSize = ImageDecodeContract::rasterSize(reader);
        const QSize previewSize = boundedPreviewSize(requestedSize_, maximumPixels);
        const bool sourceWithinBudget =
            ImageDecodeContract::allows(expectedDecodeSize, maximumPixels);
        if (!sourceWithinBudget &&
            (!previewSize.isValid() || !reader.supportsOption(QImageIOHandler::ScaledSize))) {
            // QImageReader can emulate setScaledSize by reading a full raster
            // and scaling afterwards. A small requested output alone is not
            // evidence that an oversized/unknown input is safe to decode.
            error_ = QStringLiteral("This decoder cannot create a bounded preview without "
                                    "decoding the full image. ") +
                     ImageProcessing::imageLimitError(maximumMegapixels);
            return false;
        }
        if (previewSize.isValid()) {
            const QSize sourceSize = expectedDecodeSize;
            if (!sourceSize.isValid()) {
                reader.setScaledSize(previewSize);
                expectedDecodeSize = previewSize;
            } else if (previewSize.width() < sourceSize.width() ||
                       previewSize.height() < sourceSize.height()) {
                QSize scaledSize = sourceSize;
                scaledSize.scale(previewSize, Qt::KeepAspectRatio);
                if (scaledSize.isValid() && scaledSize.width() > 0 && scaledSize.height() > 0) {
                    reader.setScaledSize(scaledSize);
                    expectedDecodeSize = scaledSize;
                }
            }
        }

        if (expectedDecodeSize.isValid() &&
            !ImageDecodeContract::allows(expectedDecodeSize, maximumPixels)) {
            error_ = ImageProcessing::imageLimitError(maximumMegapixels);
            return false;
        }

        return true;
    }

    bool isCancelled() const noexcept { return cancelled_->load(std::memory_order_relaxed); }

    QString filePath_;
    QSize requestedSize_;
    ImageEditParameters editParameters_;
    bool colorManagedRendering_ = true;
    bool fullDetail_ = false;
    bool rawFastDevelopment_ = false;
    bool rawInteractiveDevelopment_ = false;
    bool editWarmupRequested_ = false;
    bool parallelPreview_ = false;
    bool speculativeFull_ = false;
    bool serializedFallback_ = false;
    std::shared_ptr<ParallelDecodePair> parallelPair_;
    // A paired preview that ran beside its full reader without the gate (traced).
    bool bypassedGate_ = false;
    bool prewarmAfterRawDecode_ = false;
    ImageResourcePolicy& resourcePolicy_;
    std::shared_ptr<DecodedImageCache> decodedImageCache_;
    std::shared_ptr<NearbyPreviewCache> nearbyPreviewCache_;
    QImage image_;
    QString error_;
    std::shared_ptr<std::atomic_bool> cancelled_;
    bool priorityNavigationPreview_ = false;
    bool fullBaseHandoff_ = false;
    bool fullFollows_ = false;
    // The cold start's decode of this file, if any (N7).
    std::shared_ptr<EarlyDecode> earlyDecode_;
    Clock::time_point queuedAt_;
};

} // namespace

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
    QString payload = id;
    if (payload.startsWith('/')) {
        payload.remove(0, 1);
    }

    QString queryString;
    const int queryPosition = payload.indexOf('?');
    if (queryPosition >= 0) {
        queryString = payload.mid(queryPosition + 1);
        payload = payload.left(queryPosition);
    }

    const int slashPosition = payload.indexOf('/');
    const QString encodedPath = slashPosition >= 0 ? payload.mid(slashPosition + 1) : payload;
    const QString filePath = QUrl::fromPercentEncoding(encodedPath.toUtf8());

    const QUrlQuery query(queryString);
    const bool colorManagedRendering = queryBooleanValue(query, QStringLiteral("cm"), true);
    const QString decodeStage = query.queryItemValue(QStringLiteral("licasa_stage"));
    const bool fullDetail = decodeStage == QStringLiteral("full") ||
                            decodeStage == QStringLiteral("raw-fast") ||
                            decodeStage == QStringLiteral("raw-interactive");
    const bool rawFastDevelopment = decodeStage == QStringLiteral("raw-fast");
    const bool rawInteractiveDevelopment = decodeStage == QStringLiteral("raw-interactive");
    const bool fullBaseHandoff =
        !fullDetail && queryBooleanValue(query, QStringLiteral("licasa_handoff"), false);
    const bool fullFollows =
        !fullDetail && queryBooleanValue(query, QStringLiteral("licasa_full_follows"), false);
    const QString parallelStage = query.queryItemValue(QStringLiteral("licasa_parallel"));
    const bool parallelPreview = parallelStage == QStringLiteral("preview") && !fullDetail;
    const bool speculativeFull = parallelStage == QStringLiteral("full") && fullDetail;
    const QString pairId = query.queryItemValue(QStringLiteral("licasa_pair"));
    std::shared_ptr<ParallelDecodePair> pair;
    QByteArray pairFingerprint;
    if (!pairId.isEmpty() && (parallelPreview || speculativeFull)) {
        QUrlQuery commonQuery(query);
        for (const auto* key :
             {"licasa_stage", "licasa_width", "licasa_height", "licasa_parallel", "licasa_pair"}) {
            commonQuery.removeAllQueryItems(QString::fromLatin1(key));
        }
        pairFingerprint = QCryptographicHash::hash(
            payload.toUtf8() + '\n' + commonQuery.query(QUrl::FullyEncoded).toUtf8(),
            QCryptographicHash::Sha256);
    }
    bool warmupOk = false;
    const int editWarmupRevision = query.queryItemValue(QStringLiteral("ew")).toInt(&warmupOk);
    const bool editWarmupRequested = warmupOk && editWarmupRevision > 0;
    auto cancelled = std::make_shared<std::atomic_bool>(false);
    bool navigationPriority = false;
    std::shared_ptr<EarlyDecode> earlyDecode;
    {
        QMutexLocker requestsLock(&requestsMutex_);
        if (earlyDecode_ && earlyDecode_->path() == filePath) {
            earlyDecode = earlyDecode_;
        }
        // Pair ownership and cancellation admission share the resource-scope
        // boundary. Release cannot clear a new pair but miss its request flag.
        if (!pairFingerprint.isEmpty()) {
            pair = pendingPairs_->claim(pairId, pairFingerprint,
                                        parallelPreview ? ParallelDecodePairRegistry::Role::Preview
                                                        : ParallelDecodePairRegistry::Role::Full,
                                        filePath);
        }
        activeRequests_.erase(
            std::remove_if(activeRequests_.begin(), activeRequests_.end(),
                           [](const auto& request) { return request.cancelled.expired(); }),
            activeRequests_.end());
        activeRequests_.push_back({filePath, cancelled});
        const bool selectedImage = nextNavigationPath_.isEmpty() || filePath == nextNavigationPath_;
        if (!fullDetail && nextNavigationPreview_ && selectedImage) {
            navigationPriority = true;
            nextNavigationPreview_ = false;
        } else if (fullDetail && !(speculativeFull && pair) && selectedImage) {
            // A direct full request is the selected image. Do not save the
            // one-shot preview slot for an unrelated later edit request.
            nextNavigationPreview_ = false;
        }
    }
    auto* response = new AsyncDecodeResponse(
        filePath, requestedSize, editParametersFromQuery(query), colorManagedRendering, fullDetail,
        rawFastDevelopment, rawInteractiveDevelopment, editWarmupRequested,
        parallelPreview && bool(pair), speculativeFull && bool(pair), pair, resourcePolicy_,
        decodedImageCache_, nearbyPreviewCache_, std::move(cancelled), navigationPriority,
        fullBaseHandoff, fullFollows, earlyDecode);
    if (speculativeFull && pair) {
        speculativeFullPool_.start(response);
    } else if (navigationPriority) {
        navigationPreviewPool_.start(response);
    } else if (parallelPreview && pair) {
        parallelPreviewPool_.start(response);
    } else {
        pool_.start(response);
    }
    return response;
}

} // namespace Licasa
