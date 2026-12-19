#include "imaging/progressive_jpeg_preview.h"

#include <QBuffer>
#include <QColorSpace>
#include <QFile>
#include <QGuiApplication>
#include <QImageReader>
#include <QImageWriter>
#include <QProcess>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
// AddressSanitizer keeps freed memory in quarantine and pads every allocation, so resident
// memory there says nothing about what the reader keeps.
#if defined(__SANITIZE_ADDRESS__)
constexpr bool sanitizedAllocator = true;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
constexpr bool sanitizedAllocator = true;
#else
constexpr bool sanitizedAllocator = false;
#endif
#else
constexpr bool sanitizedAllocator = false;
#endif

QString fixture(const char* name)
{
    return QStringLiteral(LICASA_SOURCE_DIR "/tests/test-assets/formats/additional-probes/") +
           QString::fromLatin1(name);
}

// Resident memory in KiB from /proc/self/status (Linux), or -1.
qint64 statusKiB(const char* field)
{
    QFile status(QStringLiteral("/proc/self/status"));
    if (!status.open(QIODevice::ReadOnly)) {
        return -1;
    }
    for (const QByteArray& line : status.readAll().split('\n')) {
        if (line.startsWith(field)) {
            return line.mid(qsizetype(std::strlen(field)))
                .trimmed()
                .split(' ')
                .value(0)
                .toLongLong();
        }
    }
    return -1;
}

// Child mode: reset the peak to the current resident size, read one preview and print how far
// the peak rose during that read.
int measurePeak(const char* path)
{
    QFile reset(QStringLiteral("/proc/self/clear_refs"));
    const qint64 before = statusKiB("VmRSS:");
    if (before < 0 || !reset.open(QIODevice::WriteOnly) || reset.write("5") != 1) {
        std::printf("unsupported\n");
        return 0;
    }
    reset.close();
    std::atomic_bool cancelled = false;
    const QImage preview = Licasa::readEarlyProgressiveJpegPreview(
        QString::fromLocal8Bit(path), QSize(320, 240), 1'000'000, &cancelled);
    std::printf("peak_kib=%lld preview=%d\n", statusKiB("VmHWM:") - before,
                preview.isNull() ? 0 : 1);
    return 0;
}
} // namespace

class ProgressiveJpegPreviewTest final : public QObject {
    Q_OBJECT

    static bool write(const QString& path, const QByteArray& bytes)
    {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    }

    static QByteArray app2(const QByteArray& body)
    {
        QByteArray marker = QByteArray::fromHex("ffe20000") + body;
        marker[2] = char((marker.size() - 2) >> 8);
        marker[3] = char((marker.size() - 2) & 255);
        return marker;
    }

    static QByteArray icc(int sequence, int count, const QByteArray& part)
    {
        return app2(QByteArray("ICC_PROFILE\0", 12) + char(sequence) + char(count) + part);
    }

    static QByteArray photo(const QColorSpace& space, bool grey = false)
    {
        QImage image(640, 480, QImage::Format_RGB32);
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                image.setPixel(x, y, qRgb(x * 255 / 640, y * 255 / 480, (x + y) / 5 & 255));
            }
        }
        if (grey) {
            image = image.convertToFormat(QImage::Format_Grayscale8);
        }
        if (space.isValid()) {
            image.setColorSpace(space);
        }
        QBuffer buffer;
        buffer.open(QIODevice::WriteOnly);
        QImageWriter writer(&buffer, "jpeg");
        writer.setQuality(90);
        writer.setProgressiveScanWrite(true);
        return writer.write(image) ? buffer.data() : QByteArray();
    }

    static double meanDifference(const QImage& left, const QImage& right)
    {
        quint64 total = 0;
        for (int y = 0; y < left.height(); ++y) {
            for (int x = 0; x < left.width(); ++x) {
                const QRgb a = left.pixel(x, y), b = right.pixel(x, y);
                total += quint64(std::abs(qRed(a) - qRed(b)) + std::abs(qGreen(a) - qGreen(b)) +
                                 std::abs(qBlue(a) - qBlue(b)));
            }
        }
        return double(total) / (3.0 * left.width() * left.height());
    }

  private slots:
    void alignedRasterRespectsAllocationLimit()
    {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString path = temporary.filePath(QStringLiteral("odd-width.jpg"));
        QImage source(QSize(513, 681), QImage::Format_RGB888);
        source.fill(QColor(31, 97, 173));
        QImageWriter writer(path, "jpeg");
        writer.setProgressiveScanWrite(true);
        QVERIFY2(writer.write(source), qPrintable(writer.errorString()));

        const int previousLimit = QImageReader::allocationLimit();
        const auto restoreLimit =
            qScopeGuard([previousLimit] { QImageReader::setAllocationLimit(previousLimit); });
        std::atomic_bool cancelled{false};
        QImageReader::setAllocationLimit(1);
        QVERIFY(Licasa::readEarlyProgressiveJpegPreview(path, source.size(), 1'000'000, &cancelled)
                    .isNull());
        QImageReader::setAllocationLimit(2);
        const QImage image =
            Licasa::readEarlyProgressiveJpegPreview(path, source.size(), 1'000'000, &cancelled);
        QCOMPARE(image.size(), source.size());
        QCOMPARE(image.bytesPerLine(), qsizetype(1540));
        QCOMPARE(image.sizeInBytes(), qsizetype(1'048'740));
    }

    void earlyPassProvidesUsableColorPreview()
    {
        std::atomic_bool cancelled = false;
        const QSize size(320, 180);
        const QImage early = Licasa::readEarlyProgressiveJpegPreview(fixture("progressive.jpeg"),
                                                                     size, 1000 * 1000, &cancelled);
        QCOMPARE(early.size(), size);
        QVERIFY(early.colorSpace().isValid());

        QImageReader referenceReader(fixture("progressive.jpeg"));
        referenceReader.setScaledSize(size);
        const QImage reference = referenceReader.read();
        QVERIFY2(!reference.isNull(), qPrintable(referenceReader.errorString()));
        quint64 difference = 0;
        for (int y = 0; y < size.height(); ++y) {
            for (int x = 0; x < size.width(); ++x) {
                const QRgb actual = early.pixel(x, y);
                const QRgb expected = reference.pixel(x, y);
                difference += quint64(std::abs(qRed(actual) - qRed(expected))) +
                              quint64(std::abs(qGreen(actual) - qGreen(expected))) +
                              quint64(std::abs(qBlue(actual) - qBlue(expected)));
            }
        }
        QVERIFY2(difference / (size.width() * size.height() * 3) < 30,
                 "The early scan is too far from the completed image to use as a preview");
    }

    void ordinaryAndIneligibleFilesUseQt()
    {
        std::atomic_bool cancelled = false;
        const QSize size(320, 180);
        QVERIFY(Licasa::readEarlyProgressiveJpegPreview(fixture("baseline-extension.jpeg"), size,
                                                        1000 * 1000, &cancelled)
                    .isNull());
        QVERIFY(Licasa::readEarlyProgressiveJpegPreview(fixture("progressive.jpeg"), size, 1,
                                                        &cancelled)
                    .isNull());
        cancelled = true;
        QVERIFY(Licasa::readEarlyProgressiveJpegPreview(fixture("progressive.jpeg"), size,
                                                        1000 * 1000, &cancelled)
                    .isNull());
    }

    // A preview must show the colours full detail will show.
    void profiledFilesKeepTheirColors_data()
    {
        QTest::addColumn<QColorSpace>("space");
        QTest::newRow("srgb") << QColorSpace(QColorSpace::SRgb);
        QTest::newRow("display-p3") << QColorSpace(QColorSpace::DisplayP3);
        QTest::newRow("adobe-rgb") << QColorSpace(QColorSpace::AdobeRgb);
        QTest::newRow("prophoto") << QColorSpace(QColorSpace::ProPhotoRgb);
    }

    void profiledFilesKeepTheirColors()
    {
        QFETCH(QColorSpace, space);
        QTemporaryDir temporary;
        const QString path = temporary.filePath("profiled.jpg");
        const QByteArray bytes = photo(space);
        QVERIFY(write(path, bytes));
        std::atomic_bool cancelled = false;
        const QSize size(320, 240);
        const QImage early =
            Licasa::readEarlyProgressiveJpegPreview(path, size, 1'000'000, &cancelled);
        QVERIFY(!early.isNull());
        QImageReader reader(path);
        reader.setScaledSize(size);
        const QImage reference = reader.read();
        QVERIFY(reference.colorSpace().isValid());
        QVERIFY(early.colorSpace() == reference.colorSpace());
        const QColorSpace display(QColorSpace::SRgb);
        const QImage shown = early.convertedToColorSpace(display);
        const QImage expected = reference.convertedToColorSpace(display);
        QVERIFY(!shown.isNull());
        QVERIFY2(meanDifference(shown, expected) < 8,
                 qPrintable(QString::number(meanDifference(shown, expected))));
    }

    void profileChunksMustBeWholeAndInOrder_data()
    {
        QTest::addColumn<QByteArray>("markers");
        QTest::addColumn<bool>("accepted");
        const QByteArray profile = QColorSpace(QColorSpace::DisplayP3).iccProfile();
        const QByteArray first = profile.left(200), rest = profile.mid(200);
        const auto row = [](const char* tag, const QByteArray& markers, bool accepted) {
            QTest::newRow(tag) << markers << accepted;
        };
        row("one", icc(1, 1, profile), true);
        row("two", icc(1, 2, first) + icc(2, 2, rest), true);
        row("after-other-app2", app2("MPF") + icc(1, 1, profile), true);
        QByteArray others;
        for (int marker = 0; marker < 40; ++marker) {
            others += app2(QByteArray(marker * 37 % 200, char('a' + marker % 26)));
        }
        row("between-many-other-app2", icc(1, 2, first) + others + icc(2, 2, rest), true);
        row("eleven-bytes-like-icc", app2("ICC_PROFIL") + icc(1, 1, profile), true);
        row("swapped", icc(2, 2, rest) + icc(1, 2, first), false);
        row("missing-last", icc(1, 2, first), false);
        row("missing-first", icc(2, 2, rest), false);
        row("repeated", icc(1, 2, first) + icc(1, 2, rest), false);
        row("different-counts", icc(1, 2, first) + icc(2, 3, rest), false);
        row("extra", icc(1, 1, profile) + icc(2, 1, rest), false);
        row("last-count-fits", icc(1, 3, first) + icc(2, 2, rest), false);
        row("zero-then-fitting-count", icc(1, 0, first) + icc(2, 2, rest), false);
        row("whole-but-announces-more", icc(1, 2, profile), false);
        row("zero-count", icc(1, 0, profile), false);
        row("zero-sequence", icc(0, 1, profile), false);
        row("empty", icc(1, 1, {}), false);
        row("garbage", icc(1, 1, QByteArray(600, 'x')), false);
        row("truncated-profile", icc(1, 1, profile.left(profile.size() / 2)), false);
        // The profile itself is valid: only its size refuses the second one.
        const auto padded = [&profile](int parts) {
            QByteArray markers = icc(1, parts, profile + QByteArray(60000, '\0'));
            for (int part = 2; part <= parts; ++part) {
                markers += icc(part, parts, QByteArray(60000, '\0'));
            }
            return markers;
        };
        const bool paddingIsValid =
            QColorSpace::fromIccProfile(profile + QByteArray(60000, '\0')).isValid();
        row("padded", padded(3), paddingIsValid);
        row("too-large", padded(80), false);
    }

    void profileChunksMustBeWholeAndInOrder()
    {
        QFETCH(QByteArray, markers);
        QFETCH(bool, accepted);
        QTemporaryDir temporary;
        const QString path = temporary.filePath("chunks.jpg");
        QByteArray bytes = photo(QColorSpace());
        bytes.insert(2, markers);
        QVERIFY(write(path, bytes));
        std::atomic_bool cancelled = false;
        const QImage early =
            Licasa::readEarlyProgressiveJpegPreview(path, QSize(320, 240), 1'000'000, &cancelled);
        QCOMPARE(!early.isNull(), accepted);
        if (accepted) {
            QVERIFY(early.colorSpace() == QImageReader(path).read().colorSpace());
        }
    }

    // APP2 data is bounded while the header is parsed: unrelated APP2 markers are not kept and a
    // profile stops growing at its 4 MiB allowance. The rise of the peak resident size during the
    // read is measured in a fresh process.
    void app2StorageIsBoundedWhileParsing_data()
    {
        QTest::addColumn<QByteArray>("markers");
        QTest::addColumn<int>("accepted");
        const QByteArray profile = QColorSpace(QColorSpace::DisplayP3).iccProfile();
        QByteArray unrelated;
        for (int marker = 0; marker < 500; ++marker) {
            unrelated += app2(QByteArray(65000, 'u'));
        }
        QTest::newRow("32-mib-other-app2") << unrelated + icc(1, 1, profile) << 1;
        QByteArray oversized = icc(1, 250, profile + QByteArray(64000, '\0'));
        for (int part = 2; part <= 250; ++part) {
            oversized += icc(part, 250, QByteArray(65000, '\0'));
        }
        QTest::newRow("16-mib-profile") << oversized << 0;
        // Exactly the allowance: accepted when the padded profile is valid.
        constexpr int allowance = 4 * 1024 * 1024;
        const QByteArray atLimit = profile + QByteArray(allowance - profile.size(), '\0');
        QByteArray limit;
        const int parts = (allowance + 65518) / 65519;
        for (int part = 0; part < parts; ++part) {
            limit += icc(part + 1, parts, atLimit.mid(qsizetype(part) * 65519, 65519));
        }
        QTest::newRow("at-the-allowance")
            << limit << (QColorSpace::fromIccProfile(atLimit).isValid() ? 1 : 0);
        QTest::newRow("one-byte-over") << limit + icc(parts + 1, parts, QByteArray(1, '\0')) << 0;
    }

    void app2StorageIsBoundedWhileParsing()
    {
        QFETCH(QByteArray, markers);
        QFETCH(int, accepted);
        if (statusKiB("VmHWM:") < 0) {
            QSKIP("Needs /proc/self/status");
        }
        QTemporaryDir temporary;
        const QString path = temporary.filePath("app2.jpg");
        QByteArray bytes = photo(QColorSpace());
        bytes.insert(2, markers);
        QVERIFY(write(path, bytes));
        QProcess child;
        child.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--app2-peak"), path});
        QVERIFY(child.waitForFinished(20000));
        const QByteArray output = child.readAllStandardOutput();
        if (output.startsWith("unsupported")) {
            QSKIP("The peak resident size cannot be reset here");
        }
        const QList<QByteArray> fields = output.trimmed().split(' ');
        QCOMPARE(fields.size(), 2);
        const qint64 peak = fields[0].mid(9).toLongLong();
        QCOMPARE(fields[1], QByteArray("preview=") + QByteArray::number(accepted));
        qInfo("peak rose %lld KiB for %lld bytes of APP2", peak, qint64(markers.size()));
        if (sanitizedAllocator) {
            return;
        }
        // The profile allowance plus the 640 x 480 decode, far below the APP2 data in the file.
        QVERIFY2(peak < 10 * 1024, qPrintable(QStringLiteral("peak rose %1 KiB for %2 MiB of APP2")
                                                  .arg(peak)
                                                  .arg(markers.size() / (1024 * 1024))));
    }

    // A file that ends inside a profile part leaves the photo to Qt.
    void aTruncatedProfilePartUsesQt()
    {
        QTemporaryDir temporary;
        const QString path = temporary.filePath("cut.jpg");
        const QByteArray part = icc(1, 1, QColorSpace(QColorSpace::DisplayP3).iccProfile());
        QVERIFY(write(path, QByteArray::fromHex("ffd8") + part.left(part.size() / 2)));
        std::atomic_bool cancelled = false;
        QVERIFY(
            Licasa::readEarlyProgressiveJpegPreview(path, QSize(320, 240), 1'000'000, &cancelled)
                .isNull());
    }

    void greyPhotosWithAProfileUseQt()
    {
        QTemporaryDir temporary;
        const QString path = temporary.filePath("grey.jpg");
        QByteArray bytes = photo(QColorSpace(), true);
        std::atomic_bool cancelled = false;
        QVERIFY(write(path, bytes));
        QVERIFY(
            !Licasa::readEarlyProgressiveJpegPreview(path, QSize(320, 240), 1'000'000, &cancelled)
                 .isNull());
        bytes.insert(2, icc(1, 1, QColorSpace(QColorSpace::DisplayP3).iccProfile()));
        QVERIFY(write(path, bytes));
        QVERIFY(
            Licasa::readEarlyProgressiveJpegPreview(path, QSize(320, 240), 1'000'000, &cancelled)
                .isNull());
    }

    void profiledAndTruncatedFilesUseQt()
    {
        QFile original(fixture("progressive.jpeg"));
        QVERIFY(original.open(QIODevice::ReadOnly));
        const QByteArray bytes = original.readAll();
        QVERIFY(bytes.startsWith(QByteArray::fromHex("ffd8")));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const auto writeSample = [&temporary](const QString& name, const QByteArray& data) {
            const QString path = temporary.filePath(name);
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size()) {
                return QString();
            }
            return path;
        };
        QByteArray profiled = bytes;
        profiled.insert(2, QByteArray::fromHex("ffe2000e") + QByteArray("ICC_PROFILE\0", 12));
        const QString profiledPath = writeSample(QStringLiteral("profiled.jpg"), profiled);
        const QString truncatedPath =
            writeSample(QStringLiteral("truncated.jpg"), bytes.left(bytes.size() / 4));
        QVERIFY(!profiledPath.isEmpty());
        QVERIFY(!truncatedPath.isEmpty());
        std::atomic_bool cancelled = false;
        for (const QString& path : {profiledPath, truncatedPath}) {
            QVERIFY(Licasa::readEarlyProgressiveJpegPreview(path, QSize(320, 180), 1000 * 1000,
                                                            &cancelled)
                        .isNull());
        }
    }
};

int main(int argc, char** argv)
{
    if (argc == 3 && std::strcmp(argv[1], "--app2-peak") == 0) {
        return measurePeak(argv[2]);
    }
    QGuiApplication application(argc, argv);
    ProgressiveJpegPreviewTest test;
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&test, argc, argv);
}
#include "tst_progressive_jpeg_preview.moc"
