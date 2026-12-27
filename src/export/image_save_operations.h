#pragma once

#include "io/external_file_identity.h"
#include <QString>
#include <QUrl>
#include <atomic>
#include <functional>

namespace Licasa {
struct ImageEditParameters;
struct ImageExportOptions;
struct MotionPhotoFrameRaster;

namespace ImageSaveOperations {

struct ImageSaveResult {
    QUrl destinationUrl;
    QString errorMessage;
};

struct SizeEstimateResult {
    qint64 byteCount = -1;
    QString errorMessage;
};

// The internal observer allows deterministic transaction-boundary failure tests;
// application callers leave it empty. It is never exposed through QML or settings.
// Setting the cancellation flag stops the work with an error, before anything is
// replaced; after the destination has been replaced it has no effect.
ImageSaveResult writeEditedImage(const QString& sourcePath, QString destinationPath,
                                 const ImageEditParameters& parameters,
                                 const ImageExportOptions& options, int maximumMegapixels,
                                 std::optional<ExternalFileIdentity> expectedSource = {},
                                 const std::function<void()>& beforeCommit = {},
                                 const std::atomic_bool* cancelled = nullptr);
ImageSaveResult writeFrameImage(const MotionPhotoFrameRaster& frame, const QString& sourcePath,
                                QString destinationPath, const ImageExportOptions& options,
                                int maximumMegapixels, const std::atomic_bool* cancelled = nullptr);
SizeEstimateResult measureEditedImageSize(const QString& sourcePath,
                                          const ImageEditParameters& parameters,
                                          const ImageExportOptions& options, int maximumMegapixels);

} // namespace ImageSaveOperations
} // namespace Licasa
