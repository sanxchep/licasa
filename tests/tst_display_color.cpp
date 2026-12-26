#include "app/application_settings.h"
#include "imaging/async_image_provider.h"
#include "imaging/display_color.h"
#include "imaging/image_decode_contract.h"
#include "imaging/image_resource_policy.h"

#include <QBuffer>
#include <QColorSpace>
#include <QCoreApplication>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QQuickTextureFactory>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

class DisplayColorTest final : public QObject {
    Q_OBJECT

    static QColorSpace space(const QByteArray& name)
    {
        if (name == "p3") {
            return QColorSpace::DisplayP3;
        }
        if (name == "adobe") {
            return QColorSpace::AdobeRgb;
        }
        if (name == "prophoto") {
            return QColorSpace::ProPhotoRgb;
        }
        if (name == "linear") {
            return QColorSpace::SRgbLinear;
        }
        if (name == "profile") {
            return QColorSpace::fromIccProfile(QColorSpace(QColorSpace::DisplayP3).iccProfile());
        }
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        // Grey colours cannot become sRGB where the pixels are.
        if (name == "grey") {
            return QColorSpace(QPointF(0.3127, 0.3290), QColorSpace::TransferFunction::Gamma, 2.2f);
        }
#endif
        return name == "srgb" ? QColorSpace(QColorSpace::SRgb) : QColorSpace();
    }

    static QImage picture(QImage::Format format, const QByteArray& colors,
                          const QSize& size = QSize(257, 130))
    {
        QImage source(size, QImage::Format_RGBA64);
        for (int y = 0; y < size.height(); ++y) {
            for (int x = 0; x < size.width(); ++x) {
                source.setPixelColor(x, y,
                                     QColor::fromRgba64(quint16(x * 251), quint16(y * 487),
                                                        quint16((x + y) * 163),
                                                        quint16(65535 - (x * y) % 40000)));
            }
        }
        QImage image = source.convertToFormat(format);
        image.setColorSpace(space(colors));
        return image;
    }

    // A JPEG as a phone stores a turned photo: with an EXIF orientation.
    static QByteArray jpeg(const QImage& image, int orientation)
    {
        QByteArray bytes;
        QBuffer buffer(&bytes);
        if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "jpeg", 100)) {
            return {};
        }
        QByteArray exif = QByteArray::fromHex("ffe10022457869660000"
                                              "4d4d002a000000080001"
                                              "011200030000000100000000"
                                              "00000000");
        exif[29] = char(orientation);
        return bytes.insert(2, exif);
    }

    static QImage turnedByReader(QByteArray bytes, bool ours)
    {
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer, "jpeg");
        reader.setAutoTransform(true);
        return ours ? Licasa::ImageDecodeContract::readRaster(reader) : reader.read();
    }

  private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName(QStringLiteral("LicasaDisplayColorTests"));
    }

    // The result is Qt's ordinary conversion, whatever the format.
    void equalsTheOrdinaryConversion_data()
    {
        QTest::addColumn<int>("format");
        QTest::addColumn<QByteArray>("colors");
        for (int format = QImage::Format_Mono; format < QImage::NImageFormats; ++format) {
            for (const char* colors :
                 {"p3", "adobe", "prophoto", "linear", "profile", "srgb", "grey", "none"}) {
                QTest::addRow("%d-%s", format, colors) << format << QByteArray(colors);
            }
        }
    }

    void equalsTheOrdinaryConversion()
    {
        QFETCH(int, format);
        QFETCH(QByteArray, colors);
        const QImage original = picture(QImage::Format(format), colors);
        if (original.isNull()) {
            QSKIP("This Qt build cannot make the format.");
        }
        const QColorSpace display(QColorSpace::SRgb);
        QImage expected = original.copy();
        if (!expected.colorSpace().isValid()) {
            expected.setColorSpace(display);
        } else if (const QImage converted = original.convertedToColorSpace(display);
                   !converted.isNull()) {
            expected = converted;
        }
        for (const bool shared : {false, true}) {
            QImage image = original.copy();
            const QImage other = shared ? image : QImage();
            Licasa::convertToDisplayColorSpace(image);
            QCOMPARE(image.format(), expected.format());
            QCOMPARE(image.colorSpace(), expected.colorSpace());
            QCOMPARE(image, expected);
            if (shared) {
                QCOMPARE(other, original);
                QCOMPARE(other.colorSpace(), original.colorSpace());
            }
        }
    }

    // A raster which nothing else holds is converted where it is.
    void needsNoSecondRaster_data()
    {
        QTest::addColumn<int>("format");
        QTest::newRow("rgb32") << int(QImage::Format_RGB32);
        QTest::newRow("argb32") << int(QImage::Format_ARGB32);
        QTest::newRow("premultiplied") << int(QImage::Format_ARGB32_Premultiplied);
        QTest::newRow("rgbx64") << int(QImage::Format_RGBX64);
        QTest::newRow("rgba64") << int(QImage::Format_RGBA64);
        QTest::newRow("rgba8888") << int(QImage::Format_RGBA8888);
    }

    void needsNoSecondRaster()
    {
        QFETCH(int, format);
        QImage image = picture(QImage::Format(format), "p3", QSize(2000, 1500));
        QVERIFY(image.isDetached());
        const uchar* const raster = image.constBits();
        Licasa::convertToDisplayColorSpace(image);
        QCOMPARE(image.constBits(), raster);
        QCOMPARE(image.colorSpace(), QColorSpace(QColorSpace::SRgb));
    }

    // The kept raster stays in the photo's own colours: edits and unmanaged
    // rendering start from it.
    void keptRasterIsNotConverted_data()
    {
        QTest::addColumn<int>("format");
        QTest::newRow("8-bit") << int(QImage::Format_RGB32);
        QTest::newRow("16-bit") << int(QImage::Format_RGBX64);
    }

    void keptRasterIsNotConverted()
    {
        QFETCH(int, format);
        QTemporaryDir settings, images;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Licasa::ViewerPreferences preferences;
        preferences.setMaximumImageMegapixels(40);
        Licasa::ImageResourcePolicy policy(preferences);
        const QString path = images.filePath("photo.png");
        QVERIFY(picture(QImage::Format(format), "p3", QSize(1200, 800)).save(path));
        const auto decode = [&](Licasa::AsyncImageProvider& provider, const QString& query,
                                const QSize& size) {
            std::unique_ptr<QQuickImageResponse> response(provider.requestImageResponse(
                "1/" + QString::fromLatin1(QUrl::toPercentEncoding(path)) + query, size));
            provider.waitForPendingWork();
            std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
            return texture ? texture->image() : QImage();
        };
        Licasa::AsyncImageProvider provider(policy), managed(policy), unmanaged(policy);
        const QString full = "&licasa_stage=full";
        const QImage expectedManaged = decode(managed, "?cm=1" + full, QSize());
        const QImage expectedUnmanaged = decode(unmanaged, "?cm=0" + full, QSize());
        QVERIFY(!expectedManaged.isNull() && !expectedUnmanaged.isNull());
        QVERIFY(expectedManaged != expectedUnmanaged);
        QVERIFY(
            !decode(provider, "?cm=1&licasa_stage=preview&licasa_full_follows=1", QSize(600, 400))
                 .isNull());
        for (int round = 0; round < 2; ++round) {
            QCOMPARE(decode(provider, "?cm=1" + full, QSize()), expectedManaged);
            QCOMPARE(decode(provider, "?cm=0" + full, QSize()), expectedUnmanaged);
        }
        QVERIFY(provider.decodedBaseCacheHitCount() >= 3);
    }

    // Turning a photo must not lose its colours, and Qt 6.4's reader does.
    void turnedPhotoKeepsItsColors_data()
    {
        QTest::addColumn<int>("orientation");
        for (int orientation = 1; orientation <= 8; ++orientation) {
            QTest::addRow("exif-%d", orientation) << orientation;
        }
    }

    void turnedPhotoKeepsItsColors()
    {
        QFETCH(int, orientation);
        // Four colours in whole JPEG blocks show where each corner went.
        const QRgb corners[] = {qRgb(200, 100, 50), qRgb(60, 180, 90), qRgb(70, 90, 190),
                                qRgb(120, 120, 120)};
        QImage stored(96, 64, QImage::Format_RGB32);
        for (int y = 0; y < stored.height(); ++y) {
            for (int x = 0; x < stored.width(); ++x) {
                stored.setPixel(x, y, corners[(x >= 48) + 2 * (y >= 32)]);
            }
        }
        // Qt's own turn of the untagged picture says where the pixels belong.
        QImage expected = turnedByReader(jpeg(stored, orientation), false);
        QCOMPARE(expected.size(), orientation > 4 ? QSize(64, 96) : QSize(96, 64));
        stored.setColorSpace(QColorSpace::DisplayP3);
        const QByteArray bytes = jpeg(stored, orientation);
        QImage read = turnedByReader(bytes, true);
        QCOMPARE(read.colorSpace(), QColorSpace(QColorSpace::DisplayP3));
        read.setColorSpace(QColorSpace());
        expected.setColorSpace(QColorSpace());
        QCOMPARE(read, expected);

        // The viewer converts it from its own colours to the display's.
        QTemporaryDir settings, images;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Licasa::ViewerPreferences preferences;
        Licasa::ImageResourcePolicy policy(preferences);
        const QString path = images.filePath("photo.jpg");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size());
        file.close();
        expected.setColorSpace(QColorSpace::DisplayP3);
        Licasa::convertToDisplayColorSpace(expected);
        Licasa::AsyncImageProvider provider(policy);
        std::unique_ptr<QQuickImageResponse> response(provider.requestImageResponse(
            "1/" + QString::fromLatin1(QUrl::toPercentEncoding(path)) + "?cm=1&licasa_stage=full",
            {}));
        provider.waitForPendingWork();
        std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
        QVERIFY(texture);
        QCOMPARE(texture->image().convertToFormat(QImage::Format_RGB32),
                 expected.convertToFormat(QImage::Format_RGB32));
    }

    // A 16-bit neighbour does not fit its slot. One in display colours needs only
    // display precision; a wide one would lose it before its conversion.
    void sixteenBitNeighbours_data()
    {
        QTest::addColumn<int>("format");
        QTest::addColumn<QByteArray>("colors");
        QTest::addColumn<QSize>("size");
        QTest::addColumn<int>("bytes");
        const QSize hd(1920, 1080), small(400, 300);
        const int opaque = QImage::Format_RGBX64, alpha = QImage::Format_RGBA64;
        QTest::newRow("untagged") << opaque << QByteArray("none") << hd << 4;
        QTest::newRow("srgb") << opaque << QByteArray("srgb") << hd << 4;
        QTest::newRow("alpha") << alpha << QByteArray("none") << hd << 4;
        QTest::newRow("p3") << opaque << QByteArray("p3") << hd << 0;
        // These fit as they are.
        QTest::newRow("small") << opaque << QByteArray("none") << small << 8;
        QTest::newRow("small-p3") << opaque << QByteArray("p3") << small << 8;
        QTest::newRow("small-alpha") << alpha << QByteArray("none") << small << 8;
    }

    void sixteenBitNeighbours()
    {
        QFETCH(int, format);
        QFETCH(QByteArray, colors);
        QFETCH(QSize, size);
        QFETCH(int, bytes);
        QTemporaryDir settings, images;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Licasa::ViewerPreferences preferences;
        Licasa::ImageResourcePolicy policy(preferences);
        const QString path = images.filePath("next.png");
        QVERIFY(picture(QImage::Format(format), colors, size).save(path));
        const QUrl url = QUrl::fromLocalFile(path);
        const QSize target(1920, 1080);
        const auto decode = [&](Licasa::AsyncImageProvider& provider) {
            provider.releasePictureResources(true, url);
            std::unique_ptr<QQuickImageResponse> response(provider.requestImageResponse(
                "1/" + QString::fromLatin1(QUrl::toPercentEncoding(path)) +
                    "?cm=1&licasa_stage=preview",
                target));
            provider.waitForPendingWork();
            std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
            return texture ? texture->image() : QImage();
        };
        Licasa::AsyncImageProvider provider(policy), direct(policy);
        provider.prepareNearbyPreviews({url}, target, 1024);
        provider.waitForPendingWork();
        QCOMPARE(provider.hasNearbyPreview(url), bytes > 0);
        QCOMPARE(provider.nearbyPreviewBytes(), qsizetype(size.width()) * size.height() * bytes);
        if (bytes == 0) {
            return;
        }
        const QImage expected = decode(direct);
        QVERIFY(!expected.isNull());
        const quint64 hits = provider.nearbyPreviewHitCount();
        const QImage shown = decode(provider);
        QCOMPARE(provider.nearbyPreviewHitCount() - hits, quint64(1));
        QCOMPARE(shown.size(), expected.size());
        // What reaches the screen, and only that, must be the same.
        QCOMPARE(shown.convertToFormat(QImage::Format_ARGB32_Premultiplied),
                 expected.convertToFormat(QImage::Format_ARGB32_Premultiplied));
        if (bytes == 4) {
            QCOMPARE(shown.depth(), 32);
            QCOMPARE(shown.hasAlphaChannel(), format == QImage::Format_RGBA64);
        }
    }
};

QTEST_MAIN(DisplayColorTest)
#include "tst_display_color.moc"
