#pragma once

// Shared by the still_decode*.cpp files only.

#include "imaging/still_decode.h"

#include <QImage>
#include <QSize>
#include <QString>

class QFileInfo;
class QImageReader;

namespace Licasa {

struct StillSourceStamp;

// Cache decisions are logged when LICASA_TRACE_DECODE_CACHE is set.
bool traceDecodeCache();

// One decode of one request: the stages between its cached pixels and the image it shows.
// still_decode.cpp runs them, still_decode_file.cpp reads the file and keeps what later requests
// can reuse, and still_decode_routes.cpp holds the ways of reading it.
class StillDecode {
  public:
    StillDecode(const StillDecodeContext& context, int maximumMegapixels, const QFileInfo& file,
                const StillSourceStamp& source);

    StillDecodeResult run(QImage image);

  private:
    // Which route serves a preview, settled before any of them runs.
    struct RasterPlan {
        QSize native;
        bool keepsNative = false; // The unscaled preview is the raster full detail needs.
        bool keepsReader = false; // Qt decodes every pixel for the preview anyway.
        bool reusesPng = false;
        bool reusesSvg = false;
        bool reusesXpm = false;
        bool streamsPng = false;

        bool reusesRaster() const
        {
            return reusesPng || streamsPng || reusesSvg || reusesXpm || keepsReader;
        }
    };

    // A cold start may already be decoding this photo while the interface is built (N7):
    // wait for it and use what it made instead of decoding the file again.
    QImage adoptEarlyDecode();

    // Pixels which need no Qt reader: a prepared neighbour, the provider's decoded raster or the
    // bounded TIFF reader's preview.
    QImage readyPixels() const;

    // Reads the file and keeps what later requests can reuse. Null when the read failed, with
    // the reason in error_, or was cancelled.
    QImage readFile();

    // Sets Qt's reader up for this request. False when it cannot serve it: the file does not
    // open, changed, or cannot be decoded within the limit.
    bool prepareReader(QImageReader& reader, const QString& suffix);

    // Bounds the reader's output to the requested preview and the image limit.
    bool configurePreview(QImageReader& reader);

    // A PNG keeps a raster of up to 512 MiB after Next as well: a 100 MP one is shown in
    // full about 750 ms sooner for a peak of about 1 GiB instead of 0.65 (owner's N15).
    bool fitsFullBase(const QSize& size) const;

    RasterPlan planRaster(const QImageReader& reader, const QString& suffix,
                          bool keepsRaster) const;

    // The readers which replace Qt's for one format's preview, and WebP's full one. Null when
    // none applies, when it declines the file or when the request is cancelled.
    QImage readReplacement(const QImageReader& reader, const QString& suffix, bool keepsRaster,
                           const RasterPlan& plan);

#ifdef LICASA_HAVE_FAST_PNG_PREVIEW
    // A preview filtered while the file is read, which also hands the full raster to the cache.
    QImage readStreamedPng(const QImageReader& reader);
#endif

    // Reads the full raster once, scales the preview from it and keeps the raster for the full
    // request which follows.
    QImage readReusableRaster(QImageReader& reader, const QString& suffix, const RasterPlan& plan);

    // Reads the whole file. An ordinary PNG which is not kept is scaled here and released.
    QImage readWhole(QImageReader& reader, const QString& suffix, const RasterPlan& plan) const;

    // Our PNG reader, where it can replace Qt's. Null otherwise.
    QImage readPng(const QImageReader& reader, const QString& suffix) const;

    // Keeps what later requests can reuse: a decoder's own full base, the native raster of an
    // unscaled preview, or the result itself.
    void publishRasters(const QImageReader& reader, const RasterPlan& plan, const QImage& image);

    // Applies the request's edits, then converts for display. False when the edits fail or the
    // request is cancelled meanwhile.
    bool editForDisplay(QImage& image);

    bool isCancelled() const noexcept { return cancelled_->load(std::memory_order_relaxed); }

    const DecodeRequest& request_;
    ImageResourcePolicy& resourcePolicy_;
    DecodedImageCache& decodedImages_;
    NearbyPreviewCache& nearbyPreviews_;
    EarlyDecode* earlyDecode_;
    std::atomic_bool* cancelled_;
    ParallelDecodePair* overlappedPair_;
    const QFileInfo& file_;
    const StillSourceStamp& source_;
    const int maximumMegapixels_;
    const quint64 maximumPixels_;
    const quint64 maximumFullBaseBytes_;
    // A scaled PNG or tiled HEIF read needs no raster. While the previous photo is
    // still shown, keeping a very large one would raise the peak too far.
    const quint64 streamedBaseBytes_;
    // The image limit a full request will run under, which a kept raster is stored with.
    int fullBaseMegapixels_ = 0;
    bool retainsDecodedFullBase_ = false;
    bool rasterKept_ = false;
    QString error_;
};

} // namespace Licasa
