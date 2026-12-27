#include "imaging/compressed_input.h"

#include <QByteArray>
#include <QFile>
#include <QString>
#include <zlib.h>

namespace Licasa {
namespace {
// As much as the fast SVGZ path admits.
constexpr quint64 maximumInflatedBytes = 512ULL * 1024 * 1024;
} // namespace

bool inflatesWithinLimit(const QString& path)
{
    QFile file(path);
    // What cannot be opened is the reader's to report.
    if (!file.open(QIODevice::ReadOnly) || file.peek(2) != QByteArray::fromHex("1f8b")) {
        return true;
    }
    z_stream stream{};
    if (inflateInit2(&stream, 16 + MAX_WBITS) != Z_OK) {
        return false;
    }
    QByteArray compressed(64 * 1024, Qt::Uninitialized);
    QByteArray plain(256 * 1024, Qt::Uninitialized);
    quint64 inflated = 0;
    while (inflated <= maximumInflatedBytes) {
        stream.next_out = reinterpret_cast<Bytef*>(plain.data());
        stream.avail_out = uInt(plain.size());
        const int result = inflate(&stream, Z_NO_FLUSH);
        inflated += quint64(plain.size()) - stream.avail_out;
        if (result == Z_STREAM_END) {
            // Count a following member too, in case a reader goes on into it.
            inflateReset(&stream);
        } else if (result != Z_OK && result != Z_BUF_ERROR) {
            break; // No reader gets past the damage either.
        }
        if (stream.avail_in == 0 && stream.avail_out != 0) {
            const qint64 read = file.read(compressed.data(), compressed.size());
            if (read <= 0) {
                break;
            }
            stream.next_in = reinterpret_cast<Bytef*>(compressed.data());
            stream.avail_in = uInt(read);
        }
    }
    inflateEnd(&stream);
    return inflated <= maximumInflatedBytes;
}
} // namespace Licasa
