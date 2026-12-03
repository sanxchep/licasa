#pragma once

#include "io/external_file_identity.h"

#include <QImage>
#include <QMutex>
#include <QSize>
#include <QString>
#include <QUrl>
#include <QWaitCondition>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <thread>

namespace Licasa {

// A cold start decodes the photo it opens while the interface is still being built (N7), when the
// photo fits the screen. The provider adopts the result only for the same, unchanged file and
// within its current image limit; otherwise it decodes as usual.
class EarlyDecode final {
  public:
    struct Result {
        QImage full;
        // The file the pixels were read from: device, inode, size and both times, taken from the
        // descriptor the reader opened.
        ExternalFileIdentity identity;
    };

    // One local AVIF, HEIC/HEIF, JPEG XL or JPEG: heavy or common, and read by the provider with
    // the same Qt readers. Never for a background start, nor where the open file has no native
    // identity. An animation is recognised by its reader and left alone.
    static bool worthwhile(const QUrl& url, bool background);
    // The preview size Main.qml asks for before its window has a size.
    static QSize previewSizeForScreen(const QSize& screen, qreal devicePixelRatio);
    // Starts on its own thread. The caller has set the decoder allocation limit. `afterOpen` runs
    // on that thread once the file is open and identified, before its pixels are read (tests).
    static std::shared_ptr<EarlyDecode> start(const QString& path, const QSize& preview,
                                              quint64 maximumPixels,
                                              std::function<void()> afterOpen = {});

    ~EarlyDecode();
    EarlyDecode(const EarlyDecode&) = delete;
    EarlyDecode& operator=(const EarlyDecode&) = delete;

    QString path() const { return path_; }
    // Waits for the decode unless `cancelled` is set, then returns the result if the path still
    // names the file that was read, unchanged. Every call returns the same result.
    std::optional<Result> result(const std::atomic_bool* cancelled);
    void cancel();
    // How often a request used the result (for tests and traces).
    int adoptions() const { return adoptions_.load(); }
    void countAdoption() { adoptions_.fetch_add(1); }

  private:
    EarlyDecode(QString path, QSize preview, quint64 maximumPixels,
                std::function<void()> afterOpen);
    void run();

    const QString path_;
    const QSize preview_;
    const quint64 maximumPixels_;
    const std::function<void()> afterOpen_;
    std::atomic_bool cancelled_{false};
    std::atomic_int adoptions_{0};
    mutable QMutex mutex_;
    QWaitCondition finished_;
    bool done_ = false;
    std::optional<Result> result_;
    std::thread thread_;
};

} // namespace Licasa
