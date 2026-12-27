#include "imaging/still_decode_internal.h"

#include "imaging/async_decode_test_hook.h"
#include "imaging/compressed_input.h"
#include "imaging/decoded_image_cache.h"
#include "imaging/image_decode_contract.h"
#include "imaging/image_processing.h"
#include "imaging/image_resource_policy.h"
#include "imaging/parallel_decode_pair.h"
#include "imaging/preview_decode_support.h"
#include "imaging/still_source_stamp.h"
#ifdef LICASA_HAVE_FAST_SVGZ_INPUT
#include "imaging/fast_svgz_input.h"
#endif
#ifdef LICASA_HAVE_FAST_PNG_PREVIEW
#include "imaging/fast_png_preview.h"
#endif

#include <QBuffer>
#include <QColorSpace>
#include <QCoreApplication>
#include <QDebug>
#include <QFileInfo>
#include <QImageReader>

#include <algorithm>

namespace Licasa {
namespace {
using namespace PreviewDecodeSupport;

constexpr qsizetype kMaximumDecodedBaseCacheBytes =
    qsizetype(ImageDecodeContract::maximumDecodedBaseCacheBytes);

// True when a scaled read costs a full decode, so keeping the raster is free.
bool previewDecodesEveryPixel(const QImageReader& reader, const QString& suffix)
{
    const QSize size = reader.size();
    const QSize scaled = reader.scaledSize();
    if (isJpegSuffix(suffix)) {
        // Qt asks libjpeg for a reduced decode only from half size down.
        return scaled.width() > 0 && scaled.height() > 0 &&
               std::min(size.width() / scaled.width(), size.height() / scaled.height()) < 2;
    }
    return suffix == QStringLiteral("png") || !reader.supportsOption(QImageIOHandler::ScaledSize);
}

} // namespace

QImage StillDecode::readFile()
{
    // Do not retain a stale large base raster while LibRaw or another
    // decoder allocates the next one. The active scene-graph texture is
    // independent of this CPU-side edit cache.
    if (!request_.parallelPreview &&
        (request_.fullDetail || !decodedImages_.preserveFullFor(source_, maximumMegapixels_))) {
        decodedImages_.clear();
    }
    const QString suffix = file_.suffix().toLower();
    QBuffer svgInput;
#ifdef LICASA_HAVE_FAST_SVGZ_INPUT
    // Qt's SVGZ handler already loads a byte array without a filename
    // base URL. Keep that same renderer/input semantics, but avoid its
    // compressed readAll and growing zlib inflation buffer on large files.
    if (suffix == QStringLiteral("svgz") && file_.size() >= 16 * 1024 * 1024 &&
        QImageReader::supportedImageFormats().contains(QByteArrayLiteral("svg"))) {
        const QByteArray document =
            readFastSvgzInput(request_.filePath, 512ULL * 1024 * 1024, cancelled_);
        if (!document.isEmpty()) {
            svgInput.setData(document);
            svgInput.open(QIODevice::ReadOnly);
        }
    }
#endif
    // What the fast path above inflated, it has measured.
    if (!svgInput.isOpen() && !inflatesWithinLimit(request_.filePath)) {
        error_ = QCoreApplication::translate("ImageProcessing", "The image could not be decoded.");
        return {};
    }
    QImageReader reader(request_.filePath);
    if (svgInput.isOpen()) {
        reader.setDevice(&svgInput);
        reader.setFormat(QByteArrayLiteral("svg"));
    }
    if (!prepareReader(reader, suffix)) {
        return {};
    }

    // Some readers decode every pixel for a scaled preview as well. Decode
    // those once, scale the preview here and keep the raster for the full
    // request which follows. A small navigation preview runs with its own
    // pixel limit, so the raster is stored under the limit of that request.
    fullBaseMegapixels_ = resourcePolicy_.maximumImageMegapixels();
    const bool keepsRaster = request_.fullFollows && !request_.fullDetail &&
                             !request_.parallelPreview && !request_.rawFastDevelopment &&
                             !request_.rawInteractiveDevelopment && reader.scaledSize().isValid() &&
                             reader.transformation() == QImageIOHandler::TransformationNone &&
                             fitsFullBase(ImageDecodeContract::rasterSize(reader));
    const RasterPlan plan = planRaster(reader, suffix, keepsRaster);
    QImage image = readReplacement(reader, suffix, keepsRaster, plan);
    // A cancelled fast path returns no image. Qt's readers cannot be
    // interrupted, and the next request waits for this worker.
    if (isCancelled()) {
        return {};
    }
    if (image.isNull()) {
        image = plan.reusesRaster() ? readReusableRaster(reader, suffix, plan)
                                    : readWhole(reader, suffix, plan);
    }
    if (isCancelled()) {
        return {};
    }
    if (image.isNull()) {
        error_ = ImageProcessing::readerErrorOrFallback(reader);
        return {};
    }
    // Unprofiled PNG pixels are treated as sRGB by the display path.
    // Tag before cache publication, while the raster is still owned
    // here, so a later full/edit request does not detach a huge copy.
    if (suffix == QStringLiteral("png") && !image.colorSpace().isValid()) {
        image.setColorSpace(QColorSpace::SRgb);
    }
    if (!ImageDecodeContract::allows(image.size(), maximumPixels_)) {
        error_ = ImageProcessing::imageLimitError(maximumMegapixels_);
        return {};
    }
    publishRasters(reader, plan, image);
    return image;
}

bool StillDecode::prepareReader(QImageReader& reader, const QString& suffix)
{
    ImageDecodeContract::configure(reader, maximumPixels_, cancelled_, request_.fullDetail,
                                   request_.rawFastDevelopment, request_.rawInteractiveDevelopment);
    retainsDecodedFullBase_ =
        !request_.fullDetail && !request_.parallelPreview && !request_.rawFastDevelopment &&
        (suffix == QStringLiteral("heic") || suffix == QStringLiteral("heif") ||
         suffix == QStringLiteral("hif") || suffix == QStringLiteral("heics") ||
         suffix == QStringLiteral("heifs") || suffix == QStringLiteral("jxl") ||
         suffix == QStringLiteral("avif") || suffix == QStringLiteral("avifs"));
    if (retainsDecodedFullBase_ && reader.device()) {
        reader.device()->setProperty(ImageDecodeContract::retainFullBaseProperty, true);
        reader.device()->setProperty(ImageDecodeContract::fullBaseByteLimitProperty,
                                     QVariant::fromValue(maximumFullBaseBytes_));
        if (request_.fullFollows) {
            reader.device()->setProperty(ImageDecodeContract::tiledBaseByteLimitProperty,
                                         QVariant::fromValue(streamedBaseBytes_));
        }
    }
    if (overlappedPair_ && reader.device()) {
        reader.device()->setProperty(
            ImageDecodeContract::previewPresentedProperty,
            QVariant::fromValue(reinterpret_cast<quintptr>(&overlappedPair_->previewPresented)));
    }
    if (reader.device() &&
        reader.device()->property(ImageDecodeContract::previewPresentedProperty).isValid()) {
        notifyAsyncDecodeTest("reader-preview-property-present");
    }
    reader.setAutoTransform(true);

    if (!reader.canRead()) {
        if (!isCancelled()) {
            error_ = ImageProcessing::readerErrorOrFallback(reader);
        }
        return false;
    }

    if (overlappedPair_) {
        // Two readers may allocate concurrently. Reserve room for two
        // conservative full-raster estimates under the one image budget.
        // Unknown dimensions and near-limit images use the serial path.
        const QSize dimensions = ImageDecodeContract::rasterSize(reader);
        const QSize sensor =
            reader.device()->property(ImageDecodeContract::sensorSizeProperty).toSize();
        const auto fitsPair = [this](const QSize& size) {
            return ImageDecodeContract::allows(size, maximumPixels_ / 2);
        };
        if (!fitsPair(dimensions) || (sensor.isValid() && !fitsPair(sensor))) {
            error_ = QCoreApplication::translate(
                "AsyncImageProvider", "Parallel decoding exceeds the image memory budget.");
            return false;
        }
    }

    return configurePreview(reader) && !isCancelled();
}

bool StillDecode::configurePreview(QImageReader& reader)
{
    QSize expectedDecodeSize = ImageDecodeContract::rasterSize(reader);
    const QSize previewSize = boundedPreviewSize(request_.requestedSize, maximumPixels_);
    const bool sourceWithinBudget = ImageDecodeContract::allows(expectedDecodeSize, maximumPixels_);
    if (!sourceWithinBudget &&
        (!previewSize.isValid() || !reader.supportsOption(QImageIOHandler::ScaledSize))) {
        // QImageReader can emulate setScaledSize by reading a full raster
        // and scaling afterwards. A small requested output alone is not
        // evidence that an oversized/unknown input is safe to decode.
        error_ = QStringLiteral("This decoder cannot create a bounded preview without "
                                "decoding the full image. ") +
                 ImageProcessing::imageLimitError(maximumMegapixels_);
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
        !ImageDecodeContract::allows(expectedDecodeSize, maximumPixels_)) {
        error_ = ImageProcessing::imageLimitError(maximumMegapixels_);
        return false;
    }

    return true;
}

bool StillDecode::fitsFullBase(const QSize& size) const
{
    return ImageDecodeContract::allows(size, resourcePolicy_.maximumImagePixels()) &&
           ImageDecodeContract::allows(size, maximumFullBaseBytes_ / 4);
}

StillDecode::RasterPlan StillDecode::planRaster(const QImageReader& reader, const QString& suffix,
                                                bool keepsRaster) const
{
    RasterPlan plan;
    // A preview which needed no scaling is the full raster itself. Some
    // readers no longer report the size once they have read the image.
    plan.native = ImageDecodeContract::rasterSize(reader);
    plan.keepsNative =
        request_.fullFollows && !request_.fullDetail && !request_.parallelPreview &&
        !request_.rawFastDevelopment && !request_.rawInteractiveDevelopment &&
        !reader.scaledSize().isValid() && !isRawSuffix(suffix) && fitsFullBase(plan.native) &&
        (isJpegSuffix(suffix) || suffix == QStringLiteral("png") ||
         suffix == QStringLiteral("webp") || !reader.supportsOption(QImageIOHandler::ScaledSize)) &&
        (!reader.supportsAnimation() || reader.imageCount() == 1);
    plan.keepsReader = keepsRaster && suffix != QStringLiteral("webp") &&
                       previewDecodesEveryPixel(reader, suffix) &&
                       (!reader.supportsAnimation() || reader.imageCount() == 1);

    plan.reusesPng = !request_.fullDetail && !request_.parallelPreview &&
                     !request_.rawFastDevelopment && !request_.rawInteractiveDevelopment &&
                     suffix == QStringLiteral("png") && reader.scaledSize().isValid() &&
                     reader.transformation() == QImageIOHandler::TransformationNone &&
                     (!reader.supportsAnimation() || reader.imageCount() == 1) &&
                     ImageDecodeContract::reusablePngFullBase(reader.size(), reader.imageFormat(),
                                                              maximumPixels_);
    // SVG's scaled read still parses/decompresses embedded images in
    // full. Render one admitted base, then hand it to full promotion
    // instead of repeating that work in a second SVG reader.
    plan.reusesSvg = !request_.fullDetail && !request_.parallelPreview &&
                     !request_.rawFastDevelopment && !request_.rawInteractiveDevelopment &&
                     (suffix == QStringLiteral("svg") || suffix == QStringLiteral("svgz")) &&
                     reader.scaledSize().isValid() &&
                     ImageDecodeContract::boundedRasterFullBase(reader.size(), maximumPixels_,
                                                                maximumFullBaseBytes_);
    plan.reusesXpm = !request_.fullDetail && !request_.parallelPreview &&
                     suffix == QStringLiteral("xpm") && reader.scaledSize().isValid() &&
                     ImageDecodeContract::boundedRasterFullBase(reader.size(), maximumPixels_,
                                                                maximumFullBaseBytes_);
#ifdef LICASA_HAVE_FAST_PNG_PREVIEW
    plan.streamsPng = !request_.fullDetail && !request_.parallelPreview &&
                      !request_.rawFastDevelopment && !request_.rawInteractiveDevelopment &&
                      suffix == QStringLiteral("png") && reader.scaledSize().isValid() &&
                      reader.transformation() == QImageIOHandler::TransformationNone &&
                      ImageDecodeContract::boundedRasterFullBase(reader.size(), maximumPixels_,
                                                                 streamedBaseBytes_) &&
                      fastPngBaseEligible(request_.filePath, maximumPixels_, streamedBaseBytes_);
#endif
#ifdef LICASA_HAVE_FAST_PNG_DECODE
    // The whole-file reader is quicker and gives a smoothly scaled preview.
    plan.streamsPng = plan.streamsPng && !plan.keepsReader;
#endif
    return plan;
}

void StillDecode::publishRasters(const QImageReader& reader, const RasterPlan& plan,
                                 const QImage& image)
{
    if (retainsDecodedFullBase_ && reader.device()) {
        const QImage fullBase =
            reader.device()->property(ImageDecodeContract::decodedFullBaseProperty).value<QImage>();
        if (!fullBase.isNull() && fullBase.sizeInBytes() > 0 &&
            quint64(fullBase.sizeInBytes()) <= maximumFullBaseBytes_ &&
            ImageDecodeContract::allows(fullBase.size(), maximumPixels_) &&
            fullBase.size() == reader.size()) {
            const bool stored = decodedImages_.store(source_, QSize(), maximumMegapixels_, true,
                                                     false, fullBase, cancelled_);
            if (traceDecodeCache() && stored) {
                qInfo().noquote() << QStringLiteral(
                                         "[Licasa] Decoded full base retained from preview: "
                                         "%1 MiB (%2x%3)")
                                         .arg(double(fullBase.sizeInBytes()) / (1024.0 * 1024.0), 0,
                                              'f', 1)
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
    if (plan.keepsNative && !rasterKept_ &&
        (image.size() == plan.native || image.size() == plan.native.transposed()) &&
        quint64(image.sizeInBytes()) <= maximumFullBaseBytes_) {
        rasterKept_ = decodedImages_.store(source_, QSize(), fullBaseMegapixels_, true, false,
                                           image, cancelled_);
    }
    if (!request_.parallelPreview && !rasterKept_ && image.sizeInBytes() > 0 &&
        image.sizeInBytes() <= kMaximumDecodedBaseCacheBytes) {
        const bool stored = decodedImages_.store(source_, request_.requestedSize,
                                                 maximumMegapixels_, request_.fullDetail,
                                                 request_.rawFastDevelopment, image, cancelled_);
        if (traceDecodeCache() && stored) {
            qInfo().noquote() << QStringLiteral("[Licasa] Decoded base cached: %1 MiB (%2x%3, %4)")
                                     .arg(double(image.sizeInBytes()) / (1024.0 * 1024.0), 0, 'f',
                                          1)
                                     .arg(image.width())
                                     .arg(image.height())
                                     .arg(request_.fullDetail ? QStringLiteral("full")
                                                              : QStringLiteral("preview"));
        }
    } else if (!rasterKept_ && traceDecodeCache()) {
        qInfo().noquote() << QStringLiteral(
                                 "[Licasa] Decoded base not cached: %1 MiB exceeds %2 MiB")
                                 .arg(double(image.sizeInBytes()) / (1024.0 * 1024.0), 0, 'f', 1)
                                 .arg(kMaximumDecodedBaseCacheBytes / (1024 * 1024));
    }
}

} // namespace Licasa
