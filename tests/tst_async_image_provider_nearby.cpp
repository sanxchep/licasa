// Previews prepared ahead of Next: readiness, size and memory bounds.

#include "tst_async_image_provider.h"

#include "app/application_settings.h"
#include "imaging/async_image_provider.h"
#include "imaging/image_resource_policy.h"

#include <QColorSpace>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QQuickTextureFactory>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>

#include <memory>

#ifdef LICASA_HAVE_FAST_PNG_PREVIEW
#include "png_preview_fixture.h"
#endif

void AsyncImageProviderTest::nearbyPreviewPreparesWhileFullDecoderOwnsGate()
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
    const QString path = images.filePath(QStringLiteral("neighbor.png"));
    QImage image(640, 360, QImage::Format_RGB32);
    image.fill(Qt::green);
    QVERIFY(image.save(path));
    const QUrl neighbor = QUrl::fromLocalFile(path);

    // Full development owns this gate, but a separately admitted small
    // neighbor can be ready before that long reader finishes.
    QMutexLocker fullDecodeGate(&policy.processingMutex());
    provider.prepareNearbyPreviews({neighbor}, QSize(640, 360), 384);
    QTRY_VERIFY_WITH_TIMEOUT(provider.hasNearbyPreview(neighbor), 1000);
    fullDecodeGate.unlock();
    provider.waitForPendingWork();
    QVERIFY(provider.nearbyPreviewBytes() <= 48 * 1024 * 1024);
}

void AsyncImageProviderTest::largeWebpNearbyPreviewRespectsDistanceAndMemory()
{
    if (!QImageWriter::supportedImageFormats().contains("webp")) {
        QSKIP("WebP image writer unavailable");
    }
    QTemporaryDir settings;
    QTemporaryDir images;
    QVERIFY(settings.isValid());
    QVERIFY(images.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    Licasa::ViewerPreferences preferences;
    Licasa::ImageResourcePolicy policy(preferences);
    const QString firstPath = images.filePath(QStringLiteral("neighbor-0.webp"));
    QImage source(3840, 2160, QImage::Format_RGB32);
    source.fill(QColor(30, 80, 140));
    QVERIFY(source.save(firstPath, "WEBP", 80));
    source = {};
    QList<QUrl> urls{QUrl::fromLocalFile(firstPath)};
    for (int index = 1; index < 4; ++index) {
        const QString path = images.filePath(QStringLiteral("neighbor-%1.webp").arg(index));
        QVERIFY(QFile::copy(firstPath, path));
        urls.append(QUrl::fromLocalFile(path));
    }

    const QSize target(1200, 675);
    Licasa::AsyncImageProvider minimumBudget(policy);
    minimumBudget.prepareNearbyPreviews(urls, target, 384);
    minimumBudget.waitForPendingWork();
    QVERIFY(!minimumBudget.hasNearbyPreview(urls.first()));

    Licasa::AsyncImageProvider provider(policy);
    provider.prepareNearbyPreviews(urls, target, 8192);
    provider.waitForPendingWork();
    for (int index = 0; index < 3; ++index) {
        QVERIFY(provider.hasNearbyPreview(urls.at(index)));
    }
    QVERIFY(!provider.hasNearbyPreview(urls.at(3)));
    QVERIFY(provider.nearbyPreviewBytes() <= 96 * 1024 * 1024);

    const quint64 hitsBefore = provider.nearbyPreviewHitCount();
    const QString request = QStringLiteral("1/") +
                            QString::fromLatin1(QUrl::toPercentEncoding(firstPath)) +
                            QStringLiteral("?licasa_stage=preview");
    std::unique_ptr<QQuickImageResponse> response(provider.requestImageResponse(request, target));
    provider.waitForPendingWork();
    QVERIFY2(response->errorString().isEmpty(), qPrintable(response->errorString()));
    std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
    QVERIFY(texture);
    QCOMPARE(texture->textureSize(), target);
    QVERIFY(provider.nearbyPreviewHitCount() > hitsBefore);
}

// Next shows a prepared preview for QOI, Netpbm, TGA and a single-frame GIF too. An
// animated GIF plays instead and gets none; XBM stays as it was.
void AsyncImageProviderTest::moreStillFormatsAreReadyOnNext_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<bool>("ready");
    for (const char* name : {"photo.ppm", "photo.pgm", "photo.pbm", "photo.pnm", "photo.qoi",
                             "photo.tga", "single.gif"}) {
        QTest::newRow(name) << QString::fromLatin1(name) << true;
    }
    QTest::newRow("animated.gif") << QStringLiteral("animated.gif") << false;
    QTest::newRow("photo.xbm") << QStringLiteral("photo.xbm") << false;
}

void AsyncImageProviderTest::moreStillFormatsAreReadyOnNext()
{
    QFETCH(QString, name);
    QFETCH(bool, ready);
    QTemporaryDir settings;
    QTemporaryDir images;
    QVERIFY(settings.isValid());
    QVERIFY(images.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    Licasa::ViewerPreferences preferences;
    Licasa::ImageResourcePolicy policy(preferences);
    Licasa::AsyncImageProvider provider(policy);
    const QString path = images.filePath(name);
    const QSize size(60, 40);
    QImage source(size, QImage::Format_RGB32);
    for (int y = 0; y < size.height(); ++y) {
        for (int x = 0; x < size.width(); ++x) {
            source.setPixel(x, y, qRgb(x * 4, y * 6, 128));
        }
    }
    QByteArray bytes;
    const QString suffix = name.section('.', -1);
    if (suffix == "qoi") {
        // QOI: header, one RGB chunk per pixel, end marker.
        bytes = "qoif" + QByteArray(8, '\0') + QByteArray::fromHex("0300");
        qToBigEndian<quint32>(quint32(size.width()), bytes.data() + 4);
        qToBigEndian<quint32>(quint32(size.height()), bytes.data() + 8);
        for (int y = 0; y < size.height(); ++y) {
            for (int x = 0; x < size.width(); ++x) {
                const QRgb pixel = source.pixel(x, y);
                bytes += char(0xfe);
                bytes += char(qRed(pixel));
                bytes += char(qGreen(pixel));
                bytes += char(qBlue(pixel));
            }
        }
        bytes += QByteArray::fromHex("0000000000000001");
    } else if (suffix == "tga") {
        // Uncompressed 24-bit TGA, first row on top, with the TrueVision 2.0 footer Qt needs.
        bytes = QByteArray::fromHex("000002000000000000000000") + QByteArray(4, '\0') +
                QByteArray::fromHex("1820");
        qToLittleEndian<quint16>(quint16(size.width()), bytes.data() + 12);
        qToLittleEndian<quint16>(quint16(size.height()), bytes.data() + 14);
        for (int y = 0; y < size.height(); ++y) {
            for (int x = 0; x < size.width(); ++x) {
                const QRgb pixel = source.pixel(x, y);
                bytes += char(qBlue(pixel));
                bytes += char(qGreen(pixel));
                bytes += char(qRed(pixel));
            }
        }
        bytes += QByteArray(8, '\0') + QByteArray("TRUEVISION-XFILE.") + '\0';
    } else if (suffix == "gif") {
        // One 1x1 frame; the animated file repeats it after the colour table.
        bytes = QByteArray::fromBase64("R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7");
        if (name == "animated.gif") {
            bytes = bytes.chopped(1) + bytes.mid(19, bytes.size() - 20) + ';';
        }
    }
    if (bytes.isEmpty()) {
        QVERIFY(source.save(path, suffix == "pnm" ? "ppm" : suffix.toLatin1().constData()));
    } else {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), bytes.size());
    }
    QImageReader check(path);
    QVERIFY2(check.canRead(), qPrintable(check.errorString()));
    QCOMPARE(check.imageCount() > 1, name == "animated.gif");

    const QUrl url = QUrl::fromLocalFile(path);
    const QSize requested(400, 300);
    provider.prepareNearbyPreviews({url}, requested, 384);
    provider.waitForPendingWork();
    QCOMPARE(provider.hasNearbyPreview(url), ready);
    if (!ready) {
        return;
    }
    const quint64 hitsBefore = provider.nearbyPreviewHitCount();
    std::unique_ptr<QQuickImageResponse> response(provider.requestImageResponse(
        QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path)) +
            QStringLiteral("?licasa_stage=preview"),
        requested));
    provider.waitForPendingWork();
    QVERIFY2(response->errorString().isEmpty(), qPrintable(response->errorString()));
    std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
    QVERIFY(texture);
    QCOMPARE(provider.nearbyPreviewHitCount(), hitsBefore + 1);
    QImageReader whole(path);
    const QImage expected = whole.read();
    QCOMPARE(texture->image().size(), expected.size());
    QCOMPARE(texture->image().convertToFormat(QImage::Format_RGB32).pixel(0, 0),
             expected.convertToFormat(QImage::Format_RGB32).pixel(0, 0));
}

#ifdef LICASA_HAVE_FAST_PNG_PREVIEW
void AsyncImageProviderTest::largePngGetsBoundedNearbyPreview()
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
    const QString path = images.filePath(QStringLiteral("neighbor.png"));
    QVERIFY(LicasaTest::writePlainLargePng(path, false));
    const QUrl url = QUrl::fromLocalFile(path);

    provider.prepareNearbyPreviews({url}, QSize(1000, 1000), 384);
    QTRY_VERIFY_WITH_TIMEOUT(provider.hasNearbyPreview(url), 5000);
    QVERIFY(provider.nearbyPreviewBytes() <= 5 * 1024 * 1024);
    provider.releasePictureResources();
    provider.waitForPendingWork();
}
#endif

void AsyncImageProviderTest::nearbyPreviewsKeepTinySourcesAtNativeSize_data()
{
    QTest::addColumn<int>("extent");
    QTest::newRow("one-pixel") << 1;
    QTest::newRow("two-pixel") << 2;
}

void AsyncImageProviderTest::nearbyPreviewsKeepTinySourcesAtNativeSize()
{
    QFETCH(int, extent);
    QTemporaryDir settings;
    QTemporaryDir images;
    QVERIFY(settings.isValid());
    QVERIFY(images.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    Licasa::ViewerPreferences preferences;
    Licasa::ImageResourcePolicy policy(preferences);
    Licasa::AsyncImageProvider provider(policy);
    const QString path = images.filePath(QStringLiteral("tiny-neighbor.png"));
    QImage source(extent, extent, QImage::Format_RGB32);
    source.setColorSpace(QColorSpace::SRgb);
    for (int y = 0; y < extent; ++y) {
        for (int x = 0; x < extent; ++x) {
            source.setPixel(x, y, qRgb(20 + x * 35, 40 + y * 45, 70 + x + y));
        }
    }
    QVERIFY(source.save(path));

    const QSize requested(1280, 960);
    provider.prepareNearbyPreviews({QUrl::fromLocalFile(path)}, requested, 384);
    provider.waitForPendingWork();
    QCOMPARE(provider.nearbyPreviewCount(), 1);
    QCOMPARE(provider.nearbyPreviewBytes(), qsizetype(extent * extent * 4));
    const quint64 hitsBefore = provider.nearbyPreviewHitCount();
    const QString id = QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path)) +
                       QStringLiteral("?licasa_stage=preview");
    std::unique_ptr<QQuickImageResponse> response(provider.requestImageResponse(id, requested));
    provider.waitForPendingWork();
    QVERIFY(response->errorString().isEmpty());
    std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
    QVERIFY(texture);
    QCOMPARE(texture->image().size(), source.size());
    for (int y = 0; y < extent; ++y) {
        for (int x = 0; x < extent; ++x) {
            QCOMPARE(texture->image().pixelColor(x, y), source.pixelColor(x, y));
        }
    }
    QVERIFY(provider.nearbyPreviewHitCount() > hitsBefore);
}

void AsyncImageProviderTest::nearbyPreviewsFollowViewportSizeChanges()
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
    const QString path = images.filePath(QStringLiteral("neighbor.png"));
    QImage source(256, 256, QImage::Format_RGB32);
    source.fill(Qt::green);
    QVERIFY(source.save(path));
    const QUrl url = QUrl::fromLocalFile(path);

    provider.prepareNearbyPreviews({url}, QSize(32, 32), 384);
    provider.waitForPendingWork();
    QVERIFY(provider.hasNearbyPreview(url));
    QCOMPARE(provider.nearbyPreviewBytes(), qsizetype(32 * 32 * 4));

    // A larger viewport must rebuild the same neighbor, rather than reuse
    // a smaller cached raster just because its file identity still matches.
    provider.prepareNearbyPreviews({url}, QSize(128, 128), 384);
    provider.waitForPendingWork();
    const QString id = QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path)) +
                       QStringLiteral("?licasa_stage=preview");
    const auto rasterFor = [&](const QSize& requested) {
        std::unique_ptr<QQuickImageResponse> response(provider.requestImageResponse(id, requested));
        provider.waitForPendingWork();
        if (!response->errorString().isEmpty()) {
            return QImage{};
        }
        std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
        return texture ? texture->image() : QImage{};
    };
    const QImage grown = rasterFor(QSize(128, 128));
    QCOMPARE(grown.size(), QSize(128, 128));
    QCOMPARE(grown.pixelColor(0, 0), QColor(Qt::green));
    QCOMPARE(provider.nearbyPreviewBytes(), qsizetype(128 * 128 * 4));

    // A smaller viewport can reuse the prepared raster without another
    // decode. Partial growth still fits its actual preparation size.
    provider.prepareNearbyPreviews({url}, QSize(16, 16), 384);
    provider.waitForPendingWork();
    QCOMPARE(provider.nearbyPreviewBytes(), qsizetype(128 * 128 * 4));
    QCOMPARE(rasterFor(QSize(16, 16)).size(), QSize(128, 128));
    provider.prepareNearbyPreviews({url}, QSize(96, 96), 384);
    provider.waitForPendingWork();
    QCOMPARE(provider.nearbyPreviewBytes(), qsizetype(128 * 128 * 4));
    QCOMPARE(rasterFor(QSize(96, 96)).size(), QSize(128, 128));

    provider.prepareNearbyPreviews({url}, QSize(192, 192), 384);
    provider.waitForPendingWork();
    QCOMPARE(provider.nearbyPreviewBytes(), qsizetype(192 * 192 * 4));
    const QImage regrown = rasterFor(QSize(192, 192));
    QCOMPARE(regrown.size(), QSize(192, 192));
    QCOMPARE(regrown.pixelColor(0, 0), QColor(Qt::green));

    provider.prepareNearbyPreviews({url}, QSize(192, 192), 0);
    provider.waitForPendingWork();
    QCOMPARE(provider.nearbyPreviewCount(), 0);
    QCOMPARE(provider.nearbyPreviewBytes(), qsizetype(0));
    provider.prepareNearbyPreviews({url}, QSize(32, 32), 384);
    provider.waitForPendingWork();
    QCOMPARE(provider.nearbyPreviewBytes(), qsizetype(32 * 32 * 4));
    provider.releasePictureResources();
    provider.waitForPendingWork();
    QCOMPARE(provider.nearbyPreviewCount(), 0);
    QCOMPARE(provider.nearbyPreviewBytes(), qsizetype(0));
}

void AsyncImageProviderTest::nearbyPreviewsStayWithinTheSelectedMemoryBudget()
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
    QList<QUrl> firstWindow;
    QList<QUrl> secondWindow;
    for (int index = 0; index < 11; ++index) {
        const QString path = images.filePath(QStringLiteral("photo-%1.png").arg(index));
        QImage image(800, 800, QImage::Format_ARGB32);
        image.fill(QColor::fromRgb(index * 12, 30, 90));
        QVERIFY(image.save(path));
        const QUrl url = QUrl::fromLocalFile(path);
        if (index < 10) {
            firstWindow.append(url);
        }
        if (index > 0) {
            secondWindow.append(url);
        }
    }

    provider.prepareNearbyPreviews(firstWindow, QSize(1200, 1200), 384);
    provider.waitForPendingWork();
    QCOMPARE(provider.nearbyPreviewCount(), 10);
    QVERIFY(provider.nearbyPreviewBytes() <= 48 * 1024 * 1024);
    QVERIFY(provider.hasNearbyPreview(firstWindow.first()));

    const QString originalPath = firstWindow.first().toLocalFile();
    const QString replacementPath = images.filePath(QStringLiteral("replacement.png"));
    QVERIFY(QFile::copy(originalPath, replacementPath));
    QVERIFY(QFile::remove(originalPath));
    QVERIFY(QFile::rename(replacementPath, originalPath));
    QVERIFY(!provider.hasNearbyPreview(firstWindow.first()));

    provider.prepareNearbyPreviews(secondWindow, QSize(1200, 1200), 384);
    provider.waitForPendingWork();
    QCOMPARE(provider.nearbyPreviewCount(), 10);
    QVERIFY(!provider.hasNearbyPreview(firstWindow.first()));
    QVERIFY(provider.hasNearbyPreview(secondWindow.last()));

    QImage changed(799, 800, QImage::Format_ARGB32);
    changed.fill(Qt::green);
    QVERIFY(changed.save(secondWindow.last().toLocalFile()));
    QVERIFY(!provider.hasNearbyPreview(secondWindow.last()));

    const QString hugePath = images.filePath(QStringLiteral("huge.png"));
    QImage huge(1600, 1600, QImage::Format_ARGB32);
    huge.fill(Qt::blue);
    QVERIFY(huge.save(hugePath));
    provider.prepareNearbyPreviews({QUrl::fromLocalFile(hugePath)}, QSize(1200, 1200), 384);
    provider.waitForPendingWork();
    QVERIFY(!provider.hasNearbyPreview(QUrl::fromLocalFile(hugePath)));
    QVERIFY(provider.nearbyPreviewBytes() <= 48 * 1024 * 1024);

    provider.prepareNearbyPreviews({secondWindow.last()}, QSize(400, 400), 384);
    provider.waitForPendingWork();
    QVERIFY(provider.hasNearbyPreview(secondWindow.last()));
    const QString requestId =
        QStringLiteral("1/") +
        QString::fromLatin1(QUrl::toPercentEncoding(secondWindow.last().toLocalFile())) +
        QStringLiteral("?licasa_stage=preview");
    const quint64 hitsBeforeResponse = provider.nearbyPreviewHitCount();
    std::unique_ptr<QQuickImageResponse> response(
        provider.requestImageResponse(requestId, QSize(1200, 1200)));
    provider.waitForPendingWork();
    QVERIFY(response->errorString().isEmpty());
    QVERIFY(provider.nearbyPreviewHitCount() > hitsBeforeResponse);

    provider.releasePictureResources();
    provider.waitForPendingWork();
    QCOMPARE(provider.nearbyPreviewCount(), 0);
}
