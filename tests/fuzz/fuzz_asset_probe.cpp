#include "fuzz_support.h"
#include "fuzz_targets.h"

#include "media/photo_asset_probe.h"

#include <QUrl>

namespace Licasa::Fuzz {

// [u8 container: JPEG, HEIC or AVIF][u32 still length][still][movie beside it]
LICASA_FUZZ_TARGET(assetProbe)
{
    ensureApplication();
    if (size < 1) {
        return 0;
    }
    static const char* const names[] = {"asset.jpg", "asset.heic", "asset.avif"};
    const auto parts = splitPrefixed(bytesOf(data + 1, size - 1), 4);
    const QString still = workFile(QString::fromLatin1(names[data[0] % 3]), parts.first);
    if (parts.second.isEmpty()) {
        removeWorkFile(QStringLiteral("asset.mov"));
    } else {
        workFile(QStringLiteral("asset.mov"), parts.second);
    }
    const PhotoAssetInfo info = probePhotoAsset(QUrl::fromLocalFile(still));
    photoAssetInfoToVariantMap(info);
    LICASA_FUZZ_CHECK(info.kind != PhotoAssetKind::MotionPhoto || info.motion.has_value());
    if (info.motion && info.motion->hasEmbeddedVideo()) {
        const auto fileSize = quint64(parts.first.size());
        LICASA_FUZZ_CHECK(info.motion->embedded.offset <= fileSize);
        LICASA_FUZZ_CHECK(info.motion->embedded.length <= fileSize - info.motion->embedded.offset);
    }
    if (info.motion && !info.motion->externalVideoUrl.isEmpty()) {
        LICASA_FUZZ_CHECK(info.motion->externalVideoUrl.isLocalFile());
    }
    return 0;
}

} // namespace Licasa::Fuzz
