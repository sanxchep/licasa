#pragma once

#include "imaging/still_source_stamp.h"

#include <QImage>
#include <QMutex>
#include <QSize>
#include <QString>

#include <atomic>
#include <optional>

namespace Licasa {

// The provider's one decoded raster: a preview hands it to the full request, and a full raster
// serves later edits, for the same unchanged file under the same image limit.
struct DecodedImageCache {
    static QSize normalizedRequestedSize(const QSize& requested)
    {
        return requested.width() > 0 && requested.height() > 0 ? requested : QSize();
    }

    QMutex mutex;
    std::optional<StillSourceStamp> source;
    QSize requestedSize;
    int maximumMegapixels = 0;
    bool fullDetail = false;
    bool rawFastDevelopment = false;
    bool oneShot = false;
    QImage image;
    quint64 hitCount = 0;

    bool matchesFile(const StillSourceStamp& file, int megapixels) const;
    bool preserveFullFor(const StillSourceStamp& file, int megapixels);
    bool containsFullFor(const StillSourceStamp& file, int megapixels);
    QImage lookup(const StillSourceStamp& file, const QSize& requested, int megapixels, bool full,
                  bool rawFast);
    bool store(const StillSourceStamp& file, const QSize& requested, int megapixels, bool full,
               bool rawFast, const QImage& decoded, const std::atomic_bool* cancelled);
    void clearExcept(const QString& path);
    void clear();
    void clearLocked();
};

} // namespace Licasa
