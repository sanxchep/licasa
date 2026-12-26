#include "fuzz_support.h"
#include "fuzz_targets.h"

#ifdef LICASA_HAVE_FAST_PNG_DECODE
#include "imaging/fast_png_decode.h"
#include "imaging/fast_svgz_input.h"
#endif
#include "imaging/fast_pnm_preview.h"
#ifdef LICASA_HAVE_FAST_TIFF_PREVIEW
#include "imaging/fast_tiff_preview.h"
#endif
#ifdef LICASA_HAVE_FAST_WEBP_PREVIEW
#include "imaging/fast_webp_preview.h"
#endif
#include "imaging/fast_xpm_decode.h"
#ifdef LICASA_EARLY_PROGRESSIVE_JPEG
#include "imaging/progressive_jpeg_preview.h"
#endif

#include <QBuffer>
#include <QColorSpace>
#include <QImage>

#ifdef LICASA_HAVE_FAST_PNG_DECODE
#include <zlib.h>
#endif

#include <algorithm>
#include <atomic>

// The bounded readers Licasa uses in place of Qt's. Each returns nothing for input it does not
// accept; anything it returns must stay within the limits it was given.
namespace Licasa::Fuzz {
namespace {
constexpr quint64 maximumPixels = 4'000'000;
constexpr qsizetype maximumBytes = 32 * 1024 * 1024;

void check(const QImage& image, quint64 pixels = maximumPixels)
{
    if (image.isNull()) {
        return;
    }
    LICASA_FUZZ_CHECK(quint64(image.width()) * quint64(image.height()) <= pixels);
    LICASA_FUZZ_CHECK(image.sizeInBytes() <= maximumBytes);
}

// The app treats an untagged image as sRGB, and the fast readers tag theirs.
QImage asDisplayed(QImage image)
{
    if (!image.isNull() && !image.colorSpace().isValid()) {
        image.setColorSpace(QColorSpace(QColorSpace::SRgb));
    }
    return image;
}

// A reader that stands in for Qt's must produce Qt's pixels for whatever both accept.
void checkSamePixels(const QImage& fast, const QImage& reference)
{
    if (fast.isNull() || reference.isNull()) {
        return;
    }
    LICASA_FUZZ_CHECK(fast.size() == reference.size());
    LICASA_FUZZ_CHECK(asDisplayed(fast).convertToFormat(QImage::Format_ARGB32) ==
                      asDisplayed(reference).convertToFormat(QImage::Format_ARGB32));
}

#ifdef LICASA_HAVE_FAST_PNG_DECODE
void appendBigEndian(QByteArray& bytes, quint32 value)
{
    for (int shift = 24; shift >= 0; shift -= 8) {
        bytes.append(char((value >> shift) & 0xff));
    }
}

void appendChunk(QByteArray& png, const char* type, const QByteArray& payload)
{
    const QByteArray body = QByteArray(type, 4) + payload;
    appendBigEndian(png, quint32(payload.size()));
    png += body;
    appendBigEndian(png, quint32(crc32(0, reinterpret_cast<const Bytef*>(body.constData()),
                                       uInt(body.size()))));
}
#endif
} // namespace

#ifdef LICASA_HAVE_FAST_PNG_DECODE
LICASA_FUZZ_TARGET(fastPng)
{
    ensureApplication();
    const QString path = workFile(QStringLiteral("fast.png"), bytesOf(data, size));
    check(readFastPng(path, maximumPixels, nullptr));
    return 0;
}

// [u8 width][u8 height][u8 options][filtered row bytes, repeated as needed]: a well-formed PNG
// around arbitrary rows, so that mutations reach the row filters instead of stopping at a
// checksum or the compressed stream. Options: 1 alpha, 2 sRGB chunk, 4|8 IDAT parts,
// 32 keep filter bytes above 4, 64 one row byte short, 128 one row byte long.
LICASA_FUZZ_TARGET(fastPngRows)
{
    ensureApplication();
    if (size < 3) {
        return 0;
    }
    const int width = 1 + data[0] % 128;
    const int height = 1 + data[1] % 64;
    const unsigned options = data[2];
    const qsizetype stride = qsizetype(width) * ((options & 1) ? 4 : 3) + 1;
    QByteArray rows(stride * height, '\0');
    for (qsizetype index = 0; size > 3 && index < rows.size(); ++index) {
        rows[index] = char(data[3 + std::size_t(index) % (size - 3)]);
    }
    if (!(options & 32)) {
        for (int y = 0; y < height; ++y) {
            rows[y * stride] = char(uchar(rows[y * stride]) % 5);
        }
    }
    if (options & 64) {
        rows.chop(1);
    } else if (options & 128) {
        rows.append('\0');
    }
    uLongf compressedSize = compressBound(uLong(rows.size()));
    QByteArray compressed(qsizetype(compressedSize), Qt::Uninitialized);
    LICASA_FUZZ_CHECK(compress2(reinterpret_cast<Bytef*>(compressed.data()), &compressedSize,
                                reinterpret_cast<const Bytef*>(rows.constData()),
                                uLong(rows.size()), 1) == Z_OK);
    compressed.truncate(qsizetype(compressedSize));

    QByteArray header;
    appendBigEndian(header, quint32(width));
    appendBigEndian(header, quint32(height));
    header += QByteArray("\x08", 1) + char((options & 1) ? 6 : 2) + QByteArray(3, '\0');
    QByteArray png("\x89PNG\r\n\x1a\n", 8);
    appendChunk(png, "IHDR", header);
    if (options & 2) {
        appendChunk(png, "sRGB", QByteArray(1, '\0'));
    }
    const qsizetype parts = 1 + ((options >> 2) & 3);
    const qsizetype part = std::max<qsizetype>(1, compressed.size() / parts);
    for (qsizetype offset = 0; offset < compressed.size();) {
        const bool last = offset + part * 2 > compressed.size();
        const qsizetype length = last ? compressed.size() - offset : part;
        appendChunk(png, "IDAT", compressed.mid(offset, length));
        offset += length;
    }
    appendChunk(png, "IEND", {});

    const QString path = workFile(QStringLiteral("rows.png"), png);
    const QImage fast = readFastPng(path, maximumPixels, nullptr);
    check(fast);
    // Only invalid filter bytes and a wrong row length may be refused.
    LICASA_FUZZ_CHECK(!fast.isNull() || (options & (32 | 64 | 128)) != 0);
    if (!fast.isNull()) {
        const QImage reference = QImage::fromData(png, "png");
        LICASA_FUZZ_CHECK(!reference.isNull());
        LICASA_FUZZ_CHECK(fast == asDisplayed(reference));
    }
    return 0;
}

LICASA_FUZZ_TARGET(svgz)
{
    const QString path = workFile(QStringLiteral("fast.svgz"), bytesOf(data, size));
    LICASA_FUZZ_CHECK(readFastSvgzInput(path, maximumBytes, nullptr).size() <= maximumBytes);
    return 0;
}
#endif

// [u8 target width][u8 target height][PNM file]
LICASA_FUZZ_TARGET(fastPnm)
{
    ensureApplication();
    if (size < 2) {
        return 0;
    }
    const QSize target(1 + data[0] * 4, 1 + data[1] * 4);
    QByteArray bytes = bytesOf(data + 2, size - 2);
    QBuffer device(&bytes);
    LICASA_FUZZ_CHECK(device.open(QIODevice::ReadOnly));
    check(readFastPnmPreview(device, target, maximumPixels, maximumBytes, nullptr));
    const QString path = workFile(QStringLiteral("fast.ppm"), bytes);
    check(readFastPnmPreview(path, target, maximumPixels, maximumBytes, nullptr));
    return 0;
}

LICASA_FUZZ_TARGET(fastXpm)
{
    ensureApplication();
    const QString path = workFile(QStringLiteral("fast.xpm"), bytesOf(data, size));
    const QImage image = readFastXpm(path, maximumPixels, maximumBytes, nullptr);
    check(image);
    if (!image.isNull()) {
        checkSamePixels(image, QImage(path, "xpm"));
    }
    return 0;
}

#ifdef LICASA_HAVE_FAST_TIFF_PREVIEW
// [u8 requested width][u8 requested height][TIFF file]
LICASA_FUZZ_TARGET(fastTiff)
{
    ensureApplication();
    if (size < 2) {
        return 0;
    }
    const QSize requested(1 + data[0] * 4, 1 + data[1] * 4);
    const QString path = workFile(QStringLiteral("fast.tif"), bytesOf(data + 2, size - 2));
    check(readFastTiffPreview(path, requested, maximumPixels, maximumBytes, nullptr));
    return 0;
}
#endif

#ifdef LICASA_HAVE_FAST_WEBP_PREVIEW
// [u8 target width][u8 target height][WebP file]
LICASA_FUZZ_TARGET(fastWebp)
{
    ensureApplication();
    if (size < 2) {
        return 0;
    }
    const QSize target(1 + data[0] * 4, 1 + data[1] * 4);
    const QString path = workFile(QStringLiteral("fast.webp"), bytesOf(data + 2, size - 2));
    fastWebpBaseEligible(path);
    fastWebpStaticFile(path);
    fastWebpLosslessFile(path);
    check(readFastWebpPreview(path, target, maximumPixels, maximumBytes, nullptr));
    QImage base;
    check(readFastWebpPreview(path, target, maximumPixels, maximumBytes, nullptr, &base,
                              maximumBytes));
    check(base);
    const QImage full = readFastWebpFull(path, maximumPixels, nullptr);
    check(full);
    if (!full.isNull()) {
        checkSamePixels(full, QImage(path, "webp"));
    }
    return 0;
}
#endif

#ifdef LICASA_EARLY_PROGRESSIVE_JPEG
// [u8 requested width][u8 requested height][JPEG file]
LICASA_FUZZ_TARGET(progressiveJpeg)
{
    ensureApplication();
    if (size < 2) {
        return 0;
    }
    const QSize requested(1 + data[0] * 4, 1 + data[1] * 4);
    const QString path = workFile(QStringLiteral("fast.jpg"), bytesOf(data + 2, size - 2));
    const QImage image = readEarlyProgressiveJpegPreview(path, requested, maximumPixels, nullptr);
    LICASA_FUZZ_CHECK(image.isNull() || image.size() == requested);
    return 0;
}
#endif

} // namespace Licasa::Fuzz
