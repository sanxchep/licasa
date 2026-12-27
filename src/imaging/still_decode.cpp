#include "imaging/still_decode_internal.h"

#include "imaging/compressed_input.h"
#include "imaging/compute/edit_compute.h"
#include "imaging/decoded_image_cache.h"
#include "imaging/display_color.h"
#include "imaging/early_decode.h"
#include "imaging/image_decode_contract.h"
#include "imaging/image_processing.h"
#include "imaging/image_resource_policy.h"
#include "imaging/nearby_preview_cache.h"
#include "imaging/preview_decode_support.h"
#include "imaging/still_source_stamp.h"
#ifdef LICASA_HAVE_FAST_TIFF_PREVIEW
#include "imaging/fast_tiff_preview.h"
#endif

#include <QCoreApplication>
#include <QDebug>
#include <QFileInfo>
#include <QImageReader>
#include <QMutex>
#include <QMutexLocker>

#include <utility>

namespace Licasa {
namespace {
using namespace PreviewDecodeSupport;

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

} // namespace

bool traceDecodeCache() { return qEnvironmentVariableIsSet("LICASA_TRACE_DECODE_CACHE"); }

StillDecode::StillDecode(const StillDecodeContext& context, int maximumMegapixels,
                         const QFileInfo& file, const StillSourceStamp& source)
    : request_(context.request), resourcePolicy_(context.resourcePolicy),
      decodedImages_(context.decodedImages), nearbyPreviews_(context.nearbyPreviews),
      earlyDecode_(context.earlyDecode), cancelled_(context.cancelled),
      overlappedPair_(context.overlappedPair), file_(file), source_(source),
      maximumMegapixels_(maximumMegapixels),
      maximumPixels_(ImageProcessing::pixelsForMegapixels(maximumMegapixels)),
      maximumFullBaseBytes_(request_.fullBaseHandoff || request_.fullFollows
                                ? ImageDecodeContract::maximumFullBaseHandoffBytes
                                : ImageDecodeContract::maximumDecodedBaseCacheBytes),
      streamedBaseBytes_(request_.fullBaseHandoff
                             ? ImageDecodeContract::maximumFullBaseHandoffBytes
                             : ImageDecodeContract::maximumDecodedBaseCacheBytes)
{}

StillDecodeResult StillDecode::run(QImage image)
{
    if (image.isNull()) {
        image = adoptEarlyDecode();
    }
    if (image.isNull()) {
        image = readyPixels();
    }
    StillDecodeResult result;
    result.cacheHit = !image.isNull();
    if (result.cacheHit) {
        if (traceDecodeCache()) {
            qInfo().noquote() << QStringLiteral(
                                     "[Licasa] Decoded base cache hit: %1 MiB (%2x%3, %4)")
                                     .arg(double(image.sizeInBytes()) / (1024.0 * 1024.0), 0, 'f',
                                          1)
                                     .arg(image.width())
                                     .arg(image.height())
                                     .arg(request_.fullDetail ? QStringLiteral("full")
                                                              : QStringLiteral("preview"));
        }
    } else {
        image = readFile();
    }
    if (image.isNull() || !editForDisplay(image)) {
        result.error = error_;
        return result;
    }

    result.image = std::move(image);
    return result;
}

QImage StillDecode::adoptEarlyDecode()
{
    if (!earlyDecode_ || request_.rawFastDevelopment || request_.rawInteractiveDevelopment) {
        return {};
    }
    const auto early = earlyDecode_->result(cancelled_);
#if defined(Q_OS_UNIX)
    // Only the file this request found.
    const bool sameFile = early && source_.identity == early->identity;
#else
    const bool sameFile = false;
#endif
    // Within the user's current image limit, as a decode of this request would be.
    if (!sameFile ||
        !ImageDecodeContract::allows(early->full.size(), resourcePolicy_.maximumImagePixels())) {
        return {};
    }
    QImage image;
    if (request_.fullDetail) {
        image = early->full;
        decodedImages_.store(source_, QSize(), maximumMegapixels_, true, false, image, cancelled_);
    } else {
        QSize wanted = early->full.size();
        const QSize bounded = boundedPreviewSize(request_.requestedSize, maximumPixels_);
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
    return image;
}

QImage StillDecode::readyPixels() const
{
    QImage image;
    if (!request_.fullDetail) {
        image = nearbyPreviews_.lookup(request_.filePath);
    }
    if (image.isNull() && !request_.parallelPreview) {
        image = decodedImages_.lookup(source_, request_.requestedSize, maximumMegapixels_,
                                      request_.fullDetail, request_.rawFastDevelopment);
    }
#ifdef LICASA_HAVE_FAST_TIFF_PREVIEW
    if (image.isNull() && !request_.fullDetail && !isCancelled()) {
        const QString suffix = file_.suffix().toLower();
        if (isTiffSuffix(suffix)) {
            image = readFastTiffPreview(request_.filePath, request_.requestedSize, maximumPixels_,
                                        8 * 1024 * 1024, cancelled_);
        }
    }
#endif
    return image;
}

bool StillDecode::editForDisplay(QImage& image)
{
    const ImageEditParameters& edits = request_.editParameters;
    if (request_.editWarmupRequested && !edits.hasColorAdjustments() && edits.sharpen <= 0.0 &&
        !isCancelled()) {
        ImageEditExecution warmupExecution;
        warmGpuImageEdits(warmupExecution);
    }

    ImageEditExecution editExecution;
    if (!applyImageEdits(image, edits, cancelled_, &editExecution)) {
        if (!isCancelled()) {
            error_ = QCoreApplication::translate("AsyncImageProvider",
                                                 "The image could not be processed safely.");
        }
        return false;
    }
    if (edits.hasColorAdjustments() || edits.sharpen > 0.0) {
        reportEditBackendChange(editExecution.detail);
    }
    if (isCancelled()) {
        return false;
    }

    // Keep the edit math identical to the save pipeline, then perform the
    // display-only color conversion as the final preview step.
    if (request_.colorManagedRendering) {
        convertToDisplayColorSpace(image);
    }
    return true;
}

bool traceDecodePhases()
{
    static const bool enabled = qEnvironmentVariableIsSet("LICASA_TRACE_DECODE_PHASES");
    return enabled;
}

StillDecodeResult decodeStill(const StillDecodeContext& context, int maximumMegapixels,
                              QImage prepared)
{
    const QFileInfo file(context.request.filePath);
    if (!file.exists() || !file.isFile()) {
        StillDecodeResult missing;
        missing.error = QCoreApplication::translate("AsyncImageProvider", "File not found: %1")
                            .arg(context.request.filePath);
        return missing;
    }
    // Cached pixels are keyed by the file as it was before anything read it.
    const StillSourceStamp source(file);
    return StillDecode(context, maximumMegapixels, file, source).run(std::move(prepared));
}

bool admitsUngatedPreview(const QString& path, const QString& suffix, quint64 maximumPixels,
                          const std::atomic_bool* cancelled)
{
    const bool jpeg = isJpegSuffix(suffix);
    const bool smallRaster = suffix == QStringLiteral("png") || suffix == QStringLiteral("bmp") ||
                             suffix == QStringLiteral("webp");
    const bool raw = isRawSuffix(suffix);
    if ((!jpeg && !smallRaster && !raw) || !inflatesWithinLimit(path)) {
        return false;
    }
    QImageReader reader(path);
    ImageDecodeContract::configure(reader, maximumPixels, cancelled);
    if (!reader.canRead() || cancelled->load(std::memory_order_relaxed)) {
        return false;
    }
    const QSize source = ImageDecodeContract::rasterSize(reader);
    const QSize embedded =
        reader.device()->property(ImageDecodeContract::embeddedPreviewSizeProperty).toSize();
    const bool scalableEmbeddedJpeg =
        reader.device()->property(ImageDecodeContract::scalableEmbeddedJpegProperty).toBool();
    const bool boundedSource = ImageDecodeContract::allows(source, maximumPixels);
    return (jpeg && (boundedSource || reader.supportsOption(QImageIOHandler::ScaledSize))) ||
           (smallRaster && boundedSource) ||
           (raw && (ImageDecodeContract::allows(embedded, maximumPixels) || scalableEmbeddedJpeg));
}

} // namespace Licasa
