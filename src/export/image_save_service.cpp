#include "export/image_save_service.h"
#include "export/image_save_operations.h"
#include "imaging/image_edit_pipeline.h"
#include "imaging/image_resource_policy.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QMutexLocker>
#include <algorithm>
#include <mutex>
#include <utility>

namespace Licasa {
namespace {
QString versionToken(const ExternalFileIdentity& identity)
{
    QByteArray value;
    for (const auto& part :
         {QString::number(identity.device), QString::number(identity.inode),
          QString::number(identity.linkCount), QString::number(identity.size),
          QString::number(identity.modifiedSeconds), QString::number(identity.modifiedNanoseconds),
          QString::number(identity.changedSeconds), QString::number(identity.changedNanoseconds)}) {
        value += part.toLatin1() + ':';
    }
    return QString::fromLatin1(QCryptographicHash::hash(value, QCryptographicHash::Sha256).toHex());
}

// Another decode may hold the processing gate for a while; a cancelled save must
// not wait for it.
std::unique_lock<QMutex> lockUnlessCancelled(QMutex& mutex, const std::atomic_bool& cancelled)
{
    while (!cancelled.load()) {
        if (mutex.tryLock(50)) {
            return std::unique_lock<QMutex>(mutex, std::adopt_lock);
        }
    }
    return {};
}
} // namespace

ImageSaveService::ImageSaveService(ImageResourcePolicy& resourcePolicy, QObject* parent)
    : QObject(parent), resourcePolicy_(resourcePolicy)
{
    pool_.setMaxThreadCount(1);
    pool_.setExpiryTimeout(1000);
}

ImageSaveService::~ImageSaveService()
{
    pool_.clear();
    pool_.waitForDone();
}

bool ImageSaveService::busy() const { return busy_; }

QString ImageSaveService::sourceVersion(const QUrl& sourceUrl) const
{
    if (!sourceUrl.isLocalFile()) {
        return {};
    }
    QFile source(sourceUrl.toLocalFile());
    if (!source.open(QIODevice::ReadOnly)) {
        return {};
    }
    const auto identity = externalFileIdentity(source);
    return identity ? versionToken(*identity) : QString();
}

bool ImageSaveService::save(const QUrl& sourceUrl, const QUrl& destinationUrl,
                            const QVariantMap& editValues, const QVariantMap& exportValues,
                            QObject* requestOwner, const QString& expectedSourceVersion)
{
    if (busy_) {
        emit saveFailed(
            sourceUrl,
            QCoreApplication::translate("ImageSaveService", "Another image is still being saved."),
            requestOwner);
        return false;
    }
    if (!sourceUrl.isValid() || !sourceUrl.isLocalFile()) {
        reportSaveFailure(sourceUrl,
                          QCoreApplication::translate("ImageSaveService",
                                                      "The original image is not a local file."),
                          requestOwner);
        return false;
    }
    if (!destinationUrl.isValid() || !destinationUrl.isLocalFile()) {
        reportSaveFailure(
            sourceUrl,
            QCoreApplication::translate("ImageSaveService", "Choose a local destination file."),
            requestOwner);
        return false;
    }

    const ImageEditParameters parameters = editParametersFromMap(editValues);
    const ImageExportOptions options = exportOptionsFromMap(exportValues);
    const QPointer<QObject> ownerGuard(requestOwner);
    QFile acceptedSource(sourceUrl.toLocalFile());
    QString sourceError;
    if (!acceptedSource.open(QIODevice::ReadOnly)) {
        reportSaveFailure(sourceUrl, acceptedSource.errorString(), requestOwner);
        return false;
    }
    const auto sourceIdentity = externalFileIdentity(acceptedSource, &sourceError);
    if (!sourceIdentity) {
        reportSaveFailure(sourceUrl, sourceError, requestOwner);
        return false;
    }
    if (!expectedSourceVersion.isEmpty() &&
        versionToken(*sourceIdentity) != expectedSourceVersion) {
        reportSaveFailure(
            sourceUrl,
            QCoreApplication::translate("ImageSaveService",
                                        "The original image changed. Reopen it before saving."),
            requestOwner);
        return false;
    }

    const auto cancel = beginSave(requestOwner);

    const QString sourcePath = sourceUrl.toLocalFile();
    const QString destinationPath = destinationUrl.toLocalFile();
    pool_.start([this, sourceUrl, sourcePath, destinationPath, parameters, options, ownerGuard,
                 sourceIdentity, cancel]() {
        ImageSaveOperations::ImageSaveResult result;
        if (const auto processingLock =
                lockUnlessCancelled(resourcePolicy_.processingMutex(), *cancel);
            processingLock) {
            result = ImageSaveOperations::writeEditedImage(
                sourcePath, destinationPath, parameters, options,
                resourcePolicy_.prepareForProcessing(), sourceIdentity, {}, cancel.get());
        } else {
            result.errorMessage = QStringLiteral("cancelled"); // Never shown: see endSave().
        }
        QMetaObject::invokeMethod(
            this,
            [this, sourceUrl, result, ownerGuard]() {
                finishSave(sourceUrl, result.destinationUrl, result.errorMessage, ownerGuard);
            },
            Qt::QueuedConnection);
    });
    return true;
}

void ImageSaveService::estimateSize(const QUrl& sourceUrl, int requestId,
                                    const QVariantMap& editValues, const QVariantMap& exportValues,
                                    QObject* requestOwner)
{
    if (!sourceUrl.isValid() || !sourceUrl.isLocalFile()) {
        emit sizeEstimateReady(sourceUrl, requestId, -1,
                               QCoreApplication::translate(
                                   "ImageSaveService", "The original image is not a local file."),
                               requestOwner);
        return;
    }
    EstimateRequest request{sourceUrl,    requestId,    editValues,
                            exportValues, requestOwner, requestOwner != nullptr};
    if (estimating_ || busy_) {
        const auto existing = std::find_if(
            pendingEstimates_.begin(), pendingEstimates_.end(),
            [&request](const EstimateRequest& pending) { return pending.owner == request.owner; });
        if (existing != pendingEstimates_.end()) {
            *existing = std::move(request);
            return;
        }
        if (pendingEstimates_.size() >= 32) {
            pendingEstimates_.removeFirst();
        }
        pendingEstimates_.append(std::move(request));
        return;
    }
    startSizeEstimate(std::move(request));
}

void ImageSaveService::cancelSizeEstimate(QObject* requestOwner)
{
    if (!requestOwner) {
        pendingEstimates_.clear();
    } else {
        pendingEstimates_.removeIf([requestOwner](const EstimateRequest& request) {
            return request.owner == requestOwner;
        });
    }
}

void ImageSaveService::startSizeEstimate(EstimateRequest request)
{
    estimating_ = true;
    pool_.start([this, request = std::move(request)]() mutable {
        ImageSaveOperations::SizeEstimateResult result;
        {
            QMutexLocker processingLock(&resourcePolicy_.processingMutex());
            result = ImageSaveOperations::measureEditedImageSize(
                request.sourceUrl.toLocalFile(), editParametersFromMap(request.editValues),
                exportOptionsFromMap(request.exportValues), resourcePolicy_.prepareForProcessing());
        }
        QMetaObject::invokeMethod(
            this,
            [this, request = std::move(request), result]() {
                finishSizeEstimate(request, result.byteCount, result.errorMessage);
            },
            Qt::QueuedConnection);
    });
}

void ImageSaveService::finishSizeEstimate(const EstimateRequest& request, qint64 byteCount,
                                          const QString& errorMessage)
{
    estimating_ = false;
    startQueuedEstimateIfIdle();
    if (!request.owned || request.owner) {
        emit sizeEstimateReady(request.sourceUrl, request.requestId, byteCount, errorMessage,
                               request.owner);
    }
}

void ImageSaveService::startQueuedEstimateIfIdle()
{
    if (busy_ || estimating_) {
        return;
    }
    while (!pendingEstimates_.isEmpty()) {
        EstimateRequest next = pendingEstimates_.takeFirst();
        if (next.owned && !next.owner) {
            continue;
        }
        startSizeEstimate(std::move(next));
        return;
    }
}

bool ImageSaveService::saveFrameCopy(const QUrl& sourceUrl, const QUrl& destinationUrl,
                                     MotionPhotoFrameRaster frame, const QVariantMap& exportValues,
                                     QObject* requestOwner)
{
    if (busy_) {
        emit frameSaveFailed(
            sourceUrl,
            QCoreApplication::translate("ImageSaveService", "Another image is still being saved."),
            requestOwner);
        return false;
    }
    if (!sourceUrl.isValid() || !sourceUrl.isLocalFile()) {
        emit frameSaveFailed(sourceUrl,
                             QCoreApplication::translate("ImageSaveService",
                                                         "The Motion Photo is not a local file."),
                             requestOwner);
        return false;
    }
    if (!destinationUrl.isValid() || !destinationUrl.isLocalFile()) {
        emit frameSaveFailed(
            sourceUrl,
            QCoreApplication::translate("ImageSaveService", "Choose a local destination file."),
            requestOwner);
        return false;
    }
    if (!frame.isValid()) {
        emit frameSaveFailed(sourceUrl,
                             QCoreApplication::translate(
                                 "ImageSaveService", "No decoded Motion Photo frame is available."),
                             requestOwner);
        return false;
    }

    const ImageExportOptions options = exportOptionsFromMap(exportValues);
    const QString destinationPath = destinationUrl.toLocalFile();
    const QPointer<QObject> ownerGuard(requestOwner);

    const auto cancel = beginSave(requestOwner);

    pool_.start([this, sourceUrl, destinationPath, frame = std::move(frame), options, ownerGuard,
                 cancel]() mutable {
        ImageSaveOperations::ImageSaveResult result;
        if (const auto processingLock =
                lockUnlessCancelled(resourcePolicy_.processingMutex(), *cancel);
            processingLock) {
            result = ImageSaveOperations::writeFrameImage(
                frame, sourceUrl.toLocalFile(), destinationPath, options,
                resourcePolicy_.prepareForProcessing(), cancel.get());
        } else {
            result.errorMessage = QStringLiteral("cancelled"); // Never shown: see endSave().
        }
        QMetaObject::invokeMethod(
            this,
            [this, sourceUrl, result, ownerGuard]() {
                finishFrameSave(sourceUrl, result.destinationUrl, result.errorMessage, ownerGuard);
            },
            Qt::QueuedConnection);
    });
    return true;
}

bool ImageSaveService::cancelSave(QObject* requestOwner)
{
    if (!busy_ || !cancel_ || (activeOwned_ && activeOwner_ != requestOwner)) {
        return false;
    }
    cancel_->store(true);
    return true;
}

std::shared_ptr<std::atomic_bool> ImageSaveService::beginSave(QObject* requestOwner)
{
    busy_ = true;
    cancel_ = std::make_shared<std::atomic_bool>(false);
    activeOwner_ = requestOwner;
    activeOwned_ = requestOwner != nullptr;
    auto cancel = cancel_;
    emit busyChanged();
    return cancel;
}

bool ImageSaveService::endSave(const QString& errorMessage)
{
    // Success means the destination was replaced, even if cancel came too late.
    const bool cancelled = cancel_ && cancel_->load() && !errorMessage.isEmpty();
    cancel_.reset();
    activeOwner_.clear();
    busy_ = false;
    emit busyChanged();
    startQueuedEstimateIfIdle();
    return cancelled;
}

// The window that asked shows the failure, and its history goes with it. Keep one line in the
// error log; these messages name a cause, never a path.
void ImageSaveService::reportSaveFailure(const QUrl& sourceUrl, const QString& message,
                                         QObject* requestOwner)
{
    qWarning("Image save failed: %s", qUtf8Printable(message));
    emit saveFailed(sourceUrl, message, requestOwner);
}

void ImageSaveService::finishSave(const QUrl& sourceUrl, const QUrl& destinationUrl,
                                  const QString& errorMessage,
                                  const QPointer<QObject>& requestOwner)
{
    if (endSave(errorMessage)) {
        emit saveCancelled(sourceUrl, requestOwner.data());
        return;
    }
    if (!errorMessage.isEmpty()) {
        reportSaveFailure(sourceUrl, errorMessage, requestOwner.data());
        return;
    }
    emit saveCompleted(sourceUrl, destinationUrl, requestOwner.data());
}

void ImageSaveService::finishFrameSave(const QUrl& sourceUrl, const QUrl& destinationUrl,
                                       const QString& errorMessage,
                                       const QPointer<QObject>& requestOwner)
{
    if (endSave(errorMessage)) {
        emit frameSaveCancelled(sourceUrl, requestOwner.data());
        return;
    }
    if (!errorMessage.isEmpty()) {
        emit frameSaveFailed(sourceUrl, errorMessage, requestOwner.data());
        return;
    }
    emit frameSaveCompleted(sourceUrl, destinationUrl, requestOwner.data());
}

} // namespace Licasa
