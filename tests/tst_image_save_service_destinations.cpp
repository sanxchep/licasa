// Writing the file: atomic commit, destinations and motion frames.

#include "tst_image_save_service.h"

#include "export/image_save_operations.h"
#include "export/image_save_service.h"
#include "imaging/image_edit_pipeline.h"

#include <QColorSpace>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageWriter>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#if defined(Q_OS_UNIX)
#include "file_size_limit.h"
#include <unistd.h>
#endif

// A write that stops part way (a full disk or a quota) must fail and leave the
// original as it was: with output smaller than the write buffer, larger than it,
// and when only the last bytes do not fit.
void ImageSaveServiceTest::shortWriteNeverReplacesTheOriginal_data()
{
    QTest::addColumn<QByteArray>("suffix");
    QTest::addColumn<int>("side");
    QTest::addColumn<bool>("onlyTheEnd");
    for (const char* suffix : {"png", "jpg", "webp", "bmp", "tiff", "ppm"}) {
        QTest::addRow("%s-small", suffix) << QByteArray(suffix) << 16 << false;
        QTest::addRow("%s-large", suffix) << QByteArray(suffix) << 256 << false;
        QTest::addRow("%s-large-end", suffix) << QByteArray(suffix) << 256 << true;
    }
}

void ImageSaveServiceTest::shortWriteNeverReplacesTheOriginal()
{
#if defined(Q_OS_UNIX)
    QFETCH(QByteArray, suffix);
    QFETCH(int, side);
    QFETCH(bool, onlyTheEnd);
    const QByteArray writer = suffix == "jpg" ? QByteArray("jpeg") : suffix;
    if (!QImageWriter::supportedImageFormats().contains(writer)) {
        QSKIP("This Qt installation has no writer for the format.");
    }
    QTemporaryDir directory;
    const QString name = QStringLiteral("source.") + QString::fromLatin1(suffix);
    const QString path = directory.filePath(name);
    QImage image(side, side, QImage::Format_RGB32);
    QRandomGenerator random(7);
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            image.setPixel(x, y, 0xff000000U | random.generate());
        }
    }
    QVERIFY(image.save(path, writer.constData()));
    const QByteArray original = contentsOf(path);
    QVERIFY(original.size() > 48);

    const auto save = [&](const QString& destination) {
        return Licasa::ImageSaveOperations::writeEditedImage(
            path, destination, Licasa::editParametersFromMap({{"quarterTurns", 1}}),
            Licasa::exportOptionsFromMap({}), 100);
    };
    rlim_t room = 48;
    if (onlyTheEnd) {
        const QString preview =
            directory.filePath(QStringLiteral("preview.") + QString::fromLatin1(suffix));
        QVERIFY(save(preview).errorMessage.isEmpty());
        room = rlim_t(QFileInfo(preview).size() - 16);
        QVERIFY(QFile::remove(preview));
    }

    Licasa::ImageSaveOperations::ImageSaveResult result;
    {
        const FileSizeLimit limit(room);
        QVERIFY(limit.active());
        result = save(path);
    }

    QVERIFY2(!result.errorMessage.isEmpty(), "A truncated file was reported as saved");
    QVERIFY2(contentsOf(path) == original, "The original was replaced");
    QCOMPARE(QDir(directory.path()).entryList(QDir::Files | QDir::Hidden), QStringList{name});
#else
    QSKIP("Needs a POSIX file size limit.");
#endif
}

void ImageSaveServiceTest::overwritesOriginalAtomicallyWithRotation()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    const QString sourcePath = directory.filePath(QStringLiteral("source.png"));
    QImage source(2, 3, QImage::Format_ARGB32);
    source.fill(Qt::transparent);
    source.setPixelColor(0, 0, Qt::red);
    source.setPixelColor(1, 0, Qt::green);
    source.setPixelColor(0, 1, Qt::blue);
    source.setPixelColor(1, 1, Qt::yellow);
    source.setPixelColor(0, 2, Qt::cyan);
    source.setPixelColor(1, 2, Qt::magenta);
    QVERIFY(source.save(sourcePath));

    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy completed(&service, &Licasa::ImageSaveService::saveCompleted);
    QSignalSpy failed(&service, &Licasa::ImageSaveService::saveFailed);
    const QUrl sourceUrl = QUrl::fromLocalFile(sourcePath);

    const QVariantMap edits{{QStringLiteral("quarterTurns"), 1}};
    QVERIFY(service.save(sourceUrl, sourceUrl, edits, {}));
    QVERIFY(service.busy());
    QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 5000);
    QCOMPARE(failed.count(), 0);
    QVERIFY(!service.busy());

    const QImage saved(sourcePath);
    QVERIFY(!saved.isNull());
    QCOMPARE(saved.size(), QSize(3, 2));
    QCOMPARE(completed.first().at(1).toUrl(), sourceUrl);
}

void ImageSaveServiceTest::appendsAWritableExtensionForSaveAs()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    const QString sourcePath = directory.filePath(QStringLiteral("source.png"));
    QImage source(4, 2, QImage::Format_RGB32);
    source.fill(Qt::darkCyan);
    QVERIFY(source.save(sourcePath));

    const QString requestedPath = directory.filePath(QStringLiteral("copy"));
    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy completed(&service, &Licasa::ImageSaveService::saveCompleted);
    QSignalSpy failed(&service, &Licasa::ImageSaveService::saveFailed);

    QVERIFY(
        service.save(QUrl::fromLocalFile(sourcePath), QUrl::fromLocalFile(requestedPath), {}, {}));
    QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 5000);
    QCOMPARE(failed.count(), 0);

    const QUrl actualDestination = completed.first().at(1).toUrl();
    QVERIFY(actualDestination.toLocalFile().endsWith(QStringLiteral("copy.png")));
    QVERIFY(!QImage(actualDestination.toLocalFile()).isNull());
}

void ImageSaveServiceTest::cropsScalesAndForcesRequestedFormat()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    const QString sourcePath = directory.filePath(QStringLiteral("source.png"));
    QImage source(100, 80, QImage::Format_ARGB32);
    source.fill(Qt::cyan);
    QVERIFY(source.save(sourcePath));

    const QString requestedPath = directory.filePath(QStringLiteral("export.png"));
    const QVariantMap edits{
        {QStringLiteral("cropX"), 0.25},    {QStringLiteral("cropY"), 0.25},
        {QStringLiteral("cropWidth"), 0.5}, {QStringLiteral("cropHeight"), 0.5},
        {QStringLiteral("sharpen"), 0.2},
    };
    const QVariantMap exportOptions{
        {QStringLiteral("scale"), 0.5},
        {QStringLiteral("quality"), 82},
        {QStringLiteral("format"), QStringLiteral("jpeg")},
    };

    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy completed(&service, &Licasa::ImageSaveService::saveCompleted);
    QSignalSpy failed(&service, &Licasa::ImageSaveService::saveFailed);
    QVERIFY(service.save(QUrl::fromLocalFile(sourcePath), QUrl::fromLocalFile(requestedPath), edits,
                         exportOptions));
    QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 5000);
    QCOMPARE(failed.count(), 0);

    const QString destination = completed.first().at(1).toUrl().toLocalFile();
    QVERIFY(destination.endsWith(QStringLiteral("export.jpg")));
    const QImage saved(destination);
    QVERIFY(!saved.isNull());
    QCOMPARE(saved.size(), QSize(25, 20));
}

void ImageSaveServiceTest::savesOwnedMotionFrameAsIndependentCopy()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    const QString sourcePath = directory.filePath(QStringLiteral("motion-source.jpg"));
    QFile source(sourcePath);
    QVERIFY(source.open(QIODevice::WriteOnly));
    const QByteArray sentinel = QByteArrayLiteral("original-motion-photo-sentinel");
    QCOMPARE(source.write(sentinel), sentinel.size());
    source.close();

    QImage image(24, 12, QImage::Format_RGBA8888);
    image.fill(QColor(20, 80, 160, 220));
    image.setColorSpace(QColorSpace::SRgb);

    Licasa::MotionPhotoFrameRaster frame;
    frame.rgba8888 =
        QByteArray(reinterpret_cast<const char*>(image.constBits()), image.sizeInBytes());
    frame.iccProfile = image.colorSpace().iccProfile();
    frame.size = image.size();
    frame.bytesPerLine = image.bytesPerLine();
    frame.timestampUs = 42000;
    QVERIFY(frame.isValid());

    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy ordinaryCompleted(&service, &Licasa::ImageSaveService::saveCompleted);
    QSignalSpy ordinaryFailed(&service, &Licasa::ImageSaveService::saveFailed);
    QSignalSpy frameCompleted(&service, &Licasa::ImageSaveService::frameSaveCompleted);
    QSignalSpy frameFailed(&service, &Licasa::ImageSaveService::frameSaveFailed);

    const QUrl sourceUrl = QUrl::fromLocalFile(sourcePath);
    const QString requestedPath = directory.filePath(QStringLiteral("selected-frame.png"));
    QVERIFY(service.saveFrameCopy(
        sourceUrl, QUrl::fromLocalFile(requestedPath), std::move(frame),
        {{QStringLiteral("format"), QStringLiteral("png")}, {QStringLiteral("scale"), 0.5}}));
    QVERIFY(service.busy());
    QTRY_COMPARE_WITH_TIMEOUT(frameCompleted.count(), 1, 5000);
    QCOMPARE(frameFailed.count(), 0);
    QCOMPARE(ordinaryCompleted.count(), 0);
    QCOMPARE(ordinaryFailed.count(), 0);
    QVERIFY(!service.busy());

    const QString destination = frameCompleted.first().at(1).toUrl().toLocalFile();
    QVERIFY(destination.endsWith(QStringLiteral("selected-frame.png")));
    const QImage saved(destination);
    QVERIFY(!saved.isNull());
    QCOMPARE(saved.size(), QSize(12, 6));

    QFile original(sourcePath);
    QVERIFY(original.open(QIODevice::ReadOnly));
    QCOMPARE(original.readAll(), sentinel);
}

void ImageSaveServiceTest::frameRejectsUnconfirmedResolvedDestination()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString base = directory.filePath("frame");
    const QString target = base + ".png";
    const QByteArray sentinel("existing frame must survive");
    QFile existing(target);
    QVERIFY(existing.open(QIODevice::WriteOnly));
    QCOMPARE(existing.write(sentinel), sentinel.size());
    existing.close();
    QImage pixels(8, 8, QImage::Format_RGBA8888);
    pixels.fill(Qt::red);
    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy completed(&service, &Licasa::ImageSaveService::frameSaveCompleted);
    QSignalSpy failed(&service, &Licasa::ImageSaveService::frameSaveFailed);
    const QUrl source = QUrl::fromLocalFile(directory.filePath("source.jpg"));
    QFile sourceFile(source.toLocalFile());
    QVERIFY(sourceFile.open(QIODevice::WriteOnly));
    QCOMPARE(sourceFile.write("source"), qint64(6));
    sourceFile.close();
    QVERIFY(service.saveFrameCopy(source, QUrl::fromLocalFile(base), frameFromImage(pixels), {}));
    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 5000);
    QCOMPARE(completed.count(), 0);
    QVERIFY(failed.first().at(1).toString().contains("extension"));
    QVERIFY(existing.open(QIODevice::ReadOnly));
    QCOMPARE(existing.readAll(), sentinel);
    existing.close();
    QVERIFY(service.saveFrameCopy(source, QUrl::fromLocalFile(target), frameFromImage(pixels), {}));
    QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 5000);
    QCOMPARE(completed.first().at(1).toUrl(), QUrl::fromLocalFile(target));
    QCOMPARE(QImage(target).pixelColor(0, 0), QColor(Qt::red));
}

void ImageSaveServiceTest::frameRejectsSourceAndAliases()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath("source.png");
    const QByteArray sentinel("motion-photo source bytes");
    QFile source(path);
    QVERIFY(source.open(QIODevice::WriteOnly));
    QCOMPARE(source.write(sentinel), sentinel.size());
    source.close();
    QStringList destinations{path, directory.filePath("./source.png")};
#if defined(Q_OS_UNIX)
    const QString symbolic = directory.filePath("symbolic.png");
    const QString hard = directory.filePath("hard.png");
    QCOMPARE(
        ::symlink(QFile::encodeName(path).constData(), QFile::encodeName(symbolic).constData()), 0);
    QCOMPARE(::link(QFile::encodeName(path).constData(), QFile::encodeName(hard).constData()), 0);
    destinations << symbolic << hard;
#endif
    QImage pixels(8, 8, QImage::Format_RGBA8888);
    pixels.fill(Qt::red);
    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy completed(&service, &Licasa::ImageSaveService::frameSaveCompleted);
    QSignalSpy failed(&service, &Licasa::ImageSaveService::frameSaveFailed);
    for (const QString& destination : destinations) {
        QVERIFY(service.saveFrameCopy(QUrl::fromLocalFile(path), QUrl::fromLocalFile(destination),
                                      frameFromImage(pixels), {}));
        QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 5000);
        QVERIFY(!failed.isEmpty());
        QCOMPARE(completed.count(), 0);
        QVERIFY(source.open(QIODevice::ReadOnly));
        QCOMPARE(source.readAll(), sentinel);
        source.close();
    }
    QCOMPARE(failed.count(), destinations.size());
}

void ImageSaveServiceTest::editedCopyRejectsSuffixlessWithoutTouchingExistingFile()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString source = directory.filePath("source.png");
    QImage pixels(8, 8, QImage::Format_RGBA8888);
    pixels.fill(Qt::red);
    QVERIFY(pixels.save(source));
    const QString target = directory.filePath("chosen.png");
    const QByteArray sentinel("existing target");
    QFile file(target);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(sentinel), sentinel.size());
    file.close();
    const auto result = Licasa::ImageSaveOperations::writeEditedImage(
        source, directory.filePath("chosen"), {},
        Licasa::exportOptionsFromMap({{"copyOnly", true}, {"format", "png"}}), 100);
    QVERIFY(!result.errorMessage.isEmpty());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), sentinel);
}

void ImageSaveServiceTest::exportDestinationAndRasterContract_data()
{
    QTest::addColumn<bool>("frameExport");
    QTest::addColumn<QString>("sourceSuffix");
    QTest::addColumn<QString>("requestedName");
    QTest::addColumn<QString>("format");
    QTest::addColumn<QString>("expectedName");
    QTest::addColumn<qreal>("scale");
    for (bool frame : {false, true}) {
        const QByteArray prefix = frame ? "frame-" : "edited-";
        QTest::newRow((prefix + "fallback").constData())
            << frame << "jpg" << "copy" << "" << (frame ? "" : "copy.jpeg") << qreal(1);
        QTest::newRow((prefix + "forced-jpeg").constData())
            << frame << "png" << "copy.png" << "jpeg" << (frame ? "" : "copy.jpg") << qreal(.5);
        QTest::newRow((prefix + "jpeg-alias").constData())
            << frame << "png" << "copy.JPEG" << "jpg" << "copy.JPEG" << qreal(1);
        QTest::newRow((prefix + "explicit-png").constData())
            << frame << "png" << "copy" << "png" << (frame ? "" : "copy.png") << qreal(2);
        QTest::newRow((prefix + "inferred-png").constData())
            << frame << "png" << "copy.png" << "" << "copy.png" << qreal(.5);
        QTest::newRow((prefix + "unsupported-suffix").constData())
            << frame << "png" << "copy.unsupported" << "" << "" << qreal(1);
        QTest::newRow((prefix + "missing-directory").constData())
            << frame << "png" << "missing/copy.png" << "png" << "" << qreal(1);
    }
}

void ImageSaveServiceTest::exportDestinationAndRasterContract()
{
    QFETCH(bool, frameExport);
    QFETCH(QString, sourceSuffix);
    QFETCH(QString, requestedName);
    QFETCH(QString, format);
    QFETCH(QString, expectedName);
    QFETCH(qreal, scale);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString sourcePath = directory.filePath("source." + sourceSuffix);
    QImage source(24, 16, QImage::Format_RGBA8888);
    for (int y = 0; y < source.height(); ++y) {
        for (int x = 0; x < source.width(); ++x) {
            source.setPixelColor(x, y, QColor(x * 10, y * 15, 100, 40 + x * 8));
        }
    }
    source.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
    QVERIFY(source.save(sourcePath));
    QFile original(sourcePath);
    QVERIFY(original.open(QIODevice::ReadOnly));
    const QByteArray sourceBytes = original.readAll();
    original.close();
    // Supply both entry points with the same decoded pixels, even for JPEG.
    source = QImage(sourcePath).convertToFormat(QImage::Format_RGBA8888);
    QVERIFY(!source.isNull());

    const QString requestedPath = directory.filePath(requestedName);
    const QByteArray sentinel("existing destination must survive rejection");
    if (expectedName.isEmpty() && !requestedName.contains('/')) {
        QFile existing(requestedPath);
        QVERIFY(existing.open(QIODevice::WriteOnly));
        QCOMPARE(existing.write(sentinel), sentinel.size());
    }
    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy completed(&service, &Licasa::ImageSaveService::saveCompleted);
    QSignalSpy failed(&service, &Licasa::ImageSaveService::saveFailed);
    QSignalSpy frameCompleted(&service, &Licasa::ImageSaveService::frameSaveCompleted);
    QSignalSpy frameFailed(&service, &Licasa::ImageSaveService::frameSaveFailed);
    const QVariantMap options{{"format", format}, {"scale", scale}, {"quality", 82}};
    const QUrl sourceUrl = QUrl::fromLocalFile(sourcePath);
    const QUrl destinationUrl = QUrl::fromLocalFile(requestedPath);
    if (frameExport) {
        Licasa::MotionPhotoFrameRaster frame;
        frame.size = source.size();
        frame.bytesPerLine = source.bytesPerLine();
        frame.rgba8888 =
            QByteArray(reinterpret_cast<const char*>(source.constBits()), source.sizeInBytes());
        frame.iccProfile = source.colorSpace().iccProfile();
        QVERIFY(service.saveFrameCopy(sourceUrl, destinationUrl, std::move(frame), options));
    } else {
        QVERIFY(service.save(sourceUrl, destinationUrl, {}, options));
    }
    QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 5000);
    const QSignalSpy& success = frameExport ? frameCompleted : completed;
    const QSignalSpy& failure = frameExport ? frameFailed : failed;
    QCOMPARE((frameExport ? completed : frameCompleted).count(), 0);
    QCOMPARE((frameExport ? failed : frameFailed).count(), 0);
    if (expectedName.isEmpty()) {
        QCOMPARE(success.count(), 0);
        QCOMPARE(failure.count(), 1);
        QVERIFY(!failure.first().at(1).toString().isEmpty());
        if (!requestedName.contains('/')) {
            QFile existing(requestedPath);
            QVERIFY(existing.open(QIODevice::ReadOnly));
            QCOMPARE(existing.readAll(), sentinel);
        } else {
            QVERIFY(!QFileInfo::exists(requestedPath));
        }
    } else {
        QCOMPARE(failure.count(), 0);
        QCOMPARE(success.count(), 1);
        QCOMPARE(success.first().at(1).toUrl(),
                 QUrl::fromLocalFile(directory.filePath(expectedName)));
        const QImage saved(directory.filePath(expectedName));
        const QSize expectedSize(qRound(source.width() * scale), qRound(source.height() * scale));
        QCOMPARE(saved.size(), expectedSize);
        if (expectedName.endsWith(".png")) {
            const QImage expected =
                source.scaled(expectedSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            QCOMPARE(saved.convertToFormat(QImage::Format_RGBA8888),
                     expected.convertToFormat(QImage::Format_RGBA8888));
            QCOMPARE(saved.colorSpace(), source.colorSpace());
        }
    }
    QVERIFY(original.open(QIODevice::ReadOnly));
    QCOMPARE(original.readAll(), sourceBytes);
}
