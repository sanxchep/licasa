#pragma once

#include "imaging/decode_request.h"

#include <QImage>
#include <QQuickImageProvider>
#include <QRunnable>
#include <QString>

#include <atomic>
#include <chrono>
#include <memory>

namespace Licasa {

class EarlyDecode;
class ImageResourcePolicy;
struct DecodedImageCache;
struct NearbyPreviewCache;
struct ParallelDecodePair;

// What the provider settled for a request as it admitted it.
struct DecodeAdmission {
    std::shared_ptr<std::atomic_bool> cancelled;
    std::shared_ptr<ParallelDecodePair> pair; // Null unless this is one of a pair.
    std::shared_ptr<EarlyDecode> earlyDecode; // The cold start's decode of this file, if any (N7).
    // The selected photo's first preview, which may run without waiting for the gate.
    bool navigationPreview = false;
};

// One image response on a provider pool. It orders its decode against the processing gate and
// its paired request, and reports completion on its own thread.
class AsyncDecodeResponse final : public QQuickImageResponse, public QRunnable {
  public:
    AsyncDecodeResponse(DecodeRequest request, DecodeAdmission admission,
                        ImageResourcePolicy& resourcePolicy,
                        std::shared_ptr<DecodedImageCache> decodedImages,
                        std::shared_ptr<NearbyPreviewCache> nearbyPreviews);

    QQuickTextureFactory* textureFactory() const override;
    QString errorString() const override;
    void cancel() override;
    void run() override;

  private:
    using Clock = std::chrono::steady_clock;

    // Now, when phases are traced; otherwise a time which is never read.
    static Clock::time_point traceTime();

    bool tryPriorityPreview();
    void runPairedPreview(bool priorityPreviewReady);
    // True when a gate keeper was started for this full decode.
    bool runSpeculativeFull();
    void decode(int maximumMegapixels, QImage prepared = {});
    void addGateWait(Clock::time_point waitingAt);
    void tracePhases(Clock::time_point startedAt) const;
    bool isCancelled() const noexcept;

    const DecodeRequest request_;
    const std::shared_ptr<std::atomic_bool> cancelled_;
    const std::shared_ptr<ParallelDecodePair> parallelPair_;
    const std::shared_ptr<EarlyDecode> earlyDecode_;
    const bool priorityNavigationPreview_;
    ImageResourcePolicy& resourcePolicy_;
    const std::shared_ptr<DecodedImageCache> decodedImages_;
    const std::shared_ptr<NearbyPreviewCache> nearbyPreviews_;
    bool serializedFallback_ = false;
    // A paired preview that ran beside its full reader without the gate (traced).
    bool bypassedGate_ = false;
    bool prewarmAfterRawDecode_ = false;
    QImage image_;
    QString error_;
    Clock::time_point queuedAt_;
    Clock::duration gateWait_{};
};

} // namespace Licasa
