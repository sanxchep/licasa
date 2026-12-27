#include "app/application_settings.h"
#include "imaging/async_image_provider.h"
#include "imaging/compressed_input.h"
#include "imaging/fast_xpm_decode.h"
#ifdef LICASA_HAVE_FAST_SVGZ_INPUT
#include "imaging/fast_svgz_input.h"
#include <QBuffer>
#include <libdeflate.h>
#endif
#include "imaging/image_probe.h"
#include "imaging/image_resource_policy.h"
#include "imaging/parallel_decode_pair.h"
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

#include <QColorSpace>
#include <QDateTime>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QProcess>
#include <QProcessEnvironment>
#include <QQuickTextureFactory>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QtEndian>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <system_error>
#include <thread>
#include <vector>
#include <zlib.h>

namespace Licasa {
void setAsyncDecodeTestHook(std::function<void(const char*)>* hook);
}

class AsyncImageProviderTest final : public QObject {
    Q_OBJECT

  private slots:
    void pairedPreviewPresentsWhileFullStillOwnsAdmission()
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
        const QString base =
            QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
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
            base + QStringLiteral("?licasa_stage=full&licasa_parallel=full&licasa_pair=early"),
            {}));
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
            base +
                QStringLiteral("?licasa_stage=preview&licasa_parallel=preview&licasa_pair=early"),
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

    void cancelledFullKeepsPreviewAndGateAliveDuringDrain()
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
        const QString base =
            QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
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
            base + QStringLiteral("?licasa_stage=full&licasa_parallel=full&licasa_pair=drain"),
            {}));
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
            base +
                QStringLiteral("?licasa_stage=preview&licasa_parallel=preview&licasa_pair=drain"),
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

    void keeperLaunchFailureCanCancelBeforeSerialAdmission_data()
    {
        QTest::addColumn<bool>("failDetach");
        QTest::newRow("thread-create") << false;
        QTest::newRow("thread-detach") << true;
    }

    void keeperLaunchFailureCanCancelBeforeSerialAdmission()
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

    void pairedCancellationKeepsAdmission_data()
    {
        QTest::addColumn<int>("mode");
        QTest::newRow("normal") << 0;
        QTest::newRow("full-only") << 1;
        QTest::newRow("scope") << 2;
    }

    void pairedCancellationKeepsAdmission()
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
        const QString base =
            QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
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

    void rewriteKeepingSizeAndTimeIsReadAgain_data()
    {
        QTest::addColumn<bool>("inPlace");
        QTest::addColumn<bool>("duringDecode");
        QTest::newRow("replaced") << false << false;
        QTest::newRow("rewritten in place") << true << false;
        QTest::newRow("rewritten during a decode") << true << true;
    }

    // NATIVE-002: cached pixels and metadata belong to one file identity, not to a size and time.
    void rewriteKeepingSizeAndTimeIsReadAgain()
    {
#if defined(Q_OS_UNIX)
        QFETCH(bool, inPlace);
        QFETCH(bool, duringDecode);
        QTemporaryDir settings;
        QTemporaryDir images;
        QVERIFY(settings.isValid() && images.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Licasa::ViewerPreferences preferences;
        Licasa::ImageResourcePolicy policy(preferences);
        Licasa::AsyncImageProvider provider(policy);
        Licasa::ImageProbe probe(policy);
        const QString path = images.filePath(QStringLiteral("source.bmp"));
        const QDateTime modified = QDateTime::fromMSecsSinceEpoch(1700000000000LL);
        // A 2x3 and a 3x2 24-bit BMP are both 78 bytes.
        const auto write = [&](const QSize& size, const QColor& color) {
            QImage image(size, QImage::Format_RGB888);
            image.fill(color);
            const QString target = inPlace ? path : path + QStringLiteral(".next");
            QFile file(target);
            return file.open(QIODevice::WriteOnly) && image.save(&file, "bmp") && file.flush() &&
                   file.setFileTime(modified, QFileDevice::FileModificationTime) &&
                   (inPlace || std::rename(QFile::encodeName(target).constData(),
                                           QFile::encodeName(path).constData()) == 0);
        };
        const auto request = [&](int revision) {
            const QString id = QStringLiteral("%1/%2?licasa_stage=full")
                                   .arg(revision)
                                   .arg(QString::fromLatin1(QUrl::toPercentEncoding(path)));
            std::unique_ptr<QQuickImageResponse> response(
                provider.requestImageResponse(id, QSize()));
            QSignalSpy finished(response.get(), &QQuickImageResponse::finished);
            if (!finished.wait(5000)) {
                return QImage();
            }
            std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
            return texture ? texture->image() : QImage();
        };
        const auto probedSize = [&] {
            return probe.inspect(QUrl::fromLocalFile(path)).value(QStringLiteral("size")).toSize();
        };

        QVERIFY(write(QSize(2, 3), Qt::red));
        const qint64 bytes = QFileInfo(path).size();
        if (duringDecode) {
            // Rewrite after the old pixels were read and before they are cached.
            std::atomic_bool pending{true};
            bool written = false;
            std::function<void(const char*)> hook = [&](const char* phase) {
                if (qstrcmp(phase, "cache-before-lock") == 0 && pending.exchange(false)) {
                    written = write(QSize(3, 2), Qt::blue);
                }
            };
            Licasa::setAsyncDecodeTestHook(&hook);
            const auto unhook = qScopeGuard([&] {
                provider.waitForPendingWork();
                Licasa::setAsyncDecodeTestHook(nullptr);
            });
            request(1);
            QVERIFY(written);
        } else {
            QCOMPARE(request(1).size(), QSize(2, 3));
            QCOMPARE(probedSize(), QSize(2, 3));
            // An unchanged file is still served from the cache.
            const quint64 hits = provider.decodedBaseCacheHitCount();
            QCOMPARE(request(2).pixelColor(0, 0), QColor(Qt::red));
            QCOMPARE(provider.decodedBaseCacheHitCount(), hits + 1);
            QVERIFY(write(QSize(3, 2), Qt::blue));
        }
        QCOMPARE(QFileInfo(path).size(), bytes);
        QCOMPARE(QFileInfo(path).lastModified(), modified);
        const QImage rewritten = request(3);
        QCOMPARE(rewritten.size(), QSize(3, 2));
        QCOMPARE(rewritten.pixelColor(0, 0), QColor(Qt::blue));
        QCOMPARE(probedSize(), QSize(3, 2));
        provider.waitForPendingWork();
#else
        QSKIP("File identities are recorded on Unix only");
#endif
    }
    void cancelledDecodeCannotPublishAfterScopeCacheRetirement()
    {
        QTemporaryDir settings, images;
        QVERIFY(settings.isValid());
        QVERIFY(images.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Licasa::ViewerPreferences preferences;
        Licasa::ImageResourcePolicy policy(preferences);
        Licasa::AsyncImageProvider provider(policy);
        const QString path = images.filePath(QStringLiteral("old.png"));
        QImage source(64, 48, QImage::Format_RGB32);
        source.fill(Qt::red);
        QVERIFY(source.save(path));
        const QString id =
            QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path)) +
            QStringLiteral("?licasa_stage=full&licasa_parallel=full&licasa_pair=cache");
        QSemaphore beforeStore, allowStore, cleanupFinished;
        std::atomic_bool first{true};
        std::function<void(const char*)> hook = [&](const char* phase) {
            if (qstrcmp(phase, "cache-before-lock") == 0 && first.exchange(false)) {
                beforeStore.release();
                allowStore.acquire();
            }
        };
        Licasa::setAsyncDecodeTestHook(&hook);
        auto response = std::unique_ptr<QQuickImageResponse>(provider.requestImageResponse(id, {}));
        QSignalSpy finished(response.get(), &QQuickImageResponse::finished);
        const auto cleanup = qScopeGuard([&] {
            allowStore.release();
            provider.waitForPendingWork();
            Licasa::setAsyncDecodeTestHook(nullptr);
        });
        QVERIFY(beforeStore.tryAcquire(1, 5000));
        provider.releasePictureResources();
        provider.enqueueWork([&] { cleanupFinished.release(); });
        QVERIFY(cleanupFinished.tryAcquire(1, 5000));
        allowStore.release();
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        provider.waitForPendingWork();
        QVERIFY(response->textureFactory() == nullptr);
        QVERIFY(!provider.hasDecodedFullBase(QUrl::fromLocalFile(path)));
    }

    void pairedFullCancelledWhileWaitingForAdmission()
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

    void keeperLaunchFailureFallsBack_data()
    {
        QTest::addColumn<bool>("failDetach");
        QTest::newRow("thread-create") << false;
        QTest::newRow("thread-detach") << true;
    }

    void keeperLaunchFailureFallsBack()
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
        const QString base =
            QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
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
            base + QStringLiteral("?licasa_stage=full&licasa_parallel=full&licasa_pair=fallback"),
            {}));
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
            base + QStringLiteral(
                       "?licasa_stage=preview&licasa_parallel=preview&licasa_pair=fallback"),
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
#ifdef LICASA_HAVE_FAST_SVGZ_INPUT
    void svgzInputKeepsExactBytesAndNativeRendering()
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
            std::unique_ptr<libdeflate_compressor, decltype(&libdeflate_free_compressor)>
                compressor(libdeflate_alloc_compressor(1), &libdeflate_free_compressor);
            QVERIFY(compressor);
            QByteArray gzip(qsizetype(libdeflate_gzip_compress_bound(compressor.get(),
                                                                     size_t(document.size()))),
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

    void svgzInputRejectsBoundsCancellationAndNonExactGzip()
    {
        QTemporaryDir images;
        const QByteArray document =
            "<svg xmlns='http://www.w3.org/2000/svg' width='31' height='29'/>";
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

    void plainXpmMatchesNativePixelsAndRejectsMalformedOrOverBudgetInput()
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

    void decodingSurvivesTheFileBeingRewrittenInPlace()
    {
        QTemporaryDir images;
        QVERIFY(images.isValid());
        const QString xpm = images.filePath(QStringLiteral("rewritten.xpm"));
        QByteArray text = "/* XPM */\nstatic char *x[]={\"1000 1000 1 1\",\"a c #123456\",";
        const QByteArray row = '"' + QByteArray(1000, 'a') + "\",";
        for (int y = 0; y < 1000; ++y) {
            text += row;
        }
        text += "};";
        QList<std::pair<QString, QByteArray>> files{{xpm, text}};
#ifdef LICASA_HAVE_FAST_WEBP_PREVIEW
        const QString webp = images.filePath(QStringLiteral("rewritten.webp"));
        QImage source(1200, 800, QImage::Format_RGB32);
        source.fill(Qt::darkCyan);
        QVERIFY(source.save(webp, "webp"));
        QFile written(webp);
        QVERIFY(written.open(QIODevice::ReadOnly));
        files.append({webp, written.readAll()});
#endif
        const auto write = [](const std::pair<QString, QByteArray>& entry) {
            QFile file(entry.first);
            return file.open(QIODevice::WriteOnly) &&
                   file.write(entry.second) == entry.second.size();
        };
        QVERIFY(write(files.first()));
        std::atomic_bool stop{false};
        std::thread writer([&] {
            while (!stop) {
                for (const auto& entry : files) {
                    write(entry);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        });
        const auto join = qScopeGuard([&] {
            stop = true;
            writer.join();
        });
        // A mapped input ends the process with SIGBUS here. Refusing to decode is fine.
        for (int i = 0; i < 40; ++i) {
            Licasa::readFastXpm(xpm, 1'000'000, 4'000'000, nullptr);
#ifdef LICASA_HAVE_FAST_WEBP_PREVIEW
            Licasa::readFastWebpFull(webp, 1'000'000, nullptr);
            Licasa::readFastWebpPreview(webp, QSize(300, 200), 1'000'000, 1'000'000, nullptr);
#endif
        }
    }

    void initTestCase() { qputenv("LICASA_TRACE_FAST_PNM", QByteArrayLiteral("1")); }

    void completionIsDeliveredOnResponseThread_data()
    {
        QTest::addColumn<bool>("cancelled");
        QTest::addColumn<bool>("missing");
        QTest::newRow("decoded") << false << false;
        QTest::newRow("cancelled") << true << false;
        QTest::newRow("missing") << false << true;
    }

    void completionIsDeliveredOnResponseThread()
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

    void gzipInputThatInflatesTooFarIsNotDecoded()
    {
        if (!QImageReader::supportedImageFormats().contains("svg")) {
            QSKIP("Qt's SVG reader is not installed");
        }
        QTemporaryDir settings;
        QTemporaryDir images;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        // A ten pixel picture with spaces inside: small on disk, whatever it is called.
        const auto write = [&images](const QString& name, int paddingMiB) {
            const QString path = images.filePath(name);
            gzFile file = gzopen(QFile::encodeName(path).constData(), "wb1");
            if (!file) {
                return QString();
            }
            const auto put = [file](const QByteArray& bytes) {
                return gzwrite(file, bytes.constData(), unsigned(bytes.size())) ==
                       int(bytes.size());
            };
            bool written = put("<svg xmlns='http://www.w3.org/2000/svg' width='10' height='10'>");
            const QByteArray padding(1024 * 1024, ' ');
            for (int i = 0; i < paddingMiB; ++i) {
                written = written && put(padding);
            }
            written = put("</svg>") && written;
            return gzclose(file) == Z_OK && written ? path : QString();
        };
        const QString small = write(QStringLiteral("small.jpg"), 1);
        const QString large = write(QStringLiteral("large.jpg"), 520);
        QVERIFY(!small.isEmpty() && !large.isEmpty());
        QVERIFY(QFileInfo(large).size() < 8 * 1024 * 1024);
        QVERIFY(Licasa::inflatesWithinLimit(small));
        QVERIFY(!Licasa::inflatesWithinLimit(large));

        Licasa::ViewerPreferences preferences;
        Licasa::ImageResourcePolicy policy(preferences);
        const Licasa::ImageProbe probe(policy);
        QCOMPARE(probe.inspect(QUrl::fromLocalFile(small)).value("size").toSize(), QSize(10, 10));
        QVERIFY(!probe.inspect(QUrl::fromLocalFile(large)).contains("size"));

        Licasa::AsyncImageProvider provider(policy);
        for (const bool refused : {false, true}) {
            // A screen-sized request takes the quick preview path first.
            for (const QSize& requested : {QSize(), QSize(800, 600)}) {
                const QString id =
                    QStringLiteral("1/") +
                    QString::fromLatin1(QUrl::toPercentEncoding(refused ? large : small));
                std::unique_ptr<QQuickImageResponse> response(
                    provider.requestImageResponse(id, requested));
                QSignalSpy finished(response.get(), &QQuickImageResponse::finished);
                QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 20000);
                const std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
                QCOMPARE(bool(texture), !refused);
                QCOMPARE(response->errorString().isEmpty(), !refused);
            }
        }
        provider.waitForPendingWork();
    }

    void parallelPairsJoinEitherRequestOrder_data()
    {
        QTest::addColumn<bool>("previewFirst");
        QTest::newRow("preview-first") << true;
        QTest::newRow("full-first") << false;
    }

    void parallelPairsJoinEitherRequestOrder()
    {
        QFETCH(bool, previewFirst);
        using Registry = Licasa::ParallelDecodePairRegistry;
        Registry registry;
        const QByteArray identity(32, 'a');
        const auto firstRole = previewFirst ? Registry::Role::Preview : Registry::Role::Full;
        const auto secondRole = previewFirst ? Registry::Role::Full : Registry::Role::Preview;
        const auto first = registry.claim(QStringLiteral("pair"), identity, firstRole);
        const auto second = registry.claim(QStringLiteral("pair"), identity, secondRole);
        QVERIFY(first);
        QVERIFY(first == second);
    }

    void presentedPreviewRemainsAvailableToLateFullRequest()
    {
        using Registry = Licasa::ParallelDecodePairRegistry;
        Registry registry;
        const QByteArray identity(32, 'a');
        const auto preview =
            registry.claim(QStringLiteral("pair"), identity, Registry::Role::Preview);
        QVERIFY(preview);
        registry.markPresented(QStringLiteral("pair"));
        const auto full = registry.claim(QStringLiteral("pair"), identity, Registry::Role::Full);
        QVERIFY(full == preview);
        QVERIFY(full->previewPresented.load(std::memory_order_acquire));
    }

    void failedPreviewReleasesLateFullWithoutForgettingRole()
    {
        using Registry = Licasa::ParallelDecodePairRegistry;
        Registry registry;
        const QByteArray identity(32, 'a');
        const auto preview =
            registry.claim(QStringLiteral("pair"), identity, Registry::Role::Preview);
        QVERIFY(preview);
        // Cancellation and decoder failure both guarantee that no frame arrives.
        preview->finishPreview(true);
        const auto full = registry.claim(QStringLiteral("pair"), identity, Registry::Role::Full);
        QVERIFY(full == preview);
        QVERIFY(full->previewPresented.load(std::memory_order_acquire));
        QVERIFY(full->previewFinished);
        QVERIFY(!registry.claim(QStringLiteral("pair"), identity, Registry::Role::Preview));
    }

    void duplicateOrMismatchedRequestCannotReplaceLivePair()
    {
        using Registry = Licasa::ParallelDecodePairRegistry;
        Registry registry;
        const QByteArray identity(32, 'a');
        const auto preview =
            registry.claim(QStringLiteral("pair"), identity, Registry::Role::Preview);
        QVERIFY(preview);
        QVERIFY(!registry.claim(QStringLiteral("pair"), identity, Registry::Role::Preview));
        QVERIFY(!registry.claim(QStringLiteral("pair"), QByteArray(32, 'b'), Registry::Role::Full));
        const auto full = registry.claim(QStringLiteral("pair"), identity, Registry::Role::Full);
        QVERIFY(full == preview);
        QVERIFY(!registry.claim(QStringLiteral("pair"), identity, Registry::Role::Full));
        registry.markPresented(QStringLiteral("pair"));
        QVERIFY(full->previewPresented.load(std::memory_order_acquire));
        registry.markPresented(QStringLiteral("unknown"));
        const auto future =
            registry.claim(QStringLiteral("unknown"), identity, Registry::Role::Full);
        QVERIFY(future);
        QVERIFY(!future->previewPresented.load(std::memory_order_acquire));
    }

    void clearingPairsKeepsThoseOfPicturesStillShown()
    {
        using Registry = Licasa::ParallelDecodePairRegistry;
        Registry registry;
        const QByteArray identity(32, 'a');
        const auto shown = registry.claim(QStringLiteral("shown"), identity,
                                          Registry::Role::Preview, QStringLiteral("/shown.jpg"));
        QVERIFY(shown);
        QVERIFY(registry.claim(QStringLiteral("left"), identity, Registry::Role::Preview,
                               QStringLiteral("/left.jpg")));

        registry.clear({QStringLiteral("/shown.jpg")});

        QVERIFY(registry.claim(QStringLiteral("shown"), identity, Registry::Role::Full) == shown);
        // The other pair is gone, so its preview role is free again.
        QVERIFY(registry.claim(QStringLiteral("left"), identity, Registry::Role::Preview));
    }

    void pairRegistryIsBoundedWithoutEvictingUnmatchedCounterpart()
    {
        using Registry = Licasa::ParallelDecodePairRegistry;
        Registry registry;
        const QByteArray identity(32, 'a');
        std::shared_ptr<Licasa::ParallelDecodePair> first;
        for (qsizetype index = 0; index < Registry::maximumPairs; ++index) {
            const auto pair =
                registry.claim(QString::number(index), identity, Registry::Role::Preview);
            QVERIFY(pair);
            if (index == 0) {
                first = pair;
            }
        }
        QVERIFY(!registry.claim(QStringLiteral("overflow"), identity, Registry::Role::Full));
        QVERIFY(registry.claim(QStringLiteral("0"), identity, Registry::Role::Full) == first);
        registry.clear();
        registry.markPresented(QStringLiteral("0"));
        QVERIFY(!first->previewPresented.load(std::memory_order_acquire));
        const auto next = registry.claim(QStringLiteral("next"), identity, Registry::Role::Preview);
        QVERIFY(next);
        first->finishPreview(true);
        QVERIFY(first->previewFinished);
        QVERIFY(!next->previewPresented.load(std::memory_order_acquire));
        QVERIFY(registry.claim(QStringLiteral("next"), identity, Registry::Role::Full) == next);
        QVERIFY(!registry.claim(QString(Registry::maximumIdLength + 1, 'x'), identity,
                                Registry::Role::Full));
        QVERIFY(!registry.claim(QStringLiteral("bad-fingerprint"), QByteArray("short"),
                                Registry::Role::Full));
    }

    void concurrentRoleClaimsShareOnePair()
    {
        using Registry = Licasa::ParallelDecodePairRegistry;
        for (int attempt = 0; attempt < 16; ++attempt) {
            Registry registry;
            const QByteArray identity(32, 'a');
            QSemaphore begin;
            std::shared_ptr<Licasa::ParallelDecodePair> preview;
            std::shared_ptr<Licasa::ParallelDecodePair> full;
            std::thread previewThread([&] {
                begin.acquire();
                preview = registry.claim(QStringLiteral("pair"), identity, Registry::Role::Preview);
            });
            std::thread fullThread([&] {
                begin.acquire();
                full = registry.claim(QStringLiteral("pair"), identity, Registry::Role::Full);
            });
            begin.release(2);
            previewThread.join();
            fullThread.join();
            QVERIFY(preview);
            QVERIFY(preview == full);
        }
    }

    void providerPairingIsIndependentOfRequestOrder_data()
    {
        QTest::addColumn<bool>("previewFirst");
        QTest::addColumn<int>("collision");
        QTest::newRow("preview-first") << true << 0;
        QTest::newRow("full-first") << false << 0;
        QTest::newRow("same-id-other-image") << true << 1;
        QTest::newRow("same-id-other-render-settings") << true << 2;
    }

    void providerPairingIsIndependentOfRequestOrder()
    {
        QFETCH(bool, previewFirst);
        QFETCH(int, collision);
        // The phase trace flag is cached on first decode. Run this integration
        // in a fresh child so it does not alter tracing for the rest of the suite.
        if (!qEnvironmentVariableIsSet("LICASA_PAIR_ORDER_TEST_CHILD")) {
            QProcess child;
            QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
            environment.insert(QStringLiteral("LICASA_PAIR_ORDER_TEST_CHILD"), QStringLiteral("1"));
            environment.insert(QStringLiteral("LICASA_TRACE_DECODE_PHASES"), QStringLiteral("1"));
            child.setProcessEnvironment(environment);
            child.setProcessChannelMode(QProcess::MergedChannels);
            child.start(QCoreApplication::applicationFilePath(),
                        {QStringLiteral("providerPairingIsIndependentOfRequestOrder:") +
                             QString::fromLatin1(QTest::currentDataTag()),
                         QStringLiteral("-platform"), QStringLiteral("offscreen")});
            const bool finished = child.waitForFinished(15000);
            if (!finished) {
                child.kill();
                child.waitForFinished(5000);
            }
            const QByteArray output = child.readAll();
            QVERIFY2(finished, output.constData());
            QVERIFY2(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0,
                     output.constData());
            return;
        }
        QTemporaryDir settings;
        QTemporaryDir images;
        QVERIFY(settings.isValid());
        QVERIFY(images.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Licasa::ViewerPreferences preferences;
        Licasa::ImageResourcePolicy policy(preferences);
        Licasa::AsyncImageProvider provider(policy);
        const QString path = images.filePath(QStringLiteral("pair.png"));
        QImage image(64, 48, QImage::Format_RGB32);
        image.fill(Qt::green);
        QVERIFY(image.save(path));
        const QString base =
            QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
        QString fullBase = base;
        if (collision == 1) {
            const QString otherPath = images.filePath(QStringLiteral("other.png"));
            image.fill(Qt::blue);
            QVERIFY(image.save(otherPath));
            fullBase =
                QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(otherPath));
        }
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral(
                                            "^\\[Licasa\\] Decode phases: parallel-preview ")));
        QTest::ignoreMessage(
            QtInfoMsg,
            QRegularExpression(
                collision == 0 ? QStringLiteral("^\\[Licasa\\] Decode phases: speculative-full ")
                               : QStringLiteral("^\\[Licasa\\] Decode phases: full ")));
        const auto request = [&](bool preview) {
            return std::unique_ptr<QQuickImageResponse>(provider.requestImageResponse(
                (preview ? base : fullBase) +
                    (preview ? QStringLiteral("?licasa_stage=preview&licasa_parallel=preview")
                             : QStringLiteral("?licasa_stage=full&licasa_parallel=full")) +
                    QStringLiteral("&licasa_pair=order-test") +
                    ((!preview && collision == 2) ? QStringLiteral("&cm=false") : QString()),
                preview ? QSize(16, 12) : QSize()));
        };
        QMutexLocker gate(&policy.processingMutex());
        auto first = request(previewFirst);
        auto second = request(!previewFirst);
        gate.unlock();
        provider.waitForPendingWork();
        QQuickImageResponse* preview = previewFirst ? first.get() : second.get();
        QQuickImageResponse* full = previewFirst ? second.get() : first.get();
        QVERIFY(preview->errorString().isEmpty());
        QVERIFY(full->errorString().isEmpty());
        std::unique_ptr<QQuickTextureFactory> previewTexture(preview->textureFactory());
        std::unique_ptr<QQuickTextureFactory> fullTexture(full->textureFactory());
        QVERIFY(previewTexture);
        QVERIFY(fullTexture);
        QCOMPARE(previewTexture->image().size(), QSize(16, 12));
        QCOMPARE(fullTexture->image().size(), QSize(64, 48));
        QCOMPARE(previewTexture->image().pixelColor(8, 6), QColor(Qt::green));
        QCOMPARE(fullTexture->image().pixelColor(32, 24),
                 collision == 1 ? QColor(Qt::blue) : QColor(Qt::green));
    }

#ifdef LICASA_HAVE_FAST_WEBP_PREVIEW
    void webpBaseEligibilityRejectsExtendedAndOversizedInput()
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

    void simpleWebpPreviewUsesBoundedBufferAndRejectsCancellation()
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

    void fullWebpMatchesQtAndCanStop()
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
    void largeGrayTiffPreviewStaysBoundedAndCancelable()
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
        QVERIFY(Licasa::readFastTiffPreview(path, QSize(1200, 900), 100000, 100000, &cancelled)
                    .isNull());
    }
    void deflateRgbTiffPreviewKeepsPixelsAndBudget()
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
            QVERIFY(Licasa::readFastTiffPreview(path, QSize(320, 240), 80000, 320000, &cancelled)
                        .isNull());
        }
    }
#endif

    void nearbyPreviewPreparesWhileFullDecoderOwnsGate()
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

    void largeWebpNearbyPreviewRespectsDistanceAndMemory()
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
        std::unique_ptr<QQuickImageResponse> response(
            provider.requestImageResponse(request, target));
        provider.waitForPendingWork();
        QVERIFY2(response->errorString().isEmpty(), qPrintable(response->errorString()));
        std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
        QVERIFY(texture);
        QCOMPARE(texture->textureSize(), target);
        QVERIFY(provider.nearbyPreviewHitCount() > hitsBefore);
    }

    void ordinaryPnmPreviewPreservesFullDetail_data()
    {
        QTest::addColumn<bool>("binary");
        QTest::addColumn<QString>("suffix");
        QTest::newRow("p6-ppm") << true << QStringLiteral("ppm");
        QTest::newRow("p6-pnm") << true << QStringLiteral("pnm");
        QTest::newRow("p3-fallback") << false << QStringLiteral("ppm");
    }

    void ordinaryPnmPreviewPreservesFullDetail()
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
        const QString base =
            QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
        if (!expected.colorSpace().isValid()) {
            expected.setColorSpace(QColorSpace(QColorSpace::SRgb));
        }
        if (binary) {
            QTest::ignoreMessage(
                QtInfoMsg, QRegularExpression(QStringLiteral("^\\[Licasa\\] Fast PNM preview:")));
        }
        std::unique_ptr<QQuickImageResponse> preview(provider.requestImageResponse(
            base + QStringLiteral("?licasa_stage=preview&cm=0"), target));
        provider.waitForPendingWork();
        QVERIFY2(preview->errorString().isEmpty(), qPrintable(preview->errorString()));
        std::unique_ptr<QQuickTextureFactory> previewTexture(preview->textureFactory());
        QVERIFY(previewTexture);
        QCOMPARE(previewTexture->image(),
                 expected.convertToFormat(previewTexture->image().format()));
        QVERIFY(!provider.hasDecodedFullBase(QUrl::fromLocalFile(path)));

        QImageReader fullReader(path);
        fullReader.setAutoTransform(true);
        QImage fullReference = fullReader.read();
        QVERIFY(!fullReference.isNull());
        if (!fullReference.colorSpace().isValid()) {
            fullReference.setColorSpace(QColorSpace(QColorSpace::SRgb));
        }
        std::unique_ptr<QQuickImageResponse> full(provider.requestImageResponse(
            base + QStringLiteral("?licasa_stage=full&cm=0"), QSize()));
        provider.waitForPendingWork();
        QVERIFY2(full->errorString().isEmpty(), qPrintable(full->errorString()));
        std::unique_ptr<QQuickTextureFactory> fullTexture(full->textureFactory());
        QVERIFY(fullTexture);
        QCOMPARE(fullTexture->image(),
                 fullReference.convertToFormat(fullTexture->image().format()));
        QCOMPARE(fullTexture->image().size(), sourceSize);
    }

    // A paired preview whose full reader is already requested must not take the processing
    // gate first: full detail would wait for all of it (N13). The full reader is held at the
    // gate while the preview starts; released, full detail must get the gate at once, every
    // time, instead of after the whole preview.
    void pairedPreviewDoesNotMakeFullDetailWait()
    {
        // The phase trace flag is cached on first decode: run in a fresh child, as above.
        if (!qEnvironmentVariableIsSet("LICASA_PAIR_RACE_TEST_CHILD")) {
            QProcess child;
            QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
            environment.insert(QStringLiteral("LICASA_PAIR_RACE_TEST_CHILD"), QStringLiteral("1"));
            environment.insert(QStringLiteral("LICASA_TRACE_DECODE_PHASES"), QStringLiteral("1"));
            child.setProcessEnvironment(environment);
            child.setProcessChannelMode(QProcess::MergedChannels);
            child.start(QCoreApplication::applicationFilePath(),
                        {QStringLiteral("pairedPreviewDoesNotMakeFullDetailWait"),
                         QStringLiteral("-platform"), QStringLiteral("offscreen")});
            const bool finished = child.waitForFinished(15000);
            if (!finished) {
                child.kill();
                child.waitForFinished(5000);
            }
            const QByteArray output = child.readAll();
            QVERIFY2(finished, output.constData());
            QVERIFY2(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0,
                     output.constData());
            return;
        }
        QTemporaryDir settings;
        QTemporaryDir images;
        QVERIFY(settings.isValid());
        QVERIFY(images.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Licasa::ViewerPreferences preferences;
        Licasa::ImageResourcePolicy policy(preferences);
        // The preview reads the whole file: long enough to tell waiting from not waiting.
        const QString path = images.filePath(QStringLiteral("race.png"));
        QImage image(4000, 3000, QImage::Format_RGB32);
        for (int y = 0; y < image.height(); ++y) {
            auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                line[x] = qRgb((x * 7 + y) & 255, (y * 3) & 255, (x ^ y) & 255);
            }
        }
        QImageWriter writer(path, "png");
        writer.setCompression(1);
        QVERIFY(writer.write(image));
        const QString base =
            QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
        for (int attempt = 0; attempt < 10; ++attempt) {
            Licasa::AsyncImageProvider provider(policy);
            const QString pair = QStringLiteral("&licasa_pair=race-%1").arg(attempt);
            // Held 5 ms; a full reader that waited for the preview shows its decode on top.
            QTest::ignoreMessage(QtInfoMsg,
                                 QRegularExpression(QStringLiteral(
                                     "^\\[Licasa\\] Decode phases: speculative-full queue_ms= \\S+ "
                                     "gate_ms= ([0-9]|[12][0-9])(\\.[0-9]+)?(e-[0-9]+)? ")));
            // The preview waits for its partner, not 30 ms for nothing.
            QTest::ignoreMessage(QtInfoMsg,
                                 QRegularExpression(QStringLiteral(
                                     "^\\[Licasa\\] Decode phases: parallel-preview queue_ms= \\S+ "
                                     "gate_ms= ([0-9]|1[0-9]|2[0-4])(\\.[0-9]+)?(e-[0-9]+)? ")));
            QMutexLocker gate(&policy.processingMutex());
            std::unique_ptr<QQuickImageResponse> full(provider.requestImageResponse(
                base + QStringLiteral("?licasa_stage=full&licasa_parallel=full") + pair, QSize()));
            std::unique_ptr<QQuickImageResponse> preview(provider.requestImageResponse(
                base + QStringLiteral("?licasa_stage=preview&licasa_parallel=preview") + pair,
                QSize(600, 450)));
            QThread::msleep(5);
            gate.unlock();
            provider.waitForPendingWork();
            QVERIFY(full->errorString().isEmpty());
            QVERIFY(preview->errorString().isEmpty());
            std::unique_ptr<QQuickTextureFactory> fullTexture(full->textureFactory());
            QVERIFY(fullTexture);
            QCOMPARE(fullTexture->image().size(), QSize(4000, 3000));
        }
    }

    // Next shows a prepared preview for QOI, Netpbm, TGA and a single-frame GIF too. An
    // animated GIF plays instead and gets none; XBM stays as it was.
    void moreStillFormatsAreReadyOnNext_data()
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

    void moreStillFormatsAreReadyOnNext()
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
            bytes =
                QByteArray::fromBase64("R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7");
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

    // When full detail follows, Qt's read is two to three times faster than the
    // streaming filter, and full detail takes its raster: the file is read once.
    void pnmPreviewBeforeFullDetailReadsTheFileOnce()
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

        const QString base =
            QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
        std::unique_ptr<QQuickImageResponse> preview(provider.requestImageResponse(
            base + QStringLiteral("?licasa_stage=preview&cm=0&licasa_full_follows=1"), target));
        provider.waitForPendingWork();
        QVERIFY2(preview->errorString().isEmpty(), qPrintable(preview->errorString()));
        std::unique_ptr<QQuickTextureFactory> previewTexture(preview->textureFactory());
        QVERIFY(previewTexture);
        QVERIFY(same(previewTexture->image(),
                     whole.scaled(target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)));
        QVERIFY(provider.hasDecodedFullBase(QUrl::fromLocalFile(path)));

        std::unique_ptr<QQuickImageResponse> full(provider.requestImageResponse(
            base + QStringLiteral("?licasa_stage=full&cm=0"), QSize()));
        provider.waitForPendingWork();
        QVERIFY2(full->errorString().isEmpty(), qPrintable(full->errorString()));
        std::unique_ptr<QQuickTextureFactory> fullTexture(full->textureFactory());
        QVERIFY(fullTexture);
        QVERIFY(same(fullTexture->image(), whole));
    }

    void largePngPreviewReusesItsDecodedFullBase()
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

        const QString base =
            QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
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
    void truncatedFastPngReleasesPartialRasters()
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
            QVERIFY(Licasa::readFastPngNearbyPreview(path, QSize(128, 128), 40000000,
                                                     8 * 1024 * 1024, &cancelled)
                        .isNull());
        }
    }

    void largePngGetsBoundedNearbyPreview()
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

    void fastPngRgbPreviewRespectsPixelsAndCancellation()
    {
        QTemporaryDir images;
        QVERIFY(images.isValid());
        const QString path = images.filePath(QStringLiteral("rgb.png"));
        QVERIFY(LicasaTest::writePlainLargePng(path, false));
        QVERIFY(Licasa::fastPngBaseEligible(path, 40000000));
        std::atomic_bool cancelled{false};
        const auto decoded = Licasa::readFastPngPreview(path, QSize(1000, 1000), 40000000,
                                                        8 * 1024 * 1024, &cancelled);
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
        QVERIFY(Licasa::readFastPngPreview(path, QSize(1000, 1000), 40000000, 8 * 1024 * 1024,
                                           &cancelled)
                    .preview.isNull());
        cancelled.store(false);
        QVERIFY(Licasa::readFastPngPreview(path, QSize(1000, 1000), 40000000, 1000, &cancelled)
                    .preview.isNull());
        QFile truncated(path);
        QVERIFY(truncated.open(QIODevice::ReadWrite));
        QVERIFY(truncated.resize(truncated.size() / 2));
        truncated.close();
        QVERIFY(Licasa::readFastPngPreview(path, QSize(1000, 1000), 40000000, 8 * 1024 * 1024,
                                           &cancelled)
                    .preview.isNull());
    }
#endif

    void selectedPreviewDoesNotWaitForCancelledFullDecodeGate()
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

    void navigationCancelsQueuedImageBeforeDecodingTheNextOne()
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

    void nearbyPreviewsKeepTinySourcesAtNativeSize_data()
    {
        QTest::addColumn<int>("extent");
        QTest::newRow("one-pixel") << 1;
        QTest::newRow("two-pixel") << 2;
    }

    void nearbyPreviewsKeepTinySourcesAtNativeSize()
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
        const QString id = QStringLiteral("1/") +
                           QString::fromLatin1(QUrl::toPercentEncoding(path)) +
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

    void nearbyPreviewsFollowViewportSizeChanges()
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
        const QString id = QStringLiteral("1/") +
                           QString::fromLatin1(QUrl::toPercentEncoding(path)) +
                           QStringLiteral("?licasa_stage=preview");
        const auto rasterFor = [&](const QSize& requested) {
            std::unique_ptr<QQuickImageResponse> response(
                provider.requestImageResponse(id, requested));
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

    void nearbyPreviewsStayWithinTheSelectedMemoryBudget()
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

    void destructionDrainsQueuedWorkOnTheWorker()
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
};

QTEST_MAIN(AsyncImageProviderTest)
#include "tst_async_image_provider.moc"
