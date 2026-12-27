#include "app/application_settings.h"
#include "app/language_manager.h"
#include "editor_test_support.h"
#include "export/image_save_service.h"
#include "imaging/async_image_provider.h"
#include "imaging/codec_plugins.h"
#include "imaging/format_support.h"
#include "imaging/image_animation.h"
#include "imaging/image_resource_policy.h"
#include "settings_error_test_support.h"
#include <QAnimationDriver>
#include <QColor>
#include <QCoreApplication>
#include <QDragEnterEvent>
#include <QEvent>
#include <QLocale>
#include <QMimeData>
#include <QMutexLocker>
#include <QPointer>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickImageResponse>
#include <QQuickItem>
#include <QQuickTextureFactory>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QUrlQuery>
#include <QtQuickTest/quicktest.h>
#include <atomic>
#include <memory>

// Animation assertions must inspect a known frame, independent of host scheduling.
// This driver is installed only by tests that explicitly control animation time.
class TestAnimationClock final : public QAnimationDriver {
    Q_OBJECT
  public:
    ~TestAnimationClock() override { endControl(); }
    Q_INVOKABLE void beginControl()
    {
        if (!controlled_) {
            elapsed_ = 0;
            install();
            controlled_ = true;
        }
    }
    Q_INVOKABLE void endControl()
    {
        if (controlled_) {
            uninstall();
            controlled_ = false;
        }
    }
    Q_INVOKABLE void advanceMilliseconds(int milliseconds)
    {
        if (controlled_ && milliseconds >= 0) {
            // QML registers animation jobs, then the unified timer starts them
            // through a second queued invocation. Flush both before stepping.
            QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
            elapsed_ += milliseconds;
            advanceAnimation();
        }
    }
    void advance() override { advanceAnimation(); }
    qint64 elapsed() const override { return elapsed_; }

  protected:
    void start() override
    {
        elapsed_ = 0;
        QAnimationDriver::start();
    }

  private:
    qint64 elapsed_ = 0;
    bool controlled_ = false;
};

struct PreviewRequestState {
    struct Request {
        int id;
        QString source;
        QSize requested;
        QPointer<QQuickImageResponse> response;
        bool cancelled = false;
        bool finished = false;
        bool holdAfterCancel = false;
    };
    QMutex mutex;
    QList<Request> requests;
    int nextId = 1;
};

class ControlledPreviewResponse final : public QQuickImageResponse {
  public:
    ControlledPreviewResponse(std::shared_ptr<PreviewRequestState> state, QString source,
                              QSize requested)
        : state_(std::move(state)), source_(std::move(source))
    {
        QMutexLocker lock(&state_->mutex);
        id_ = state_->nextId++;
        state_->requests.append({id_, source_, requested, this});
    }
    QQuickTextureFactory* textureFactory() const override
    {
        return QQuickTextureFactory::textureFactoryForImage(image_);
    }
    QString errorString() const override { return error_; }
    void cancel() override
    {
        {
            QMutexLocker lock(&state_->mutex);
            for (auto& request : state_->requests) {
                if (request.id == id_) {
                    request.cancelled = true;
                    if (request.holdAfterCancel) {
                        return;
                    }
                }
            }
        }
        QMetaObject::invokeMethod(this, [this] { publish(true); }, Qt::QueuedConnection);
    }
    void publish(bool fail)
    {
        if (published_.exchange(true)) {
            return;
        }
        if (fail) {
            error_ = QStringLiteral("Controlled image response failed");
        } else {
            const bool full =
                QUrlQuery(QUrl(QStringLiteral("image://previewTest/") + source_))
                    .queryItemValue(QStringLiteral("licasa_stage")) == QStringLiteral("full");
            image_ = QImage(full ? QSize(640, 480) : QSize(160, 120), QImage::Format_RGB32);
            image_.fill(full ? QColor(Qt::blue) : QColor(Qt::green));
        }
        {
            QMutexLocker lock(&state_->mutex);
            for (auto& request : state_->requests) {
                if (request.id == id_) {
                    request.finished = true;
                }
            }
        }
        emit finished();
    }

  private:
    std::shared_ptr<PreviewRequestState> state_;
    QString source_;
    int id_ = 0;
    QImage image_;
    QString error_;
    std::atomic_bool published_ = false;
};

class PreviewRequestController final : public QObject {
    Q_OBJECT
  public:
    const std::shared_ptr<PreviewRequestState> state = std::make_shared<PreviewRequestState>();

    Q_INVOKABLE QVariantList requests() const
    {
        QMutexLocker lock(&state->mutex);
        QVariantList values;
        for (const auto& request : state->requests) {
            values.append(QVariantMap{{"id", request.id},
                                      {"source", request.source},
                                      {"width", request.requested.width()},
                                      {"height", request.requested.height()},
                                      {"cancelled", request.cancelled},
                                      {"finished", request.finished}});
        }
        return values;
    }
    Q_INVOKABLE void reset()
    {
        QMutexLocker lock(&state->mutex);
        for (const auto& request : state->requests) {
            if (request.holdAfterCancel && request.cancelled && !request.finished) {
                publish(request.response, true);
            }
        }
        state->requests.clear();
    }
    Q_INVOKABLE bool holdAfterCancel(int id)
    {
        QMutexLocker lock(&state->mutex);
        for (auto& request : state->requests) {
            if (request.id == id && !request.cancelled && !request.finished) {
                request.holdAfterCancel = true;
                return true;
            }
        }
        return false;
    }
    Q_INVOKABLE bool release(int id, bool fail)
    {
        // Finish/cancel records are written before the response can be deleted.
        // Keep that lock through queued delivery so a late test release cannot
        // race deletion of a response which was already cancelled.
        QMutexLocker lock(&state->mutex);
        for (const auto& request : state->requests) {
            if (request.id == id && !request.finished &&
                (!request.cancelled || request.holdAfterCancel)) {
                return publish(request.response, fail);
            }
        }
        return false;
    }

  private:
    static bool publish(const QPointer<QQuickImageResponse>& response, bool fail)
    {
        if (!response) {
            return false;
        }
        return QMetaObject::invokeMethod(
            response.data(),
            [response, fail] {
                if (response) {
                    static_cast<ControlledPreviewResponse*>(response.data())->publish(fail);
                }
            },
            Qt::QueuedConnection);
    }
};

class ControlledPreviewProvider final : public QQuickAsyncImageProvider {
  public:
    explicit ControlledPreviewProvider(std::shared_ptr<PreviewRequestState> state)
        : state_(std::move(state))
    {}
    QQuickImageResponse* requestImageResponse(const QString& id, const QSize& requested) override
    {
        return new ControlledPreviewResponse(state_, id, requested);
    }

  private:
    std::shared_ptr<PreviewRequestState> state_;
};

class TestDrop final : public QObject {
    Q_OBJECT
  public:
    Q_INVOKABLE bool send(QQuickItem* target, const QList<QUrl>& urls)
    {
        auto* window = target->window();
        const QPoint pos =
            target->mapToScene({target->width() / 2, target->height() / 2}).toPoint();
        QMimeData mime;
        if (urls.isEmpty()) {
            mime.setText(QStringLiteral("no URLs"));
        } else {
            mime.setUrls(urls);
        }
        QDragEnterEvent enter(pos, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &enter);
        QDropEvent drop(pos, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &drop);
        return drop.isAccepted();
    }
};

class LicasaQuickSetup final : public QObject {
    Q_OBJECT
  public:
    LicasaQuickSetup()
    {
        const QString numericLocale = qEnvironmentVariable("LICASA_TEST_NUMERIC_LOCALE");
        if (!numericLocale.isEmpty()) {
            QLocale::setDefault(QLocale(numericLocale));
        }
        Licasa::ImageResourcePolicy::initializeDecoderEnvironment();
    }
  public slots:
    void qmlEngineAvailable(QQmlEngine* engine)
    {
        languageManager_ = std::make_unique<Licasa::LanguageManager>(
            languageSettings_.filePath("language.ini"), QStringLiteral(":/i18n"),
            QStringList{QStringLiteral("en-US")});
        connect(languageManager_.get(), &Licasa::LanguageManager::languageChanged, engine,
                &QQmlEngine::retranslate);
        engine->rootContext()->setContextProperty("testLanguageManager", languageManager_.get());
        Licasa::initializeImagePlugins();
        preferences_ = std::make_unique<Licasa::ViewerPreferences>();
        policy_ = std::make_unique<Licasa::ImageResourcePolicy>(*preferences_);
        editorSupport_.setProcessingGate(&policy_->processingMutex());
        formatSupport_ = std::make_unique<Licasa::FormatSupport>();
        engine->rootContext()->setContextProperty("testFormatSupport", formatSupport_.get());
        auto* provider = new Licasa::AsyncImageProvider(*policy_);
        animations_ = std::make_unique<Licasa::ImageAnimationService>(*policy_, *provider);
        engine->addImageProvider("testStill", provider);
        engine->addImageProvider("licasa", new Licasa::AsyncImageProvider(*policy_));
        saveService_ = std::make_unique<Licasa::ImageSaveService>(*policy_);
        engine->addImageProvider("animation", animations_->createFrameProvider());
        engine->addImageProvider("previewTest",
                                 new ControlledPreviewProvider(previewRequests_.state));
        engine->rootContext()->setContextProperty("testAnimationService", animations_.get());
        engine->rootContext()->setContextProperty("testPreviewRequests", &previewRequests_);
        engine->rootContext()->setContextProperty("testEditor", &editorSupport_);
        engine->rootContext()->setContextProperty("testSettingsErrors", &settingsErrorSupport_);
        engine->rootContext()->setContextProperty("testImageSaveService", saveService_.get());
        engine->rootContext()->setContextProperty("testAnimationClock", &animationClock_);
        engine->rootContext()->setContextProperty("testDrop", &drop_);
    }

  private:
    QTemporaryDir languageSettings_;
    std::unique_ptr<Licasa::LanguageManager> languageManager_;
    std::unique_ptr<Licasa::ViewerPreferences> preferences_;
    std::unique_ptr<Licasa::ImageResourcePolicy> policy_;
    std::unique_ptr<Licasa::FormatSupport> formatSupport_;
    std::unique_ptr<Licasa::ImageAnimationService> animations_;
    PreviewRequestController previewRequests_;
    EditorTestSupport editorSupport_;
    SettingsErrorTestSupport settingsErrorSupport_;
    TestAnimationClock animationClock_;
    TestDrop drop_;
    std::unique_ptr<Licasa::ImageSaveService> saveService_;
};

QUICK_TEST_MAIN_WITH_SETUP(licasa, LicasaQuickSetup)

#include "quicktest_main.moc"
