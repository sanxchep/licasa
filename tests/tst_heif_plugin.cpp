#include "app/application_settings.h"
#include "export/image_save_service.h"
#include "imaging/async_image_provider.h"
#include "imaging/codec_plugins.h"
#include "imaging/image_animation.h"
#include "imaging/image_decode_contract.h"
#include "imaging/image_resource_policy.h"

#include <QBuffer>
#include <QColorSpace>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImageReader>
#include <QQuickImageProvider>
#include <QQuickTextureFactory>
#include <QRandomGenerator>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>
#include <algorithm>
#include <atomic>
#include <libheif/heif.h>
#include <memory>
#include <optional>

namespace Contract = Licasa::ImageDecodeContract;
namespace {
constexpr int pinnedSequenceLastFrame = 119; // SDWebImage fixture contains 120 samples.
QString fixture(const char* name)
{
    return QStringLiteral(LICASA_SOURCE_DIR "/tests/test-assets/modern/heif/") +
           QString::fromLatin1(name);
}
QByteArray contents(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return file.readAll();
}
QString codecError(QImageReader& reader)
{
    return reader.device()->property(Contract::errorProperty).toString();
}

QString sequenceFixture()
{
#ifdef LICASA_HEIF_SEQUENCE_FIXTURE
    return QStringLiteral(LICASA_HEIF_SEQUENCE_FIXTURE);
#else
    return {};
#endif
}

QString requireSequenceFixture()
{
    const QString path = sequenceFixture();
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        return {};
    }
    return path;
}

struct AnimationViewer {
    Licasa::ViewerPreferences preferences;
    Licasa::ImageResourcePolicy policy{preferences};
    std::unique_ptr<Licasa::AsyncImageProvider> pool{new Licasa::AsyncImageProvider(policy)};
    std::unique_ptr<Licasa::ImageAnimationService> service{
        new Licasa::ImageAnimationService(policy, *pool)};
    std::unique_ptr<QQuickImageProvider> frames{service->createFrameProvider()};
    std::unique_ptr<QObject> owner{new QObject};
    Licasa::ImageAnimation* animation =
        qobject_cast<Licasa::ImageAnimation*>(service->createController(owner.get()));

    ~AnimationViewer() { owner.reset(); }

    QImage frame() const
    {
        QSize size;
        return frames->requestImage(animation->frameSource().path().mid(1), &size, {});
    }
};

// Independent reference: libheif's complete-image assembly/transform path.
// This only reads the small fixtures, never the 48 MP stress image.
QImage referenceDecode(const QString& path, bool icc = false)
{
    if (heif_init(nullptr).code != heif_error_Ok) {
        return {};
    }
    QImage result;
    auto* context = heif_context_alloc();
    heif_image_handle* handle = nullptr;
    heif_image* image = nullptr;
    auto* options = heif_decoding_options_alloc();
    options->strict_decoding = 1;
    options->num_codec_threads = 1;
    options->convert_hdr_to_8bit = 1;
    options->output_image_nclx_profile_passthrough = icc;
    heif_context_set_max_decoding_threads(context, 0);
    if (heif_context_read_from_file(context, path.toLocal8Bit().constData(), nullptr).code ==
            heif_error_Ok &&
        heif_context_get_primary_image_handle(context, &handle).code == heif_error_Ok &&
        heif_decode_image(handle, &image, heif_colorspace_RGB, heif_chroma_interleaved_RGBA,
                          options)
                .code == heif_error_Ok) {
        int stride;
        const auto* plane = heif_image_get_plane_readonly(image, heif_channel_interleaved, &stride);
        result = QImage(plane, heif_image_handle_get_width(handle),
                        heif_image_handle_get_height(handle), stride, QImage::Format_RGBA8888)
                     .copy();
        result.setColorSpace(QColorSpace::SRgb);
        if (icc) {
            QByteArray profile(qsizetype(heif_image_handle_get_raw_color_profile_size(handle)),
                               Qt::Uninitialized);
            if (heif_image_handle_get_raw_color_profile(handle, profile.data()).code ==
                heif_error_Ok) {
                result.setColorSpace(QColorSpace::fromIccProfile(profile));
                result.convertToColorSpace(QColorSpace::SRgb);
            }
        }
    }
    if (image) {
        heif_image_release(image);
    }
    if (handle) {
        heif_image_handle_release(handle);
    }
    heif_decoding_options_free(options);
    heif_context_free(context);
    heif_deinit();
    return result;
}
} // namespace

class HeifPluginTest final : public QObject {
    Q_OBJECT
  private slots:
    void rejectedCompressedUnitReportsItsActualError_data()
    {
        QTest::addColumn<quint32>("nalSize");
        QTest::addColumn<QString>("expectedError");
        // libheif checks the unit sizes before any decoder sees them.
        const QString size = QStringLiteral("NAL unit size is invalid");
        QTest::newRow("empty") << quint32(0) << size;
        QTest::newRow("signed-input-overflow") << quint32(0x80000000) << size;
        QTest::newRow("maximum-unsigned-length") << quint32(0xffffffff) << size;
        QTest::newRow("shorter-than-its-header")
            << quint32(1) << QStringLiteral("NAL header is truncated");
    }

    void rejectedCompressedUnitReportsItsActualError()
    {
        QFETCH(quint32, nalSize);
        QFETCH(QString, expectedError);
        QByteArray bytes = contents(fixture("with-alpha-512x512.heic"));
        QVERIFY(!bytes.isEmpty());
        qsizetype payload = -1;
        for (qsizetype offset = 0; offset <= bytes.size() - 8;) {
            const quint32 length = qFromBigEndian<quint32>(bytes.constData() + offset);
            QVERIFY(length >= 8 && quint64(length) <= quint64(bytes.size() - offset));
            if (bytes.mid(offset + 4, 4) == "mdat") {
                payload = offset + 8;
                break;
            }
            offset += length;
        }
        QVERIFY(payload >= 0 && payload <= bytes.size() - 4);
        const quint32 originalLength = qFromBigEndian<quint32>(bytes.constData() + payload);
        QVERIFY(originalLength >= 2 &&
                quint64(originalLength) <= quint64(bytes.size() - payload - 4));
        // Keep a valid container but reject its encoded NAL at input. The
        // native input rejection must survive the libheif/plugin boundary.
        qToBigEndian<quint32>(nalSize, bytes.data() + payload);
        if (nalSize == 1) {
            // The rest of the original unit follows as one of its own.
            QVERIFY(originalLength > 5);
            qToBigEndian<quint32>(originalLength - 5, bytes.data() + payload + 5);
        }
        QBuffer buffer(&bytes);
        QVERIFY(buffer.open(QIODevice::ReadOnly));
        QImageReader reader(&buffer, "heic");
        Contract::configure(reader, policy_->maximumImagePixels());
        QVERIFY(reader.canRead());
        QVERIFY(reader.read().isNull());
        QVERIFY2(codecError(reader).contains(expectedError, Qt::CaseInsensitive),
                 qPrintable(codecError(reader)));
    }

    void previewHandoffHonorsItsByteLimit()
    {
        QImageReader reader(fixture("grid-48mp.heic"));
        Contract::configure(reader, 100'000'000);
        reader.device()->setProperty(Contract::retainFullBaseProperty, true);
        reader.device()->setProperty(Contract::fullBaseByteLimitProperty,
                                     QVariant::fromValue(quint64(1024)));
        reader.setScaledSize(QSize(640, 480));
        const QImage preview = reader.read();
        QVERIFY2(!preview.isNull(), qPrintable(codecError(reader)));
        QVERIFY(!reader.device()->property(Contract::decodedFullBaseProperty).isValid());
        QImageReader reference(fixture("grid-48mp.heic"));
        Contract::configure(reference, 100'000'000);
        reference.setScaledSize(QSize(640, 480));
        QCOMPARE(preview, reference.read());
    }

    void initTestCase()
    {
        QVERIFY(settings_.isValid());
        QCoreApplication::setOrganizationName("LicasaTests");
        QCoreApplication::setApplicationName("HeifPluginTests");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_.path());
        preferences_ = std::make_unique<Licasa::ViewerPreferences>();
        preferences_->setMaximumImageMegapixels(25);
        policy_ = std::make_unique<Licasa::ImageResourcePolicy>(*preferences_);
    }

    // Four threads halve the time of an HD photo (2 MP) at about the same memory; every
    // worker from 4 MP as before; below 1 MP the threads save a millisecond or two.
    void codecThreadsFromOneMegapixel_data()
    {
        QTest::addColumn<QSize>("size");
        QTest::addColumn<int>("workers");
        QTest::addColumn<int>("threads");
        QTest::newRow("hd") << QSize(1920, 1080) << 20 << 4;
        QTest::newRow("one-megapixel") << QSize(1000, 1000) << 8 << 4;
        QTest::newRow("just-below") << QSize(1000, 999) << 8 << 1;
        QTest::newRow("icon") << QSize(512, 512) << 20 << 1;
        QTest::newRow("just-below-four") << QSize(2000, 1999) << 20 << 4;
        QTest::newRow("four-megapixels") << QSize(2000, 2000) << 20 << 20;
        QTest::newRow("large") << QSize(8000, 6000) << 20 << 20;
        QTest::newRow("two-workers") << QSize(1920, 1080) << 2 << 2;
        QTest::newRow("no-worker") << QSize(1920, 1080) << 0 << 1;
        QTest::newRow("no-worker-large") << QSize(8000, 6000) << 0 << 1;
        QTest::newRow("empty") << QSize() << 20 << 1;
        QTest::newRow("negative") << QSize(-2000, -2000) << 20 << 1;
        QTest::newRow("largest") << QSize(65535, 65535) << 6 << 6;
    }

    void codecThreadsFromOneMegapixel()
    {
        QFETCH(QSize, size);
        QFETCH(int, workers);
        QFETCH(int, threads);
        QCOMPARE(Contract::heifCodecThreads(size, workers), threads);
    }

    void gridPreviewMatchesAcrossWorkerCounts()
    {
        const QByteArray previous = qgetenv("LICASA_HEIF_DECODE_WORKERS");
        const bool wasSet = qEnvironmentVariableIsSet("LICASA_HEIF_DECODE_WORKERS");
        const auto restore = qScopeGuard([&] {
            if (wasSet) {
                qputenv("LICASA_HEIF_DECODE_WORKERS", previous);
            } else {
                qunsetenv("LICASA_HEIF_DECODE_WORKERS");
            }
        });
        const auto decode = [&](const char* workers, quint64 budget) {
            qputenv("LICASA_HEIF_DECODE_WORKERS", workers);
            QImageReader reader(fixture("grid-48mp.heic"));
            Contract::configure(reader, budget);
            reader.setScaledSize(QSize(1200, 900));
            return reader.read();
        };
        const QImage serial = decode("0", 100'000'000);
        QVERIFY(!serial.isNull());
        const QImage parallel = decode("20", 100'000'000);
        QVERIFY(!parallel.isNull());
        QCOMPARE(parallel, serial);
        const QImage boundedParallel = decode("20", 2'400'000);
        QVERIFY(!boundedParallel.isNull());
        QCOMPARE(boundedParallel, serial);
    }

    void consecutiveScaledAndFullGridReadsKeepMemoryLimits()
    {
        const QByteArray previous = qgetenv("LICASA_HEIF_DECODE_WORKERS");
        const bool wasSet = qEnvironmentVariableIsSet("LICASA_HEIF_DECODE_WORKERS");
        const auto restore = qScopeGuard([&] {
            if (wasSet) {
                qputenv("LICASA_HEIF_DECODE_WORKERS", previous);
            } else {
                qunsetenv("LICASA_HEIF_DECODE_WORKERS");
            }
        });
        qputenv("LICASA_HEIF_DECODE_WORKERS", "20");
        // Full and scaled requests run consecutively in the viewer. Let tile
        // producers finish ahead of the painter, then reuse their contexts'
        // allocator addresses in the next request. Limits must remain active.
        for (int cycle = 0; cycle < 6; ++cycle) {
            QImageReader reader(fixture("grid-48mp.heic"));
            Contract::configure(reader, 100'000'000);
            const QSize target = cycle % 2 == 0 ? QSize(1200, 900) : QSize(8000, 6000);
            reader.setScaledSize(target);
            const QImage image = reader.read();
            QVERIFY2(!image.isNull(), qPrintable(codecError(reader) + reader.errorString()));
            QCOMPARE(image.size(), target);
            QVERIFY(reader.text("Backend").contains("1.23.7"));
        }
    }

    void pinnedLibheifVersion()
    {
        // The sequence preflight deliberately requires the security-maintenance
        // pin, not merely an ABI-compatible older libheif from another prefix.
        QCOMPARE(QString::fromLatin1(heif_get_version()), QStringLiteral("1.23.7"));
    }

    void sequenceMetadataAndFrames()
    {
        const QString path = requireSequenceFixture();
        if (path.isEmpty()) {
            QSKIP("HEIF sequence fixture is undefined or missing; current CMake does not wire it");
        }

        QImageReader reader(path);
        Contract::configure(reader, policy_->maximumImagePixels());
        QVERIFY2(reader.canRead(), qPrintable(codecError(reader)));
        QVERIFY(reader.supportsAnimation());
        QVERIFY(reader.supportsOption(QImageIOHandler::Animation));
        const QSize native = reader.size();
        QVERIFY(native.width() > 0 && native.height() > 0);
        QVERIFY(Contract::allows(native, policy_->maximumImagePixels()));
        QCOMPARE(reader.imageCount(), 0); // libheif exposes no cheap sample-count API.
        QCOMPARE(reader.loopCount(), 0);  // The pinned fixture plays once.
        QVERIFY(!reader.device()->property("_licasaNativeRasterPixels").isValid());

        QImage first;
        int firstDelay = 0;
        for (int frame = 0; frame < 3; ++frame) {
            const QImage image = reader.read();
            QVERIFY2(!image.isNull(), qPrintable(codecError(reader)));
            QCOMPARE(image.size(), native);
            QCOMPARE(reader.currentImageNumber(), frame);
            QVERIFY(reader.nextImageDelay() >= 10 && reader.nextImageDelay() <= 60000);
            QCOMPARE(reader.device()->property("_licasaNativeRasterPixels").toULongLong(),
                     quint64(native.width()) * quint64(native.height()));
            if (frame == 0) {
                first = image;
                firstDelay = reader.nextImageDelay();
            }
        }
        QVERIFY(firstDelay > 0);
        QVERIFY(!first.isNull());

        // Qualify the pinned fixture's final sample as well. Besides covering
        // long forward traversal, this gives the hostile truncation test below
        // a known frame that must exist in the complete container.
        QVERIFY(reader.jumpToImage(pinnedSequenceLastFrame));
        const QImage last = reader.read();
        QVERIFY2(!last.isNull(), qPrintable(codecError(reader)));
        QCOMPARE(last.size(), native);
        QCOMPARE(reader.currentImageNumber(), pinnedSequenceLastFrame);
    }

    void sequenceBackwardSeekRebuildsDecoder()
    {
        const QString path = requireSequenceFixture();
        if (path.isEmpty()) {
            QSKIP("HEIF sequence fixture is undefined or missing; current CMake does not wire it");
        }

        QImageReader reader(path);
        Contract::configure(reader, policy_->maximumImagePixels());
        const QImage first = reader.read();
        QVERIFY2(!first.isNull(), qPrintable(codecError(reader)));
        QVERIFY2(!reader.read().isNull(), qPrintable(codecError(reader)));
        QCOMPARE(reader.currentImageNumber(), 1);

        QVERIFY(reader.jumpToImage(3));
        const QImage fourth = reader.read();
        QVERIFY2(!fourth.isNull(), qPrintable(codecError(reader)));
        QCOMPARE(reader.currentImageNumber(), 3);

        // libheif's sequence cursor has no public random-access sample API.
        // Backward access must rebuild the context and replay bounded frames.
        QVERIFY(reader.jumpToImage(0));
        const QImage firstAgain = reader.read();
        QVERIFY2(!firstAgain.isNull(), qPrintable(codecError(reader)));
        QCOMPARE(reader.currentImageNumber(), 0);
        QCOMPARE(firstAgain, first);

        QVERIFY(reader.jumpToImage(2));
        QVERIFY2(!reader.read().isNull(), qPrintable(codecError(reader)));
        QCOMPARE(reader.currentImageNumber(), 2);
    }

    void sequencePolicyAndCancellation()
    {
        const QString path = requireSequenceFixture();
        if (path.isEmpty()) {
            QSKIP("HEIF sequence fixture is undefined or missing; current CMake does not wire it");
        }

        QImageReader metadata(path);
        Contract::configure(metadata, policy_->maximumImagePixels());
        const QSize native = metadata.size();
        QVERIFY(!native.isEmpty());

        QImageReader limited(path);
        Contract::configure(limited, 1);
        QCOMPARE(limited.size(), native);
        QVERIFY(limited.read().isNull());
        QVERIFY(codecError(limited).contains("limit", Qt::CaseInsensitive));
        QVERIFY(!limited.device()->property("_licasaNativeRasterPixels").isValid());

        std::atomic_bool stop{true};
        QImageReader cancelled(path);
        Contract::configure(cancelled, policy_->maximumImagePixels(), &stop);
        QVERIFY(cancelled.read().isNull());
        QVERIFY(!cancelled.device()->property("_licasaNativeRasterPixels").isValid());
    }

    void malformedSequenceFailsSafely()
    {
        const QString path = requireSequenceFixture();
        if (path.isEmpty()) {
            QSKIP("HEIF sequence fixture is undefined or missing; current CMake does not wire it");
        }
        const QByteArray valid = contents(path);
        QVERIFY(valid.size() > 1024);

        const qsizetype metadataLengths[] = {16, 64, 256, 1024};
        for (const qsizetype length : metadataLengths) {
            QByteArray truncated = valid.left(length);
            QBuffer buffer(&truncated);
            QVERIFY(buffer.open(QIODevice::ReadOnly));
            QImageReader reader(&buffer, "heics");
            Contract::configure(reader, policy_->maximumImagePixels());
            QVERIFY2(reader.read().isNull(),
                     qPrintable(QString("accepted HEIF sequence truncation at %1").arg(length)));
            QVERIFY(!buffer.property("_licasaNativeRasterPixels").isValid());
        }

        // Half of this pinned file still contains a complete first sample, so
        // decoding only frame 0 is not a valid truncation check. Force traversal
        // to the known final sample; missing media data must fail safely before
        // a raster for that frame is published.
        QByteArray truncated = valid.left(valid.size() / 2);
        QBuffer buffer(&truncated);
        QVERIFY(buffer.open(QIODevice::ReadOnly));
        QImageReader reader(&buffer, "heics");
        Contract::configure(reader, policy_->maximumImagePixels());
        if (reader.jumpToImage(pinnedSequenceLastFrame)) {
            QVERIFY2(reader.read().isNull(),
                     qPrintable(QString("accepted half-truncated HEIF sequence through frame %1")
                                    .arg(pinnedSequenceLastFrame)));
        } else {
            // Metadata-level rejection is equally valid, but must not publish pixels.
            QVERIFY(reader.read().isNull());
        }
        QVERIFY(!buffer.property("_licasaNativeRasterPixels").isValid());
    }

    void sequenceGenericAnimationIntegration()
    {
        const QString path = requireSequenceFixture();
        if (path.isEmpty()) {
            QSKIP("HEIF sequence fixture is undefined or missing; current CMake does not wire it");
        }

        AnimationViewer viewer;
        QVERIFY(viewer.animation);
        viewer.animation->setSource(QUrl::fromLocalFile(path));
        viewer.animation->setPlaying(false);
        viewer.animation->setActive(true);

        QTRY_COMPARE_WITH_TIMEOUT(viewer.animation->currentFrame(), 0, 15000);
        QVERIFY2(viewer.animation->error().isEmpty(), qPrintable(viewer.animation->error()));
        const QImage first = viewer.frame();
        QVERIFY(!first.isNull());

        viewer.animation->seekFrame(3);
        QTRY_COMPARE_WITH_TIMEOUT(viewer.animation->currentFrame(), 3, 15000);
        QVERIFY2(viewer.animation->error().isEmpty(), qPrintable(viewer.animation->error()));
        QVERIFY(!viewer.frame().isNull());

        viewer.animation->seekFrame(0);
        QTRY_COMPARE_WITH_TIMEOUT(viewer.animation->currentFrame(), 0, 15000);
        QVERIFY2(viewer.animation->error().isEmpty(), qPrintable(viewer.animation->error()));
        QCOMPARE(viewer.frame(), first);
        viewer.animation->setActive(false);
    }

#ifdef LICASA_HEIC_MOTION_FIXTURE
    void xmpMetadataBridgeIsMetadataOnly()
    {
        QImageReader reader(QStringLiteral(LICASA_HEIC_MOTION_FIXTURE));
        Contract::configure(reader, policy_->maximumImagePixels());
        QVERIFY(reader.device());
        reader.device()->setProperty(Contract::appleLivePhotoExifProbeProperty, true);
        QVERIFY2(reader.canRead(), qPrintable(codecError(reader)));
        QVERIFY(!reader.device()->property("_licasaNativeRasterPixels").isValid());
        const QString bridgeError = reader.text(QStringLiteral("LicasaXmpError"));
        QVERIFY2(bridgeError.isEmpty(), qPrintable(bridgeError));
        const QByteArray encoded = reader.text(QStringLiteral("LicasaXmpBase64")).toLatin1();
        QVERIFY(!encoded.isEmpty());
        const QByteArray xmp = QByteArray::fromBase64(encoded);
        QCOMPARE(xmp.toBase64(), encoded);
        QVERIFY(xmp.size() <= 1024 * 1024);
        QVERIFY(xmp.contains("MotionPhoto"));
        const QString exifError = reader.text(QStringLiteral("LicasaHeifExifError"));
        QVERIFY2(exifError.isEmpty(), qPrintable(exifError));
        const QByteArray exifEncoded =
            reader.text(QStringLiteral("LicasaHeifExifBase64")).toLatin1();
        if (!exifEncoded.isEmpty()) {
            const QByteArray exif = QByteArray::fromBase64(exifEncoded);
            QCOMPARE(exif.toBase64(), exifEncoded);
            QVERIFY(exif.size() >= 4);
            QVERIFY(exif.size() <= 1024 * 1024 + 4);
        }
        QVERIFY(!reader.device()->property("_licasaNativeRasterPixels").isValid());
    }
#endif

    void metadataDoesNotRasterize()
    {
        QImageReader reader(fixture("grid-48mp.heic"));
        Contract::configure(reader, policy_->maximumImagePixels());
        QVERIFY(reader.canRead());
        QCOMPARE(reader.size(), QSize(8000, 6000));
        QCOMPARE(reader.imageCount(), 1);
        QVERIFY(!reader.supportsAnimation());
        QVERIFY(reader.supportsOption(QImageIOHandler::ScaledSize));
        QVERIFY(!reader.device()->property("_licasaNativeRasterPixels").isValid());
        // It is safe to report dimensions even when the primary exceeds the
        // selected admission limit. Full decode must still fail before pixels.
        QVERIFY(reader.read().isNull());
        QVERIFY(codecError(reader).contains("limit"));
        QVERIFY(!reader.device()->property("_licasaNativeRasterPixels").isValid());
    }

    void oversizedGridUsesSmallTiles()
    {
        QImageReader reader(fixture("grid-48mp.heic"));
        Contract::configure(reader, policy_->maximumImagePixels());
        reader.setScaledSize(QSize(1200, 900));
        const QImage image = reader.read();
        QVERIFY2(!image.isNull(), qPrintable(codecError(reader)));
        QCOMPARE(image.size(), QSize(1200, 900));
        QVERIFY(reader.text("PreviewPath").contains("streamed grid tiles"));
        QCOMPARE(reader.device()->property("_licasaNativeRasterPixels").toULongLong(),
                 quint64(512 * 512));
        for (int y = 5; y < image.height(); y += 31) {
            for (int x = 5; x < image.width(); x += 31) {
                const auto color = image.pixelColor(x, y);
                QVERIFY(qAbs(color.red() - (20 + x * 210 / 1200)) < 9);
                QVERIFY(qAbs(color.green() - (20 + y * 210 / 900)) < 9);
                QCOMPARE(color.alpha(), 255);
            }
        }
    }

    void embeddedPreviewAvoidsPrimaryRaster()
    {
        QImageReader reader(fixture("grid-48mp-preview.heic"));
        Contract::configure(reader, policy_->maximumImagePixels());
        reader.device()->setProperty(Contract::retainFullBaseProperty, true);
        reader.setScaledSize(QSize(1200, 900));
        const auto image = reader.read();
        QVERIFY2(!image.isNull(), qPrintable(codecError(reader)));
        QCOMPARE(image.size(), QSize(1200, 900));
        QVERIFY(reader.text("PreviewPath").contains("embedded thumbnail"));
        QCOMPARE(reader.device()->property(Contract::embeddedPreviewSizeProperty).toSize(),
                 QSize(1600, 1200));
        QCOMPARE(reader.device()->property("_licasaNativeRasterPixels").toULongLong(),
                 quint64(1600 * 1200));
        QVERIFY(!reader.device()->property(Contract::decodedFullBaseProperty).isValid());
    }

    void nearSizeThumbnailHasBoundedExpansion_data()
    {
        QTest::addColumn<QSize>("target");
        QTest::addColumn<bool>("usesThumbnail");
        QTest::newRow("near-viewport") << QSize(1608, 1206) << true;
        QTest::newRow("one-percent-boundary") << QSize(1616, 1212) << true;
        QTest::newRow("outside-expansion-budget") << QSize(1617, 1213) << false;
    }

    void nearSizeThumbnailHasBoundedExpansion()
    {
        QFETCH(QSize, target);
        QFETCH(bool, usesThumbnail);
        QImageReader reader(fixture("grid-48mp-preview.heic"));
        Contract::configure(reader, 2'000'000);
        reader.device()->setProperty(Contract::retainFullBaseProperty, true);
        reader.setScaledSize(target);
        const auto image = reader.read();
        QVERIFY2(!image.isNull(), qPrintable(codecError(reader)));
        QCOMPARE(image.size(), target);
        QCOMPARE(reader.text("PreviewPath").contains("embedded thumbnail"), usesThumbnail);
        QCOMPARE(reader.device()->property("_licasaNativeRasterPixels").toULongLong(),
                 usesThumbnail ? quint64(1600 * 1200) : quint64(512 * 512));
        QVERIFY(!reader.device()->property(Contract::decodedFullBaseProperty).isValid());
    }

    void nearbyCacheUsesBoundedHeifPreviews()
    {
        Licasa::AsyncImageProvider provider(*policy_);
        const QUrl withThumbnail = QUrl::fromLocalFile(fixture("grid-48mp-preview.heic"));
        provider.prepareNearbyPreviews({withThumbnail}, QSize(1200, 900), 8192);
        QTRY_VERIFY_WITH_TIMEOUT(provider.hasNearbyPreview(withThumbnail), 5000);
        QCOMPARE(provider.nearbyPreviewCount(), qsizetype(1));
        QVERIFY(provider.nearbyPreviewBytes() <= 8 * 1024 * 1024);

        const QUrl withoutThumbnail = QUrl::fromLocalFile(fixture("single-48mp.heic"));
        provider.prepareNearbyPreviews({withoutThumbnail}, QSize(1200, 900), 8192);
        provider.waitForPendingWork();
        QVERIFY(!provider.hasNearbyPreview(withoutThumbnail));

        const QUrl tiled = QUrl::fromLocalFile(fixture("grid-48mp.heic"));
        provider.prepareNearbyPreviews({tiled}, QSize(1200, 900), 8192);
        QTRY_VERIFY_WITH_TIMEOUT(provider.hasNearbyPreview(tiled), 5000);
        QCOMPARE(provider.nearbyPreviewCount(), qsizetype(1));
        QVERIFY(provider.nearbyPreviewBytes() <= 8 * 1024 * 1024);
    }

    void singleCodedImageUsesAuthoritativePixelLimit()
    {
        QImageReader preview(fixture("single-48mp.heic"));
        Contract::configure(preview, policy_->maximumImagePixels());
        preview.device()->setProperty(Contract::retainFullBaseProperty, true);
        QCOMPARE(preview.size(), QSize(8000, 6000));
        preview.setScaledSize(QSize(1200, 900));
        QVERIFY(preview.read().isNull());
        QVERIFY(codecError(preview).contains("limit"));
        QVERIFY(!preview.device()->property("_licasaNativeRasterPixels").isValid());
        QVERIFY(!preview.device()->property(Contract::decodedFullBaseProperty).isValid());
        QImageReader full(fixture("single-48mp.heic"));
        Contract::configure(full, policy_->maximumImagePixels());
        QVERIFY(full.read().isNull()); // 48 MP still exceeds the selected 25 MP.
        QVERIFY(!full.device()->property("_licasaNativeRasterPixels").isValid());

        // User's explicit preference: decode automatically when the full
        // working raster fits the selected policy, even without a fast path.
        preferences_->setMaximumImageMegapixels(100);
        {
            QImageReader admitted(fixture("single-48mp.heic"));
            Contract::configure(admitted, policy_->maximumImagePixels());
            admitted.device()->setProperty(Contract::retainFullBaseProperty, true);
            admitted.setScaledSize(QSize(1200, 900));
            const QImage result = admitted.read();
            preferences_->setMaximumImageMegapixels(25);
            QVERIFY2(!result.isNull(), qPrintable(codecError(admitted)));
            QCOMPARE(result.size(), QSize(1200, 900));
            QCOMPARE(admitted.device()->property("_licasaNativeRasterPixels").toULongLong(),
                     quint64(48'000'000));
            const QImage fullBase =
                admitted.device()->property(Contract::decodedFullBaseProperty).value<QImage>();
            QVERIFY(!fullBase.isNull());
            const QImage reference =
                fullBase.scaled(result.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            int largestDifference = 0;
            for (int y = 0; y < result.height(); ++y) {
                const uchar* actual = result.constScanLine(y);
                const uchar* expected = reference.constScanLine(y);
                for (int x = 0; x < result.width() * 4; ++x) {
                    largestDifference =
                        std::max(largestDifference, qAbs(int(actual[x]) - int(expected[x])));
                }
            }
            QVERIFY(largestDifference <= 1);
        }
    }

    void matchesNativeAssembly_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QSize>("expectedSize");
        QTest::addColumn<bool>("icc");
        QTest::newRow("rotation and edge crop") << "grid-rotated.heic" << QSize(700, 1000) << false;
        QTest::newRow("mirror and edge crop") << "grid-mirrored.heic" << QSize(1000, 700) << false;
        QTest::newRow("alpha") << "with-alpha-512x512.heic" << QSize(512, 512) << false;
        QTest::newRow("clean aperture") << "clap_cropped.heic" << QSize(64, 64) << false;
        QTest::newRow("grid clean aperture") << "grid-cropped.heic" << QSize(800, 500) << false;
        QTest::newRow("display P3 color conversion") << "display-p3.heic" << QSize(64, 48) << true;
    }

    void matchesNativeAssembly()
    {
        QFETCH(QString, name);
        QFETCH(QSize, expectedSize);
        QFETCH(bool, icc);
        const QString path = fixture(name.toLatin1().constData());
        const QImage reference = referenceDecode(path, icc);
        QVERIFY(!reference.isNull());
        QCOMPARE(reference.size(), expectedSize);
        QImageReader reader(path);
        Contract::configure(reader, policy_->maximumImagePixels());
        reader.setAutoTransform(true);
        QCOMPARE(reader.size(), expectedSize);
        const QImage image = reader.read();
        QVERIFY2(!image.isNull(), qPrintable(codecError(reader)));
        QCOMPARE(image, reference);
    }

    void providerAndSaveRespectTheSamePolicy()
    {
        Licasa::AsyncImageProvider provider(*policy_);
        const QString url =
            QUrl::fromLocalFile(fixture("grid-48mp.heic")).toString(QUrl::FullyEncoded);
        std::unique_ptr<QQuickImageResponse> response(
            provider.requestImageResponse(url, QSize(1200, 900)));
        QSignalSpy finished(response.get(), &QQuickImageResponse::finished);
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 15000);
        QVERIFY2(response->errorString().isEmpty(), qPrintable(response->errorString()));
        std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
        QVERIFY(texture);
        QCOMPARE(texture->textureSize(), QSize(1200, 900));
        QTemporaryDir output;
        Licasa::ImageSaveService save(*policy_);
        QSignalSpy failure(&save, &Licasa::ImageSaveService::saveFailed);
        save.save(QUrl::fromLocalFile(fixture("grid-48mp.heic")),
                  QUrl::fromLocalFile(output.filePath("blocked.png")), {});
        QTRY_COMPARE_WITH_TIMEOUT(failure.count(), 1, 15000);
        QVERIFY(!QFile::exists(output.filePath("blocked.png")));
    }

    void cancellationBeforeAndDuringDecode()
    {
        std::atomic_bool stop{true};
        QImageReader before(fixture("grid-48mp.heic"));
        Contract::configure(before, policy_->maximumImagePixels(), &stop);
        before.setScaledSize(QSize(1200, 900));
        QVERIFY(before.read().isNull());
        QVERIFY(!before.device()->property("_licasaNativeRasterPixels").isValid());

        // Cancel at an input boundary during real grid work; the next tile
        // must stop. The object and atomic outlive both reader and native calls.
        class CancellingBuffer final : public QBuffer {
          public:
            std::atomic_bool* flag = nullptr;
            qint64 remaining = -1;
            qint64 readData(char* bytes, qint64 size) override
            {
                const qint64 count = QBuffer::readData(bytes, size);
                if (remaining >= 0 && count > 0) {
                    remaining -= count;
                    if (remaining <= 0) {
                        flag->store(true);
                    }
                }
                return count;
            }
        } buffer;
        stop.store(false);
        buffer.flag = &stop;
        buffer.setData(contents(fixture("grid-48mp.heic")));
        QVERIFY(buffer.open(QIODevice::ReadOnly));
        QImageReader during(&buffer);
        Contract::configure(during, policy_->maximumImagePixels(), &stop);
        QCOMPARE(during.size(), QSize(8000, 6000));
        buffer.remaining = 16384;
        during.setScaledSize(QSize(1200, 900));
        QVERIFY(during.read().isNull());
        QVERIFY(stop.load());
    }

    void returnedImageOutlivesItsReader()
    {
        QImage retained;
        {
            QImageReader reader(fixture("with-alpha-512x512.heic"));
            Contract::configure(reader, policy_->maximumImagePixels());
            retained = reader.read();
            QVERIFY(!retained.isNull());
        }
        // Native planes may be wrapped without a copy. Destroying the reader
        // and its libheif context must leave that returned image valid.
        const QImage copy = retained.copy();
        QCOMPARE(retained, copy);
        retained = {};
        QVERIFY(!copy.isNull());
    }

    // libheif returns a raster's memory to the account of the context which decoded
    // it. Released after that context is gone, it must not be taken from the account
    // of a later one, which then refuses to decode.
    void releasingAnEarlierImageLeavesTheNextDecodeItsMemory()
    {
        const QString path = fixture("with-alpha-512x512.heic");
        QImage retained;
        {
            QImageReader reader(path);
            Contract::configure(reader, policy_->maximumImagePixels());
            retained = reader.read();
            QVERIFY(!retained.isNull());
        }

        QImageReader next(path);
        Contract::configure(next, policy_->maximumImagePixels());
        QCOMPARE(next.size(), QSize(512, 512)); // Opens the next context.
        retained = {};
        QVERIFY2(!next.read().isNull(), qPrintable(codecError(next)));
    }

    void scaledSingleImageOffersReusableFullBaseOnlyWhenRequested()
    {
        const QString path = fixture("with-alpha-512x512.heic");
        QImageReader full(path);
        Contract::configure(full, policy_->maximumImagePixels());
        const QImage expected = full.read();
        QVERIFY(!expected.isNull());

        QImage retained;
        {
            QImageReader preview(path);
            Contract::configure(preview, policy_->maximumImagePixels());
            preview.device()->setProperty(Contract::retainFullBaseProperty, true);
            preview.setScaledSize(QSize(128, 128));
            const QImage scaled = preview.read();
            QCOMPARE(scaled.size(), QSize(128, 128));
            retained =
                preview.device()->property(Contract::decodedFullBaseProperty).value<QImage>();
        }
        QCOMPARE(retained, expected);

        QImageReader ordinary(path);
        Contract::configure(ordinary, policy_->maximumImagePixels());
        ordinary.setScaledSize(QSize(128, 128));
        QVERIFY(!ordinary.read().isNull());
        QVERIFY(!ordinary.device()->property(Contract::decodedFullBaseProperty).isValid());
    }

    void providerPromotesScaledSingleImageWithoutSecondDecode()
    {
        const QString path = fixture("with-alpha-512x512.heic");
        const QString request =
            QStringLiteral("1/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
        Licasa::AsyncImageProvider provider(*policy_);

        std::unique_ptr<QQuickImageResponse> preview(provider.requestImageResponse(
            request + QStringLiteral("?licasa_stage=preview"), QSize(128, 128)));
        provider.waitForPendingWork();
        QVERIFY2(preview->errorString().isEmpty(), qPrintable(preview->errorString()));
        std::unique_ptr<QQuickTextureFactory> previewTexture(preview->textureFactory());
        QVERIFY(previewTexture);
        QCOMPARE(previewTexture->textureSize(), QSize(128, 128));

        std::unique_ptr<QQuickImageResponse> full(
            provider.requestImageResponse(request + QStringLiteral("?licasa_stage=full"), QSize()));
        provider.waitForPendingWork();
        QVERIFY2(full->errorString().isEmpty(), qPrintable(full->errorString()));
        std::unique_ptr<QQuickTextureFactory> fullTexture(full->textureFactory());
        QVERIFY(fullTexture);
        QCOMPARE(fullTexture->textureSize(), QSize(512, 512));
        QCOMPARE(provider.decodedBaseCacheHitCount(), quint64(1));

        Licasa::AsyncImageProvider uncached(*policy_);
        std::unique_ptr<QQuickImageResponse> direct(
            uncached.requestImageResponse(request + QStringLiteral("?licasa_stage=full"), QSize()));
        uncached.waitForPendingWork();
        QVERIFY2(direct->errorString().isEmpty(), qPrintable(direct->errorString()));
        std::unique_ptr<QQuickTextureFactory> directTexture(direct->textureFactory());
        QVERIFY(directTexture);
        QCOMPARE(fullTexture->image(), directTexture->image());
    }

    // A tiled preview decodes every tile of the photo. Within the given limit it
    // assembles them as well, so that full detail does not decode them again.
    void gridPreviewKeepsItsTiles_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QByteArray>("workers");
        for (const char* workers : {"0", "20"}) {
            for (const char* name :
                 {"grid-48mp", "grid-cropped", "grid-rotated", "grid-mirrored"}) {
                QTest::addRow("%s-%s", name, workers)
                    << QString::fromLatin1(name) + ".heic" << QByteArray(workers);
            }
        }
    }

    void gridPreviewKeepsItsTiles()
    {
        QFETCH(QString, name);
        QFETCH(QByteArray, workers);
        const QByteArray previous = qgetenv("LICASA_HEIF_DECODE_WORKERS");
        const bool wasSet = qEnvironmentVariableIsSet("LICASA_HEIF_DECODE_WORKERS");
        const auto restore = qScopeGuard([&] {
            if (wasSet) {
                qputenv("LICASA_HEIF_DECODE_WORKERS", previous);
            } else {
                qunsetenv("LICASA_HEIF_DECODE_WORKERS");
            }
        });
        qputenv("LICASA_HEIF_DECODE_WORKERS", workers);
        const QString path = fixture(name.toLatin1().constData());
        struct Result {
            QImage image;
            QVariant base;
        };
        const auto decode = [&](const QSize& scaled, quint64 budget, std::optional<quint64> limit) {
            QImageReader reader(path);
            Contract::configure(reader, budget);
            if (limit) {
                reader.device()->setProperty(Contract::tiledBaseByteLimitProperty,
                                             QVariant::fromValue(*limit));
            }
            if (scaled.isValid()) {
                reader.setScaledSize(scaled);
            }
            const QImage image = reader.read();
            return Result{image, reader.device()->property(Contract::decodedFullBaseProperty)};
        };
        const Result full = decode({}, 100'000'000, {});
        QVERIFY(!full.image.isNull());
        QVERIFY(!full.base.isValid());
        const quint64 bytes = quint64(full.image.sizeInBytes());
        const quint64 pixels = quint64(full.image.width()) * full.image.height();
        const QSize scaled = full.image.size() / 4;
        const Result ordinary = decode(scaled, 100'000'000, {});
        QVERIFY(!ordinary.image.isNull());
        QVERIFY(!ordinary.base.isValid());

        const Result kept = decode(scaled, 100'000'000, bytes);
        QCOMPARE(kept.image, ordinary.image);
        const QImage base = kept.base.value<QImage>();
        QCOMPARE(base.size(), full.image.size());
        QCOMPARE(base.format(), full.image.format());
        QCOMPARE(base.colorSpace(), full.image.colorSpace());
        QCOMPARE(base, full.image);

        // One byte or one pixel too few, nothing to keep, and a full read.
        for (const Result& refused :
             {decode(scaled, 100'000'000, bytes - 1), decode(scaled, pixels - 1, bytes),
              decode(scaled, 100'000'000, 0)}) {
            QCOMPARE(refused.image, ordinary.image);
            QVERIFY(!refused.base.isValid());
        }
        QVERIFY(!decode({}, 100'000'000, bytes).base.isValid());
    }

    // Tiles which are smaller than declared would leave part of it unwritten.
    void undersizedTilesKeepNothing()
    {
        QByteArray data = contents(fixture("grid-rotated.heic"));
        QByteArray declared(8, '\0');
        qToBigEndian<quint32>(256, declared.data());
        qToBigEndian<quint32>(256, declared.data() + 4);
        QByteArray larger = declared;
        qToBigEndian<quint32>(260, larger.data());
        int patched = 0;
        for (qsizetype at = data.indexOf("ispe"); at >= 0; at = data.indexOf("ispe", at + 4)) {
            if (data.mid(at + 8, 8) == declared) {
                data.replace(at + 8, 8, larger);
                ++patched;
            }
        }
        QVERIFY(patched > 0);
        QBuffer buffer(&data);
        QVERIFY(buffer.open(QIODevice::ReadOnly));
        QImageReader reader(&buffer);
        Contract::configure(reader, 100'000'000);
        buffer.setProperty(Contract::tiledBaseByteLimitProperty,
                           QVariant::fromValue(quint64(512) * 1024 * 1024));
        reader.setScaledSize(reader.size() / 4);
        const QImage image = reader.read();
        // libheif refuses them itself. If that ever changes, the reader's own check is next.
        QVERIFY(image.isNull());
        QVERIFY(!buffer.property(Contract::decodedFullBaseProperty).isValid());
    }

    // A grid whose tiles stop short of the declared edges would leave that area,
    // and that part of a kept full raster, unwritten.
    void gridWhichDoesNotCoverTheImageIsRefused()
    {
        QByteArray data = contents(fixture("grid-mirrored.heic"));
        // Three rows of four 256 pixel tiles, declared as 1000 by 700.
        const qsizetype grid = data.indexOf("idat") + 4;
        QCOMPARE(data.mid(grid, 6), QByteArray::fromHex("0000020303e8"));
        data.replace(grid + 4, 2, QByteArray::fromHex("0406")); // 1030 wide
        const qsizetype extent = data.indexOf("ispe") + 8;
        QCOMPARE(data.mid(extent, 4), QByteArray::fromHex("000003e8"));
        data.replace(extent, 4, QByteArray::fromHex("00000406"));
        QBuffer buffer(&data);
        QVERIFY(buffer.open(QIODevice::ReadOnly));
        QImageReader reader(&buffer);
        Contract::configure(reader, 100'000'000);
        buffer.setProperty(Contract::tiledBaseByteLimitProperty,
                           QVariant::fromValue(quint64(512) * 1024 * 1024));
        QCOMPARE(reader.size(), QSize(1030, 700));
        reader.setScaledSize(reader.size() / 2);
        QVERIFY(reader.read().isNull());
        QVERIFY(!buffer.property(Contract::decodedFullBaseProperty).isValid());
    }

    void damagedGridKeepsNothing()
    {
        QByteArray data = contents(fixture("grid-48mp.heic"));
        std::fill(data.end() - 20000, data.end(), char(0xff));
        QBuffer buffer(&data);
        QVERIFY(buffer.open(QIODevice::ReadOnly));
        QImageReader reader(&buffer);
        Contract::configure(reader, 100'000'000);
        buffer.setProperty(Contract::tiledBaseByteLimitProperty,
                           QVariant::fromValue(quint64(512) * 1024 * 1024));
        reader.setScaledSize(QSize(1200, 900));
        QVERIFY(reader.read().isNull());
        QVERIFY(!buffer.property(Contract::decodedFullBaseProperty).isValid());
    }

    void providerDecodesATiledPhotoOnce_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("query");
        QTest::addColumn<bool>("kept");
        const QString preview = "?cm=0&licasa_stage=preview", follows = "&licasa_full_follows=1",
                      handoff = "&licasa_handoff=1";
        const QString photo = "heif/grid-48mp.heic", large = "heif-limits/grid-69mp.heic";
        QTest::newRow("opened") << photo << preview + follows + handoff << true;
        QTest::newRow("after-next") << photo << preview + follows << true;
        QTest::newRow("edited") << photo << preview + follows + "&b=0.3" << true;
        QTest::newRow("passed-in-a-burst") << photo << preview << false;
        QTest::newRow("paired") << photo
                                << preview + follows + "&licasa_parallel=preview&licasa_pair=p"
                                << false;
        QTest::newRow("large-opened") << large << preview + follows + handoff << true;
        // Beside the previous photo a raster of 264 MiB would raise the peak too far.
        QTest::newRow("large-after-next") << large << preview + follows << false;
    }

    void providerDecodesATiledPhotoOnce()
    {
        QFETCH(QString, name);
        QFETCH(QString, query);
        QFETCH(bool, kept);
        const QString path = QStringLiteral(LICASA_SOURCE_DIR "/tests/test-assets/modern/") + name;
        const QString request = "1/" + QString::fromLatin1(QUrl::toPercentEncoding(path));
        Licasa::ViewerPreferences preferences;
        preferences.setMaximumImageMegapixels(100);
        Licasa::ImageResourcePolicy policy(preferences);
        const auto decode = [&](Licasa::AsyncImageProvider& provider, const QString& suffix,
                                const QSize& size) {
            std::unique_ptr<QQuickImageResponse> response(
                provider.requestImageResponse(request + suffix, size));
            provider.waitForPendingWork();
            std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
            return texture ? texture->image() : QImage();
        };
        Licasa::AsyncImageProvider provider(policy);
        QCOMPARE(decode(provider, query, QSize(1200, 1200)).isNull(), false);
        QCOMPARE(provider.hasDecodedFullBase(QUrl::fromLocalFile(path)), kept);
        const quint64 hits = provider.decodedBaseCacheHitCount();
        const QImage full = decode(provider, "?cm=0&licasa_stage=full", QSize());
        QCOMPARE(provider.decodedBaseCacheHitCount() - hits, quint64(kept ? 1 : 0));
        Licasa::AsyncImageProvider uncached(policy);
        const QImage direct = decode(uncached, "?cm=0&licasa_stage=full", QSize());
        QVERIFY(!direct.isNull());
        QCOMPARE(full, direct);
    }

    void malformedInputs()
    {
        const QByteArray valid = contents(fixture("display-p3.heic"));
        QVERIFY(!valid.isEmpty());
        auto reject = [&](QByteArray data) {
            QBuffer buffer(&data);
            buffer.open(QIODevice::ReadOnly);
            QImageReader reader(&buffer, "heic");
            Contract::configure(reader, policy_->maximumImagePixels());
            reader.setScaledSize(QSize(1200, 900));
            return reader.read().isNull();
        };
        for (qsizetype length = 0; length < valid.size(); length += 13) {
            QVERIFY2(reject(valid.left(length)),
                     qPrintable(QString("accepted truncation at %1").arg(length)));
        }
        for (const auto& replacement :
             {QByteArray::fromHex("0000000000000000"), QByteArray::fromHex("ffffffffffffffff"),
              QByteArray::fromHex("7fffffff7fffffff")}) {
            auto data = valid;
            const auto position = data.indexOf("ispe");
            QVERIFY(position >= 0);
            data.replace(position + 8, 8, replacement);
            QVERIFY(reject(data));
        }
        QRandomGenerator random(0x1ca5a);
        for (int trial = 0; trial < 200; ++trial) {
            auto data = valid;
            for (int mutation = 0; mutation < 4; ++mutation) {
                data[random.bounded(quint32(data.size()))] = char(random.generate());
            }
            // Mutations can remain valid. Exercise decode and require every
            // accepted result to retain the requested bound, not a fixed error.
            QBuffer buffer(&data);
            buffer.open(QIODevice::ReadOnly);
            QImageReader reader(&buffer, "heic");
            Contract::configure(reader, policy_->maximumImagePixels());
            reader.setScaledSize(QSize(1200, 900));
            const QImage image = reader.read();
            QVERIFY(image.isNull() || (image.width() <= 1200 && image.height() <= 900));
        }
    }

  private:
    QTemporaryDir settings_;
    std::unique_ptr<Licasa::ViewerPreferences> preferences_;
    std::unique_ptr<Licasa::ImageResourcePolicy> policy_;
};

int main(int argc, char** argv)
{
    Licasa::ImageResourcePolicy::initializeDecoderEnvironment();
    QGuiApplication application(argc, argv);
    Licasa::initializeImagePlugins();
    HeifPluginTest tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_heif_plugin.moc"
