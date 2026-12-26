#pragma once

#include <QJsonObject>
#include <QString>

namespace Licasa {

struct ApplicationIdentity {
    QString installationId;
    QString generation;
    QString generationObject;
    QString packageFamily;
    QString packageRevision;
    QString installationRoot;
    QString executablePath;
    QString sourceReceipt;

    QJsonObject toJson() const;
};

ApplicationIdentity applicationIdentity(bool includeGeneration = true);
QString applicationLaunchPath();
// The revision directory of the snap this executable runs from, such as /snap/licasa/12, or
// empty. SNAP_* variables inherited from another snap, such as an editor's terminal, do not
// count. Ask at startup: once snapd removes the revision, the kernel reports a different path.
QString runningSnapDirectory();
// Whether the snap's `current` link still names this revision: false after an update, a revert
// or a removal.
bool snapRevisionIsCurrent(const QString& snapDirectory);
// Whether the named revision of this snap is still mounted beside this one.
bool snapRevisionInstalled(const QString& snapDirectory, const QString& revision);
QString lifecycleEndpointName();
// The lock a GUI launch holds while it decides whether to join a running copy; empty without
// a lifecycle endpoint.
QString launchLockPath();
QString processStartIdentity(qint64 pid);
QString processExecutablePath(qint64 pid);
QString processExecutableHash(qint64 pid);
bool sameProcessExecutable(qint64 firstPid, qint64 secondPid);
bool canReuseExecutableGeneration(qint64 firstPid, qint64 secondPid);
QString processExecutableObject(qint64 pid);
bool sameInstallationProcessExists(QString* reason = nullptr,
                                   bool requireCompleteInspection = true);
// Whether a new launch would start beside a running copy it cannot reach. Unlike
// sameInstallationProcessExists, other launches that are still starting are not copies: they
// wait on launchLockPath, or began less than startingSeconds before this one, or after it.
bool establishedCopyExists(QString* reason = nullptr, int startingSeconds = 10);
bool scopedInstallationProcessExists(QString* reason = nullptr, int* unknownProcessCount = nullptr,
                                     bool* controlClientPending = nullptr);

} // namespace Licasa
