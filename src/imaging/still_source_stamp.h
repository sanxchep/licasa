#pragma once

#include "io/external_file_identity.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>

#include <optional>

namespace Licasa {

// The file that cached pixels or metadata came from. Size and modification time alone miss a
// rewrite or replacement that keeps them, so POSIX systems compare the native identity.
struct StillSourceStamp {
    explicit StillSourceStamp(const QFileInfo& file) : path(file.absoluteFilePath())
    {
#if defined(Q_OS_UNIX)
        identity = externalFileIdentityAtPath(path);
#else
        if (file.isFile()) {
            size = file.size();
            modified = file.lastModified();
            changed = file.metadataChangeTime();
        }
#endif
    }

    bool isValid() const
    {
#if defined(Q_OS_UNIX)
        return identity.has_value();
#else
        return size >= 0;
#endif
    }

    bool matches(const StillSourceStamp& other) const
    {
        if (path != other.path || !isValid() || !other.isValid()) {
            return false;
        }
#if defined(Q_OS_UNIX)
        return identity == other.identity;
#else
        return size == other.size && modified == other.modified && changed == other.changed;
#endif
    }

    bool isCurrent() const { return matches(StillSourceStamp(QFileInfo(path))); }

    bool matchesReader(const QImageReader& reader) const
    {
#if defined(Q_OS_UNIX)
        if (const auto* file = qobject_cast<const QFile*>(reader.device())) {
            return identity == externalFileIdentity(*file);
        }
#else
        Q_UNUSED(reader);
#endif
        // SVGZ can use a bounded buffer instead of an open file. Revalidate
        // the path before that output is retained or returned.
        return true;
    }

    QString path;
#if defined(Q_OS_UNIX)
    std::optional<ExternalFileIdentity> identity;
#else
    qint64 size = -1;
    QDateTime modified;
    QDateTime changed;
#endif
};

} // namespace Licasa
