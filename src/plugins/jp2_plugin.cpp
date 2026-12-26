#include "imaging/image_decode_contract.h"
#include "imaging/planar_rgb_pack.h"

#include <QColorSpace>
#include <QElapsedTimer>
#include <QFile>
#include <QIODevice>
#include <QImage>
#include <QImageIOHandler>
#include <QImageIOPlugin>
#include <QThread>
#include <QtEndian>

#include <openjpeg.h>

#include <algorithm>
#include <atomic>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <system_error>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {
constexpr uchar jp2Signature[] = {0, 0, 0, 12, 0x6a, 0x50, 0x20, 0x20, 13, 10, 0x87, 10};
constexpr uchar j2kSignature[] = {0xff, 0x4f, 0xff, 0x51};
constexpr quint64 maximumSourcePixels = 1000ull * 1000 * 1000;

QSize codestreamSize(QFile* file, OPJ_CODEC_FORMAT format)
{
    if (!file || !file->isOpen() || file->isSequential()) {
        return {};
    }
    const qint64 savedPosition = file->pos();
    const qint64 fileLength = file->size();
    qint64 codestream = 0;
    qint64 end = fileLength;
    if (format == OPJ_CODEC_JP2) {
        // Walk top-level boxes without loading their payloads. The codestream's
        // SIZ marker, rather than the JP2 image header, controls native decode.
        qint64 position = 0;
        bool found = false;
        for (int box = 0; box < 256 && position <= fileLength - 8; ++box) {
            if (!file->seek(position)) {
                break;
            }
            const QByteArray header = file->read(8);
            if (header.size() != 8) {
                break;
            }
            const auto* bytes = reinterpret_cast<const uchar*>(header.constData());
            const quint32 shortLength = qFromBigEndian<quint32>(bytes);
            qint64 headerLength = 8;
            quint64 boxLength = shortLength;
            if (shortLength == 1) {
                const QByteArray extended = file->read(8);
                if (extended.size() != 8) {
                    break;
                }
                boxLength =
                    qFromBigEndian<quint64>(reinterpret_cast<const uchar*>(extended.constData()));
                headerLength = 16;
            } else if (shortLength == 0) {
                boxLength = quint64(fileLength - position);
            }
            if (boxLength < quint64(headerLength) || boxLength > quint64(fileLength - position)) {
                break;
            }
            if (header.mid(4, 4) == "jp2c") {
                codestream = position + headerLength;
                end = position + qint64(boxLength);
                found = true;
                break;
            }
            position += qint64(boxLength);
        }
        if (!found) {
            file->seek(savedPosition);
            return {};
        }
    } else if (format != OPJ_CODEC_J2K) {
        file->seek(savedPosition);
        return {};
    }
    QSize size;
    if (end - codestream >= 42 && file->seek(codestream)) {
        const QByteArray header = file->read(42);
        if (header.size() == 42) {
            const auto* bytes = reinterpret_cast<const uchar*>(header.constData());
            const quint16 markerLength = qFromBigEndian<quint16>(bytes + 4);
            const quint16 components = qFromBigEndian<quint16>(bytes + 40);
            const quint32 x1 = qFromBigEndian<quint32>(bytes + 8);
            const quint32 y1 = qFromBigEndian<quint32>(bytes + 12);
            const quint32 x0 = qFromBigEndian<quint32>(bytes + 16);
            const quint32 y0 = qFromBigEndian<quint32>(bytes + 20);
            if (bytes[0] == 0xff && bytes[1] == 0x4f && bytes[2] == 0xff && bytes[3] == 0x51 &&
                components >= 1 && components <= 4 && markerLength == 38 + 3 * components &&
                quint64(markerLength) + 4 <= quint64(end - codestream) && x1 > x0 && y1 > y0 &&
                x1 - x0 <= quint32(std::numeric_limits<int>::max()) &&
                y1 - y0 <= quint32(std::numeric_limits<int>::max())) {
                size = QSize(int(x1 - x0), int(y1 - y0));
            }
        }
    }
    file->seek(savedPosition);
    return size;
}

OPJ_CODEC_FORMAT formatFromSignature(QIODevice* device)
{
    if (!device || !device->isReadable()) {
        return OPJ_CODEC_UNKNOWN;
    }
    const QByteArray bytes = device->peek(12);
    if (bytes.size() >= 12 && std::equal(std::begin(jp2Signature), std::end(jp2Signature),
                                         reinterpret_cast<const uchar*>(bytes.constData()))) {
        return OPJ_CODEC_JP2;
    }
    if (bytes.size() >= 4 && std::equal(std::begin(j2kSignature), std::end(j2kSignature),
                                        reinterpret_cast<const uchar*>(bytes.constData()))) {
        return OPJ_CODEC_J2K;
    }
    return OPJ_CODEC_UNKNOWN;
}

void ignoreOpenJpegMessage(const char*, void*) {}

// Keeps OpenJPEG's last error, shortened, to explain a failed read. Decoder threads may report
// at the same time.
void keepOpenJpegError(const char* message, void* cause)
{
    static std::mutex mutex;
    const std::lock_guard<std::mutex> lock(mutex);
    *static_cast<QByteArray*>(cause) =
        QByteArray(message, qsizetype(qstrnlen(message, 200))).trimmed();
}

OPJ_SIZE_T readFile(void* buffer, OPJ_SIZE_T count, void* userData)
{
    auto* file = static_cast<QFile*>(userData);
    const qint64 read = file->read(static_cast<char*>(buffer), qint64(count));
    return read > 0 ? OPJ_SIZE_T(read) : OPJ_SIZE_T(-1);
}

OPJ_OFF_T skipFile(OPJ_OFF_T count, void* userData)
{
    auto* file = static_cast<QFile*>(userData);
    const qint64 position = file->pos();
    if (count < -position || count > file->size() - position || !file->seek(position + count)) {
        return -1;
    }
    return count;
}

OPJ_BOOL seekFile(OPJ_OFF_T position, void* userData)
{
    auto* file = static_cast<QFile*>(userData);
    return position >= 0 && position <= file->size() && file->seek(position) ? OPJ_TRUE : OPJ_FALSE;
}

struct Decoder {
    // Declared before the codec, which writes to them.
    QByteArray cause;
    bool overBudget = false;
    std::unique_ptr<opj_stream_t, decltype(&opj_stream_destroy)> stream{nullptr,
                                                                        &opj_stream_destroy};
    std::unique_ptr<opj_codec_t, decltype(&opj_destroy_codec)> codec{nullptr, &opj_destroy_codec};
    std::unique_ptr<opj_image_t, decltype(&opj_image_destroy)> image{nullptr, &opj_image_destroy};

    bool open(QFile* file, OPJ_CODEC_FORMAT format, int reduce,
              quint64 maximumDecodedPixels = maximumSourcePixels, int maximumThreads = 8)
    {
        if (!file || !file->seek(0)) {
            return false;
        }
        stream.reset(opj_stream_create(64 * 1024, OPJ_TRUE));
        codec.reset(opj_create_decompress(format));
        if (!stream || !codec) {
            return false;
        }
        opj_stream_set_read_function(stream.get(), readFile);
        opj_stream_set_skip_function(stream.get(), skipFile);
        opj_stream_set_seek_function(stream.get(), seekFile);
        opj_stream_set_user_data(stream.get(), file, nullptr);
        opj_stream_set_user_data_length(stream.get(), OPJ_UINT64(file->size()));
        opj_set_info_handler(codec.get(), ignoreOpenJpegMessage, nullptr);
        opj_set_warning_handler(codec.get(), ignoreOpenJpegMessage, nullptr);
        opj_set_error_handler(codec.get(), keepOpenJpegError, &cause);
        opj_dparameters_t parameters;
        opj_set_default_decoder_parameters(&parameters);
        parameters.cp_reduce = OPJ_UINT32(reduce);
        if (!opj_setup_decoder(codec.get(), &parameters)) {
            return false;
        }
        opj_codec_set_threads(codec.get(),
                              std::min(maximumThreads, std::max(1, opj_get_num_cpus())));
        opj_image_t* rawImage = nullptr;
        if (!opj_read_header(stream.get(), codec.get(), &rawImage)) {
            return false;
        }
        image.reset(rawImage);
        if (!image || image->x1 <= image->x0 || image->y1 <= image->y0 ||
            quint64(image->x1 - image->x0) * (image->y1 - image->y0) > maximumSourcePixels ||
            image->numcomps == 0 || image->numcomps == 2 || image->numcomps > 4) {
            return false;
        }
        // cp_reduce applies during decode, after the header is read. Admit the
        // native component dimensions for this attempt before OpenJPEG allocates
        // their sample buffers. The fallback loop must make the same check.
        const quint64 divisor = quint64(1) << reduce;
        for (OPJ_UINT32 index = 0; index < image->numcomps; ++index) {
            const auto& component = image->comps[index];
            const quint64 width = (quint64(component.w) + divisor - 1) / divisor;
            const quint64 height = (quint64(component.h) + divisor - 1) / divisor;
            if (width == 0 || height == 0 || width * height > maximumDecodedPixels) {
                overBudget = width * height > maximumDecodedPixels;
                return false;
            }
        }
        return true;
    }

    bool decode()
    {
        return opj_decode(codec.get(), stream.get(), image.get()) &&
               opj_end_decompress(codec.get(), stream.get());
    }
};

// sYCC samples (Y, Cb, Cr in red, green and blue) to RGB, as OpenJPEG's own colour code does.
// The whole decode and the tile reader share it: OpenJPEG reports sYCC only after decoding.
void syccToRgb(int& r, int& g, int& b)
{
    const int cb = g - 128;
    const int cr = b - 128;
    g = std::clamp(r - ((88 * cb + 183 * cr) >> 8), 0, 255);
    b = std::clamp(r + ((454 * cb) >> 8), 0, 255);
    r = std::clamp(r + ((359 * cr) >> 8), 0, 255);
}

// One row of 8-bit sYCC samples to RGB with the same arithmetic as syccToRgb(). A plain loop
// without branches, which the compiler vectorises.
template <bool withAlpha>
void syccRow(const OPJ_INT32* luma, const OPJ_INT32* blueDifference, const OPJ_INT32* redDifference,
             const OPJ_INT32* alpha, QRgb* output, int width)
{
    for (int x = 0; x < width; ++x) {
        const int y = std::clamp(luma[x], 0, 255);
        const int cb = std::clamp(blueDifference[x], 0, 255) - 128;
        const int cr = std::clamp(redDifference[x], 0, 255) - 128;
        const int r = std::clamp(y + ((359 * cr) >> 8), 0, 255);
        const int g = std::clamp(y - ((88 * cb + 183 * cr) >> 8), 0, 255);
        const int b = std::clamp(y + ((454 * cb) >> 8), 0, 255);
        const int a = withAlpha ? std::clamp(alpha[x], 0, 255) : 255;
        output[x] = (QRgb(a) << 24) | (QRgb(r) << 16) | (QRgb(g) << 8) | QRgb(b);
    }
}

// OpenJPEG applies a JP2 palette (pclr, cmap) and channel definitions (cdef) only to the first
// tile that opj_get_decoded_tile returns. True when the header has none, or for a bare codestream.
bool componentsAsCoded(QFile* file, OPJ_CODEC_FORMAT format)
{
    if (format == OPJ_CODEC_J2K) {
        return true;
    }
    const qint64 savedPosition = file->pos();
    const qint64 fileLength = file->size();
    // One box in [position, end): its type, where its contents start and where the next begins.
    const auto box = [file](qint64 position, qint64 end, QByteArray* type, qint64* contents,
                            qint64* next) {
        if (position > end - 8 || !file->seek(position)) {
            return false;
        }
        const QByteArray header = file->read(8);
        if (header.size() != 8) {
            return false;
        }
        quint64 length =
            qFromBigEndian<quint32>(reinterpret_cast<const uchar*>(header.constData()));
        qint64 headerLength = 8;
        if (length == 1) {
            const QByteArray extended = file->read(8);
            if (extended.size() != 8) {
                return false;
            }
            length = qFromBigEndian<quint64>(reinterpret_cast<const uchar*>(extended.constData()));
            headerLength = 16;
        } else if (length == 0) {
            length = quint64(end - position);
        }
        if (length < quint64(headerLength) || length > quint64(end - position)) {
            return false;
        }
        *type = header.mid(4, 4);
        *contents = position + headerLength;
        *next = position + qint64(length);
        return true;
    };
    bool plain = false;
    QByteArray type;
    qint64 contents = 0;
    qint64 next = 0;
    for (qint64 position = 0, count = 0;
         count < 256 && type != "jp2c" && box(position, fileLength, &type, &contents, &next);
         position = next, ++count) {
        if (type != "jp2h") {
            continue;
        }
        const qint64 headerEnd = next;
        plain = true;
        for (qint64 child = contents, children = 0; plain && child < headerEnd; ++children) {
            QByteArray childType;
            qint64 childContents = 0;
            plain = children < 64 && box(child, headerEnd, &childType, &childContents, &child) &&
                    childType != "pclr" && childType != "cmap" && childType != "cdef";
        }
        break;
    }
    file->seek(savedPosition);
    return plain;
}

// A full-size read of a file with several tiles: decode one tile at a time straight into the
// picture. OpenJPEG then never holds 32-bit planes of the whole picture (1.2 GB at 100 MP), and a
// cancelled read stops at the next tile. Nothing when the file needs the whole decode; a null
// picture when the read failed or was cancelled.
std::optional<QImage> readTiles(QFile* file, OPJ_CODEC_FORMAT format, quint64 decodedBudget,
                                int threads)
{
    if (!componentsAsCoded(file, format)) {
        return std::nullopt;
    }
    Decoder decoder;
    if (!decoder.open(file, format, 0, decodedBudget, threads)) {
        return std::nullopt;
    }
    opj_codestream_info_v2_t* info = opj_get_cstr_info(decoder.codec.get());
    const quint64 tiles = info ? quint64(info->tw) * info->th : 0;
    opj_destroy_cstr_info(&info);
    const opj_image_t& header = *decoder.image;
    const auto plain = [](const opj_image_comp_t& component) {
        return component.prec == 8 && !component.sgnd && component.dx == 1 && component.dy == 1;
    };
    const OPJ_UINT32 components = header.numcomps;
    // The header may not report the colour space yet: each decoded tile is checked below.
    const auto supportedSpace = [](OPJ_COLOR_SPACE space) {
        return space != OPJ_CLRSPC_EYCC && space != OPJ_CLRSPC_CMYK;
    };
    if (tiles < 2 || tiles > 65'536 || (components != 1 && components != 3 && components != 4) ||
        !supportedSpace(header.color_space) ||
        !std::all_of(header.comps, header.comps + components, plain)) {
        return std::nullopt;
    }
    const OPJ_UINT32 left = header.x0;
    const OPJ_UINT32 top = header.y0;
    const quint64 width = header.x1 - header.x0;
    const quint64 height = header.y1 - header.y0;
    QImage image(QSize(int(width), int(height)),
                 components == 4 ? QImage::Format_ARGB32 : QImage::Format_RGB32);
    if (image.isNull()) {
        return QImage();
    }
    quint64 covered = 0;
    for (OPJ_UINT32 index = 0; index < tiles; ++index) {
        if (Licasa::ImageDecodeContract::cancelled(file)) {
            return QImage();
        }
        if (!opj_get_decoded_tile(decoder.codec.get(), decoder.stream.get(), decoder.image.get(),
                                  index)) {
            return std::nullopt;
        }
        const opj_image_t& tile = *decoder.image;
        const opj_image_comp_t& first = tile.comps[0];
        const bool sycc = tile.color_space == OPJ_CLRSPC_SYCC && components >= 3;
        if (!supportedSpace(tile.color_space) || tile.numcomps != components || first.x0 < left ||
            first.y0 < top || first.w == 0 || first.h == 0 ||
            first.x0 - left + quint64(first.w) > width ||
            first.y0 - top + quint64(first.h) > height ||
            !std::all_of(tile.comps, tile.comps + components,
                         [&](const opj_image_comp_t& component) {
                             return plain(component) && component.data && component.w == first.w &&
                                    component.h == first.h && component.x0 == first.x0 &&
                                    component.y0 == first.y0;
                         })) {
            return std::nullopt;
        }
        for (OPJ_UINT32 y = 0; y < first.h; ++y) {
            auto* row = reinterpret_cast<QRgb*>(image.scanLine(int(first.y0 - top + y))) +
                        (first.x0 - left);
            const size_t at = size_t(y) * first.w;
            const auto sample = [&](OPJ_UINT32 component, OPJ_UINT32 x) {
                return std::clamp(tile.comps[component].data[at + x], 0, 255);
            };
            if (sycc) {
                const auto convert = components == 4 ? syccRow<true> : syccRow<false>;
                convert(tile.comps[0].data + at, tile.comps[1].data + at, tile.comps[2].data + at,
                        components == 4 ? tile.comps[3].data + at : nullptr, row, int(first.w));
                continue;
            }
            if (components == 3) {
                Licasa::packRgb8Row(tile.comps[0].data + at, tile.comps[1].data + at,
                                    tile.comps[2].data + at, row, int(first.w));
                continue;
            }
            for (OPJ_UINT32 x = 0; x < first.w; ++x) {
                const int value = sample(0, x);
                row[x] = components == 1 ? qRgb(value, value, value)
                                         : qRgba(value, sample(1, x), sample(2, x), sample(3, x));
            }
        }
        covered += quint64(first.w) * first.h;
    }
    if (covered != width * height) {
        return std::nullopt;
    }
    const opj_image_t& source = *decoder.image;
    if (source.icc_profile_buf && source.icc_profile_len > 0 &&
        source.icc_profile_len <= 4 * 1024 * 1024) {
        image.setColorSpace(QColorSpace::fromIccProfile(QByteArray(
            reinterpret_cast<const char*>(source.icc_profile_buf), int(source.icc_profile_len))));
    } else {
        image.setColorSpace(QColorSpace(QColorSpace::SRgb));
    }
    return image;
}

int toByte(const opj_image_comp_t& component, int x, int y, int width, int height)
{
    if (!component.data || component.w == 0 || component.h == 0 || component.prec == 0 ||
        component.prec > 31) {
        return 0;
    }
    const int column = std::min(int(component.w) - 1, int(quint64(x) * component.w / width));
    const int row = std::min(int(component.h) - 1, int(quint64(y) * component.h / height));
    const qint64 raw = component.data[size_t(row) * component.w + size_t(column)];
    const qint64 unsignedValue = component.sgnd ? raw + (qint64(1) << (component.prec - 1)) : raw;
    const qint64 maximum = (qint64(1) << component.prec) - 1;
    return int(std::clamp((unsignedValue * 255 + maximum / 2) / maximum, qint64(0), qint64(255)));
}

class Jp2Handler final : public QImageIOHandler {
  public:
    bool canRead() const override
    {
        const bool supported = formatFromSignature(device()) != OPJ_CODEC_UNKNOWN;
        if (supported && device()) {
            device()->setProperty(Licasa::ImageDecodeContract::boundedJp2ScaleProperty, true);
        }
        return supported;
    }

    bool supportsOption(ImageOption option) const override
    {
        return option == Size || option == ScaledSize;
    }

    QVariant option(ImageOption option) const override
    {
        if (option == ScaledSize) {
            return scaledSize_;
        }
        if (option != Size || !device()) {
            return {};
        }
        if (!originalSize_.isValid()) {
            auto* file = qobject_cast<QFile*>(device());
            if (!file) {
                return {};
            }
            originalSize_ = codestreamSize(file, formatFromSignature(device()));
        }
        return originalSize_;
    }

    void setOption(ImageOption option, const QVariant& value) override
    {
        if (option == ScaledSize) {
            scaledSize_ = value.toSize();
        }
    }

    bool read(QImage* output) override
    {
        if (!output || !device() || Licasa::ImageDecodeContract::cancelled(device())) {
            return false;
        }
        // An earlier failure on this device must not explain this read.
        device()->setProperty(Licasa::ImageDecodeContract::errorProperty, {});
        auto* file = qobject_cast<QFile*>(device());
        const OPJ_CODEC_FORMAT format = formatFromSignature(device());
        if (!file || format == OPJ_CODEC_UNKNOWN) {
            return fail("The JPEG 2000 signature is invalid.");
        }
        // Re-read SIZ for every decode. A prior size() query may have cached
        // dimensions before a caller changed the contents of the open file.
        const QSize sourceSize = codestreamSize(file, format);
        if (!sourceSize.isValid()) {
            return fail("The JPEG 2000 file is damaged or not supported.");
        }
        const quint64 budget = Licasa::ImageDecodeContract::pixelBudget(device());
        const QVariant scaledBudgetValue =
            device()->property(Licasa::ImageDecodeContract::scaledDecodePixelBudgetProperty);
        const quint64 decodedBudget = scaledBudgetValue.isValid()
                                          ? std::min(budget, scaledBudgetValue.toULongLong())
                                          : budget;
        // A compact nearby codestream decodes quickly with one worker and
        // avoids competing with the selected image. Larger compressed inputs
        // still need parallel decode to finish before the next navigation.
        const bool largeFullDecode =
            !scaledSize_.isValid() &&
            quint64(sourceSize.width()) * sourceSize.height() >= 25'000'000;
        const int decodeThreads = scaledBudgetValue.isValid() && file->size() < 1024 * 1024 ? 1
                                  : largeFullDecode
                                      ? std::min(16, std::max(1, QThread::idealThreadCount()))
                                      : 8;
        if (!Licasa::ImageDecodeContract::allows(sourceSize, budget)) {
            return fail(overLimit);
        }
        const QSize target = scaledSize_.isValid() ? scaledSize_ : sourceSize;
        if (!Licasa::ImageDecodeContract::allows(target, budget)) {
            return fail(overLimit);
        }
        int reduce = 0;
        while (scaledSize_.isValid() && reduce < 5 &&
               (sourceSize.width() >> (reduce + 1)) >= target.width() &&
               (sourceSize.height() >> (reduce + 1)) >= target.height()) {
            ++reduce;
        }
        // A larger full decode pool must not crowd out its reduced preview.
        // The pair owns this marker through the read. A failed/cancelled preview
        // also releases it; the timeout keeps standalone callers bounded.
        const auto flag = device()
                              ->property(Licasa::ImageDecodeContract::previewPresentedProperty)
                              .value<quintptr>();
        const auto* previewPresented = reinterpret_cast<const std::atomic_bool*>(flag);
        if (largeFullDecode && decodeThreads > 8 && previewPresented) {
            QElapsedTimer previewWait;
            previewWait.start();
            while (!previewPresented->load(std::memory_order_acquire) &&
                   !Licasa::ImageDecodeContract::cancelled(device()) &&
                   previewWait.elapsed() < 500) {
                QThread::msleep(1);
            }
            if (Licasa::ImageDecodeContract::cancelled(device())) {
                return false;
            }
        }
        if (reduce == 0) {
            if (std::optional<QImage> tiled =
                    readTiles(file, format, decodedBudget, decodeThreads)) {
                if (Licasa::ImageDecodeContract::cancelled(device())) {
                    return false;
                }
                if (tiled->isNull()) {
                    return fail(noMemory);
                }
                *output =
                    scaledSize_.isValid() && tiled->size() != scaledSize_
                        ? tiled->scaled(scaledSize_, Qt::IgnoreAspectRatio, Qt::FastTransformation)
                        : std::move(*tiled);
                return !output->isNull() || fail(noMemory);
            }
        }
        std::unique_ptr<Decoder> decoder;
        bool overBudget = false;
        QByteArray cause; // The last attempt speaks for the read.
        for (int attempt = reduce; attempt >= 0; --attempt) {
            auto candidate = std::make_unique<Decoder>();
            if (candidate->open(file, format, attempt, decodedBudget, decodeThreads) &&
                candidate->decode()) {
                decoder = std::move(candidate);
                break;
            }
            overBudget = candidate->overBudget;
            cause = candidate->cause;
        }
        if (Licasa::ImageDecodeContract::cancelled(device())) {
            return false;
        }
        if (!decoder) {
            if (overBudget) {
                return fail(overLimit);
            }
            return fail(cause.isEmpty() ? QByteArray("JPEG 2000 decoding failed.")
                                        : "JPEG 2000 decoding failed: " + cause);
        }
        const opj_image_t& source = *decoder->image;
        if (source.numcomps == 0 || source.numcomps == 2 || source.numcomps > 4 ||
            source.color_space == OPJ_CLRSPC_EYCC || source.color_space == OPJ_CLRSPC_CMYK) {
            return fail("This JPEG 2000 color layout is not supported.");
        }
        const int width = int(source.comps[0].w);
        const int height = int(source.comps[0].h);
        if (width <= 0 || height <= 0 || quint64(width) * height > maximumSourcePixels) {
            return fail("The JPEG 2000 header is invalid.");
        }
        const bool alpha = source.numcomps == 4;
        QImage image(QSize(width, height), alpha ? QImage::Format_ARGB32 : QImage::Format_RGB32);
        if (image.isNull()) {
            return fail(noMemory);
        }
        const bool directEightBit = source.color_space != OPJ_CLRSPC_SYCC &&
                                    (source.numcomps == 1 || source.numcomps >= 3) &&
                                    std::all_of(source.comps, source.comps + source.numcomps,
                                                [width, height](const opj_image_comp_t& component) {
                                                    return component.data &&
                                                           component.w == OPJ_UINT32(width) &&
                                                           component.h == OPJ_UINT32(height) &&
                                                           component.prec == 8 && !component.sgnd;
                                                });
#if defined(__linux__)
        const long pageSize =
            directEightBit && quint64(width) * height >= 16'000'000 ? sysconf(_SC_PAGESIZE) : 0;
        std::atomic_bool discardEnabled{false};
        const auto discardConvertedRows = [&](int first, int last) {
            if (pageSize <= 0) {
                return;
            }
            const uintptr_t page = uintptr_t(pageSize);
            for (OPJ_UINT32 component = 0; component < source.numcomps; ++component) {
                const auto* samples = source.comps[component].data;
                const uintptr_t base = reinterpret_cast<uintptr_t>(samples);
                const uintptr_t begin = base + size_t(first) * size_t(width) * sizeof(*samples);
                const uintptr_t end = base + size_t(last) * size_t(width) * sizeof(*samples);
                const uintptr_t alignedBegin = ((begin + page - 1) / page) * page;
                const uintptr_t alignedEnd = (end / page) * page;
                if (alignedBegin < alignedEnd) {
                    // OpenJPEG has finished decoding. These complete sample
                    // pages cannot be read again after their RGB rows are made.
                    madvise(reinterpret_cast<void*>(alignedBegin), alignedEnd - alignedBegin,
                            MADV_DONTNEED);
                }
            }
        };
#endif
        uchar* const imageBits = image.bits();
        const qsizetype stride = image.bytesPerLine();
        const auto convertRows = [&](int first, int last) {
#if defined(__linux__)
            int blockStart = first;
#endif
            for (int y = first; y < last; ++y) {
                if (first == 0 && last == height && (y & 31) == 0 &&
                    Licasa::ImageDecodeContract::cancelled(device())) {
                    return;
                }
                auto* row = reinterpret_cast<QRgb*>(imageBits + qsizetype(y) * stride);
                const size_t sourceRow = size_t(y) * size_t(width);
                if (directEightBit && source.numcomps == 3) {
                    Licasa::packRgb8Row(source.comps[0].data + sourceRow,
                                        source.comps[1].data + sourceRow,
                                        source.comps[2].data + sourceRow, row, width);
                } else {
                    for (int x = 0; x < width; ++x) {
                        int r, g, b, a;
                        if (directEightBit) {
                            const size_t index = sourceRow + size_t(x);
                            r = std::clamp(source.comps[0].data[index], 0, 255);
                            g = source.numcomps == 1
                                    ? r
                                    : std::clamp(source.comps[1].data[index], 0, 255);
                            b = source.numcomps == 1
                                    ? r
                                    : std::clamp(source.comps[2].data[index], 0, 255);
                            a = alpha ? std::clamp(source.comps[3].data[index], 0, 255) : 255;
                        } else {
                            r = toByte(source.comps[0], x, y, width, height);
                            g = source.numcomps == 1 ? r
                                                     : toByte(source.comps[1], x, y, width, height);
                            b = source.numcomps == 1 ? r
                                                     : toByte(source.comps[2], x, y, width, height);
                            if (source.color_space == OPJ_CLRSPC_SYCC && source.numcomps >= 3) {
                                syccToRgb(r, g, b);
                            }
                            a = alpha ? toByte(source.comps[3], x, y, width, height) : 255;
                        }
                        row[x] = qRgba(r, g, b, a);
                    }
                }
#if defined(__linux__)
                if (pageSize > 0 && ((y - first + 1) % 128 == 0 || y + 1 == last)) {
                    if (discardEnabled.load(std::memory_order_relaxed)) {
                        discardConvertedRows(blockStart, y + 1);
                    }
                    blockStart = y + 1;
                }
#endif
            }
        };
        const int workers =
            directEightBit && quint64(width) * height >= 16'000'000
                ? std::min({8, std::max(1, QThread::idealThreadCount()), height / 256})
                : 1;
        if (workers > 1) {
            std::vector<std::thread> threads;
            threads.reserve(size_t(workers));
            bool launched = true;
            try {
                for (int worker = 0; worker < workers; ++worker) {
                    threads.emplace_back(convertRows, worker * height / workers,
                                         (worker + 1) * height / workers);
                }
            } catch (const std::system_error&) {
                launched = false;
            }
#if defined(__linux__)
            discardEnabled.store(launched, std::memory_order_relaxed);
#endif
            for (auto& thread : threads) {
                thread.join();
            }
            if (!launched) {
#if defined(__linux__)
                discardEnabled.store(true, std::memory_order_relaxed);
#endif
                convertRows(0, height);
            }
        } else {
#if defined(__linux__)
            discardEnabled.store(true, std::memory_order_relaxed);
#endif
            convertRows(0, height);
        }
        if (Licasa::ImageDecodeContract::cancelled(device())) {
            return false;
        }
        if (source.icc_profile_buf && source.icc_profile_len > 0 &&
            source.icc_profile_len <= 4 * 1024 * 1024) {
            image.setColorSpace(QColorSpace::fromIccProfile(
                QByteArray(reinterpret_cast<const char*>(source.icc_profile_buf),
                           int(source.icc_profile_len))));
        } else {
            image.setColorSpace(QColorSpace(QColorSpace::SRgb));
        }
        *output = scaledSize_.isValid() && image.size() != scaledSize_
                      ? image.scaled(scaledSize_, Qt::IgnoreAspectRatio, Qt::FastTransformation)
                      : std::move(image);
        return !output->isNull() || fail(noMemory);
    }

  private:
    static constexpr char overLimit[] =
        "JPEG 2000 cannot decode this image within the selected image limit.";
    static constexpr char noMemory[] = "JPEG 2000 cannot allocate this image.";

    // The application shows this instead of Qt's "Unable to read image data".
    bool fail(const QByteArray& message)
    {
        device()->setProperty(Licasa::ImageDecodeContract::errorProperty,
                              QString::fromUtf8(message));
        return false;
    }

    QSize scaledSize_;
    mutable QSize originalSize_;
};

class Jp2Plugin final : public QImageIOPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QImageIOHandlerFactoryInterface" FILE "jp2.json")
  public:
    Capabilities capabilities(QIODevice* device, const QByteArray& format) const override
    {
        const QByteArray normalized = format.toLower();
        if (!normalized.isEmpty() && normalized != "jp2" && normalized != "j2k" &&
            normalized != "j2c" && normalized != "jpc") {
            return {};
        }
        if (!device) {
            return normalized.isEmpty() ? Capabilities{} : CanRead;
        }
        return formatFromSignature(device) != OPJ_CODEC_UNKNOWN ? CanRead : Capabilities{};
    }

    QImageIOHandler* create(QIODevice* device, const QByteArray&) const override
    {
        auto* handler = new Jp2Handler;
        handler->setDevice(device);
        handler->setFormat("jp2");
        return handler;
    }
};
} // namespace

#include "jp2_plugin.moc"
