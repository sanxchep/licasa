#include "imaging/decoded_image_cache.h"

#include "imaging/async_decode_test_hook.h"
#include "imaging/image_decode_contract.h"

#include <QMutexLocker>

#include <utility>

namespace Licasa {

bool DecodedImageCache::matchesFile(const StillSourceStamp& file, int megapixels) const
{
    return !image.isNull() && source && source->matches(file) && maximumMegapixels == megapixels;
}

bool DecodedImageCache::preserveFullFor(const StillSourceStamp& file, int megapixels)
{
    QMutexLocker lock(&mutex);
    return fullDetail && matchesFile(file, megapixels);
}

bool DecodedImageCache::containsFullFor(const StillSourceStamp& file, int megapixels)
{
    QMutexLocker lock(&mutex);
    return fullDetail && !rawFastDevelopment && requestedSize.isEmpty() &&
           matchesFile(file, megapixels);
}

QImage DecodedImageCache::lookup(const StillSourceStamp& file, const QSize& requested,
                                 int megapixels, bool full, bool rawFast)
{
    QMutexLocker lock(&mutex);
    if (matchesFile(file, megapixels) && requestedSize == normalizedRequestedSize(requested) &&
        fullDetail == full && rawFastDevelopment == rawFast) {
        ++hitCount;
        return oneShot ? std::exchange(image, QImage()) : image;
    }
    return {};
}

bool DecodedImageCache::store(const StillSourceStamp& file, const QSize& requested, int megapixels,
                              bool full, bool rawFast, const QImage& decoded,
                              const std::atomic_bool* cancelled)
{
    notifyAsyncDecodeTest("cache-before-lock");
    QMutexLocker lock(&mutex);
    // A late preview edit must not evict the full sensor base that later
    // full-detail edits need. This can race with the speculative reader.
    if (cancelled->load(std::memory_order_relaxed) ||
        (!full && fullDetail && matchesFile(file, megapixels)) || !file.isCurrent()) {
        return false;
    }
    source = file;
    requestedSize = normalizedRequestedSize(requested);
    maximumMegapixels = megapixels;
    fullDetail = full;
    rawFastDevelopment = rawFast;
    oneShot = quint64(decoded.sizeInBytes()) > ImageDecodeContract::maximumDecodedBaseCacheBytes;
    image = decoded;
    return true;
}

void DecodedImageCache::clearExcept(const QString& path)
{
    QMutexLocker lock(&mutex);
    if (path.isEmpty() || !source || source->path != path) {
        clearLocked();
    }
}

void DecodedImageCache::clear()
{
    QMutexLocker lock(&mutex);
    clearLocked();
}

void DecodedImageCache::clearLocked()
{
    source.reset();
    requestedSize = {};
    maximumMegapixels = 0;
    fullDetail = false;
    rawFastDevelopment = false;
    oneShot = false;
    image = {};
}

} // namespace Licasa
