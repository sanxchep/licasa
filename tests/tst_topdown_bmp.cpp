#include "app/application_settings.h"
#include "export/image_save_operations.h"
#include "imaging/async_image_provider.h"
#include "imaging/image_decode_contract.h"
#include "imaging/image_edit_pipeline.h"
#include "imaging/image_probe.h"
#include "imaging/image_resource_policy.h"

#include <QCoreApplication>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QMutexLocker>
#include <QQuickTextureFactory>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>

#include <limits>
#include <memory>
#include <optional>

namespace Contract = Licasa::ImageDecodeContract;

// A BMP whose header has a negative height stores its first row first. Qt reads
// it correctly but reports that height, so every size check refused the file.
class TopDownBmpTest final : public QObject {
    Q_OBJECT

    static QByteArray bmp(const QByteArray& variant, const QSize& size, bool topDown,
                          std::optional<QSize> declared = {})
    {
        const bool core = variant == "core";
        const bool alpha = variant == "alpha";
        const bool rle = variant == "rle8";
        const bool masks = variant == "565" || alpha;
        const int bits = core ? 24 : alpha ? 32 : rle ? 8 : masks ? 16 : variant.toInt();
        const int header = core ? 12 : alpha ? 124 : 40;
        QByteArray file(14 + header, '\0');
        file.replace(0, 2, "BM");
        const auto put16 = [&](int at, quint16 value) { qToLittleEndian(value, file.data() + at); };
        const auto put32 = [&](int at, quint32 value) { qToLittleEndian(value, file.data() + at); };
        const int width = declared ? declared->width() : size.width();
        const int height = declared ? declared->height() : topDown ? -size.height() : size.height();
        put32(14, header);
        if (core) {
            put16(18, quint16(width));
            put16(20, quint16(height));
            put16(22, 1);
            put16(24, bits);
        } else {
            put32(18, quint32(width));
            put32(22, quint32(height));
            put16(26, 1);
            put16(28, bits);
            put32(30, masks ? 3 : rle ? 1 : 0);
        }
        if (bits <= 8) {
            put32(46, 1u << bits);
            for (int index = 0; index < 1 << bits; ++index) {
                const uchar entry[4] = {uchar(index * 7), uchar(255 - index * 3), uchar(index * 13),
                                        0};
                file.append(reinterpret_cast<const char*>(entry), 4);
            }
        }
        if (alpha) {
            const quint32 channels[4] = {0xff0000, 0xff00, 0xff, 0xff000000};
            for (int index = 0; index < 4; ++index) {
                put32(54 + index * 4, channels[index]);
            }
        } else if (masks) {
            for (const quint32 mask : {0xf800u, 0x7e0u, 0x1fu}) {
                file.append(4, '\0');
                qToLittleEndian(mask, file.data() + file.size() - 4);
            }
        }
        put32(10, quint32(file.size()));
        const qsizetype stride = (qsizetype(size.width()) * bits + 31) / 32 * 4;
        for (int stored = 0; stored < size.height(); ++stored) {
            const int y = topDown ? stored : size.height() - 1 - stored;
            QByteArray row(rle ? 0 : stride, '\0');
            for (int x = 0; x < size.width(); ++x) {
                const int value = x / 3 + y * 5;
                switch (bits) {
                case 1:
                    row[x / 8] = char(uchar(row[x / 8]) | ((value & 1) << (7 - x % 8)));
                    break;
                case 4:
                    row[x / 2] = char(uchar(row[x / 2]) | ((value & 15) << (x % 2 ? 0 : 4)));
                    break;
                case 8:
                    if (rle) {
                        row.append(char(1));
                        row.append(char(value & 255));
                    } else {
                        row[x] = char(value & 255);
                    }
                    break;
                case 16:
                    qToLittleEndian(quint16(value * 77), row.data() + x * 2);
                    break;
                case 24:
                    row[x * 3] = char(x / 5);
                    row[x * 3 + 1] = char(y / 4);
                    row[x * 3 + 2] = char(value);
                    break;
                default:
                    qToLittleEndian(quint32(0x80 + y % 100) << 24 | quint32(x & 255) << 16 |
                                        quint32(y & 255) << 8 | quint32(value & 255),
                                    row.data() + x * 4);
                }
            }
            if (rle) {
                row.append(char(0));
                row.append(char(stored == size.height() - 1 ? 1 : 0));
            }
            file.append(row);
        }
        put32(2, quint32(file.size()));
        return file;
    }

    QString write(const QString& name, const QByteArray& bytes) const
    {
        const QString path = files_.filePath(name);
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() ? path
                                                                                    : QString();
    }

    struct Pair {
        QString up;
        QString down;
    };

    Pair pair(const QByteArray& variant, const QSize& size,
              const QString& suffix = QStringLiteral("bmp")) const
    {
        return {write("up." + suffix, bmp(variant, size, false)),
                write("down." + suffix, bmp(variant, size, true))};
    }

    struct Decoded {
        QImage image;
        QString error;
    };

    static QString request(const QString& path, const QString& query)
    {
        return "1/" + QString::fromLatin1(QUrl::toPercentEncoding(path)) + "?cm=0" + query;
    }

    static Decoded decode(Licasa::AsyncImageProvider& provider, const QString& path,
                          const QString& query, const QSize& extent)
    {
        std::unique_ptr<QQuickImageResponse> response(
            provider.requestImageResponse(request(path, query), extent));
        provider.waitForPendingWork();
        std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
        return {texture ? texture->image() : QImage(), response->errorString()};
    }

  private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName(QStringLiteral("LicasaTopDownBmpTests"));
        QVERIFY(settings_.isValid() && files_.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_.path());
        preferences_ = std::make_unique<Licasa::ViewerPreferences>();
        preferences_->setMaximumImageMegapixels(25);
        policy_ = std::make_unique<Licasa::ImageResourcePolicy>(*preferences_);
    }

    // Only Qt's BMP reader reports a negative height for a picture it can read.
    void rasterSize_data()
    {
        constexpr int lowest = std::numeric_limits<int>::min();
        QTest::addColumn<QSize>("reported");
        QTest::addColumn<QByteArray>("format");
        QTest::addColumn<QSize>("expected");
        QTest::newRow("top-down") << QSize(40, -30) << QByteArray("bmp") << QSize(40, 30);
        QTest::newRow("one-row") << QSize(40, -1) << QByteArray("bmp") << QSize(40, 1);
        QTest::newRow("bottom-up") << QSize(40, 30) << QByteArray("bmp") << QSize(40, 30);
        QTest::newRow("other-format") << QSize(40, -30) << QByteArray("tga") << QSize(40, -30);
        QTest::newRow("unknown") << QSize(-1, -1) << QByteArray("bmp") << QSize(-1, -1);
        QTest::newRow("no-width") << QSize(0, -30) << QByteArray("bmp") << QSize(0, -30);
        QTest::newRow("largest") << QSize(1, -std::numeric_limits<int>::max()) << QByteArray("bmp")
                                 << QSize(1, std::numeric_limits<int>::max());
        QTest::newRow("no-opposite") << QSize(1, lowest) << QByteArray("bmp") << QSize(1, lowest);
    }

    void rasterSize()
    {
        QFETCH(QSize, reported);
        QFETCH(QByteArray, format);
        QTEST(Contract::rasterSize(reported, format), "expected");
    }

    void opensLikeABottomUpFile_data()
    {
        QTest::addColumn<QByteArray>("variant");
        QTest::addColumn<QString>("query");
        QTest::addColumn<QSize>("requested");
        QTest::addColumn<QString>("suffix");
        for (const char* variant : {"1", "4", "8", "rle8", "565", "24", "32", "alpha", "core"}) {
            QTest::addRow("%s-full", variant)
                << QByteArray(variant) << "&licasa_stage=full" << QSize() << "bmp";
            QTest::addRow("%s-preview", variant)
                << QByteArray(variant) << "&licasa_stage=preview" << QSize(60, 60) << "bmp";
        }
        QTest::newRow("edited") << QByteArray("24") << "&licasa_stage=full&b=0.3" << QSize()
                                << "bmp";
        QTest::newRow("rotated") << QByteArray("24") << "&licasa_stage=full&r=90" << QSize()
                                 << "bmp";
        QTest::newRow("handed-over")
            << QByteArray("24") << "&licasa_stage=preview&licasa_full_follows=1" << QSize(60, 60)
            << "bmp";
        QTest::newRow("native-size")
            << QByteArray("24") << "&licasa_stage=preview" << QSize(400, 400) << "bmp";
        QTest::newRow("named-png") << QByteArray("24") << "&licasa_stage=full" << QSize() << "png";
        QTest::newRow("no-suffix")
            << QByteArray("24") << "&licasa_stage=full" << QSize() << "picture";
    }

    void opensLikeABottomUpFile()
    {
        QFETCH(QByteArray, variant);
        QFETCH(QString, query);
        QFETCH(QSize, requested);
        QFETCH(QString, suffix);
        const Pair files = pair(variant, QSize(121, 70), suffix);
        Licasa::AsyncImageProvider provider(*policy_);
        const Decoded up = decode(provider, files.up, query, requested);
        const Decoded down = decode(provider, files.down, query, requested);
        QVERIFY2(!up.image.isNull(), qPrintable(up.error));
        QVERIFY2(!down.image.isNull(), qPrintable(down.error));
        QCOMPARE(down.image, up.image);
        // Not only equal: the first stored row is the top one.
        if (variant == "24" && query == "&licasa_stage=full") {
            QCOMPARE(down.image.size(), QSize(121, 70));
            QCOMPARE(down.image.pixelColor(100, 0), QColor(33, 0, 20));
            QCOMPARE(down.image.pixelColor(100, 69), QColor((33 + 345) & 255, 17, 20));
        }
    }

    // A picture over the limit is refused before it is read, as a bottom-up one is.
    void limitsApplyToTheRealHeight_data()
    {
        QTest::addColumn<QString>("query");
        QTest::addColumn<QSize>("requested");
        QTest::newRow("full") << "&licasa_stage=full" << QSize();
        QTest::newRow("preview") << "&licasa_stage=preview" << QSize(600, 600);
        QTest::newRow("handed-over")
            << "&licasa_stage=preview&licasa_full_follows=1" << QSize(600, 600);
    }

    void limitsApplyToTheRealHeight()
    {
        QFETCH(QString, query);
        QFETCH(QSize, requested);
        // Qt fills a short file up with black, so a read would deliver a picture.
        const auto file = [&](const QString& name, int height) {
            return write(name, bmp("24", QSize(6000, 1), height < 0, QSize(6000, height)));
        };
        const QString up = file("large-up.bmp", 6000), down = file("large-down.bmp", -6000);
        const QString inside = file("inside.bmp", -4000);
        Licasa::AsyncImageProvider provider(*policy_);
        QVERIFY(!decode(provider, inside, query, requested).image.isNull());
        const Decoded refused = decode(provider, down, query, requested);
        QVERIFY(refused.image.isNull());
        QVERIFY(refused.error.contains("25 MP"));
        QCOMPARE(refused.error, decode(provider, up, query, requested).error);
        QVERIFY(!provider.hasDecodedFullBase(QUrl::fromLocalFile(down)));
    }

    void unreadableHeadersStayRefused_data()
    {
        QTest::addColumn<QSize>("declared");
        QTest::newRow("lowest-height") << QSize(1, std::numeric_limits<int>::min());
        QTest::newRow("zero-height") << QSize(40, 0);
        QTest::newRow("negative-width") << QSize(-40, -30);
        QTest::newRow("zero-width") << QSize(0, -30);
        QTest::newRow("overflowing") << QSize(60000, -60000);
        QTest::newRow("long-column") << QSize(1, -100000000);
    }

    void unreadableHeadersStayRefused()
    {
        QFETCH(QSize, declared);
        const QString path = write("odd.bmp", bmp("24", QSize(40, 2), true, declared));
        Licasa::AsyncImageProvider provider(*policy_);
        for (const char* query : {"&licasa_stage=full", "&licasa_stage=preview"}) {
            const Decoded refused = decode(provider, path, query, QSize(100, 100));
            QVERIFY(refused.image.isNull());
            QVERIFY(!refused.error.isEmpty());
        }
        Licasa::ImageProbe probe(*policy_);
        QVERIFY(!probe.inspect(QUrl::fromLocalFile(path)).value("withinBudget").toBool());
        provider.prepareNearbyPreviews({QUrl::fromLocalFile(path)}, QSize(100, 100), 384);
        provider.waitForPendingWork();
        QCOMPARE(provider.nearbyPreviewCount(), 0);
        const auto saved = Licasa::ImageSaveOperations::writeEditedImage(
            path, files_.filePath("odd.png"), {}, Licasa::exportOptionsFromMap({{"format", "png"}}),
            25);
        QVERIFY(!saved.errorMessage.isEmpty());
        QVERIFY(!QFile::exists(files_.filePath("odd.png")));
    }

    void probeReportsTheRealSize()
    {
        Licasa::ImageProbe probe(*policy_);
        const Pair files = pair("24", QSize(121, 70));
        QVariantMap up = probe.inspect(QUrl::fromLocalFile(files.up));
        const QVariantMap down = probe.inspect(QUrl::fromLocalFile(files.down));
        QCOMPARE(down.value("size").toSize(), QSize(121, 70));
        QVERIFY(down.value("withinBudget").toBool());
        QCOMPARE(down, up);
        const QString large =
            write("large.bmp", bmp("24", QSize(6000, 1), true, QSize(6000, -6000)));
        const QVariantMap refused = probe.inspect(QUrl::fromLocalFile(large));
        QCOMPARE(refused.value("size").toSize(), QSize(6000, 6000));
        QVERIFY(!refused.value("withinBudget").toBool());
    }

    // One decode serves the preview and the full-detail request which follows it.
    void previewHandsItsRasterOver_data()
    {
        QTest::addColumn<QSize>("requested");
        QTest::newRow("scaled") << QSize(600, 400);
        QTest::newRow("native-size") << QSize(1200, 800);
    }

    void previewHandsItsRasterOver()
    {
        QFETCH(QSize, requested);
        const Pair files = pair("24", QSize(1200, 800));
        for (const QString& path : {files.up, files.down}) {
            Licasa::AsyncImageProvider provider(*policy_);
            const Decoded preview =
                decode(provider, path, "&licasa_stage=preview&licasa_full_follows=1", requested);
            QCOMPARE(preview.image.size(), requested);
            QVERIFY(provider.hasDecodedFullBase(QUrl::fromLocalFile(path)));
            const quint64 hits = provider.decodedBaseCacheHitCount();
            const Decoded full = decode(provider, path, "&licasa_stage=full", QSize());
            QCOMPARE(full.image.size(), QSize(1200, 800));
            QCOMPARE(provider.decodedBaseCacheHitCount() - hits, quint64(1));
        }
    }

    void pairedReadersServeBoth()
    {
        const Pair files = pair("24", QSize(1200, 800));
        for (const QString& path : {files.up, files.down}) {
            Licasa::AsyncImageProvider provider(*policy_);
            std::unique_ptr<QQuickImageResponse> preview(provider.requestImageResponse(
                request(path, "&licasa_stage=preview&licasa_parallel=preview&licasa_pair=p"),
                QSize(600, 400)));
            std::unique_ptr<QQuickImageResponse> full(provider.requestImageResponse(
                request(path, "&licasa_stage=full&licasa_parallel=full&licasa_pair=p"), QSize()));
            provider.waitForPendingWork();
            QVERIFY2(preview->errorString().isEmpty(), qPrintable(preview->errorString()));
            QVERIFY2(full->errorString().isEmpty(), qPrintable(full->errorString()));
        }
    }

    // A small photo is shown after Next without waiting for a running full decode.
    void nextShowsASmallPhotoWhileAnotherIsDecoded()
    {
        const Pair files = pair("24", QSize(600, 400));
        for (const QString& path : {files.up, files.down}) {
            Licasa::AsyncImageProvider provider(*policy_);
            provider.releasePictureResources(true, QUrl::fromLocalFile(path));
            QMutexLocker running(&policy_->processingMutex());
            std::unique_ptr<QQuickImageResponse> response(provider.requestImageResponse(
                request(path, "&licasa_stage=preview"), QSize(300, 200)));
            QSignalSpy finished(response.get(), &QQuickImageResponse::finished);
            const bool shown = finished.wait(3000);
            running.unlock();
            provider.waitForPendingWork();
            QVERIFY2(shown, qPrintable(path));
            QVERIFY(response->errorString().isEmpty());
        }
    }

    void neighbourIsPrepared()
    {
        const Pair files = pair("24", QSize(1200, 800));
        Licasa::AsyncImageProvider provider(*policy_);
        provider.prepareNearbyPreviews(
            {QUrl::fromLocalFile(files.up), QUrl::fromLocalFile(files.down)}, QSize(600, 400), 384);
        provider.waitForPendingWork();
        QVERIFY(provider.hasNearbyPreview(QUrl::fromLocalFile(files.up)));
        QVERIFY(provider.hasNearbyPreview(QUrl::fromLocalFile(files.down)));
    }

    void savesLikeABottomUpFile()
    {
        const Pair files = pair("24", QSize(121, 70));
        const auto save = [&](const QString& path, const QString& name, int megapixels) {
            return Licasa::ImageSaveOperations::writeEditedImage(
                path, files_.filePath(name), {}, Licasa::exportOptionsFromMap({{"format", "png"}}),
                megapixels);
        };
        QCOMPARE(save(files.up, "saved-up.png", 25).errorMessage, QString());
        QCOMPARE(save(files.down, "saved-down.png", 25).errorMessage, QString());
        const QImage down(files_.filePath("saved-down.png"));
        QCOMPARE(down.size(), QSize(121, 70));
        QCOMPARE(down, QImage(files_.filePath("saved-up.png")));
        const QString large =
            write("large.bmp", bmp("24", QSize(6000, 1), true, QSize(6000, -6000)));
        QVERIFY(save(large, "saved-large.png", 25).errorMessage.contains("25 MP"));
        QVERIFY(!QFile::exists(files_.filePath("saved-large.png")));
    }

  private:
    QTemporaryDir settings_;
    QTemporaryDir files_;
    std::unique_ptr<Licasa::ViewerPreferences> preferences_;
    std::unique_ptr<Licasa::ImageResourcePolicy> policy_;
};

QTEST_MAIN(TopDownBmpTest)
#include "tst_topdown_bmp.moc"
