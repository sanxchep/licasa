#include "app/application_settings.h"
#include "imaging/async_image_provider.h"
#include "imaging/early_decode.h"
#include "imaging/image_resource_policy.h"

#include <QBuffer>
#include <QColorSpace>
#include <QCoreApplication>
#include <QDateTime>
#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QQuickTextureFactory>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <cstdio>
#include <memory>

// A cold start decodes the photo it opens while the interface is built; the provider uses that
// result for the same, unchanged file instead of decoding it again (N7).
class EarlyDecodeTest final : public QObject {
    Q_OBJECT

    QTemporaryDir files_;
    QTemporaryDir settings_;
    std::unique_ptr<Licasa::ViewerPreferences> preferences_;
    std::unique_ptr<Licasa::ImageResourcePolicy> policy_;

    QString photo(const QString& name, const QSize& size, int seed = 0) const
    {
        QImage image(size, QImage::Format_RGB32);
        for (int y = 0; y < size.height(); ++y) {
            auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
            for (int x = 0; x < size.width(); ++x) {
                line[x] = qRgb((x / 7 + seed) & 255, (y / 5 + seed * 3) & 255, (x + y) / 11 & 255);
            }
        }
        const QString path = files_.filePath(name);
        return image.save(path, nullptr, 90) ? path : QString();
    }

    // The same photo with an Exif orientation of 6: shown turned a quarter clockwise.
    QString turnedPhoto(const QString& name, const QSize& stored) const
    {
        const QString plain = photo(name, stored, 3);
        QFile file(plain);
        if (plain.isEmpty() || !file.open(QIODevice::ReadWrite)) {
            return {};
        }
        QByteArray bytes = file.readAll();
        static const char exif[] = "\xff\xe1\x00\x22"
                                   "Exif\x00\x00"
                                   "MM\x00\x2a\x00\x00\x00\x08"
                                   "\x00\x01"
                                   "\x01\x12\x00\x03\x00\x00\x00\x01\x00\x06\x00\x00"
                                   "\x00\x00\x00\x00";
        bytes.insert(2, QByteArray(exif, sizeof(exif) - 1));
        file.resize(0);
        file.seek(0);
        return file.write(bytes) == bytes.size() ? plain : QString();
    }

    // The provider tags what it shows with a colour space: compare the pixels.
    static QImage pixels(const QImage& image)
    {
        QImage plain = image.convertToFormat(QImage::Format_ARGB32);
        plain.setColorSpace(QColorSpace());
        return plain;
    }

    // Two different photos of the same byte size: flat greys encode to equal lengths.
    static QByteArray flatJpeg(int grey, int side = 32)
    {
        QImage image(side, side, QImage::Format_RGB32);
        image.fill(qRgb(grey, grey, grey));
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "JPEG");
        return bytes;
    }

    static bool write(const QString& path, const QByteArray& bytes)
    {
        QFile file(path);
        return file.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
               file.write(bytes) == bytes.size();
    }

    static bool setModified(const QString& path, const QDateTime& time)
    {
        QFile file(path);
        return file.open(QIODevice::ReadWrite) &&
               file.setFileTime(time, QFileDevice::FileModificationTime);
    }

    static int grey(const QImage& image) { return image.isNull() ? -1 : qRed(image.pixel(0, 0)); }

    static QImage reference(const QString& path)
    {
        QImageReader reader(path);
        reader.setAutoTransform(true);
        return reader.read();
    }

    QImage request(Licasa::AsyncImageProvider& provider, const QString& path, const QString& query,
                   const QSize& size) const
    {
        std::unique_ptr<QQuickImageResponse> response(provider.requestImageResponse(
            "1/" + QString::fromLatin1(QUrl::toPercentEncoding(path)) + "?cm=0" + query, size));
        provider.waitForPendingWork();
        std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
        return texture ? texture->image() : QImage();
    }

  private slots:
    void initTestCase()
    {
        QVERIFY(files_.isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("LicasaEarlyDecodeTests"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_.path());
        preferences_ = std::make_unique<Licasa::ViewerPreferences>();
        policy_ = std::make_unique<Licasa::ImageResourcePolicy>(*preferences_);
        preferences_->setMaximumImageMegapixels(100);
        QCoreApplication::addLibraryPath(QCoreApplication::applicationDirPath() +
                                         QStringLiteral("/plugins"));
    }

    void startsOnlyForOneLocalStill_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("file");
        QTest::addColumn<bool>("background");
        QTest::addColumn<bool>("worthwhile");
        for (const char* name :
             {"a.jpg", "b.JPEG", "c.heic", "d.heif", "e.hif", "f.avif", "g.jxl"}) {
            QTest::newRow(name) << QString::fromLatin1(name) << true << false << true;
        }
        QTest::newRow("png") << "h.png" << true << false << false;
        QTest::newRow("webp") << "i.webp" << true << false << false;
        QTest::newRow("background") << "j.jpg" << true << true << false;
        QTest::newRow("missing") << "k.jpg" << false << false << false;
        QTest::newRow("folder") << "l.jpg" << false << false << false;
        QTest::newRow("remote") << "https://example.invalid/m.jpg" << false << false << false;
    }

    void startsOnlyForOneLocalStill()
    {
        QFETCH(QString, name);
        QFETCH(bool, file);
        QFETCH(bool, background);
        QFETCH(bool, worthwhile);
        QUrl url = QUrl(name);
        if (!name.startsWith("https:")) {
            const QString path = files_.filePath(name);
            if (file) {
                QFile out(path);
                QVERIFY(out.open(QIODevice::WriteOnly));
            } else if (QTest::currentDataTag() == QByteArray("folder")) {
                QVERIFY(QDir().mkpath(path));
            }
            url = QUrl::fromLocalFile(path);
        }
        QCOMPARE(Licasa::EarlyDecode::worthwhile(url, background), worthwhile);
    }

    void previewSizeFollowsTheViewer_data()
    {
        QTest::addColumn<QSize>("screen");
        QTest::addColumn<qreal>("ratio");
        QTest::addColumn<QSize>("expected");
        QTest::newRow("1080p") << QSize(1920, 1080) << 1.0 << QSize(2304, 1296);
        QTest::newRow("4k-capped") << QSize(3840, 2160) << 1.0 << QSize(3072, 1728);
        QTest::newRow("small-raised") << QSize(1280, 720) << 1.0 << QSize(1632, 1032);
        QTest::newRow("scaled") << QSize(1920, 1080) << 2.0 << QSize(4608, 2592);
    }

    void previewSizeFollowsTheViewer()
    {
        QFETCH(QSize, screen);
        QFETCH(qreal, ratio);
        QFETCH(QSize, expected);
        QCOMPARE(Licasa::EarlyDecode::previewSizeForScreen(screen, ratio), expected);
    }

    void decodesAPhotoThatFitsTheScreen()
    {
        const QString path = photo("fits.jpg", QSize(1300, 900));
        auto early = Licasa::EarlyDecode::start(path, QSize(1200, 800), 100'000'000);
        QVERIFY(early);
        const auto result = early->result(nullptr);
        QVERIFY(result);
        QCOMPARE(pixels(result->full), pixels(reference(path)));
    }

    // A larger photo shows a quick preview first: waiting for its whole raster would delay it.
    void leavesALargerPhotoToTheViewer()
    {
        const QString path = photo("large.jpg", QSize(3000, 2000));
        auto early = Licasa::EarlyDecode::start(path, QSize(1200, 800), 100'000'000);
        QVERIFY(early);
        QVERIFY(!early->result(nullptr));
    }

    // The screen check and the picture follow the orientation the photo is shown in.
    void followsTheShownOrientation_data()
    {
        QTest::addColumn<QSize>("stored");
        QTest::addColumn<bool>("decoded");
        QTest::newRow("fits-once-turned") << QSize(800, 500) << true;
        QTest::newRow("too-tall-once-turned") << QSize(1000, 600) << false;
    }

    void followsTheShownOrientation()
    {
        QFETCH(QSize, stored);
        QFETCH(bool, decoded);
        const QString path = turnedPhoto(QStringLiteral("turned.jpg"), stored);
        QVERIFY(!path.isEmpty());
        QCOMPARE(reference(path).size(), stored.transposed());
        auto early = Licasa::EarlyDecode::start(path, QSize(1200, 800), 100'000'000);
        const auto result = early->result(nullptr);
        QCOMPARE(bool(result), decoded);
        if (result) {
            QCOMPARE(pixels(result->full), pixels(reference(path)));
        }
    }

    void aChangedFileIsNotHandedOut()
    {
        const QString path = photo("changed.jpg", QSize(800, 600));
        auto early = Licasa::EarlyDecode::start(path, QSize(1200, 800), 100'000'000);
        QVERIFY(early->result(nullptr));
        QThread::msleep(20);
        QVERIFY(!photo("changed.jpg", QSize(640, 480), 9).isEmpty());
        QVERIFY(!early->result(nullptr));
    }

    void aBrokenFileOrTooLargeOneGivesNothing()
    {
        const QString broken = files_.filePath("broken.jpg");
        {
            QFile file(broken);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("\xff\xd8\xff\xe0not a photo", 15);
        }
        QVERIFY(
            !Licasa::EarlyDecode::start(broken, QSize(1200, 800), 100'000'000)->result(nullptr));
        const QString large = photo("limit.jpg", QSize(1200, 900));
        QVERIFY(!Licasa::EarlyDecode::start(large, QSize(1200, 800), 1'000'000)->result(nullptr));
    }

    void providerUsesItForFullDetail()
    {
        const QString path = photo("full.jpg", QSize(1500, 1000));
        Licasa::AsyncImageProvider plain(*policy_);
        const QImage expected = request(plain, path, "&licasa_stage=full", QSize());
        auto early = Licasa::EarlyDecode::start(path, QSize(2304, 1296), 100'000'000);
        Licasa::AsyncImageProvider provider(*policy_);
        provider.setEarlyDecode(early);
        const QImage shown = request(provider, path, "&licasa_stage=full", QSize());
        QCOMPARE(early->adoptions(), 1);
        QCOMPARE(pixels(shown), pixels(expected));
        QVERIFY(provider.hasDecodedFullBase(QUrl::fromLocalFile(path)));
    }

    void providerUsesItForThePreview_data()
    {
        QTest::addColumn<QSize>("requested");
        QTest::newRow("larger-than-the-photo") << QSize(1200, 800);
        QTest::newRow("smaller-than-the-photo") << QSize(600, 450);
    }

    void providerUsesItForThePreview()
    {
        QFETCH(QSize, requested);
        const QSize size(1100, 700);
        const QString path = photo("preview.jpg", size);
        auto early = Licasa::EarlyDecode::start(path, QSize(1200, 800), 100'000'000);
        Licasa::AsyncImageProvider provider(*policy_);
        provider.setEarlyDecode(early);
        const QImage image = request(provider, path, "&licasa_stage=preview", requested);
        QCOMPARE(early->adoptions(), 1);
        QCOMPARE(image.size(), size.scaled(requested, Qt::KeepAspectRatio).boundedTo(size));
        if (image.size() == size) {
            QCOMPARE(pixels(image), pixels(early->result(nullptr)->full));
        }
    }

    void anotherFileOrANavigationDecodesAsBefore()
    {
        const QString first = photo("first.jpg", QSize(900, 600));
        const QString second = photo("second.jpg", QSize(900, 600), 5);
        auto early = Licasa::EarlyDecode::start(first, QSize(2304, 1296), 100'000'000);
        Licasa::AsyncImageProvider provider(*policy_);
        provider.setEarlyDecode(early);
        const QImage other = request(provider, second, "&licasa_stage=full", QSize());
        QCOMPARE(early->adoptions(), 0);
        QCOMPARE(pixels(other), pixels(reference(second)));
        provider.releasePictureResources(true, QUrl::fromLocalFile(second));
        const QImage again = request(provider, first, "&licasa_stage=full", QSize());
        QCOMPARE(early->adoptions(), 0);
        QCOMPARE(pixels(again), pixels(reference(first)));
    }

    // Leaving the photo while its read still runs lets a worker drop it; the result is not used.
    void leavingMidReadLetsItGo()
    {
        const QString path = photo("leave.jpg", QSize(2600, 1450));
        auto early = Licasa::EarlyDecode::start(path, QSize(2304, 1296), 100'000'000);
        std::weak_ptr<Licasa::EarlyDecode> watched = early;
        {
            Licasa::AsyncImageProvider provider(*policy_);
            provider.setEarlyDecode(std::move(early));
            provider.releasePictureResources(false, QUrl());
            const QImage shown = request(provider, path, "&licasa_stage=full", QSize());
            QCOMPARE(pixels(shown), pixels(reference(path)));
        }
        QTRY_VERIFY(watched.expired());
    }

    // The photo the path names after the read is another file: a rename of an equal-size photo
    // over it with the same modification time, a link pointed at another photo written in the
    // same millisecond (the audit's case), or the same file rewritten in place with its time put
    // back. None hands out the old pixels; the provider shows the current photo.
    void aReplacedFileIsNotHandedOut_data()
    {
        QTest::addColumn<QString>("change");
        QTest::newRow("renamed-over") << "renamed-over";
        QTest::newRow("link-retargeted") << "link-retargeted";
        QTest::newRow("rewritten-in-place") << "rewritten-in-place";
    }

    void aReplacedFileIsNotHandedOut()
    {
        QFETCH(QString, change);
        const QByteArray first = flatJpeg(56), second = flatJpeg(200);
        QCOMPARE(first.size(), second.size());
        QTemporaryDir directory;
        const QString shown = directory.filePath("shown.jpg");
        const QString other = directory.filePath("other.jpg");
        const QString target = directory.filePath("first.jpg");
        if (change == "link-retargeted") {
            const auto stamps = [](const QString& path) {
                const QFileInfo info(path);
                return std::make_pair(info.lastModified().toMSecsSinceEpoch(),
                                      info.metadataChangeTime().toMSecsSinceEpoch());
            };
            for (int trial = 0; trial < 50; ++trial) {
                QVERIFY(write(target, first) && write(other, second));
                if (stamps(target) == stamps(other)) {
                    break;
                }
            }
            QVERIFY(QFile::link(target, shown));
        } else {
            QVERIFY(write(shown, first));
            QVERIFY(write(other, second));
        }
        auto early = Licasa::EarlyDecode::start(shown, QSize(1200, 800), 100'000'000);
        QVERIFY(early->result(nullptr));
        QCOMPARE(grey(early->result(nullptr)->full), 56);
        const QDateTime modified = QFileInfo(shown).lastModified();
        if (change == "renamed-over") {
            QVERIFY(setModified(other, modified));
            QCOMPARE(std::rename(QFile::encodeName(other).constData(),
                                 QFile::encodeName(shown).constData()),
                     0);
        } else if (change == "link-retargeted") {
            QVERIFY(QFile::remove(shown));
            QVERIFY(QFile::link(other, shown));
        } else {
            QVERIFY(write(shown, second));
            QVERIFY(setModified(shown, modified));
        }
        QCOMPARE(QFileInfo(shown).size(), qint64(first.size()));
        QCOMPARE(grey(reference(shown)), grey(QImage::fromData(second)));
        QVERIFY(!early->result(nullptr));
        Licasa::AsyncImageProvider provider(*policy_);
        provider.setEarlyDecode(early);
        QCOMPARE(grey(request(provider, shown, "&licasa_stage=full", QSize())),
                 grey(QImage::fromData(second)));
        QCOMPARE(early->adoptions(), 0);
    }

    // A change while the worker reads, made from the worker itself between opening and reading so
    // that timing cannot decide: bytes appended to the open file, or another photo renamed over
    // the path (the open descriptor still reads the old one).
    void aChangeDuringTheReadGivesNothing_data()
    {
        QTest::addColumn<bool>("renamed");
        QTest::newRow("appended-in-place") << false;
        QTest::newRow("renamed-over") << true;
    }

    void aChangeDuringTheReadGivesNothing()
    {
        QFETCH(bool, renamed);
        QTemporaryDir directory;
        const QString shown = directory.filePath("shown.jpg");
        const QString other = directory.filePath("other.jpg");
        QVERIFY(write(shown, flatJpeg(56)));
        QVERIFY(write(other, flatJpeg(200)));
        std::atomic_bool changed{false};
        auto early = Licasa::EarlyDecode::start(
            shown, QSize(1200, 800), 100'000'000, [&changed, renamed, shown, other] {
                if (renamed) {
                    changed = std::rename(QFile::encodeName(other).constData(),
                                          QFile::encodeName(shown).constData()) == 0;
                } else {
                    QFile file(shown);
                    changed = file.open(QIODevice::Append) && file.write("trailing", 8) == 8;
                }
            });
        QVERIFY(!early->result(nullptr));
        QVERIFY(changed);
        Licasa::AsyncImageProvider provider(*policy_);
        provider.setEarlyDecode(early);
        QCOMPARE(grey(request(provider, shown, "&licasa_stage=full", QSize())),
                 renamed ? grey(QImage::fromData(flatJpeg(200))) : grey(reference(shown)));
        QCOMPARE(early->adoptions(), 0);
    }

    // The request must have found the file that was read. The worker's hook points the link at
    // another photo while the request records its file, then back before the pixels are read: the
    // path names the photo that was read again at adoption, but the request saw another one.
    void aFileSwappedUnderTheRequestIsNotAdopted()
    {
        QTemporaryDir directory;
        const QString first = directory.filePath("first.jpg");
        const QString second = directory.filePath("second.jpg");
        const QString shown = directory.filePath("shown.jpg");
        QVERIFY(write(first, flatJpeg(56)));
        QVERIFY(write(second, flatJpeg(200, 64)));
        QVERIFY(QFile::link(first, shown));
        std::atomic_bool swapped{false};
        std::atomic_bool recorded{false};
        auto early = Licasa::EarlyDecode::start(shown, QSize(1200, 800), 100'000'000,
                                                [&swapped, &recorded, first, second, shown] {
                                                    QFile::remove(shown);
                                                    QFile::link(second, shown);
                                                    swapped = true;
                                                    QDeadlineTimer limit(10'000);
                                                    while (!recorded && !limit.hasExpired()) {
                                                        QThread::msleep(1);
                                                    }
                                                    QFile::remove(shown);
                                                    QFile::link(first, shown);
                                                });
        QTRY_VERIFY(swapped);
        Licasa::AsyncImageProvider provider(*policy_);
        provider.setEarlyDecode(early);
        std::unique_ptr<QQuickImageResponse> response(provider.requestImageResponse(
            "1/" + QString::fromLatin1(QUrl::toPercentEncoding(shown)) + "?cm=0&licasa_stage=full",
            QSize()));
        // The request records its file before it waits for the worker. Too short a wait could
        // only let it see the first photo and fail this test, never pass it wrongly.
        QThread::msleep(300);
        recorded = true;
        provider.waitForPendingWork();
        QVERIFY(early->result(nullptr));
        QCOMPARE(early->adoptions(), 0);
    }

    // The adopted raster is kept for the next request under the identity of the file it came
    // from: an equal-size photo renamed over the path later is decoded, not served from memory.
    void theKeptRasterFollowsTheFile()
    {
        QTemporaryDir directory;
        const QString shown = directory.filePath("shown.jpg");
        const QString other = directory.filePath("other.jpg");
        QVERIFY(write(shown, flatJpeg(56)));
        QVERIFY(write(other, flatJpeg(200)));
        auto early = Licasa::EarlyDecode::start(shown, QSize(1200, 800), 100'000'000);
        Licasa::AsyncImageProvider provider(*policy_);
        provider.setEarlyDecode(early);
        QCOMPARE(grey(request(provider, shown, "&licasa_stage=full", QSize())), 56);
        QCOMPARE(early->adoptions(), 1);
        QVERIFY(provider.hasDecodedFullBase(QUrl::fromLocalFile(shown)));
        QVERIFY(setModified(other, QFileInfo(shown).lastModified()));
        QCOMPARE(
            std::rename(QFile::encodeName(other).constData(), QFile::encodeName(shown).constData()),
            0);
        QVERIFY(!provider.hasDecodedFullBase(QUrl::fromLocalFile(shown)));
        QCOMPARE(grey(request(provider, shown, "&licasa_stage=full", QSize())), 200);
        QCOMPARE(early->adoptions(), 1);
    }

    // The audit's 6000 x 4300 photo read early under 100 MP, then the limit lowered to 25 MP: full
    // detail is declined as an ordinary decode declines it, a preview comes from the ordinary
    // bounded decode, and a raised limit lets the early raster be used again. The kept raster
    // is not reused once the limit is lowered again.
    void theCurrentLimitApplies()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath("large.jpg");
        {
            QImage image(6000, 4300, QImage::Format_RGB32);
            image.fill(Qt::gray);
            QVERIFY(image.save(path, nullptr, 80));
        }
        auto early = Licasa::EarlyDecode::start(
            path, Licasa::EarlyDecode::previewSizeForScreen(QSize(2560, 1440), 2.5),
            policy_->maximumImagePixels());
        QVERIFY(early->result(nullptr));
        Licasa::AsyncImageProvider provider(*policy_);
        provider.setEarlyDecode(early);
        preferences_->setMaximumImageMegapixels(25);
        QVERIFY(request(provider, path, "&licasa_stage=full", QSize()).isNull());
        const QImage preview = request(provider, path, "&licasa_stage=preview", QSize(1200, 800));
        QVERIFY(!preview.isNull());
        QVERIFY(preview.width() <= 1200 && preview.height() <= 800);
        QCOMPARE(early->adoptions(), 0);
        preferences_->setMaximumImageMegapixels(100);
        QCOMPARE(request(provider, path, "&licasa_stage=full", QSize()).size(), QSize(6000, 4300));
        QCOMPARE(early->adoptions(), 1);
        preferences_->setMaximumImageMegapixels(25);
        QVERIFY(request(provider, path, "&licasa_stage=full", QSize()).isNull());
        QCOMPARE(early->adoptions(), 1);
        preferences_->setMaximumImageMegapixels(100);
    }

    // At the limit exactly a photo is used; one row more is not.
    void aPhotoAtTheLimitIsUsed_data()
    {
        QTest::addColumn<QSize>("size");
        QTest::addColumn<bool>("used");
        QTest::newRow("25-mp") << QSize(5000, 5000) << true;
        QTest::newRow("one-row-more") << QSize(5000, 5001) << false;
    }

    void aPhotoAtTheLimitIsUsed()
    {
        QFETCH(QSize, size);
        QFETCH(bool, used);
        QTemporaryDir directory;
        const QString path = directory.filePath("boundary.jpg");
        {
            QImage image(size, QImage::Format_RGB32);
            image.fill(Qt::darkGray);
            QVERIFY(image.save(path, nullptr, 80));
        }
        auto early = Licasa::EarlyDecode::start(path, QSize(6000, 6000), 100'000'000);
        QVERIFY(early->result(nullptr));
        preferences_->setMaximumImageMegapixels(25);
        Licasa::AsyncImageProvider provider(*policy_);
        provider.setEarlyDecode(early);
        const QImage full = request(provider, path, "&licasa_stage=full", QSize());
        preferences_->setMaximumImageMegapixels(100);
        QCOMPARE(full.isNull(), !used);
        QCOMPARE(early->adoptions(), used ? 1 : 0);
    }

#ifdef LICASA_TEST_JXL
    // An animation is played by its own reader: its first frame is not read early. A still of the
    // same format is.
    void anAnimationIsLeftToItsPlayer_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("animated");
        QTest::newRow("animated-jxl") << "animated.jxl" << true;
        QTest::newRow("still-jxl") << "full-hd.jxl" << false;
    }

    void anAnimationIsLeftToItsPlayer()
    {
        QFETCH(QString, name);
        QFETCH(bool, animated);
        const QString path =
            QStringLiteral(LICASA_SOURCE_DIR "/tests/test-assets/modern/jxl/") + name;
        QImageReader reader(path);
        QVERIFY2(reader.canRead(), qPrintable(reader.errorString()));
        QCOMPARE(reader.supportsAnimation(), animated);
        QVERIFY(Licasa::EarlyDecode::worthwhile(QUrl::fromLocalFile(path), false));
        auto early = Licasa::EarlyDecode::start(path, QSize(2304, 1296), 100'000'000);
        const auto result = early->result(nullptr);
        QCOMPARE(bool(result), !animated);
        if (result) {
            QCOMPARE(pixels(result->full), pixels(reference(path)));
        }
    }
#endif
};

QTEST_MAIN(EarlyDecodeTest)
#include "tst_early_decode.moc"
