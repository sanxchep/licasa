#include "fuzz_support.h"
#include "fuzz_targets.h"

#include "imaging/image_decode_contract.h"
#include "plugins/image_plugin_loader.h"

#include <QFile>
#include <QImage>
#include <QImageReader>

#include <algorithm>
#include <atomic>
#include <memory>

// Licasa's Qt image readers, driven the way the application drives them.
// [u8 flags][u8 options][image file]
namespace Licasa::Fuzz {
namespace {
void read(const std::uint8_t* data, std::size_t size, const QString& name, const QByteArray& format)
{
    namespace Contract = ImageDecodeContract;
    ensureApplication();
    if (size < 2) {
        return;
    }
    const std::uint8_t flags = data[0];
    const std::uint8_t options = data[1];
    const QString path = workFile(name, bytesOf(data + 2, size - 2));
    const quint64 budget = options & 0x08 ? 64 : options & 0x01 ? 40'000'000 : 4'000'000;
    static const std::atomic_bool cancelled{true};
    QImageReader reader(path, format);
    // Only the reader named by the target: a mutated input must not fall through to one of
    // Qt's own readers, which know no pixel budget and are not Licasa's code.
    reader.setAutoDetectImageFormat(false);
    Contract::configure(reader, budget, options & 0x04 ? &cancelled : nullptr, flags & 0x02,
                        flags & 0x04, flags & 0x08);
    if (auto* device = reader.device()) {
        if (flags & 0x80) {
            device->setProperty(Contract::retainFullBaseProperty, true);
            device->setProperty(Contract::fullBaseByteLimitProperty,
                                QVariant::fromValue<quint64>(32 * 1024 * 1024));
            device->setProperty(Contract::tiledBaseByteLimitProperty,
                                QVariant::fromValue<quint64>(32 * 1024 * 1024));
        }
        if (options & 0x02) {
            device->setProperty(Contract::scaledDecodePixelBudgetProperty,
                                QVariant::fromValue<quint64>(1'000'000));
        }
        if (flags & 0x10) {
            device->setProperty(Contract::appleLivePhotoExifProbeProperty, true);
        }
    }
    reader.setAutoTransform(flags & 0x40);
    if (!reader.canRead()) {
        return;
    }
    if (flags & 0x10) {
        reader.text(QStringLiteral("LicasaXmpError"));
        reader.text(QStringLiteral("LicasaXmpBase64"));
        reader.text(QStringLiteral("LicasaHeifExifError"));
        reader.text(QStringLiteral("LicasaHeifExifBase64"));
    }
    const QSize source = Contract::rasterSize(reader);
    // An ordinary PNG goes to Qt's reader under the same name. The application refuses an
    // oversized picture before reading it; the other targets also test their own refusal.
    if (format == "png" && !source.isEmpty() && !Contract::allows(source, budget)) {
        return;
    }
    reader.imageFormat();
    reader.transformation();
    quint64 limit = budget;
    if (flags & 0x01 && !source.isEmpty()) {
        const QSize scaled = source.scaled(256, 256, Qt::KeepAspectRatio).expandedTo({1, 1});
        reader.setScaledSize(scaled);
        limit = std::max<quint64>(limit, quint64(scaled.width()) * quint64(scaled.height()));
    }
    const auto check = [limit](const QImage& image) {
        LICASA_FUZZ_CHECK(image.isNull() ||
                          quint64(image.width()) * quint64(image.height()) <= limit);
    };
    if (!(flags & 0x20)) {
        check(Contract::readRaster(reader));
        return;
    }
    reader.supportsAnimation();
    reader.loopCount();
    const int count = reader.imageCount();
    for (int frame = 0; frame < 4; ++frame) {
        const QImage image = Contract::readRaster(reader);
        check(image);
        if (image.isNull()) {
            break;
        }
        reader.nextImageDelay();
        reader.currentImageNumber();
    }
    if (count > 1 && reader.jumpToImage(count - 1)) {
        check(Contract::readRaster(reader));
    }
}
} // namespace

LICASA_FUZZ_TARGET(readerQoi)
{
    read(data, size, QStringLiteral("reader.qoi"), QByteArrayLiteral("qoi"));
    return 0;
}

LICASA_FUZZ_TARGET(readerApng)
{
    read(data, size, QStringLiteral("reader.apng"), QByteArrayLiteral("apng"));
    return 0;
}

LICASA_FUZZ_TARGET(readerJp2)
{
    read(data, size, QStringLiteral("reader.jp2"), QByteArrayLiteral("jp2"));
    return 0;
}

LICASA_FUZZ_TARGET(readerHeif)
{
    read(data, size, QStringLiteral("reader.heic"), QByteArrayLiteral("heic"));
    return 0;
}

LICASA_FUZZ_TARGET(readerJxl)
{
    read(data, size, QStringLiteral("reader.jxl"), QByteArrayLiteral("jxl"));
    return 0;
}

LICASA_FUZZ_TARGET(readerAvif)
{
    read(data, size, QStringLiteral("reader.avif"), QByteArrayLiteral("avif"));
    return 0;
}

// The RAW reader as a decoder worker drives it. Licasa reaches it only through that worker, which
// libFuzzer cannot see into; decodeReply covers what comes back.
LICASA_FUZZ_TARGET(readerRaw)
{
    namespace Contract = ImageDecodeContract;
    ensureApplication();
    if (size < 2) {
        return 0;
    }
    const std::uint8_t flags = data[0];
    const std::uint8_t options = data[1];
    QFile input(workFile(QStringLiteral("reader.dng"), bytesOf(data + 2, size - 2)));
    LICASA_FUZZ_CHECK(input.open(QIODevice::ReadOnly));
    const quint64 budget = options & 0x08 ? 64 : options & 0x01 ? 40'000'000 : 4'000'000;
    static const std::atomic_bool cancelled{true};
    QImageReader settings(&input);
    Contract::configure(settings, budget, options & 0x04 ? &cancelled : nullptr, flags & 0x02,
                        flags & 0x04, flags & 0x08);
    input.setProperty(Contract::sourceSuffixProperty, QStringLiteral("dng"));
    const std::unique_ptr<QImageIOHandler> handler(
        loadImageHandler(QStringLiteral("licasa_raw"), &input, QByteArrayLiteral("dng")));
    if (!handler->canRead()) {
        return 0;
    }
    const QSize source = handler->option(QImageIOHandler::Size).toSize();
    handler->option(QImageIOHandler::Description);
    quint64 limit = budget;
    if (flags & 0x01 && !source.isEmpty()) {
        const QSize scaled = source.scaled(256, 256, Qt::KeepAspectRatio).expandedTo({1, 1});
        handler->setOption(QImageIOHandler::ScaledSize, scaled);
        limit = std::max<quint64>(limit, quint64(scaled.width()) * quint64(scaled.height()));
    }
    QImage image;
    if (handler->read(&image)) {
        LICASA_FUZZ_CHECK(quint64(image.width()) * quint64(image.height()) <= limit);
    }
    return 0;
}

} // namespace Licasa::Fuzz
