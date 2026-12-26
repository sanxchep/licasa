#include "fuzz_support.h"
#include "fuzz_targets.h"

#include "media/live_photo_pairing.h"

namespace Licasa::Fuzz {
namespace {
void check(const AppleLivePhotoIdentifierDetection& detection)
{
    LICASA_FUZZ_CHECK((detection.status == AppleLivePhotoIdentifierStatus::Valid) ==
                      !detection.contentIdentifier.isEmpty());
    if (detection.status == AppleLivePhotoIdentifierStatus::Invalid) {
        LICASA_FUZZ_CHECK(!detection.error.isEmpty());
    }
}
} // namespace

// The TIFF payload after an Exif header, or a HEIF Exif metadata item.
LICASA_FUZZ_TARGET(appleIdentifier)
{
    const QByteArray input = bytesOf(data, size);
    check(appleLivePhotoIdentifierFromExifTiff(input));
    check(appleLivePhotoIdentifierFromHeifExifBlock(input));
    return 0;
}

// [u32 still length][JPEG still][QuickTime movie beside it]
LICASA_FUZZ_TARGET(livePhotoPair)
{
    const auto parts = splitPrefixed(bytesOf(data, size), 4);
    const QString still = workFile(QStringLiteral("pair.jpg"), parts.first);
    workFile(QStringLiteral("pair.mov"), parts.second);
    hasAppleLivePhotoMovieCandidate(still);
    const auto detection = detectAppleLivePhotoPair(still);
    LICASA_FUZZ_CHECK((detection.status == AppleLivePhotoPairStatus::Valid) ==
                      detection.metadata.has_value());
    if (detection.status == AppleLivePhotoPairStatus::Invalid) {
        LICASA_FUZZ_CHECK(!detection.error.isEmpty());
    }
    if (detection.metadata) {
        LICASA_FUZZ_CHECK(detection.metadata->videoUrl.isLocalFile());
        LICASA_FUZZ_CHECK(!detection.metadata->contentIdentifier.isEmpty());
    }
    return 0;
}

} // namespace Licasa::Fuzz
