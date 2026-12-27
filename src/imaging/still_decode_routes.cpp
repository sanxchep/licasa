#include "imaging/still_decode_internal.h"

#include "imaging/decoded_image_cache.h"
#include "imaging/fast_pnm_preview.h"
#include "imaging/fast_xpm_decode.h"
#include "imaging/image_decode_contract.h"
#include "imaging/image_resource_policy.h"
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
#ifdef LICASA_EARLY_PROGRESSIVE_JPEG
#include "imaging/progressive_jpeg_preview.h"
#endif

#include <QColorSpace>
#include <QDebug>
#include <QImageReader>

#include <utility>

namespace Licasa {
namespace {
using namespace PreviewDecodeSupport;

// The raster of an ordinary photo, held only while its preview is made.
constexpr quint64 kMaximumPassingPngBytes = 64ULL * 1024 * 1024;
// A fullscreen preview of a 16:9 photo on a 4K screen, with the request's margin.
constexpr qsizetype kMaximumFastPreviewBytes = 48 * 1024 * 1024;

} // namespace

QImage StillDecode::readReplacement(const QImageReader& reader, const QString& suffix,
                                    bool keepsRaster, const RasterPlan& plan)
{
    QImage image;
    // The streaming filter needs no raster, but Qt's read and scale are two to three
    // times faster: when full detail takes the raster, read the file once.
    if (!keepsRaster && !request_.fullDetail && !request_.parallelPreview &&
        !request_.rawFastDevelopment && !request_.rawInteractiveDevelopment &&
        (suffix == QStringLiteral("ppm") || suffix == QStringLiteral("pnm")) &&
        reader.format() == QByteArrayLiteral("ppm") && reader.scaledSize().isValid() &&
        reader.transformation() == QImageIOHandler::TransformationNone) {
        image = readFastPnmPreview(request_.filePath, reader.scaledSize(), maximumPixels_,
                                   8 * 1024 * 1024, cancelled_);
        if (isCancelled()) {
            return {};
        }
    }

#ifdef LICASA_HAVE_FAST_WEBP_PREVIEW
    const bool onePassWebpBase = suffix == QStringLiteral("webp") &&
                                 ImageDecodeContract::boundedRasterFullBase(
                                     reader.size(), maximumPixels_, 400ULL * 1024 * 1024) &&
                                 fastWebpBaseEligible(request_.filePath);
    // After Next a lossy preview alone is up to 33 ms quicker, but full detail then
    // decodes again: keeping the raster halves it and lowers the peak (owner's N19).
    const bool keepsWebpRaster = keepsRaster && suffix == QStringLiteral("webp");
    if (!request_.fullDetail && (!request_.parallelPreview || onePassWebpBase) &&
        !request_.rawFastDevelopment && !request_.rawInteractiveDevelopment &&
        suffix == QStringLiteral("webp") && reader.scaledSize().isValid() &&
        reader.transformation() == QImageIOHandler::TransformationNone) {
        QImage fullBase;
        image = readFastWebpPreview(
            request_.filePath, reader.scaledSize(),
            keepsWebpRaster ? resourcePolicy_.maximumImagePixels() : maximumPixels_,
            kMaximumFastPreviewBytes, cancelled_,
            onePassWebpBase || keepsWebpRaster ? &fullBase : nullptr, 400 * 1024 * 1024);
        if (!image.isNull() && !fullBase.isNull() && !isCancelled()) {
            // A large, complex WebP spends nearly as long on its
            // scaled preview as on full decode. Keep that one full
            // raster through the immediate full-detail promotion.
            // This is limited to an admitted 400 MiB source. QML
            // serializes this range so the full request consumes it.
            rasterKept_ = decodedImages_.store(
                source_, QSize(), keepsWebpRaster ? fullBaseMegapixels_ : maximumMegapixels_, true,
                false, fullBase, cancelled_);
        }
    }
    if (request_.fullDetail && suffix == QStringLiteral("webp") &&
        reader.transformation() == QImageIOHandler::TransformationNone) {
        image = readFastWebpFull(request_.filePath, maximumPixels_, cancelled_);
    }
#endif
    if (isCancelled()) {
        return {};
    }
    if (image.isNull() && suffix == QStringLiteral("xpm")) {
        QImage base = readFastXpm(request_.filePath, maximumPixels_,
                                  ImageDecodeContract::maximumFullBaseHandoffBytes, cancelled_);
        if (!base.isNull() && base.size() == reader.size() && !isCancelled()) {
            image = reader.scaledSize().isValid() ? parallelSmoothScale(base, reader.scaledSize())
                                                  : base;
            if (plan.reusesXpm && !image.isNull()) {
                decodedImages_.store(source_, QSize(), maximumMegapixels_, true, false, base,
                                     cancelled_);
            }
        }
    }

#ifdef LICASA_EARLY_PROGRESSIVE_JPEG
    if (!request_.fullDetail && !request_.rawFastDevelopment &&
        !request_.rawInteractiveDevelopment && isJpegSuffix(suffix) &&
        reader.scaledSize().isValid() &&
        reader.transformation() == QImageIOHandler::TransformationNone) {
        // A navigation preview bounds its output with a small limit of its
        // own. The photo itself is admitted by the owner's.
        image = readEarlyProgressiveJpegPreview(request_.filePath, reader.scaledSize(),
                                                resourcePolicy_.maximumImagePixels(), cancelled_);
    }
#endif
#ifdef LICASA_HAVE_FAST_PNG_PREVIEW
    if (image.isNull() && plan.streamsPng) {
        image = readStreamedPng(reader);
    }
#endif
    return image;
}

#ifdef LICASA_HAVE_FAST_PNG_PREVIEW
QImage StillDecode::readStreamedPng(const QImageReader& reader)
{
    FastPngPreview decoded =
        readFastPngPreview(request_.filePath, reader.scaledSize(), maximumPixels_, 8 * 1024 * 1024,
                           cancelled_, streamedBaseBytes_);
    if (decoded.preview.isNull() || decoded.fullBase.isNull() || isCancelled()) {
        return {};
    }
    const bool stored = decodedImages_.store(source_, QSize(), maximumMegapixels_, true, false,
                                             decoded.fullBase, cancelled_);
    if (traceDecodeCache() && stored) {
        qInfo().noquote() << QStringLiteral("[Licasa] Decoded full PNG base retained from "
                                            "fast preview: %1 MiB (%2x%3)")
                                 .arg(double(decoded.fullBase.sizeInBytes()) / (1024.0 * 1024.0), 0,
                                      'f', 1)
                                 .arg(decoded.fullBase.width())
                                 .arg(decoded.fullBase.height());
    }
    return std::move(decoded.preview);
}
#endif

QImage StillDecode::readReusableRaster(QImageReader& reader, const QString& suffix,
                                       const RasterPlan& plan)
{
    const QSize previewSize = reader.scaledSize();
    const QSize sourceSize = ImageDecodeContract::rasterSize(reader);
    reader.setScaledSize(QSize());
    QImage fullBase = plan.keepsReader ? readPng(reader, suffix) : QImage();
    if (fullBase.isNull() && !isCancelled()) {
        fullBase = ImageDecodeContract::readRaster(reader);
    }
    if (fullBase.isNull() || isCancelled()) {
        return {};
    }
    // Tag what the full stage would tag, so both publish one raster.
    if (!fullBase.colorSpace().isValid() &&
        (!plan.keepsReader || suffix == QStringLiteral("png"))) {
        fullBase.setColorSpace(QColorSpace::SRgb);
    }
    QImage image = (plan.reusesSvg || plan.reusesXpm)
                       ? parallelSmoothScale(fullBase, previewSize)
                       : ImageDecodeContract::smoothScaled(fullBase, previewSize);
    if (!image.isNull() && !isCancelled() && fullBase.size() == sourceSize &&
        fullBase.sizeInBytes() > 0 && quint64(fullBase.sizeInBytes()) <= maximumFullBaseBytes_) {
        const bool stored = decodedImages_.store(
            source_, QSize(), plan.keepsReader ? fullBaseMegapixels_ : maximumMegapixels_, true,
            false, fullBase, cancelled_);
        rasterKept_ = stored;
        if (traceDecodeCache() && stored) {
            qInfo().noquote() << QStringLiteral("[Licasa] Decoded full raster base retained from "
                                                "preview: %1 MiB (%2x%3)")
                                     .arg(double(fullBase.sizeInBytes()) / (1024.0 * 1024.0), 0,
                                          'f', 1)
                                     .arg(fullBase.width())
                                     .arg(fullBase.height());
        }
    }
    return image;
}

QImage StillDecode::readWhole(QImageReader& reader, const QString& suffix,
                              const RasterPlan& plan) const
{
    QImage image;
    const QSize previewSize = reader.scaledSize();
    if (request_.fullDetail || plan.keepsNative) {
        image = readPng(reader, suffix);
    } else if (!request_.parallelPreview && previewSize.isValid() &&
               ImageDecodeContract::allows(plan.native, kMaximumPassingPngBytes / 4)) {
        // Scale it here and let go: nothing is kept for this photo.
        const QImage decoded = readPng(reader, suffix);
        if (!decoded.isNull()) {
            image = decoded.scaled(previewSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }
    }
    if (image.isNull() && !isCancelled()) {
        image = ImageDecodeContract::readRaster(reader);
    }
    return image;
}

QImage StillDecode::readPng(const QImageReader& reader, const QString& suffix) const
{
#ifdef LICASA_HAVE_FAST_PNG_DECODE
    if (suffix == QStringLiteral("png") &&
        reader.transformation() == QImageIOHandler::TransformationNone) {
        return readFastPng(request_.filePath, resourcePolicy_.maximumImagePixels(), cancelled_);
    }
#else
    Q_UNUSED(reader);
    Q_UNUSED(suffix);
#endif
    return {};
}

} // namespace Licasa
