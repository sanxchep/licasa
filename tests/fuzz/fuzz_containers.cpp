#include "fuzz_support.h"
#include "fuzz_targets.h"

#include "plugins/container_signatures.h"

#include <QBuffer>

namespace Licasa::Fuzz {

// The header checks that decide which reader opens a file.
LICASA_FUZZ_TARGET(containerMetadata)
{
    ensureApplication();
    QByteArray bytes = bytesOf(data, size);
    QBuffer device(&bytes);
    LICASA_FUZZ_CHECK(device.open(QIODevice::ReadOnly));
    ContainerSignatures::avifSignature(&device);
    ContainerSignatures::heifSignature(&device);
    LICASA_FUZZ_CHECK(device.pos() == 0);
    return 0;
}

} // namespace Licasa::Fuzz
