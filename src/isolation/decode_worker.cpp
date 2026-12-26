// Decodes one picture for Licasa in a sandboxed process. Only Licasa starts it, with the
// connection on workerChannel and its plugin directories as arguments.

#include "decode_protocol.h"
#include "worker_sandbox.h"

#include "imaging/image_decode_contract.h"
#include "plugins/image_plugin_loader.h"
#include "plugins/raw_errors.h"

#include <QBuffer>
#include <QColorSpace>
#include <QCoreApplication>
#include <QFile>
#include <QImageReader>
#include <QStringList>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <string>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace Contract = Licasa::ImageDecodeContract;
using namespace Licasa::Isolation;

namespace {
struct Incoming {
    Request request;
    int descriptor = -1;
};

std::mutex queueMutex;
std::condition_variable queueFilled;
std::deque<Incoming> queue;
std::atomic_bool previewPresented{false};

// Reads the connection for as long as the worker lives, so that a picture still being developed
// hears that its preview is shown, and a worker whose application is gone stops at once.
void readConnection()
{
    for (;;) {
        std::array<char, sizeof(Request) + 1> bytes{};
        Incoming incoming;
        const ssize_t size =
            receiveMessage(workerChannel, bytes.data(), bytes.size(), &incoming.descriptor);
        if (size <= 0) {
            _exit(0);
        }
        if (std::size_t(size) != sizeof(Request)) {
            _exit(1);
        }
        std::memcpy(&incoming.request, bytes.data(), sizeof(Request));
        if (!validHeader(incoming.request.header)) {
            _exit(1);
        }
        if (incoming.request.header.message == Message::Presented) {
            previewPresented.store(true, std::memory_order_release);
            continue;
        }
        // The flag belongs to one Read; a Presented for it can only arrive after it.
        previewPresented.store(false, std::memory_order_release);
        {
            const std::lock_guard<std::mutex> lock(queueMutex);
            queue.push_back(incoming);
        }
        queueFilled.notify_one();
    }
}

Incoming nextRequest()
{
    std::unique_lock<std::mutex> lock(queueMutex);
    queueFilled.wait(lock, [] { return !queue.empty(); });
    const Incoming next = queue.front();
    queue.pop_front();
    return next;
}

bool writeAll(int descriptor, const char* data, std::size_t size)
{
    while (size > 0) {
        const ssize_t written = write(descriptor, data, std::min<std::size_t>(size, 1U << 30));
        if (written < 0 && errno == EINTR) {
            continue;
        }
        if (written <= 0) {
            return false;
        }
        data += written;
        size -= std::size_t(written);
    }
    return true;
}

// The pixels, then the colour profile, in shared memory that nobody can change once sealed.
int share(const QImage& image, Reply* reply)
{
    QByteArray profile;
    const QColorSpace space = image.colorSpace();
    if (space.isValid()) {
        profile = space.iccProfile();
        if (profile == QColorSpace(QColorSpace::SRgb).iccProfile() ||
            profile.size() > qsizetype(maximumProfileBytes)) {
            profile.clear();
            reply->flags |= StandardRgb;
        }
    }
    const int memory = memfd_create("licasa-picture", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (memory < 0) {
        return -1;
    }
    if (!writeAll(memory, reinterpret_cast<const char*>(image.constBits()),
                  std::size_t(image.sizeInBytes())) ||
        !writeAll(memory, profile.constData(), std::size_t(profile.size())) ||
        fcntl(memory, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE | F_SEAL_SEAL) != 0) {
        close(memory);
        return -1;
    }
    reply->imageWidth = image.width();
    reply->imageHeight = image.height();
    reply->bytesPerLine = qint32(image.bytesPerLine());
    reply->imageFormat = image.format();
    reply->dotsPerMeterX = image.dotsPerMeterX();
    reply->dotsPerMeterY = image.dotsPerMeterY();
    reply->profileBytes = quint32(profile.size());
    return memory;
}

class Decoder {
  public:
    // False on a request out of order.
    bool serve(const Incoming& incoming)
    {
        const Request& request = incoming.request;
        if (request.header.message == Message::Metadata) {
            if (handler_ || incoming.descriptor < 0 ||
                !input_.open(incoming.descriptor, QIODevice::ReadOnly,
                             QFileDevice::AutoCloseHandle) ||
                !input_.seek(request.origin)) {
                return false;
            }
            input_.setProperty(
                Contract::sourceSuffixProperty,
                QString::fromLatin1(request.suffix,
                                    qstrnlen(request.suffix, sizeof(request.suffix))));
            apply(request);
            handler_.reset(Licasa::loadImageHandler(QStringLiteral("licasa_raw"), &input_,
                                                    QByteArrayLiteral("dng")));
            return answer(handler_->canRead(), {});
        }
        if (request.header.message != Message::Read || !handler_ || incoming.descriptor >= 0) {
            return false;
        }
        apply(request);
        const QSize scaled(request.scaledWidth, request.scaledHeight);
        if (scaled.isValid()) {
            handler_->setOption(QImageIOHandler::ScaledSize, scaled);
        }
        QImage image;
        const bool succeeded = handler_->read(&image);
        return answer(succeeded, std::move(image));
    }

  private:
    void apply(const Request& request)
    {
        input_.setProperty(Contract::pixelBudgetProperty, QVariant::fromValue(request.pixelBudget));
        input_.setProperty(Contract::fullDetailProperty, bool(request.flags & FullDetail));
        input_.setProperty(Contract::rawFastDevelopmentProperty, bool(request.flags & RawFast));
        input_.setProperty(Contract::rawInteractiveDevelopmentProperty,
                           bool(request.flags & RawInteractive));
        const std::atomic_bool* presented =
            request.flags & AwaitPreview ? &previewPresented : nullptr;
        input_.setProperty(Contract::previewPresentedProperty,
                           QVariant::fromValue(reinterpret_cast<quintptr>(presented)));
        QImageReader::setAllocationLimit(request.allocationLimitMiB);
    }

    // What the reader left on its input, and the picture if there is one.
    bool answer(bool succeeded, QImage image)
    {
        Reply reply;
        reply.header.message = Message::Reply;
        QByteArray error;
        QByteArray argument;
        int pixels = -1;
        if (succeeded && !image.isNull()) {
            if (Contract::hasPalette(image.format())) {
                image.convertTo(image.hasAlphaChannel() ? QImage::Format_ARGB32
                                                        : QImage::Format_RGB32);
            }
            pixels = share(image, &reply);
            if (pixels < 0) {
                succeeded = false;
                error = Licasa::RawErrors::outOfMemory;
            }
        }
        if (succeeded) {
            reply.flags |= Succeeded;
        }
        if (input_.property(Contract::previewFirstProperty).toBool()) {
            reply.flags |= PreviewFirst;
        }
        if (input_.property(Contract::rawPreviewCandidateProperty).toBool()) {
            reply.flags |= PreviewCandidate;
        }
        if (input_.property(Contract::scalableEmbeddedJpegProperty).toBool()) {
            reply.flags |= ScalableJpeg;
        }
        const QVariant demosaic = input_.property("_licasaRawDemosaic");
        if (demosaic.isValid()) {
            reply.flags |= DemosaicKnown | (demosaic.toBool() ? Demosaiced : 0U);
        }
        reply.nativeRasterPixels = input_.property("_licasaNativeRasterPixels").toULongLong();
        const QSize sensor = input_.property(Contract::sensorSizeProperty).toSize();
        reply.sensorWidth = sensor.width();
        reply.sensorHeight = sensor.height();
        const QSize preview = input_.property(Contract::embeddedPreviewSizeProperty).toSize();
        reply.previewWidth = preview.width();
        reply.previewHeight = preview.height();
        const QSize size = handler_->option(QImageIOHandler::Size).toSize();
        reply.width = size.width();
        reply.height = size.height();

        if (error.isEmpty() && !input_.property(Contract::errorProperty).toString().isEmpty()) {
            error = input_.property(Contract::errorSourceProperty).toByteArray();
            // The plugin loader's own message has no source apart from its text.
            if (error.isEmpty()) {
                error = input_.property(Contract::errorProperty).toString().toUtf8();
            }
            argument = input_.property(Contract::errorArgumentProperty).toString().toUtf8();
        }
        const QByteArray description =
            handler_->option(QImageIOHandler::Description).toString().toUtf8().left(4096);
        error.truncate(1024);
        argument.truncate(1024);
        reply.errorSourceBytes = quint32(error.size());
        reply.errorArgumentBytes = quint32(argument.size());
        reply.descriptionBytes = quint32(description.size());
        QByteArray message(reinterpret_cast<const char*>(&reply), sizeof(reply));
        message += error + argument + description;
        const bool sent =
            sendMessage(workerChannel, message.constData(), std::size_t(message.size()), pixels);
        if (pixels >= 0) {
            close(pixels);
        }
        return sent;
    }

    QFile input_;
    std::unique_ptr<QImageIOHandler> handler_;
};

// Every library the decoder may load has to be in memory before files can no longer be opened.
void preload()
{
    delete Licasa::loadImageHandler(QStringLiteral("licasa_raw"), nullptr,
                                    QByteArrayLiteral("dng"));
    // Readers of the embedded previews.
    for (const char* format : {"jpeg", "jxl"}) {
        QBuffer empty;
        empty.open(QIODevice::ReadOnly);
        QImageReader reader(&empty, format);
        reader.setAutoDetectImageFormat(false);
        reader.canRead();
    }
}

bool sendHeader(Message message)
{
    Header header;
    header.message = message;
    return sendMessage(workerChannel, &header, sizeof(header));
}
} // namespace

int main(int argc, char** argv)
{
    if (fcntl(workerChannel, F_GETFD) < 0) {
        std::fprintf(stderr, "licasa-decode-worker is started by Licasa.\n");
        return 2;
    }
#ifdef SYS_close_range
    // Whatever the decoder is made to do, it holds nothing it was not given.
    syscall(SYS_close_range, unsigned(workerChannel) + 1, ~0U, 0U);
#endif
    QCoreApplication application(argc, argv);
    QStringList paths;
    for (int index = 1; index < argc; ++index) {
        paths.append(QFile::decodeName(argv[index]));
    }
    QCoreApplication::setLibraryPaths(paths);
    preload();
    std::string failure;
    if (!sandboxDecodeWorker(&failure)) {
        std::fprintf(stderr, "licasa-decode-worker: %s\n", failure.c_str());
        sendHeader(Message::Unavailable);
        return 3;
    }
    if (!sendHeader(Message::Ready)) {
        return 0;
    }
    std::thread(readConnection).detach();
    Decoder decoder;
    for (;;) {
        if (!decoder.serve(nextRequest())) {
            _exit(1);
        }
    }
}
