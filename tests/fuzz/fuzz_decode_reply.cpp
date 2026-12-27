#include "fuzz_support.h"
#include "fuzz_targets.h"

#include "isolation/decode_protocol.h"

#include <QImage>

#include <cstring>
#include <vector>

// What Licasa parses of a decoder worker's answer. The file it was reading may have taken the
// worker over, so any bytes can arrive.
// [u32 shared memory size][u32 pixel budget][reply message]
namespace Licasa::Fuzz {
LICASA_FUZZ_TARGET(decodeReply)
{
    if (size < 8) {
        return 0;
    }
    quint32 shared = 0;
    quint32 budget = 0;
    std::memcpy(&shared, data, sizeof(shared));
    std::memcpy(&budget, data + sizeof(shared), sizeof(budget));
    shared %= 1U << 20;
    Isolation::Reply reply;
    Isolation::ReplyText text;
    if (!Isolation::parseReply(reinterpret_cast<const char*>(data + 8), size - 8, &reply, &text)) {
        return 0;
    }
    LICASA_FUZZ_CHECK(text.errorSource.size() == qsizetype(reply.errorSourceBytes));
    if (!Isolation::validImageLayout(reply, shared, budget)) {
        return 0;
    }
    // Everything an accepted layout describes must lie inside memory of exactly the shared size.
    std::vector<uchar> memory(shared);
    const QImage image(memory.data(), reply.imageWidth, reply.imageHeight, reply.bytesPerLine,
                       QImage::Format(reply.imageFormat));
    LICASA_FUZZ_CHECK(!image.isNull());
    const QImage copy = image.copy();
    const QImage converted = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QByteArray profile(reinterpret_cast<const char*>(memory.data()) +
                                 qsizetype(reply.bytesPerLine) * reply.imageHeight,
                             qsizetype(reply.profileBytes));
    LICASA_FUZZ_CHECK(!copy.isNull() && profile.size() == qsizetype(reply.profileBytes));
    return 0;
}
} // namespace Licasa::Fuzz
