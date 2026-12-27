// The processing gate: admission, cancellation and shutdown with work queued.

#include "tst_async_image_provider.h"

#include "app/application_settings.h"
#include "imaging/async_decode_test_hook.h"
#include "imaging/async_image_provider.h"
#include "imaging/image_resource_policy.h"

#include <QImage>
#include <QQuickTextureFactory>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <system_error>
#include <thread>

void AsyncImageProviderTest::pairedPreviewPresentsWhileFullStillOwnsAdmission()
{
    QTemporaryDir settings, images;
    QVERIFY(settings.isValid());
    QVERIFY(images.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    Licasa::ViewerPreferences preferences;
    Licasa::ImageResourcePolicy policy(preferences);
    Licasa::AsyncImageProvider provider(policy);
    const QString path = images.filePath(QStringLiteral("pair.png"));
    const QString nextPath = images.filePath(QStringLiteral("next.png"));
    QImage source(64, 48, QImage::Format_RGB32);
    source.fill(Qt::green);
    QVERIFY(source.save(path));
    source.fill(Qt::blue);
    QVERIFY(source.save(nextPath));
    const QString base = QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
    const QString next =
        QStringLiteral("2/") + QString::fromLatin1(QUrl::toPercentEncoding(nextPath));
    QSemaphore fullAdmitted, allowFull, drainStarted, drainFinished;
    std::atomic_int previewProperties{0};
    std::function<void(const char*)> hook = [&](const char* phase) {
        if (qstrcmp(phase, "full-admitted") == 0) {
            fullAdmitted.release();
            allowFull.acquire();
        } else if (qstrcmp(phase, "reader-preview-property-present") == 0) {
            ++previewProperties;
        }
    };
    Licasa::setAsyncDecodeTestHook(&hook);
    auto full = std::unique_ptr<QQuickImageResponse>(provider.requestImageResponse(
        base + QStringLiteral("?licasa_stage=full&licasa_parallel=full&licasa_pair=early"), {}));
    QSignalSpy fullFinished(full.get(), &QQuickImageResponse::finished);
    std::unique_ptr<QQuickImageResponse> preview, subsequent;
    std::thread drainer;
    const auto cleanup = qScopeGuard([&] {
        allowFull.release();
        if (drainer.joinable()) {
            drainer.join();
        }
        provider.waitForPendingWork();
        Licasa::setAsyncDecodeTestHook(nullptr);
    });
    QVERIFY(fullAdmitted.tryAcquire(1, 5000));
    preview.reset(provider.requestImageResponse(
        base + QStringLiteral("?licasa_stage=preview&licasa_parallel=preview&licasa_pair=early"),
        QSize(16, 12)));
    QSignalSpy previewFinished(preview.get(), &QQuickImageResponse::finished);
    QTRY_COMPARE_WITH_TIMEOUT(previewFinished.count(), 1, 5000);
    QCOMPARE(fullFinished.count(), 0);
    std::unique_ptr<QQuickTextureFactory> texture(preview->textureFactory());
    QVERIFY(texture);
    QCOMPARE(texture->image().size(), QSize(16, 12));
    QCOMPARE(texture->image().pixelColor(0, 0), QColor(Qt::green));
    preview.reset();
    subsequent.reset(
        provider.requestImageResponse(next + QStringLiteral("?licasa_stage=full"), {}));
    QSignalSpy subsequentFinished(subsequent.get(), &QQuickImageResponse::finished);
    QVERIFY(!subsequentFinished.wait(100));
    drainer = std::thread([&] {
        drainStarted.release();
        provider.waitForPendingWork();
        drainFinished.release();
    });
    QVERIFY(drainStarted.tryAcquire(1, 5000));
    QVERIFY(!drainFinished.tryAcquire(1, 100));
    allowFull.release();
    QVERIFY(drainFinished.tryAcquire(1, 5000));
    drainer.join();
    QTRY_COMPARE_WITH_TIMEOUT(fullFinished.count(), 1, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(subsequentFinished.count(), 1, 5000);
    QCOMPARE(previewProperties.load(), 1);
    std::unique_ptr<QQuickTextureFactory> nextTexture(subsequent->textureFactory());
    QVERIFY(nextTexture);
    QCOMPARE(nextTexture->image().pixelColor(0, 0), QColor(Qt::blue));
}

void AsyncImageProviderTest::cancelledFullKeepsPreviewAndGateAliveDuringDrain()
{
    QTemporaryDir settings, images;
    QVERIFY(settings.isValid());
    QVERIFY(images.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    Licasa::ViewerPreferences preferences;
    Licasa::ImageResourcePolicy policy(preferences);
    Licasa::AsyncImageProvider provider(policy);
    const QString path = images.filePath(QStringLiteral("pair.png"));
    QImage source(64, 48, QImage::Format_RGB32);
    source.fill(Qt::green);
    QVERIFY(source.save(path));
    const QString base = QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
    QSemaphore fullAdmitted, allowFull, previewBypassed, allowPreview, fullWaiting;
    QSemaphore drainStarted, drainFinished;
    std::atomic_bool reportedWait{false};
    std::function<void(const char*)> hook = [&](const char* phase) {
        if (qstrcmp(phase, "full-admitted") == 0) {
            fullAdmitted.release();
            allowFull.acquire();
        } else if (qstrcmp(phase, "preview-bypassed") == 0) {
            previewBypassed.release();
            allowPreview.acquire();
        } else if (qstrcmp(phase, "full-waiting") == 0 && !reportedWait.exchange(true)) {
            fullWaiting.release();
        }
    };
    Licasa::setAsyncDecodeTestHook(&hook);
    auto full = std::unique_ptr<QQuickImageResponse>(provider.requestImageResponse(
        base + QStringLiteral("?licasa_stage=full&licasa_parallel=full&licasa_pair=drain"), {}));
    QSignalSpy fullFinished(full.get(), &QQuickImageResponse::finished);
    std::unique_ptr<QQuickImageResponse> preview;
    std::thread drainer;
    const auto cleanup = qScopeGuard([&] {
        allowFull.release();
        allowPreview.release();
        if (drainer.joinable()) {
            drainer.join();
        }
        provider.waitForPendingWork();
        Licasa::setAsyncDecodeTestHook(nullptr);
    });
    QVERIFY(fullAdmitted.tryAcquire(1, 5000));
    preview.reset(provider.requestImageResponse(
        base + QStringLiteral("?licasa_stage=preview&licasa_parallel=preview&licasa_pair=drain"),
        QSize(16, 12)));
    QSignalSpy previewFinished(preview.get(), &QQuickImageResponse::finished);
    QVERIFY(previewBypassed.tryAcquire(1, 5000));
    allowFull.release();
    QVERIFY(fullWaiting.tryAcquire(1, 5000));
    full->cancel();
    QTRY_COMPARE_WITH_TIMEOUT(fullFinished.count(), 1, 5000);
    QVERIFY(full->textureFactory() == nullptr);
    full.reset();
    drainer = std::thread([&] {
        drainStarted.release();
        provider.waitForPendingWork();
        drainFinished.release();
    });
    QVERIFY(drainStarted.tryAcquire(1, 5000));
    QVERIFY(!drainFinished.tryAcquire(1, 100));
    const bool gateWasFree = policy.processingMutex().tryLock();
    if (gateWasFree) {
        policy.processingMutex().unlock();
    }
    QVERIFY(!gateWasFree);
    allowPreview.release();
    QVERIFY(drainFinished.tryAcquire(1, 5000));
    drainer.join();
    QTRY_COMPARE_WITH_TIMEOUT(previewFinished.count(), 1, 5000);
    std::unique_ptr<QQuickTextureFactory> texture(preview->textureFactory());
    QVERIFY(texture);
    QCOMPARE(texture->image().pixelColor(0, 0), QColor(Qt::green));
    QVERIFY(policy.processingMutex().tryLock());
    policy.processingMutex().unlock();
}

void AsyncImageProviderTest::keeperLaunchFailureCanCancelBeforeSerialAdmission_data()
{
    QTest::addColumn<bool>("failDetach");
    QTest::newRow("thread-create") << false;
    QTest::newRow("thread-detach") << true;
}

void AsyncImageProviderTest::keeperLaunchFailureCanCancelBeforeSerialAdmission()
{
    QFETCH(bool, failDetach);
    QTemporaryDir settings;
    QVERIFY(settings.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    Licasa::ViewerPreferences preferences;
    Licasa::ImageResourcePolicy policy(preferences);
    Licasa::AsyncImageProvider provider(policy);
    QSemaphore serialWaiting;
    std::function<void(const char*)> hook = [&](const char* phase) {
        if (qstrcmp(phase, failDetach ? "keeper-before-detach" : "keeper-before-create") == 0) {
            throw std::system_error(
                std::make_error_code(std::errc::resource_unavailable_try_again));
        }
        if (qstrcmp(phase, "serial-full-waiting") == 0) {
            serialWaiting.release();
        }
    };
    Licasa::setAsyncDecodeTestHook(&hook);
    QMutexLocker gate(&policy.processingMutex());
    auto response = std::unique_ptr<QQuickImageResponse>(provider.requestImageResponse(
        QStringLiteral("1/nonexistent?licasa_stage=full&licasa_parallel=full&licasa_pair=fail"),
        {}));
    QSignalSpy finished(response.get(), &QQuickImageResponse::finished);
    const auto cleanup = qScopeGuard([&] {
        gate.unlock();
        provider.waitForPendingWork();
        Licasa::setAsyncDecodeTestHook(nullptr);
    });
    QVERIFY(serialWaiting.tryAcquire(1, 5000));
    response->cancel();
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
    QVERIFY(response->textureFactory() == nullptr);
}

void AsyncImageProviderTest::pairedCancellationKeepsAdmission_data()
{
    QTest::addColumn<int>("mode");
    QTest::newRow("normal") << 0;
    QTest::newRow("full-only") << 1;
    QTest::newRow("scope") << 2;
}

void AsyncImageProviderTest::pairedCancellationKeepsAdmission()
{
    QFETCH(int, mode);
    QTemporaryDir settings, images;
    QVERIFY(settings.isValid());
    QVERIFY(images.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    Licasa::ViewerPreferences preferences;
    Licasa::ImageResourcePolicy policy(preferences);
    Licasa::AsyncImageProvider provider(policy);
    const QString path = images.filePath(QStringLiteral("pair.png"));
    const QString nextPath = images.filePath(QStringLiteral("next.png"));
    QImage source(64, 48, QImage::Format_RGB32);
    source.fill(Qt::green);
    QVERIFY(source.save(path));
    source.fill(Qt::blue);
    QVERIFY(source.save(nextPath));
    const QString base = QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
    const QString next =
        QStringLiteral("2/") + QString::fromLatin1(QUrl::toPercentEncoding(nextPath));
    QSemaphore fullAdmitted, allowFull, previewBypassed, allowPreview, fullWaiting;
    QSemaphore previewDecoded, allowPreviewFinish;
    std::atomic_bool reportedWait{false};
    std::function<void(const char*)> hook = [&](const char* phase) {
        if (qstrcmp(phase, "full-admitted") == 0) {
            fullAdmitted.release();
            allowFull.acquire();
        } else if (qstrcmp(phase, "preview-bypassed") == 0) {
            previewBypassed.release();
            allowPreview.acquire();
        } else if (qstrcmp(phase, "preview-before-finish") == 0) {
            previewDecoded.release();
            allowPreviewFinish.acquire();
        } else if (qstrcmp(phase, "full-waiting") == 0 && !reportedWait.exchange(true)) {
            fullWaiting.release();
        }
    };
    Licasa::setAsyncDecodeTestHook(&hook);
    auto full = std::unique_ptr<QQuickImageResponse>(provider.requestImageResponse(
        base + QStringLiteral("?licasa_stage=full&licasa_parallel=full&licasa_pair=held"), {}));
    QSignalSpy fullFinished(full.get(), &QQuickImageResponse::finished);
    std::unique_ptr<QQuickImageResponse> preview, subsequent;
    const auto cleanup = qScopeGuard([&] {
        allowFull.release();
        allowPreview.release();
        allowPreviewFinish.release();
        provider.waitForPendingWork();
        Licasa::setAsyncDecodeTestHook(nullptr);
    });
    QVERIFY(fullAdmitted.tryAcquire(1, 5000));
    preview.reset(provider.requestImageResponse(
        base + QStringLiteral("?licasa_stage=preview&licasa_parallel=preview&licasa_pair=held"),
        QSize(16, 12)));
    QSignalSpy previewFinished(preview.get(), &QQuickImageResponse::finished);
    QVERIFY(previewBypassed.tryAcquire(1, 5000));
    allowFull.release();
    QVERIFY(fullWaiting.tryAcquire(1, 5000));
    if (mode == 1) {
        full->cancel();
    } else if (mode == 2) {
        provider.releasePictureResources();
    }
    if (mode == 0) {
        QVERIFY(!fullFinished.wait(100));
    } else {
        QTRY_COMPARE_WITH_TIMEOUT(fullFinished.count(), 1, 5000);
        QVERIFY(full->textureFactory() == nullptr);
        full.reset();
    }
    const bool gateWasFree = policy.processingMutex().tryLock();
    if (gateWasFree) {
        policy.processingMutex().unlock();
    }
    QVERIFY(!gateWasFree);
    subsequent.reset(
        provider.requestImageResponse(next + QStringLiteral("?licasa_stage=full"), {}));
    QSignalSpy subsequentFinished(subsequent.get(), &QQuickImageResponse::finished);
    QVERIFY(!subsequentFinished.wait(100));
    allowPreview.release();
    QVERIFY(previewDecoded.tryAcquire(1, 5000));
    QVERIFY(!subsequentFinished.wait(100));
    allowPreviewFinish.release();
    QTRY_COMPARE_WITH_TIMEOUT(fullFinished.count(), 1, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(previewFinished.count(), 1, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(subsequentFinished.count(), 1, 5000);
    provider.waitForPendingWork();
    if (mode == 0) {
        std::unique_ptr<QQuickTextureFactory> texture(full->textureFactory());
        QVERIFY(texture);
        QCOMPARE(texture->image().pixelColor(0, 0), QColor(Qt::green));
    }
    if (mode == 2) {
        QVERIFY(preview->textureFactory() == nullptr);
        QVERIFY(!provider.hasDecodedFullBase(QUrl::fromLocalFile(path)));
    } else {
        std::unique_ptr<QQuickTextureFactory> texture(preview->textureFactory());
        QVERIFY(texture);
        QCOMPARE(texture->image().pixelColor(0, 0), QColor(Qt::green));
    }
    std::unique_ptr<QQuickTextureFactory> texture(subsequent->textureFactory());
    QVERIFY(texture);
    QCOMPARE(texture->image().pixelColor(0, 0), QColor(Qt::blue));
}

void AsyncImageProviderTest::pairedFullCancelledWhileWaitingForAdmission()
{
    QTemporaryDir settings;
    QVERIFY(settings.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    Licasa::ViewerPreferences preferences;
    Licasa::ImageResourcePolicy policy(preferences);
    Licasa::AsyncImageProvider provider(policy);
    QSemaphore keeperWaiting;
    std::function<void(const char*)> hook = [&](const char* phase) {
        if (qstrcmp(phase, "keeper-waiting") == 0) {
            keeperWaiting.release();
        }
    };
    Licasa::setAsyncDecodeTestHook(&hook);
    QMutexLocker gate(&policy.processingMutex());
    auto response = std::unique_ptr<QQuickImageResponse>(provider.requestImageResponse(
        QStringLiteral("1/nonexistent?licasa_stage=full&licasa_parallel=full&licasa_pair=wait"),
        {}));
    QSignalSpy finished(response.get(), &QQuickImageResponse::finished);
    const auto cleanup = qScopeGuard([&] {
        gate.unlock();
        provider.waitForPendingWork();
        Licasa::setAsyncDecodeTestHook(nullptr);
    });
    QVERIFY(keeperWaiting.tryAcquire(1, 5000));
    response->cancel();
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
    QVERIFY(response->textureFactory() == nullptr);
}

void AsyncImageProviderTest::keeperLaunchFailureFallsBack_data()
{
    QTest::addColumn<bool>("failDetach");
    QTest::newRow("thread-create") << false;
    QTest::newRow("thread-detach") << true;
}

void AsyncImageProviderTest::keeperLaunchFailureFallsBack()
{
    QFETCH(bool, failDetach);
    QTemporaryDir settings, images;
    QVERIFY(settings.isValid());
    QVERIFY(images.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    Licasa::ViewerPreferences preferences;
    preferences.setMaximumImageMegapixels(25);
    Licasa::ImageResourcePolicy policy(preferences);
    QCOMPARE(policy.maximumImageMegapixels(), 25);
    Licasa::AsyncImageProvider provider(policy);
    const QString path = images.filePath(QStringLiteral("fallback.png"));
    // A 16 MP image fits the serial limit but exceeds the paired half-limit.
    QImage image(4000, 4000, QImage::Format_RGB32);
    image.fill(Qt::green);
    QVERIFY(image.save(path));
    image = {};
    const QString base = QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
    QSemaphore serialAdmitted, allowFull;
    std::atomic_int aborted{0}, previewProperties{0};
    std::function<void(const char*)> hook = [&](const char* phase) {
        if (qstrcmp(phase, failDetach ? "keeper-before-detach" : "keeper-before-create") == 0) {
            throw std::system_error(
                std::make_error_code(std::errc::resource_unavailable_try_again));
        }
        if (qstrcmp(phase, "keeper-launch-aborted") == 0) {
            ++aborted;
        } else if (qstrcmp(phase, "serial-full-admitted") == 0) {
            serialAdmitted.release();
            allowFull.acquire();
        } else if (qstrcmp(phase, "reader-preview-property-present") == 0) {
            ++previewProperties;
        }
    };
    Licasa::setAsyncDecodeTestHook(&hook);
    auto full = std::unique_ptr<QQuickImageResponse>(provider.requestImageResponse(
        base + QStringLiteral("?licasa_stage=full&licasa_parallel=full&licasa_pair=fallback"), {}));
    QSignalSpy fullFinished(full.get(), &QQuickImageResponse::finished);
    std::unique_ptr<QQuickImageResponse> preview;
    const auto cleanup = qScopeGuard([&] {
        allowFull.release();
        provider.waitForPendingWork();
        Licasa::setAsyncDecodeTestHook(nullptr);
    });
    QVERIFY(serialAdmitted.tryAcquire(1, 5000));
    QCOMPARE(aborted.load(), failDetach ? 1 : 0);
    preview.reset(provider.requestImageResponse(
        base + QStringLiteral("?licasa_stage=preview&licasa_parallel=preview&licasa_pair=fallback"),
        QSize(16, 12)));
    QSignalSpy previewFinished(preview.get(), &QQuickImageResponse::finished);
    QVERIFY(!previewFinished.wait(100));
    allowFull.release();
    QTRY_COMPARE_WITH_TIMEOUT(fullFinished.count(), 1, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(previewFinished.count(), 1, 5000);
    provider.waitForPendingWork();
    QCOMPARE(previewProperties.load(), 0);
    std::unique_ptr<QQuickTextureFactory> texture(full->textureFactory());
    QVERIFY(texture);
    QCOMPARE(texture->image().size(), QSize(4000, 4000));
    QCOMPARE(texture->image().pixelColor(0, 0), QColor(Qt::green));
    std::unique_ptr<QQuickTextureFactory> previewTexture(preview->textureFactory());
    QVERIFY(previewTexture);
}

void AsyncImageProviderTest::completionIsDeliveredOnResponseThread_data()
{
    QTest::addColumn<bool>("cancelled");
    QTest::addColumn<bool>("missing");
    QTest::newRow("decoded") << false << false;
    QTest::newRow("cancelled") << true << false;
    QTest::newRow("missing") << false << true;
}

void AsyncImageProviderTest::completionIsDeliveredOnResponseThread()
{
    QFETCH(bool, cancelled);
    QFETCH(bool, missing);
    QTemporaryDir settings;
    QTemporaryDir images;
    QVERIFY(settings.isValid());
    QVERIFY(images.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    Licasa::ViewerPreferences preferences;
    Licasa::ImageResourcePolicy policy(preferences);
    Licasa::AsyncImageProvider provider(policy);
    const QString path = images.filePath(QStringLiteral("response.png"));
    if (!missing) {
        QImage image(64, 48, QImage::Format_RGB32);
        image.fill(Qt::green);
        QVERIFY(image.save(path));
    }

    // Hold the serial worker until connections and cancellation are ready.
    QSemaphore entered, release;
    provider.enqueueWork([&] {
        entered.release();
        release.acquire();
    });
    const bool workerEntered = entered.tryAcquire(1, 5000);
    std::unique_ptr<QQuickImageResponse> response(provider.requestImageResponse(
        QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path)), QSize()));
    const auto drain = qScopeGuard([&] {
        release.release();
        provider.waitForPendingWork();
    });
    QVERIFY(workerEntered);
    QSignalSpy finished(response.get(), &QQuickImageResponse::finished);
    std::atomic_bool wrongThread{false};
    QThread* owner = response->thread();
    QObject::connect(
        response.get(), &QQuickImageResponse::finished, response.get(),
        [&] { wrongThread.store(QThread::currentThread() != owner); }, Qt::DirectConnection);
    if (cancelled) {
        response->cancel();
    }
    release.release();
    provider.waitForPendingWork();
    // The owner is blocked here. Workers may finish decoding, but must not
    // publish to Qt while another thread can delete the response.
    QVERIFY(!wrongThread.load());
    QCOMPARE(finished.count(), 0);
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
    QVERIFY(!wrongThread.load());
    QCOMPARE(response->errorString().isEmpty(), !missing);
    std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
    QCOMPARE(bool(texture), !cancelled && !missing);
}

void AsyncImageProviderTest::selectedPreviewDoesNotWaitForCancelledFullDecodeGate()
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
    const QString path = images.filePath(QStringLiteral("next.png"));
    const QString stalePath = images.filePath(QStringLiteral("previous.png"));
    QImage image(640, 360, QImage::Format_RGB32);
    image.fill(Qt::green);
    QVERIFY(image.save(path));
    image.fill(Qt::red);
    QVERIFY(image.save(stalePath));
    const QString requestId = QStringLiteral("1/") +
                              QString::fromLatin1(QUrl::toPercentEncoding(path)) +
                              QStringLiteral("?licasa_stage=preview");
    const QString staleRequestId = QStringLiteral("1/") +
                                   QString::fromLatin1(QUrl::toPercentEncoding(stalePath)) +
                                   QStringLiteral("?licasa_stage=preview");

    // A previous full reader can keep this gate during native cancellation.
    // The bounded selected preview must still reach its first pixels.
    provider.releasePictureResources(true, QUrl::fromLocalFile(path));
    QMutexLocker oldDecodeGate(&policy.processingMutex());
    std::unique_ptr<QQuickImageResponse> staleResponse(
        provider.requestImageResponse(staleRequestId, QSize(640, 360)));
    std::unique_ptr<QQuickImageResponse> response(
        provider.requestImageResponse(requestId, QSize(640, 360)));
    QSignalSpy finished(response.get(), &QQuickImageResponse::finished);
    const bool readyWithoutGate = finished.wait(1000);
    oldDecodeGate.unlock();
    provider.waitForPendingWork();

    QVERIFY(readyWithoutGate);
    std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
    QVERIFY(texture != nullptr);
    QCOMPARE(texture->image().pixelColor(0, 0), QColor(Qt::green));
}

void AsyncImageProviderTest::navigationCancelsQueuedImageBeforeDecodingTheNextOne()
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

    const QString oldPath = images.filePath(QStringLiteral("old.png"));
    const QString nextPath = images.filePath(QStringLiteral("next.png"));
    QImage image(64, 64, QImage::Format_RGB32);
    image.fill(Qt::red);
    QVERIFY(image.save(oldPath));
    image.fill(Qt::green);
    QVERIFY(image.save(nextPath));
    const auto requestId = [](const QString& path) {
        return QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path)) +
               QStringLiteral("?licasa_stage=preview");
    };

    QSemaphore entered, release;
    provider.enqueueWork([&] {
        entered.release();
        release.acquire();
    });
    entered.acquire();
    std::unique_ptr<QQuickImageResponse> oldResponse(
        provider.requestImageResponse(requestId(oldPath), QSize(64, 64)));
    provider.releasePictureResources(true);
    std::unique_ptr<QQuickImageResponse> nextResponse(
        provider.requestImageResponse(requestId(nextPath), QSize(64, 64)));
    release.release();
    provider.waitForPendingWork();

    QVERIFY(oldResponse->textureFactory() == nullptr);
    std::unique_ptr<QQuickTextureFactory> nextTexture(nextResponse->textureFactory());
    QVERIFY(nextTexture != nullptr);
    QCOMPARE(nextTexture->image().pixelColor(0, 0), QColor(Qt::green));
}

void AsyncImageProviderTest::destructionDrainsQueuedWorkOnTheWorker()
{
    QTemporaryDir settings;
    QVERIFY(settings.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    Licasa::ViewerPreferences preferences;
    Licasa::ImageResourcePolicy policy(preferences);
    auto provider = std::make_unique<Licasa::AsyncImageProvider>(policy);
    QSemaphore entered, release;
    std::atomic_bool cleanupRan{false};
    std::atomic_bool cleanupRanOffMainThread{false};
    QThread* mainThread = QThread::currentThread();
    provider->enqueueWork([&] {
        entered.release();
        release.acquire();
    });
    entered.acquire();
    provider->enqueueWork([&] {
        cleanupRanOffMainThread = QThread::currentThread() != mainThread;
        cleanupRan = true;
    });
    // Keep cleanup queued when destruction begins, then let the active job
    // finish. Destruction must execute cleanup, not drop its closure.
    std::thread unblock([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        release.release();
    });
    provider.reset();
    unblock.join();
    QVERIFY(cleanupRan.load());
    QVERIFY(cleanupRanOffMainThread.load());
}
