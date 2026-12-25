// The RAW decoder runs in a sandboxed worker process. These tests check what such a process may
// not do, that it holds nothing it was not given, and that a failing worker costs one picture.

#include "imaging/codec_plugins.h"
#include "imaging/image_decode_contract.h"
#include "imaging/image_resource_policy.h"
#include "isolation/decode_protocol.h"
#include "isolation/worker_sandbox.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QLibraryInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>

#include <array>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <csignal>
#include <cstddef>
#include <cstdio>
#include <fcntl.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <mutex>
#include <sched.h>
#include <string>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/ptrace.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace Contract = Licasa::ImageDecodeContract;
namespace Isolation = Licasa::Isolation;

namespace {
constexpr quint64 budget = 100'000'000;

QString fixture(const char* name)
{
    return QStringLiteral(LICASA_SOURCE_DIR "/tests/test-assets/modern/raw/") +
           QString::fromLatin1(name);
}

QString errorOf(const QImageReader& reader)
{
    return reader.device()->property(Contract::errorProperty).toString();
}

// The sandbox cannot be removed again, so this runs as a program of its own. It prints what
// the filter let through and returns 0 if that is nothing.
int probeSandbox(const QByteArray& directory)
{
    const QByteArray kept = directory + "/kept";
    const QByteArray made = directory + "/made";
    const int existing = open(kept.constData(), O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
    const int socketBefore = socket(AF_UNIX, SOCK_STREAM, 0);
    const pid_t childBefore = fork();
    if (childBefore == 0) {
        _exit(0);
    }
    // Without these the refusals below would prove nothing.
    if (existing < 0 || socketBefore < 0 || childBefore < 0 || kill(getppid(), 0) != 0 ||
        waitpid(childBefore, nullptr, 0) != childBefore) {
        std::printf("the unsandboxed control failed\n");
        return 2;
    }
    close(existing);
    close(socketBefore);

    // A thread that was there before the filter must be covered too.
    std::mutex mutex;
    std::condition_variable changed;
    bool filtered = false;
    int earlierThread = 0;
    std::thread earlier([&] {
        std::unique_lock<std::mutex> lock(mutex);
        changed.wait(lock, [&] { return filtered; });
        earlierThread = open(kept.constData(), O_RDONLY) < 0 ? errno : 0;
    });

    std::string failure;
    const bool sandboxed = Isolation::sandboxDecodeWorker(&failure);
    {
        const std::lock_guard<std::mutex> lock(mutex);
        filtered = true;
    }
    changed.notify_one();
    earlier.join();
    if (!sandboxed) {
        std::printf("%s\n", failure.c_str());
        return 2;
    }

    int allowed = 0;
    const auto refused = [&allowed](const char* what, long result) {
        if (result != -1 || errno != EPERM) {
            std::printf("not refused: %s\n", what);
            ++allowed;
        }
    };
    if (earlierThread != EPERM) {
        std::printf("not refused: open a file from an earlier thread\n");
        ++allowed;
    }
    refused("open a file", open("/etc/passwd", O_RDONLY));
    refused("create a file", open(made.constData(), O_WRONLY | O_CREAT, 0600));
    refused("remove a file", unlink(kept.constData()));
    refused("make a directory", mkdir(made.constData(), 0700));
    refused("open an internet socket", socket(AF_INET, SOCK_STREAM, 0));
    refused("open a local socket", socket(AF_UNIX, SOCK_STREAM, 0));
    // Fails the test as well if it does run.
    char program[] = "/bin/false";
    char* arguments[] = {program, nullptr};
    refused("start a program", execv(program, arguments));
    const pid_t child = fork();
    if (child == 0) {
        _exit(0);
    }
    refused("start a process", child);
    refused("signal another process", kill(getppid(), 0));
    refused("trace", ptrace(PTRACE_TRACEME, 0, nullptr, nullptr));
    char byte = 0;
    const iovec here{&byte, 1};
    // Its own memory is otherwise always readable this way.
    refused("read process memory", process_vm_readv(getpid(), &here, 1, &here, 1, 0));
    refused("make a namespace", unshare(CLONE_NEWUSER));
    refused("set up an I/O ring", syscall(SYS_io_uring_setup, 1, nullptr));
    refused("become readable again", prctl(PR_SET_DUMPABLE, 1, 0, 0, 0));

    // What decoding does need.
    const int memory = memfd_create("licasa-probe", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (memory < 0 || write(memory, "x", 1) != 1 || fcntl(memory, F_ADD_SEALS, F_SEAL_WRITE) != 0) {
        std::printf("shared memory is not available\n");
        ++allowed;
    }
    // The kernel signals a descriptor's owner, so the owner and the signal must stay unchosen.
    const f_owner_ex parent{F_OWNER_PID, getppid()};
    refused("signal through a descriptor", fcntl(memory, F_SETOWN, getppid()));
    refused("signal through a descriptor, by kind", fcntl(memory, F_SETOWN_EX, &parent));
    refused("choose a descriptor's signal", fcntl(memory, F_SETSIG, SIGKILL));
    std::thread later([] {});
    later.join();
    return allowed == 0 ? 0 : 1;
}

// Makes every later seccomp() call fail, here and in the workers started from here.
bool refuseNewFilters()
{
    std::array filter{
        sock_filter BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, nr)),
        sock_filter BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_seccomp, 0, 1),
        sock_filter BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
        sock_filter BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    sock_fprog program{static_cast<unsigned short>(filter.size()), filter.data()};
    return prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == 0 &&
           prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) == 0;
}

// Reads one picture and prints why there is none. Returns 0 only if nothing was decoded.
int reportRefusal(const QString& path)
{
    QImageReader reader(path);
    Contract::configure(reader, budget);
    const bool decoded = !reader.read().isNull();
    std::printf("%s\n", qPrintable(errorOf(reader)));
    return decoded ? 1 : 0;
}

// Develops a picture as the viewer does, with its preview already on screen or never.
int developBesidePreview(const QString& path, bool shown)
{
    QImageReader reader(path);
    const std::atomic_bool presented{shown};
    Contract::configure(reader, budget, nullptr, true, false, true);
    reader.device()->setProperty(Contract::previewPresentedProperty,
                                 QVariant::fromValue(reinterpret_cast<quintptr>(&presented)));
    return reader.read().isNull() ? 1 : 0;
}

struct Finished {
    int exitCode = -1;
    QString output;
    QString errors;
};

Finished runSelf(const QStringList& arguments, const QStringList& variables = {})
{
    QProcess process;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    for (const QString& variable : variables) {
        environment.insert(variable.section(u'=', 0, 0), variable.section(u'=', 1));
    }
    process.setProcessEnvironment(environment);
    process.start(QCoreApplication::applicationFilePath(), arguments);
    Finished finished;
    if (process.waitForFinished(60'000) && process.exitStatus() == QProcess::NormalExit) {
        finished.exitCode = process.exitCode();
    }
    finished.output = QString::fromLocal8Bit(process.readAllStandardOutput()).trimmed();
    finished.errors = QString::fromLocal8Bit(process.readAllStandardError());
    return finished;
}

QByteArray statusField(pid_t process, const char* name)
{
    QFile file(QStringLiteral("/proc/%1/status").arg(process));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QByteArray start = QByteArray(name) + ':';
    for (const QByteArray& line : file.readAll().split('\n')) {
        if (line.startsWith(start)) {
            return line.mid(start.size()).trimmed();
        }
    }
    return {};
}

// This test's live decoder workers.
QList<pid_t> decoderWorkers()
{
    QList<pid_t> workers;
    const QByteArray self = QByteArray::number(getpid());
    for (const QString& entry : QDir(QStringLiteral("/proc")).entryList(QDir::Dirs)) {
        const pid_t process = entry.toInt();
        if (process <= 0 || statusField(process, "PPid") != self) {
            continue;
        }
        QFile command(QStringLiteral("/proc/%1/cmdline").arg(process));
        if (command.open(QIODevice::ReadOnly) &&
            command.readAll().split('\0').constFirst().endsWith("/licasa-decode-worker")) {
            workers.append(process);
        }
    }
    return workers;
}

// A killed worker shows 'Z' in /proc while its other threads are still exiting, and cannot be
// reaped until they are gone. This asks the kernel what Licasa asks, without reaping it.
bool reapable(pid_t process)
{
    siginfo_t info{};
    return waitid(P_PID, static_cast<id_t>(process), &info, WEXITED | WNOHANG | WNOWAIT) == 0 &&
           info.si_pid == process;
}

Isolation::Reply pictureReply()
{
    Isolation::Reply reply;
    reply.header.message = Isolation::Message::Reply;
    reply.imageWidth = 40;
    reply.imageHeight = 30;
    reply.bytesPerLine = 160;
    reply.imageFormat = QImage::Format_ARGB32;
    reply.profileBytes = 100;
    return reply;
}
} // namespace

class DecodeIsolationTest final : public QObject {
    Q_OBJECT
  private slots:
    void theSandboxRefusesWhatADecoderNeverNeeds()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const Finished probe = runSelf({QStringLiteral("--sandbox-probe"), directory.path()});
        QVERIFY2(probe.exitCode == 0, qPrintable(probe.output + probe.errors));
        QVERIFY(QFile::exists(directory.filePath(QStringLiteral("kept"))));
        QVERIFY(!QFile::exists(directory.filePath(QStringLiteral("made"))));
    }

    void workersRunUnderTheFilterAndHoldNothingExtra()
    {
        // An inheritable descriptor, as a library elsewhere in Licasa might leave one.
        int ends[2];
        QCOMPARE(pipe(ends), 0);
        QCOMPARE(fcntl(ends[0], F_SETFL, O_NONBLOCK), 0);
        // Two pictures, so that every worker now alive was started after the pipe was made.
        QImageReader first(fixture("small.dng"));
        QVERIFY(first.canRead());
        QImageReader second(fixture("small.dng"));
        QVERIFY(second.canRead());
        // Each picture's own worker, and the spare for the next.
        QTRY_COMPARE_WITH_TIMEOUT(decoderWorkers().size(), 3, 30'000);
        // One filter more than this process has: a container applies its own to both.
        const int filters = statusField(getpid(), "Seccomp_filters").toInt() + 1;
        for (const pid_t worker : decoderWorkers()) {
            QTRY_COMPARE_WITH_TIMEOUT(statusField(worker, "Seccomp_filters").toInt(), filters,
                                      30'000);
            QCOMPARE(statusField(worker, "NoNewPrivs"), QByteArray("1"));
        }
        // With this end closed, the pipe ends unless a worker holds a copy.
        close(ends[1]);
        char byte = 0;
        QCOMPARE(read(ends[0], &byte, 1), ssize_t(0));
        close(ends[0]);
        QVERIFY(!first.read().isNull());
        QVERIFY(!second.read().isNull());
    }

    void inputWithoutAFileDecodesTheSame()
    {
        QFile file(fixture("small.dng"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QByteArray bytes = file.readAll();
        QImageReader fromFile(fixture("small.dng"));
        Contract::configure(fromFile, budget, nullptr, true);
        const QImage expected = fromFile.read();
        QVERIFY2(!expected.isNull(), qPrintable(errorOf(fromFile)));

        QBuffer buffer(&bytes);
        QVERIFY(buffer.open(QIODevice::ReadOnly));
        QImageReader fromMemory(&buffer, "dng");
        Contract::configure(fromMemory, budget, nullptr, true);
        const QImage actual = fromMemory.read();
        QVERIFY2(!actual.isNull(), qPrintable(errorOf(fromMemory)));
        QCOMPARE(actual, expected);
    }

    void aKilledWorkerCostsOnePicture()
    {
        QImageReader reader(fixture("small.dng"));
        QVERIFY(reader.canRead());
        QTRY_VERIFY_WITH_TIMEOUT(decoderWorkers().size() >= 2, 30'000);
        const auto workers = decoderWorkers();
        for (const pid_t worker : workers) {
            QCOMPARE(kill(worker, SIGKILL), 0);
        }
        for (const pid_t worker : workers) {
            QTRY_VERIFY_WITH_TIMEOUT(reapable(worker), 30'000);
        }
        QVERIFY(reader.read().isNull());
        QCOMPARE(errorOf(reader), QStringLiteral("The RAW decoder stopped unexpectedly."));
        // The dead spare is replaced, not used.
        QImageReader next(fixture("small.dng"));
        QVERIFY2(!next.read().isNull(), qPrintable(errorOf(next)));
    }

    // This DNG starts with a plain TIFF preview, which Qt's TIFF reader could show in place of
    // the photo if the RAW reader merely gave the file up.
    void aWorkerThatCannotBeSandboxedReadsNothing()
    {
        const Finished refused =
            runSelf({QStringLiteral("--refused-sandbox"), fixture("small.dng")});
        QCOMPARE(refused.exitCode, 0);
        QCOMPARE(refused.output, QStringLiteral("The RAW decoder could not be started."));
    }

    void withoutAWorkerNothingIsDecodedInTheApplication()
    {
        // The RAW plugin alone, with no worker beside it.
        QTemporaryDir plugins;
        QVERIFY(plugins.isValid());
        const QString name = QStringLiteral("imageformats/liblicasa_raw_plugin.so");
        QVERIFY(QDir(plugins.path()).mkdir(QStringLiteral("imageformats")));
        QVERIFY(QFile::link(QDir(QCoreApplication::applicationDirPath())
                                .filePath(QStringLiteral("plugins/") + name),
                            plugins.filePath(name)));
        const Finished missing =
            runSelf({QStringLiteral("--no-worker"), plugins.path(), fixture("small.dng")});
        QCOMPARE(missing.exitCode, 0);
        QCOMPARE(missing.output,
                 QStringLiteral("The image decoder is missing from this Licasa installation."));
    }

    void aShownPreviewReachesTheWorker()
    {
        // The worker holds back its last copy until the preview is on screen, for 200 ms at most.
        const auto waited = [](const char* shown) {
            const Finished developed = runSelf(
                {QStringLiteral("--preview"), fixture("small.dng"), QString::fromLatin1(shown)},
                {QStringLiteral("LICASA_TRACE_RAW_DEVELOP=1"),
                 QStringLiteral("QT_FORCE_STDERR_LOGGING=1")});
            const auto found = QRegularExpression(QStringLiteral("RAW copy preview wait=(\\d+) ms"))
                                   .match(developed.errors);
            return developed.exitCode == 0 && found.hasMatch() ? found.captured(1).toInt() : -1;
        };
        const int shown = waited("shown");
        QVERIFY2(shown >= 0 && shown < 100, qPrintable(QString::number(shown)));
        const int never = waited("never");
        QVERIFY2(never >= 200, qPrintable(QString::number(never)));
    }

    void repliesThatDoNotFitAreRefused()
    {
        constexpr quint64 pixels = 30 * 160;
        const Isolation::Reply good = pictureReply();
        QVERIFY(Isolation::validImageLayout(good, pixels + 100, budget));
        QVERIFY(!Isolation::validImageLayout(good, pixels + 99, budget));
        QVERIFY(!Isolation::validImageLayout(good, pixels + 100, 40 * 30 - 1));

        const auto refused = [&](auto change) {
            Isolation::Reply reply = pictureReply();
            change(reply);
            return !Isolation::validImageLayout(reply, quint64(1) << 40, budget);
        };
        QVERIFY(refused([](Isolation::Reply& r) { r.imageFormat = QImage::Format_Invalid; }));
        QVERIFY(refused([](Isolation::Reply& r) { r.imageFormat = QImage::NImageFormats; }));
        QVERIFY(refused([](Isolation::Reply& r) { r.imageFormat = -1; }));
        QVERIFY(refused([](Isolation::Reply& r) { r.imageFormat = QImage::Format_Indexed8; }));
        QVERIFY(refused([](Isolation::Reply& r) { r.imageWidth = 0; }));
        QVERIFY(refused([](Isolation::Reply& r) { r.imageHeight = -30; }));
        QVERIFY(refused([](Isolation::Reply& r) { r.bytesPerLine = 156; }));
        QVERIFY(refused([](Isolation::Reply& r) { r.bytesPerLine = 162; }));
        QVERIFY(refused([](Isolation::Reply& r) { r.bytesPerLine = -160; }));
        QVERIFY(refused(
            [](Isolation::Reply& r) { r.profileBytes = Isolation::maximumProfileBytes + 1; }));
    }

    void onlySealedMemoryIsMapped()
    {
        // A file cannot answer the question about seals, which must not pass as all of them set.
        QFile file(fixture("small.dng"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(Isolation::sealedBytes(file.handle()), quint64(0));
        QCOMPARE(Isolation::sealedBytes(-1), quint64(0));

        const int memory = memfd_create("licasa-test", MFD_CLOEXEC | MFD_ALLOW_SEALING);
        QVERIFY(memory >= 0);
        QCOMPARE(write(memory, "pixels", 6), ssize_t(6));
        QCOMPARE(Isolation::sealedBytes(memory), quint64(0));
        QCOMPARE(fcntl(memory, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE), 0);
        QCOMPARE(Isolation::sealedBytes(memory), quint64(6));
        close(memory);
    }

    void messagesThatDoNotAddUpAreRefused()
    {
        Isolation::Reply reply = pictureReply();
        reply.errorSourceBytes = 2;
        reply.errorArgumentBytes = 3;
        reply.descriptionBytes = 4;
        QByteArray message(reinterpret_cast<const char*>(&reply), sizeof(reply));
        message += "abcdefghi";
        const auto parses = [](const QByteArray& bytes) {
            Isolation::Reply read;
            Isolation::ReplyText text;
            return Isolation::parseReply(bytes.constData(), size_t(bytes.size()), &read, &text);
        };
        Isolation::Reply read;
        Isolation::ReplyText text;
        QVERIFY(Isolation::parseReply(message.constData(), size_t(message.size()), &read, &text));
        QCOMPARE(text.errorSource, QByteArray("ab"));
        QCOMPARE(text.errorArgument, QStringLiteral("cde"));
        QCOMPARE(text.description, QStringLiteral("fghi"));
        QVERIFY(!parses(message.chopped(1)));
        QVERIFY(!parses(message + 'x'));
        QVERIFY(!parses(message.left(sizeof(reply) - 1)));
        // The string lengths must not wrap around to the message's size.
        reply.errorSourceBytes = 0xffffffffU;
        reply.errorArgumentBytes = 6;
        std::memcpy(message.data(), &reply, sizeof(reply));
        QVERIFY(!parses(message));
        reply = pictureReply();
        reply.header.version = Isolation::protocolVersion + 1;
        QVERIFY(!parses(QByteArray(reinterpret_cast<const char*>(&reply), sizeof(reply))));
        reply = pictureReply();
        reply.header.message = Isolation::Message::Read;
        QVERIFY(!parses(QByteArray(reinterpret_cast<const char*>(&reply), sizeof(reply))));
    }
};

int main(int argc, char** argv)
{
    const QByteArray mode = argc > 1 ? QByteArray(argv[1]) : QByteArray();
    if (mode == "--sandbox-probe" && argc == 3) {
        const int result = probeSandbox(argv[2]);
        std::fflush(stdout);
        _exit(result); // A leak checker cannot run under the filter.
    }
    Licasa::ImageResourcePolicy::initializeDecoderEnvironment();
    if (mode == "--refused-sandbox" && !refuseNewFilters()) {
        return 2;
    }
    QCoreApplication app(argc, argv);
    const QStringList arguments = app.arguments();
    if (mode == "--no-worker" && argc == 4) {
        // Qt's own readers stay available, the TIFF one among them.
        QCoreApplication::setLibraryPaths(
            {arguments.at(2), QLibraryInfo::path(QLibraryInfo::PluginsPath)});
        return reportRefusal(arguments.at(3));
    }
    Licasa::initializeImagePlugins();
    if (mode == "--refused-sandbox" && argc == 3) {
        return reportRefusal(arguments.at(2));
    }
    if (mode == "--preview" && argc == 4) {
        return developBesidePreview(arguments.at(2), arguments.at(3) == QStringLiteral("shown"));
    }
    DecodeIsolationTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "tst_decode_isolation.moc"
