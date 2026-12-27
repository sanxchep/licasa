#include "worker_process.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <spawn.h>
#include <string_view>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

extern char** environ;

namespace Licasa::Isolation {
namespace {
// Never destroyed: a spare still waiting when Licasa exits sees its connection close.
struct Workers {
    std::mutex mutex;
    std::unique_ptr<WorkerProcess> spare;
    // Stopped, but the kernel was still releasing their memory.
    std::vector<pid_t> stopped;
};

Workers& workers()
{
    static auto* instance = new Workers;
    return *instance;
}

void reapStopped(pid_t process)
{
    Workers& all = workers();
    const std::lock_guard<std::mutex> lock(all.mutex);
    if (process > 0) {
        all.stopped.push_back(process);
    }
    all.stopped.erase(
        std::remove_if(all.stopped.begin(), all.stopped.end(),
                       [](pid_t stopped) { return waitpid(stopped, nullptr, WNOHANG) != 0; }),
        all.stopped.end());
}

QString workerProgram()
{
    for (const QString& root : QCoreApplication::libraryPaths()) {
        const QFileInfo program(
            QDir(root).filePath(QStringLiteral("licasa-codecs/licasa-decode-worker")));
        if (program.isFile() && program.isExecutable()) {
            return program.absoluteFilePath();
        }
    }
    return {};
}

// The worker gets what the loader and the decoder need, not the rest of the user's environment.
std::vector<char*> workerEnvironment()
{
    static constexpr std::string_view kept[] = {"LD_LIBRARY_PATH=",
                                                "OMP_",
                                                "GOMP_",
                                                "LANG=",
                                                "LC_",
                                                "ASAN_OPTIONS=",
                                                "UBSAN_OPTIONS=",
                                                "QT_IMAGEIO_MAXALLOC=",
                                                "LICASA_TRACE_RAW_DEVELOP=",
                                                "LICASA_DISABLE_RAW",
                                                "LICASA_RAW_",
                                                "QT_FORCE_STDERR_LOGGING=",
                                                "QT_LOGGING_RULES=",
                                                "QT_MESSAGE_PATTERN="};
    std::vector<char*> environment;
    for (char** entry = environ; entry && *entry; ++entry) {
        const std::string_view value(*entry);
        for (const std::string_view prefix : kept) {
            if (value.substr(0, prefix.size()) == prefix) {
                environment.push_back(*entry);
                break;
            }
        }
    }
    environment.push_back(nullptr);
    return environment;
}
} // namespace

std::unique_ptr<WorkerProcess> WorkerProcess::start(const QString& program)
{
    int ends[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, ends) != 0) {
        return nullptr;
    }
    std::vector<QByteArray> arguments{QFile::encodeName(program)};
    for (const QString& path : QCoreApplication::libraryPaths()) {
        arguments.push_back(QFile::encodeName(path));
    }
    std::vector<char*> argv;
    for (QByteArray& argument : arguments) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, ends[1], workerChannel);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    // Only the decoder's traces are wanted from it; a terminal would be one more thing to reach.
    if (!qEnvironmentVariableIsSet("LICASA_TRACE_RAW_DEVELOP")) {
        posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    }
#if __GLIBC_PREREQ(2, 34)
    posix_spawn_file_actions_addclosefrom_np(&actions, workerChannel + 1);
#endif
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    sigset_t none;
    sigset_t all;
    sigemptyset(&none);
    sigfillset(&all);
    posix_spawnattr_setsigmask(&attributes, &none);
    posix_spawnattr_setsigdefault(&attributes, &all);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);

    std::vector<char*> environment = workerEnvironment();
    pid_t process = -1;
    const int error =
        posix_spawn(&process, argv.front(), &actions, &attributes, argv.data(), environment.data());
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&actions);
    close(ends[1]);
    if (error != 0) {
        close(ends[0]);
        return nullptr;
    }
    return std::unique_ptr<WorkerProcess>(new WorkerProcess(ends[0], process));
}

std::unique_ptr<WorkerProcess> WorkerProcess::acquire(bool* installed)
{
    const QString program = workerProgram();
    *installed = !program.isEmpty();
    if (program.isEmpty()) {
        return nullptr;
    }
    std::unique_ptr<WorkerProcess> worker;
    {
        Workers& all = workers();
        const std::lock_guard<std::mutex> lock(all.mutex);
        worker = std::move(all.spare);
    }
    // A spare can have been killed while it waited.
    if (worker && worker->exited()) {
        worker.reset();
    }
    return worker ? std::move(worker) : start(program);
}

void WorkerProcess::keepSpare()
{
    Workers& all = workers();
    {
        const std::lock_guard<std::mutex> lock(all.mutex);
        if (all.spare) {
            return;
        }
    }
    const QString program = workerProgram();
    if (program.isEmpty()) {
        return;
    }
    // Declared first: a worker that lost the race is stopped after the lock is released.
    std::unique_ptr<WorkerProcess> next = start(program);
    const std::lock_guard<std::mutex> lock(all.mutex);
    if (!all.spare) {
        all.spare = std::move(next);
    }
}

WorkerProcess::~WorkerProcess()
{
    close(channel_);
    if (!reaped_) {
        kill(process_, SIGKILL);
        // Releasing a large decoder takes the kernel a while; do not wait for it here.
        reapStopped(process_);
    }
}

bool WorkerProcess::exited()
{
    if (!reaped_ && waitpid(process_, nullptr, WNOHANG) == process_) {
        reaped_ = true;
    }
    return reaped_;
}

bool WorkerProcess::send(const Request& request, int descriptor) const
{
    return sendMessage(channel_, &request, sizeof(request), descriptor);
}

WorkerProcess::Outcome WorkerProcess::receive(QByteArray* message, int* descriptor,
                                              const Wait& wait) const
{
    QElapsedTimer elapsed;
    elapsed.start();
    bool told = false;
    for (;;) {
        if (ImageDecodeContract::cancelled(wait.device)) {
            return Outcome::Cancelled;
        }
        if (wait.presented && !told && wait.presented->load(std::memory_order_acquire)) {
            Request presented;
            presented.header.message = Message::Presented;
            told = true;
            if (!send(presented)) {
                return Outcome::Stopped;
            }
        }
        const qint64 remaining = wait.timeoutMs - elapsed.elapsed();
        if (remaining <= 0) {
            return Outcome::TimedOut;
        }
        pollfd entry{channel_, POLLIN, 0};
        const qint64 interval = wait.presented && !told ? 1 : 10;
        const int ready = poll(&entry, 1, int(std::min(remaining, interval)));
        if (ready == 0 || (ready < 0 && errno == EINTR)) {
            continue;
        }
        if (ready < 0) {
            return Outcome::Stopped;
        }
        message->resize(qsizetype(maximumMessageBytes));
        const ssize_t size =
            receiveMessage(channel_, message->data(), maximumMessageBytes, descriptor);
        Header header;
        if (size >= ssize_t(sizeof(header))) {
            message->resize(size);
            std::memcpy(&header, message->constData(), sizeof(header));
            if (validHeader(header)) {
                if (header.message == Message::Ready && *descriptor < 0) {
                    continue;
                }
                if (header.message == Message::Unavailable) {
                    return Outcome::Unavailable;
                }
                if (header.message == Message::Reply) {
                    return Outcome::Answered;
                }
            }
        }
        return Outcome::Stopped;
    }
}

} // namespace Licasa::Isolation
