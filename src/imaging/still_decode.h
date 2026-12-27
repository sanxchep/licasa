#pragma once

#include "imaging/decode_request.h"

#include <QImage>
#include <QString>

#include <atomic>

namespace Licasa {

struct DecodedImageCache;
class EarlyDecode;
class ImageResourcePolicy;
struct NearbyPreviewCache;
struct ParallelDecodePair;

// Phase timings and early decode adoption are logged when LICASA_TRACE_DECODE_PHASES is set.
bool traceDecodePhases();

// What one decode of a request reads from, publishes into and stops for.
struct StillDecodeContext {
    const DecodeRequest& request;
    ImageResourcePolicy& resourcePolicy;
    DecodedImageCache& decodedImages;
    NearbyPreviewCache& nearbyPreviews;
    EarlyDecode* earlyDecode; // The cold start's decode of this file, if any (N7).
    std::atomic_bool* cancelled;
    // Set for a speculative full decode that overlaps its paired preview: the two readers share
    // the image budget, and this one may stop work which a presented preview makes redundant.
    ParallelDecodePair* overlappedPair;
};

struct StillDecodeResult {
    QImage image;  // Null when the decode failed or was cancelled.
    QString error; // Empty unless the decode failed.
    // The pixels came from a cache or the bounded TIFF reader, without Qt's reader.
    bool cacheHit = false;
};

// Reuses or reads one still under the given image limit, hands its raster to the requests that
// follow through the decoded cache, then edits it and converts it for display. `prepared`
// supplies pixels already in hand.
StillDecodeResult decodeStill(const StillDecodeContext& context, int maximumMegapixels,
                              QImage prepared = {});

// True when a preview of this file, bounded to `maximumPixels`, is cheap enough to decode
// without waiting for the processing gate.
bool admitsUngatedPreview(const QString& path, const QString& suffix, quint64 maximumPixels,
                          const std::atomic_bool* cancelled);

} // namespace Licasa
