#include "export/animation_export.h"

#include "imaging/image_decode_contract.h"
#include "imaging/image_resource_policy.h"
#include "io/atomic_file_copy.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QMetaObject>
#include <QMutexLocker>
#include <QThreadPool>

#include <algorithm>
#include <mutex>

namespace Licasa {
namespace {

AnimationExportResult failure(const QString& message) { return AnimationExportResult{{}, message}; }

bool isSet(const std::atomic_bool* flag) { return flag && flag->load(std::memory_order_relaxed); }

bool validateAnimatedSource(ImageResourcePolicy& resourcePolicy, QFile& source,
                            const std::atomic_bool* cancelled, QString* error)
{
    if (!source.seek(0)) {
        if (error) {
            *error = QCoreApplication::translate("AnimationExport",
                                                 "Unable to seek the animation source.");
        }
        return false;
    }

    // Another decode may hold the gate for a while; a cancelled export must not wait.
    QMutex& mutex = resourcePolicy.processingMutex();
    std::unique_lock<QMutex> gate;
    while (!gate) {
        if (isSet(cancelled)) {
            if (error) {
                *error = QCoreApplication::translate("AtomicFileCopy", "The export was cancelled.");
            }
            return false;
        }
        if (mutex.tryLock(50)) {
            gate = std::unique_lock<QMutex>(mutex, std::adopt_lock);
        }
    }
    const int megapixels = resourcePolicy.prepareForProcessing();
    const quint64 pixelBudget = quint64(std::max(1, megapixels)) * 1000000ULL;

    QImageReader reader(&source);
    ImageDecodeContract::configure(reader, pixelBudget);
    reader.setAutoTransform(true);

    if (!reader.canRead()) {
        if (error) {
            *error = QCoreApplication::translate("AnimationExport",
                                                 "The source is not a readable image.");
        }
        return false;
    }
    // Some streaming/incremental plugins report an unknown count (0) while
    // supportsAnimation() is authoritative. Only a known singleton is static.
    if (!reader.supportsAnimation() || reader.imageCount() == 1) {
        if (error) {
            *error = QCoreApplication::translate("AnimationExport",
                                                 "The source is not an animated image.");
        }
        return false;
    }
    return true;
}

} // namespace

AnimationExportResult copyAnimationFile(ImageResourcePolicy& resourcePolicy, const QUrl& sourceUrl,
                                        const QUrl& destinationUrl, const CopyControl& control)
{
    if (!sourceUrl.isValid() || !sourceUrl.isLocalFile()) {
        return failure(QCoreApplication::translate("AnimationExport",
                                                   "The animation source is not a local file."));
    }
    if (!destinationUrl.isValid() || !destinationUrl.isLocalFile()) {
        return failure(
            QCoreApplication::translate("AnimationExport", "Choose a local destination file."));
    }

    const QString sourcePath = sourceUrl.toLocalFile();
    const QString destinationPath = destinationUrl.toLocalFile();
    const QString sourceSuffix = QFileInfo(sourcePath).suffix().toLower();
    const QString destinationSuffix = QFileInfo(destinationPath).suffix().toLower();
    if (sourceSuffix.isEmpty()) {
        return failure(QCoreApplication::translate(
            "AnimationExport", "The animation source has no exportable file extension."));
    }
    if (destinationSuffix != sourceSuffix) {
        return failure(QCoreApplication::translate(
                           "AnimationExport", "Export this animation copy with the %1 extension.")
                           .arg(QStringLiteral(".") + sourceSuffix));
    }

    QFile source(sourcePath);
    if (!source.open(QIODevice::ReadOnly | QIODevice::Unbuffered)) {
        return failure(source.errorString());
    }

    QString identityError;
    const auto identityBefore = externalFileIdentity(source, &identityError);
    if (!identityBefore) {
        return failure(identityError);
    }

    QString validationError;
    if (!validateAnimatedSource(resourcePolicy, source, control.cancelled, &validationError)) {
        return failure(validationError);
    }

    const auto identityAfterValidation = externalFileIdentity(source, &identityError);
    if (!identityAfterValidation || *identityAfterValidation != *identityBefore) {
        return failure(QCoreApplication::translate(
            "AnimationExport", "The animation source changed during export validation."));
    }
    const QString copyError =
        copyFileRangeAtomically(source, *identityBefore, CheckedByteRange{0, identityBefore->size},
                                destinationPath, control);
    if (!copyError.isEmpty()) {
        return failure(copyError);
    }

    return AnimationExportResult{QUrl::fromLocalFile(destinationPath), {}};
}

AnimationExportService::AnimationExportService(ImageResourcePolicy& resourcePolicy, QObject* parent)
    : QObject(parent), resourcePolicy_(resourcePolicy)
{}

AnimationExportService::~AnimationExportService()
{
    if (!pool_) {
        return;
    }
    pool_->clear();
    pool_->waitForDone();
}

QThreadPool& AnimationExportService::workerPool()
{
    if (!pool_) {
        pool_ = std::make_unique<QThreadPool>();
        pool_->setMaxThreadCount(1);
        pool_->setExpiryTimeout(1000);
    }
    return *pool_;
}

bool AnimationExportService::exportCopy(const QUrl& sourceUrl, const QUrl& destinationUrl)
{
    if (busy_) {
        emit exportFailed(
            sourceUrl, QCoreApplication::translate("AnimationExport",
                                                   "Another animation export is still running."));
        return false;
    }
    if (!sourceUrl.isValid() || !sourceUrl.isLocalFile()) {
        emit exportFailed(sourceUrl,
                          QCoreApplication::translate("AnimationExport",
                                                      "No local animation source is available."));
        return false;
    }
    if (!destinationUrl.isValid() || !destinationUrl.isLocalFile()) {
        emit exportFailed(sourceUrl, QCoreApplication::translate(
                                         "AnimationExport", "Choose a local destination file."));
        return false;
    }

    setProgress(0);
    cancel_ = std::make_shared<std::atomic_bool>(false);
    const auto cancel = cancel_;
    busy_ = true;
    emit busyChanged();

    workerPool().start([this, sourceUrl, destinationUrl, cancel]() {
        const CopyControl control{
            cancel.get(), [this, last = 0](quint64 copied, quint64 total) mutable {
                const int percent = total > 0 ? int(copied * 100 / total) : 100;
                if (percent != last) {
                    last = percent;
                    QMetaObject::invokeMethod(
                        this, [this, percent]() { setProgress(percent); }, Qt::QueuedConnection);
                }
            }};
        const AnimationExportResult result =
            copyAnimationFile(resourcePolicy_, sourceUrl, destinationUrl, control);
        QMetaObject::invokeMethod(
            this, [this, sourceUrl, result]() { finishExport(sourceUrl, result); },
            Qt::QueuedConnection);
    });
    return true;
}

bool AnimationExportService::cancel()
{
    if (!busy_ || !cancel_) {
        return false;
    }
    cancel_->store(true);
    return true;
}

void AnimationExportService::setProgress(int percent)
{
    if (progress_ != percent) {
        progress_ = percent;
        emit progressChanged();
    }
}

void AnimationExportService::finishExport(const QUrl& sourceUrl,
                                          const AnimationExportResult& result)
{
    const bool cancelled = cancel_ && cancel_->load() && !result.errorMessage.isEmpty();
    cancel_.reset();
    busy_ = false;
    emit busyChanged();
    if (cancelled) {
        emit exportCancelled(sourceUrl);
        return;
    }
    if (!result.errorMessage.isEmpty()) {
        emit exportFailed(sourceUrl, result.errorMessage);
        return;
    }
    emit exportCompleted(sourceUrl, result.destinationUrl);
}

} // namespace Licasa
