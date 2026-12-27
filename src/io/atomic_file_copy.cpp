#include "io/atomic_file_copy.h"

#include "io/checked_save_file.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#include <algorithm>
#include <array>

namespace Licasa {

bool destinationAliasesSource(const QString& destinationPath, const QString& sourcePath,
                              const ExternalFileIdentity& sourceIdentity)
{
    if (QDir::cleanPath(QFileInfo(destinationPath).absoluteFilePath()) ==
        QDir::cleanPath(QFileInfo(sourcePath).absoluteFilePath())) {
        return true;
    }

#if defined(Q_OS_UNIX)
    const auto identity = externalFileIdentityAtPath(destinationPath);
    return identity && identity->device == sourceIdentity.device &&
           identity->inode == sourceIdentity.inode;
#else
    Q_UNUSED(sourceIdentity);
    return false;
#endif
}

QString copyFileRangeAtomically(QFile& source, const ExternalFileIdentity& identity,
                                CheckedByteRange range, const QString& destinationPath,
                                const CopyControl& control)
{
    const auto unchanged = [&]() {
        const auto current = externalFileIdentity(source);
        return current && *current == identity;
    };
    const QString changedError =
        QCoreApplication::translate("AtomicFileCopy", "The source file changed during export.");
    if (!unchanged()) {
        return changedError;
    }
    if (!checkedByteRange(identity.size, range.offset, range.length)) {
        return QCoreApplication::translate("AtomicFileCopy",
                                           "The export range no longer fits the source file.");
    }
    const auto aliasesSource = [&]() {
        return destinationAliasesSource(destinationPath, source.fileName(), identity);
    };
    const auto aliasError = []() {
        return QCoreApplication::translate(
            "AtomicFileCopy", "Choose a destination that is not an alias of the source file.");
    };
    if (aliasesSource()) {
        return aliasError();
    }
    // A regular QFile's signed size and the range check bound this conversion.
    if (!source.seek(qint64(range.offset))) {
        return QCoreApplication::translate("AtomicFileCopy", "Unable to seek the export source.");
    }

    CheckedSaveFile output(destinationPath);
    output.setDirectWriteFallback(false);
    output.setCancellation(control.cancelled);
    if (!output.open(QIODevice::WriteOnly)) {
        return output.failureReason();
    }
    const auto cancelled = [&control]() {
        return control.cancelled && control.cancelled->load(std::memory_order_relaxed);
    };
    const QString cancelledError =
        QCoreApplication::translate("AtomicFileCopy", "The export was cancelled.");

    std::array<char, 256 * 1024> buffer;
    quint64 remaining = range.length;
    while (remaining > 0) {
        if (cancelled()) {
            output.cancelWriting();
            return cancelledError;
        }
        const qint64 request = qint64(std::min<quint64>(remaining, buffer.size()));
        if (!unchanged() || source.read(buffer.data(), request) != request) {
            output.cancelWriting();
            return changedError;
        }
        if (output.write(buffer.data(), request) != request) {
            const QString error = output.failureReason();
            output.cancelWriting();
            return error;
        }
        remaining -= quint64(request);
        if (control.progress) {
            control.progress(range.length - remaining, range.length);
        }
    }
    if (!unchanged()
#if defined(Q_OS_UNIX)
        || externalFileIdentityAtPath(source.fileName()) != identity
#endif
    ) {
        output.cancelWriting();
        return changedError;
    }
    if (aliasesSource()) {
        output.cancelWriting();
        return aliasError();
    }
    if (cancelled()) {
        output.cancelWriting();
        return cancelledError;
    }
    if (!output.commitChecked()) {
        return output.errorString();
    }
    return {};
}

} // namespace Licasa
