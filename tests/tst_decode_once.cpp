#include "app/application_settings.h"
#include "imaging/async_image_provider.h"
#include "imaging/image_resource_policy.h"
#ifdef LICASA_HAVE_FAST_PNG_DECODE
#include "imaging/fast_png_decode.h"
#endif
#ifdef LICASA_EARLY_PROGRESSIVE_JPEG
#include "imaging/progressive_jpeg_preview.h"
#endif
#ifdef LICASA_HAVE_FAST_PNG_PREVIEW
#include "png_preview_fixture.h"
#endif

#include <QColorSpace>
#include <QCoreApplication>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QQuickTextureFactory>
#include <QSemaphore>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

// One decode serves the preview and the full-detail request which follows it.
class DecodeOnceTest final : public QObject {
    Q_OBJECT

    // EXIF orientation 6, which Qt's writer does not produce.
    static void addQuarterTurn(const QString& path)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadWrite));
        const QByteArray exif = QByteArray::fromHex(
            "ffe1002245786966000049492a0008000000010012010300010000000600000000000000");
        const QByteArray encoded = file.readAll();
        QVERIFY(file.resize(0) && file.seek(0));
        QVERIFY(file.write(encoded.left(2) + exif + encoded.mid(2)) > encoded.size());
        file.close();
        QCOMPARE(int(QImageReader(path).transformation()),
                 int(QImageIOHandler::TransformationRotate90));
    }

  private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName(QStringLiteral("LicasaDecodeOnceTests"));
    }

    // Readers which decode every pixel for a scaled preview hand that raster to
    // the full request which follows. Others keep their cheaper scaled read.
    void previewKeepsTheRasterItDecoded_data()
    {
        QTest::addColumn<QByteArray>("format");
        QTest::addColumn<int>("imageFormat");
        QTest::addColumn<QSize>("size");
        QTest::addColumn<QSize>("requested");
        QTest::addColumn<QString>("variant");
        QTest::addColumn<bool>("kept");
        const QSize photo(1200, 800), preview(600, 400), icon(150, 100);
        const auto row = [&](const char* tag, const char* format, QImage::Format image, bool kept,
                             const QString& variant = {}, QSize requested = {}) {
            QTest::newRow(tag) << QByteArray(format) << int(image) << photo
                               << (requested.isEmpty() ? preview : requested) << variant << kept;
        };
        row("png-rgb", "png", QImage::Format_RGB32, true);
        row("png-rgba", "png", QImage::Format_ARGB32, true);
        row("png-grey", "png", QImage::Format_Grayscale8, true);
        row("png-palette", "png", QImage::Format_Indexed8, true);
        row("png-16-bit", "png", QImage::Format_RGBX64, true);
        row("png-metadata", "png", QImage::Format_RGB32, true, "metadata");
        row("png-profile", "png", QImage::Format_RGB32, true, "profile");
        row("png-small-preview", "png", QImage::Format_RGB32, true, {}, icon);
        row("bmp", "bmp", QImage::Format_RGB32, true);
        row("tiff", "tiff", QImage::Format_RGB32, true, "compressed");
        row("webp-lossy", "webp", QImage::Format_RGB32, true);
        row("webp-lossless", "webp", QImage::Format_RGB32, true, "lossless");
        row("webp-alpha", "webp", QImage::Format_ARGB32, true);
        // Owner's decision N19: a lossy WebP after Next keeps its raster as well.
        row("webp-lossy-browsing", "webp", QImage::Format_RGB32, true, "browsing");
        row("png-browsing", "png", QImage::Format_RGB32, true, "browsing");
        row("jpeg-without-native-scale", "jpeg", QImage::Format_RGB32, true, {}, QSize(750, 500));
        row("jpeg-native-scale", "jpeg", QImage::Format_RGB32, false, {}, QSize(600, 400));
        row("jpeg-rotated", "jpeg", QImage::Format_RGB32, false, "rotated", QSize(750, 750));
        row("native-size", "png", QImage::Format_RGB32, true, {}, QSize(1200, 800));
    }

    void previewKeepsTheRasterItDecoded()
    {
        QFETCH(QByteArray, format);
        QFETCH(int, imageFormat);
        QFETCH(QSize, size);
        QFETCH(QSize, requested);
        QFETCH(QString, variant);
        QFETCH(bool, kept);
        if (!QImageReader::supportedImageFormats().contains(format) ||
            !QImageWriter::supportedImageFormats().contains(format)) {
            QSKIP("This Qt build has no reader and writer for the format.");
        }
#ifndef LICASA_HAVE_FAST_WEBP_PREVIEW
        if (format == "webp") {
            QSKIP("WebP keeps its raster only through libwebp.");
        }
#endif
        QTemporaryDir settings, images;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Licasa::ViewerPreferences preferences;
        preferences.setMaximumImageMegapixels(40);
        Licasa::ImageResourcePolicy policy(preferences);
        const QString path = images.filePath("photo." + QString::fromLatin1(format));
        QImage photo(size, QImage::Format_ARGB32);
        for (int y = 0; y < size.height(); ++y) {
            auto* line = reinterpret_cast<QRgb*>(photo.scanLine(y));
            for (int x = 0; x < size.width(); ++x) {
                const int noise = (x * 7919 + y * 104729) % 23;
                line[x] = qRgba((x / 10 + noise) & 255, (y / 7 + noise) & 255, (x + y) / 16 & 255,
                                imageFormat == QImage::Format_ARGB32 ? 120 + noise : 255);
            }
        }
        photo = photo.convertToFormat(QImage::Format(imageFormat));
        if (variant == "profile") {
            photo.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
        } else if (variant == "metadata") {
            photo.setText("Software", "Licasa test");
            photo.setDotsPerMeterX(5669);
            photo.setDotsPerMeterY(5669);
        }
        {
            QImageWriter writer(path, format);
            if (format == "webp") {
                writer.setQuality(variant == "lossless" ? 100 : 90);
            } else if (format == "jpeg") {
                writer.setQuality(92);
            }
            if (variant == "compressed") {
                writer.setCompression(1);
            }
            QVERIFY2(writer.write(photo), qPrintable(writer.errorString()));
        }
        if (variant == "rotated") {
            addQuarterTurn(path);
        }
        const QUrl url = QUrl::fromLocalFile(path);
        const QString base = "1/" + QString::fromLatin1(QUrl::toPercentEncoding(path)) + "?cm=0";
        const auto decode = [&](Licasa::AsyncImageProvider& provider, const QString& query,
                                const QSize& extent) {
            std::unique_ptr<QQuickImageResponse> response(
                provider.requestImageResponse(base + query, extent));
            provider.waitForPendingWork();
            std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
            return texture ? texture->image() : QImage();
        };

        // Nothing is kept unless a full request follows the preview, or while a
        // paired full reader is already decoding the same file.
        {
            Licasa::AsyncImageProvider provider(policy);
            QVERIFY(!decode(provider, "&licasa_stage=preview", requested).isNull());
            QVERIFY(!provider.hasDecodedFullBase(url));
        }
        {
            Licasa::AsyncImageProvider provider(policy);
            QVERIFY(!decode(provider,
                            "&licasa_stage=preview&licasa_full_follows=1&licasa_parallel=preview"
                            "&licasa_pair=alone",
                            requested)
                         .isNull());
            QVERIFY(!provider.hasDecodedFullBase(url));
        }
        Licasa::AsyncImageProvider reference(policy);
        const QImage ordinary = decode(reference, "&licasa_stage=preview", requested);
        const QImage native = decode(reference, "&licasa_stage=full", QSize());
        QVERIFY(!ordinary.isNull());
        QVERIFY(!native.isNull());

        Licasa::AsyncImageProvider provider(policy);
        const QImage preview = decode(provider,
                                      "&licasa_stage=preview&licasa_full_follows=1" +
                                          QString(variant == "browsing" ? "" : "&licasa_handoff=1"),
                                      requested);
        QCOMPARE(preview.size(), ordinary.size());
        QCOMPARE(preview.hasAlphaChannel(), ordinary.hasAlphaChannel());
        QCOMPARE(provider.hasDecodedFullBase(url), kept);
        // The scaled result may be filtered by another routine, not differ visibly.
        const QImage left = preview.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const QImage right = ordinary.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        quint64 total = 0;
        for (int y = 0; y < left.height(); ++y) {
            for (int x = 0; x < left.width() * 4; ++x) {
                total += quint64(qAbs(left.constScanLine(y)[x] - right.constScanLine(y)[x]));
            }
        }
        QVERIFY2(double(total) / (double(left.width()) * left.height() * 4) < 3.0,
                 qPrintable(
                     QString::number(double(total) / (double(left.width()) * left.height() * 4))));

        const quint64 hits = provider.decodedBaseCacheHitCount();
        const QImage full = decode(provider, "&licasa_stage=full&licasa_full_follows=1", QSize());
        QCOMPARE(provider.decodedBaseCacheHitCount() - hits, kept ? 1u : 0u);
        QCOMPARE(full, native);
        QCOMPARE(full.colorSpace(), native.colorSpace());
        provider.releasePictureResources();
        provider.waitForPendingWork();
        QVERIFY(!provider.hasDecodedFullBase(url));
    }

    void keptRasterFollowsItsFileAndLimits()
    {
        QTemporaryDir settings, images;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Licasa::ViewerPreferences preferences;
        preferences.setMaximumImageMegapixels(25);
        Licasa::ImageResourcePolicy policy(preferences);
        Licasa::AsyncImageProvider provider(policy);
        const QString path = images.filePath("photo.png");
        QImage photo(2400, 1600, QImage::Format_RGB32);
        photo.fill(QColor(20, 120, 60));
        QVERIFY(photo.save(path));
        const QUrl url = QUrl::fromLocalFile(path);
        const QString base = "1/" + QString::fromLatin1(QUrl::toPercentEncoding(path)) + "?cm=0";
        const QString previewQuery = "&licasa_stage=preview&licasa_full_follows=1";

        // A request cancelled before it runs keeps nothing. Hold the serial
        // worker so the request is still queued when it is cancelled.
        {
            QSemaphore busy, started;
            provider.enqueueWork([&] {
                started.release();
                busy.acquire();
            });
            started.acquire();
            std::unique_ptr<QQuickImageResponse> cancelled(
                provider.requestImageResponse(base + previewQuery, QSize(1200, 800)));
            QSignalSpy finished(cancelled.get(), &QQuickImageResponse::finished);
            cancelled->cancel();
            busy.release();
            provider.waitForPendingWork();
            QVERIFY(!provider.hasDecodedFullBase(url));
            QTRY_COMPARE(finished.count(), 1);
            QVERIFY(!std::unique_ptr<QQuickTextureFactory>(cancelled->textureFactory()));
        }
        // An edited preview shows the edit and keeps the unedited raster.
        std::unique_ptr<QQuickImageResponse> edited(
            provider.requestImageResponse(base + previewQuery + "&b=0.4", QSize(1200, 800)));
        provider.waitForPendingWork();
        std::unique_ptr<QQuickTextureFactory> editedTexture(edited->textureFactory());
        QVERIFY(editedTexture);
        QVERIFY(editedTexture->image().pixelColor(600, 400) != QColor(20, 120, 60));
        QVERIFY(provider.hasDecodedFullBase(url));
        std::unique_ptr<QQuickImageResponse> full(
            provider.requestImageResponse(base + "&licasa_stage=full", QSize()));
        provider.waitForPendingWork();
        std::unique_ptr<QQuickTextureFactory> fullTexture(full->textureFactory());
        QVERIFY(fullTexture);
        QCOMPARE(fullTexture->image().size(), photo.size());
        QCOMPARE(fullTexture->image().pixelColor(1200, 800), QColor(20, 120, 60));

        // Replacing the file retires the raster before the next full request.
        std::unique_ptr<QQuickImageResponse> again(
            provider.requestImageResponse(base + previewQuery, QSize(1100, 800)));
        provider.waitForPendingWork();
        QVERIFY(provider.hasDecodedFullBase(url));
        QImage replacement(2000, 1400, QImage::Format_RGB32);
        replacement.fill(QColor(200, 10, 10));
        QVERIFY(replacement.save(path));
        QVERIFY(!provider.hasDecodedFullBase(url));
        std::unique_ptr<QQuickImageResponse> changed(
            provider.requestImageResponse(base + "&licasa_stage=full", QSize()));
        provider.waitForPendingWork();
        std::unique_ptr<QQuickTextureFactory> changedTexture(changed->textureFactory());
        QVERIFY(changedTexture);
        QCOMPARE(changedTexture->image().size(), replacement.size());
        QCOMPARE(changedTexture->image().pixelColor(900, 700), QColor(200, 10, 10));

        // A photo over the limit is still refused: nothing larger is decoded.
        QImage large(5200, 5000, QImage::Format_RGB32);
        large.fill(QColor(1, 2, 3));
        QVERIFY(large.save(path));
        std::unique_ptr<QQuickImageResponse> refused(
            provider.requestImageResponse(base + "&licasa_stage=full", QSize()));
        provider.waitForPendingWork();
        QVERIFY(!refused->errorString().isEmpty());
        std::unique_ptr<QQuickImageResponse> limited(
            provider.requestImageResponse(base + previewQuery, QSize(1200, 800)));
        provider.waitForPendingWork();
        QVERIFY(!provider.hasDecodedFullBase(url));
    }

    // A photo no larger than its preview is already the full raster.
    void nativePreviewIsTheFullRaster_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("rotated");
        for (const char* suffix : {"png", "jpg", "bmp", "webp"}) {
            QTest::newRow(suffix) << QStringLiteral("small.") + suffix << false;
        }
        QTest::newRow("rotated-jpg") << QStringLiteral("small.jpg") << true;
    }

    void nativePreviewIsTheFullRaster()
    {
        QFETCH(QString, name);
        QFETCH(bool, rotated);
        QTemporaryDir settings, images;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Licasa::ViewerPreferences preferences;
        Licasa::ImageResourcePolicy policy(preferences);
        const QString path = images.filePath(name);
        QImage photo(600, 400, QImage::Format_RGB32);
        for (int y = 0; y < photo.height(); ++y) {
            for (int x = 0; x < photo.width(); ++x) {
                photo.setPixel(x, y, qRgb(x & 255, y & 255, (x + y) & 255));
            }
        }
        if (!photo.save(path, nullptr, 95)) {
            QSKIP("This Qt build cannot write the format.");
        }
        if (rotated) {
            addQuarterTurn(path);
        }
        const QUrl url = QUrl::fromLocalFile(path);
        const QString base = "1/" + QString::fromLatin1(QUrl::toPercentEncoding(path)) + "?cm=0";
        for (const bool follows : {false, true}) {
            Licasa::AsyncImageProvider provider(policy);
            std::unique_ptr<QQuickImageResponse> preview(provider.requestImageResponse(
                base + "&licasa_stage=preview" + (follows ? "&licasa_full_follows=1" : ""),
                QSize(1000, 1000)));
            provider.waitForPendingWork();
            std::unique_ptr<QQuickTextureFactory> previewTexture(preview->textureFactory());
            QVERIFY(previewTexture);
            QCOMPARE(provider.hasDecodedFullBase(url), follows);
            const quint64 hits = provider.decodedBaseCacheHitCount();
            std::unique_ptr<QQuickImageResponse> full(
                provider.requestImageResponse(base + "&licasa_stage=full", QSize()));
            provider.waitForPendingWork();
            std::unique_ptr<QQuickTextureFactory> texture(full->textureFactory());
            QVERIFY(texture);
            QCOMPARE(provider.decodedBaseCacheHitCount() - hits, follows ? 1u : 0u);
            QCOMPARE(texture->image().size(), rotated ? QSize(400, 600) : QSize(600, 400));
            QCOMPARE(texture->image(), previewTexture->image());
        }
    }

    // The previous photo's reader can outlive the next preview. Its deferred
    // clean-up must not retire what that preview has kept meanwhile.
    void lateCleanupKeepsTheNextRaster()
    {
        QTemporaryDir settings, images;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Licasa::ViewerPreferences preferences;
        Licasa::ImageResourcePolicy policy(preferences);
        Licasa::AsyncImageProvider provider(policy);
        const QString path = images.filePath("next.png");
        QImage photo(1500, 1000, QImage::Format_RGB32);
        photo.fill(QColor(90, 10, 10));
        QVERIFY(photo.save(path));
        const QUrl url = QUrl::fromLocalFile(path);
        const QString base = "1/" + QString::fromLatin1(QUrl::toPercentEncoding(path)) + "?cm=0";
        QSemaphore busy, started;
        provider.enqueueWork([&] {
            started.release();
            busy.acquire();
        });
        started.acquire();
        provider.releasePictureResources(true, url);
        std::unique_ptr<QQuickImageResponse> preview(provider.requestImageResponse(
            base + "&licasa_stage=preview&licasa_full_follows=1", QSize(1000, 700)));
        QSignalSpy finished(preview.get(), &QQuickImageResponse::finished);
        QVERIFY(finished.wait(5000));
        QVERIFY(provider.hasDecodedFullBase(url));
        busy.release();
        provider.waitForPendingWork();
        QVERIFY(provider.hasDecodedFullBase(url));
        // Going on to another photo, or closing, still releases it.
        provider.releasePictureResources(true, QUrl::fromLocalFile(images.filePath("another.png")));
        provider.waitForPendingWork();
        QVERIFY(!provider.hasDecodedFullBase(url));
    }

#ifdef LICASA_EARLY_PROGRESSIVE_JPEG
    // The output of a navigation preview is bounded, not the photo it shows.
    void navigationUsesTheEarlyScansOfLargePhotos()
    {
        QTemporaryDir settings, images;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Licasa::ViewerPreferences preferences;
        preferences.setMaximumImageMegapixels(40);
        const QString path = images.filePath("large.jpg");
        {
            QImage photo(6400, 4096, QImage::Format_RGB32);
            for (int y = 0; y < photo.height(); ++y) {
                auto* line = reinterpret_cast<QRgb*>(photo.scanLine(y));
                for (int x = 0; x < photo.width(); ++x) {
                    line[x] = qRgb(x * 255 / 6400, y * 255 / 4096, ((x / 9) ^ (y / 7)) & 255);
                }
            }
            QImageWriter writer(path, "jpeg");
            writer.setQuality(80);
            writer.setProgressiveScanWrite(true);
            QVERIFY(writer.write(photo));
        }
        const QUrl url = QUrl::fromLocalFile(path);
        const QString base = "1/" + QString::fromLatin1(QUrl::toPercentEncoding(path)) + "?cm=0";
        const QSize size(800, 512);
        const QImage early =
            Licasa::readEarlyProgressiveJpegPreview(path, size, 40'000'000, nullptr);
        QVERIFY(!early.isNull());
        Licasa::ImageResourcePolicy policy(preferences);
        Licasa::AsyncImageProvider provider(policy);
        provider.releasePictureResources(true, url);
        std::unique_ptr<QQuickImageResponse> preview(
            provider.requestImageResponse(base + "&licasa_stage=preview", size));
        provider.waitForPendingWork();
        std::unique_ptr<QQuickTextureFactory> texture(preview->textureFactory());
        QVERIFY(texture);
        const QImage shown = texture->image();
        QCOMPARE(shown.convertToFormat(QImage::Format_RGB32),
                 early.convertToFormat(QImage::Format_RGB32));
        // The owner's own limit still refuses what it refused before.
        preferences.setMaximumImageMegapixels(25);
        Licasa::ImageResourcePolicy smaller(preferences);
        Licasa::AsyncImageProvider limited(smaller);
        limited.releasePictureResources(true, url);
        std::unique_ptr<QQuickImageResponse> bounded(
            limited.requestImageResponse(base + "&licasa_stage=preview", size));
        limited.waitForPendingWork();
        std::unique_ptr<QQuickTextureFactory> boundedTexture(bounded->textureFactory());
        QVERIFY(boundedTexture);
        QVERIFY(boundedTexture->image().convertToFormat(QImage::Format_RGB32) !=
                early.convertToFormat(QImage::Format_RGB32));
    }
#endif

#if defined(LICASA_HAVE_FAST_PNG_DECODE) && defined(LICASA_HAVE_FAST_PNG_PREVIEW)
    // A neighbour which has hardly begun takes longer to finish than the photo
    // takes to decode itself. Waiting for it would also leave nothing to keep.
    void selectedPngDoesNotWaitForANeighbourThatHardlyBegan()
    {
        QTemporaryDir settings, images;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Licasa::ViewerPreferences preferences;
        preferences.setMaximumImageMegapixels(40);
        Licasa::ImageResourcePolicy policy(preferences);
        const QString path = images.filePath("large.png");
        QVERIFY(LicasaTest::writePlainLargePng(path, false, 6000));
        const QUrl url = QUrl::fromLocalFile(path);
        const QString base = "1/" + QString::fromLatin1(QUrl::toPercentEncoding(path)) + "?cm=0";
        Licasa::AsyncImageProvider provider(policy);
        provider.prepareNearbyPreviews({url}, QSize(1000, 1000), 384);
        QTest::qSleep(8);
        provider.releasePictureResources(true, url);
        std::unique_ptr<QQuickImageResponse> preview(provider.requestImageResponse(
            base + "&licasa_stage=preview&licasa_full_follows=1", QSize(1000, 1000)));
        provider.waitForPendingWork();
        QVERIFY(preview->errorString().isEmpty());
        std::unique_ptr<QQuickTextureFactory> texture(preview->textureFactory());
        QVERIFY(texture);
        QCOMPARE(texture->image().size(), QSize(1000, 1000));
        QCOMPARE(texture->image().pixelColor(700, 300), QColor(30, 80, 140));
        QVERIFY(provider.hasDecodedFullBase(url));
    }

    // Its own read would be slower for a photo passed in a burst, whose raster
    // is not kept, and cannot even start while another decode holds the gate.
    void selectedPngWaitsWhenItsOwnReadWouldBeLater_data()
    {
        QTest::addColumn<bool>("gateBusy");
        QTest::newRow("passed-in-a-burst") << false;
        QTest::newRow("gate-busy") << true;
    }

    void selectedPngWaitsWhenItsOwnReadWouldBeLater()
    {
        QFETCH(bool, gateBusy);
        QTemporaryDir settings, images;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Licasa::ViewerPreferences preferences;
        preferences.setMaximumImageMegapixels(70);
        Licasa::ImageResourcePolicy policy(preferences);
        const QString path = images.filePath("large.png");
        QVERIFY(LicasaTest::writePlainLargePng(path, false, 8000));
        const QUrl url = QUrl::fromLocalFile(path);
        const QString base = "1/" + QString::fromLatin1(QUrl::toPercentEncoding(path)) + "?cm=0";
        Licasa::AsyncImageProvider provider(policy);
        QMutexLocker gate(&policy.processingMutex());
        if (!gateBusy) {
            gate.unlock();
        }
        provider.prepareNearbyPreviews({url}, QSize(1000, 1000), 1024);
        QTest::qSleep(8);
        provider.releasePictureResources(true, url);
        std::unique_ptr<QQuickImageResponse> preview(provider.requestImageResponse(
            base + "&licasa_stage=preview" + (gateBusy ? "&licasa_full_follows=1" : ""),
            QSize(1000, 1000)));
        QSignalSpy finished(preview.get(), &QQuickImageResponse::finished);
        QVERIFY(finished.wait(10000));
        QVERIFY(provider.nearbyPreviewHitCount() > 0);
        QVERIFY(!provider.hasDecodedFullBase(url));
        if (gateBusy) {
            gate.unlock();
        }
    }

    // Small neighbours are read with the same quick reader as a selected photo.
    void smallPngNeighbourUsesTheFastReader()
    {
        QTemporaryDir settings, images;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Licasa::ViewerPreferences preferences;
        Licasa::ImageResourcePolicy policy(preferences);
        const QString path = images.filePath("screenshot.png");
        QImage photo(1600, 1000, QImage::Format_RGB32);
        for (int y = 0; y < photo.height(); ++y) {
            for (int x = 0; x < photo.width(); ++x) {
                photo.setPixel(x, y, qRgb((x * 7 + y) & 255, (x ^ y) & 255, (x + y * 3) & 255));
            }
        }
        QVERIFY(photo.save(path));
        const QUrl url = QUrl::fromLocalFile(path);
        for (const QSize& size : {QSize(800, 500), QSize(1600, 1000)}) {
            Licasa::AsyncImageProvider provider(policy);
            provider.prepareNearbyPreviews({url}, size, 1024);
            QTRY_VERIFY_WITH_TIMEOUT(provider.hasNearbyPreview(url), 5000);
            const QImage raster = Licasa::readFastPng(path, 2'000'000, nullptr);
            const QImage expected = size.width() < 1600 ? raster.scaled(size, Qt::IgnoreAspectRatio,
                                                                        Qt::SmoothTransformation)
                                                        : raster;
            provider.waitForPendingWork();
            provider.releasePictureResources(true, url);
            std::unique_ptr<QQuickImageResponse> shown(provider.requestImageResponse(
                "1/" + QString::fromLatin1(QUrl::toPercentEncoding(path)) +
                    "?cm=0&licasa_stage=preview",
                size));
            provider.waitForPendingWork();
            QVERIFY(provider.nearbyPreviewHitCount() > 0);
            std::unique_ptr<QQuickTextureFactory> texture(shown->textureFactory());
            QVERIFY(texture);
            QCOMPARE(texture->image().size(), expected.size());
            QCOMPARE(texture->image().convertToFormat(QImage::Format_RGB32),
                     expected.convertToFormat(QImage::Format_RGB32));
        }
    }
#endif

    // Browsing decodes a small photo outside the memory gate with a smaller
    // pixel limit. The full request which follows must still find its raster.
    void navigationPreviewKeepsTheRasterItDecoded()
    {
        QTemporaryDir settings, images;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Licasa::ViewerPreferences preferences;
        Licasa::ImageResourcePolicy policy(preferences);
        for (const char* name : {"next.png", "next.bmp", "next.jpg", "wide.jpg"}) {
            Licasa::AsyncImageProvider provider(policy);
            const QString path = images.filePath(QString::fromLatin1(name));
            QImage photo(QByteArray(name) == "wide.jpg" ? QSize(3000, 2000) : QSize(1500, 1000),
                         QImage::Format_RGB32);
            photo.fill(QColor(40, 60, 200));
            QVERIFY(photo.save(path, nullptr, 95));
            const QUrl url = QUrl::fromLocalFile(path);
            const QString base =
                "1/" + QString::fromLatin1(QUrl::toPercentEncoding(path)) + "?cm=0";
            provider.releasePictureResources(true, url);
            std::unique_ptr<QQuickImageResponse> preview(provider.requestImageResponse(
                base + "&licasa_stage=preview&licasa_full_follows=1", QSize(1000, 700)));
            provider.waitForPendingWork();
            QVERIFY2(preview->errorString().isEmpty(), name);
            const bool kept = QByteArray(name) != "wide.jpg";
            QVERIFY2(provider.hasDecodedFullBase(url) == kept, name);
            const quint64 hits = provider.decodedBaseCacheHitCount();
            std::unique_ptr<QQuickImageResponse> full(
                provider.requestImageResponse(base + "&licasa_stage=full", QSize()));
            provider.waitForPendingWork();
            QVERIFY2(provider.decodedBaseCacheHitCount() - hits == (kept ? 1u : 0u), name);
            std::unique_ptr<QQuickTextureFactory> texture(full->textureFactory());
            QVERIFY2(texture && texture->image().size() == photo.size(), name);
        }
    }

    // Owner's decision N15: after Next a PNG keeps a raster of more than 256 MiB as other
    // formats do, so full detail does not read the file a second time.
    void largePngKeepsItsRasterAfterNext()
    {
        QTemporaryDir settings, images;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Licasa::ViewerPreferences preferences;
        preferences.setMaximumImageMegapixels(100);
        Licasa::ImageResourcePolicy policy(preferences);
        Licasa::AsyncImageProvider provider(policy);
        const QString path = images.filePath("large.png");
        // 8200 x 8200 x 4 bytes is just over 256 MiB.
        QImage photo(8200, 8200, QImage::Format_RGB32);
        for (int y = 0; y < photo.height(); ++y) {
            auto* line = reinterpret_cast<QRgb*>(photo.scanLine(y));
            for (int x = 0; x < photo.width(); ++x) {
                line[x] = qRgb(x / 40, y / 40, 90);
            }
        }
        QImageWriter writer(path, "png");
        writer.setCompression(1);
        QVERIFY2(writer.write(photo), qPrintable(writer.errorString()));
        QVERIFY(quint64(photo.sizeInBytes()) > 256ULL * 1024 * 1024);
        photo = {};
        const QUrl url = QUrl::fromLocalFile(path);
        const QString base = "1/" + QString::fromLatin1(QUrl::toPercentEncoding(path)) + "?cm=0";
        provider.releasePictureResources(true, url);
        std::unique_ptr<QQuickImageResponse> preview(provider.requestImageResponse(
            base + "&licasa_stage=preview&licasa_full_follows=1", QSize(1000, 1000)));
        provider.waitForPendingWork();
        QVERIFY2(preview->errorString().isEmpty(), qPrintable(preview->errorString()));
        QVERIFY(provider.hasDecodedFullBase(url));
        const quint64 hits = provider.decodedBaseCacheHitCount();
        std::unique_ptr<QQuickImageResponse> full(
            provider.requestImageResponse(base + "&licasa_stage=full", QSize()));
        provider.waitForPendingWork();
        QCOMPARE(provider.decodedBaseCacheHitCount() - hits, 1u);
        std::unique_ptr<QQuickTextureFactory> texture(full->textureFactory());
        QVERIFY(texture);
        QCOMPARE(texture->image().size(), QSize(8200, 8200));
        QCOMPARE(texture->image().pixel(4100, 4000), qRgb(102, 100, 90));
    }
};

QTEST_MAIN(DecodeOnceTest)
#include "tst_decode_once.moc"
