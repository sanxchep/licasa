#include "imaging/fast_png_decode.h"

#include <QBuffer>
#include <QColorSpace>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>

#include <libdeflate.h>

#include <atomic>
#include <cstdlib>
#include <memory>
#include <random>

// Files are assembled here, byte by byte, so every filter and chunk is exact.
class FastPngDecodeTest final : public QObject {
    Q_OBJECT

    QTemporaryDir directory_;
    std::atomic_bool running_{false};

    static QByteArray chunk(const char* type, const QByteArray& data)
    {
        QByteArray result(4, '\0');
        qToBigEndian(quint32(data.size()), result.data());
        result += QByteArray(type, 4) + data;
        QByteArray checksum(4, '\0');
        qToBigEndian(
            quint32(libdeflate_crc32(0, result.constData() + 4, size_t(result.size() - 4))),
            checksum.data());
        return result + checksum;
    }

    static QByteArray deflated(const QByteArray& raw)
    {
        std::unique_ptr<libdeflate_compressor, decltype(&libdeflate_free_compressor)> compressor(
            libdeflate_alloc_compressor(1), &libdeflate_free_compressor);
        QByteArray output(
            qsizetype(libdeflate_zlib_compress_bound(compressor.get(), size_t(raw.size()))), '\0');
        output.resize(qsizetype(libdeflate_zlib_compress(compressor.get(), raw.constData(),
                                                         size_t(raw.size()), output.data(),
                                                         size_t(output.size()))));
        return output;
    }

    static QByteArray header(int width, int height, int channels, int depth = 8, int interlace = 0,
                             int colorType = -1)
    {
        QByteArray data(13, '\0');
        qToBigEndian(quint32(width), data.data());
        qToBigEndian(quint32(height), data.data() + 4);
        data[8] = char(depth);
        data[9] = char(colorType >= 0 ? colorType : channels == 3 ? 2 : 6);
        data[12] = char(interlace);
        return data;
    }

    // Filtered bytes may be anything: each is a valid image whatever the filter.
    static QByteArray rows(int width, int height, int channels, int filter, quint32 seed)
    {
        std::mt19937 random(seed);
        QByteArray raw;
        raw.reserve(qsizetype(height) * (width * channels + 1));
        for (int y = 0; y < height; ++y) {
            raw += char(filter >= 0 ? filter : int(random() % 5));
            for (int x = 0; x < width * channels; ++x) {
                raw += char((random() % 4) ? (random() % 7) : random());
            }
        }
        return raw;
    }

    static QByteArray png(const QByteArray& ihdr, const QByteArray& stream,
                          const QByteArray& before = {}, const QByteArray& after = {},
                          qsizetype split = 0)
    {
        QByteArray file = QByteArray::fromHex("89504e470d0a1a0a") + chunk("IHDR", ihdr) + before;
        for (qsizetype at = 0; at < stream.size() || at == 0;) {
            const qsizetype size = split > 0 ? std::min(split, stream.size() - at) : stream.size();
            file += chunk("IDAT", stream.mid(at, size));
            at += std::max<qsizetype>(size, 1);
        }
        return file + after + chunk("IEND", {});
    }

    QString write(const QByteArray& bytes)
    {
        const QString path = directory_.filePath("file.png");
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) {
            return {};
        }
        return path;
    }

    static QImage qtImage(const QByteArray& bytes)
    {
        QBuffer buffer;
        buffer.setData(bytes);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer, "png");
        QImage image = reader.read();
        // The provider displays an untagged PNG as sRGB, and so does the reader.
        if (!image.isNull() && !image.colorSpace().isValid()) {
            image.setColorSpace(QColorSpace(QColorSpace::SRgb));
        }
        return image;
    }

    QImage decode(const QByteArray& bytes, quint64 pixels = 100'000'000)
    {
        return Licasa::readFastPng(write(bytes), pixels, &running_);
    }

  private slots:
    void pixelsMatchQt_data()
    {
        QTest::addColumn<int>("channels");
        QTest::addColumn<int>("filter");
        for (const int channels : {3, 4}) {
            for (int filter = -1; filter < 5; ++filter) {
                QTest::addRow("%s-filter-%d", channels == 3 ? "rgb" : "rgba", filter)
                    << channels << filter;
            }
        }
    }

    void pixelsMatchQt()
    {
        QFETCH(int, channels);
        QFETCH(int, filter);
        // Widths around every vector boundary, including single pixels and rows.
        for (int width : {1, 2, 3, 4, 5, 6, 7, 8, 9, 15, 16, 17, 31, 33, 64, 100, 257}) {
            for (int height : {1, 2, 3, 7, 40}) {
                const QByteArray file = png(
                    header(width, height, channels),
                    deflated(rows(width, height, channels, filter, quint32(width * 31 + height))));
                const QImage expected = qtImage(file);
                QVERIFY(!expected.isNull());
                const QImage actual = decode(file);
                QVERIFY2(!actual.isNull(),
                         qPrintable(QStringLiteral("%1x%2").arg(width).arg(height)));
                QCOMPARE(actual.format(), expected.format());
                QCOMPARE(actual.size(), expected.size());
                for (int y = 0; y < height; ++y) {
                    QVERIFY2(
                        std::memcmp(actual.constScanLine(y), expected.constScanLine(y),
                                    size_t(width) * 4) == 0,
                        qPrintable(QStringLiteral("%1x%2 row %3").arg(width).arg(height).arg(y)));
                }
                QVERIFY(actual.colorSpace() == QColorSpace(QColorSpace::SRgb));
            }
        }
    }

    void chunkRules_data()
    {
        QTest::addColumn<QByteArray>("before");
        QTest::addColumn<QByteArray>("after");
        QTest::addColumn<bool>("accepted");
        const QByteArray gamma = chunk("gAMA", QByteArray::fromHex("0000b18f"));
        const QByteArray primaries =
            chunk("cHRM", QByteArray::fromHex("00007a2600008084000"
                                              "0fa00000080e8000075300000ea6000003a9800001770"));
        const QByteArray srgb = chunk("sRGB", QByteArray(1, '\0'));
        const auto row = [](const char* tag, bool accepted, const QByteArray& before,
                            const QByteArray& after = {}) {
            QTest::newRow(tag) << before << after << accepted;
        };
        row("none", true, {});
        row("pHYs", true, chunk("pHYs", QByteArray::fromHex("000016250000162501")));
        row("text", true, chunk("tEXt", QByteArray("Software\0Licasa", 15)));
        row("text-after", true, {}, chunk("tEXt", QByteArray("Comment\0after", 13)));
        row("time", true, chunk("tIME", QByteArray::fromHex("07ea0c010c0000")));
        row("iDOT", true, chunk("iDOT", QByteArray(28, '\1')));
        row("sRGB", true, srgb);
        row("sRGB-with-calibration", true, srgb + gamma + primaries);
        row("calibration-before-sRGB", true, gamma + primaries + srgb);
        row("gamma-alone", false, gamma);
        row("primaries-alone", false, primaries);
        row("profile", false, chunk("iCCP", QByteArray("icc\0\0xx", 7)));
        row("cicp", false, chunk("cICP", QByteArray::fromHex("01100001")));
        row("mastering", false, chunk("mDCV", QByteArray(24, '\1')));
        row("light-level", false, chunk("cLLI", QByteArray(8, '\1')));
        row("transparency-key", false, chunk("tRNS", QByteArray(6, '\0')));
        row("animation", false, chunk("acTL", QByteArray::fromHex("0000000100000000")));
        row("exif", false, chunk("eXIf", QByteArray("II*\0", 4)));
        row("background", false, chunk("bKGD", QByteArray(6, '\0')));
        row("significant-bits", false, chunk("sBIT", QByteArray(3, '\5')));
        row("unknown", false, chunk("liCa", QByteArray(3, '\0')));
        row("bad-srgb-intent", false, chunk("sRGB", QByteArray(1, '\4')));
        row("long-srgb", false, chunk("sRGB", QByteArray(2, '\0')));
        row("late-srgb", false, {}, srgb);
        QByteArray damaged = srgb;
        damaged[damaged.size() - 1] = char(damaged.at(damaged.size() - 1) ^ 1);
        row("damaged-srgb", false, damaged);
    }

    void chunkRules()
    {
        QFETCH(QByteArray, before);
        QFETCH(QByteArray, after);
        QFETCH(bool, accepted);
        const QByteArray stream = deflated(rows(50, 20, 3, -1, 9));
        const QByteArray file = png(header(50, 20, 3), stream, before, after);
        const QImage actual = decode(file);
        QCOMPARE(!actual.isNull(), accepted);
        if (accepted) {
            const QImage expected = qtImage(file);
            QVERIFY(!expected.isNull());
            QCOMPARE(actual.format(), expected.format());
            QCOMPARE(actual, expected);
        }
    }

    void splitStreamsAndOtherLayouts()
    {
        const QByteArray stream = deflated(rows(90, 33, 4, -1, 4));
        const QByteArray ihdr = header(90, 33, 4);
        const QImage expected = qtImage(png(ihdr, stream));
        for (const qsizetype split : {1, 2, 3, 17, 1000}) {
            QCOMPARE(decode(png(ihdr, stream, {}, {}, split)), expected);
        }
        QCOMPARE(decode(png(ihdr, stream, chunk("IDAT", {}), chunk("IDAT", {}))), expected);
        // Unexplained bytes after the stream are left to Qt's reader.
        QVERIFY(decode(png(ihdr, stream + QByteArray(1, '\7'))).isNull());
        // Image data must be consecutive.
        const QByteArray parted = QByteArray::fromHex("89504e470d0a1a0a") + chunk("IHDR", ihdr) +
                                  chunk("IDAT", stream.left(20)) + chunk("tEXt", "a") +
                                  chunk("IDAT", stream.mid(20)) + chunk("IEND", {});
        QVERIFY(decode(parted).isNull());
        for (const QByteArray& other :
             {header(90, 33, 4, 16), header(90, 33, 4, 8, 1), header(90, 33, 4, 8, 0, 0),
              header(90, 33, 4, 8, 0, 3), header(90, 33, 4, 8, 0, 4), header(90, 33, 4, 4),
              header(0, 33, 4), header(90, 0, 4), header(-1, 33, 4), header(20001, 33, 4)}) {
            QVERIFY(decode(png(other, stream)).isNull());
        }
        QVERIFY(decode(png(header(90, 34, 4), stream)).isNull());
        QVERIFY(decode(png(header(90, 32, 4), stream)).isNull());
        QVERIFY(decode(png(header(89, 33, 4), stream)).isNull());
        QByteArray filter = rows(90, 33, 4, 0, 4);
        filter[0] = 5;
        QVERIFY(decode(png(ihdr, deflated(filter))).isNull());
    }

    void limitsAndCancellation()
    {
        const QByteArray file = png(header(200, 100, 3), deflated(rows(200, 100, 3, -1, 2)));
        QVERIFY(!decode(file, 20000).isNull());
        QVERIFY(decode(file, 19999).isNull());
        std::atomic_bool cancelled{true};
        QVERIFY(Licasa::readFastPng(write(file), 100000, &cancelled).isNull());
        QVERIFY(!Licasa::readFastPng(write(file), 100000, nullptr).isNull());
        QVERIFY(Licasa::readFastPng(directory_.filePath("missing.png"), 100000, nullptr).isNull());
        const int limit = QImageReader::allocationLimit();
        const QByteArray large = png(header(1000, 600, 4), deflated(rows(1000, 600, 4, 0, 2)));
        QImageReader::setAllocationLimit(2);
        QVERIFY(decode(large).isNull());
        QImageReader::setAllocationLimit(3);
        QVERIFY(!decode(large).isNull());
        QImageReader::setAllocationLimit(limit);
        // The decoded image owns its pixels after the file and later copies go.
        QImage kept = decode(file);
        const QColor pixel = kept.pixelColor(150, 70);
        QImage copy = kept;
        copy.setPixelColor(150, 70, Qt::magenta);
        QVERIFY(QFile::remove(directory_.filePath("file.png")));
        QCOMPARE(kept.pixelColor(150, 70), pixel);
    }

    // Whatever bytes arrive: no crash, and never a picture Qt would not show.
    void damagedFilesNeverInventPixels()
    {
        const QByteArray plain =
            png(header(61, 23, 3), deflated(rows(61, 23, 3, -1, 77)),
                chunk("sRGB", QByteArray(1, '\0')) + chunk("pHYs", QByteArray(9, '\1')), {}, 300);
        for (qsizetype size = 0; size < plain.size(); ++size) {
            QVERIFY2(decode(plain.left(size)).isNull(), qPrintable(QString::number(size)));
        }
        const QImage expected = qtImage(plain);
        QCOMPARE(decode(plain), expected);
        // Every single-byte change outside chunks nobody checks is refused.
        for (qsizetype at = 0; at < plain.size(); ++at) {
            QByteArray changed = plain;
            changed[at] = char(changed.at(at) ^ 0x41);
            const QImage actual = decode(changed);
            QVERIFY2(actual.isNull() || actual == expected, qPrintable(QString::number(at)));
        }
        std::mt19937 random(20261201);
        for (int round = 0; round < 3000; ++round) {
            QByteArray changed = plain;
            for (quint32 edits = 1 + random() % 6; edits > 0; --edits) {
                changed[qsizetype(random() % quint32(changed.size()))] = char(random());
            }
            const QImage actual = decode(changed);
            if (!actual.isNull()) {
                QCOMPARE(actual, qtImage(changed));
            }
        }
        // Valid checksums, hostile streams: lengths, filters and trailing data.
        for (int round = 0; round < 1500; ++round) {
            const int channels = random() % 2 ? 3 : 4;
            const int width = 1 + int(random() % 40), height = 1 + int(random() % 20);
            QByteArray raw = rows(width, height, channels, -1, random());
            if (random() % 3 == 0) {
                raw.resize(qsizetype(random() % quint32(raw.size() + 40)));
            }
            if (random() % 4 == 0 && !raw.isEmpty()) {
                raw[qsizetype(random() % quint32(raw.size()))] = char(random());
            }
            QByteArray stream = deflated(raw);
            if (random() % 4 == 0) {
                stream += QByteArray(int(random() % 9), '\7');
            }
            if (random() % 6 == 0) {
                stream.truncate(qsizetype(random() % quint32(stream.size())));
            }
            const QByteArray file =
                png(header(width, height, channels), stream, {}, {}, qsizetype(random() % 50));
            const QImage actual = decode(file);
            if (!actual.isNull()) {
                QCOMPARE(actual, qtImage(file));
            }
        }
    }
};

QTEST_GUILESS_MAIN(FastPngDecodeTest)
#include "tst_fast_png_decode.moc"
