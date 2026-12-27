// Stills read by the project's own readers: input safety, pixels and budgets.

#include "tst_async_image_provider.h"

#include "app/application_settings.h"
#include "imaging/async_image_provider.h"
#include "imaging/fast_xpm_decode.h"
#include "imaging/image_resource_policy.h"

#include <QColorSpace>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QQuickTextureFactory>
#include <QRegularExpression>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>

#include <atomic>
#include <cmath>
#include <memory>
#include <vector>

#ifdef LICASA_HAVE_FAST_SVGZ_INPUT
#include "imaging/fast_svgz_input.h"
#include <QBuffer>
#include <libdeflate.h>
#endif
#ifdef LICASA_HAVE_FAST_TIFF_PREVIEW
#include "imaging/fast_tiff_preview.h"
#include <tiffio.h>
#endif
#ifdef LICASA_HAVE_FAST_PNG_PREVIEW
#include "imaging/fast_png_preview.h"
#include "png_preview_fixture.h"
#endif
#ifdef LICASA_HAVE_FAST_WEBP_PREVIEW
#include "imaging/fast_webp_preview.h"
#endif

#ifdef LICASA_HAVE_FAST_SVGZ_INPUT
void AsyncImageProviderTest::svgzInputKeepsExactBytesAndNativeRendering()
{
    QTemporaryDir images;
    QImage external(19, 13, QImage::Format_ARGB32);
    external.fill(QColor(70, 110, 210, 150));
    const QString png = images.filePath("external.png");
    QVERIFY(external.save(png));
    const QList<QByteArray> documents = {
        QByteArray("<svg xmlns='http://www.w3.org/2000/svg' width='73' height='51'>"
                   "<defs><linearGradient id='g'><stop stop-color='#123456'/>"
                   "<stop offset='1' stop-color='#abcdef' stop-opacity='.4'/></linearGradient>"
                   "</defs><rect x='3' y='5' width='61' height='37' fill='url(#g)'/>"
                   "<circle cx='30' cy='20' r='11' fill='red' opacity='.3'/></svg>"),
        QByteArray(
            "<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink'"
            " width='73' height='51'><image x='4' y='7' width='38' height='26' xlink:href='") +
            QUrl::fromLocalFile(png).toEncoded() + "'/></svg>"};
    const QString path = images.filePath("native.svgz");
    for (const auto& document : documents) {
        std::unique_ptr<libdeflate_compressor, decltype(&libdeflate_free_compressor)> compressor(
            libdeflate_alloc_compressor(1), &libdeflate_free_compressor);
        QVERIFY(compressor);
        QByteArray gzip(
            qsizetype(libdeflate_gzip_compress_bound(compressor.get(), size_t(document.size()))),
            Qt::Uninitialized);
        const size_t length =
            libdeflate_gzip_compress(compressor.get(), document.constData(),
                                     size_t(document.size()), gzip.data(), size_t(gzip.size()));
        QVERIFY(length > 0);
        gzip.resize(qsizetype(length));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(gzip), gzip.size());
        file.close();
        const QByteArray decoded = Licasa::readFastSvgzInput(path, 1'000'000, nullptr);
        QCOMPARE(decoded, document);
        QImageReader original(path);
        const QImage expected = original.read();
        QVERIFY(!expected.isNull());
        QBuffer input;
        input.setData(decoded);
        QVERIFY(input.open(QIODevice::ReadOnly));
        QImageReader optimized(&input, "svg");
        const QImage actual = optimized.read();
        QCOMPARE(actual, expected);
    }
}

void AsyncImageProviderTest::svgzInputRejectsBoundsCancellationAndNonExactGzip()
{
    QTemporaryDir images;
    const QByteArray document = "<svg xmlns='http://www.w3.org/2000/svg' width='31' height='29'/>";
    std::unique_ptr<libdeflate_compressor, decltype(&libdeflate_free_compressor)> compressor(
        libdeflate_alloc_compressor(1), &libdeflate_free_compressor);
    QVERIFY(compressor);
    QByteArray gzip(
        qsizetype(libdeflate_gzip_compress_bound(compressor.get(), size_t(document.size()))),
        Qt::Uninitialized);
    const size_t length =
        libdeflate_gzip_compress(compressor.get(), document.constData(), size_t(document.size()),
                                 gzip.data(), size_t(gzip.size()));
    QVERIFY(length > 0);
    gzip.resize(qsizetype(length));
    const QString path = images.filePath("bounded.svgz");
    const auto save = [&](const QByteArray& bytes) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    };
    QVERIFY(save(gzip));
    QVERIFY(Licasa::readFastSvgzInput(path, 0, nullptr).isNull());
    QVERIFY(Licasa::readFastSvgzInput(path, quint64(document.size() - 1), nullptr).isNull());
    std::atomic_bool cancelled{true};
    QVERIFY(Licasa::readFastSvgzInput(path, 1'000'000, &cancelled).isNull());
    QByteArray corrupt = gzip;
    corrupt[corrupt.size() - 8] ^= 1;
    QVERIFY(save(corrupt));
    QVERIFY(Licasa::readFastSvgzInput(path, 1'000'000, nullptr).isNull());
    QVERIFY(save(gzip.chopped(2)));
    QVERIFY(Licasa::readFastSvgzInput(path, 1'000'000, nullptr).isNull());
    QVERIFY(save(gzip + gzip));
    QVERIFY(Licasa::readFastSvgzInput(path, 1'000'000, nullptr).isNull());
    QVERIFY(save(gzip + QByteArrayLiteral("trailing")));
    QVERIFY(Licasa::readFastSvgzInput(path, 1'000'000, nullptr).isNull());
    corrupt = gzip;
    qToLittleEndian<quint32>(0xffffffffU, corrupt.data() + corrupt.size() - 4);
    QVERIFY(save(corrupt));
    QVERIFY(Licasa::readFastSvgzInput(path, quint64(-1), nullptr).isNull());
    QFile oversized(path);
    QVERIFY(oversized.open(QIODevice::ReadWrite));
    QVERIFY(oversized.resize(513LL * 1024 * 1024));
    oversized.close();
    QVERIFY(Licasa::readFastSvgzInput(path, 1'000'000, nullptr).isNull());
}
#endif

void AsyncImageProviderTest::plainXpmMatchesNativePixelsAndRejectsMalformedOrOverBudgetInput()
{
    QTemporaryDir images;
    const QString path = images.filePath("plain.xpm");
    const QList<QByteArray> documents = {
        "/* XPM */\nstatic const char *x[]={\n\"5 2 3 1\",\n\"a c #123456\",\"b c #fedcba\",\" "
        " c None\",\n\"ab ab\",\"b aba\"};",
        "/* XPM */\nstatic const char *x[]={\"3 2 2 2\",/*palette*/\"aa c #123456\",\"bb c "
        "#fedcba\",\"aabbaa\",\"bbaabb\"};"};
    for (const auto& document : documents) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(document), document.size());
        file.close();
        const QImage actual = Licasa::readFastXpm(path, 100, 400, nullptr);
        QVERIFY(!actual.isNull());
        const QImage expected = QImageReader(path).read().convertToFormat(actual.format());
        QCOMPARE(actual.size(), expected.size());
        for (int y = 0; y < actual.height(); ++y) {
            for (int x = 0; x < actual.width(); ++x) {
                QCOMPARE(actual.pixel(x, y), expected.pixel(x, y));
            }
        }
        QVERIFY(Licasa::readFastXpm(path, 1, 400, nullptr).isNull());
        QVERIFY(Licasa::readFastXpm(path, 100, 4, nullptr).isNull());
        std::atomic_bool cancelled{true};
        QVERIFY(Licasa::readFastXpm(path, 100, 400, &cancelled).isNull());
    }
    for (const QByteArray& document :
         {QByteArray("/* XPM */\nstatic char*x[]={\"3 1 1 1\",\"a c #123456\",\"aab\"};"),
          QByteArray("/* XPM */\nstatic char*x[]={\"3 2 1 1\",\"a c #123456\",\"aaa\"};"),
          QByteArray("/* XPM */\nstatic char*x[]={\"3 1 1 1\",\"a c red\",\"aaa\"};"),
          QByteArray(
              "/* XPM */\nstatic char*x[]={\"2147483647 2147483647 1 1\",\"a c #123456\"};")}) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(document), document.size());
        file.close();
        QVERIFY(Licasa::readFastXpm(path, 100, 400, nullptr).isNull());
    }
}

#ifdef LICASA_HAVE_FAST_WEBP_PREVIEW
void AsyncImageProviderTest::webpBaseEligibilityRejectsExtendedAndOversizedInput()
{
    QTemporaryDir images;
    const QString path = images.filePath(QStringLiteral("sparse.webp"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadWrite));
    QVERIFY(file.resize(17 * 1024 * 1024));
    QByteArray header = QByteArrayLiteral("RIFF0000WEBPVP8 0000");
    qToLittleEndian<quint32>(quint32(file.size() - 8), header.data() + 4);
    qToLittleEndian<quint32>(quint32(file.size() - 20), header.data() + 16);
    QCOMPARE(file.write(header), header.size());
    QVERIFY(file.flush());
    QVERIFY(Licasa::fastWebpBaseEligible(path));
    QVERIFY(file.seek(12));
    QCOMPARE(file.write("VP8X", 4), 4);
    QVERIFY(file.flush());
    QVERIFY(!Licasa::fastWebpBaseEligible(path));
    QVERIFY(file.resize(513LL * 1024 * 1024));
    QVERIFY(!Licasa::fastWebpBaseEligible(path));
}

void AsyncImageProviderTest::simpleWebpPreviewUsesBoundedBufferAndRejectsCancellation()
{
    QTemporaryDir images;
    QVERIFY(images.isValid());
    const QString path = images.filePath(QStringLiteral("large.webp"));
    QImage source(2400, 1600, QImage::Format_RGB32);
    QVERIFY(!source.isNull());
    source.fill(QColor(35, 80, 140));
    QImageWriter writer(path, "webp");
    writer.setQuality(95);
    QVERIFY2(writer.write(source), qPrintable(writer.errorString()));

    std::atomic_bool cancelled{false};
    const QImage preview =
        Licasa::readFastWebpPreview(path, QSize(600, 400), 4'000'000, 1'000'000, &cancelled);
    QCOMPARE(preview.size(), QSize(600, 400));
    QVERIFY(preview.sizeInBytes() <= 1'000'000);
    const QColor pixel = preview.pixelColor(300, 200);
    QVERIFY(qAbs(pixel.red() - 35) <= 5);
    QVERIFY(qAbs(pixel.green() - 80) <= 5);
    QVERIFY(qAbs(pixel.blue() - 140) <= 5);
    QVERIFY(Licasa::readFastWebpPreview(path, QSize(600, 400), 3'000'000, 1'000'000, &cancelled)
                .isNull());
    cancelled.store(true);
    QVERIFY(Licasa::readFastWebpPreview(path, QSize(600, 400), 4'000'000, 1'000'000, &cancelled)
                .isNull());
}

void AsyncImageProviderTest::fullWebpMatchesQtAndCanStop()
{
    QTemporaryDir images;
    const QString path = images.filePath(QStringLiteral("photo.webp"));
    QImage source(1801, 1203, QImage::Format_RGB32);
    for (int y = 0; y < source.height(); ++y) {
        for (int x = 0; x < source.width(); ++x) {
            source.setPixel(x, y, qRgb((x * 7 + y) & 255, (x ^ y) & 255, (x * y / 64) & 255));
        }
    }
    for (const int quality : {60, 95, 100}) {
        QImageWriter writer(path, "webp");
        writer.setQuality(quality);
        QVERIFY2(writer.write(source), qPrintable(writer.errorString()));
        const QImage expected = QImageReader(path).read();
        std::atomic_bool cancelled{false};
        const QImage actual = Licasa::readFastWebpFull(path, 4'000'000, &cancelled);
        QCOMPARE(actual.format(), expected.format());
        QCOMPARE(actual, expected);
        QVERIFY(Licasa::readFastWebpFull(path, 2'000'000, &cancelled).isNull());
        cancelled.store(true);
        QVERIFY(Licasa::readFastWebpFull(path, 4'000'000, &cancelled).isNull());
    }
    std::atomic_bool running{false};
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadWrite));
    const QByteArray whole = file.readAll();
    // Every truncation is refused; the caller then keeps Qt's reader and error.
    for (const int kept : {0, 11, 12, 20, 400, int(whole.size()) / 2, int(whole.size()) - 1}) {
        QVERIFY(file.resize(0) && file.seek(0) && file.write(whole.left(kept)) == kept &&
                file.flush());
        QVERIFY2(Licasa::readFastWebpFull(path, 4'000'000, &running).isNull(),
                 qPrintable(QString::number(kept)));
    }
    source = source.convertToFormat(QImage::Format_ARGB32);
    source.setPixel(5, 5, qRgba(10, 20, 30, 40));
    file.close();
    QVERIFY(source.save(path, "webp", 90));
    QVERIFY(Licasa::readFastWebpFull(path, 4'000'000, &running).isNull());
}
#endif

#ifdef LICASA_HAVE_FAST_TIFF_PREVIEW
void AsyncImageProviderTest::largeGrayTiffPreviewStaysBoundedAndCancelable()
{
    QTemporaryDir images;
    QVERIFY(images.isValid());
    const QString path = images.filePath(QStringLiteral("large-gray.tif"));
    const QByteArray encodedPath = QFile::encodeName(path);
    TIFF* tiff = TIFFOpen(encodedPath.constData(), "w");
    QVERIFY(tiff != nullptr);
    constexpr uint32_t width = 2048;
    constexpr uint32_t height = 1536;
    TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, width);
    TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, height);
    TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, 16);
    TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, 1);
    TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
    TIFFSetField(tiff, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
    TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, 3);
    TIFFSetField(tiff, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
    std::vector<quint16> row(width);
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            row[x] = quint16(((x * 13 + y * 7) & 255) * 257);
        }
        QCOMPARE(TIFFWriteScanline(tiff, row.data(), y), 1);
    }
    TIFFClose(tiff);

    std::atomic_bool cancelled{false};
    const QImage preview =
        Licasa::readFastTiffPreview(path, QSize(1200, 900), 100000, 100000, &cancelled);
    QVERIFY(!preview.isNull());
    QCOMPARE(preview.format(), QImage::Format_Grayscale8);
    QVERIFY(preview.sizeInBytes() <= 100000);
    const int x = preview.width() / 2;
    const int y = preview.height() / 2;
    const int sourceX = int(quint64(x) * width / quint64(preview.width()));
    const int sourceY = int(quint64(y) * height / quint64(preview.height()));
    QCOMPARE(preview.pixelColor(x, y).red(), (sourceX * 13 + sourceY * 7) & 255);

    cancelled.store(true);
    QVERIFY(
        Licasa::readFastTiffPreview(path, QSize(1200, 900), 100000, 100000, &cancelled).isNull());
}

void AsyncImageProviderTest::deflateRgbTiffPreviewKeepsPixelsAndBudget()
{
    QTemporaryDir images;
    QVERIFY(images.isValid());
    constexpr uint32_t width = 1024;
    constexpr uint32_t height = 768;
    for (const uint16_t samples : {uint16_t(3), uint16_t(4)}) {
        const QString path = images.filePath(QStringLiteral("rgb-%1.tif").arg(samples));
        TIFF* tiff = TIFFOpen(QFile::encodeName(path).constData(), "w");
        QVERIFY(tiff != nullptr);
        TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, width);
        TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, height);
        TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, 8);
        TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, samples);
        TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
        TIFFSetField(tiff, TIFFTAG_COMPRESSION, COMPRESSION_ADOBE_DEFLATE);
        if (samples == 3) {
            TIFFSetField(tiff, TIFFTAG_PREDICTOR, 2);
        }
        TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, 3);
        TIFFSetField(tiff, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
        if (samples == 4) {
            uint16_t extra = EXTRASAMPLE_UNASSALPHA;
            TIFFSetField(tiff, TIFFTAG_EXTRASAMPLES, 1, &extra);
        }
        std::vector<uchar> row(size_t(width) * samples);
        for (uint32_t y = 0; y < height; ++y) {
            for (uint32_t x = 0; x < width; ++x) {
                row[size_t(x) * samples] = uchar(x % 256);
                row[size_t(x) * samples + 1] = uchar(y % 256);
                row[size_t(x) * samples + 2] = uchar((x + y) % 256);
                if (samples == 4) {
                    row[size_t(x) * samples + 3] = uchar((x * 3 + y) % 256);
                }
            }
            QCOMPARE(TIFFWriteScanline(tiff, row.data(), y), 1);
        }
        TIFFClose(tiff);

        std::atomic_bool cancelled{false};
        const QImage preview =
            Licasa::readFastTiffPreview(path, QSize(320, 240), 80000, 320000, &cancelled);
        QVERIFY(!preview.isNull());
        QCOMPARE(preview.size(), QSize(320, 240));
        QVERIFY(preview.sizeInBytes() <= 320000);
        for (const QPoint point : {QPoint(0, 0), QPoint(159, 119), QPoint(319, 239)}) {
            const int sourceX = int(quint64(point.x()) * width / quint64(preview.width()));
            const int sourceY = int(quint64(point.y()) * height / quint64(preview.height()));
            const QColor color = preview.pixelColor(point);
            QCOMPARE(color.red(), sourceX % 256);
            QCOMPARE(color.green(), sourceY % 256);
            QCOMPARE(color.blue(), (sourceX + sourceY) % 256);
            QCOMPARE(color.alpha(), samples == 4 ? (sourceX * 3 + sourceY) % 256 : 255);
        }
        cancelled.store(true);
        QVERIFY(
            Licasa::readFastTiffPreview(path, QSize(320, 240), 80000, 320000, &cancelled).isNull());
    }
}
#endif

void AsyncImageProviderTest::ordinaryPnmPreviewPreservesFullDetail_data()
{
    QTest::addColumn<bool>("binary");
    QTest::addColumn<QString>("suffix");
    QTest::newRow("p6-ppm") << true << QStringLiteral("ppm");
    QTest::newRow("p6-pnm") << true << QStringLiteral("pnm");
    QTest::newRow("p3-fallback") << false << QStringLiteral("ppm");
}

void AsyncImageProviderTest::ordinaryPnmPreviewPreservesFullDetail()
{
    QFETCH(bool, binary);
    QFETCH(QString, suffix);
    QTemporaryDir settings;
    QTemporaryDir images;
    QVERIFY(settings.isValid());
    QVERIFY(images.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    Licasa::ViewerPreferences preferences;
    Licasa::ImageResourcePolicy policy(preferences);
    Licasa::AsyncImageProvider provider(policy);
    const QString path = images.filePath(QStringLiteral("ordinary.") + suffix);
    const QSize sourceSize(21, 15);
    const QSize target(7, 5);
    QImage source(sourceSize, QImage::Format_RGB32);
    QByteArray bytes = binary ? QByteArray("P6\n21 15\n255\n") : QByteArray("P3\n21 15\n255\n");
    for (int y = 0; y < source.height(); ++y) {
        for (int x = 0; x < source.width(); ++x) {
            const QColor color((x * 17 + y * 31) & 255, (x * 37 + y * 13) & 255,
                               (x * 7 + y * 43) & 255);
            source.setPixelColor(x, y, color);
            for (const int channel : {color.red(), color.green(), color.blue()}) {
                if (binary) {
                    bytes.append(char(channel));
                } else {
                    bytes += QByteArray::number(channel) + ' ';
                }
            }
        }
    }
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(bytes), bytes.size());
    file.close();

    QImage expected;
    if (binary) {
        // Each target pixel covers exactly nine source pixels. Sum the
        // original RGB values directly, independently of helper spans and
        // row accumulators, to establish the displayed area-filter result.
        expected = QImage(target, QImage::Format_RGB32);
        for (int y = 0; y < target.height(); ++y) {
            for (int x = 0; x < target.width(); ++x) {
                int red = 0;
                int green = 0;
                int blue = 0;
                for (int dy = 0; dy < 3; ++dy) {
                    for (int dx = 0; dx < 3; ++dx) {
                        const QColor color = source.pixelColor(x * 3 + dx, y * 3 + dy);
                        red += color.red();
                        green += color.green();
                        blue += color.blue();
                    }
                }
                expected.setPixelColor(x, y,
                                       QColor((red + 4) / 9, (green + 4) / 9, (blue + 4) / 9));
            }
        }
    } else {
        QImageReader fallback(path);
        fallback.setAutoTransform(true);
        fallback.setScaledSize(target);
        expected = fallback.read();
        QVERIFY(!expected.isNull());
    }
    const QString base = QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
    if (!expected.colorSpace().isValid()) {
        expected.setColorSpace(QColorSpace(QColorSpace::SRgb));
    }
    if (binary) {
        QTest::ignoreMessage(QtInfoMsg,
                             QRegularExpression(QStringLiteral("^\\[Licasa\\] Fast PNM preview:")));
    }
    std::unique_ptr<QQuickImageResponse> preview(
        provider.requestImageResponse(base + QStringLiteral("?licasa_stage=preview&cm=0"), target));
    provider.waitForPendingWork();
    QVERIFY2(preview->errorString().isEmpty(), qPrintable(preview->errorString()));
    std::unique_ptr<QQuickTextureFactory> previewTexture(preview->textureFactory());
    QVERIFY(previewTexture);
    QCOMPARE(previewTexture->image(), expected.convertToFormat(previewTexture->image().format()));
    QVERIFY(!provider.hasDecodedFullBase(QUrl::fromLocalFile(path)));

    QImageReader fullReader(path);
    fullReader.setAutoTransform(true);
    QImage fullReference = fullReader.read();
    QVERIFY(!fullReference.isNull());
    if (!fullReference.colorSpace().isValid()) {
        fullReference.setColorSpace(QColorSpace(QColorSpace::SRgb));
    }
    std::unique_ptr<QQuickImageResponse> full(
        provider.requestImageResponse(base + QStringLiteral("?licasa_stage=full&cm=0"), QSize()));
    provider.waitForPendingWork();
    QVERIFY2(full->errorString().isEmpty(), qPrintable(full->errorString()));
    std::unique_ptr<QQuickTextureFactory> fullTexture(full->textureFactory());
    QVERIFY(fullTexture);
    QCOMPARE(fullTexture->image(), fullReference.convertToFormat(fullTexture->image().format()));
    QCOMPARE(fullTexture->image().size(), sourceSize);
}

// When full detail follows, Qt's read is two to three times faster than the
// streaming filter, and full detail takes its raster: the file is read once.
void AsyncImageProviderTest::pnmPreviewBeforeFullDetailReadsTheFileOnce()
{
    QTemporaryDir settings;
    QTemporaryDir images;
    QVERIFY(settings.isValid());
    QVERIFY(images.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    Licasa::ViewerPreferences preferences;
    Licasa::ImageResourcePolicy policy(preferences);
    Licasa::AsyncImageProvider provider(policy);
    const QString path = images.filePath(QStringLiteral("follows.ppm"));
    const QSize sourceSize(1200, 800);
    const QSize target(600, 400);
    QByteArray bytes("P6\n1200 800\n255\n");
    for (int y = 0; y < sourceSize.height(); ++y) {
        for (int x = 0; x < sourceSize.width(); ++x) {
            bytes.append(char((x * 17 + y * 31) & 255));
            bytes.append(char((x * 37 + y * 13) & 255));
            bytes.append(char((x * 7 + y * 43) & 255));
        }
    }
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(bytes), bytes.size());
    file.close();
    QImageReader reader(path);
    const QImage whole = reader.read().convertToFormat(QImage::Format_RGB32);
    QVERIFY(!whole.isNull());
    const auto same = [](QImage one, QImage two) {
        one = one.convertToFormat(QImage::Format_RGB32);
        two = two.convertToFormat(QImage::Format_RGB32);
        one.setColorSpace(QColorSpace(QColorSpace::SRgb));
        two.setColorSpace(QColorSpace(QColorSpace::SRgb));
        return one == two;
    };

    const QString base = QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
    std::unique_ptr<QQuickImageResponse> preview(provider.requestImageResponse(
        base + QStringLiteral("?licasa_stage=preview&cm=0&licasa_full_follows=1"), target));
    provider.waitForPendingWork();
    QVERIFY2(preview->errorString().isEmpty(), qPrintable(preview->errorString()));
    std::unique_ptr<QQuickTextureFactory> previewTexture(preview->textureFactory());
    QVERIFY(previewTexture);
    QVERIFY(same(previewTexture->image(),
                 whole.scaled(target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)));
    QVERIFY(provider.hasDecodedFullBase(QUrl::fromLocalFile(path)));

    std::unique_ptr<QQuickImageResponse> full(
        provider.requestImageResponse(base + QStringLiteral("?licasa_stage=full&cm=0"), QSize()));
    provider.waitForPendingWork();
    QVERIFY2(full->errorString().isEmpty(), qPrintable(full->errorString()));
    std::unique_ptr<QQuickTextureFactory> fullTexture(full->textureFactory());
    QVERIFY(fullTexture);
    QVERIFY(same(fullTexture->image(), whole));
}

void AsyncImageProviderTest::largePngPreviewReusesItsDecodedFullBase()
{
    QTemporaryDir settings;
    QTemporaryDir images;
    QVERIFY(settings.isValid());
    QVERIFY(images.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    Licasa::ViewerPreferences preferences;
    preferences.setMaximumImageMegapixels(40);
    Licasa::ImageResourcePolicy policy(preferences);
    Licasa::AsyncImageProvider provider(policy);
    const QString path = images.filePath(QStringLiteral("large.png"));
    const QUrl url = QUrl::fromLocalFile(path);
#ifdef LICASA_HAVE_FAST_PNG_PREVIEW
    QVERIFY(LicasaTest::writePlainLargePng(path, true));
    QVERIFY(Licasa::fastPngBaseEligible(path, policy.maximumImagePixels()));
    std::atomic_bool cancelled{false};
    const auto direct = Licasa::readFastPngPreview(
        path, QSize(1000, 1000), policy.maximumImagePixels(), 8 * 1024 * 1024, &cancelled);
    QCOMPARE(direct.fullBase.format(), QImage::Format_ARGB32);
    QCOMPARE(direct.fullBase.pixelColor(2500, 2500), QColor(210, 40, 90, 120));
    QVERIFY(direct.fullBase.colorSpace() == QColorSpace(QColorSpace::SRgb));
#else
    QImage source(5000, 5000, QImage::Format_ARGB32);
    QVERIFY(!source.isNull());
    source.fill(QColor(30, 80, 140));
    source.setPixelColor(2500, 2500, QColor(210, 40, 90, 120));
    QVERIFY(source.save(path));
    source = {};
#endif

    const QString base = QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
    QVERIFY(!provider.hasDecodedFullBase(url));
    std::unique_ptr<QQuickImageResponse> preview(provider.requestImageResponse(
        base + QStringLiteral("?licasa_stage=preview"), QSize(1200, 1200)));
    provider.waitForPendingWork();
    QVERIFY(preview->errorString().isEmpty());
    std::unique_ptr<QQuickTextureFactory> previewTexture(preview->textureFactory());
    QVERIFY(previewTexture != nullptr);
    QCOMPARE(previewTexture->image().size(), QSize(1200, 1200));
    QVERIFY(provider.hasDecodedFullBase(url));
    const quint64 hitsBeforeFull = provider.decodedBaseCacheHitCount();

    std::unique_ptr<QQuickImageResponse> full(
        provider.requestImageResponse(base + QStringLiteral("?licasa_stage=full"), QSize()));
    provider.waitForPendingWork();
    QVERIFY(full->errorString().isEmpty());
    std::unique_ptr<QQuickTextureFactory> fullTexture(full->textureFactory());
    QVERIFY(fullTexture != nullptr);
    QCOMPARE(fullTexture->image().size(), QSize(5000, 5000));
    const QColor displayed = fullTexture->image().pixelColor(2500, 2500);
    QCOMPARE(displayed.red(), 210);
    QCOMPARE(displayed.green(), 40);
    QVERIFY(std::abs(displayed.blue() - 90) <= 1);
    QCOMPARE(displayed.alpha(), 120);
    QVERIFY(provider.decodedBaseCacheHitCount() > hitsBeforeFull);
    provider.releasePictureResources();
    provider.waitForPendingWork();
    QVERIFY(!provider.hasDecodedFullBase(url));
}

#ifdef LICASA_HAVE_FAST_PNG_PREVIEW
void AsyncImageProviderTest::truncatedFastPngReleasesPartialRasters()
{
    QTemporaryDir images;
    QVERIFY(images.isValid());
    const QString path = images.filePath(QStringLiteral("truncated.png"));
    QVERIFY(LicasaTest::writePlainLargePng(path, false));
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadWrite));
    QVERIFY(file.resize(file.size() / 2));
    file.close();
    std::atomic_bool cancelled{false};
    // Exercise errors after raster allocation in both reader modes. Leak
    // detection must see every partial full raster and scratch row released.
    for (int attempt = 0; attempt < 3; ++attempt) {
        const auto full = Licasa::readFastPngPreview(path, QSize(128, 128), 40000000,
                                                     8 * 1024 * 1024, &cancelled);
        QVERIFY(full.preview.isNull());
        QVERIFY(full.fullBase.isNull());
        QVERIFY(Licasa::readFastPngNearbyPreview(path, QSize(128, 128), 40000000, 8 * 1024 * 1024,
                                                 &cancelled)
                    .isNull());
    }
}

void AsyncImageProviderTest::fastPngRgbPreviewRespectsPixelsAndCancellation()
{
    QTemporaryDir images;
    QVERIFY(images.isValid());
    const QString path = images.filePath(QStringLiteral("rgb.png"));
    QVERIFY(LicasaTest::writePlainLargePng(path, false));
    QVERIFY(Licasa::fastPngBaseEligible(path, 40000000));
    std::atomic_bool cancelled{false};
    const auto decoded =
        Licasa::readFastPngPreview(path, QSize(1000, 1000), 40000000, 8 * 1024 * 1024, &cancelled);
    QCOMPARE(decoded.preview.size(), QSize(1000, 1000));
    QCOMPARE(decoded.fullBase.size(), QSize(5000, 5000));
    QCOMPARE(decoded.preview.format(), QImage::Format_RGB32);
    QCOMPARE(decoded.fullBase.format(), QImage::Format_RGB32);
    QCOMPARE(decoded.preview.pixelColor(500, 500), QColor(210, 40, 90));
    QCOMPARE(decoded.fullBase.pixelColor(2500, 2500), QColor(210, 40, 90));
    const QImage nearby = Licasa::readFastPngNearbyPreview(path, QSize(1000, 1000), 40000000,
                                                           8 * 1024 * 1024, &cancelled);
    QCOMPARE(nearby.size(), QSize(1000, 1000));
    QCOMPARE(nearby.pixelColor(500, 500), QColor(210, 40, 90));
    cancelled.store(true);
    QVERIFY(Licasa::readFastPngNearbyPreview(path, QSize(1000, 1000), 40000000, 8 * 1024 * 1024,
                                             &cancelled)
                .isNull());
    QVERIFY(
        Licasa::readFastPngPreview(path, QSize(1000, 1000), 40000000, 8 * 1024 * 1024, &cancelled)
            .preview.isNull());
    cancelled.store(false);
    QVERIFY(Licasa::readFastPngPreview(path, QSize(1000, 1000), 40000000, 1000, &cancelled)
                .preview.isNull());
    QFile truncated(path);
    QVERIFY(truncated.open(QIODevice::ReadWrite));
    QVERIFY(truncated.resize(truncated.size() / 2));
    truncated.close();
    QVERIFY(
        Licasa::readFastPngPreview(path, QSize(1000, 1000), 40000000, 8 * 1024 * 1024, &cancelled)
            .preview.isNull());
}
#endif
