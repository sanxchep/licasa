#pragma once

#include <QByteArray>
#include <QColorSpace>
#include <QIODevice>
#include <QImage>
#include <QImageReader>
#include <QSize>
#include <QTransform>
#include <QVariant>

#include <algorithm>
#include <atomic>
#include <limits>

// A narrow, per-reader bridge to application-owned Qt image plugins. It carries
// ImageResourcePolicy's existing admission snapshot; it does not own another
// application policy. Values are set once, before handing the reader to a
// worker/handler, and are never taken from file metadata.
namespace Licasa::ImageDecodeContract {
inline constexpr quint64 maximumDecodedBaseCacheBytes = 256ULL * 1024 * 1024;
// A selected preview may hand an already-decoded raster to its imminent full
// request. Larger bases are consumed once, never retained for subsequent edits.
inline constexpr quint64 maximumFullBaseHandoffBytes = 512ULL * 1024 * 1024;

inline bool boundedRasterFullBase(const QSize& size, quint64 maximumPixels,
                                  quint64 maximumBytes = maximumDecodedBaseCacheBytes) noexcept
{
    if (size.width() <= 0 || size.height() <= 0) {
        return false;
    }
    const quint64 pixels = quint64(size.width()) * quint64(size.height());
    return pixels >= 25000000 && pixels <= maximumPixels &&
           pixels <= std::min(maximumBytes, maximumFullBaseHandoffBytes) / 4;
}

// HEVC decoder threads for one coded HEIF picture: every worker from 4 MP, up to four from 1 MP,
// otherwise one. Four halve the time of an HD photo at about the same memory; all of them save
// 15-25 ms more for up to 18 MiB; below 1 MP threads save a millisecond or two.
inline int heifCodecThreads(const QSize& size, int workers) noexcept
{
    const quint64 pixels =
        size.width() > 0 && size.height() > 0 ? quint64(size.width()) * quint64(size.height()) : 0;
    const int available = std::max(1, workers);
    return pixels >= 4'000'000 ? available : pixels >= 1'000'000 ? std::min(4, available) : 1;
}

inline bool reusablePngFullBase(const QSize& size, QImage::Format format,
                                quint64 maximumPixels) noexcept
{
    if (format != QImage::Format_ARGB32 && format != QImage::Format_RGB32) {
        return false;
    }
    const quint64 pixels = quint64(size.width()) * quint64(size.height());
    // When the image fits half the pixel budget, paired preview/full reads
    // can overlap and are faster than waiting for a retained preview base.
    return boundedRasterFullBase(size, maximumPixels) && pixels > maximumPixels / 2;
}

inline constexpr char pixelBudgetProperty[] = "_licasaPixelBudget";
// A native-scaling reader may admit a large source while bounding the raster
// each attempted reduced-resolution decode is allowed to allocate.
inline constexpr char scaledDecodePixelBudgetProperty[] = "_licasaScaledDecodePixelBudget";
inline constexpr char boundedJp2ScaleProperty[] = "_licasaBoundedJp2Scale";
inline constexpr char cancellationProperty[] = "_licasaCancellation";
inline constexpr char errorProperty[] = "_licasaCodecError";
// The error's message and argument apart, and the suffix of an input without a file name:
// what a decoder worker and the application exchange about a reader.
inline constexpr char errorSourceProperty[] = "_licasaCodecErrorSource";
inline constexpr char errorArgumentProperty[] = "_licasaCodecErrorArgument";
inline constexpr char sourceSuffixProperty[] = "_licasaSourceSuffix";
inline constexpr char fullDetailProperty[] = "_licasaFullDetail";
inline constexpr char rawFastDevelopmentProperty[] = "_licasaRawFastDevelopment";
inline constexpr char rawInteractiveDevelopmentProperty[] = "_licasaRawInteractiveDevelopment";
inline constexpr char previewFirstProperty[] = "_licasaPreviewFirst";
inline constexpr char sensorSizeProperty[] = "_licasaSensorSize";
inline constexpr char embeddedPreviewSizeProperty[] = "_licasaEmbeddedPreviewSize";
// RAW metadata can rule out a thumbnail even if its dimensions are unknown.
inline constexpr char rawPreviewCandidateProperty[] = "_licasaRawPreviewCandidate";
// HEIF can construct a scaled grid preview from individual bounded tiles.
inline constexpr char boundedGridPreviewProperty[] = "_licasaBoundedGridPreview";
// A RAW plugin may admit an oversized embedded JPEG only through native,
// bounded JPEG scaling; this flag lets the selected-preview worker use it.
inline constexpr char scalableEmbeddedJpegProperty[] = "_licasaScalableEmbeddedJpeg";
// A single-image decoder that must materialize the full raster for a scaled
// preview can offer that immutable base to the provider's bounded edit cache.
inline constexpr char retainFullBaseProperty[] = "_licasaRetainFullBase";
inline constexpr char fullBaseByteLimitProperty[] = "_licasaFullBaseByteLimit";
inline constexpr char decodedFullBaseProperty[] = "_licasaDecodedFullBase";
// A tiled preview holds no full raster of its own. It assembles one beside the
// preview only within this many bytes, for a full request that follows.
inline constexpr char tiledBaseByteLimitProperty[] = "_licasaTiledBaseByteLimit";
inline constexpr char previewPresentedProperty[] = "_licasaPreviewPresented";
// Metadata-only HEIF Exif exposure is opt-in. Ordinary HEIC/HEIF probing keeps
// this false unless a same-basename Apple MOV candidate exists.
inline constexpr char appleLivePhotoExifProbeProperty[] = "_licasaAppleLivePhotoExifProbe";

inline bool hasPalette(QImage::Format format) noexcept
{
    return format == QImage::Format_Indexed8 || format == QImage::Format_Mono ||
           format == QImage::Format_MonoLSB;
}

// Qt's painter reads past a palette that has fewer colours than the pixels name.
// Give every index the colour that Qt's own conversion shows for it.
inline void completePalette(QImage& image)
{
    const bool bits = image.depth() == 1;
    const int colors = bits ? 2 : 256;
    if (!hasPalette(image.format()) || image.colorCount() >= colors) {
        return;
    }
    QImage indexes(colors, 1, image.format());
    if (indexes.isNull()) {
        image = {};
        return;
    }
    indexes.setColorTable(image.colorTable());
    for (int index = 0; index < colors; ++index) {
        if (bits) {
            indexes.setPixel(index, 0, uint(index));
        } else {
            indexes.scanLine(0)[index] = uchar(index);
        }
    }
    const bool alpha = image.hasAlphaChannel();
    indexes.convertTo(alpha ? QImage::Format_ARGB32 : QImage::Format_RGB32);
    QList<QRgb> palette = image.colorTable();
    for (int index = int(palette.size()); index < colors; ++index) {
        const QRgb color = reinterpret_cast<const QRgb*>(indexes.constScanLine(0))[index];
        palette.append(alpha ? color : color | 0xff000000);
    }
    image.setColorTable(palette);
}

// Qt 6.4 forces a smoothly scaled palette picture back into a palette of 216 fixed
// colours, and a one-bit picture into black and white. Scale its colours instead.
inline QImage smoothScaled(QImage image, const QSize& size,
                           Qt::AspectRatioMode mode = Qt::IgnoreAspectRatio)
{
    if (hasPalette(image.format()) && image.size() != size) {
        image.convertTo(image.hasAlphaChannel() ? QImage::Format_ARGB32_Premultiplied
                                                : QImage::Format_RGB32);
    }
    return image.isNull() ? image : image.scaled(size, mode, Qt::SmoothTransformation);
}

// QImage::transformed() for quarter and half turns. Qt 6.4 drops the colour profile there.
inline QImage turnedKeepingColors(const QImage& image, const QTransform& turn)
{
    QImage turned = image.transformed(turn, Qt::FastTransformation);
    turned.setColorSpace(image.colorSpace());
    return turned;
}

// QImageReader::read() without Qt's own scaling of palette pictures, and with the
// photo's colour profile: Qt 6.4 loses it when the reader makes a quarter turn.
inline QImage readRaster(QImageReader& reader)
{
    const QSize scaled = reader.scaledSize();
    const auto orientation =
        reader.autoTransform() ? reader.transformation() : QImageIOHandler::Transformations();
    const bool turn = orientation.testFlag(QImageIOHandler::TransformationRotate90);
    if (turn) {
        reader.setAutoTransform(false);
    }
    const bool scale = scaled.isValid() && hasPalette(reader.imageFormat());
    if (scale) {
        reader.setScaledSize(QSize());
    }
    QImage image = reader.read();
    // Scaling to the native size keeps the palette raster, so complete it first.
    completePalette(image);
    if (turn) {
        reader.setAutoTransform(true);
        // Qt's own order: the handler has scaled, then it mirrors, then it turns. Like
        // Qt, make the other quarter turn in one pass instead of two.
        if (orientation == QImageIOHandler::TransformationRotate270) {
            image = turnedKeepingColors(image, QTransform().rotate(270));
        } else {
            image =
                turnedKeepingColors(std::move(image).mirrored(
                                        orientation.testFlag(QImageIOHandler::TransformationMirror),
                                        orientation.testFlag(QImageIOHandler::TransformationFlip)),
                                    QTransform().rotate(90));
        }
    }
    if (scale) {
        reader.setScaledSize(scaled);
        // Qt scales before it turns.
        return smoothScaled(image, turn ? scaled.transposed() : scaled);
    }
    return image;
}

inline bool allows(const QSize& size, quint64 maximumPixels) noexcept
{
    return size.width() > 0 && size.height() > 0 &&
           quint64(size.width()) * quint64(size.height()) <= maximumPixels;
}

// Qt's BMP reader reports a top-down picture with the negative height of its
// header, although it reads it correctly. The limits apply to the real height.
inline QSize rasterSize(const QSize& reported, const QByteArray& format)
{
    const bool topDown = format == "bmp" && reported.width() > 0 && reported.height() < 0 &&
                         reported.height() >= -std::numeric_limits<int>::max();
    return topDown ? QSize(reported.width(), -reported.height()) : reported;
}

inline QSize rasterSize(const QImageReader& reader)
{
    const QSize reported = reader.size();
    return reported.height() < 0 ? rasterSize(reported, reader.format()) : reported;
}

inline quint64 fullBaseByteLimit(QIODevice* device)
{
    const QVariant value = device ? device->property(fullBaseByteLimitProperty) : QVariant();
    return value.isValid() ? std::min(value.toULongLong(), maximumFullBaseHandoffBytes)
                           : maximumDecodedBaseCacheBytes;
}

inline quint64 tiledBaseByteLimit(QIODevice* device)
{
    return device ? device->property(tiledBaseByteLimitProperty).toULongLong() : 0;
}

inline void configure(QImageReader& reader, quint64 pixels,
                      const std::atomic_bool* cancelled = nullptr, bool fullDetail = false,
                      bool rawFastDevelopment = false, bool rawInteractiveDevelopment = false)
{
    if (auto* device = reader.device()) {
        device->setProperty(pixelBudgetProperty, QVariant::fromValue(pixels));
        device->setProperty(fullDetailProperty, fullDetail);
        device->setProperty(rawFastDevelopmentProperty, rawFastDevelopment);
        device->setProperty(rawInteractiveDevelopmentProperty, rawInteractiveDevelopment);
        // The response owns this atomic until read() returns and finished is
        // emitted. Plugins must not retain it beyond their reader lifetime.
        device->setProperty(cancellationProperty,
                            QVariant::fromValue(reinterpret_cast<quintptr>(cancelled)));
    }
}

inline quint64 pixelBudget(QIODevice* device)
{
    const auto value = device ? device->property(pixelBudgetProperty) : QVariant();
    if (value.isValid()) {
        return value.toULongLong();
    }
    // Other Qt consumers still get Qt's allocation policy. The backend's own
    // maintained limits remain enabled even when such a consumer requests no
    // Qt allocation cap. Licasa always supplies the exact pixel snapshot above.
    const int cap = QImageReader::allocationLimit();
    return cap > 0 ? quint64(cap) * 1024 * 1024 / 4 : ~quint64(0);
}

inline bool cancelled(QIODevice* device)
{
    const auto pointer = device ? device->property(cancellationProperty).value<quintptr>() : 0;
    const auto* flag = reinterpret_cast<const std::atomic_bool*>(pointer);
    return flag && flag->load(std::memory_order_relaxed);
}
} // namespace Licasa::ImageDecodeContract
