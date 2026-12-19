#include "imaging/fast_png_decode.h"

#include <QColorSpace>
#include <QFile>
#include <QImageReader>
#include <QtEndian>

#include <libdeflate.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <vector>

#if defined(__SSE2__) && (defined(__GNUC__) || defined(__clang__)) && !defined(LICASA_PNG_SCALAR)
#include <immintrin.h>
#define LICASA_PNG_SSE2 1
#endif

namespace Licasa {
namespace {
constexpr quint32 kMaximumDimension = 20000;
constexpr qint64 kMaximumFileBytes = 512LL * 1024 * 1024;
constexpr size_t kPadding = 16;

quint32 bigEndian32(const uchar* bytes)
{
    return (quint32(bytes[0]) << 24) | (quint32(bytes[1]) << 16) | (quint32(bytes[2]) << 8) |
           quint32(bytes[3]);
}

constexpr quint32 chunkType(const char (&name)[5])
{
    return (quint32(uchar(name[0])) << 24) | (quint32(uchar(name[1])) << 16) |
           (quint32(uchar(name[2])) << 8) | quint32(uchar(name[3]));
}

bool stopped(const std::atomic_bool* cancelled)
{
    return cancelled && cancelled->load(std::memory_order_relaxed);
}

struct Png {
    int width = 0;
    int height = 0;
    int channels = 0;
    std::unique_ptr<uchar, decltype(&std::free)> compressed{nullptr, &std::free};
    size_t compressedBytes = 0;
};

// Chunks which do not change the pixels Qt returns. Colour information other
// than sRGB, transparency keys, animation and unknown chunks keep Qt's reader.
bool harmlessChunk(quint32 type)
{
    switch (type) {
    case chunkType("pHYs"):
    case chunkType("tEXt"):
    case chunkType("zTXt"):
    case chunkType("iTXt"):
    case chunkType("tIME"):
    case chunkType("iDOT"):
        return true;
    default:
        return false;
    }
}

bool readChunks(QFile& file, quint64 maximumPixels, const std::atomic_bool* cancelled, Png& png)
{
    if (file.size() < 57 || file.size() > kMaximumFileBytes) {
        return false;
    }
    uchar header[33];
    static constexpr uchar signature[] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
    if (file.read(reinterpret_cast<char*>(header), sizeof(header)) != qint64(sizeof(header)) ||
        std::memcmp(header, signature, sizeof(signature)) != 0 || bigEndian32(header + 8) != 13 ||
        bigEndian32(header + 12) != chunkType("IHDR") ||
        bigEndian32(header + 29) != libdeflate_crc32(0, header + 12, 17)) {
        return false;
    }
    const quint32 width = bigEndian32(header + 16);
    const quint32 height = bigEndian32(header + 20);
    // 8 bits per sample, RGB or RGBA, deflate, adaptive filters, not interlaced.
    if (width == 0 || height == 0 || width > kMaximumDimension || height > kMaximumDimension ||
        quint64(width) * height > maximumPixels || header[24] != 8 ||
        (header[25] != 2 && header[25] != 6) || header[26] != 0 || header[27] != 0 ||
        header[28] != 0) {
        return false;
    }
    png.width = int(width);
    png.height = int(height);
    png.channels = header[25] == 2 ? 3 : 4;

    // A compressed stream is never much larger than the pixels it describes.
    const quint64 rawBytes = (quint64(width) * png.channels + 1) * height;
    const quint64 maximumCompressed = rawBytes + rawBytes / 64 + 65536;
    quint64 capacity = 0;
    bool srgb = false;
    bool calibrated = false;
    bool dataEnded = false;
    for (;;) {
        if (stopped(cancelled)) {
            return false;
        }
        uchar chunk[8];
        if (file.read(reinterpret_cast<char*>(chunk), 8) != 8) {
            return false;
        }
        const quint32 length = bigEndian32(chunk);
        const quint32 type = bigEndian32(chunk + 4);
        if (qint64(length) > file.size() - file.pos() - 4) {
            return false;
        }
        if (type == chunkType("IDAT")) {
            // Allocate once: what is left of the file bounds the remaining stream.
            if (!png.compressed) {
                capacity = std::min(maximumCompressed, quint64(file.size() - file.pos()));
                png.compressed.reset(static_cast<uchar*>(std::malloc(size_t(capacity))));
            }
            if (dataEnded || !png.compressed || png.compressedBytes + length > capacity) {
                return false;
            }
            uchar* const data = png.compressed.get() + png.compressedBytes;
            uchar checksum[4];
            if ((length > 0 &&
                 file.read(reinterpret_cast<char*>(data), length) != qint64(length)) ||
                file.read(reinterpret_cast<char*>(checksum), 4) != 4 ||
                bigEndian32(checksum) !=
                    libdeflate_crc32(libdeflate_crc32(0, chunk + 4, 4), data, length)) {
                return false;
            }
            png.compressedBytes += length;
            continue;
        }
        dataEnded = dataEnded || png.compressed;
        if (type == chunkType("IEND")) {
            uchar checksum[4];
            return length == 0 && png.compressed && (srgb || !calibrated) &&
                   file.read(reinterpret_cast<char*>(checksum), 4) == 4 &&
                   bigEndian32(checksum) == libdeflate_crc32(0, chunk + 4, 4);
        }
        if (type == chunkType("sRGB")) {
            uchar body[5];
            if (length != 1 || dataEnded || file.read(reinterpret_cast<char*>(body), 5) != 5) {
                return false;
            }
            const uchar checked[5] = {chunk[4], chunk[5], chunk[6], chunk[7], body[0]};
            if (body[0] > 3 || bigEndian32(body + 1) != libdeflate_crc32(0, checked, 5)) {
                return false;
            }
            srgb = true;
            continue;
        }
        // Qt ignores these two when the file declares sRGB.
        if (type == chunkType("gAMA") || type == chunkType("cHRM")) {
            calibrated = true;
        } else if (!harmlessChunk(type)) {
            return false;
        }
        if (!file.seek(file.pos() + length + 4)) {
            return false;
        }
    }
}

// Rows are decoded straight into QImage's BGRA order: the filters work on each
// channel alone, so the row above can be the finished one. The filtered rows sit
// at the end of the same buffer. A pixel is written at or before the place the
// next pixel is read from, so nothing unread is overwritten.
template <int Channels> quint32 loadBgra(const uchar* bytes)
{
    // A three-channel load reads one byte past its pixel; the buffer is padded.
    quint32 value = 0;
    std::memcpy(&value, bytes, 4);
    const quint32 swapped = qbswap(value);
    return Channels == 3 ? swapped >> 8 : (swapped >> 8) | (value & 0xff000000u);
}

template <int Channels> quint32 finished(quint32 pixel)
{
    return Channels == 3 ? pixel | 0xff000000u : pixel;
}

void storePixel(uchar* bytes, quint32 pixel) { std::memcpy(bytes, &pixel, 4); }

#ifdef LICASA_PNG_SSE2
__m128i toLane(quint32 pixel) { return _mm_cvtsi32_si128(int(pixel)); }

__m128i loadLane(const uchar* bytes)
{
    quint32 value = 0;
    std::memcpy(&value, bytes, 4);
    return toLane(value);
}

__attribute__((target("ssse3"))) int decodeFourAtOnce(const uchar* source, uchar* output,
                                                      const uchar* above, int width,
                                                      bool threeChannels)
{
    const __m128i order = threeChannels
                              ? _mm_setr_epi8(2, 1, 0, -1, 5, 4, 3, -1, 8, 7, 6, -1, 11, 10, 9, -1)
                              : _mm_setr_epi8(2, 1, 0, 3, 6, 5, 4, 7, 10, 9, 8, 11, 14, 13, 12, 15);
    const __m128i opaque = threeChannels ? _mm_set1_epi32(int(0xff000000u)) : _mm_setzero_si128();
    const size_t step = threeChannels ? 12 : 16;
    int x = 0;
    // Stop early enough that the last rows, where input and output meet, keep
    // every unread pixel ahead of the sixteen bytes written.
    for (; x + 8 <= width; x += 4, source += step) {
        __m128i pixels =
            _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(source)), order);
        if (above) {
            pixels = _mm_add_epi8(
                pixels, _mm_loadu_si128(reinterpret_cast<const __m128i*>(above + size_t(x) * 4)));
        }
        _mm_storeu_si128(reinterpret_cast<__m128i*>(output + size_t(x) * 4),
                         _mm_or_si128(pixels, opaque));
    }
    return x;
}
#endif

// Filters 0 and 2: a channel needs at most the one above it.
template <int Channels>
void decodePlainRow(const uchar* source, uchar* output, const uchar* above, int width)
{
    int x = 0;
#ifdef LICASA_PNG_SSE2
    static const bool ssse3 = __builtin_cpu_supports("ssse3");
    if (ssse3) {
        x = decodeFourAtOnce(source, output, above, width, Channels == 3);
    }
#endif
    for (; x < width; ++x) {
        quint32 value = loadBgra<Channels>(source + size_t(x) * Channels);
        if (above) {
            uchar bytes[4];
            std::memcpy(bytes, &value, 4);
            for (size_t channel = 0; channel < 4; ++channel) {
                bytes[channel] = uchar(bytes[channel] + above[size_t(x) * 4 + channel]);
            }
            std::memcpy(&value, bytes, 4);
        }
        storePixel(output + size_t(x) * 4, finished<Channels>(value));
    }
}

// Filters 1, 3 and 4 also need the pixel to the left.
template <int Channels, int Filter>
void decodePredictedRow(const uchar* source, uchar* output, const uchar* above, int width)
{
#ifdef LICASA_PNG_SSE2
    const __m128i zero = _mm_setzero_si128();
    const __m128i one = _mm_set1_epi8(1);
    const auto absolute = [zero](__m128i value) {
        return _mm_max_epi16(value, _mm_sub_epi16(zero, value));
    };
    __m128i left = zero;
    __m128i corner = zero;
    for (int x = 0; x < width; ++x) {
        const __m128i raw = toLane(loadBgra<Channels>(source + size_t(x) * Channels));
        if constexpr (Filter == 1) {
            left = _mm_add_epi8(raw, left);
        } else if constexpr (Filter == 3) {
            const __m128i up = loadLane(above + size_t(x) * 4);
            // _mm_avg_epu8 rounds up; PNG rounds down.
            left = _mm_add_epi8(raw, _mm_sub_epi8(_mm_avg_epu8(left, up),
                                                  _mm_and_si128(_mm_xor_si128(left, up), one)));
        } else {
            const __m128i up = _mm_unpacklo_epi8(loadLane(above + size_t(x) * 4), zero);
            const __m128i wide = _mm_unpacklo_epi8(left, zero);
            const __m128i pa = _mm_sub_epi16(up, corner);
            const __m128i pb = _mm_sub_epi16(wide, corner);
            const __m128i a = absolute(pa);
            const __m128i b = absolute(pb);
            const __m128i c = absolute(_mm_add_epi16(pa, pb));
            const __m128i smallest = _mm_min_epi16(c, _mm_min_epi16(a, b));
            // Ties choose left, then up, then the corner.
            const __m128i useLeft = _mm_cmpeq_epi16(smallest, a);
            const __m128i useUp = _mm_cmpeq_epi16(smallest, b);
            const __m128i other =
                _mm_or_si128(_mm_and_si128(useUp, up), _mm_andnot_si128(useUp, corner));
            const __m128i predicted =
                _mm_or_si128(_mm_and_si128(useLeft, wide), _mm_andnot_si128(useLeft, other));
            left = _mm_add_epi8(raw, _mm_packus_epi16(predicted, predicted));
            corner = up;
        }
        storePixel(output + size_t(x) * 4, finished<Channels>(quint32(_mm_cvtsi128_si32(left))));
    }
#else
    uchar left[4] = {};
    uchar corner[4] = {};
    for (int x = 0; x < width; ++x) {
        const quint32 value = loadBgra<Channels>(source + size_t(x) * Channels);
        uchar raw[4];
        std::memcpy(raw, &value, 4);
        for (size_t channel = 0; channel < 4; ++channel) {
            const int up = above[size_t(x) * 4 + channel];
            int predicted = left[channel];
            if constexpr (Filter == 3) {
                predicted = (left[channel] + up) >> 1;
            } else if constexpr (Filter == 4) {
                const int estimate = left[channel] + up - corner[channel];
                const int a = std::abs(estimate - left[channel]);
                const int b = std::abs(estimate - up);
                const int c = std::abs(estimate - corner[channel]);
                predicted = a <= b && a <= c ? left[channel] : b <= c ? up : corner[channel];
                corner[channel] = uchar(up);
            }
            left[channel] = uchar(raw[channel] + predicted);
        }
        quint32 result = 0;
        std::memcpy(&result, left, 4);
        storePixel(output + size_t(x) * 4, finished<Channels>(result));
    }
#endif
}

template <int Channels>
bool undoFilters(uchar* buffer, size_t filteredOffset, int width, int height,
                 const std::atomic_bool* cancelled)
{
    const size_t rowBytes = size_t(width) * Channels;
    const size_t outputBytes = size_t(width) * 4;
    const std::vector<uchar> blank(outputBytes + kPadding);
    const uchar* above = blank.data();
    for (int y = 0; y < height; ++y) {
        if ((y & 63) == 0 && stopped(cancelled)) {
            return false;
        }
        const uchar* const filtered = buffer + filteredOffset + size_t(y) * (rowBytes + 1);
        const uchar filter = filtered[0];
        uchar* const output = buffer + size_t(y) * outputBytes;
        switch (filter) {
        case 0:
            decodePlainRow<Channels>(filtered + 1, output, nullptr, width);
            break;
        case 1:
            decodePredictedRow<Channels, 1>(filtered + 1, output, above, width);
            break;
        case 2:
            decodePlainRow<Channels>(filtered + 1, output, above, width);
            break;
        case 3:
            decodePredictedRow<Channels, 3>(filtered + 1, output, above, width);
            break;
        case 4:
            decodePredictedRow<Channels, 4>(filtered + 1, output, above, width);
            break;
        default:
            return false;
        }
        above = output;
    }
    return true;
}
} // namespace

QImage readFastPng(const QString& path, quint64 maximumPixels, const std::atomic_bool* cancelled)
{
#if Q_BYTE_ORDER != Q_LITTLE_ENDIAN
    Q_UNUSED(path);
    Q_UNUSED(maximumPixels);
    Q_UNUSED(cancelled);
    return {};
#else
    QFile file(path);
    Png png;
    if (stopped(cancelled) || !file.open(QIODevice::ReadOnly) ||
        !readChunks(file, maximumPixels, cancelled, png)) {
        return {};
    }
    const size_t rowBytes = size_t(png.width) * size_t(png.channels);
    const size_t filteredBytes = (rowBytes + 1) * size_t(png.height);
    const size_t pixelBytes = size_t(png.width) * 4 * size_t(png.height);
    const size_t bufferBytes = std::max(pixelBytes, filteredBytes);
    const int allocationMiB = QImageReader::allocationLimit();
    if (bufferBytes > size_t(std::numeric_limits<int>::max()) ||
        (allocationMiB > 0 && pixelBytes > size_t(allocationMiB) * 1024 * 1024)) {
        return {};
    }
    std::unique_ptr<uchar, decltype(&std::free)> buffer(
        static_cast<uchar*>(std::malloc(bufferBytes + kPadding)), &std::free);
    std::unique_ptr<libdeflate_decompressor, decltype(&libdeflate_free_decompressor)> decoder(
        libdeflate_alloc_decompressor(), &libdeflate_free_decompressor);
    if (!buffer || !decoder) {
        return {};
    }
    const size_t filteredOffset = bufferBytes - filteredBytes;
    size_t consumed = 0;
    size_t produced = 0;
    // Checks the stream's own checksum. Anything unusual is left to Qt's reader.
    if (libdeflate_zlib_decompress_ex(decoder.get(), png.compressed.get(), png.compressedBytes,
                                      buffer.get() + filteredOffset, filteredBytes, &consumed,
                                      &produced) != LIBDEFLATE_SUCCESS ||
        produced != filteredBytes || consumed != png.compressedBytes || stopped(cancelled)) {
        return {};
    }
    png.compressed.reset();
    const bool complete =
        png.channels == 3
            ? undoFilters<3>(buffer.get(), filteredOffset, png.width, png.height, cancelled)
            : undoFilters<4>(buffer.get(), filteredOffset, png.width, png.height, cancelled);
    if (!complete) {
        return {};
    }
    QImage image(
        buffer.get(), png.width, png.height, qsizetype(png.width) * 4,
        png.channels == 3 ? QImage::Format_RGB32 : QImage::Format_ARGB32,
        [](void* memory) { std::free(memory); }, buffer.get());
    if (image.isNull()) {
        return {};
    }
    buffer.release();
    image.setColorSpace(QColorSpace(QColorSpace::SRgb));
    return image;
#endif
}

} // namespace Licasa
