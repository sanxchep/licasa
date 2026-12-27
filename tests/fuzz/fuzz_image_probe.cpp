#include "fuzz_support.h"
#include "fuzz_targets.h"

#include "app/application_settings.h"
#include "imaging/image_probe.h"
#include "imaging/image_resource_policy.h"

#include <QUrl>

#include <iterator>

namespace Licasa::Fuzz {

// [u8 file extension][file]: the metadata probe run before a photo is shown.
LICASA_FUZZ_TARGET(imageProbe)
{
    ensureApplication();
    static const char* const extensions[] = {"png", "svg",  "svgz", "webp", "jpg", "tif", "bmp",
                                             "gif", "ico",  "xpm",  "pbm",  "ppm", "tga", "qoi",
                                             "jp2", "heic", "avif", "jxl",  "dng"};
    if (size < 1) {
        return 0;
    }
    static ViewerPreferences preferences;
    static ImageResourcePolicy policy(preferences);
    const QString name =
        QStringLiteral("probe.") + QLatin1String(extensions[data[0] % std::size(extensions)]);
    const QString path = workFile(name, bytesOf(data + 1, size - 1));
    ImageProbe probe(policy);
    probe.inspect(QUrl::fromLocalFile(path));
    removeWorkFile(name);
    return 0;
}

} // namespace Licasa::Fuzz
