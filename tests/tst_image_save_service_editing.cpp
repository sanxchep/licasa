// Edit parameters and pixels: sharpening, cropping and untrusted values.

#include "tst_image_save_service.h"

#include "export/image_save_service.h"
#include "imaging/image_edit_pipeline.h"

#include <QColorSpace>
#include <QFileInfo>
#include <QImage>
#include <QImageWriter>
#include <QMutexLocker>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>

void ImageSaveServiceTest::sharpenMatchesOriginalPixelStencil()
{
    QRandomGenerator random(0x51a4u);
    for (const QSize size : {QSize(1, 7), QSize(7, 2), QSize(3, 3), QSize(4, 5), QSize(37, 29)}) {
        QImage raster(size, QImage::Format_ARGB32);
        for (int y = 0; y < raster.height(); ++y) {
            auto* row = reinterpret_cast<QRgb*>(raster.scanLine(y));
            for (int x = 0; x < raster.width(); ++x) {
                row[x] = random.generate();
            }
        }
        for (const auto format : {QImage::Format_ARGB32, QImage::Format_ARGB32_Premultiplied,
                                  QImage::Format_RGB888, QImage::Format_RGBA64}) {
            const QImage source = raster.convertToFormat(format);
            for (const double amount : {0.01, 0.5, 1.0}) {
                QImage actual = source;
                actual.setColorSpace(QColorSpace::SRgb);
                actual.setDevicePixelRatio(1.5);
                actual.setText(QStringLiteral("caption"), QStringLiteral("preserved"));
                const QImage original = actual.copy();
                QImage expected = original;
                if (size.width() >= 3 && size.height() >= 3) {
                    const QImage pixels = original.convertToFormat(QImage::Format_ARGB32);
                    expected = pixels.copy();
                    for (int y = 1; y < size.height() - 1; ++y) {
                        for (int x = 1; x < size.width() - 1; ++x) {
                            const QColor center = pixels.pixelColor(x, y);
                            const QColor neighbors[] = {
                                pixels.pixelColor(x - 1, y), pixels.pixelColor(x + 1, y),
                                pixels.pixelColor(x, y - 1), pixels.pixelColor(x, y + 1)};
                            const auto channel = [&](int component) {
                                const auto value = [component](const QColor& color) {
                                    return component == 0   ? color.red()
                                           : component == 1 ? color.green()
                                                            : color.blue();
                                };
                                const int c = value(center);
                                int detail = 4 * c;
                                for (const auto& neighbor : neighbors) {
                                    detail -= value(neighbor);
                                }
                                return int(std::clamp(std::round(c + detail * (amount * 0.48)), 0.0,
                                                      255.0));
                            };
                            expected.setPixel(
                                x, y, qRgba(channel(0), channel(1), channel(2), center.alpha()));
                        }
                    }
                }
                Licasa::ImageEditParameters parameters;
                parameters.sharpen = amount;
                QVERIFY(Licasa::applyImageEdits(actual, parameters));
                QCOMPARE(actual, expected);
                QCOMPARE(actual.colorSpace(), original.colorSpace());
                QCOMPARE(actual.devicePixelRatio(), original.devicePixelRatio());
                QCOMPARE(actual.text(QStringLiteral("caption")),
                         original.text(QStringLiteral("caption")));
                QCOMPARE(source, raster.convertToFormat(format));
            }
        }
    }
}

void ImageSaveServiceTest::sharpenReusesOwnedRasterAndDetachesSharedRaster()
{
    QImage owned(257, 129, QImage::Format_ARGB32);
    owned.fill(qRgba(50, 100, 150, 200));
    const uchar* storage = owned.constBits();
    Licasa::ImageEditParameters parameters;
    parameters.sharpen = 0.7;
    QVERIFY(Licasa::applyImageEdits(owned, parameters));
    QCOMPARE(owned.constBits(), storage);

    const QImage shared = owned;
    const QImage unchanged = shared.copy();
    QVERIFY(Licasa::applyImageEdits(owned, parameters));
    QVERIFY(owned.constBits() != shared.constBits());
    QCOMPARE(shared, unchanged);
}

void ImageSaveServiceTest::cropSizeEstimateMatchesSavedBytes()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString sourcePath = directory.filePath(QStringLiteral("source.png"));
    QImage source(257, 193, QImage::Format_RGB32);
    QRandomGenerator random(0x9123u);
    for (int y = 0; y < source.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(source.scanLine(y));
        for (int x = 0; x < source.width(); ++x) {
            row[x] = qRgb(random.bounded(256), random.bounded(256), random.bounded(256));
        }
    }
    QVERIFY(source.save(sourcePath));

    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy estimates(&service, &Licasa::ImageSaveService::sizeEstimateReady);
    QSignalSpy saved(&service, &Licasa::ImageSaveService::saveCompleted);
    QSignalSpy failures(&service, &Licasa::ImageSaveService::saveFailed);
    const QUrl sourceUrl = QUrl::fromLocalFile(sourcePath);
    const auto formats = QImageWriter::supportedImageFormats();
    int requestId = 0;
    for (const QByteArray& format : {QByteArrayLiteral("original"), QByteArrayLiteral("png"),
                                     QByteArrayLiteral("jpeg"), QByteArrayLiteral("webp")}) {
        if (format != QByteArrayLiteral("original") && !formats.contains(format)) {
            continue;
        }
        for (const qreal cropX : {0.12, 0.37}) {
            const QVariantMap edits{
                {QStringLiteral("cropX"), cropX},    {QStringLiteral("cropY"), 0.19},
                {QStringLiteral("cropWidth"), 0.48}, {QStringLiteral("cropHeight"), 0.61},
                {QStringLiteral("quarterTurns"), 1}, {QStringLiteral("exposure"), 0.15}};
            const QVariantMap exportValues{{QStringLiteral("format"), format},
                                           {QStringLiteral("scale"), 0.75},
                                           {QStringLiteral("quality"), cropX < 0.2 ? 77 : 92}};
            service.estimateSize(sourceUrl, ++requestId, edits, exportValues);
            QTRY_COMPARE_WITH_TIMEOUT(estimates.count(), 1, 15000);
            const QList<QVariant> estimate = estimates.takeFirst();
            QCOMPARE(estimate.at(1).toInt(), requestId);
            QVERIFY(estimate.at(3).toString().isEmpty());
            const qint64 estimatedBytes = estimate.at(2).toLongLong();
            QVERIFY(estimatedBytes > 0);

            const QString destination = directory.filePath(
                QStringLiteral("result-%1-%2.%3")
                    .arg(QString::fromLatin1(format))
                    .arg(cropX)
                    .arg(format == QByteArrayLiteral("original") ? QStringLiteral("png")
                                                                 : QString::fromLatin1(format)));
            QVERIFY(service.save(sourceUrl, QUrl::fromLocalFile(destination), edits, exportValues));
            QTRY_COMPARE_WITH_TIMEOUT(saved.count(), 1, 15000);
            QVERIFY(failures.isEmpty());
            const QString savedPath = saved.takeFirst().at(1).toUrl().toLocalFile();
            QCOMPARE(QFileInfo(savedPath).size(), estimatedBytes);
        }
    }
    QVERIFY(requestId >= 6);
}

void ImageSaveServiceTest::cropSizeEstimateKeepsLatestQueuedCrop()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString sourcePath = directory.filePath(QStringLiteral("source.png"));
    QImage source(96, 64, QImage::Format_RGB32);
    source.fill(Qt::darkMagenta);
    QVERIFY(source.save(sourcePath));
    const QUrl sourceUrl = QUrl::fromLocalFile(sourcePath);

    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy estimates(&service, &Licasa::ImageSaveService::sizeEstimateReady);
    QMutexLocker gate(&resourcePolicy_->processingMutex());
    service.estimateSize(sourceUrl, 1, {{QStringLiteral("cropWidth"), 0.9}}, {});
    service.estimateSize(sourceUrl, 2, {{QStringLiteral("cropWidth"), 0.7}}, {});
    service.estimateSize(sourceUrl, 3, {{QStringLiteral("cropWidth"), 0.5}}, {});
    gate.unlock();
    QTRY_COMPARE_WITH_TIMEOUT(estimates.count(), 2, 15000);
    QCOMPARE(estimates.at(0).at(1).toInt(), 1);
    QCOMPARE(estimates.at(1).at(1).toInt(), 3);
    QVERIFY(estimates.at(0).at(2).toLongLong() > 0);
    QVERIFY(estimates.at(1).at(2).toLongLong() > 0);
}

void ImageSaveServiceTest::cropSizeEstimateUsesSuggestedFormatForOtherSources()
{
    if (!QImageWriter::supportedImageFormats().contains(QByteArrayLiteral("bmp"))) {
        QSKIP("BMP writer is unavailable");
    }
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString sourcePath = directory.filePath(QStringLiteral("source.bmp"));
    QImage source(113, 71, QImage::Format_RGB32);
    source.fill(Qt::cyan);
    QVERIFY(source.save(sourcePath));
    const QUrl sourceUrl = QUrl::fromLocalFile(sourcePath);
    const QVariantMap edits{{QStringLiteral("cropX"), 0.1}, {QStringLiteral("cropWidth"), 0.65}};
    const QVariantMap exportValues{{QStringLiteral("format"), QStringLiteral("original")}};

    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy estimates(&service, &Licasa::ImageSaveService::sizeEstimateReady);
    QSignalSpy saved(&service, &Licasa::ImageSaveService::saveCompleted);
    service.estimateSize(sourceUrl, 1, edits, exportValues);
    QTRY_COMPARE_WITH_TIMEOUT(estimates.count(), 1, 15000);
    const qint64 estimatedBytes = estimates.first().at(2).toLongLong();
    QVERIFY(estimatedBytes > 0);
    QVERIFY(service.save(sourceUrl,
                         QUrl::fromLocalFile(directory.filePath(QStringLiteral("edited.bmp"))),
                         edits, exportValues));
    QTRY_COMPARE_WITH_TIMEOUT(saved.count(), 1, 15000);
    QCOMPARE(QFileInfo(saved.first().at(1).toUrl().toLocalFile()).size(), estimatedBytes);
}

void ImageSaveServiceTest::previewAndSaveParametersUseTheSamePipeline()
{
    QImage source(12, 8, QImage::Format_ARGB32);
    source.fill(QColor(80, 120, 180, 137));

    const QString query = QStringLiteral("b=0.15&c=0.10&hi=-0.20&sh=0.12&s=0.08&vib=0.18&"
                                         "w=0.05&t=-0.03&blur=0.04&sharp=0.20&vig=0.10&"
                                         "r=1&fh=1&fv=0&cx=0.25&cy=0.25&cw=0.5&ch=0.5");
    const QVariantMap values{
        {QStringLiteral("exposure"), 0.15},       {QStringLiteral("contrast"), 0.10},
        {QStringLiteral("highlights"), -0.20},    {QStringLiteral("shadows"), 0.12},
        {QStringLiteral("saturation"), 0.08},     {QStringLiteral("vibrance"), 0.18},
        {QStringLiteral("warmth"), 0.05},         {QStringLiteral("tint"), -0.03},
        {QStringLiteral("soften"), 0.04},         {QStringLiteral("sharpen"), 0.20},
        {QStringLiteral("vignette"), 0.10},       {QStringLiteral("quarterTurns"), 1},
        {QStringLiteral("flipHorizontal"), true}, {QStringLiteral("flipVertical"), false},
        {QStringLiteral("cropX"), 0.25},          {QStringLiteral("cropY"), 0.25},
        {QStringLiteral("cropWidth"), 0.5},       {QStringLiteral("cropHeight"), 0.5},
    };

    QImage preview = source;
    QImage saved = source;
    Licasa::applyImageEdits(preview, Licasa::editParametersFromQuery(query));
    Licasa::applyImageEdits(saved, Licasa::editParametersFromMap(values));

    QCOMPARE(preview, saved);
    QCOMPARE(preview.size(), QSize(4, 6));
    QCOMPARE(preview.pixelColor(1, 1).alpha(), 137);
}

void ImageSaveServiceTest::normalizesUntrustedEditAndExportValues()
{
    const qreal nan = std::numeric_limits<qreal>::quiet_NaN();
    const qreal infinity = std::numeric_limits<qreal>::infinity();
    const QVariantMap edits{
        {QStringLiteral("exposure"), infinity},   {QStringLiteral("contrast"), 4.0},
        {QStringLiteral("highlights"), -4.0},     {QStringLiteral("soften"), -2.0},
        {QStringLiteral("sharpen"), infinity},    {QStringLiteral("vignette"), 5.0},
        {QStringLiteral("quarterTurns"), -5},     {QStringLiteral("cropX"), 0.9},
        {QStringLiteral("cropY"), nan},           {QStringLiteral("cropWidth"), 0.8},
        {QStringLiteral("cropHeight"), infinity},
    };

    const Licasa::ImageEditParameters parameters = Licasa::editParametersFromMap(edits);
    QCOMPARE(parameters.exposure, 0.0);
    QCOMPARE(parameters.contrast, 1.0);
    QCOMPARE(parameters.highlights, -1.0);
    QCOMPARE(parameters.soften, 0.0);
    QCOMPARE(parameters.sharpen, 0.0);
    QCOMPARE(parameters.vignette, 1.0);
    QCOMPARE(parameters.quarterTurns, 3);
    QCOMPARE(parameters.cropX, 0.9);
    QCOMPARE(parameters.cropY, 0.0);
    QVERIFY(qAbs(parameters.cropWidth - 0.1) < 0.000001);
    QCOMPARE(parameters.cropHeight, 1.0);

    const Licasa::ImageExportOptions nonFiniteExport = Licasa::exportOptionsFromMap({
        {QStringLiteral("scale"), infinity},
        {QStringLiteral("quality"), -20},
        {QStringLiteral("format"), QStringLiteral("GIF")},
    });
    QCOMPARE(nonFiniteExport.scale, 1.0);
    QCOMPARE(nonFiniteExport.quality, 1);
    QCOMPARE(nonFiniteExport.format, QByteArrayLiteral("gif"));

    const Licasa::ImageExportOptions boundedExport = Licasa::exportOptionsFromMap({
        {QStringLiteral("scale"), 40.0},
        {QStringLiteral("quality"), 400},
        {QStringLiteral("format"), QStringLiteral("JPG")},
    });
    QCOMPARE(boundedExport.scale, 2.0);
    QCOMPARE(boundedExport.quality, 100);
    QCOMPARE(boundedExport.format, QByteArrayLiteral("jpeg"));
}

void ImageSaveServiceTest::handlesNonFiniteDirectEditParameters()
{
    QImage image(64, 48, QImage::Format_ARGB32);
    image.fill(QColor(20, 80, 160, 170));

    const qreal nan = std::numeric_limits<qreal>::quiet_NaN();
    const qreal infinity = std::numeric_limits<qreal>::infinity();
    Licasa::ImageEditParameters parameters;
    parameters.exposure = nan;
    parameters.contrast = infinity;
    parameters.highlights = -infinity;
    parameters.soften = nan;
    parameters.sharpen = infinity;
    parameters.vignette = nan;
    parameters.cropX = infinity;
    parameters.cropY = nan;
    parameters.cropWidth = -infinity;
    parameters.cropHeight = infinity;

    QVERIFY(Licasa::applyImageEdits(image, parameters));
    QVERIFY(!image.isNull());
    QVERIFY(image.width() > 0);
    QVERIFY(image.height() > 0);
}

void ImageSaveServiceTest::honorsPreCancelledEditsWithoutMutation()
{
    QImage image(24, 18, QImage::Format_ARGB32);
    image.fill(Qt::darkMagenta);
    const QImage original = image;
    const std::atomic_bool cancelled = true;

    Licasa::ImageEditParameters parameters;
    parameters.exposure = 0.8;
    QVERIFY(!Licasa::applyImageEdits(image, parameters, &cancelled));
    QCOMPARE(image, original);
}

void ImageSaveServiceTest::randomizedEditInputsRemainBounded()
{
    QImage source(80, 60, QImage::Format_ARGB32);
    source.fill(QColor(90, 130, 210, 151));
    QRandomGenerator random(0x51CA5A);

    const auto randomValue = [&random]() { return random.generateDouble() * 8.0 - 4.0; };

    for (int iteration = 0; iteration < 192; ++iteration) {
        Licasa::ImageEditParameters parameters;
        parameters.exposure = randomValue();
        parameters.contrast = randomValue();
        parameters.highlights = randomValue();
        parameters.shadows = randomValue();
        parameters.saturation = randomValue();
        parameters.vibrance = randomValue();
        parameters.warmth = randomValue();
        parameters.tint = randomValue();
        parameters.soften = randomValue();
        parameters.sharpen = randomValue();
        parameters.vignette = randomValue();
        parameters.quarterTurns = static_cast<int>(random.bounded(2001)) - 1000;
        parameters.flipHorizontal = random.bounded(2) != 0;
        parameters.flipVertical = random.bounded(2) != 0;
        parameters.cropX = randomValue();
        parameters.cropY = randomValue();
        parameters.cropWidth = randomValue();
        parameters.cropHeight = randomValue();
        if (iteration % 17 == 0) {
            parameters.exposure = std::numeric_limits<qreal>::quiet_NaN();
            parameters.cropWidth = std::numeric_limits<qreal>::infinity();
        }

        QImage result = source;
        QVERIFY2(Licasa::applyImageEdits(result, parameters),
                 qPrintable(QStringLiteral("edit iteration %1 failed").arg(iteration)));
        QVERIFY(!result.isNull());
        QVERIFY(result.width() > 0);
        QVERIFY(result.height() > 0);
        QVERIFY(static_cast<qint64>(result.width()) * result.height() <=
                static_cast<qint64>(source.width()) * source.height());
    }
}
