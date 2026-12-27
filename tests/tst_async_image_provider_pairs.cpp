// A preview and the full picture requested together.

#include "tst_async_image_provider.h"

#include "app/application_settings.h"
#include "imaging/async_image_provider.h"
#include "imaging/image_resource_policy.h"
#include "imaging/parallel_decode_pair.h"

#include <QImage>
#include <QImageWriter>
#include <QProcess>
#include <QProcessEnvironment>
#include <QQuickTextureFactory>
#include <QRegularExpression>
#include <QSemaphore>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <memory>
#include <thread>

void AsyncImageProviderTest::parallelPairsJoinEitherRequestOrder_data()
{
    QTest::addColumn<bool>("previewFirst");
    QTest::newRow("preview-first") << true;
    QTest::newRow("full-first") << false;
}

void AsyncImageProviderTest::parallelPairsJoinEitherRequestOrder()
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

void AsyncImageProviderTest::presentedPreviewRemainsAvailableToLateFullRequest()
{
    using Registry = Licasa::ParallelDecodePairRegistry;
    Registry registry;
    const QByteArray identity(32, 'a');
    const auto preview = registry.claim(QStringLiteral("pair"), identity, Registry::Role::Preview);
    QVERIFY(preview);
    registry.markPresented(QStringLiteral("pair"));
    const auto full = registry.claim(QStringLiteral("pair"), identity, Registry::Role::Full);
    QVERIFY(full == preview);
    QVERIFY(full->previewPresented.load(std::memory_order_acquire));
}

void AsyncImageProviderTest::failedPreviewReleasesLateFullWithoutForgettingRole()
{
    using Registry = Licasa::ParallelDecodePairRegistry;
    Registry registry;
    const QByteArray identity(32, 'a');
    const auto preview = registry.claim(QStringLiteral("pair"), identity, Registry::Role::Preview);
    QVERIFY(preview);
    // Cancellation and decoder failure both guarantee that no frame arrives.
    preview->finishPreview(true);
    const auto full = registry.claim(QStringLiteral("pair"), identity, Registry::Role::Full);
    QVERIFY(full == preview);
    QVERIFY(full->previewPresented.load(std::memory_order_acquire));
    QVERIFY(full->previewFinished);
    QVERIFY(!registry.claim(QStringLiteral("pair"), identity, Registry::Role::Preview));
}

void AsyncImageProviderTest::duplicateOrMismatchedRequestCannotReplaceLivePair()
{
    using Registry = Licasa::ParallelDecodePairRegistry;
    Registry registry;
    const QByteArray identity(32, 'a');
    const auto preview = registry.claim(QStringLiteral("pair"), identity, Registry::Role::Preview);
    QVERIFY(preview);
    QVERIFY(!registry.claim(QStringLiteral("pair"), identity, Registry::Role::Preview));
    QVERIFY(!registry.claim(QStringLiteral("pair"), QByteArray(32, 'b'), Registry::Role::Full));
    const auto full = registry.claim(QStringLiteral("pair"), identity, Registry::Role::Full);
    QVERIFY(full == preview);
    QVERIFY(!registry.claim(QStringLiteral("pair"), identity, Registry::Role::Full));
    registry.markPresented(QStringLiteral("pair"));
    QVERIFY(full->previewPresented.load(std::memory_order_acquire));
    registry.markPresented(QStringLiteral("unknown"));
    const auto future = registry.claim(QStringLiteral("unknown"), identity, Registry::Role::Full);
    QVERIFY(future);
    QVERIFY(!future->previewPresented.load(std::memory_order_acquire));
}

void AsyncImageProviderTest::clearingPairsKeepsThoseOfPicturesStillShown()
{
    using Registry = Licasa::ParallelDecodePairRegistry;
    Registry registry;
    const QByteArray identity(32, 'a');
    const auto shown = registry.claim(QStringLiteral("shown"), identity, Registry::Role::Preview,
                                      QStringLiteral("/shown.jpg"));
    QVERIFY(shown);
    QVERIFY(registry.claim(QStringLiteral("left"), identity, Registry::Role::Preview,
                           QStringLiteral("/left.jpg")));

    registry.clear({QStringLiteral("/shown.jpg")});

    QVERIFY(registry.claim(QStringLiteral("shown"), identity, Registry::Role::Full) == shown);
    // The other pair is gone, so its preview role is free again.
    QVERIFY(registry.claim(QStringLiteral("left"), identity, Registry::Role::Preview));
}

void AsyncImageProviderTest::pairRegistryIsBoundedWithoutEvictingUnmatchedCounterpart()
{
    using Registry = Licasa::ParallelDecodePairRegistry;
    Registry registry;
    const QByteArray identity(32, 'a');
    std::shared_ptr<Licasa::ParallelDecodePair> first;
    for (qsizetype index = 0; index < Registry::maximumPairs; ++index) {
        const auto pair = registry.claim(QString::number(index), identity, Registry::Role::Preview);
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

void AsyncImageProviderTest::concurrentRoleClaimsShareOnePair()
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

void AsyncImageProviderTest::providerPairingIsIndependentOfRequestOrder_data()
{
    QTest::addColumn<bool>("previewFirst");
    QTest::addColumn<int>("collision");
    QTest::newRow("preview-first") << true << 0;
    QTest::newRow("full-first") << false << 0;
    QTest::newRow("same-id-other-image") << true << 1;
    QTest::newRow("same-id-other-render-settings") << true << 2;
}

void AsyncImageProviderTest::providerPairingIsIndependentOfRequestOrder()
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
    const QString base = QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
    QString fullBase = base;
    if (collision == 1) {
        const QString otherPath = images.filePath(QStringLiteral("other.png"));
        image.fill(Qt::blue);
        QVERIFY(image.save(otherPath));
        fullBase = QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(otherPath));
    }
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral(
                                        "^\\[Licasa\\] Decode phases: parallel-preview ")));
    QTest::ignoreMessage(
        QtInfoMsg,
        QRegularExpression(collision == 0
                               ? QStringLiteral("^\\[Licasa\\] Decode phases: speculative-full ")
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

// A paired preview whose full reader is already requested must not take the processing
// gate first: full detail would wait for all of it (N13). The full reader is held at the
// gate while the preview starts; released, full detail must get the gate at once, every
// time, instead of after the whole preview.
void AsyncImageProviderTest::pairedPreviewDoesNotMakeFullDetailWait()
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
    const QString base = QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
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
