#include "app/application_settings.h"
#include "export/image_save_operations.h"
#include "imaging/async_image_provider.h"
#include "imaging/image_decode_contract.h"
#include "imaging/image_edit_pipeline.h"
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
#include <QtEndian>

#include <array>
#include <memory>

namespace Contract = Licasa::ImageDecodeContract;

// A damaged picture can name colours which its palette does not have. Qt's conversion
// shows black for them, but its painter, which scales by less than half, reads
// whatever lies behind the palette in memory.
class ShortPaletteTest final : public QObject {
    Q_OBJECT

    static constexpr QRgb first = 0xff2040c0, last = 0xffe03010;

    // The left half names colour 0, the right half one far beyond the palette.
    static QByteArray bmp(const QSize& size, int colors, int beyond, int bits = 8)
    {
        QByteArray file(54, '\0');
        file.replace(0, 2, "BM");
        const auto put = [&](int at, quint32 value) { qToLittleEndian(value, file.data() + at); };
        put(14, 40);
        put(18, quint32(size.width()));
        put(22, quint32(size.height()));
        put(26, 1 | (quint32(bits) << 16));
        put(46, quint32(colors));
        for (int index = 0; index < colors; ++index) {
            const QRgb color = index + 1 == colors && index > 0 ? last : first;
            const std::array<char, 4> entry{char(qBlue(color)), char(qGreen(color)),
                                            char(qRed(color)), 0};
            file.append(entry.data(), 4);
        }
        put(10, quint32(file.size()));
        QByteArray row((size.width() * bits + 31) / 32 * 4, '\0');
        for (int x = size.width() / 2; x < size.width(); ++x) {
            if (bits == 8) {
                row[x] = char(beyond);
            } else {
                row[x / 8] = char(uchar(row[x / 8]) | (0x80 >> (x % 8)));
            }
        }
        for (int y = 0; y < size.height(); ++y) {
            file.append(row);
        }
        put(2, quint32(file.size()));
        return file;
    }

    QString write(const QString& name, const QByteArray& bytes) const
    {
        const QString path = files_.filePath(name);
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() ? path
                                                                                    : QString();
    }

    QImage decode(Licasa::AsyncImageProvider& provider, const QString& path, const QString& query,
                  const QSize& extent) const
    {
        std::unique_ptr<QQuickImageResponse> response(provider.requestImageResponse(
            "1/" + QString::fromLatin1(QUrl::toPercentEncoding(path)) + "?cm=0" + query, extent));
        provider.waitForPendingWork();
        std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
        return texture ? texture->image() : QImage();
    }

    static void checkHalves(const QImage& shown, const QColor& right)
    {
        QVERIFY(!shown.isNull());
        const QImage image = shown.convertToFormat(shown.hasAlphaChannel() ? QImage::Format_ARGB32
                                                                           : QImage::Format_RGB32);
        for (const int y : {1, image.height() / 2, image.height() - 2}) {
            QCOMPARE(image.pixelColor(image.width() / 8, y), QColor(first));
            QCOMPARE(image.pixelColor(image.width() * 7 / 8, y), right);
        }
    }

  private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName(QStringLiteral("LicasaShortPaletteTests"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_.path());
        preferences_ = std::make_unique<Licasa::ViewerPreferences>();
        policy_ = std::make_unique<Licasa::ImageResourcePolicy>(*preferences_);
    }

    void completePalette_data()
    {
        QTest::addColumn<int>("format");
        QTest::addColumn<QList<QRgb>>("colors");
        QTest::addColumn<qsizetype>("count");
        QTest::newRow("short") << int(QImage::Format_Indexed8) << QList<QRgb>{first, last}
                               << qsizetype(256);
        QTest::newRow("translucent")
            << int(QImage::Format_Indexed8) << QList<QRgb>{first, 0x40102030} << qsizetype(256);
        QTest::newRow("whole") << int(QImage::Format_Indexed8) << QList<QRgb>(256, last)
                               << qsizetype(256);
        QTest::newRow("empty") << int(QImage::Format_Indexed8) << QList<QRgb>() << qsizetype(256);
        QTest::newRow("mono") << int(QImage::Format_Mono) << QList<QRgb>{first} << qsizetype(2);
        QTest::newRow("mono-lsb") << int(QImage::Format_MonoLSB) << QList<QRgb>{first}
                                  << qsizetype(2);
        QTest::newRow("no-palette") << int(QImage::Format_RGB32) << QList<QRgb>() << qsizetype(0);
    }

    // Every index gets a colour, and the one Qt's own conversion shows for it.
    void completePalette()
    {
        QFETCH(int, format);
        QFETCH(QList<QRgb>, colors);
        QFETCH(qsizetype, count);
        QImage image(256, 4, QImage::Format(format));
        for (int x = 0; x < image.bytesPerLine(); ++x) {
            for (int y = 0; y < image.height(); ++y) {
                image.scanLine(y)[x] = uchar(x * 7 + y);
            }
        }
        if (count > 0) {
            image.setColorTable(colors);
        }
        image.setText("Title", "kept");
        const QImage before = image;
        const QImage::Format shown =
            image.hasAlphaChannel() ? QImage::Format_ARGB32 : QImage::Format_RGB32;
        const QImage expected = image.convertToFormat(shown);
        Contract::completePalette(image);
        QCOMPARE(image.colorTable().size(), count);
        QCOMPARE(image.format(), before.format());
        QCOMPARE(image.convertToFormat(shown), expected);
        QCOMPARE(image.hasAlphaChannel(), before.hasAlphaChannel());
        QCOMPARE(image.text("Title"), QString("kept"));
        if (colors.size() == count) {
            QCOMPARE(image.constBits(), before.constBits());
        }
    }

    void everyRouteShowsBlack_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("query");
        QTest::addColumn<QSize>("requested");
        const QSize preview(400, 267), half(150, 100);
        for (const char* name : {"short.bmp", "topdown.bmp", "mono.bmp"}) {
            const auto row = [&](const char* tag, const QString& query, const QSize& size) {
                QTest::addRow("%s-%s", name, tag) << QString::fromLatin1(name) << query << size;
            };
            row("full", "&licasa_stage=full", QSize());
            row("preview", "&licasa_stage=preview", preview);
            row("handed-over", "&licasa_stage=preview&licasa_full_follows=1", preview);
            row("opened", "&licasa_stage=preview&licasa_full_follows=1&licasa_handoff=1", preview);
            row("paired", "&licasa_stage=preview&licasa_parallel=preview&licasa_pair=p", preview);
            row("small", "&licasa_stage=preview", half);
            row("turned", "&licasa_stage=full&r=1", QSize());
        }
    }

    void everyRouteShowsBlack()
    {
        QFETCH(QString, name);
        QFETCH(QString, query);
        QFETCH(QSize, requested);
        const QSize size(600, 400);
        QByteArray bytes = name == "mono.bmp" ? bmp(size, 1, 1, 1) : bmp(size, 2, 200);
        if (name == "topdown.bmp") {
            qToLittleEndian<qint32>(-size.height(), bytes.data() + 22);
        }
        const QString path = write(name, bytes);
        Licasa::AsyncImageProvider provider(*policy_);
        QImage image = decode(provider, path, query, requested);
        if (query.contains("r=1")) {
            QVERIFY(image.height() > image.width());
            image = image.transformed(QTransform().rotate(-90));
        }
        checkHalves(image, name == "mono.bmp" ? Qt::white : Qt::black);
    }

    void handedOverPictureIsWhole()
    {
        const QString path = write("handed.bmp", bmp(QSize(600, 400), 2, 200));
        Licasa::AsyncImageProvider provider(*policy_);
        checkHalves(
            decode(provider, path, "&licasa_stage=preview&licasa_full_follows=1", QSize(400, 267)),
            Qt::black);
        // The full stage takes the raster which the preview left behind.
        const QImage whole = decode(provider, path, "&licasa_stage=full", QSize());
        checkHalves(whole, Qt::black);
    }

    void savesWhole()
    {
        const QString path = write("whole.bmp", bmp(QSize(600, 400), 2, 200));
        const QString out = files_.filePath("whole.png");
        const auto saved = Licasa::ImageSaveOperations::writeEditedImage(
            path, out, {}, Licasa::exportOptionsFromMap({{"format", "png"}}), 25);
        QVERIFY2(saved.errorMessage.isEmpty(), qPrintable(saved.errorMessage));
        const QImage image(out);
        QCOMPARE(image.size(), QSize(600, 400));
        checkHalves(image, Qt::black);
    }

    void nextAndNeighbours()
    {
        const QString path = write("next.bmp", bmp(QSize(600, 400), 2, 200));
        const QUrl url = QUrl::fromLocalFile(path);
        const QSize preview(400, 267);
        Licasa::AsyncImageProvider provider(*policy_);
        provider.releasePictureResources(true, url);
        checkHalves(decode(provider, path, "&licasa_stage=preview", preview), Qt::black);
        Licasa::AsyncImageProvider prepared(*policy_);
        prepared.prepareNearbyPreviews({url}, preview, 1024);
        prepared.waitForPendingWork();
        QVERIFY(prepared.hasNearbyPreview(url));
        prepared.releasePictureResources(true, url);
        checkHalves(decode(prepared, path, "&licasa_stage=preview", preview), Qt::black);
    }

    void savesScaled()
    {
        const QString path = write("save.bmp", bmp(QSize(600, 400), 2, 200));
        const QString out = files_.filePath("saved.png");
        const auto saved = Licasa::ImageSaveOperations::writeEditedImage(
            path, out, {}, Licasa::exportOptionsFromMap({{"format", "png"}, {"scale", 0.75}}), 25);
        QVERIFY2(saved.errorMessage.isEmpty(), qPrintable(saved.errorMessage));
        const QImage image(out);
        QCOMPARE(image.size(), QSize(450, 300));
        checkHalves(image, Qt::black);
    }

    // Reading it ourselves must not change what a sound picture looks like, or
    // which readers scale natively.
    void soundPicturesAreReadAsBefore_data()
    {
        QTest::addColumn<QByteArray>("format");
        QTest::addColumn<int>("pixels");
        QTest::newRow("palette-bmp") << QByteArray("bmp") << int(QImage::Format_Indexed8);
        QTest::newRow("palette-png") << QByteArray("png") << int(QImage::Format_Indexed8);
        QTest::newRow("mono-png") << QByteArray("png") << int(QImage::Format_Mono);
        QTest::newRow("rgb-bmp") << QByteArray("bmp") << int(QImage::Format_RGB32);
        QTest::newRow("grey-png") << QByteArray("png") << int(QImage::Format_Grayscale8);
        QTest::newRow("alpha-png") << QByteArray("png") << int(QImage::Format_ARGB32);
        QTest::newRow("jpeg") << QByteArray("jpeg") << int(QImage::Format_RGB32);
    }

    void soundPicturesAreReadAsBefore()
    {
        QFETCH(QByteArray, format);
        QFETCH(int, pixels);
        QImage image(317, 211, QImage::Format_ARGB32);
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                image.setPixel(x, y, qRgba(x * 3 & 255, y * 5 & 255, (x + y) & 255, 255 - y));
            }
        }
        QByteArray data;
        QBuffer out(&data);
        QVERIFY(out.open(QIODevice::WriteOnly));
        QVERIFY(image.convertToFormat(QImage::Format(pixels)).save(&out, format.constData()));
        for (const QSize& scaled : {QSize(), QSize(101, 67), QSize(317, 211)}) {
            QBuffer one(&data), two(&data);
            QVERIFY(one.open(QIODevice::ReadOnly) && two.open(QIODevice::ReadOnly));
            QImageReader ordinary(&one), ours(&two);
            for (QImageReader* reader : {&ordinary, &ours}) {
                reader->setAutoTransform(true);
                reader->setScaledSize(scaled);
            }
            QImage expected = ordinary.read();
            if (Contract::hasPalette(QImage::Format(pixels)) && scaled.isValid() &&
                scaled != image.size()) {
                // Qt 6.4 reduces the colours here, see below.
                QVERIFY(one.reset());
                ordinary.setDevice(&one);
                ordinary.setScaledSize(QSize());
                expected = ordinary.read();
                expected.convertTo(expected.hasAlphaChannel() ? QImage::Format_ARGB32_Premultiplied
                                                              : QImage::Format_RGB32);
                expected = expected.scaled(scaled, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            }
            const QImage actual = Contract::readRaster(ours);
            QVERIFY(!expected.isNull());
            QCOMPARE(actual.format(), expected.format());
            QCOMPARE(actual.colorSpace(), expected.colorSpace());
            QCOMPARE(actual, expected);
        }
    }

    void everyReadHasAWholePalette_data()
    {
        QTest::addColumn<int>("bits");
        QTest::addColumn<int>("colors");
        QTest::addColumn<QSize>("scaled");
        for (const QSize& size : {QSize(), QSize(600, 400), QSize(400, 267), QSize(150, 100)}) {
            QTest::addRow("bytes-%d", size.width()) << 8 << 2 << size;
            QTest::addRow("most-%d", size.width()) << 8 << 40 << size;
            QTest::addRow("bits-%d", size.width()) << 1 << 1 << size;
        }
    }

    // The scaled picture is the whole one, completed and then scaled.
    void everyReadHasAWholePalette()
    {
        QFETCH(int, bits);
        QFETCH(int, colors);
        QFETCH(QSize, scaled);
        QByteArray data = bmp(QSize(600, 400), colors, bits == 8 ? 250 : 1, bits);
        QBuffer buffer(&data);
        QVERIFY(buffer.open(QIODevice::ReadOnly));
        QImage whole;
        QVERIFY(whole.loadFromData(data, "bmp"));
        Contract::completePalette(whole);
        QCOMPARE(whole.colorTable().size(), bits == 8 ? 256 : 2);
        QImageReader reader(&buffer);
        reader.setScaledSize(scaled);
        const QImage image = Contract::readRaster(reader);
        // Only a different size is scaled; the native size stays a palette raster.
        const bool resized = scaled.isValid() && scaled != whole.size();
        QCOMPARE(reader.scaledSize(), scaled);
        if (!resized) {
            QCOMPARE(image.colorTable(), whole.colorTable());
        }
        QCOMPARE(image, resized
                            ? whole.convertToFormat(QImage::Format_RGB32)
                                  .scaled(scaled, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                            : whole);
    }

    void shrunkPalettePicturesKeepTheirColours_data()
    {
        QTest::addColumn<QByteArray>("format");
        QTest::addColumn<bool>("bits");
        QTest::addColumn<QString>("query");
        QTest::addColumn<QSize>("size");
        for (const char* format : {"bmp", "png", "tiff", "xpm", "pbm", "xbm"}) {
            for (const bool bits : {false, true}) {
                if (!bits && QByteArray(format).endsWith("bm")) {
                    continue;
                }
                const auto row = [&](const char* tag, const QString& query, const QSize& size) {
                    QTest::addRow("%s-%s-%s", format, bits ? "bits" : "bytes", tag)
                        << QByteArray(format) << bits << query << size;
                };
                row("preview", "&licasa_stage=preview", QSize(300, 200));
                row("near", "&licasa_stage=preview", QSize(1200, 800));
                row("handed-over", "&licasa_stage=preview&licasa_full_follows=1", QSize(300, 200));
                row("opened", "&licasa_stage=preview&licasa_full_follows=1&licasa_handoff=1",
                    QSize(300, 200));
                row("paired", "&licasa_stage=preview&licasa_parallel=preview&licasa_pair=p",
                    QSize(300, 200));
                if (!QByteArray(format).endsWith("m")) {
                    row("next", "next", QSize(300, 200));
                }
                row("save", "save", QSize(300, 200));
                row("icon", "icon", QSize(256, 256));
            }
        }
    }

    // Qt 6.4 turns a shrunk palette picture back into 216 fixed colours, and a
    // shrunk one-bit scan into black and white.
    void shrunkPalettePicturesKeepTheirColours()
    {
        QFETCH(QByteArray, format);
        QFETCH(bool, bits);
        QFETCH(QString, query);
        QFETCH(QSize, size);
        QImage image(1500, 1000, QImage::Format_Indexed8);
        QList<QRgb> colors;
        for (int index = 0; index < 256; ++index) {
            colors.append(qRgb(index, 255 - index, (index * 3) & 255));
        }
        image.setColorTable(colors);
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                image.scanLine(y)[x] = uchar(x / 8 + y / 16);
            }
        }
        if (bits) {
            image = image.convertToFormat(QImage::Format_Mono);
            image.setColorTable({0xff102080, 0xfff0e0a0});
        }
        const QString path = files_.filePath("shrink." + QString::fromLatin1(format));
        QVERIFY(image.save(path, format.constData()));
        const QImage whole = QImage(path).convertToFormat(QImage::Format_RGB32);
        QVERIFY(Contract::hasPalette(QImage(path).format()));
        QImage shown;
        if (query == "save") {
            const QString out = files_.filePath("shrunk.png");
            const auto saved = Licasa::ImageSaveOperations::writeEditedImage(
                path, out, {}, Licasa::exportOptionsFromMap({{"format", "png"}, {"scale", 0.2}}),
                25);
            QVERIFY2(saved.errorMessage.isEmpty(), qPrintable(saved.errorMessage));
            shown = QImage(out);
        } else if (query == "icon") {
            const QString out = files_.filePath("shrunk.ico");
            const auto saved = Licasa::ImageSaveOperations::writeEditedImage(
                path, out, {},
                Licasa::exportOptionsFromMap(
                    {{"format", "ico"}, {"iconSize", 256}, {"iconCrop", true}}),
                25);
            QVERIFY2(saved.errorMessage.isEmpty(), qPrintable(saved.errorMessage));
            shown = QImage(out);
        } else if (query == "next") {
            Licasa::AsyncImageProvider provider(*policy_);
            provider.prepareNearbyPreviews({QUrl::fromLocalFile(path)}, size, 1024);
            provider.waitForPendingWork();
            QVERIFY(provider.hasNearbyPreview(QUrl::fromLocalFile(path)));
            provider.releasePictureResources(true, QUrl::fromLocalFile(path));
            shown = decode(provider, path, "&licasa_stage=preview", size);
        } else {
            Licasa::AsyncImageProvider provider(*policy_);
            shown = decode(provider, path, query, size);
        }
        QVERIFY(!shown.isNull());
        QImage expected = whole.scaled(query == "icon" ? QSize(384, 256) : size,
                                       Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        if (query == "icon") {
            expected = expected.copy(64, 0, 256, 256);
        }
        shown = shown.convertToFormat(QImage::Format_RGB32);
        QCOMPARE(shown.size(), expected.size());
        qint64 difference = 0;
        for (int y = 0; y < shown.height(); ++y) {
            for (int x = 0; x < shown.width(); ++x) {
                const QRgb one = shown.pixel(x, y), two = expected.pixel(x, y);
                difference += qAbs(qRed(one) - qRed(two)) + qAbs(qGreen(one) - qGreen(two)) +
                              qAbs(qBlue(one) - qBlue(two));
            }
        }
        const double mean = double(difference) / (3.0 * shown.width() * shown.height());
        QVERIFY2(mean < 1, qPrintable(QString("mean difference %1").arg(mean)));
    }

    // Soften shrinks and enlarges the whole picture, in the editor, the viewer and a saved file.
    void softenedPalettePicturesKeepTheirColours_data()
    {
        QTest::addColumn<bool>("bits");
        QTest::addColumn<QString>("route");
        for (const bool bits : {false, true}) {
            for (const QString route : {"edit", "viewer", "save"}) {
                QTest::addRow("%s-%s", bits ? "bits" : "bytes", qPrintable(route)) << bits << route;
            }
        }
    }

    void softenedPalettePicturesKeepTheirColours()
    {
        QFETCH(bool, bits);
        QFETCH(QString, route);
        QImage image(600, 400, QImage::Format_Indexed8);
        QList<QRgb> colors;
        for (int index = 0; index < 256; ++index) {
            colors.append(qRgb(index, 255 - index, (index * 3) & 255));
        }
        image.setColorTable(colors);
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                image.scanLine(y)[x] = uchar(x / 4 + y / 8);
            }
        }
        if (bits) {
            image = image.convertToFormat(QImage::Format_Mono);
            image.setColorTable({0xff102080, 0xfff0e0a0});
        }
        const QString path = files_.filePath(QStringLiteral("soften-%1.png").arg(bits));
        QVERIFY(image.save(path, "png"));
        QVERIFY(Contract::hasPalette(QImage(path).format()));
        Licasa::ImageEditParameters soften;
        soften.soften = 0.3;
        QImage expected = QImage(path).convertToFormat(QImage::Format_RGB32);
        QVERIFY(Licasa::applyImageEdits(expected, soften));
        QImage shown;
        if (route == "edit") {
            shown = QImage(path);
            QVERIFY(Licasa::applyImageEdits(shown, soften));
        } else if (route == "viewer") {
            Licasa::AsyncImageProvider provider(*policy_);
            shown = decode(provider, path, "&licasa_stage=full&blur=0.3", QSize());
        } else {
            const QString out = files_.filePath("softened.png");
            const auto saved = Licasa::ImageSaveOperations::writeEditedImage(
                path, out, soften, Licasa::exportOptionsFromMap({{"format", "png"}}), 25);
            QVERIFY2(saved.errorMessage.isEmpty(), qPrintable(saved.errorMessage));
            shown = QImage(out);
        }
        QVERIFY(!shown.isNull());
        // The same steps as for the picture in 32 bits: the same pixels.
        QCOMPARE(shown.convertToFormat(QImage::Format_RGB32),
                 expected.convertToFormat(QImage::Format_RGB32));
    }

    void turnedPicturesAreScaledBeforeTheyTurn_data()
    {
        QTest::addColumn<int>("turn");
        QTest::addColumn<bool>("automatic");
        QTest::addColumn<bool>("bits");
        for (int turn = 0; turn < 8; ++turn) {
            for (const bool automatic : {false, true}) {
                for (const bool bits : {false, true}) {
                    QTest::addRow("%d-%s-%s", turn, automatic ? "turned" : "stored",
                                  bits ? "bits" : "bytes")
                        << turn << automatic << bits;
                }
            }
        }
    }

    void turnedPicturesAreScaledBeforeTheyTurn()
    {
        QFETCH(int, turn);
        QFETCH(bool, automatic);
        QFETCH(bool, bits);
        QImage image(900, 600, QImage::Format_Grayscale8);
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                image.scanLine(y)[x] = uchar(std::min(255, x / 4 + (y < 300 ? 0 : 30)));
            }
        }
        QByteArray data;
        QBuffer out(&data);
        QVERIFY(out.open(QIODevice::WriteOnly));
        QImageWriter writer(&out, "tiff");
        writer.setTransformation(QImageIOHandler::Transformations(turn));
        image = image.convertToFormat(bits ? QImage::Format_Mono : QImage::Format_Indexed8);
        if (!bits) {
            image.setColor(0, 0xff203040);
        }
        QVERIFY(writer.write(image));
        QBuffer one(&data), two(&data);
        QVERIFY(one.open(QIODevice::ReadOnly) && two.open(QIODevice::ReadOnly));
        QImageReader ordinary(&one), ours(&two);
        ordinary.setAutoTransform(automatic);
        ours.setAutoTransform(automatic);
        QCOMPARE(int(ours.transformation()), turn);
        ours.setScaledSize(QSize(300, 200));
        const QImage actual = Contract::readRaster(ours);
        const QImage whole = ordinary.read();
        QVERIFY(Contract::hasPalette(whole.format()));
        const QImage expected =
            whole.convertToFormat(QImage::Format_RGB32)
                .scaled(whole.size() / 3, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        QCOMPARE(actual.size(), automatic && turn >= 4 ? QSize(200, 300) : QSize(300, 200));
        QCOMPARE(actual, expected);
    }

    void failedReadStaysFailed()
    {
        QByteArray data = bmp(QSize(60, 40), 2, 200).left(30);
        QBuffer buffer(&data);
        QVERIFY(buffer.open(QIODevice::ReadOnly));
        QImageReader reader(&buffer);
        reader.setScaledSize(QSize(10, 10));
        QVERIFY(Contract::readRaster(reader).isNull());
    }

  private:
    QTemporaryDir settings_;
    QTemporaryDir files_;
    std::unique_ptr<Licasa::ViewerPreferences> preferences_;
    std::unique_ptr<Licasa::ImageResourcePolicy> policy_;
};

QTEST_MAIN(ShortPaletteTest)
#include "tst_short_palette.moc"
