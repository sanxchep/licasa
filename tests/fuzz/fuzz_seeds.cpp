#include "fuzz_seeds.h"
#include "fuzz_support.h"

#include <QDir>
#include <QImage>
#include <QImageWriter>

#include <algorithm>

namespace Licasa::Fuzz {
namespace {
QImage pattern(const QSize& size, QImage::Format format)
{
    QImage image(size, QImage::Format_ARGB32);
    for (int y = 0; y < size.height(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < size.width(); ++x) {
            line[x] = qRgba((x * 7) % 256, (y * 11) % 256, ((x + y) * 3) % 256,
                            format == QImage::Format_ARGB32 ? 64 + (x * 5) % 192 : 255);
        }
    }
    return image.convertToFormat(format);
}
} // namespace

bool writeSeedImages(const QString& directory)
{
    ensureApplication();
    if (!QDir().mkpath(directory)) {
        return false;
    }
    const std::pair<const char*, QImage::Format> formats[] = {
        {"rgb", QImage::Format_RGB888},       {"rgba", QImage::Format_ARGB32},
        {"gray", QImage::Format_Grayscale8},  {"gray16", QImage::Format_Grayscale16},
        {"indexed", QImage::Format_Indexed8}, {"mono", QImage::Format_Mono},
        {"rgba64", QImage::Format_RGBA64},    {"rgbx", QImage::Format_RGB32}};
    const QSize sizes[] = {{1, 1}, {17, 9}, {96, 64}};
    int written = 0;
    for (const QByteArray& extension :
         {QByteArrayLiteral("png"), QByteArrayLiteral("jpg"), QByteArrayLiteral("webp"),
          QByteArrayLiteral("tiff"), QByteArrayLiteral("bmp"), QByteArrayLiteral("ppm"),
          QByteArrayLiteral("xpm"), QByteArrayLiteral("ico")}) {
        for (const auto& [name, format] : formats) {
            for (const QSize& size : sizes) {
                for (const int variant : {0, 1}) {
                    const QString path = QStringLiteral("%1/%2-%3x%4-%5.%6")
                                             .arg(directory, QLatin1String(name))
                                             .arg(size.width())
                                             .arg(size.height())
                                             .arg(variant)
                                             .arg(QLatin1String(extension));
                    QImageWriter writer(path, extension);
                    if (variant) {
                        // Lossless WebP, uncompressed TIFF, progressive JPEG.
                        writer.setQuality(100);
                        writer.setCompression(extension == "tiff" ? 1 : 0);
                        writer.setProgressiveScanWrite(true);
                    }
                    if (writer.write(pattern(size, format))) {
                        ++written;
                    }
                }
            }
        }
    }
    return written > 0;
}

} // namespace Licasa::Fuzz
