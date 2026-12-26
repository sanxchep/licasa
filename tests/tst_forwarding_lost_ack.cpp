// Deterministic multiprocess regression for F-000018 (forwarding ambiguity).
//
// The client calls the real Licasa::forwardLaunchToExistingInstance()
// against a real peer process (a second instance of this test binary) that
// speaks the lifecycle protocol over a QLocalServer on the private endpoint.
// Synchronisation is by explicit pipe messages (ready / CONN / OPEN), never
// sleeps. Cases:
//  - accept:          status ready, open accepted -> Forwarded, exactly one open.
//  - lost-ack:         status ready, open written and recorded, peer then
//                      disconnects without a reply -> Blocked, no second open.
//                      The peer stays alive; the client must not replay.
//  - stopping:         status reports busy/stopping -> Blocked, no open.
//  - changed-identity: status reply carries a mismatched startIdentity ->
//                      Blocked, no open.
//  - pre-write:       peer exits before the client call -> NoInstance
//                      (pre-write disappearance, distinct from lost-ack).
//  - launchOutcomes:   the same calls as a Snap (SNAP set to this binary's
//                      directory), which never leaves a launch unanswered,
//                      beside the native cases that still stop. Launches of
//                      several files send one open for each and report how
//                      many the peer took before it stopped answering.
// The peer provides valid executable, PID, start-identity and installation
// receipts so the real credential/identity checks run. This proves the
// forwarding protocol, not a displayed image: a separate real-application
// entry-point test must check the visible target, launch exclusions, cold
// fallback and startup-lock ownership (see docs/MAINTENANCE_HISTORY.md, 20 Dec).

#include "platform/application_identity.h"
#include "platform/lifecycle_control.h"
#include "platform/single_instance.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSocketNotifier>
#include <QTemporaryDir>
#include <QTest>
#include <QTextStream>
#include <QTimer>

#include <utility>

#include <unistd.h>

namespace Licasa {
using namespace std::literals;

#if defined(LICASA_FORWARDING_BEFORE_GUI)
inline ForwardLaunchResult forwardingCall(const LaunchOptions& options)
{
    return forwardLaunchToExistingInstance(options, LaunchPhase::BeforeGui);
}
#else
inline ForwardLaunchResult forwardingCall(const LaunchOptions& options)
{
    return forwardLaunchToExistingInstance(options);
}
#endif

void writeLine(const QString& line)
{
    const QByteArray bytes = line.toUtf8() + '\n';
    // The parent reads whole lines, so a lost write already fails its expectation.
    [[maybe_unused]] const auto written =
        ::write(STDOUT_FILENO, bytes.constData(), size_t(bytes.size()));
}

struct ServerContext {
    QString mode;
    QLocalServer server;
};

class ForwardingLostAckTests final : public QObject {
    Q_OBJECT

  private slots:
    void initTestCase()
    {
        previousRuntime_ = qgetenv("XDG_RUNTIME_DIR");
        previousSnap_ = qgetenv("SNAP");
        // Create under /tmp directly: the session TMPDIR (.cache/tmp) has
        // group-writable ancestors without the sticky bit, so the private
        // runtime ancestry check rejects it.
        runtime_ = std::make_unique<QTemporaryDir>(QStringLiteral("/tmp/licasa-forwarding-XXXXXX"));
        QVERIFY(runtime_->isValid());
        QVERIFY(QFile::setPermissions(runtime_->path(), QFileDevice::ReadOwner |
                                                            QFileDevice::WriteOwner |
                                                            QFileDevice::ExeOwner));
        QVERIFY(qputenv("XDG_RUNTIME_DIR", QFile::encodeName(runtime_->path())));
        photoPath_ = runtime_->filePath(QStringLiteral("photo.jpg"));
        {
            QFile photo(photoPath_);
            QVERIFY(photo.open(QIODevice::WriteOnly));
            photo.write("fake-jpeg\n");
        }
    }

    void cleanupTestCase()
    {
        if (previousRuntime_.isNull()) {
            qunsetenv("XDG_RUNTIME_DIR");
        } else {
            qputenv("XDG_RUNTIME_DIR", previousRuntime_);
        }
    }

    void cleanup()
    {
        if (previousSnap_.isNull()) {
            qunsetenv("SNAP");
        } else {
            qputenv("SNAP", previousSnap_);
        }
        QLocalServer::removeServer(lifecycleEndpointName()); // Left by a failed case.
    }

    void launchOutcomes_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<bool>("snap");
        QTest::addColumn<int>("phase");
        QTest::addColumn<bool>("background");
        QTest::addColumn<int>("expected");
        QTest::addColumn<int>("opens");
        QTest::addColumn<int>("files");
        QTest::addColumn<int>("taken");
        const auto row = [](const char* name, const char* mode, bool snap, LaunchPhase phase,
                            bool background, ForwardLaunchResult expected, int opens, int files = 1,
                            int taken = -1) {
            // A launch without further detail hands over its one file only when it is accepted.
            const int handed = taken >= 0 ? taken : expected == ForwardLaunchResult::Forwarded;
            QTest::newRow(name) << QString::fromLatin1(mode) << snap << int(phase) << background
                                << int(expected) << opens << files << handed;
        };
        constexpr auto early = LaunchPhase::BeforeGui;
        constexpr auto gui = LaunchPhase::Gui;
        constexpr auto forwarded = ForwardLaunchResult::Forwarded;
        constexpr auto blocked = ForwardLaunchResult::Blocked;
        constexpr auto separate = ForwardLaunchResult::Standalone;
        constexpr auto none = ForwardLaunchResult::NoInstance;
        row("snap-accepted", "accept", true, early, false, forwarded, 1);
        row("snap-refused", "busy", true, early, false, separate, 1);
        row("snap-unanswered", "lost-ack", true, early, false, blocked, 1);
        row("snap-invalid-reply", "changed-identity", true, early, false, separate, 0);
        row("snap-invalid-reply-at-login", "changed-identity", true, gui, true, forwarded, 0, 1, 0);
        row("snap-removed-predecessor", "other-revision", true, early, false, separate, 0);
        row("snap-leaving-copy", "leaving", true, gui, false, none, 0);
        row("snap-leaves-on-open", "stopping-on-open", true, gui, false, none, 1);
        row("native-refused", "busy", false, early, false, blocked, 1);
        row("native-ignores-revision", "other-revision", false, early, false, forwarded, 1);
        row("native-selection", "accept", false, early, false, forwarded, 3, 3, 3);
        row("native-selection-refused", "busy-after-one", false, early, false, blocked, 2, 3, 1);
        row("snap-selection-refused", "busy-after-one", true, early, false, separate, 2, 3, 1);
        row("snap-selection-unanswered", "lost-ack", true, early, false, blocked, 1, 3, 0);
        row("snap-selection-left-behind", "stopping-after-one", true, gui, false, none, 2, 3, 1);
    }

    void launchOutcomes()
    {
        QFETCH(QString, mode);
        QFETCH(bool, snap);
        QFETCH(int, phase);
        QFETCH(bool, background);
        QFETCH(int, expected);
        QFETCH(int, opens);
        QFETCH(int, files);
        QFETCH(int, taken);
        if (snap) {
            // The test binary stands in for the Snap's executable.
            QVERIFY(qputenv(
                "SNAP", QFile::encodeName(
                            QFileInfo(QCoreApplication::applicationFilePath()).absolutePath())));
        }
        QProcess server;
        QVERIFY(startServer(mode, server));
        LaunchOptions options{
            background ? QUrl{} : QUrl::fromLocalFile(photoPath_), background, {}};
        for (int file = 2; file <= files; ++file) {
            options.additionalUrls.append(QUrl::fromLocalFile(photoPath_ + QString::number(file)));
        }
        qsizetype handedOver = -1;

        const auto result =
            forwardLaunchToExistingInstance(options, LaunchPhase(phase), &handedOver);

        server.waitForReadyRead(2000);
        const QByteArray output = server.readAllStandardOutput();
        QCOMPARE(int(result), expected);
        QCOMPARE(countOccurrences(output, "OPEN "), opens);
        // A launch that never got as far as sending leaves the count alone.
        QCOMPARE(qMax(qsizetype(0), handedOver), qsizetype(taken));
        if (files > 1 && opens == files) {
            // Every file once, in the order given.
            QByteArray sent = "OPEN " + options.initialUrl.toEncoded() + '\n';
            for (const QUrl& url : std::as_const(options.additionalUrls)) {
                sent += "CONN\nOPEN " + url.toEncoded() + '\n';
            }
            QVERIFY2(output.contains(sent), output.constData());
        }
        stopServer(server);
    }

    void launchKeepsEveryFile()
    {
        const QString second = photoPath_ + QStringLiteral(" second.png");
        QVERIFY(QFile::copy(photoPath_, second));
        const auto options = parseLaunchOptions(
            {QStringLiteral("licasa"), photoPath_, QStringLiteral("--unknown"), second});
        QCOMPARE(options.initialUrl, QUrl::fromLocalFile(photoPath_));
        QCOMPARE(options.additionalUrls, QList<QUrl>{QUrl::fromLocalFile(second)});
        QVERIFY(QFile::remove(second));
    }

    void acceptReplyOpensOnce()
    {
        QProcess server;
        QVERIFY(startServer(QStringLiteral("accept"), server));
        const auto result =
            forwardingCall(LaunchOptions{QUrl::fromLocalFile(photoPath_), false, {}});

        server.waitForReadyRead(2000);
        const QByteArray output = server.readAllStandardOutput();

        QCOMPARE(result, ForwardLaunchResult::Forwarded);
        QCOMPARE(countOccurrences(output, "CONN\n"), 2);
        QCOMPARE(countOccurrences(output, "OPEN "), 1);
        QVERIFY(output.contains(
            "OPEN " + QUrl::fromLocalFile(photoPath_).toString(QUrl::FullyEncoded).toUtf8()));
        stopServer(server);
    }

    void lostAckAfterWriteBlocksWithoutReplay()
    {
        QProcess server;
        QVERIFY(startServer(QStringLiteral("lost-ack"), server));
        const auto result =
            forwardingCall(LaunchOptions{QUrl::fromLocalFile(photoPath_), false, {}});
        QCOMPARE(result, ForwardLaunchResult::Blocked);
        // The peer is still alive: the write was attempted and the reply was
        // lost, so the client must not replay or start a second owner.
        QVERIFY(server.state() != QProcess::NotRunning);
        server.waitForReadyRead(2000);
        const QByteArray output = server.readAllStandardOutput();
        QCOMPARE(countOccurrences(output, "CONN\n"), 2);
        QCOMPARE(countOccurrences(output, "OPEN "), 1);
        stopServer(server);
    }

    void stoppingStateBlocks()
    {
        QProcess server;
        QVERIFY(startServer(QStringLiteral("stopping"), server));
        const auto result =
            forwardingCall(LaunchOptions{QUrl::fromLocalFile(photoPath_), false, {}});
        QCOMPARE(result, ForwardLaunchResult::Blocked);
        server.waitForReadyRead(2000);
        const QByteArray output = server.readAllStandardOutput();
        QCOMPARE(countOccurrences(output, "CONN\n"), 1);
        QCOMPARE(countOccurrences(output, "OPEN "), 0);
        stopServer(server);
    }

    void changedIdentityRejects()
    {
        QProcess server;
        QVERIFY(startServer(QStringLiteral("changed-identity"), server));
        const auto result =
            forwardingCall(LaunchOptions{QUrl::fromLocalFile(photoPath_), false, {}});
        QCOMPARE(result, ForwardLaunchResult::Blocked);
        server.waitForReadyRead(2000);
        const QByteArray output = server.readAllStandardOutput();
        QCOMPARE(countOccurrences(output, "CONN\n"), 1);
        QCOMPARE(countOccurrences(output, "OPEN "), 0);
        stopServer(server);
    }

    void preWriteDisappearanceIsNoInstance()
    {
        QProcess server;
        QVERIFY(startServer(QStringLiteral("accept"), server));
        // Peer exits before the client call: pre-write disappearance.
        stopServer(server);
        QCOMPARE(server.state(), QProcess::NotRunning);
        QVERIFY(server.exitCode() == 0);
        const QString endpoint = lifecycleEndpointName();
        QVERIFY(!QFileInfo(endpoint).exists());
        const auto result =
            forwardingCall(LaunchOptions{QUrl::fromLocalFile(photoPath_), false, {}});
        QCOMPARE(result, ForwardLaunchResult::NoInstance);
    }

    bool startServer(const QString& mode, QProcess& server)
    {
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("LICASA_FORWARDING_FIXTURE"), mode);
        environment.insert(QStringLiteral("XDG_RUNTIME_DIR"), QFile::encodeName(runtime_->path()));
        server.setProgram(QCoreApplication::applicationFilePath());
        server.setProcessEnvironment(environment);
        server.setWorkingDirectory(QDir(runtime_->path()).path());
        server.start();
        if (!server.waitForReadyRead(5000) || server.readAllStandardOutput() != "ready\n") {
            return false;
        }
        return true;
    }

    void stopServer(QProcess& server)
    {
        server.closeWriteChannel();
        if (server.state() != QProcess::NotRunning && !server.waitForFinished(5000)) {
            server.kill();
            QVERIFY(server.waitForFinished(5000));
        }
        const QString endpoint = lifecycleEndpointName();
        QLocalServer::removeServer(endpoint);
    }

    int countOccurrences(const QByteArray& haystack, const QString& needle)
    {
        int count = 0;
        int offset = 0;
        while ((offset = haystack.indexOf(needle.toUtf8(), offset)) >= 0) {
            ++count;
            offset += needle.size();
        }
        return count;
    }

  private:
    QByteArray previousRuntime_;
    QByteArray previousSnap_;
    std::unique_ptr<QTemporaryDir> runtime_;
    QString photoPath_;
};

int runServer(int argc, char* argv[], const QString& mode)
{
    QCoreApplication application(argc, argv);
    application.setApplicationName(QStringLiteral("licasa-forwarding-test"));
    application.setOrganizationName(QStringLiteral("licasa"));
    QLocalServer server;
    const QString endpoint = lifecycleEndpointName();
    if (endpoint.isEmpty()) {
        return 20;
    }
    server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!server.listen(endpoint)) {
        return 21;
    }
    int opened = 0;
    const auto onConnection = [&server, &mode, &opened] {
        while (server.hasPendingConnections()) {
            QLocalSocket* socket = server.nextPendingConnection();
            writeLine(QStringLiteral("CONN"));
            const auto consume = [socket, mode, &opened] {
                if (!socket->canReadLine()) {
                    return;
                }
                const QByteArray line = socket->readLine();
                QJsonParseError error;
                const auto document = QJsonDocument::fromJson(line, &error);
                if (error.error != QJsonParseError::NoError || !document.isObject()) {
                    return;
                }
                const auto request = document.object();
                const QString operation = request.value(QStringLiteral("operation")).toString();
                QJsonObject reply = applicationIdentity().toJson();
                if (mode == QStringLiteral("other-revision")) {
                    reply.insert(QStringLiteral("packageRevision"), QStringLiteral("x1"));
                }
                const auto exitSoon = [] {
                    QTimer::singleShot(200, QCoreApplication::instance(), &QCoreApplication::quit);
                };
                const auto answer = [socket, &reply](const QString& result) {
                    reply.insert(QStringLiteral("result"), result);
                    socket->write(QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n');
                    socket->flush();
                    socket->disconnectFromServer();
                };
                if (operation == QStringLiteral("status")) {
                    const bool stopping = mode == QStringLiteral("stopping");
                    const bool leaving = mode == QStringLiteral("leaving");
                    reply.insert(QStringLiteral("state"), stopping || leaving
                                                              ? QStringLiteral("stopping")
                                                              : QStringLiteral("ready"));
                    if (mode == QStringLiteral("changed-identity")) {
                        reply.insert(QStringLiteral("startIdentity"), QStringLiteral("bogus"));
                    }
                    answer(stopping ? QStringLiteral("busy") : QStringLiteral("ready"));
                    if (leaving) {
                        exitSoon();
                    }
                    return;
                }
                if (operation == QStringLiteral("open") || operation == QStringLiteral("show")) {
                    writeLine(QStringLiteral("OPEN ") +
                              request.value(QStringLiteral("url")).toString());
                    if (mode == QStringLiteral("lost-ack")) {
                        // Write attempted, then close without a reply. Peer stays
                        // alive (stdin loop below); the client must not replay.
                        socket->disconnectFromServer();
                        return;
                    }
                    const bool first = opened++ == 0;
                    if (mode == QStringLiteral("busy") ||
                        (mode == QStringLiteral("busy-after-one") && !first)) {
                        answer(QStringLiteral("busy"));
                        return;
                    }
                    if (mode == QStringLiteral("stopping-on-open") ||
                        (mode == QStringLiteral("stopping-after-one") && !first)) {
                        reply.insert(QStringLiteral("state"), QStringLiteral("stopping"));
                        answer(QStringLiteral("busy"));
                        exitSoon();
                        return;
                    }
                    answer(QStringLiteral("accepted"));
                    return;
                }
                if (operation == QStringLiteral("prepare-update") &&
                    mode == QStringLiteral("other-revision")) {
                    answer(QStringLiteral("busy"));
                    return;
                }
                answer(QStringLiteral("accepted"));
            };
            QObject::connect(socket, &QLocalSocket::readyRead, socket, consume);
            QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            consume();
        }
    };
    QObject::connect(&server, &QLocalServer::newConnection, &application, onConnection);
    QSocketNotifier input(STDIN_FILENO, QSocketNotifier::Read);
    QObject::connect(&input, &QSocketNotifier::activated, &application, [] {
        char byte;
        if (::read(STDIN_FILENO, &byte, 1) <= 0) {
            QCoreApplication::exit(0);
        }
    });
    writeLine(QStringLiteral("ready"));
    return application.exec();
}

} // namespace Licasa

int main(int argc, char* argv[])
{
    const QString fixture = qgetenv("LICASA_FORWARDING_FIXTURE");
    if (!fixture.isEmpty()) {
        return Licasa::runServer(argc, argv, fixture);
    }
    QGuiApplication application(argc, argv);
    Licasa::ForwardingLostAckTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_forwarding_lost_ack.moc"
