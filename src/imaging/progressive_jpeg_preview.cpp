#include "imaging/progressive_jpeg_preview.h"

#include <QColorSpace>
#include <QFile>
#include <QImageReader>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <jerror.h>
#include <jpeglib.h>
#include <new>
#include <setjmp.h>
#include <utility>

namespace Licasa {
namespace {
constexpr int earlyScan = 4;
constexpr quint64 maximumFastPathPixels = 120ull * 1000 * 1000;
constexpr quint64 maximumPreviewBytes = 64ull * 1024 * 1024;
constexpr qsizetype maximumProfileBytes = 4 * 1024 * 1024;

struct JpegError {
    jpeg_error_mgr base;
    jmp_buf jump;
};

// The ICC profile as its APP2 parts arrive. Parts that are missing, repeated, out of order or
// beyond the allowance leave the file to Qt's reader, which uses the same profile.
struct ProfileParts {
    QByteArray profile;
    int expected = 0;
    int read = 0;
    bool invalid = false;

    bool complete() const { return !invalid && read == expected; }
};

struct State {
    jpeg_decompress_struct jpeg{};
    JpegError error{};
    FILE* file = nullptr;
    QImage image;
    ProfileParts parts;
    bool created = false;
};

void onJpegError(j_common_ptr info)
{
    auto* error = reinterpret_cast<JpegError*>(info->err);
    longjmp(error->jump, 1);
}

void onJpegMessage(j_common_ptr info, int level)
{
    if (level < 0) {
        onJpegError(info);
    }
}

void release(State* state)
{
    if (state->created) {
        jpeg_destroy_decompress(&state->jpeg);
    }
    if (state->file) {
        std::fclose(state->file);
    }
    delete state;
}

unsigned nextByte(j_decompress_ptr jpeg)
{
    jpeg_source_mgr* source = jpeg->src;
    if (source->bytes_in_buffer == 0 && !source->fill_input_buffer(jpeg)) {
        ERREXIT(jpeg, JERR_CANT_SUSPEND);
    }
    --source->bytes_in_buffer;
    return *source->next_input_byte++;
}

void skipBytes(j_decompress_ptr jpeg, long count)
{
    if (count > 0) {
        jpeg->src->skip_input_data(jpeg, count);
    }
}

// Reads each APP2 marker while the header is parsed instead of letting libjpeg keep whole
// markers: only ICC profile parts are copied, into one buffer that never exceeds the profile
// allowance; any other APP2 data is skipped without being stored. A truncated file reaches the
// end-of-file warning, which the error handler turns into Qt's path.
boolean readApp2(j_decompress_ptr jpeg)
{
    auto& parts = static_cast<State*>(jpeg->client_data)->parts;
    long remaining = long(nextByte(jpeg)) << 8;
    remaining += long(nextByte(jpeg));
    remaining -= 2;
    constexpr char prefix[] = "ICC_PROFILE";
    if (remaining < long(sizeof(prefix))) {
        skipBytes(jpeg, remaining);
        return TRUE;
    }
    char head[sizeof(prefix)];
    for (char& byte : head) {
        byte = char(nextByte(jpeg));
    }
    remaining -= long(sizeof(prefix));
    if (std::memcmp(head, prefix, sizeof(prefix)) != 0) {
        skipBytes(jpeg, remaining);
        return TRUE;
    }
    if (parts.invalid || remaining <= 2) {
        parts.invalid = true;
        skipBytes(jpeg, remaining);
        return TRUE;
    }
    const int sequence = int(nextByte(jpeg));
    const int count = int(nextByte(jpeg));
    remaining -= 2;
    const qsizetype at = parts.profile.size();
    if (sequence != parts.read + 1 || (parts.read > 0 && count != parts.expected) ||
        at + remaining > maximumProfileBytes) {
        parts.invalid = true;
        skipBytes(jpeg, remaining);
        return TRUE;
    }
    try {
        parts.profile.resize(at + remaining);
    } catch (const std::bad_alloc&) {
        parts.invalid = true;
        skipBytes(jpeg, remaining);
        return TRUE;
    }
    parts.expected = count;
    ++parts.read;
    char* output = parts.profile.data() + at;
    jpeg_source_mgr* source = jpeg->src;
    while (remaining > 0) {
        if (source->bytes_in_buffer == 0 && !source->fill_input_buffer(jpeg)) {
            ERREXIT(jpeg, JERR_CANT_SUSPEND);
        }
        const size_t copied = std::min(size_t(remaining), source->bytes_in_buffer);
        std::memcpy(output, source->next_input_byte, copied);
        output += copied;
        source->next_input_byte += copied;
        source->bytes_in_buffer -= copied;
        remaining -= long(copied);
    }
    return TRUE;
}

int scaleDenominator(const jpeg_decompress_struct& jpeg, const QSize& requestedSize)
{
    for (const int denominator : {8, 4, 2}) {
        if ((jpeg.image_width + denominator - 1) / denominator >= unsigned(requestedSize.width()) &&
            (jpeg.image_height + denominator - 1) / denominator >=
                unsigned(requestedSize.height())) {
            return denominator;
        }
    }
    return 1;
}

State* decodeFirstScans(const QByteArray& fileName, const QSize& requestedSize,
                        quint64 maximumPixels, const std::atomic_bool* cancelled)
{
    auto* state = new State;
    state->file = std::fopen(fileName.constData(), "rb");
    if (!state->file) {
        release(state);
        return nullptr;
    }
    state->jpeg.err = jpeg_std_error(&state->error.base);
    state->error.base.error_exit = onJpegError;
    state->error.base.emit_message = onJpegMessage;
    if (setjmp(state->error.jump)) {
        release(state);
        return nullptr;
    }
    jpeg_create_decompress(&state->jpeg);
    state->created = true;
    jpeg_stdio_src(&state->jpeg, state->file);
    state->jpeg.client_data = state;
    jpeg_set_marker_processor(&state->jpeg, JPEG_APP0 + 2, readApp2);
    jpeg_read_header(&state->jpeg, TRUE);
    const quint64 sourcePixels = quint64(state->jpeg.image_width) * state->jpeg.image_height;
    if (!state->jpeg.progressive_mode || sourcePixels == 0 || sourcePixels > maximumPixels ||
        sourcePixels > maximumFastPathPixels ||
        (state->jpeg.jpeg_color_space != JCS_YCbCr &&
         state->jpeg.jpeg_color_space != JCS_GRAYSCALE) ||
        !state->parts.complete() ||
        (!state->parts.profile.isEmpty() && state->jpeg.jpeg_color_space != JCS_YCbCr)) {
        release(state);
        return nullptr;
    }
    state->jpeg.scale_num = 1;
    state->jpeg.scale_denom = scaleDenominator(state->jpeg, requestedSize);
    state->jpeg.out_color_space = JCS_RGB;
    state->jpeg.buffered_image = TRUE;
    jpeg_calc_output_dimensions(&state->jpeg);
    // The final owning RGB888 raster aligns each row to four bytes.
    const quint64 outputStride = (quint64(state->jpeg.output_width) * 3 + 3) & ~quint64(3);
    const quint64 outputBytes = outputStride * state->jpeg.output_height;
    const int allocationMiB = QImageReader::allocationLimit();
    if (outputBytes == 0 || outputBytes > maximumPreviewBytes ||
        (allocationMiB > 0 && outputBytes > quint64(allocationMiB) * 1024 * 1024)) {
        release(state);
        return nullptr;
    }
    jpeg_start_decompress(&state->jpeg);
    jpeg_start_output(&state->jpeg, earlyScan);
    // Keep the owning raster in the heap state so libjpeg's longjmp error
    // path can release it without skipping a stack object's destructor.
    state->image = QImage(int(state->jpeg.output_width), int(state->jpeg.output_height),
                          QImage::Format_RGB888);
    if (state->image.isNull() || quint64(state->image.sizeInBytes()) != outputBytes) {
        release(state);
        return nullptr;
    }
    while (state->jpeg.output_scanline < state->jpeg.output_height) {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) {
            release(state);
            return nullptr;
        }
        JSAMPROW row = state->image.scanLine(int(state->jpeg.output_scanline));
        if (jpeg_read_scanlines(&state->jpeg, &row, 1) != 1) {
            release(state);
            return nullptr;
        }
    }
    // jpeg_destroy_decompress() discards the remaining scans; the ordinary Qt
    // reader still supplies the final full-detail image in a separate request.
    return state;
}
} // namespace

QImage readEarlyProgressiveJpegPreview(const QString& path, const QSize& requestedSize,
                                       quint64 maximumPixels, const std::atomic_bool* cancelled)
{
    if (!requestedSize.isValid()) {
        return {};
    }
    State* state =
        decodeFirstScans(QFile::encodeName(path), requestedSize, maximumPixels, cancelled);
    if (!state) {
        return {};
    }
    QImage owned = std::move(state->image);
    const QByteArray profile = std::move(state->parts.profile);
    release(state);
    const QColorSpace space =
        profile.isEmpty() ? QColorSpace(QColorSpace::SRgb) : QColorSpace::fromIccProfile(profile);
    if (owned.isNull() || !space.isValid()) {
        return {};
    }
    owned.setColorSpace(space);
    return owned.size() == requestedSize
               ? owned
               : owned.scaled(requestedSize, Qt::IgnoreAspectRatio, Qt::FastTransformation);
}

} // namespace Licasa
