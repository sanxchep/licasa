#pragma once

#include <QImage>
#include <QSize>

#include <atomic>

namespace Licasa {
// Header-only eligibility check; actual decode still validates the bitstream.
bool fastWebpBaseEligible(const QString& path);
// The same container check without the size floor: a static file, no profile.
bool fastWebpStaticFile(const QString& path);
// A static file whose scaled decode is no cheaper than its full decode.
bool fastWebpLosslessFile(const QString& path);
// Decode a bounded preview for simple, static WebP files. Optionally decode the
// full raster instead, scale the preview from it and retain it so promotion
// avoids a second decode. ICC and animated files keep Qt's reader. Callers must preserve Qt's
// orientation handling when an EXIF transform is present.
QImage readFastWebpPreview(const QString& path, const QSize& target, quint64 maximumPixels,
                           qsizetype maximumPreviewBytes, const std::atomic_bool* cancelled,
                           QImage* retainedFullBase = nullptr, qsizetype maximumRetainedBytes = 0);
// Qt's pixels for an opaque file this reader accepts, decoded on two threads and
// cancellable. Other files return no image and keep Qt's reader.
QImage readFastWebpFull(const QString& path, quint64 maximumPixels,
                        const std::atomic_bool* cancelled);
} // namespace Licasa
