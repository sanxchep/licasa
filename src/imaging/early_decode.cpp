#include "imaging/early_decode.h"

#include "imaging/compressed_input.h"
#include "imaging/image_decode_contract.h"

#include <QDeadlineTimer>
#include <QDebug>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>

#include <algorithm>
#include <cmath>

namespace Licasa {
namespace {

// The identity of the file the path names now, read from a freshly opened descriptor.
std::optional<ExternalFileIdentity> currentIdentity(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? externalFileIdentity(file) : std::nullopt;
}

} // namespace

bool EarlyDecode::worthwhile(const QUrl& url, bool background)
{
#if !defined(Q_OS_UNIX)
    // Without a native file identity a replaced photo could not be told apart.
    Q_UNUSED(url);
    Q_UNUSED(background);
    return false;
#else
    if (background || !url.isLocalFile()) {
        return false;
    }
    const QFileInfo info(url.toLocalFile());
    const QString suffix = info.suffix().toLower();
    static const QStringList suffixes = {QStringLiteral("avif"), QStringLiteral("heic"),
                                         QStringLiteral("heif"), QStringLiteral("hif"),
                                         QStringLiteral("jxl"),  QStringLiteral("jpg"),
                                         QStringLiteral("jpeg")};
    return info.isFile() && suffixes.contains(suffix);
#endif
}

QSize EarlyDecode::previewSizeForScreen(const QSize& screen, qreal devicePixelRatio)
{
    // Main.qml: min(max(1360, Screen.width), 2560) × min(max(860, Screen.height), 1440), times the
    // device pixel ratio and an overscan of 1.2, at most 8192.
    const qreal ratio = devicePixelRatio > 0 ? devicePixelRatio : 1.0;
    const auto side = [ratio](int value, int low, int high) {
        const qreal viewport = std::min(std::max(low, value), high);
        return int(std::min(8192.0, std::max(1.0, std::ceil(viewport * ratio * 1.2))));
    };
    return {side(screen.width(), 1360, 2560), side(screen.height(), 860, 1440)};
}

std::shared_ptr<EarlyDecode> EarlyDecode::start(const QString& path, const QSize& preview,
                                                quint64 maximumPixels,
                                                std::function<void()> afterOpen)
{
    std::shared_ptr<EarlyDecode> decode(
        new EarlyDecode(path, preview, maximumPixels, std::move(afterOpen)));
    try {
        decode->thread_ = std::thread([raw = decode.get()] { raw->run(); });
    } catch (const std::system_error&) {
        return {};
    }
    return decode;
}

EarlyDecode::EarlyDecode(QString path, QSize preview, quint64 maximumPixels,
                         std::function<void()> afterOpen)
    : path_(std::move(path)), preview_(preview), maximumPixels_(maximumPixels),
      afterOpen_(std::move(afterOpen))
{}

EarlyDecode::~EarlyDecode()
{
    cancel();
    if (thread_.joinable()) {
        thread_.join();
    }
}

void EarlyDecode::cancel() { cancelled_.store(true, std::memory_order_relaxed); }

void EarlyDecode::run()
{
    QElapsedTimer timer;
    timer.start();
    std::optional<Result> decoded;
    QImageReader reader(path_);
    ImageDecodeContract::configure(reader, maximumPixels_, &cancelled_, true);
    reader.setAutoTransform(true);
    QSize size = inflatesWithinLimit(path_) ? ImageDecodeContract::rasterSize(reader) : QSize();
    // The identity of the file the reader actually opened, not of whatever the path names later.
    const auto* file = qobject_cast<const QFile*>(reader.device());
    const auto opened = file ? externalFileIdentity(*file) : std::nullopt;
    if (afterOpen_) {
        afterOpen_();
    }
    if (reader.transformation().testFlag(QImageIOHandler::TransformationRotate90)) {
        size.transpose();
    }
    // Only a still photo that fits the screen: the viewer then asks for the whole raster at once.
    // A larger one shows a quick preview first, which waiting for this would delay. An animation
    // is played by its own reader.
    if (opened && size.isValid() && size.width() <= preview_.width() * 1.15 &&
        size.height() <= preview_.height() * 1.15 &&
        ImageDecodeContract::allows(size, maximumPixels_) && !reader.supportsAnimation() &&
        !cancelled_.load(std::memory_order_relaxed)) {
        // A change during the read gives the file another identity, which result() refuses.
        Result made{ImageDecodeContract::readRaster(reader), *opened};
        if (!made.full.isNull() && !cancelled_.load(std::memory_order_relaxed)) {
            decoded = std::move(made);
        }
    }
    if (qEnvironmentVariableIsSet("LICASA_TRACE_DECODE_PHASES")) {
        qInfo().noquote() << "[Licasa] Early decode: worker_ms=" << timer.nsecsElapsed() / 1e6
                          << "full=" << (decoded ? decoded->full.size() : QSize());
    }
    QMutexLocker lock(&mutex_);
    result_ = std::move(decoded);
    done_ = true;
    finished_.wakeAll();
}

std::optional<EarlyDecode::Result> EarlyDecode::result(const std::atomic_bool* cancelled)
{
    std::optional<Result> result;
    {
        QMutexLocker lock(&mutex_);
        // A stuck reader must not hold the viewer back for ever: after 30 s it decodes itself.
        const QDeadlineTimer limit(30'000);
        while (!done_ && !limit.hasExpired() &&
               !(cancelled && cancelled->load(std::memory_order_relaxed))) {
            finished_.wait(&mutex_, QDeadlineTimer(20));
        }
        if (!done_) {
            return std::nullopt;
        }
        result = result_;
    }
    // A replaced, retargeted or changed file has another identity than the one that was read.
    if (!result || currentIdentity(path_) != result->identity) {
        return std::nullopt;
    }
    return result;
}

} // namespace Licasa
