// Image limits, decoder budgets and bounded previews.

#include "tst_image_save_service.h"

#include "app/app_constants.h"
#include "app/application_settings.h"
#include "export/image_save_service.h"
#include "imaging/async_image_provider.h"
#include "imaging/format_support.h"
#include "imaging/image_probe.h"

#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QMutexLocker>
#include <QQuickTextureFactory>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include <limits>
#include <memory>
#include <thread>

void ImageSaveServiceTest::configurableImageLimitPersistsAndUpdatesDecoderBudget()
{
    QVERIFY(!qEnvironmentVariableIsSet("QT_IMAGEIO_MAXALLOC"));
    QCOMPARE(preferences_->maximumImageMegapixels(),
             Licasa::Constants::defaultImageLimitMegapixels);
    QCOMPARE(resourcePolicy_->maximumImageMegapixels(),
             Licasa::Constants::defaultImageLimitMegapixels);
    QCOMPARE(preferences_->maximumImageMemoryMiB(), Licasa::Constants::defaultImageMemoryMiB);
    QVERIFY(resourcePolicy_->allows(QSize(10000, 10000)));
    QVERIFY(!resourcePolicy_->allows(QSize(30000, 20000)));

    QSignalSpy changed(preferences_.get(),
                       &Licasa::ViewerPreferences::maximumImageMegapixelsChanged);
    preferences_->setMaximumImageMegapixels(250);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(resourcePolicy_->maximumImageMegapixels(), 250);
    QCOMPARE(QImageReader::allocationLimit(), resourcePolicy_->decoderAllocationLimitMiB());
    QVERIFY(resourcePolicy_->allows(QSize(20000, 10000)));

    Licasa::ViewerPreferences restoredPreferences;
    QCOMPARE(restoredPreferences.maximumImageMegapixels(), 250);

    preferences_->setMaximumImageMemoryMiB(8192);
    QCOMPARE(preferences_->maximumImageMegapixels(),
             Licasa::Constants::defaultImageLimitMegapixels);
    QCOMPARE(resourcePolicy_->maximumImageMegapixels(),
             Licasa::Constants::defaultImageLimitMegapixels);

    preferences_->setMaximumImageMegapixels(-1);
    QCOMPARE(preferences_->maximumImageMegapixels(),
             Licasa::Constants::minimumImageLimitMegapixels);
    QVERIFY(!resourcePolicy_->allows(QSize(7680, 4320)));
    QCOMPARE(QImageReader::allocationLimit(), 191);

    preferences_->setMaximumImageMegapixels(std::numeric_limits<int>::max());
    QCOMPARE(preferences_->maximumImageMegapixels(),
             Licasa::Constants::maximumImageLimitMegapixels);
    QCOMPARE(QImageReader::allocationLimit(), resourcePolicy_->decoderAllocationLimitMiB());

    preferences_->setMaximumImageMegapixels(Licasa::Constants::defaultImageLimitMegapixels);
    QCOMPARE(QImageReader::allocationLimit(), resourcePolicy_->decoderAllocationLimitMiB());
}

void ImageSaveServiceTest::policyUpdatesStayResponsiveDuringActiveWork()
{
    QSemaphore admitted;
    QSemaphore release;
    const int startingLimit = resourcePolicy_->maximumImageMegapixels();
    const int startingDecoderCap = resourcePolicy_->decoderAllocationLimitMiB();
    int snapshot = 0;
    int capDuringOperation = 0;
    std::thread worker([&] {
        QMutexLocker lock(&resourcePolicy_->processingMutex());
        snapshot = resourcePolicy_->prepareForProcessing();
        admitted.release();
        // A timeout avoids hanging the test if a future setter regresses
        // to blocking on this worker from the GUI thread.
        release.tryAcquire(1, 2000);
        capDuringOperation = QImageReader::allocationLimit();
    });
    admitted.acquire();
    QElapsedTimer timer;
    timer.start();
    preferences_->setMaximumImageMegapixels(25);
    const qint64 settingMs = timer.elapsed();
    const bool newAdmission = resourcePolicy_->allows(QSize(7680, 4320));
    bool guiHeartbeat = false;
    QTimer::singleShot(0, this, [&] { guiHeartbeat = true; });
    QTest::qWait(30);
    release.release();
    worker.join();
    QVERIFY2(settingMs < 250, "Changing the setting blocked the GUI on active work");
    QVERIFY(guiHeartbeat);
    QVERIFY(!newAdmission);
    QCOMPARE(snapshot, startingLimit);
    QCOMPARE(capDuringOperation, startingDecoderCap);
    QTRY_COMPARE(QImageReader::allocationLimit(), 191);
    preferences_->setMaximumImageMegapixels(Licasa::Constants::defaultImageLimitMegapixels);
}

void ImageSaveServiceTest::decodeSaveAndCancellationShareTheProcessingGate()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("source.png"));
    QImage source(1920, 1080, QImage::Format_RGB32);
    source.fill(Qt::darkCyan);
    QVERIFY(source.save(path));
    Licasa::AsyncImageProvider provider(*resourcePolicy_);
    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy saved(&service, &Licasa::ImageSaveService::saveCompleted);
    QSignalSpy failed(&service, &Licasa::ImageSaveService::saveFailed);

    QMutexLocker gate(&resourcePolicy_->processingMutex());
    const QString requestId =
        QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
    std::unique_ptr<QQuickImageResponse> preview(
        provider.requestImageResponse(requestId, QSize(640, 480)));
    std::unique_ptr<QQuickImageResponse> stale(
        provider.requestImageResponse(requestId, QSize(640, 480)));
    QSignalSpy ready(preview.get(), &QQuickImageResponse::finished);
    QSignalSpy cancelled(stale.get(), &QQuickImageResponse::finished);
    const bool accepted =
        service.save(QUrl::fromLocalFile(path),
                     QUrl::fromLocalFile(directory.filePath(QStringLiteral("copy.png"))), {}, {});
    stale->cancel();
    QTest::qWait(30);
    const bool held = ready.isEmpty() && saved.isEmpty();
    gate.unlock();
    QVERIFY(accepted);
    QVERIFY(held);
    QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(cancelled.count(), 1, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(saved.count(), 1, 5000);
    QVERIFY(failed.isEmpty());
    QVERIFY(preview->errorString().isEmpty());
    std::unique_ptr<QQuickTextureFactory> staleTexture(stale->textureFactory());
    QVERIFY(!staleTexture);
}

void ImageSaveServiceTest::detectsAnimatedAndStaticImages()
{
    const QString sourceRoot = QString::fromUtf8(LICASA_SOURCE_DIR);
    const QUrl animated = QUrl::fromLocalFile(
        sourceRoot +
        QStringLiteral("/tests/test-assets/animated/gif/standard-transparent-320x240.gif"));
    const QUrl still = QUrl::fromLocalFile(
        sourceRoot + QStringLiteral("/tests/test-assets/dimensions/odd-photo-997x613.png"));

    Licasa::ImageProbe probe(*resourcePolicy_);
    QVERIFY(probe.inspect(animated).value("animated").toBool());
    QVERIFY(!probe.inspect(still).value("animated").toBool());
    QCOMPARE(probe.inspect(animated).value("size").toSize(), QSize(320, 240));
    QCOMPARE(probe.inspect(still).value("size").toSize(), QSize(997, 613));
    QCOMPARE(probe.inspect(animated).value("fileSize").toLongLong(),
             QFileInfo(animated.toLocalFile()).size());
    QCOMPARE(probe.inspect(still).value("fileSize").toLongLong(),
             QFileInfo(still.toLocalFile()).size());
    QVERIFY(probe.inspect(QUrl("https://example.org/image.png")).isEmpty());
    QVERIFY(probe.inspect(QUrl::fromLocalFile("/missing-licasa-image")).isEmpty());
}

void ImageSaveServiceTest::malformedCorpusTerminatesSafely()
{
    const QString sourceRoot = QString::fromUtf8(LICASA_SOURCE_DIR);
    QDirIterator files(sourceRoot + QStringLiteral("/tests/test-assets/broken"), QDir::Files,
                       QDirIterator::NoIteratorFlags);
    QTemporaryDir outputDirectory;
    QVERIFY(outputDirectory.isValid());

    Licasa::ImageProbe probe(*resourcePolicy_);
    Licasa::FormatSupport formats;
    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy completed(&service, &Licasa::ImageSaveService::saveCompleted);
    QSignalSpy failed(&service, &Licasa::ImageSaveService::saveFailed);
    int fixtureCount = 0;

    while (files.hasNext()) {
        const QString sourcePath = files.next();
        const QUrl sourceUrl = QUrl::fromLocalFile(sourcePath);
        probe.inspect(sourceUrl).value("size").toSize();
        probe.inspect(sourceUrl).value("animated").toBool();
        formats.canOpen(sourceUrl);

        const QString destinationPath =
            outputDirectory.filePath(QStringLiteral("output-%1.png").arg(fixtureCount));
        QVERIFY(service.save(sourceUrl, QUrl::fromLocalFile(destinationPath), {}, {}));
        ++fixtureCount;
        QTRY_COMPARE_WITH_TIMEOUT(completed.count() + failed.count(), 1, 5000);
        if (completed.count() == 1) {
            const QString actualPath = completed.first().at(1).toUrl().toLocalFile();
            QVERIFY(!QImage(actualPath).isNull());
        } else {
            QVERIFY(!QFileInfo::exists(destinationPath));
        }
        QVERIFY(!service.busy());
        completed.clear();
        failed.clear();
    }

    QVERIFY(fixtureCount >= 8);
    QVERIFY(!service.busy());
}

void ImageSaveServiceTest::svgViewportMetadataMatchesInstalledReader_data()
{
    QTest::addColumn<QByteArray>("attributes");
    QTest::newRow("explicit-integers") << QByteArray("width='10000' height='10000'");
    QTest::newRow("viewport-and-viewbox")
        << QByteArray("width='400' height='300' viewBox='10 20 800 800'");
    QTest::newRow("physical-units") << QByteArray("width='2cm' height='1cm'");
    QTest::newRow("fractional") << QByteArray("width='123.75' height='66.25'");
    QTest::newRow("percentage") << QByteArray("width='100%' height='100%' viewBox='0 0 400 300'");
    QTest::newRow("viewbox-only") << QByteArray("viewBox='0 0 400 300'");
    QTest::newRow("styled-root") << QByteArray("width='400' height='300' style='fill: red'");
}

void ImageSaveServiceTest::svgViewportMetadataMatchesInstalledReader()
{
    QFETCH(QByteArray, attributes);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("viewport.svg"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    const QByteArray document = "<svg xmlns='http://www.w3.org/2000/svg' " + attributes +
                                "><rect width='40' height='30' fill='red'/></svg>";
    QCOMPARE(file.write(document), document.size());
    file.close();
    QImageReader reference(path);
    if (!reference.canRead()) {
        QSKIP("The Qt SVG image plugin is unavailable.");
    }
    const QSize expected = reference.size();
    Licasa::ImageProbe probe(*resourcePolicy_);
    const auto result = probe.inspect(QUrl::fromLocalFile(path));
    QCOMPARE(result.value("size").toSize(), expected);
    QCOMPARE(result.value("withinBudget").toBool(), resourcePolicy_->allows(expected));
    QCOMPARE(result.value("animated").toBool(), reference.supportsAnimation());
    QCOMPARE(probe.inspect(QUrl::fromLocalFile(path)), result);
}

void ImageSaveServiceTest::rejectsOversizedImageBeforeRasterAllocation()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString sourcePath = directory.filePath(QStringLiteral("oversized.svg"));
    QFile sourceFile(sourcePath);
    QVERIFY(sourceFile.open(QIODevice::WriteOnly | QIODevice::Text));
    const QByteArray payload = QByteArrayLiteral(
        "<svg xmlns='http://www.w3.org/2000/svg' width='100000' height='100000' "
        "viewBox='0 0 100000 100000'><rect width='100000' height='100000'/></svg>");
    QCOMPARE(sourceFile.write(payload), payload.size());
    sourceFile.close();

    const QUrl sourceUrl = QUrl::fromLocalFile(sourcePath);
    Licasa::FormatSupport formats;
    if (!formats.canOpen(sourceUrl)) {
        QSKIP("The Qt SVG image plugin is unavailable.");
    }

    Licasa::ImageProbe probe(*resourcePolicy_);
    QCOMPARE(probe.inspect(sourceUrl).value("size").toSize(), QSize(100000, 100000));
    QVERIFY(!probe.inspect(sourceUrl).value("withinBudget").toBool());

    const QString destinationPath = directory.filePath(QStringLiteral("output.png"));
    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy completed(&service, &Licasa::ImageSaveService::saveCompleted);
    QSignalSpy failed(&service, &Licasa::ImageSaveService::saveFailed);
    QVERIFY(service.save(sourceUrl, QUrl::fromLocalFile(destinationPath), {}, {}));
    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 5000);
    QCOMPARE(completed.count(), 0);
    QVERIFY(failed.first().at(1).toString().contains(QStringLiteral("full-resolution limit"),
                                                     Qt::CaseInsensitive));
    QVERIFY(!QFileInfo::exists(destinationPath));
}

void ImageSaveServiceTest::keepsRepositoryEightKFixtureSupported()
{
    constexpr qint64 eightKPixels = 7680LL * 4320LL;
    static_assert(eightKPixels <=
                  static_cast<qint64>(Licasa::Constants::defaultImageLimitMegapixels) * 1'000'000);

    const QString path = QString::fromUtf8(LICASA_SOURCE_DIR) +
                         QStringLiteral("/tests/test-assets/dimensions/uhd-8k-7680x4320.png");
    const QUrl url = QUrl::fromLocalFile(path);
    Licasa::ImageProbe probe(*resourcePolicy_);
    Licasa::FormatSupport formats;
    QCOMPARE(probe.inspect(url).value("size").toSize(), QSize(7680, 4320));
    QVERIFY(probe.inspect(url).value("withinBudget").toBool());
    QVERIFY(formats.canOpen(url));
}

void ImageSaveServiceTest::oversizedPreviewRequiresNativeScaledDecode()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("oversized.bmp"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    // 6000 x 6000 RGB BMP header, without pixel data. The application must
    // reject admission before asking a non-scaling decoder to rasterize.
    const QByteArray header =
        QByteArray::fromHex("424d36f36f0600000000360000002800000070170000701700000100180000000000"
                            "00f36f0600000000000000000000000000000000");
    QCOMPARE(file.write(header), header.size());
    file.close();
    QImageReader reader(path);
    QCOMPARE(reader.size(), QSize(6000, 6000));
    QVERIFY(!reader.supportsOption(QImageIOHandler::ScaledSize));
    preferences_->setMaximumImageMegapixels(25);
    Licasa::AsyncImageProvider provider(*resourcePolicy_);
    std::unique_ptr<QQuickImageResponse> response(provider.requestImageResponse(
        QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path)),
        QSize(640, 480)));
    QSignalSpy finished(response.get(), &QQuickImageResponse::finished);
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
    QVERIFY(response->errorString().contains(QStringLiteral("bounded preview")));
    std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
    QVERIFY(!texture);
    preferences_->setMaximumImageMegapixels(100);
}

void ImageSaveServiceTest::previewsImageAboveFullResolutionLimitAtBoundedSize()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString sourcePath = directory.filePath(QStringLiteral("huge-graph.svg"));
    QFile sourceFile(sourcePath);
    QVERIFY(sourceFile.open(QIODevice::WriteOnly | QIODevice::Text));
    const QByteArray payload =
        QByteArrayLiteral("<svg xmlns='http://www.w3.org/2000/svg' width='100000' height='100000' "
                          "viewBox='0 0 100000 100000'><rect width='100000' height='100000' "
                          "fill='#336699'/></svg>");
    QCOMPARE(sourceFile.write(payload), payload.size());
    sourceFile.close();

    const QUrl sourceUrl = QUrl::fromLocalFile(sourcePath);
    Licasa::FormatSupport formats;
    if (!formats.canOpen(sourceUrl)) {
        QSKIP("The Qt SVG image plugin is unavailable.");
    }

    Licasa::ImageProbe probe(*resourcePolicy_);
    QVERIFY(!probe.inspect(sourceUrl).value("withinBudget").toBool());

    const QString requestId =
        QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(sourcePath));
    Licasa::AsyncImageProvider provider(*resourcePolicy_);
    std::unique_ptr<QQuickImageResponse> response(
        provider.requestImageResponse(requestId, QSize(640, 480)));
    QVERIFY(response);
    QSignalSpy finished(response.get(), &QQuickImageResponse::finished);
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
    QVERIFY2(response->errorString().isEmpty(), qPrintable(response->errorString()));

    std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
    QVERIFY(texture);
    QCOMPARE(texture->textureSize(), QSize(480, 480));

    preferences_->setMaximumImageMegapixels(Licasa::Constants::minimumImageLimitMegapixels);
    std::unique_ptr<QQuickImageResponse> oversizedPreview(
        provider.requestImageResponse(requestId, QSize(6000, 6000)));
    QVERIFY(oversizedPreview);
    QSignalSpy oversizedFinished(oversizedPreview.get(), &QQuickImageResponse::finished);
    QTRY_COMPARE_WITH_TIMEOUT(oversizedFinished.count(), 1, 5000);
    QVERIFY2(oversizedPreview->errorString().isEmpty(),
             qPrintable(oversizedPreview->errorString()));

    std::unique_ptr<QQuickTextureFactory> oversizedTexture(oversizedPreview->textureFactory());
    QVERIFY(oversizedTexture);
    const QSize boundedSize = oversizedTexture->textureSize();
    QVERIFY(static_cast<quint64>(boundedSize.width()) *
                static_cast<quint64>(boundedSize.height()) <=
            static_cast<quint64>(Licasa::Constants::minimumImageLimitMegapixels) * 1'000'000);

    preferences_->setMaximumImageMegapixels(Licasa::Constants::defaultImageLimitMegapixels);
}
