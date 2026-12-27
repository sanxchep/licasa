#pragma once

#include "imaging/image_decode_contract.h"

#include <QByteArray>
#include <QImage>
#include <QSize>
#include <QString>

#include <cerrno>
#include <cstddef>
#include <cstring>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <type_traits>
#include <unistd.h>

// The messages between Licasa and a decoder worker, one per SOCK_SEQPACKET datagram. Both ends
// are built from one source, so the layout is the ABI; the version only rejects a worker left
// behind by another installation. The worker parses hostile files: check everything it sends.
namespace Licasa::Isolation {

inline constexpr quint32 protocolMagic = 0x4443494c;
inline constexpr quint32 protocolVersion = 1;
// The worker finds its end of the connection here.
inline constexpr int workerChannel = 3;
inline constexpr std::size_t maximumMessageBytes = 16 * 1024;
inline constexpr quint32 maximumProfileBytes = 16 * 1024 * 1024;

enum class Message : quint32 {
    Ready = 1,   // worker: the sandbox is in force
    Unavailable, // worker: it could not set the sandbox up and reads nothing
    Metadata,    // request, with the picture's descriptor
    Read,        // request
    Presented,   // the embedded preview reached the screen
    Reply,       // answer to Metadata or Read; Read may carry the pixels' descriptor
};

enum RequestFlag : quint32 {
    FullDetail = 1,
    RawFast = 2,
    RawInteractive = 4,
    // A Presented message will follow once the embedded preview is on screen.
    AwaitPreview = 8,
};

enum ReplyFlag : quint32 {
    Succeeded = 1,
    PreviewFirst = 2,
    PreviewCandidate = 4,
    ScalableJpeg = 8,
    DemosaicKnown = 16,
    Demosaiced = 32,
    StandardRgb = 64,
};

struct Header {
    quint32 magic = protocolMagic;
    quint32 version = protocolVersion;
    Message message = Message::Ready;
    quint32 reserved = 0;
};

struct Request {
    Header header;
    quint64 pixelBudget = 0;
    qint64 origin = 0;
    qint32 scaledWidth = -1;
    qint32 scaledHeight = -1;
    qint32 allocationLimitMiB = 0;
    quint32 flags = 0;
    char suffix[16] = {};
};

// Followed by three UTF-8 strings: which message an error is, that message's argument, and the
// description. The pixels and their colour profile are in shared memory.
struct Reply {
    Header header;
    quint64 nativeRasterPixels = 0;
    quint32 flags = 0;
    qint32 width = 0;
    qint32 height = 0;
    qint32 sensorWidth = 0;
    qint32 sensorHeight = 0;
    qint32 previewWidth = 0;
    qint32 previewHeight = 0;
    qint32 imageWidth = 0;
    qint32 imageHeight = 0;
    qint32 bytesPerLine = 0;
    qint32 imageFormat = 0;
    qint32 dotsPerMeterX = 0;
    qint32 dotsPerMeterY = 0;
    quint32 profileBytes = 0;
    quint32 errorSourceBytes = 0;
    quint32 errorArgumentBytes = 0;
    quint32 descriptionBytes = 0;
    quint32 reserved = 0;
};

static_assert(std::is_trivially_copyable_v<Request> && sizeof(Request) == 64);
static_assert(std::is_trivially_copyable_v<Reply> && sizeof(Reply) == 96);

struct ReplyText {
    QByteArray errorSource;
    QString errorArgument;
    QString description;
};

inline bool validHeader(const Header& header)
{
    return header.magic == protocolMagic && header.version == protocolVersion;
}

inline bool parseReply(const char* data, std::size_t size, Reply* reply, ReplyText* text)
{
    if (size < sizeof(Reply) || size > maximumMessageBytes) {
        return false;
    }
    std::memcpy(reply, data, sizeof(Reply));
    const quint64 strings =
        quint64(reply->errorSourceBytes) + reply->errorArgumentBytes + reply->descriptionBytes;
    if (!validHeader(reply->header) || reply->header.message != Message::Reply ||
        sizeof(Reply) + strings != size) {
        return false;
    }
    const char* next = data + sizeof(Reply);
    const auto take = [&next](quint32 length) {
        const QByteArray bytes(next, qsizetype(length));
        next += length;
        return bytes;
    };
    text->errorSource = take(reply->errorSourceBytes);
    text->errorArgument = QString::fromUtf8(take(reply->errorArgumentBytes));
    text->description = QString::fromUtf8(take(reply->descriptionBytes));
    return true;
}

// The size of memory that nobody can change any more, or 0 for any other descriptor. Only such
// memory is mapped.
inline quint64 sealedBytes(int descriptor)
{
    constexpr int sealed = F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE;
    // Ordinary files cannot answer: their -1 would otherwise pass as every seal being set.
    const int seals = descriptor < 0 ? -1 : fcntl(descriptor, F_GET_SEALS);
    struct stat info {};
    if (seals < 0 || (seals & sealed) != sealed || fstat(descriptor, &info) != 0 ||
        info.st_size <= 0) {
        return 0;
    }
    return quint64(info.st_size);
}

// The picture and its colour profile must lie inside the memory the worker shared.
inline bool validImageLayout(const Reply& reply, quint64 sharedBytes, quint64 pixelBudget)
{
    if (reply.imageFormat <= QImage::Format_Invalid || reply.imageFormat >= QImage::NImageFormats) {
        return false;
    }
    const auto format = QImage::Format(reply.imageFormat);
    const QSize size(reply.imageWidth, reply.imageHeight);
    if (ImageDecodeContract::hasPalette(format) ||
        !ImageDecodeContract::allows(size, pixelBudget) || reply.bytesPerLine <= 0 ||
        reply.bytesPerLine % 4 != 0) {
        return false;
    }
    const quint64 bits = QImage::toPixelFormat(format).bitsPerPixel();
    return bits > 0 && quint64(reply.bytesPerLine) * 8 >= quint64(size.width()) * bits &&
           reply.profileBytes <= maximumProfileBytes &&
           quint64(reply.bytesPerLine) * quint64(size.height()) + reply.profileBytes <= sharedBytes;
}

// Sends one message with at most one descriptor. False means the other end is gone.
inline bool sendMessage(int channel, const void* bytes, std::size_t size, int descriptor = -1)
{
    iovec part{const_cast<void*>(bytes), size};
    msghdr message{};
    message.msg_iov = &part;
    message.msg_iovlen = 1;
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))] = {};
    if (descriptor >= 0) {
        message.msg_control = control;
        message.msg_controllen = sizeof(control);
        cmsghdr* header = CMSG_FIRSTHDR(&message);
        header->cmsg_level = SOL_SOCKET;
        header->cmsg_type = SCM_RIGHTS;
        header->cmsg_len = CMSG_LEN(sizeof(int));
        std::memcpy(CMSG_DATA(header), &descriptor, sizeof(int));
    }
    for (;;) {
        const ssize_t sent = sendmsg(channel, &message, MSG_NOSIGNAL);
        if (sent >= 0) {
            return std::size_t(sent) == size;
        }
        if (errno != EINTR) {
            return false;
        }
    }
}

// Returns the message size, 0 at the end of the connection and -1 on an error, a cut-off message
// or unexpected descriptors. At most one descriptor is accepted, and only if asked for.
inline ssize_t receiveMessage(int channel, void* bytes, std::size_t capacity, int* descriptor)
{
    if (descriptor) {
        *descriptor = -1;
    }
    iovec part{bytes, capacity};
    msghdr message{};
    message.msg_iov = &part;
    message.msg_iovlen = 1;
    alignas(cmsghdr) char control[CMSG_SPACE(4 * sizeof(int))] = {};
    message.msg_control = control;
    message.msg_controllen = sizeof(control);
    ssize_t received = -1;
    do {
        received = recvmsg(channel, &message, MSG_CMSG_CLOEXEC);
    } while (received < 0 && errno == EINTR);
    if (received < 0) {
        return -1;
    }
    bool unexpected = false;
    for (cmsghdr* header = CMSG_FIRSTHDR(&message); header;
         header = CMSG_NXTHDR(&message, header)) {
        if (header->cmsg_level != SOL_SOCKET || header->cmsg_type != SCM_RIGHTS) {
            continue;
        }
        const std::size_t count = (header->cmsg_len - CMSG_LEN(0)) / sizeof(int);
        for (std::size_t index = 0; index < count; ++index) {
            int passed = -1;
            std::memcpy(&passed, CMSG_DATA(header) + index * sizeof(int), sizeof(int));
            if (descriptor && *descriptor < 0) {
                *descriptor = passed;
            } else {
                close(passed);
                unexpected = true;
            }
        }
    }
    if (unexpected || (message.msg_flags & (MSG_TRUNC | MSG_CTRUNC))) {
        if (descriptor && *descriptor >= 0) {
            close(*descriptor);
            *descriptor = -1;
        }
        return -1;
    }
    return received;
}

} // namespace Licasa::Isolation
