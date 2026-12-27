#include "platform/single_instance.h"

#include "app/application_lifecycle.h"
#include "app/window_manager.h"
#include "platform/application_identity.h"
#include "platform/lifecycle_control.h"

#include <QCoreApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QThread>
#include <QTimer>

#include <memory>

namespace Licasa {
namespace {

// A running copy that is busy opening a large selection needs longer than a status check does.
constexpr int launchReplyTimeoutMs = 5000;

bool runningInstanceExists()
{
    const auto reply = lifecycleRequest(QStringLiteral("status"));
    return lifecycleResultExitCode(reply) == 0;
}

} // namespace

LaunchOptions parseLaunchOptions(const QStringList& arguments)
{
    LaunchOptions options;
    for (int index = 1; index < arguments.size(); ++index) {
        const QString& argument = arguments.at(index);
        if (argument == QStringLiteral("--background")) {
            options.background = true;
            continue;
        }
        if (argument == QStringLiteral("--quit")) {
            continue;
        }
        const QFileInfo fileInfo(argument);
        const bool isFile = fileInfo.exists() && fileInfo.isFile();
        const QUrl url = isFile ? QUrl::fromLocalFile(fileInfo.absoluteFilePath())
                                : QUrl::fromUserInput(argument);
        if (options.initialUrl.isEmpty()) {
            options.initialUrl = url;
        } else if (!url.isEmpty() && (isFile || !argument.startsWith(QLatin1Char('-')))) {
            options.additionalUrls.append(url);
        }
    }
    return options;
}

ForwardLaunchResult forwardLaunchToExistingInstance(const LaunchOptions& options, LaunchPhase phase,
                                                    qsizetype* handedOver)
{
    // A Snap never leaves a launch unanswered: when the running copy cannot take it, the file is
    // shown here. The other formats stop and say why.
    const QString snapDirectory = runningSnapDirectory();
    const auto notForwarded = [&](const QString& reason) {
        if (snapDirectory.isEmpty()) {
            qCritical().noquote() << reason;
            return ForwardLaunchResult::Blocked;
        }
        if (options.background && options.initialUrl.isEmpty()) {
            return ForwardLaunchResult::Forwarded; // A login start has nothing to show.
        }
        qWarning().noquote() << "Opening in a separate window:" << reason;
        return ForwardLaunchResult::Standalone;
    };
    if (lifecycleEndpointName().isEmpty()) {
        QString reason;
        if (establishedCopyExists(&reason)) {
            return notForwarded(reason);
        }
        return ForwardLaunchResult::NoInstance;
    }
    auto reply = lifecycleRequest(QStringLiteral("status"), {}, launchReplyTimeoutMs);
    if (reply.value(QStringLiteral("result")).toString() == QStringLiteral("absent")) {
        // In a Snap every copy that can take a launch holds the socket, and none does. Other
        // processes are separate windows or launches waiting for this one.
        QString reason;
        if (snapDirectory.isEmpty() && establishedCopyExists(&reason)) {
            return notForwarded(reason);
        }
        return ForwardLaunchResult::NoInstance;
    }
    if (lifecycleResultExitCode(reply) != 0) {
        return notForwarded(
            QStringLiteral("Cannot safely contact the existing Licasa installation: ") +
            reply.value(QStringLiteral("message")).toString());
    }
    const QString residentGeneration = reply.value(QStringLiteral("generation")).toString();
    const qint64 residentPid = qint64(reply.value(QStringLiteral("pid")).toDouble());
    const QString residentStart = reply.value(QStringLiteral("startIdentity")).toString();
    const auto afterResidentExit = [&] {
        QElapsedTimer wait;
        wait.start();
        while (processStartIdentity(residentPid) == residentStart && wait.elapsed() < 1000) {
            QThread::msleep(10);
        }
        QString reason;
        if (processStartIdentity(residentPid) == residentStart) {
            return notForwarded(QStringLiteral(
                "The existing Licasa instance is still exiting. Retry when it completes."));
        }
        if (snapDirectory.isEmpty() && establishedCopyExists(&reason)) {
            return notForwarded(reason);
        }
        return ForwardLaunchResult::NoInstance;
    };
    // A Snap copy that noticed an update leaves on its own; take its place once it has.
    const bool mayReplaceLeaving = phase == LaunchPhase::BeforeGui || !snapDirectory.isEmpty();
    if (mayReplaceLeaving &&
        reply.value(QStringLiteral("state")).toString() == QStringLiteral("stopping")) {
        return afterResidentExit();
    }
    // Each Snap revision has its own files, even when the executable is byte-identical.
    const QString residentRevision = reply.value(QStringLiteral("packageRevision")).toString();
    const bool otherRevision =
        !snapDirectory.isEmpty() && residentRevision != applicationIdentity(false).packageRevision;
    if (otherRevision ||
        (!canReuseExecutableGeneration(QCoreApplication::applicationPid(), residentPid) &&
         residentGeneration != applicationIdentity().generation)) {
        // A newer (or intentionally older) binary may take over only an empty cooperative
        // predecessor. Otherwise user work never goes to stale code: deb, RPM and AppImage
        // replace files under a running copy. A Snap revision is a read-only image that stays
        // whole until snapd removes it, so a busy copy of an installed one can take the file.
        reply = lifecycleRequest(QStringLiteral("prepare-update"));
        const bool prepared = lifecycleResultExitCode(reply) == 0;
        if (prepared) {
            if (runLifecycleControl(QStringLiteral("stop-for-update")) == 0) {
                return ForwardLaunchResult::NoInstance;
            }
            (void)lifecycleRequest(QStringLiteral("cancel-update"));
        }
        if (!snapRevisionInstalled(snapDirectory, residentRevision)) {
            return notForwarded(
                prepared ? QStringLiteral("The existing Licasa instance did not stop.")
                         : QStringLiteral("Another generation has active work. Finish it and Quit "
                                          "Licasa before retrying."));
        }
    }
    if (options.background && options.initialUrl.isEmpty()) {
        // A duplicate login or background start has nothing to show.
        return ForwardLaunchResult::Forwarded;
    }
    QJsonObject arguments{
        {QStringLiteral("generation"), residentGeneration},
        {QStringLiteral("desktopSessionId"),
         applicationIdentity(false).toJson().value(QStringLiteral("desktopSessionId"))}};
    const QString operation =
        options.initialUrl.isEmpty() ? QStringLiteral("show") : QStringLiteral("open");
    // One request for each file. A launch without a file sends one, to show the running copy.
    const QList<QUrl> urls = QList<QUrl>{options.initialUrl} + options.additionalUrls;
    bool writeAttempted = false;
    qsizetype taken = 0;
    for (; taken < urls.size(); ++taken) {
        if (!options.initialUrl.isEmpty()) {
            arguments.insert(QStringLiteral("url"), urls.at(taken).toString(QUrl::FullyEncoded));
        }
        reply = lifecycleRequest(operation, arguments, launchReplyTimeoutMs, &writeAttempted);
        if (lifecycleResultExitCode(reply) != 0) {
            break;
        }
    }
    if (handedOver) {
        *handedOver = taken;
    }
    if (taken == urls.size()) {
        return ForwardLaunchResult::Forwarded;
    }
    if (mayReplaceLeaving &&
        ((!writeAttempted &&
          reply.value(QStringLiteral("result")).toString() == QStringLiteral("absent")) ||
         (reply.value(QStringLiteral("result")).toString() == QStringLiteral("busy") &&
          reply.value(QStringLiteral("state")).toString() == QStringLiteral("stopping") &&
          reply.value(QStringLiteral("pid")).toDouble() == double(residentPid) &&
          reply.value(QStringLiteral("startIdentity")).toString() == residentStart))) {
        return afterResidentExit();
    }
    const QString refusal = QStringLiteral(
        "The existing Licasa instance is preparing an update. Retry when it completes.");
    // A refused or unsent request was not acted on. An unanswered one may still be shown by
    // the running copy, so it is not opened a second time.
    const QString result = reply.value(QStringLiteral("result")).toString();
    if (!writeAttempted || result == QStringLiteral("busy") ||
        result == QStringLiteral("wrong-installation")) {
        return notForwarded(refusal);
    }
    qCritical().noquote() << refusal;
    return ForwardLaunchResult::Blocked;
}

SingleInstanceServer::SingleInstanceServer(WindowManager* windowManager,
                                           ApplicationLifecycle* lifecycle, QObject* parent)
    : QObject(parent), windowManager_(windowManager), lifecycle_(lifecycle)
{
    connect(&server_, &QLocalServer::newConnection, this,
            &SingleInstanceServer::acceptPendingConnections);
}

bool SingleInstanceServer::start()
{
    const QString name = lifecycleEndpointName();
    if (name.isEmpty()) {
        qWarning() << "Private lifecycle IPC is unavailable; managed updates require full Quit.";
        return true;
    }
    server_.setSocketOptions(QLocalServer::UserAccessOption);
    if (server_.listen(name)) {
        return true;
    }
    // Probe afresh before unlinking, and never replace a foreign file/symlink.
    if (runningInstanceExists() || !lifecycleSocketIsOwned(name)) {
        qCritical() << "Another listener or unsafe file owns the lifecycle endpoint.";
        return false;
    }
    QLocalSocket probe;
    probe.connectToServer(name);
    if (probe.waitForConnected(200) || probe.error() != QLocalSocket::ConnectionRefusedError) {
        qCritical() << "The lifecycle endpoint may still be live.";
        return false;
    }
    QLocalServer::removeServer(name);
    if (server_.listen(name)) {
        return true;
    }
    qCritical() << "Unable to start the lifecycle server:" << server_.errorString();
    return false;
}

void SingleInstanceServer::stop() { server_.close(); }

void SingleInstanceServer::acceptPendingConnections()
{
    while (QLocalSocket* socket = server_.nextPendingConnection()) {
        if (!lifecyclePeerIdentity(*socket)) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        struct ReadState {
            QByteArray buffer;
            bool finished = false;
        };
        const auto state = std::make_shared<ReadState>();
        const auto consume = [this, socket, state] {
            if (state->finished) {
                return;
            }
            if (socket->bytesAvailable() > maximumLifecycleBytes - state->buffer.size()) {
                state->finished = true;
                socket->abort();
                return;
            }
            state->buffer += socket->readAll();
            const qsizetype newline = state->buffer.indexOf('\n');
            if (newline < 0) {
                return;
            }
            state->finished = true;
            const QJsonObject reply = processPayload(state->buffer.left(newline));
            socket->write(QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n');
            socket->flush();
            socket->disconnectFromServer();
        };
        connect(socket, &QLocalSocket::readyRead, socket, consume);
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        // Bound silent/partial clients as well as command bytes.
        QTimer::singleShot(2000, socket, [socket] {
            socket->abort();
            socket->deleteLater();
        });
        consume();
    }
}

QJsonObject SingleInstanceServer::processPayload(const QByteArray& payload)
{
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(payload, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return lifecycleError(QStringLiteral("unsupported"),
                              QStringLiteral("A JSON lifecycle command is required."));
    }
    const QJsonObject request = document.object();
    if (request.value(QStringLiteral("protocol")).toInt() != 1) {
        return lifecycleError(QStringLiteral("unsupported"));
    }
    if (request.value(QStringLiteral("installationId")).toString() !=
        applicationIdentity().installationId) {
        return lifecycleError(QStringLiteral("wrong-installation"));
    }
    const QString operation = request.value(QStringLiteral("operation")).toString();
    if (operation == QStringLiteral("open") || operation == QStringLiteral("show")) {
        if (request.value(QStringLiteral("generation")).toString() !=
            applicationIdentity().generation) {
            return lifecycleError(QStringLiteral("wrong-installation"),
                                  QStringLiteral("Build generation differs."));
        }
        if (request.value(QStringLiteral("desktopSessionId")) !=
            applicationIdentity(false).toJson().value(QStringLiteral("desktopSessionId"))) {
            return lifecycleError(
                QStringLiteral("busy"),
                QStringLiteral("This installation is active in another desktop session."));
        }
        if (!lifecycle_ || !lifecycle_->launchAllowed()) {
            auto reply = lifecycleError(QStringLiteral("busy"));
            if (lifecycle_) {
                reply.insert(QStringLiteral("state"),
                             lifecycle_->status().value(QStringLiteral("state")));
            }
            return reply;
        }
        if (operation == QStringLiteral("show")) {
            if (windowManager_) {
                windowManager_->showAnyWindow();
            }
        } else {
            const QUrl url =
                QUrl::fromEncoded(request.value(QStringLiteral("url")).toString().toUtf8());
            if (!url.isValid() || url.isEmpty() || !windowManager_ ||
                !windowManager_->openInNewWindow(url)) {
                return lifecycleError(QStringLiteral("broken"),
                                      QStringLiteral("Cannot open the requested image."));
            }
        }
        return lifecycleError(QStringLiteral("accepted"));
    }
    QJsonObject reply = applicationIdentity().toJson();
    const QJsonObject result =
        lifecycle_ ? lifecycle_->command(operation)
                   : QJsonObject{{QStringLiteral("result"), QStringLiteral("broken")}};
    for (auto it = result.begin(); it != result.end(); ++it) {
        reply.insert(it.key(), it.value());
    }
    return reply;
}

} // namespace Licasa
