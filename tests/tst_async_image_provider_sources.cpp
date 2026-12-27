// The file behind a decode: rewrites, receipts and retired caches.

#include "tst_async_image_provider.h"

#include "app/application_settings.h"
#include "imaging/async_decode_test_hook.h"
#include "imaging/async_image_provider.h"
#include "imaging/compressed_input.h"
#include "imaging/fast_xpm_decode.h"
#include "imaging/image_probe.h"
#include "imaging/image_resource_policy.h"

#include <QDateTime>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QQuickTextureFactory>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <memory>
#include <thread>
#include <zlib.h>

#ifdef LICASA_HAVE_FAST_WEBP_PREVIEW
#include "imaging/fast_webp_preview.h"
#endif

void AsyncImageProviderTest::rewriteKeepingSizeAndTimeIsReadAgain_data()
{
    QTest::addColumn<bool>("inPlace");
    QTest::addColumn<bool>("duringDecode");
    QTest::newRow("replaced") << false << false;
    QTest::newRow("rewritten in place") << true << false;
    QTest::newRow("rewritten during a decode") << true << true;
}

// NATIVE-002: cached pixels and metadata belong to one file identity, not to a size and time.
void AsyncImageProviderTest::rewriteKeepingSizeAndTimeIsReadAgain()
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
        std::unique_ptr<QQuickImageResponse> response(provider.requestImageResponse(id, QSize()));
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

void AsyncImageProviderTest::cancelledDecodeCannotPublishAfterScopeCacheRetirement()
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
    const QString id = QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path)) +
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

void AsyncImageProviderTest::decodingSurvivesTheFileBeingRewrittenInPlace()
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
        return file.open(QIODevice::WriteOnly) && file.write(entry.second) == entry.second.size();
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

void AsyncImageProviderTest::gzipInputThatInflatesTooFarIsNotDecoded()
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
            return gzwrite(file, bytes.constData(), unsigned(bytes.size())) == int(bytes.size());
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
