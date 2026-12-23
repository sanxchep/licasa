#include "fuzz_support.h"
#include "fuzz_targets.h"

#include "media/android_motion_photo.h"

namespace Licasa::Fuzz {
namespace {
// A declared video must lie inside the file, after the still picture.
void check(const AndroidMotionPhotoDetection& detection, quint64 fileSize)
{
    LICASA_FUZZ_CHECK((detection.status == AndroidMotionPhotoStatus::Valid) ==
                      detection.metadata.has_value());
    if (detection.status == AndroidMotionPhotoStatus::Invalid) {
        LICASA_FUZZ_CHECK(!detection.error.isEmpty());
    }
    if (!detection.metadata) {
        return;
    }
    const auto& metadata = *detection.metadata;
    LICASA_FUZZ_CHECK(metadata.videoRange.length > 0);
    LICASA_FUZZ_CHECK(metadata.videoRange.offset <= fileSize);
    LICASA_FUZZ_CHECK(metadata.videoRange.length <= fileSize - metadata.videoRange.offset);
    LICASA_FUZZ_CHECK(metadata.primaryImageLength <= metadata.videoRange.offset);
    LICASA_FUZZ_CHECK(!metadata.presentationTimestampUs || *metadata.presentationTimestampUs >= -1);
}
} // namespace

// [u16 XMP length][XMP packet][photo file]
LICASA_FUZZ_TARGET(motionPhoto)
{
    const auto parts = splitPrefixed(bytesOf(data, size), 2);
    const QString path = workFile(QStringLiteral("motion.jpg"), parts.second);
    const auto fileSize = quint64(parts.second.size());
    check(detectAndroidMotionPhotoV1(path, parts.first), fileSize);
    check(detectSamsungMotionPhotoJpegSeft(path, parts.first), fileSize);
    return 0;
}

} // namespace Licasa::Fuzz
