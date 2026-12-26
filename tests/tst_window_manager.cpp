#include "app/application_settings.h"
#include "app/language_manager.h"
#include "app/window_manager.h"
#include "export/animation_export.h"
#include "export/image_save_service.h"
#include "export/motion_photo_export.h"
#include "imaging/async_image_provider.h"
#include "imaging/codec_plugins.h"
#include "imaging/format_support.h"
#include "imaging/image_animation.h"
#include "imaging/image_probe.h"
#include "imaging/image_resource_policy.h"
#include "media/photo_asset_probe.h"
#include "platform/native_window_ops.h"
#include "private_metadata_round3.h"

#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QMutexLocker>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtTest>
#include <memory>

using namespace Licasa;

class WindowManagerTest final : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        ImageResourcePolicy::initializeDecoderEnvironment();
        initializeImagePlugins();
    }

    void releasingOneWindowLeavesTheOthersLoading_data()
    {
        QTest::addColumn<bool>("navigate");
        QTest::newRow("moves-to-another-picture") << true;
        QTest::newRow("closes-its-picture") << false;
    }

    // Windows share one provider. What one gives up must not cancel what another still reads:
    // a cancelled request is never made again, so that window would stay blank.
    void releasingOneWindowLeavesTheOthersLoading()
    {
        QFETCH(bool, navigate);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto picture = [&directory](const QString& name, int side) {
            QImage fixture(side, side, QImage::Format_RGB32);
            fixture.fill(Qt::red);
            const QString path = directory.filePath(name);
            return fixture.save(path) ? QUrl::fromLocalFile(path) : QUrl();
        };
        const QUrl first = picture(QStringLiteral("first.png"), 16);
        const QUrl second = picture(QStringLiteral("second.png"), 24);
        const QUrl third = picture(QStringLiteral("third.png"), 32);

        ViewerPreferences preferences;
        ImageResourcePolicy policy(preferences);
        ImageProbe probe(policy);
        FormatSupport formats;
        ImageSaveService saveService(policy);
        BackgroundModeManager background;
        NativeWindowOps native;
        auto* provider = new AsyncImageProvider(policy);
        ImageAnimationService animations(policy, *provider);
        QQmlApplicationEngine engine;
        LanguageManager language;
        engine.addImageProvider("licasa", provider);
        engine.addImageProvider("animation", animations.createFrameProvider());
        const QVariantMap properties{
            {"languageManager", QVariant::fromValue(static_cast<QObject*>(&language))},
            {"appInfo", QVariantMap{{"version", "test"},
                                    {"installedAsSnap", false},
                                    {"hdrViewerBridgeEnabled", false}}},
            {"imageProbe", QVariant::fromValue(static_cast<QObject*>(&probe))},
            {"formatSupport", QVariant::fromValue(static_cast<QObject*>(&formats))},
            {"imageSaveService", QVariant::fromValue(static_cast<QObject*>(&saveService))},
            {"imageAnimationService", QVariant::fromValue(static_cast<QObject*>(&animations))},
            {"nativeWindowOps", QVariant::fromValue(static_cast<QObject*>(&native))},
            {"backgroundModeManager", QVariant::fromValue(static_cast<QObject*>(&background))},
            {"viewerPreferences", QVariant::fromValue(static_cast<QObject*>(&preferences))},
        };
        WindowManager manager(&engine, properties);
        manager.setImageResourcePolicy(&policy);
        manager.setMotionPhotoResourcePolicy(&policy);
        manager.setImageProvider(provider);
        manager.setImageSaveService(&saveService);
        // Also on a failed check: windows left behind would stall the next row.
        const auto closeWindows = qScopeGuard([&] {
            manager.destroyAllWindows();
            provider->waitForPendingWork();
            QThreadPool::globalInstance()->waitForDone();
        });

        const auto windowShowing = [](const QUrl& url) -> QQuickWindow* {
            for (QWindow* candidate : QGuiApplication::allWindows()) {
                auto* quick = qobject_cast<QQuickWindow*>(candidate);
                if (quick && quick->property("residentImageUrl").toUrl() == url) {
                    return quick;
                }
            }
            return nullptr;
        };
        const auto shownWidth = [](QQuickWindow* window) {
            const auto* viewport = window->findChild<QQuickItem*>("imageViewport");
            return viewport ? viewport->property("imageImplicitWidth").toReal() : -1.0;
        };

        QVERIFY(manager.openInNewWindow(first));
        QQuickWindow* leaving = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((leaving = windowShowing(first)), 15000);
        QTRY_COMPARE_WITH_TIMEOUT(shownWidth(leaving), 16.0, 15000);

        QSemaphore started;
        QSemaphore resume;
        auto releaseReaders = qScopeGuard([&resume] { resume.release(); });
        provider->enqueueWork([&] {
            started.release();
            resume.acquire();
        });
        started.acquire();
        QVERIFY(manager.openInNewWindow(second));
        QQuickWindow* staying = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((staying = windowShowing(second)), 15000);
        // Give Qt's reader thread time to hand the request to the busy provider.
        QTest::qWait(500);

        if (navigate) {
            QVERIFY(QMetaObject::invokeMethod(leaving, "loadImageUrl",
                                              Q_ARG(QVariant, QVariant::fromValue(third)),
                                              Q_ARG(QVariant, true)));
        } else {
            QVERIFY(QMetaObject::invokeMethod(leaving, "clearImageState"));
        }
        releaseReaders.dismiss();
        resume.release();

        QTRY_COMPARE_WITH_TIMEOUT(shownWidth(staying), 24.0, 10000);
        if (navigate) {
            QTRY_COMPARE_WITH_TIMEOUT(shownWidth(leaving), 32.0, 15000);
        }
    }

    void persistentShellRouting_data()
    {
        QTest::addColumn<QString>("state");
        for (const char* state :
             {"default", "crop", "adjustment", "failed-save-peer-quit", "image-save",
              "hidden-empty", "hidden-occupied", "motion-success", "motion-failure",
              "animation-success", "animation-failure", "damaged-navigation"}) {
            QTest::newRow(state) << QString::fromLatin1(state);
        }
    }

    void persistentShellRouting()
    {
        QFETCH(QString, state);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QUrl destination = QUrl::fromLocalFile(directory.filePath("another.png"));
        QImage fixture(16, 16, QImage::Format_RGB32);
        fixture.fill(Qt::red);
        QVERIFY(fixture.save(destination.toLocalFile()));
        ViewerPreferences preferences;
        ImageResourcePolicy policy(preferences);
        ImageProbe probe(policy);
        FormatSupport formats;
        ImageSaveService saveService(policy);
        BackgroundModeManager background;
        NativeWindowOps native;
        auto* provider = new AsyncImageProvider(policy);
        ImageAnimationService animations(policy, *provider);
        QQmlApplicationEngine engine;
        LanguageManager language;
        engine.addImageProvider("licasa", provider);
        engine.addImageProvider("animation", animations.createFrameProvider());
        const QVariantMap properties{
            {"languageManager", QVariant::fromValue(static_cast<QObject*>(&language))},
            {"appInfo", QVariantMap{{"version", "test"}, {"installedAsSnap", false}}},
            {"imageProbe", QVariant::fromValue(static_cast<QObject*>(&probe))},
            {"formatSupport", QVariant::fromValue(static_cast<QObject*>(&formats))},
            {"imageSaveService", QVariant::fromValue(static_cast<QObject*>(&saveService))},
            {"imageAnimationService", QVariant::fromValue(static_cast<QObject*>(&animations))},
            {"nativeWindowOps", QVariant::fromValue(static_cast<QObject*>(&native))},
            {"backgroundModeManager", QVariant::fromValue(static_cast<QObject*>(&background))},
            {"viewerPreferences", QVariant::fromValue(static_cast<QObject*>(&preferences))},
        };
        WindowManager manager(&engine, properties);
        manager.setImageResourcePolicy(&policy);
        manager.setMotionPhotoResourcePolicy(&policy);
        manager.setImageProvider(provider);
        manager.setImageSaveService(&saveService);
        const bool empty = state == "hidden-empty";
        QVERIFY(manager.createWindow({}, empty, true));
        QQuickWindow* shell = nullptr;
        for (QWindow* candidate : QGuiApplication::allWindows()) {
            auto* quick = qobject_cast<QQuickWindow*>(candidate);
            if (quick && quick->findChild<WindowSession*>(QString(), Qt::FindDirectChildrenOnly)) {
                shell = quick;
                break;
            }
        }
        QVERIFY(shell);
        if (!empty) {
            QTRY_VERIFY_WITH_TIMEOUT(shell->isVisible(), 15000);
        }
        if (state == "damaged-navigation") {
            auto* viewport = shell->findChild<QObject*>("imageViewport");
            QVERIFY(viewport);
            QTRY_COMPARE_WITH_TIMEOUT(viewport->property("imageStatus").toInt(), 1, 15000);
            const QUrl damaged = QUrl::fromLocalFile(directory.filePath("damaged.png"));
            QFile file(damaged.toLocalFile());
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(QByteArray::fromHex("89504e470d0a1a0a")), qint64(8));
            file.close();
            QVERIFY(QMetaObject::invokeMethod(shell, "loadImageUrl",
                                              Q_ARG(QVariant, QVariant::fromValue(damaged)),
                                              Q_ARG(QVariant, true)));
            auto* center = shell->findChild<QObject*>("notificationCenter");
            QVERIFY(center);
            QTRY_COMPARE_WITH_TIMEOUT(center->property("toastCategory").toString(),
                                      QStringLiteral("error"), 15000);
            QTRY_VERIFY_WITH_TIMEOUT(!shell->property("editorSourceAvailable").toBool(), 15000);
            const QUrl output = QUrl::fromLocalFile(directory.filePath("must-not-save.png"));
            QVERIFY(QMetaObject::invokeMethod(shell, "saveEditedImage",
                                              Q_ARG(QVariant, QVariant::fromValue(output))));
            QVERIFY(!saveService.busy());
            QVERIFY(!QFile::exists(output.toLocalFile()));
            manager.destroyAllWindows();
            provider->waitForPendingWork();
            QThreadPool::globalInstance()->waitForDone();
            return;
        }
        if (state.startsWith("motion-") || state.startsWith("animation-")) {
            const bool motion = state.startsWith("motion-");
            QUrl source;
            std::unique_ptr<MotionPhotoExportService> motionExport;
            std::unique_ptr<AnimationExportService> animationExport;
            QSignalSpy* completed = nullptr;
            QSignalSpy* failed = nullptr;
            std::unique_ptr<QSignalSpy> completedSpy;
            std::unique_ptr<QSignalSpy> failedSpy;
            const bool success = state.endsWith("success");
            if (motion) {
                const QString path = directory.filePath("motion.jpg");
                QFile file(path);
                QVERIFY(file.open(QIODevice::WriteOnly));
                const QByteArray bytes = MetadataRound3Fixtures::metadataJpeg(0, 0, true);
                QCOMPARE(file.write(bytes), bytes.size());
                file.close();
                source = QUrl::fromLocalFile(path);
                motionExport = std::make_unique<MotionPhotoExportService>();
                motionExport->setAsset(probePhotoAsset(source));
                QVERIFY(motionExport->available());
                QVERIFY(shell->setProperty(
                    "motionPhotoExportService",
                    QVariant::fromValue(static_cast<QObject*>(motionExport.get()))));
                completedSpy = std::make_unique<QSignalSpy>(
                    motionExport.get(), &MotionPhotoExportService::exportCompleted);
                failedSpy = std::make_unique<QSignalSpy>(motionExport.get(),
                                                         &MotionPhotoExportService::exportFailed);
            } else {
                const QString gif =
                    QFINDTESTDATA("test-assets/animated/gif/standard-transparent-320x240.gif");
                QVERIFY(!gif.isEmpty());
                source = QUrl::fromLocalFile(gif);
                animationExport = std::make_unique<AnimationExportService>(policy);
                QVERIFY(shell->setProperty(
                    "animationExportService",
                    QVariant::fromValue(static_cast<QObject*>(animationExport.get()))));
                completedSpy = std::make_unique<QSignalSpy>(
                    animationExport.get(), &AnimationExportService::exportCompleted);
                failedSpy = std::make_unique<QSignalSpy>(animationExport.get(),
                                                         &AnimationExportService::exportFailed);
            }
            completed = completedSpy.get();
            failed = failedSpy.get();
            QVERIFY(shell->setProperty("residentImageUrl", source));
            QVERIFY(shell->setProperty("currentImageUrl", source));
            const QUrl output = QUrl::fromLocalFile(
                directory.filePath(motion ? (success ? "output.mp4" : "output.mov")
                                          : (success ? "output.gif" : "output.png")));
            QVERIFY(motion ? motionExport->exportCopy(output)
                           : animationExport->exportCopy(source, output));
            QVERIFY(QMetaObject::invokeMethod(shell, "loadImageUrl",
                                              Q_ARG(QVariant, QVariant::fromValue(destination)),
                                              Q_ARG(QVariant, true)));
            QTRY_COMPARE_WITH_TIMEOUT(completed->count() + failed->count(), 1, 15000);
            QCOMPARE(completed->count(), success ? 1 : 0);
            QCOMPARE(shell->property("closeExportResults").toList().size(), 1);
            auto* center = shell->findChild<QObject*>("notificationCenter");
            QVERIFY(center);
            bool found = false;
            for (const QVariant& notice : center->property("notifications").toList()) {
                const QVariantMap entry = notice.toMap();
                if (entry.value("operationKey").toString() ==
                    (motion ? "motion-export" : "animation-export")) {
                    QVERIFY(!entry.value("ongoing").toBool());
                    QCOMPARE(entry.value("category").toString(),
                             success ? QStringLiteral("success") : QStringLiteral("error"));
                    found = true;
                }
            }
            QVERIFY(found);
            manager.destroyAllWindows();
            provider->waitForPendingWork();
            QThreadPool::globalInstance()->waitForDone();
            return;
        }
        std::unique_ptr<QMutexLocker<QMutex>> saveGate;
        if (state == "crop") {
            QTRY_VERIFY_WITH_TIMEOUT(shell->property("editorSourceAvailable").toBool(), 15000);
            QVERIFY(QMetaObject::invokeMethod(shell, "beginCropMode"));
            QVERIFY(shell->property("editorCropMode").toBool());
        } else if (state == "adjustment" || state == "failed-save-peer-quit") {
            QVERIFY(shell->setProperty("editorExposure", 0.5));
            if (state == "failed-save-peer-quit") {
                QTRY_VERIFY_WITH_TIMEOUT(shell->property("editorSourceAvailable").toBool(), 15000);
                QSignalSpy failed(&saveService, &ImageSaveService::saveFailed);
                const QUrl output = QUrl::fromLocalFile(directory.filePath("missing/output.png"));
                QVERIFY(QMetaObject::invokeMethod(shell, "saveEditedImage",
                                                  Q_ARG(QVariant, QVariant::fromValue(output))));
                QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 15000);
                QVERIFY(shell->property("failedSaveHasDraft").toBool());
                QVERIFY(shell->setProperty("fullScreenMode", false));
                QSignalSpy blocked(&manager, &WindowManager::quitBlocked);
                QVERIFY(manager.createWindow({}, false, false));
                QQuickWindow* peer = nullptr;
                for (QWindow* candidate : QGuiApplication::allWindows()) {
                    auto* quick = qobject_cast<QQuickWindow*>(candidate);
                    if (quick && quick != shell &&
                        quick->findChild<WindowSession*>(QString(), Qt::FindDirectChildrenOnly)) {
                        peer = quick;
                        break;
                    }
                }
                QVERIFY(peer);
                QVERIFY(QMetaObject::invokeMethod(peer, "quitApp"));
                QCOMPARE(blocked.count(), 1);
                QVERIFY(shell->property("fullScreenMode").toBool());
                QVERIFY(shell->property("editPanelOpen").toBool());
                QCOMPARE(shell->property("editorExposure").toDouble(), 0.5);
                manager.destroyAllWindows();
                provider->waitForPendingWork();
                QThreadPool::globalInstance()->waitForDone();
                return;
            }
        } else if (state == "image-save") {
            QTRY_VERIFY_WITH_TIMEOUT(shell->property("editorSourceAvailable").toBool(), 15000);
            saveGate = std::make_unique<QMutexLocker<QMutex>>(&policy.processingMutex());
            const QUrl output = QUrl::fromLocalFile(directory.filePath("saved.png"));
            QVERIFY(QMetaObject::invokeMethod(shell, "saveEditedImage",
                                              Q_ARG(QVariant, QVariant::fromValue(output))));
            QVERIFY(saveService.busy());
            QCOMPARE(shell->property("ownedSaveKind").toString(), QStringLiteral("image"));
            QSignalSpy quitBlocked(&manager, &WindowManager::quitBlocked);
            manager.quitApplication();
            QCOMPARE(quitBlocked.count(), 1);
            QVERIFY(shell->property("exportCloseFeedbackActive").toBool());
        } else if (state == "hidden-occupied") {
            QVERIFY(shell->setProperty("residentImageUrl", destination));
            shell->hide();
        }
        const bool reuse = state == "default" || empty;
        QCOMPARE(shell->property("openRequiresNewWindow").toBool(), !reuse);
        const QUrl previous = shell->property("residentImageUrl").toUrl();
        auto* session = shell->findChild<WindowSession*>(QString(), Qt::FindDirectChildrenOnly);
        QSignalSpy opened(session, &WindowSession::openRequested);
        if (state == "crop") {
            QVERIFY(QMetaObject::invokeMethod(shell, "loadImageUrl",
                                              Q_ARG(QVariant, QVariant::fromValue(destination)),
                                              Q_ARG(QVariant, false)));
        } else {
            QVERIFY(manager.openInNewWindow(destination));
        }
        QCOMPARE(opened.count(), reuse ? 1 : 0);
        if (saveGate) {
            QVERIFY(saveService.busy());
            QQuickWindow* peer = nullptr;
            for (QWindow* candidate : QGuiApplication::allWindows()) {
                auto* quick = qobject_cast<QQuickWindow*>(candidate);
                if (quick && quick != shell &&
                    quick->findChild<WindowSession*>(QString(), Qt::FindDirectChildrenOnly)) {
                    peer = quick;
                    break;
                }
            }
            QVERIFY(peer);
            QSignalSpy blocked(&manager, &WindowManager::quitBlocked);
            QVERIFY(QMetaObject::invokeMethod(peer, "quitApp"));
            QCOMPARE(blocked.count(), 1);
            QVERIFY(shell->property("exportCloseFeedbackActive").toBool());
            QVERIFY(shell->isVisible());
            saveGate.reset();
        }
        if (!reuse) {
            QCOMPARE(shell->property("residentImageUrl").toUrl(), previous);
        }
        QTRY_COMPARE_WITH_TIMEOUT(manager.visibleWindowCount(),
                                  reuse || state == "hidden-occupied" ? 1 : 2, 15000);
        if (state == "image-save") {
            QTRY_VERIFY_WITH_TIMEOUT(!saveService.busy(), 30000);
            QCOMPARE(shell->property("closeExportResults").toList().size(), 1);
            QVERIFY(shell->property("exportCloseFeedbackActive").toBool());
        }
        manager.destroyAllWindows();
        provider->waitForPendingWork();
        QThreadPool::globalInstance()->waitForDone();
    }
};

QTEST_MAIN(WindowManagerTest)
#include "tst_window_manager.moc"
