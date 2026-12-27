#pragma once

#include "imaging/image_edit_pipeline.h"

#include <QByteArray>
#include <QSize>
#include <QString>

namespace Licasa {

// What one image response is asked for, as its image provider URL says.
struct DecodeRequest {
    QString filePath;
    QSize requestedSize;
    ImageEditParameters editParameters;
    bool colorManagedRendering = true;
    bool fullDetail = false;
    bool rawFastDevelopment = false;
    bool rawInteractiveDevelopment = false;
    bool editWarmupRequested = false;
    // Full resolution is on: a larger raster decoded for this preview may be handed to it.
    bool fullBaseHandoff = false;
    // A full request for this photo follows this preview.
    bool fullFollows = false;
    // One half of a paired preview and full decode.
    bool parallelPreview = false;
    bool speculativeFull = false;
    // Names the pair, with a digest of everything its two requests share. Empty when unpaired.
    QString pairId;
    QByteArray pairFingerprint;
};

DecodeRequest parseDecodeRequest(const QString& id, const QSize& requestedSize);

} // namespace Licasa
