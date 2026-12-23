#include "export/image_save_operations.h"
#include "export/image_export_contract.h"
#include "export/image_export_encoder.h"
#include "imaging/image_decode_contract.h"
#include "imaging/image_edit_pipeline.h"
#include "imaging/image_processing.h"
#include "io/checked_save_file.h"
#include "io/external_file_identity.h"
#include "media/motion/motion_photo_frame.h"
#include <QColorSpace>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QTemporaryDir>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <utility>

namespace Licasa::ImageSaveOperations {
namespace {
QString userMessage(const char* source)
{
    return QCoreApplication::translate("ImageSaveOperations", source);
}

bool isSet(const std::atomic_bool* flag) { return flag && flag->load(std::memory_order_relaxed); }

QString cancelledMessage()
{
    return userMessage(QT_TRANSLATE_NOOP("ImageSaveOperations", "The save was cancelled."));
}

QByteArray normalizedWriterFormat(const QString& suffix)
{
    const QByteArray requested = suffix.trimmed().toLower().toLatin1();
    if (requested.isEmpty()) {
        return {};
    }

    const QByteArray canonical = ImageExport::canonicalFormat(requested);
    const QList<QByteArray> supported = QImageWriter::supportedImageFormats();
    for (QByteArray format : supported) {
        format = format.toLower();
        if (format == requested || format == canonical ||
            (canonical == QByteArrayLiteral("jpeg") && format == QByteArrayLiteral("jpg"))) {
            return canonical;
        }
    }
    return {};
}

struct ImageDestination {
    QString path;
    QByteArray format;
    QString errorMessage;
};

// Resolve once for both edited-image and captured-frame exports. Only the
// fallback differs: preserve a writable source format, or default to PNG.
ImageDestination resolveImageDestination(QString destinationPath, const ImageExportOptions& options,
                                         const QString& fallbackSuffix = {})
{
    if (!options.validationError.isEmpty()) {
        return {{}, {}, options.validationError};
    }
    if (options.copyOnly && QFileInfo(destinationPath).suffix().isEmpty()) {
        return {{},
                {},
                userMessage(QT_TRANSLATE_NOOP(
                    "ImageSaveOperations",
                    "Choose a filename with an extension, then confirm the destination again."))};
    }
    QByteArray requestedFormat = normalizedWriterFormat(QString::fromLatin1(options.format));
    if (!options.format.isEmpty() && requestedFormat.isEmpty()) {
        return {
            {},
            {},
            userMessage(QT_TRANSLATE_NOOP(
                "ImageSaveOperations", "This export format is unavailable in this installation."))};
    }

    if (!requestedFormat.isEmpty()) {
        const QString extension = requestedFormat == QByteArrayLiteral("jpeg")
                                      ? QStringLiteral("jpg")
                                      : QString::fromLatin1(requestedFormat);
        const QString currentSuffix = QFileInfo(destinationPath).suffix();
        if (currentSuffix.isEmpty()) {
            destinationPath += QStringLiteral(".") + extension;
        } else if (normalizedWriterFormat(currentSuffix) != requestedFormat) {
            if (options.copyOnly) {
                return {
                    {},
                    {},
                    userMessage(QT_TRANSLATE_NOOP("ImageSaveOperations",
                                                  "Use the %1 extension for this export format, "
                                                  "then confirm the destination again."))
                        .arg(QStringLiteral(".") + extension)};
            }
            destinationPath.chop(currentSuffix.size());
            destinationPath += extension;
        }
    } else if (QFileInfo(destinationPath).suffix().isEmpty()) {
        QByteArray fallbackFormat = normalizedWriterFormat(fallbackSuffix);
        if (fallbackFormat.isEmpty()) {
            fallbackFormat = QByteArrayLiteral("png");
        }
        destinationPath += QStringLiteral(".") + QString::fromLatin1(fallbackFormat);
    }

    const QFileInfo destinationInfo(destinationPath);
    if (!destinationInfo.dir().exists()) {
        return {{},
                {},
                userMessage(QT_TRANSLATE_NOOP("ImageSaveOperations",
                                              "The destination folder does not exist."))};
    }

    const QByteArray writerFormat = requestedFormat.isEmpty()
                                        ? normalizedWriterFormat(destinationInfo.suffix())
                                        : requestedFormat;
    if (writerFormat.isEmpty()) {
        return {{},
                {},
                userMessage(QT_TRANSLATE_NOOP("ImageSaveOperations",
                                              "Choose an available export format."))};
    }

    return {destinationInfo.absoluteFilePath(), writerFormat, {}};
}

// Own the raster during scaling and writing. Both callers retain the same
// processing-policy lock until the atomic output has committed or been discarded.
ImageSaveResult writeExportImage(QImage image, const ImageDestination& destination,
                                 const ImageExportOptions& options, int maximumMegapixels,
                                 const std::atomic_bool* cancelled,
                                 const std::function<QString()>& validateSource,
                                 const std::function<void()>& beforeCommit = {})
{
    const quint64 maximumPixels = ImageProcessing::pixelsForMegapixels(maximumMegapixels);
    const qreal scale = std::isfinite(options.scale) ? std::clamp(options.scale, 0.01, 2.0) : 1.0;
    if ((options.width > 0) != (options.height > 0) || options.width < 0 || options.height < 0) {
        return {{},
                userMessage(
                    QT_TRANSLATE_NOOP("ImageSaveOperations", "Choose valid output dimensions."))};
    }
    const double w = options.width > 0 ? options.width : image.width() * static_cast<double>(scale);
    const double h =
        options.height > 0 ? options.height : image.height() * static_cast<double>(scale);
    if (!std::isfinite(w) || !std::isfinite(h) || w > std::numeric_limits<int>::max() ||
        h > std::numeric_limits<int>::max()) {
        return {{},
                userMessage(QT_TRANSLATE_NOOP("ImageSaveOperations",
                                              "That export resolution is too large."))};
    }
    const QSize size(std::max(1, int(std::lround(w))), std::max(1, int(std::lround(h))));
    if (!ImageDecodeContract::allows(size, maximumPixels)) {
        return {{},
                userMessage(
                    QT_TRANSLATE_NOOP("ImageSaveOperations",
                                      "That export exceeds the configured working memory limit."))};
    }
    if (!ImageExport::isIcon(destination.format) && options.width > 0 &&
        (w < image.width() * .01 - 1 || h < image.height() * .01 - 1 ||
         w > image.width() * 2.0 + 1 || h > image.height() * 2.0 + 1)) {
        return {{},
                userMessage(QT_TRANSLATE_NOOP(
                    "ImageSaveOperations",
                    "Output dimensions must be between 1% and 200% of the edited image."))};
    }
    if (size != image.size() && !ImageExport::isIcon(destination.format)) {
        image = options.nearest ? image.scaled(size, Qt::IgnoreAspectRatio, Qt::FastTransformation)
                                : ImageDecodeContract::smoothScaled(image, size);
        if (image.isNull()) {
            return {{},
                    userMessage(QT_TRANSLATE_NOOP("ImageSaveOperations",
                                                  "The scaled image could not be allocated."))};
        }
    }

    if (isSet(cancelled)) {
        return {{}, cancelledMessage()};
    }
    CheckedSaveFile output(destination.path);
    output.setCancellation(cancelled);
    if (!output.open(QIODevice::WriteOnly)) {
        return {{}, output.failureReason()};
    }

    const QString error =
        ImageExport::encode(&output, std::move(image), destination.format, options);
    if (!error.isEmpty() || isSet(cancelled)) {
        // A failed write says more than the encoder's own message about it.
        const QString reason = isSet(cancelled)  ? cancelledMessage()
                               : output.failed() ? output.failureReason()
                                                 : error;
        output.cancelWriting();
        return {{}, reason};
    }
    if (beforeCommit) {
        beforeCommit();
    }
    if (validateSource) {
        const QString sourceError = validateSource();
        if (!sourceError.isEmpty()) {
            output.cancelWriting();
            return {{}, sourceError};
        }
    }
    if (isSet(cancelled)) {
        output.cancelWriting();
        return {{}, cancelledMessage()};
    }
    if (!output.commitChecked()) {
        return {{}, output.errorString()};
    }

    return {QUrl::fromLocalFile(destination.path), {}};
}

} // namespace

ImageSaveResult writeEditedImage(const QString& sourcePath, QString destinationPath,
                                 const ImageEditParameters& parameters,
                                 const ImageExportOptions& options, int maximumMegapixels,
                                 std::optional<ExternalFileIdentity> expectedSource,
                                 const std::function<void()>& beforeCommit,
                                 const std::atomic_bool* cancelled)
{
    const quint64 maximumPixels = ImageProcessing::pixelsForMegapixels(maximumMegapixels);
    const QFileInfo sourceInfo(sourcePath);
    if (!sourceInfo.exists() || !sourceInfo.isFile()) {
        return {{},
                userMessage(QT_TRANSLATE_NOOP("ImageSaveOperations",
                                              "The original image no longer exists."))};
    }

    const ImageDestination destination =
        resolveImageDestination(std::move(destinationPath), options, sourceInfo.suffix());
    if (!destination.errorMessage.isEmpty()) {
        return {{}, destination.errorMessage};
    }

    QFile source(sourceInfo.absoluteFilePath());
    if (!source.open(QIODevice::ReadOnly)) {
        return {{}, source.errorString()};
    }
    QString identityError;
    const auto identity = externalFileIdentity(source, &identityError);
    if (!identity) {
        return {{}, identityError};
    }
    if (expectedSource && *identity != *expectedSource) {
        return {
            {},
            userMessage(QT_TRANSLATE_NOOP("ImageSaveOperations",
                                          "The original image changed before export. Try again."))};
    }
    bool aliasesSource =
        QFileInfo(destination.path).canonicalFilePath() == sourceInfo.canonicalFilePath();
#if defined(Q_OS_UNIX)
    struct stat destinationStatus {};
    if (::stat(QFile::encodeName(destination.path).constData(), &destinationStatus) == 0) {
        aliasesSource = aliasesSource || (quint64(destinationStatus.st_dev) == identity->device &&
                                          quint64(destinationStatus.st_ino) == identity->inode);
    }
#endif
    if (options.copyOnly && aliasesSource) {
        return {{},
                userMessage(QT_TRANSLATE_NOOP(
                    "ImageSaveOperations",
                    "Choose a copy destination different from the original image."))};
    }
    QImageReader reader(&source);
    // Saving is an explicit full-pixel operation. RAW viewing's embedded
    // preview is never silently substituted for the requested export.
    ImageDecodeContract::configure(reader, maximumPixels, cancelled, true);
    reader.setAutoTransform(true);
    if (!reader.canRead()) {
        return {{}, ImageProcessing::readerErrorOrFallback(reader)};
    }
    const QSize sourceSize = ImageDecodeContract::rasterSize(reader);
    if (!sourceSize.isValid()) {
        return {{},
                userMessage(QT_TRANSLATE_NOOP(
                    "ImageSaveOperations",
                    "The decoder cannot report dimensions before full-resolution processing."))};
    }
    if (!ImageDecodeContract::allows(sourceSize, maximumPixels)) {
        return {{}, ImageProcessing::imageLimitError(maximumMegapixels)};
    }

    if (isSet(cancelled)) {
        return {{}, cancelledMessage()};
    }
    QImage image = ImageDecodeContract::readRaster(reader);
    if (isSet(cancelled)) {
        return {{}, cancelledMessage()};
    }
    if (image.isNull()) {
        return {{}, ImageProcessing::readerErrorOrFallback(reader)};
    }
    if (!ImageDecodeContract::allows(image.size(), maximumPixels)) {
        return {{}, ImageProcessing::imageLimitError(maximumMegapixels)};
    }
    if (!applyImageEdits(image, parameters, cancelled)) {
        return {{},
                isSet(cancelled)
                    ? cancelledMessage()
                    : userMessage(QT_TRANSLATE_NOOP("ImageSaveOperations",
                                                    "The image could not be processed safely."))};
    }

    return writeExportImage(
        std::move(image), destination, options, maximumMegapixels, cancelled,
        [&]() {
            const auto after = externalFileIdentity(source, &identityError);
            QFile current(sourcePath);
            if (!current.open(QIODevice::ReadOnly)) {
                return userMessage(
                    QT_TRANSLATE_NOOP("ImageSaveOperations", "The source changed during export."));
            }
            const auto currentIdentity = externalFileIdentity(current, &identityError);
            return after && currentIdentity && *after == *identity && *currentIdentity == *identity
                       ? QString()
                       : userMessage(
                             QT_TRANSLATE_NOOP("ImageSaveOperations",
                                               "The source changed during export. Try again."));
        },
        beforeCommit);
}

ImageSaveResult writeFrameImage(const MotionPhotoFrameRaster& frame, const QString& sourcePath,
                                QString destinationPath, const ImageExportOptions& options,
                                int maximumMegapixels, const std::atomic_bool* cancelled)
{
    const QString suffix = QFileInfo(destinationPath).suffix();
    const QByteArray requestedFormat = normalizedWriterFormat(QString::fromLatin1(options.format));
    if (suffix.isEmpty() || (!options.format.isEmpty() && !requestedFormat.isEmpty() &&
                             normalizedWriterFormat(suffix) != requestedFormat)) {
        return {{},
                userMessage(QT_TRANSLATE_NOOP(
                    "ImageSaveOperations", "Choose a filename with an extension matching the "
                                           "export format, then confirm the destination again."))};
    }
    const quint64 maximumPixels = ImageProcessing::pixelsForMegapixels(maximumMegapixels);
    if (!frame.isValid() || !ImageDecodeContract::allows(frame.size, maximumPixels)) {
        return {{}, ImageProcessing::imageLimitError(maximumMegapixels)};
    }

    const ImageDestination destination =
        resolveImageDestination(std::move(destinationPath), options);
    if (!destination.errorMessage.isEmpty()) {
        return {{}, destination.errorMessage};
    }

    QFile source(sourcePath);
    if (!source.open(QIODevice::ReadOnly)) {
        return {
            {},
            userMessage(QT_TRANSLATE_NOOP(
                "ImageSaveOperations", "The original image no longer exists or cannot be read."))};
    }
    const auto identity = externalFileIdentity(source);
    if (!identity) {
        return {{},
                userMessage(QT_TRANSLATE_NOOP("ImageSaveOperations",
                                              "The original image could not be inspected."))};
    }
    const auto validateSource = [&]() -> QString {
        bool aliasesSource = QDir::cleanPath(QFileInfo(destination.path).absoluteFilePath()) ==
                             QDir::cleanPath(QFileInfo(sourcePath).absoluteFilePath());
#if defined(Q_OS_UNIX)
        struct stat destinationStatus {};
        if (::stat(QFile::encodeName(destination.path).constData(), &destinationStatus) == 0)
            aliasesSource =
                aliasesSource || (quint64(destinationStatus.st_dev) == identity->device &&
                                  quint64(destinationStatus.st_ino) == identity->inode);
#endif
        if (aliasesSource)
            return userMessage(
                QT_TRANSLATE_NOOP("ImageSaveOperations",
                                  "Choose a copy destination different from the original image."));
        QFile current(sourcePath);
        if (!current.open(QIODevice::ReadOnly))
            return userMessage(QT_TRANSLATE_NOOP("ImageSaveOperations",
                                                 "The source changed during export. Try again."));
        const auto currentIdentity = externalFileIdentity(current);
        const auto openIdentity = externalFileIdentity(source);
        if (!currentIdentity || !openIdentity || *currentIdentity != *identity ||
            *openIdentity != *identity)
            return userMessage(QT_TRANSLATE_NOOP("ImageSaveOperations",
                                                 "The source changed during export. Try again."));
        return {};
    };
    const QString sourceError = validateSource();
    if (!sourceError.isEmpty()) {
        return {{}, sourceError};
    }

    QImage image(reinterpret_cast<const uchar*>(frame.rgba8888.constData()), frame.size.width(),
                 frame.size.height(), frame.bytesPerLine, QImage::Format_RGBA8888);
    if (image.isNull()) {
        return {
            {},
            userMessage(QT_TRANSLATE_NOOP("ImageSaveOperations",
                                          "The selected video frame could not be reconstructed."))};
    }
    if (!frame.iccProfile.isEmpty()) {
        const QColorSpace colorSpace = QColorSpace::fromIccProfile(frame.iccProfile);
        if (colorSpace.isValid()) {
            image.setColorSpace(colorSpace);
        }
    }

    return writeExportImage(std::move(image), destination, options, maximumMegapixels, cancelled,
                            validateSource);
}

SizeEstimateResult measureEditedImageSize(const QString& sourcePath,
                                          const ImageEditParameters& parameters,
                                          const ImageExportOptions& options, int maximumMegapixels)
{
    QTemporaryDir directory;
    if (!directory.isValid()) {
        return {-1, userMessage(QT_TRANSLATE_NOOP(
                        "ImageSaveOperations", "A temporary export file could not be created."))};
    }

    // Use the production writer and the dialog's suggested extension so the
    // byte count reflects the same edits, format, quality and scaling as Save As.
    const QString sourceSuffix = QFileInfo(sourcePath).suffix().toLower();
    const QString suggestionSuffix =
        !options.format.isEmpty() ? (options.format == "jpeg" ? QStringLiteral("jpg")
                                                              : QString::fromLatin1(options.format))
        : normalizedWriterFormat(sourceSuffix).isEmpty() ? QStringLiteral("png")
                                                         : sourceSuffix;
    const ImageSaveResult result = writeEditedImage(
        sourcePath, directory.filePath(QStringLiteral("estimate.") + suggestionSuffix), parameters,
        options, maximumMegapixels);
    if (!result.errorMessage.isEmpty()) {
        return {-1, result.errorMessage};
    }
    const qint64 byteCount = QFileInfo(result.destinationUrl.toLocalFile()).size();
    if (byteCount <= 0) {
        return {-1, userMessage(QT_TRANSLATE_NOOP("ImageSaveOperations",
                                                  "The export size could not be measured."))};
    }
    return {byteCount, {}};
}

} // namespace Licasa::ImageSaveOperations
