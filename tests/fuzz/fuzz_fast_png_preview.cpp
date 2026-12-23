#include "fuzz_support.h"
#include "fuzz_targets.h"

#include "imaging/image_decode_contract.h"

// The preview reader admits only PNGs of 25 megapixels and more, which fuzzing cannot afford.
// Compile it here with that floor removed; every other limit stays.
namespace Licasa::ImageDecodeContract {
inline bool fuzzRasterFullBase(const QSize& size, quint64 maximumPixels,
                               quint64 maximumBytes = maximumDecodedBaseCacheBytes) noexcept
{
    if (size.width() <= 0 || size.height() <= 0) {
        return false;
    }
    const quint64 pixels = quint64(size.width()) * quint64(size.height());
    return pixels <= maximumPixels &&
           pixels <= std::min(maximumBytes, maximumFullBaseHandoffBytes) / 4;
}
} // namespace Licasa::ImageDecodeContract

#define boundedRasterFullBase fuzzRasterFullBase
#include "imaging/fast_png_preview.cpp"
#undef boundedRasterFullBase

namespace Licasa::Fuzz {

// [u8 preview width][u8 preview height][PNG file]
LICASA_FUZZ_TARGET(fastPngPreview)
{
    ensureApplication();
    if (size < 2) {
        return 0;
    }
    constexpr quint64 maximumPixels = 4'000'000;
    constexpr qsizetype maximumBytes = 32 * 1024 * 1024;
    const QSize preview(1 + data[0] * 4, 1 + data[1] * 4);
    const QString path = workFile(QStringLiteral("preview.png"), bytesOf(data + 2, size - 2));
    fastPngBaseEligible(path, maximumPixels);
    const FastPngPreview result =
        readFastPngPreview(path, preview, maximumPixels, maximumBytes, nullptr);
    LICASA_FUZZ_CHECK(result.preview.isNull() || result.preview.size() == preview);
    LICASA_FUZZ_CHECK(quint64(result.fullBase.width()) * quint64(result.fullBase.height()) <=
                      maximumPixels);
    const QImage nearby =
        readFastPngNearbyPreview(path, preview, maximumPixels, maximumBytes, nullptr);
    LICASA_FUZZ_CHECK(nearby.isNull() || nearby.size() == preview);
    return 0;
}

} // namespace Licasa::Fuzz
