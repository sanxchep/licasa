#include "io/checked_save_file.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QStorageInfo>

#if defined(Q_OS_UNIX)
#include <cerrno>
#include <unistd.h>
#endif

namespace Licasa {
namespace {
// QSaveFile writes to the name plus ".XXXXXX" first, and names stop at 255 bytes.
constexpr qsizetype kMaximumNameBytes = 248;

QString reason(const char* source)
{
    return QCoreApplication::translate("CheckedSaveFile", source);
}
} // namespace

bool CheckedSaveFile::open(OpenMode mode)
{
    writeFailed_ = false;
    return QSaveFile::open(mode | QIODevice::Unbuffered);
}

qint64 CheckedSaveFile::writeData(const char* data, qint64 size)
{
    if (cancelled_ && cancelled_->load(std::memory_order_relaxed)) {
        writeFailed_ = true;
        return -1;
    }
    const qint64 written = QSaveFile::writeData(data, size);
    if (written != size) {
        writeFailed_ = true;
    }
    return written;
}

bool CheckedSaveFile::commitChecked()
{
    bool complete = !writeFailed_ && error() == QFileDevice::NoError;
#if defined(Q_OS_UNIX)
    // Some filesystems report a failed write only here; Qt ignores the result.
    if (complete && ::fsync(handle()) != 0) {
        complete = errno == EINVAL || errno == ENOSYS || errno == ENOTSUP;
    }
#endif
    writeFailed_ = !complete;
    if (complete && commit()) {
        return true;
    }
    const QString message = failureReason(); // Before cancelling replaces the error.
    if (isOpen()) {
        cancelWriting();
    }
    setErrorString(message);
    return false;
}

QString CheckedSaveFile::failureReason() const
{
    const QFileInfo destination(fileName());
    if (destination.isDir()) {
        return reason(QT_TRANSLATE_NOOP(
            "CheckedSaveFile", "A folder already has that name. Choose another file name."));
    }
    const QFileInfo folder(destination.absolutePath());
    if (!folder.isDir()) {
        return reason(
            QT_TRANSLATE_NOOP("CheckedSaveFile", "The destination folder no longer exists."));
    }
    if (QFile::encodeName(destination.fileName()).size() > kMaximumNameBytes) {
        return reason(QT_TRANSLATE_NOOP("CheckedSaveFile",
                                        "That file name is too long. Choose a shorter one."));
    }
    const QStorageInfo storage(folder.absoluteFilePath());
    if (storage.isValid() && storage.isReadOnly()) {
        return reason(QT_TRANSLATE_NOOP(
            "CheckedSaveFile", "The destination drive is read-only. Choose another folder."));
    }
    if (!folder.isWritable() || (destination.exists() && !destination.isWritable())) {
        return reason(QT_TRANSLATE_NOOP(
            "CheckedSaveFile",
            "You do not have permission to save there. Choose another folder or file name."));
    }
    if (error() == QFileDevice::ResourceError ||
        (storage.isValid() && storage.bytesAvailable() < 1024 * 1024)) {
        return reason(QT_TRANSLATE_NOOP(
            "CheckedSaveFile", "There is not enough free space on the destination drive."));
    }
    if (writeFailed_) {
        return reason(QT_TRANSLATE_NOOP(
            "CheckedSaveFile",
            "The file could not be written completely. Check the free space on the drive."));
    }
    return reason(QT_TRANSLATE_NOOP("CheckedSaveFile", "The file could not be written: %1"))
        .arg(errorString());
}

} // namespace Licasa
