#include "raw_proxy_handler.h"

#include "imaging/image_decode_contract.h"
#include "isolation/decode_protocol.h"
#include "isolation/worker_process.h"
#include "raw_errors.h"

#include <QColorSpace>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>

#include <atomic>
#include <fcntl.h>
#include <memory>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace Contract = Licasa::ImageDecodeContract;
namespace Errors = Licasa::RawErrors;
namespace Isolation = Licasa::Isolation;

namespace {
// Only guards against a decoder that never answers: a viewer's cancellation stops it sooner.
constexpr int metadataTimeoutMs = 20'000;
constexpr int readTimeoutMs = 600'000;
constexpr qint64 maximumCopiedInput = qint64(1) << 30;

// A descriptor the worker can read and not change. A file is opened again, so that the worker has
// its own read position; any other input is copied into shared memory.
int shareInput(QIODevice* device, qint64* origin)
{
    auto* file = qobject_cast<QFile*>(device);
    if (file && file->handle() >= 0) {
        struct stat info {};
        if (fstat(file->handle(), &info) == 0 && S_ISREG(info.st_mode)) {
            const QByteArray path = "/proc/self/fd/" + QByteArray::number(file->handle());
            const int descriptor = ::open(path.constData(), O_RDONLY | O_CLOEXEC);
            if (descriptor >= 0) {
                return descriptor;
            }
        }
    }
    const int memory = memfd_create("licasa-input", MFD_CLOEXEC);
    if (memory < 0) {
        return -1;
    }
    QByteArray block(1 << 20, Qt::Uninitialized);
    qint64 copied = 0;
    bool complete = true;
    for (;;) {
        const qint64 length = device->read(block.data(), block.size());
        if (length <= 0) {
            complete = length == 0;
            break;
        }
        copied += length;
        if (copied > maximumCopiedInput ||
            write(memory, block.constData(), size_t(length)) != length) {
            complete = false;
            break;
        }
    }
    device->seek(*origin);
    if (!complete) {
        close(memory);
        return -1;
    }
    *origin = 0;
    return memory;
}

// Words from the worker are only ever shown as plain text.
QString plainText(const QString& text)
{
    QString plain = text.left(512);
    for (QChar& character : plain) {
        if (character == u'<' || character == u'>' || character == u'&' ||
            (character.category() == QChar::Other_Control && character != u'\n')) {
            character = u' ';
        }
    }
    return plain;
}

struct Mapping {
    void* data = nullptr;
    size_t size = 0;
};

void releaseMapping(void* information)
{
    const std::unique_ptr<Mapping> mapping(static_cast<Mapping*>(information));
    munmap(mapping->data, mapping->size);
}

// The picture in the worker's sealed memory, without copying it. Writes stay private.
QImage sharedPicture(const Isolation::Reply& reply, int memory, quint64 maximumPixels)
{
    const quint64 bytes = Isolation::sealedBytes(memory);
    if (bytes == 0 || !Isolation::validImageLayout(reply, bytes, maximumPixels)) {
        return {};
    }
    auto mapping = std::make_unique<Mapping>();
    mapping->size = size_t(bytes);
    mapping->data = mmap(nullptr, mapping->size, PROT_READ | PROT_WRITE, MAP_PRIVATE, memory, 0);
    if (mapping->data == MAP_FAILED) {
        return {};
    }
#ifdef MADV_POPULATE_READ
    // Map the pages on this thread rather than on the one that draws them.
    madvise(mapping->data, mapping->size, MADV_POPULATE_READ);
#endif
    auto* pixels = static_cast<uchar*>(mapping->data);
    QImage image(pixels, reply.imageWidth, reply.imageHeight, reply.bytesPerLine,
                 QImage::Format(reply.imageFormat), releaseMapping, mapping.get());
    if (image.isNull()) {
        munmap(mapping->data, mapping->size);
        return {};
    }
    mapping.release(); // Now owned by the image.
    QColorSpace space(QColorSpace::SRgb);
    if (!(reply.flags & Isolation::StandardRgb) && reply.profileBytes > 0) {
        const QByteArray profile(reinterpret_cast<const char*>(pixels) +
                                     qsizetype(reply.bytesPerLine) * reply.imageHeight,
                                 qsizetype(reply.profileBytes));
        const QColorSpace embedded = QColorSpace::fromIccProfile(profile);
        if (embedded.isValid()) {
            space = embedded;
        }
    }
    image.setColorSpace(space);
    image.setDotsPerMeterX(reply.dotsPerMeterX);
    image.setDotsPerMeterY(reply.dotsPerMeterY);
    return image;
}

class IsolatedRawHandler final : public QImageIOHandler {
  public:
    // A worker that fails says nothing about the file. Claim the file all the same, so that Qt
    // does not pass it on to a reader inside the application, and let read() fail.
    bool canRead() const override
    {
        auto* handler = const_cast<IsolatedRawHandler*>(this);
        return handler->readMetadata() || handler->workerFailed_;
    }
    bool supportsOption(ImageOption option) const override
    {
        return option == Size || option == ScaledSize || option == ImageFormat ||
               option == Description;
    }
    QVariant option(ImageOption option) const override
    {
        if (option == ScaledSize) {
            return scaledSize_;
        }
        if (option == ImageFormat) {
            return QImage::Format_RGB888;
        }
        if (!const_cast<IsolatedRawHandler*>(this)->readMetadata()) {
            return {};
        }
        if (option == Size) {
            return size_;
        }
        if (option == Description) {
            return description_;
        }
        return {};
    }
    void setOption(ImageOption option, const QVariant& value) override
    {
        if (option == ScaledSize) {
            scaledSize_ = value.toSize();
        }
    }
    int imageCount() const override
    {
        return const_cast<IsolatedRawHandler*>(this)->readMetadata() ? 1 : 0;
    }

    bool read(QImage* output) override
    {
        if (!output || finished_ || !readMetadata() || !worker_ || Contract::cancelled(device())) {
            return false;
        }
        finished_ = true;
        Isolation::Request message = request(Isolation::Message::Read);
        const auto* presented = reinterpret_cast<const std::atomic_bool*>(
            device()->property(Contract::previewPresentedProperty).value<quintptr>());
        if (presented) {
            message.flags |= Isolation::AwaitPreview;
        }
        Isolation::Reply reply;
        int pixels = -1;
        const bool answered = worker_->send(message)
                                  ? receive(readTimeoutMs, presented, &reply, &pixels)
                                  : workerFailure(Errors::workerStopped);
        worker_.reset(); // One picture per worker: it stops as soon as its pixels are here.
        QImage image;
        if (answered && (reply.flags & Isolation::Succeeded) && !Contract::cancelled(device())) {
            image = sharedPicture(reply, pixels, maximumPixels_);
            if (image.isNull()) {
                fail(Errors::workerStopped);
            }
        }
        if (pixels >= 0) {
            close(pixels);
        }
        if (image.isNull()) {
            return false;
        }
        device()->setProperty(Contract::errorProperty, {});
        *output = std::move(image);
        return true;
    }

  private:
    bool fail(const char* message, const QString& argument = {})
    {
        if (device()) {
            const QString error = QCoreApplication::translate("RawHandler", message);
            device()->setProperty(Contract::errorProperty,
                                  argument.isEmpty() ? error : error.arg(argument));
        }
        return false;
    }

    bool workerFailure(const char* message)
    {
        workerFailed_ = true;
        return fail(message);
    }

    Isolation::Request request(Isolation::Message kind) const
    {
        QIODevice* input = device();
        Isolation::Request message;
        message.header.message = kind;
        message.pixelBudget = maximumPixels_;
        message.allocationLimitMiB = QImageReader::allocationLimit();
        message.scaledWidth = scaledSize_.width();
        message.scaledHeight = scaledSize_.height();
        message.flags =
            (input->property(Contract::fullDetailProperty).toBool() ? Isolation::FullDetail : 0U) |
            (input->property(Contract::rawFastDevelopmentProperty).toBool() ? Isolation::RawFast
                                                                            : 0U) |
            (input->property(Contract::rawInteractiveDevelopmentProperty).toBool()
                 ? Isolation::RawInteractive
                 : 0U);
        if (const auto* file = qobject_cast<const QFile*>(input)) {
            const QByteArray suffix = QFileInfo(file->fileName()).suffix().toLower().toLatin1();
            qstrncpy(message.suffix, suffix.constData(), sizeof(message.suffix));
        }
        return message;
    }

    // Waits for the worker's answer and records what the reader found, or why there is none.
    bool receive(int timeoutMs, const std::atomic_bool* presented, Isolation::Reply* reply,
                 int* pixels)
    {
        QByteArray message;
        int descriptor = -1;
        const auto outcome =
            worker_->receive(&message, &descriptor, {device(), presented, timeoutMs});
        Isolation::ReplyText text;
        if (outcome == Isolation::WorkerProcess::Outcome::Answered &&
            Isolation::parseReply(message.constData(), size_t(message.size()), reply, &text)) {
            if (pixels) {
                *pixels = descriptor;
            } else if (descriptor >= 0) {
                close(descriptor);
            }
            apply(*reply, text);
            return true;
        }
        if (descriptor >= 0) {
            close(descriptor);
        }
        worker_.reset();
        switch (outcome) {
        case Isolation::WorkerProcess::Outcome::Cancelled:
            return fail(Errors::cancelled);
        case Isolation::WorkerProcess::Outcome::TimedOut:
            return workerFailure(Errors::workerStalled);
        case Isolation::WorkerProcess::Outcome::Unavailable:
            return workerFailure(Errors::workerUnavailable);
        default:
            return workerFailure(Errors::workerStopped);
        }
    }

    // The state the reader would have left on the input had it run here.
    void apply(const Isolation::Reply& reply, const Isolation::ReplyText& text)
    {
        QIODevice* input = device();
        description_ = plainText(text.description);
        if (!text.errorSource.isEmpty()) {
            const char* message = Errors::damaged;
            for (const char* known : Errors::all) {
                if (text.errorSource == known) {
                    message = known;
                    break;
                }
            }
            fail(message, plainText(text.errorArgument));
        }
        if (reply.flags & Isolation::PreviewFirst) {
            input->setProperty(Contract::previewFirstProperty, true);
            input->setProperty(Contract::sensorSizeProperty,
                               QSize(reply.sensorWidth, reply.sensorHeight));
            input->setProperty(Contract::rawPreviewCandidateProperty,
                               bool(reply.flags & Isolation::PreviewCandidate));
        }
        if (reply.flags & Isolation::ScalableJpeg) {
            input->setProperty(Contract::scalableEmbeddedJpegProperty, true);
        }
        if (reply.previewWidth > 0 && reply.previewHeight > 0) {
            input->setProperty(Contract::embeddedPreviewSizeProperty,
                               QSize(reply.previewWidth, reply.previewHeight));
        }
        if (reply.flags & Isolation::DemosaicKnown) {
            input->setProperty("_licasaRawDemosaic", bool(reply.flags & Isolation::Demosaiced));
        }
        if (reply.nativeRasterPixels) {
            input->setProperty("_licasaNativeRasterPixels", reply.nativeRasterPixels);
        }
    }

    bool readMetadata()
    {
        if (metadataRead_) {
            return size_.isValid();
        }
        metadataRead_ = true;
        if (!device() || device()->isSequential() || Contract::cancelled(device())) {
            return false;
        }
        maximumPixels_ = Contract::pixelBudget(device());
        bool installed = false;
        worker_ = Isolation::WorkerProcess::acquire(&installed);
        if (!worker_) {
            return workerFailure(installed ? Errors::workerUnavailable : Errors::missingDecoder);
        }
        Isolation::Request message = request(Isolation::Message::Metadata);
        qint64 origin = device()->pos();
        const int descriptor = shareInput(device(), &origin);
        if (descriptor < 0) {
            worker_.reset();
            return workerFailure(Errors::workerUnavailable);
        }
        message.origin = origin;
        const bool sent = worker_->send(message, descriptor);
        close(descriptor);
        Isolation::WorkerProcess::keepSpare();
        Isolation::Reply reply;
        if (!(sent ? receive(metadataTimeoutMs, nullptr, &reply, nullptr)
                   : workerFailure(Errors::workerStopped))) {
            worker_.reset();
            return false;
        }
        if ((reply.flags & Isolation::Succeeded) && reply.width > 0 && reply.height > 0) {
            size_ = QSize(reply.width, reply.height);
        } else {
            worker_.reset();
        }
        return size_.isValid();
    }

    bool metadataRead_ = false;
    bool finished_ = false;
    bool workerFailed_ = false;
    quint64 maximumPixels_ = 0;
    QSize size_;
    QSize scaledSize_;
    QString description_;
    std::unique_ptr<Isolation::WorkerProcess> worker_;
};
} // namespace

QImageIOHandler* Licasa::createIsolatedRawHandler(QIODevice* device, const QByteArray& format)
{
    auto* handler = new IsolatedRawHandler;
    handler->setDevice(device);
    handler->setFormat(format);
    return handler;
}
