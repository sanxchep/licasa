#include "imaging/compute/edit_compute.h"

#include <QColorSpace>
#include <QMutex>
#include <QMutexLocker>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace Licasa {
namespace {

using Clock = std::chrono::steady_clock;
// Failure causes are not classified: even request-specific failures can trigger
// this short device-wide pause. Keep the device alive and retry automatically.
constexpr int failureLimit = 3;
constexpr auto failureCooldown = std::chrono::seconds(1);
constexpr auto failureWindow = std::chrono::seconds(5);
constexpr auto bucketWidth = std::chrono::seconds(1);
constexpr auto bucketLifetime = failureWindow + bucketWidth;
constexpr std::size_t bucketsPerOperation = 6;
enum class Operation { Warmup, Color, Sharpen, Combined, Count };

struct FailureBucket {
    Clock::time_point start{};
    std::array<qint64, failureLimit> exact{};
    qint64 overflowPixels = 0;
    int overflowCount = 0;

    int count() const
    {
        return int(std::count_if(exact.begin(), exact.end(), [](qint64 p) { return p > 0; })) +
               overflowCount;
    }
};

bool elapsed(Clock::time_point then, Clock::time_point current, Clock::duration duration)
{
    // Adding the duration only when representable also avoids subtracting two
    // time points whose difference may exceed the duration's range.
    return then <= Clock::time_point::max() - duration && current >= then + duration;
}

#ifdef LICASA_TEST_COMPUTE_CLOCK
// Exercise an epoch before zero: an uninitialized deadline is not a cooldown.
Clock::time_point testTime = Clock::time_point{} - std::chrono::seconds(2);
Clock::time_point now() { return testTime; }
#else
Clock::time_point now() { return Clock::now(); }
#endif

struct DeviceSlot {
    bool attempted = false;
    bool warmed = false;
    std::unique_ptr<EditComputeDevice> device;
    QString error;
    // Each bucket covers less than one second and expires at a fixed time.
    // Retain three sizes exactly; if full, aggregate further failures by their
    // largest size and a capped count. A smaller success then conservatively
    // retains that overflow until a large enough success or bucket expiry.
    // Six buckets cover the window, retaining failures for >5 to 6 seconds.
    std::array<std::array<FailureBucket, bucketsPerOperation>, static_cast<int>(Operation::Count)>
        failures{};
    Clock::time_point retryAfter{};
    bool cooldownActive = false;
    bool cooldownSaturated = false;
};

struct ComputeState {
    QMutex mutex;
    DeviceSlot opencl;
    DeviceSlot cuda;
};

ComputeState& computeState()
{
    static ComputeState state;
    return state;
}

bool coolingDown(DeviceSlot& slot, ImageEditExecution& execution)
{
    if (!slot.cooldownActive) {
        return false;
    }
    const auto current = now();
    // At the clock's maximum a saturated deadline cannot expire: there is no
    // representable later time. A deadline exactly equal to max still expires.
    if (current < slot.retryAfter ||
        (slot.cooldownSaturated && current == Clock::time_point::max())) {
        execution.detail =
            QStringLiteral("GPU temporarily cooling down after failures; CPU fallback");
        return true;
    }
    slot.cooldownActive = false;
    return false;
}

void recordRun(DeviceSlot& slot, bool succeeded, Operation operation, qint64 pixels,
               const std::atomic_bool* cancelled)
{
    // A boolean failure cannot tell whether cancellation caused it. If the
    // flag is set after the run, conservatively avoid counting that failure;
    // an unrelated failure followed by cancellation can therefore be missed.
    const auto current = now();
    for (auto& operationBuckets : slot.failures) {
        for (auto& bucket : operationBuckets) {
            if (bucket.count() && elapsed(bucket.start, current, bucketLifetime)) {
                bucket = {};
            }
        }
    }
    auto& buckets = slot.failures[static_cast<std::size_t>(operation)];
    if (succeeded) {
        // Clear same-operation evidence no larger than the successful run.
        for (auto& bucket : buckets) {
            for (auto& size : bucket.exact) {
                if (size <= pixels) {
                    size = 0;
                }
            }
            if (bucket.overflowCount && pixels >= bucket.overflowPixels) {
                bucket.overflowPixels = 0;
                bucket.overflowCount = 0;
            }
        }
    }
    if (!succeeded && (!cancelled || !cancelled->load(std::memory_order_relaxed))) {
        FailureBucket* latest = nullptr;
        FailureBucket* free = nullptr;
        for (auto& bucket : buckets) {
            if (!bucket.count()) {
                free = &bucket;
            } else if (!latest || bucket.start > latest->start) {
                latest = &bucket;
            }
        }
        if (!latest || elapsed(latest->start, current, bucketWidth)) {
            // Starts are at least one second apart, and a bucket expires after
            // six seconds, so at most five buckets can precede a new one.
            Q_ASSERT(free);
            latest = free;
            *latest = {};
            latest->start = current;
        }
        const auto freeExact = std::find(latest->exact.begin(), latest->exact.end(), 0);
        if (freeExact != latest->exact.end()) {
            *freeExact = pixels;
        } else {
            latest->overflowPixels = std::max(latest->overflowPixels, pixels);
            latest->overflowCount = std::min(latest->overflowCount + 1, failureLimit);
        }
        int failures = 0;
        for (const auto& operationBuckets : slot.failures) {
            for (const auto& bucket : operationBuckets) {
                failures += bucket.count();
            }
        }
        // Mixed operation failures share a rolling budget; a failed retry
        // renews the pause while three recent failures remain in the window.
        if (failures >= failureLimit) {
            // A previous warm-up no longer proves this device can run.
            slot.warmed = false;
            slot.cooldownSaturated = current > Clock::time_point::max() - failureCooldown;
            slot.retryAfter =
                slot.cooldownSaturated ? Clock::time_point::max() : current + failureCooldown;
            slot.cooldownActive = true;
        }
    }
}

void prepareDevice(DeviceSlot& slot, bool cuda)
{
    if (!slot.attempted) {
        slot.attempted = true;
        slot.device = cuda ? createCudaEditDevice(slot.error) : createOpenClEditDevice(slot.error);
    }
}

ImageEditBackend configuredBackend(ImageEditBackend requested)
{
    if (requested != ImageEditBackend::Automatic) {
        return requested;
    }

    const QByteArray backend = qgetenv("LICASA_EDIT_BACKEND");
    if (backend == "cpu") {
        return ImageEditBackend::Cpu;
    }
    if (backend == "opencl") {
        return ImageEditBackend::OpenCl;
    }
    if (backend == "cuda") {
        return ImageEditBackend::Cuda;
    }
    return ImageEditBackend::Automatic;
}

EditComputeDevice* selectDevice(ComputeState& state, ImageEditExecution& execution, bool& cuda)
{
    execution.requested = configuredBackend(execution.requested);
    if (execution.requested == ImageEditBackend::Cpu) {
        return nullptr;
    }

    cuda = execution.requested == ImageEditBackend::Cuda;
    if (execution.requested == ImageEditBackend::Automatic) {
        prepareDevice(state.cuda, true);
        cuda = bool(state.cuda.device);
    }

    DeviceSlot& slot = cuda ? state.cuda : state.opencl;
    prepareDevice(slot, cuda);
    if (!slot.device) {
        execution.detail = slot.error;
        return nullptr;
    }
    return slot.device.get();
}

} // namespace

#ifdef LICASA_TEST_COMPUTE_CLOCK
bool gpuEditTestFreshSlotBeforeEpoch()
{
    ComputeState& state = computeState();
    QMutexLocker lock(&state.mutex);
    DeviceSlot slot;
    ImageEditExecution execution;
    return now() < Clock::time_point{} && !coolingDown(slot, execution);
}

void placeGpuEditTestClockAtLimit()
{
    ComputeState& state = computeState();
    QMutexLocker lock(&state.mutex);
    testTime = Clock::time_point::max() - failureCooldown;
}

bool advanceGpuEditTestClock(int milliseconds)
{
    ComputeState& state = computeState();
    QMutexLocker lock(&state.mutex);
    // Deadlines saturate separately, so tests may advance all the way to max.
    if (milliseconds < 0 ||
        testTime > Clock::time_point::max() - std::chrono::milliseconds(milliseconds)) {
        return false;
    }
    testTime += std::chrono::milliseconds(milliseconds);
    return true;
}
#endif

#ifndef LICASA_HAVE_OPENCL_EDITS
std::unique_ptr<EditComputeDevice> createOpenClEditDevice(QString& error)
{
    error = QStringLiteral("OpenCL support was not built (headers unavailable)");
    return {};
}
#endif

#ifndef LICASA_HAVE_CUDA_EDITS
std::unique_ptr<EditComputeDevice> createCudaEditDevice(QString& error)
{
    error = QStringLiteral("CUDA support was not built (headers unavailable)");
    return {};
}
#endif

bool warmGpuImageEdits(ImageEditExecution& execution)
{
    execution.used = ImageEditBackend::Cpu;
    execution.detail = QStringLiteral("CPU");
    execution.requested = configuredBackend(execution.requested);
    if (execution.requested == ImageEditBackend::Cpu) {
        return false;
    }

    ComputeState& state = computeState();
    QMutexLocker lock(&state.mutex);
    bool cuda = false;
    EditComputeDevice* device = selectDevice(state, execution, cuda);
    if (!device) {
        return false;
    }
    DeviceSlot& slot = cuda ? state.cuda : state.opencl;
    if (coolingDown(slot, execution)) {
        return false;
    }
    if (slot.warmed) {
        execution.used = cuda ? ImageEditBackend::Cuda : ImageEditBackend::OpenCl;
        execution.detail = device->description;
        return true;
    }

    // Run one tiny identity color pass so context creation, PTX/OpenCL program
    // compilation, the first kernel launch, and driver-side JIT all happen when
    // the editor opens instead of on the user's first slider movement.
    QImage source(16, 16, QImage::Format_ARGB32);
    source.fill(qRgba(64, 96, 128, 255));
    QImage result = source.copy();
    const EditUniforms identity{1.0, 1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
    const bool succeeded =
        device->run(source, result, quint64(source.cacheKey()), identity, true, false, nullptr);
    recordRun(slot, succeeded, Operation::Warmup, qint64(source.width()) * source.height(),
              nullptr);
    if (!succeeded) {
        execution.detail = QStringLiteral("GPU warm-up failed; CPU fallback remains available");
        return false;
    }

    // Warm the driver and kernels, not a reusable raster containing the tiny
    // warm-up image. Real edits allocate their own appropriately sized buffers.
    device->releaseImageBuffers();
    slot.warmed = true;
    execution.used = cuda ? ImageEditBackend::Cuda : ImageEditBackend::OpenCl;
    execution.detail = device->description;
    return true;
}

void releaseGpuImageEditBuffers()
{
    ComputeState& state = computeState();
    QMutexLocker lock(&state.mutex);
    if (state.cuda.device) {
        state.cuda.device->releaseImageBuffers();
    }
    if (state.opencl.device) {
        state.opencl.device->releaseImageBuffers();
    }
}

size_t retainedGpuImageEditBytes()
{
    ComputeState& state = computeState();
    QMutexLocker lock(&state.mutex);
    const size_t cudaBytes = state.cuda.device ? state.cuda.device->retainedImageBytes() : 0;
    const size_t openclBytes = state.opencl.device ? state.opencl.device->retainedImageBytes() : 0;
    return cudaBytes + openclBytes;
}

bool tryGpuImageEdits(QImage& image, const ImageEditParameters& parameters, bool color,
                      bool sharpen, const std::atomic_bool* cancelled,
                      ImageEditExecution& execution)
{
    execution.requested = configuredBackend(execution.requested);
    if ((!color && !sharpen) || execution.requested == ImageEditBackend::Cpu) {
        return false;
    }
    // Bound temporary device memory to two 256 MiB rasters, independent of the
    // decoder's larger user-configurable admission limit. Oversize work stays CPU.
    const qint64 pixels = qint64(image.width()) * image.height();
    if (pixels > 64 * 1024 * 1024) {
        execution.detail = QStringLiteral("CPU: edit exceeds the 512 MiB device-buffer budget");
        return false;
    }
    // Interactive RAW previews are commonly around 0.5-1 MP. On the reference
    // RTX 4070, warmed end-to-end GPU requests at that size are 8-12x faster
    // than the scalar CPU path, including upload and readback.
    if (execution.requested == ImageEditBackend::Automatic && pixels < 256 * 1024) {
        execution.detail = QStringLiteral("CPU: small image avoids GPU setup and transfers");
        return false;
    }
    ComputeState& state = computeState();
    QMutexLocker lock(&state.mutex);
    if (cancelled && cancelled->load(std::memory_order_relaxed)) {
        return false;
    }
    bool cuda = false;
    EditComputeDevice* device = selectDevice(state, execution, cuda);
    if (!device) {
        return false;
    }
    DeviceSlot& slot = cuda ? state.cuda : state.opencl;
    if (coolingDown(slot, execution)) {
        return false;
    }

    // Capture the immutable decoded-base identity before format conversion.
    // RAW bases are commonly RGB888, and each ARGB32 conversion gets a fresh
    // QImage identity even when the underlying decoded source is unchanged.
    const quint64 sourceIdentity = quint64(image.cacheKey());
    QImage source = image.convertToFormat(QImage::Format_ARGB32);
    if (source.bytesPerLine() != source.width() * qsizetype(sizeof(QRgb))) {
        source = source.copy();
    }
    // The GPU overwrites every output pixel, so copying the full ARGB32 source
    // into the destination only burns host memory bandwidth. Allocate an empty
    // raster and preserve the small QImage metadata instead. Keep the old path
    // available for qualification A/B runs.
    QImage result;
    if (qEnvironmentVariableIsSet("LICASA_GPU_RESULT_COPY_LEGACY")) {
        result = source.copy();
    } else {
        result = QImage(source.size(), source.format());
        if (!result.isNull()) {
            result.setColorSpace(source.colorSpace());
            result.setDevicePixelRatio(source.devicePixelRatio());
            result.setDotsPerMeterX(source.dotsPerMeterX());
            result.setDotsPerMeterY(source.dotsPerMeterY());
            result.setOffset(source.offset());
            for (const QString& key : source.textKeys()) {
                result.setText(key, source.text(key));
            }
        }
    }
    if (source.isNull() || result.isNull()) {
        execution.detail = QStringLiteral("GPU staging allocation failed; retrying on CPU");
        return false;
    }
    const EditUniforms values{std::pow(2.0, parameters.exposure),
                              std::max(0.0, 1.0 + parameters.contrast),
                              parameters.highlights,
                              parameters.shadows,
                              parameters.saturation,
                              parameters.vibrance,
                              parameters.warmth * 42.0,
                              parameters.tint * 36.0,
                              parameters.vignette,
                              parameters.sharpen * 0.48};
    const bool succeeded =
        device->run(source, result, sourceIdentity, values, color, sharpen, cancelled);
    const Operation operation = color && sharpen ? Operation::Combined
                                : color          ? Operation::Color
                                                 : Operation::Sharpen;
    recordRun(slot, succeeded, operation, pixels, cancelled);
    if (!succeeded) {
        execution.detail = QStringLiteral("GPU request failed or was cancelled; CPU fallback");
        return false;
    }
    image = std::move(result);
    execution.used = cuda ? ImageEditBackend::Cuda : ImageEditBackend::OpenCl;
    execution.detail = device->description;
    return true;
}

} // namespace Licasa
