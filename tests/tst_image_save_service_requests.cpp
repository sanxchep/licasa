// Queued save requests: ownership, cancellation, failure and size estimates.

#include "tst_image_save_service.h"

#include "export/image_save_operations.h"
#include "export/image_save_service.h"
#include "imaging/image_edit_pipeline.h"

#include <QColorSpace>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QMutexLocker>
#include <QPointer>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include <atomic>
#include <memory>

void ImageSaveServiceTest::queuedSaveRejectsChangedSourceAndCopyExtension()
{
    QTemporaryDir directory;
    const QString path = directory.filePath("source.png");
    QImage image(64, 64, QImage::Format_RGB32);
    image.fill(Qt::red);
    QVERIFY(image.save(path));
    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy failed(&service, &Licasa::ImageSaveService::saveFailed);
    QMutexLocker lock(&resourcePolicy_->processingMutex());
    const QString destination = directory.filePath("copy.png");
    QVERIFY(service.save(QUrl::fromLocalFile(path), QUrl::fromLocalFile(destination), {},
                         {{"format", "png"}, {"copyOnly", true}}));
    image.fill(Qt::green);
    QVERIFY(image.save(path));
    lock.unlock();
    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 10000);
    QVERIFY(!QFile::exists(destination));
    QCOMPARE(QImage(path).pixelColor(0, 0), QColor(Qt::green));
    const auto result = Licasa::ImageSaveOperations::writeEditedImage(
        path, directory.filePath("ambiguous.jpg"), {},
        Licasa::exportOptionsFromMap({{"format", "png"}, {"copyOnly", true}}), 100);
    QVERIFY(!result.errorMessage.isEmpty());
    QVERIFY(!QFile::exists(directory.filePath("ambiguous.png")));
    QVERIFY(!QFile::exists(directory.filePath("ambiguous.jpg")));
}

// The window that asked can stop a save before it replaces anything.
void ImageSaveServiceTest::cancelledSaveKeepsTheDestination()
{
    QTemporaryDir directory;
    const QString path = directory.filePath("source.png");
    QImage image(64, 64, QImage::Format_RGB32);
    image.fill(Qt::red);
    QVERIFY(image.save(path));
    const QString destination = directory.filePath("copy.png");
    QFile existing(destination);
    QVERIFY(existing.open(QIODevice::WriteOnly));
    QCOMPARE(existing.write("keep"), qint64(4));
    existing.close();

    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy saved(&service, &Licasa::ImageSaveService::saveCompleted);
    QSignalSpy failed(&service, &Licasa::ImageSaveService::saveFailed);
    QSignalSpy cancelled(&service, &Licasa::ImageSaveService::saveCancelled);
    QObject owner, other;
    QVERIFY(!service.cancelSave(&owner));
    // Held here, so the save is cancelled while it waits for the decode gate.
    QMutexLocker gate(&resourcePolicy_->processingMutex());
    QVERIFY(service.save(QUrl::fromLocalFile(path), QUrl::fromLocalFile(destination), {},
                         {{"format", "png"}, {"copyOnly", true}}, &owner));
    QVERIFY(!service.cancelSave(&other));
    QVERIFY(!service.cancelSave());
    QVERIFY(service.cancelSave(&owner));
    QTRY_COMPARE_WITH_TIMEOUT(cancelled.count(), 1, 10000);
    QCOMPARE(cancelled.first().at(1).value<QObject*>(), &owner);
    QCOMPARE(saved.count(), 0);
    QCOMPARE(failed.count(), 0);
    QVERIFY(!service.busy());
    QVERIFY(!service.cancelSave(&owner));
    QCOMPARE(contentsOf(destination), QByteArray("keep"));
}

void ImageSaveServiceTest::cancellationBeforeCommitKeepsTheDestination()
{
    QTemporaryDir directory;
    const QString path = directory.filePath("source.png");
    QImage image(64, 64, QImage::Format_RGB32);
    image.fill(Qt::red);
    QVERIFY(image.save(path));
    const QString destination = directory.filePath("copy.png");
    QFile existing(destination);
    QVERIFY(existing.open(QIODevice::WriteOnly));
    QCOMPARE(existing.write("keep"), qint64(4));
    existing.close();
    std::atomic_bool cancelled{false};

    const auto result = Licasa::ImageSaveOperations::writeEditedImage(
        path, destination, {},
        Licasa::exportOptionsFromMap({{"format", "png"}, {"copyOnly", true}}), 100, {},
        [&cancelled] { cancelled = true; }, &cancelled);
    QCOMPARE(result.errorMessage, QStringLiteral("The save was cancelled."));
    QCOMPARE(contentsOf(destination), QByteArray("keep"));
    QCOMPARE(QDir(directory.path()).entryList(QDir::Files | QDir::Hidden),
             QStringList({"copy.png", "source.png"}));
}

// A failed save must leave one line in the error log, without the paths involved.
void ImageSaveServiceTest::failedSaveIsLoggedOnce()
{
    QTemporaryDir directory;
    const QString path = directory.filePath("source.png");
    QImage image(64, 64, QImage::Format_RGB32);
    image.fill(Qt::red);
    QVERIFY(image.save(path));
    QFile original(path);
    QVERIFY(original.open(QIODevice::ReadOnly));
    const QByteArray before = original.readAll();
    original.close();
    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy failed(&service, &Licasa::ImageSaveService::saveFailed);
    const QRegularExpression line(QStringLiteral("^Image save failed: ."));
    QTest::failOnWarning(QRegularExpression(QStringLiteral("Image save failed")));

    // Refused at once: the destination is not a local file.
    QTest::ignoreMessage(QtWarningMsg, line);
    QVERIFY(!service.save(QUrl::fromLocalFile(path), QUrl("https://example.invalid/copy.png"), {},
                          {{"format", "png"}}));
    QCOMPARE(failed.count(), 1);

    // Fails in the writer: the destination folder does not exist.
    QTest::ignoreMessage(QtWarningMsg, line);
    QVERIFY(service.save(QUrl::fromLocalFile(path),
                         QUrl::fromLocalFile(directory.filePath("missing/copy.png")), {},
                         {{"format", "png"}}));
    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 2, 10000);
    const QString message = failed.last().at(1).toString();
    QVERIFY(!message.isEmpty());
    QVERIFY2(!message.contains(directory.path()), qPrintable(message));
    QVERIFY(original.open(QIODevice::ReadOnly));
    QCOMPARE(original.readAll(), before);
}

void ImageSaveServiceTest::estimatesIdentifyOwnersAndCoalesceIndependently()
{
    QTemporaryDir directory;
    const QString path = directory.filePath("source.png");
    QImage image(64, 64, QImage::Format_RGB32);
    image.fill(Qt::green);
    QVERIFY(image.save(path));
    auto& policy = *resourcePolicy_;
    Licasa::ImageSaveService service(policy);
    QObject a, b;
    QSignalSpy estimates(&service, &Licasa::ImageSaveService::sizeEstimateReady);
    policy.processingMutex().lock();
    service.estimateSize(QUrl::fromLocalFile(path), 1, {}, {{"format", "png"}}, &a);
    service.estimateSize(QUrl::fromLocalFile(path), 1, {}, {{"format", "jpeg"}}, &b);
    service.estimateSize(QUrl::fromLocalFile(path), 2, {}, {{"format", "png"}, {"scale", .5}}, &a);
    service.cancelSizeEstimate(&b);
    service.estimateSize(QUrl::fromLocalFile(path), 3, {}, {{"format", "jpeg"}}, &b);
    service.estimateSize(QUrl::fromLocalFile(path), 4, {}, {{"format", "png"}, {"scale", .25}}, &a);
    policy.processingMutex().unlock();
    const QList<int> expectedIds{1, 4, 3};
    const QList<QObject*> expectedOwners{&a, &a, &b};
    QTRY_COMPARE_WITH_TIMEOUT(estimates.count(), expectedIds.size(), 10000);
    for (qsizetype i = 0; i < expectedIds.size(); ++i) {
        const auto& args = estimates.at(i);
        QVERIFY(args[2].toLongLong() > 0);
        QCOMPARE(args[1].toInt(), expectedIds.at(i));
        QCOMPARE(args[4].value<QObject*>(), expectedOwners.at(i));
    }
}

void ImageSaveServiceTest::saveResultsIdentifyTheirRequestOwner_data()
{
    QTest::addColumn<bool>("frameExport");
    QTest::addColumn<QString>("outcome");
    for (bool frame : {false, true}) {
        const QByteArray prefix = frame ? "frame-" : "edited-";
        for (const char* outcome :
             {"success", "invalid-source", "invalid-destination", "write-failure"}) {
            QTest::newRow((prefix + outcome).constData()) << frame << QString(outcome);
        }
    }
    QTest::newRow("frame-unavailable") << true << QStringLiteral("unavailable-frame");
}

void ImageSaveServiceTest::saveResultsIdentifyTheirRequestOwner()
{
    QFETCH(bool, frameExport);
    QFETCH(QString, outcome);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString sourcePath = directory.filePath(QStringLiteral("source.png"));
    QImage image(12, 8, QImage::Format_RGBA8888);
    image.fill(QColor(40, 120, 200, 170));
    image.setColorSpace(QColorSpace::SRgb);
    QVERIFY(image.save(sourcePath));
    const QUrl sourceUrl = outcome == QStringLiteral("invalid-source")
                               ? QUrl(QStringLiteral("https://example.invalid/source.png"))
                               : QUrl::fromLocalFile(sourcePath);
    const QString destinationPath = directory.filePath(outcome == QStringLiteral("write-failure")
                                                           ? QStringLiteral("missing/copy.png")
                                                           : QStringLiteral("copy.png"));
    const QUrl destinationUrl = outcome == QStringLiteral("invalid-destination")
                                    ? QUrl(QStringLiteral("https://example.invalid/copy.png"))
                                    : QUrl::fromLocalFile(destinationPath);
    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy completed(&service, &Licasa::ImageSaveService::saveCompleted);
    QSignalSpy failed(&service, &Licasa::ImageSaveService::saveFailed);
    QSignalSpy frameCompleted(&service, &Licasa::ImageSaveService::frameSaveCompleted);
    QSignalSpy frameFailed(&service, &Licasa::ImageSaveService::frameSaveFailed);
    QObject owner;
    const bool accepted = frameExport
                              ? service.saveFrameCopy(sourceUrl, destinationUrl,
                                                      outcome == QStringLiteral("unavailable-frame")
                                                          ? Licasa::MotionPhotoFrameRaster{}
                                                          : frameFromImage(image),
                                                      {}, &owner)
                              : service.save(sourceUrl, destinationUrl, {}, {}, &owner);
    const bool asynchronous =
        outcome == QStringLiteral("success") || outcome == QStringLiteral("write-failure");
    QCOMPARE(accepted, asynchronous);
    if (asynchronous) {
        QVERIFY(service.busy());
        QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 5000);
    }
    const QSignalSpy& success = frameExport ? frameCompleted : completed;
    const QSignalSpy& failure = frameExport ? frameFailed : failed;
    QCOMPARE((frameExport ? completed : frameCompleted).count(), 0);
    QCOMPARE((frameExport ? failed : frameFailed).count(), 0);
    const QSignalSpy& result = outcome == QStringLiteral("success") ? success : failure;
    QCOMPARE(result.count(), 1);
    QCOMPARE(result.first().at(0).toUrl(), sourceUrl);
    QCOMPARE(qvariant_cast<QObject*>(result.first().at(2)), &owner);
    if (outcome == QStringLiteral("success")) {
        QVERIFY(failure.isEmpty());
        QCOMPARE(result.first().at(1).toUrl(), destinationUrl);
        QCOMPARE(QImage(destinationPath).convertToFormat(QImage::Format_RGBA8888), image);
    } else {
        QVERIFY(success.isEmpty());
        QVERIFY(!result.first().at(1).toString().isEmpty());
        QVERIFY(!QFileInfo::exists(destinationPath));
    }
}

void ImageSaveServiceTest::rejectedSaveDoesNotChangeTheActiveRequestOwner_data()
{
    QTest::addColumn<bool>("frameExport");
    QTest::newRow("edited-active-frame-rejected") << false;
    QTest::newRow("frame-active-edited-rejected") << true;
}

void ImageSaveServiceTest::rejectedSaveDoesNotChangeTheActiveRequestOwner()
{
    QFETCH(bool, frameExport);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QImage image(12, 8, QImage::Format_RGBA8888);
    image.fill(Qt::darkCyan);
    image.setColorSpace(QColorSpace::SRgb);
    const QString sourcePath = directory.filePath(QStringLiteral("source.png"));
    QVERIFY(image.save(sourcePath));
    const QUrl sourceUrl = QUrl::fromLocalFile(sourcePath);
    const QUrl destinationUrl = QUrl::fromLocalFile(directory.filePath(QStringLiteral("copy.png")));
    const QUrl rejectedDestination =
        QUrl::fromLocalFile(directory.filePath(QStringLiteral("rejected.png")));
    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy completed(&service, &Licasa::ImageSaveService::saveCompleted);
    QSignalSpy failed(&service, &Licasa::ImageSaveService::saveFailed);
    QSignalSpy frameCompleted(&service, &Licasa::ImageSaveService::frameSaveCompleted);
    QSignalSpy frameFailed(&service, &Licasa::ImageSaveService::frameSaveFailed);
    // Refusing a second save while one runs is expected use, not an error to log.
    QTest::failOnWarning(QRegularExpression(QStringLiteral("Image save failed")));
    QObject activeOwner;
    QObject rejectedOwner;
    QMutexLocker gate(&resourcePolicy_->processingMutex());
    const bool accepted = frameExport
                              ? service.saveFrameCopy(sourceUrl, destinationUrl,
                                                      frameFromImage(image), {}, &activeOwner)
                              : service.save(sourceUrl, destinationUrl, {}, {}, &activeOwner);
    QVERIFY(accepted);
    const bool rejected = frameExport
                              ? service.save(sourceUrl, rejectedDestination, {}, {}, &rejectedOwner)
                              : service.saveFrameCopy(sourceUrl, rejectedDestination,
                                                      frameFromImage(image), {}, &rejectedOwner);
    QVERIFY(!rejected);
    const QSignalSpy& rejection = frameExport ? failed : frameFailed;
    QCOMPARE(rejection.count(), 1);
    QCOMPARE(rejection.first().at(0).toUrl(), sourceUrl);
    QCOMPARE(qvariant_cast<QObject*>(rejection.first().at(2)), &rejectedOwner);
    QVERIFY(service.busy());
    QVERIFY(completed.isEmpty());
    QVERIFY(frameCompleted.isEmpty());
    gate.unlock();
    const QSignalSpy& success = frameExport ? frameCompleted : completed;
    QTRY_COMPARE_WITH_TIMEOUT(success.count(), 1, 5000);
    QCOMPARE(qvariant_cast<QObject*>(success.first().at(2)), &activeOwner);
    QVERIFY(!QImage(destinationUrl.toLocalFile()).isNull());
    QVERIFY(!QFileInfo::exists(rejectedDestination.toLocalFile()));
}

void ImageSaveServiceTest::saveContinuesAfterRequestOwnerDestroyed_data()
{
    QTest::addColumn<bool>("frameExport");
    QTest::newRow("edited") << false;
    QTest::newRow("frame") << true;
}

void ImageSaveServiceTest::saveContinuesAfterRequestOwnerDestroyed()
{
    QFETCH(bool, frameExport);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QImage image(12, 8, QImage::Format_RGBA8888);
    image.fill(Qt::darkCyan);
    image.setColorSpace(QColorSpace::SRgb);
    const QString sourcePath = directory.filePath(QStringLiteral("source.png"));
    const QString destinationPath = directory.filePath(QStringLiteral("copy.png"));
    QVERIFY(image.save(sourcePath));
    const QUrl sourceUrl = QUrl::fromLocalFile(sourcePath);
    const QUrl destinationUrl = QUrl::fromLocalFile(destinationPath);
    Licasa::ImageSaveService service(*resourcePolicy_);
    QSignalSpy completed(&service, &Licasa::ImageSaveService::saveCompleted);
    QSignalSpy failed(&service, &Licasa::ImageSaveService::saveFailed);
    QSignalSpy frameCompleted(&service, &Licasa::ImageSaveService::frameSaveCompleted);
    QSignalSpy frameFailed(&service, &Licasa::ImageSaveService::frameSaveFailed);
    auto owner = std::make_unique<QObject>();
    QPointer<QObject> ownerGuard(owner.get());
    QMutexLocker gate(&resourcePolicy_->processingMutex());
    const bool accepted = frameExport
                              ? service.saveFrameCopy(sourceUrl, destinationUrl,
                                                      frameFromImage(image), {}, owner.get())
                              : service.save(sourceUrl, destinationUrl, {}, {}, owner.get());
    QVERIFY(accepted);
    owner.reset();
    QVERIFY(ownerGuard.isNull());
    QVERIFY(completed.isEmpty());
    QVERIFY(frameCompleted.isEmpty());
    gate.unlock();
    const QSignalSpy& success = frameExport ? frameCompleted : completed;
    QTRY_COMPARE_WITH_TIMEOUT(success.count(), 1, 5000);
    QCOMPARE(qvariant_cast<QObject*>(success.first().at(2)), nullptr);
    QVERIFY(failed.isEmpty());
    QVERIFY(frameFailed.isEmpty());
    QCOMPARE(QImage(destinationPath).convertToFormat(QImage::Format_RGBA8888), image);
}
