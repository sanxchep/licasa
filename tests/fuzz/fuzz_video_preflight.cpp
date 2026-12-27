#include "fuzz_support.h"
#include "fuzz_targets.h"

// Compile the player here to reach its bounded ISO-BMFF preflight, which runs on a video's bytes
// before Qt Multimedia sees them.
#include "media/motion/motion_photo_playback.cpp"

#include <QBuffer>

namespace Licasa::Fuzz {

LICASA_FUZZ_TARGET(videoPreflight)
{
    QByteArray bytes = bytesOf(data, size);
    QBuffer device(&bytes);
    LICASA_FUZZ_CHECK(device.open(QIODevice::ReadOnly));
    const DeclaredVideoDimensions dimensions = declaredVideoDimensions(device);
    if (dimensions.size) {
        LICASA_FUZZ_CHECK(dimensions.size->width() > 0 && dimensions.size->height() > 0);
    }
    if (dimensions.presentationRotationDegrees) {
        const int rotation = *dimensions.presentationRotationDegrees;
        LICASA_FUZZ_CHECK(rotation == 90 || rotation == 180 || rotation == -90);
    }
    return 0;
}

} // namespace Licasa::Fuzz
