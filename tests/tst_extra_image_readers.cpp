#include "../src/imaging/image_decode_contract.h"
#include "../src/imaging/parallel_smooth_scale.h"
#include "../src/imaging/planar_rgb_pack.h"
#include <algorithm>
#include <atomic>
#include <limits>

#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QTemporaryFile>
#include <QTest>
#include <QtEndian>

#ifdef LICASA_TEST_JP2
#include <QColorSpace>
#include <QDebug>
#include <QTemporaryDir>
#include <memory>
#include <openjpeg.h>
#include <utility>
#include <vector>
#endif

namespace {
QString fixture(const char* name)
{
    return QStringLiteral(LICASA_SOURCE_DIR "/tests/test-assets/modern/format-readers/") +
           QString::fromLatin1(name);
}

QByteArray fixtureBytes(const char* name)
{
    QFile file(fixture(name));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QString readerCause(const QImageReader& reader)
{
    return reader.device()->property(Licasa::ImageDecodeContract::errorProperty).toString();
}

#ifdef LICASA_TEST_JP2
struct Jp2Shape {
    QSize size;
    int components = 3;
    int precision = 8;
    bool sign = false;
    QPoint origin;
    QSize tile;
    QPoint tileOrigin;
    bool alpha = false;
    bool icc = false;
    bool swap = false; // a channel definition box that exchanges red and blue
    bool sycc = false; // three or four components declared as sYCC (colour box 18)
    bool cmyk = false; // four components declared as CMYK (colour box 12)
};

int jp2Sample(int x, int y, int component, int precision)
{
    return ((x * 7 + y * 13 + component * 61) ^ (x * y)) & ((1 << precision) - 1);
}

// Lossless, so a reader must give back exactly these samples.
bool writeJp2(const QString& path, const Jp2Shape& shape)
{
    std::vector<opj_image_cmptparm_t> components(size_t(shape.components));
    for (auto& component : components) {
        component = {};
        component.dx = component.dy = 1;
        component.w = OPJ_UINT32(shape.size.width());
        component.h = OPJ_UINT32(shape.size.height());
        component.x0 = OPJ_UINT32(shape.origin.x());
        component.y0 = OPJ_UINT32(shape.origin.y());
        component.prec = OPJ_UINT32(shape.precision);
        component.sgnd = shape.sign ? 1 : 0;
    }
    std::unique_ptr<opj_image_t, decltype(&opj_image_destroy)> image(
        opj_image_create(OPJ_UINT32(shape.components), components.data(),
                         shape.components == 1 ? OPJ_CLRSPC_GRAY
                         : shape.cmyk          ? OPJ_CLRSPC_CMYK
                         : shape.sycc          ? OPJ_CLRSPC_SYCC
                                               : OPJ_CLRSPC_SRGB),
        &opj_image_destroy);
    if (!image) {
        return false;
    }
    image->x0 = OPJ_UINT32(shape.origin.x());
    image->y0 = OPJ_UINT32(shape.origin.y());
    image->x1 = image->x0 + OPJ_UINT32(shape.size.width());
    image->y1 = image->y0 + OPJ_UINT32(shape.size.height());
    const int offset = shape.sign ? 1 << (shape.precision - 1) : 0;
    for (int c = 0; c < shape.components; ++c) {
        for (int y = 0; y < shape.size.height(); ++y) {
            for (int x = 0; x < shape.size.width(); ++x) {
                image->comps[c].data[size_t(y) * size_t(shape.size.width()) + size_t(x)] =
                    jp2Sample(x, y, c, shape.precision) - offset;
            }
        }
    }
    if (shape.alpha) {
        image->comps[3].alpha = 1;
    }
    opj_cparameters_t parameters;
    opj_set_default_encoder_parameters(&parameters);
    parameters.tile_size_on = shape.tile.isValid() ? OPJ_TRUE : OPJ_FALSE;
    parameters.cp_tdx = shape.tile.width();
    parameters.cp_tdy = shape.tile.height();
    parameters.cp_tx0 = shape.tileOrigin.x();
    parameters.cp_ty0 = shape.tileOrigin.y();
    parameters.numresolution = 4;
    parameters.tcp_numlayers = 1;
    parameters.tcp_rates[0] = 0;
    parameters.cp_disto_alloc = 1;
    parameters.tcp_mct = shape.components >= 3 ? 1 : 0;
    std::unique_ptr<opj_codec_t, decltype(&opj_destroy_codec)> codec(
        opj_create_compress(OPJ_CODEC_JP2), &opj_destroy_codec);
    std::unique_ptr<opj_stream_t, decltype(&opj_stream_destroy)> stream(
        opj_stream_create_default_file_stream(QFile::encodeName(path).constData(), OPJ_FALSE),
        &opj_stream_destroy);
    if (!codec || !stream || !opj_setup_encoder(codec.get(), &parameters, image.get()) ||
        !opj_start_compress(codec.get(), image.get(), stream.get()) ||
        !opj_encode(codec.get(), stream.get()) || !opj_end_compress(codec.get(), stream.get())) {
        return false;
    }
    stream.reset();
    if (!shape.icc && !shape.swap && !shape.cmyk) {
        return true;
    }
    // OpenJPEG 2.5.0 writes neither a profile, this channel definition nor a CMYK colour box that
    // its decoder recognises: edit the header box.
    QFile file(path);
    if (!file.open(QIODevice::ReadWrite)) {
        return false;
    }
    QByteArray bytes = file.readAll();
    const qsizetype header = bytes.indexOf("jp2h") - 4;
    const qsizetype colour = bytes.indexOf("colr") - 4;
    if (header < 0 || colour < header) {
        return false;
    }
    if (shape.cmyk) {
        // Enumerated colour space 12 (CMYK) after the method, precedence and approximation bytes.
        qToBigEndian<quint32>(12, bytes.data() + colour + 8 + 3);
    }
    const auto replace = [&](qsizetype at, quint32 oldLength, const QByteArray& type,
                             const QByteArray& contents) {
        QByteArray box(8, '\0');
        qToBigEndian<quint32>(quint32(8 + contents.size()), box.data());
        box.replace(4, 4, type);
        box += contents;
        bytes.replace(at, qsizetype(oldLength), box);
        qToBigEndian<quint32>(qFromBigEndian<quint32>(bytes.constData() + header) - oldLength +
                                  quint32(box.size()),
                              bytes.data() + header);
    };
    if (shape.icc) {
        replace(colour, qFromBigEndian<quint32>(bytes.constData() + colour), "colr",
                QByteArray::fromHex("020000") + QColorSpace(QColorSpace::DisplayP3).iccProfile());
    }
    if (shape.swap) {
        // Channel 0 is blue, 1 green, 2 red (type 0: colour; association: 1 red, 3 blue).
        replace(header + qsizetype(qFromBigEndian<quint32>(bytes.constData() + header)), 0, "cdef",
                QByteArray::fromHex("0003"
                                    "000000000003"
                                    "000100000002"
                                    "000200000001"));
    }
    return file.resize(0) && file.seek(0) && file.write(bytes) == bytes.size();
}
#endif
} // namespace

class ExtraImageReadersTest final : public QObject {
    Q_OBJECT

  private slots:
    void rgbPackingPreservesSaturationAndOddWidth()
    {
        const int32_t red[] = {
            std::numeric_limits<int32_t>::min(), -1, 0, 1, 127, 128, 254, 255, 256,
            std::numeric_limits<int32_t>::max(), 42};
        const int32_t green[] = {255, 254, 128, 127, 1, 0, -1, 256, 42, 12, 90};
        const int32_t blue[] = {12, 34, 56, 78, 90, 123, 145, 167, 189, 210, 255};
        QRgb actual[11];
        Licasa::packRgb8Row(red, green, blue, actual, 11);
        for (int i = 0; i < 11; ++i) {
            QCOMPARE(
                QColor::fromRgb(actual[i]),
                QColor(qBound(0, red[i], 255), qBound(0, green[i], 255), qBound(0, blue[i], 255)));
        }
    }

    void parallelNativePreviewPreservesColorAndTransparency_data()
    {
        QTest::addColumn<QImage::Format>("format");
        QTest::newRow("rgb32") << QImage::Format_RGB32;
        QTest::newRow("argb32") << QImage::Format_ARGB32;
        QTest::newRow("premultiplied") << QImage::Format_ARGB32_Premultiplied;
    }

    void parallelNativePreviewPreservesColorAndTransparency()
    {
        QFETCH(QImage::Format, format);
        QImage source(4096, 4096, QImage::Format_ARGB32);
        QVERIFY(!source.isNull());
        for (int y = 0; y < source.height(); ++y) {
            auto* row = reinterpret_cast<QRgb*>(source.scanLine(y));
            for (int x = 0; x < source.width(); ++x) {
                row[x] = qRgba(x % 256, y % 256, (x + y) % 256, (x / 7 + y / 9) % 256);
            }
        }
        source = source.convertToFormat(format);
        source.setColorSpace(QColorSpace::SRgb);
        const QSize target(512, 512);
        const QImage expected =
            source.scaled(target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        const QImage actual = Licasa::parallelSmoothScale(source, target);
        QCOMPARE(actual.size(), expected.size());
        QCOMPARE(actual.format(), expected.format());
        QCOMPARE(actual.colorSpace(), source.colorSpace());
        for (int y = 0; y < target.height(); ++y) {
            for (int x = 0; x < target.width(); ++x) {
                const QRgb a = actual.pixel(x, y), b = expected.pixel(x, y);
                QVERIFY(qAbs(qRed(a) - qRed(b)) <= 1);
                QVERIFY(qAbs(qGreen(a) - qGreen(b)) <= 1);
                QVERIFY(qAbs(qBlue(a) - qBlue(b)) <= 1);
                QVERIFY(qAbs(qAlpha(a) - qAlpha(b)) <= 1);
            }
        }
    }

    void oversizedJp2SourceIsRejectedBeforeDecode()
    {
#ifdef LICASA_TEST_JP2
        QFile original(fixture("jp2-check.jp2"));
        QVERIFY(original.open(QIODevice::ReadOnly));
        QByteArray bytes = original.readAll();
        const QByteArray normal = bytes;
        const qsizetype siz = bytes.indexOf(QByteArray::fromHex("ff4fff51"));
        const qsizetype ihdr = bytes.indexOf("ihdr");
        QVERIFY(siz >= 0 && siz + 42 <= bytes.size());
        QVERIFY(ihdr >= 0 && ihdr + 12 <= bytes.size());
        qToBigEndian<quint32>(4300, reinterpret_cast<uchar*>(bytes.data() + ihdr + 4));
        qToBigEndian<quint32>(7600, reinterpret_cast<uchar*>(bytes.data() + ihdr + 8));
        qToBigEndian<quint32>(7600, reinterpret_cast<uchar*>(bytes.data() + siz + 8));
        qToBigEndian<quint32>(4300, reinterpret_cast<uchar*>(bytes.data() + siz + 12));

        QTemporaryFile hostile(QDir::tempPath() + "/licasa-jp2-XXXXXX.jp2");
        QVERIFY(hostile.open());
        QCOMPARE(hostile.write(bytes), qint64(bytes.size()));
        QVERIFY(hostile.flush());

        QImageReader reader(hostile.fileName());
        reader.setScaledSize(QSize(1200, 678));
        Licasa::ImageDecodeContract::configure(reader, 25'000'000);
        QCOMPARE(reader.size(), QSize(7600, 4300));
        QVERIFY(reader.read().isNull());

        QTemporaryFile changed(QDir::tempPath() + "/licasa-jp2-XXXXXX.jp2");
        QVERIFY(changed.open());
        QCOMPARE(changed.write(normal), qint64(normal.size()));
        QVERIFY(changed.flush());
        QImageReader cached(changed.fileName());
        cached.setScaledSize(QSize(1200, 678));
        Licasa::ImageDecodeContract::configure(cached, 25'000'000);
        QCOMPARE(cached.size(), QSize(7, 5));
        QVERIFY(changed.seek(0));
        QCOMPARE(changed.write(bytes), qint64(bytes.size()));
        QVERIFY(changed.flush());
        QVERIFY(cached.read().isNull());
#endif
    }

#ifdef LICASA_TEST_JP2
    // Tiled or not, every shape gives back the encoded samples. Tiles that are cut at the
    // edges, offset origins, grey, four channels with and without a channel definition, a
    // colour profile, more than 8 bits, signed samples, a definition that reorders the
    // channels (OpenJPEG applies it to the first decoded tile only) and one scaled read.
    void jp2ShapesKeepTheirPixels_data()
    {
        QTest::addColumn<int>("row");
        QTest::addColumn<QSize>("scaled");
        for (int row = 0; row < 11; ++row) {
            QTest::addRow("%d", row) << row << QSize();
        }
        QTest::addRow("scaled") << 0 << QSize(400, 300);
    }

    void jp2ShapesKeepTheirPixels()
    {
        QFETCH(int, row);
        QFETCH(QSize, scaled);
        const Jp2Shape shapes[] = {
            {QSize(512, 384), 3, 8, false, {}, QSize(128, 128), {}, false, false},
            {QSize(500, 370), 3, 8, false, {}, QSize(128, 96), {}, false, false},
            {QSize(300, 200), 3, 8, false, QPoint(13, 7), QSize(64, 48), QPoint(5, 3), false,
             false},
            {QSize(300, 200), 1, 8, false, {}, QSize(64, 64), {}, false, false},
            {QSize(260, 190), 4, 8, false, {}, QSize(64, 64), {}, false, false},
            {QSize(260, 190), 4, 8, false, {}, QSize(64, 64), {}, true, false},
            {QSize(256, 160), 3, 8, false, {}, QSize(64, 64), {}, false, true},
            {QSize(300, 200), 3, 8, false, {}, QSize(), {}, false, false},
            {QSize(300, 200), 3, 16, false, {}, QSize(64, 64), {}, false, false},
            {QSize(300, 200), 3, 8, true, {}, QSize(64, 64), {}, false, false},
            {QSize(300, 200), 3, 8, false, {}, QSize(64, 64), {}, false, false, true},
        };
        const Jp2Shape& shape = shapes[row];
        QTemporaryDir directory;
        const QString path = directory.filePath("shape.jp2");
        QVERIFY(writeJp2(path, shape));
        QImageReader reader(path);
        Licasa::ImageDecodeContract::configure(reader, 25'000'000);
        if (scaled.isValid()) {
            reader.setScaledSize(scaled);
        }
        const QImage decoded = reader.read();
        QVERIFY2(!decoded.isNull(), qPrintable(reader.errorString()));
        QImage expected(shape.size, QImage::Format_ARGB32);
        const int maximum = (1 << shape.precision) - 1;
        for (int y = 0; y < shape.size.height(); ++y) {
            for (int x = 0; x < shape.size.width(); ++x) {
                int value[4] = {0, 0, 0, 255};
                for (int c = 0; c < shape.components; ++c) {
                    value[c] = (jp2Sample(x, y, c, shape.precision) * 255 + maximum / 2) / maximum;
                }
                if (shape.components == 1) {
                    value[1] = value[2] = value[0];
                }
                if (shape.swap) {
                    std::swap(value[0], value[2]);
                }
                expected.setPixel(x, y, qRgba(value[0], value[1], value[2], value[3]));
            }
        }
        if (scaled.isValid()) {
            expected = expected.scaled(scaled, Qt::IgnoreAspectRatio, Qt::FastTransformation);
        }
        const QImage actual = decoded.convertToFormat(QImage::Format_ARGB32);
        QCOMPARE(actual.size(), expected.size());
        for (int y = 0; y < expected.height(); ++y) {
            for (int x = 0; x < expected.width(); ++x) {
                if (actual.pixel(x, y) != expected.pixel(x, y)) {
                    QFAIL(qPrintable(QString("pixel %1,%2: %3, expected %4")
                                         .arg(x)
                                         .arg(y)
                                         .arg(actual.pixel(x, y), 8, 16)
                                         .arg(expected.pixel(x, y), 8, 16)));
                }
            }
        }
        if (shape.icc) {
            QCOMPARE(decoded.colorSpace(), QColorSpace(QColorSpace::DisplayP3));
        }
    }

    // OpenJPEG reports sYCC only once a tile is decoded. Several tiles must give the colours of
    // the whole decode: the single-tile twin where the tile path reads at native size, and at
    // every size the same tiled samples declared RGB, converted from Y, Cb, Cr as the whole
    // decode does. (A reduced read of tiles and of one tile differs at tile borders by design.)
    void jp2SyccTilesMatchOneTile_data()
    {
        QTest::addColumn<int>("row");
        QTest::addColumn<QSize>("scaled");
        QTest::addColumn<bool>("sameAsOneTile");
        const char* names[] = {"audit-128x96", "rgb", "tile-edges", "alpha",
                               "alpha-icc",    "icc", "swapped",    "grey"};
        for (int row = 0; row < 8; ++row) {
            QTest::addRow("%s", names[row]) << row << QSize() << true;
        }
        QTest::addRow("scaled-native-tiles") << 1 << QSize(260, 180) << true;
        QTest::addRow("reduced-half") << 1 << QSize(150, 100) << false;
        QTest::addRow("alpha-reduced") << 3 << QSize(130, 95) << false;
        QTest::addRow("edges-reduced") << 2 << QSize(150, 100) << false;
    }

    void jp2SyccTilesMatchOneTile()
    {
        QFETCH(int, row);
        QFETCH(QSize, scaled);
        QFETCH(bool, sameAsOneTile);
        const Jp2Shape shapes[] = {
            {QSize(128, 96), 3, 8, false, {}, QSize(32, 32), {}, false, false, false, true},
            {QSize(300, 200), 3, 8, false, {}, QSize(64, 64), {}, false, false, false, true},
            {QSize(300, 200), 3, 8, false, QPoint(13, 7), QSize(64, 48), QPoint(5, 3), false, false,
             false, true},
            {QSize(260, 190), 4, 8, false, {}, QSize(64, 64), {}, true, false, false, true},
            {QSize(260, 190), 4, 8, false, {}, QSize(64, 64), {}, true, true, false, true},
            {QSize(256, 160), 3, 8, false, {}, QSize(64, 64), {}, false, true, false, true},
            {QSize(300, 200), 3, 8, false, {}, QSize(64, 64), {}, false, false, true, true},
            {QSize(300, 200), 1, 8, false, {}, QSize(64, 64), {}, false, false, false, true},
        };
        const Jp2Shape tiled = shapes[row];
        Jp2Shape single = tiled;
        single.tile = QSize();
        Jp2Shape declaredRgb = tiled;
        declaredRgb.sycc = false;
        QTemporaryDir directory;
        const QString tiledPath = directory.filePath("tiled.jp2");
        const QString singlePath = directory.filePath("single.jp2");
        const QString rgbPath = directory.filePath("rgb.jp2");
        QVERIFY(writeJp2(tiledPath, tiled));
        QVERIFY(writeJp2(singlePath, single));
        QVERIFY(writeJp2(rgbPath, declaredRgb));
        const auto read = [&](const QString& path) {
            QImageReader reader(path);
            Licasa::ImageDecodeContract::configure(reader, 25'000'000);
            if (scaled.isValid()) {
                reader.setScaledSize(scaled);
            }
            const QImage image = reader.read();
            if (image.isNull()) {
                qWarning() << path << reader.errorString();
            }
            return image.convertToFormat(QImage::Format_ARGB32);
        };
        const auto differences = [](const QImage& left, const QImage& right) {
            int different = 0;
            for (int y = 0; y < right.height(); ++y) {
                for (int x = 0; x < right.width(); ++x) {
                    different += left.pixel(x, y) != right.pixel(x, y);
                }
            }
            return different;
        };
        const QImage actual = read(tiledPath);
        QVERIFY(!actual.isNull());
        QCOMPARE(actual.size(), scaled.isValid() ? scaled : tiled.size);
        if (sameAsOneTile) {
            const QImage expected = read(singlePath);
            QCOMPARE(actual.colorSpace(), expected.colorSpace());
            QCOMPARE(differences(actual, expected), 0);
        }
        // The fixture's profile replaces the sYCC colour box: those files are not sYCC.
        if (tiled.components >= 3 && !tiled.icc) {
            QImage expected = read(rgbPath);
            QCOMPARE(expected.size(), actual.size());
            for (int y = 0; y < expected.height(); ++y) {
                auto* line = reinterpret_cast<QRgb*>(expected.scanLine(y));
                for (int x = 0; x < expected.width(); ++x) {
                    const int luma = qRed(line[x]), cb = qGreen(line[x]) - 128,
                              cr = qBlue(line[x]) - 128;
                    line[x] = qRgba(std::clamp(luma + ((359 * cr) >> 8), 0, 255),
                                    std::clamp(luma - ((88 * cb + 183 * cr) >> 8), 0, 255),
                                    std::clamp(luma + ((454 * cb) >> 8), 0, 255), qAlpha(line[x]));
                }
            }
            QCOMPARE(differences(actual, expected), 0);
        }
    }

    // CMYK is declined by the whole decode; its tiles must not be packed as RGB and alpha.
    void jp2CmykTilesAreDeclinedAsAWhole()
    {
        QTemporaryDir directory;
        for (const QSize tile : {QSize(64, 64), QSize()}) {
            const QString path = directory.filePath(tile.isValid() ? "tiled.jp2" : "single.jp2");
            QVERIFY(writeJp2(
                path,
                {QSize(260, 190), 4, 8, false, {}, tile, {}, false, false, false, false, true}));
            QImageReader reader(path);
            Licasa::ImageDecodeContract::configure(reader, 25'000'000);
            QVERIFY2(reader.read().isNull(), qPrintable(path));
        }
    }

    // The next photo waits for this reader: a cancelled read of a tiled file stops at the next
    // tile instead of reading and decoding the rest. sYCC keeps the tile path.
    void cancelledTiledJp2StopsAtTheNextTile_data()
    {
        QTest::addColumn<bool>("cancel");
        QTest::addColumn<bool>("sycc");
        QTest::newRow("cancelled") << true << false;
        QTest::newRow("not-cancelled") << false << false;
        QTest::newRow("sycc-cancelled") << true << true;
        QTest::newRow("sycc-not-cancelled") << false << true;
    }

    void cancelledTiledJp2StopsAtTheNextTile()
    {
        QFETCH(bool, cancel);
        QFETCH(bool, sycc);
        struct Watched final : QFile {
            using QFile::QFile;
            qint64 total = 0;
            qint64 cancelAfter = -1;
            std::atomic_bool cancelled{false};
            qint64 readData(char* data, qint64 size) override
            {
                const qint64 count = QFile::readData(data, size);
                total += std::max<qint64>(count, 0);
                if (cancelAfter >= 0 && total > cancelAfter) {
                    cancelled = true;
                }
                return count;
            }
        };
        QTemporaryDir directory;
        const QString path = directory.filePath("tiled.jp2");
        // Tiles larger than OpenJPEG's 64 KiB read buffer, as in camera-sized files: indexing the
        // tiles skips their data instead of reading it.
        QVERIFY(writeJp2(
            path,
            {QSize(2048, 2048), 3, 8, false, {}, QSize(256, 256), {}, false, false, false, sycc}));
        Watched file(path);
        QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Unbuffered));
        QVERIFY(file.size() > 64 * 64 * 1024);
        QImageReader reader(&file);
        Licasa::ImageDecodeContract::configure(reader, 25'000'000, &file.cancelled);
        QCOMPARE(reader.size(), QSize(2048, 2048));
        file.total = 0;
        file.cancelAfter = cancel ? file.size() / 8 : -1;
        const QImage image = reader.read();
        QCOMPARE(image.isNull(), cancel);
        QCOMPARE(file.total < file.size() / 2, cancel);
    }
#endif

    void jp2ReducedDecodeHonorsItsAllocationCap()
    {
#ifdef LICASA_TEST_JP2
        QImageReader reader(fixture("jp2-check.jp2"));
        Licasa::ImageDecodeContract::configure(reader, 1000);
        reader.setScaledSize(QSize(3, 2));
        reader.device()->setProperty(Licasa::ImageDecodeContract::scaledDecodePixelBudgetProperty,
                                     QVariant::fromValue(quint64(1)));
        QVERIFY(reader.read().isNull());
        QCOMPARE(
            readerCause(reader),
            QStringLiteral("JPEG 2000 cannot decode this image within the selected image limit."));
#endif
    }

    // The application shows a reader's own explanation in place of Qt's generic one: each
    // refused or damaged file leaves a short cause on its device.
    void failedReadsExplainThemselves_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<quint64>("budget");
        QTest::addColumn<QString>("cause");
        const quint64 enough = 25'000'000;
#ifdef LICASA_TEST_QOI
        const QByteArray qoi = fixtureBytes("qoi-check.qoi");
        QTest::newRow("qoi-over-limit")
            << qoi << quint64(4) << "QOI cannot decode this image within the selected image limit.";
        QTest::newRow("qoi-truncated")
            << qoi.chopped(10) << enough << "The QOI image data is truncated or damaged.";
#endif
#ifdef LICASA_TEST_JP2
        const QByteArray jp2 = fixtureBytes("jp2-check.jp2");
        QTest::newRow("jp2-over-limit")
            << jp2 << quint64(4)
            << "JPEG 2000 cannot decode this image within the selected image limit.";
        QTest::newRow("jp2-truncated")
            << jp2.chopped(100) << enough << "The JPEG 2000 file is damaged or not supported.";
        // More wavelet levels than the format allows: OpenJPEG's own reason follows.
        QByteArray levels = jp2;
        const qsizetype cod = levels.indexOf(QByteArray::fromHex("ff52"),
                                             levels.indexOf(QByteArray::fromHex("ff4fff51")));
        if (cod >= 0 && cod + 9 < levels.size()) {
            levels[cod + 9] = char(0xff);
        }
        QTest::newRow("jp2-damaged-header") << levels << enough << "JPEG 2000 decoding failed: ";
#endif
    }

    void failedReadsExplainThemselves()
    {
        QFETCH(QByteArray, bytes);
        QFETCH(quint64, budget);
        QFETCH(QString, cause);
        QTemporaryFile file;
        QVERIFY(file.open());
        QCOMPARE(file.write(bytes), qint64(bytes.size()));
        QVERIFY(file.flush());
        QImageReader reader(file.fileName());
        Licasa::ImageDecodeContract::configure(reader, budget);
        QVERIFY(reader.read().isNull());
        const QString actual = readerCause(reader);
        QVERIFY2(actual.startsWith(cause), qPrintable(actual));
        // A library's reason follows the colon; it never runs on.
        QVERIFY2(!cause.endsWith(u' ') || actual.size() > cause.size(), qPrintable(actual));
        QVERIFY2(actual.size() < 300, qPrintable(actual));
    }

    void successAndCancellationLeaveNoCause_data()
    {
        QTest::addColumn<QByteArray>("name");
#ifdef LICASA_TEST_QOI
        QTest::newRow("qoi") << QByteArray("qoi-check.qoi");
#endif
#ifdef LICASA_TEST_JP2
        QTest::newRow("jp2") << QByteArray("jp2-check.jp2");
#endif
    }

    void successAndCancellationLeaveNoCause()
    {
        QFETCH(QByteArray, name);
        std::atomic_bool cancelled{false};
        QImageReader reader(fixture(name.constData()));
        Licasa::ImageDecodeContract::configure(reader, 25'000'000, &cancelled);
        reader.device()->setProperty(Licasa::ImageDecodeContract::errorProperty,
                                     QStringLiteral("An earlier failure."));
        QVERIFY(!reader.read().isNull());
        QCOMPARE(readerCause(reader), QString());

        cancelled = true;
        QImageReader stopped(fixture(name.constData()));
        Licasa::ImageDecodeContract::configure(stopped, 25'000'000, &cancelled);
        QVERIFY(stopped.read().isNull());
        QCOMPARE(readerCause(stopped), QString());
    }

    void registrationAndExactPixels()
    {
        QImageReader referenceReader(fixture("qoi-check.ppm"));
        const QImage reference = referenceReader.read();
        QVERIFY2(!reference.isNull(), qPrintable(referenceReader.errorString()));
        QCOMPARE(reference.size(), QSize(7, 5));

        struct ReaderCase {
            const char* extension;
            const char* filename;
        };
        const ReaderCase cases[] = {
#ifdef LICASA_TEST_QOI
            {"qoi", "qoi-check.qoi"},
#endif
#ifdef LICASA_TEST_JP2
            {"jp2", "jp2-check.jp2"},
#endif
        };
        for (const auto& readerCase : cases) {
            const QByteArray extension(readerCase.extension);
            QVERIFY(QImageReader::supportedImageFormats().contains(extension));
            QImageReader reader(fixture(readerCase.filename));
            QCOMPARE(reader.size(), reference.size());
            const QImage decoded = reader.read();
            QVERIFY2(!decoded.isNull(), qPrintable(reader.errorString()));
            for (int y = 0; y < reference.height(); ++y) {
                for (int x = 0; x < reference.width(); ++x) {
                    QCOMPARE(decoded.pixel(x, y), reference.pixel(x, y));
                }
            }

            QImageReader scaled(fixture(readerCase.filename));
            scaled.setScaledSize(QSize(3, 2));
            const QImage scaledImage = scaled.read();
            QVERIFY2(!scaledImage.isNull(), qPrintable(QString::fromLatin1(readerCase.filename) +
                                                       ": " + scaled.errorString()));
            QCOMPARE(scaledImage.size(), QSize(3, 2));
        }
    }
};

QTEST_MAIN(ExtraImageReadersTest)
#include "tst_extra_image_readers.moc"
