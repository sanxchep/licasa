#pragma once

#include "decode_protocol.h"

#include <QByteArray>
#include <QIODevice>

#include <atomic>
#include <memory>
#include <sys/types.h>

namespace Licasa::Isolation {

// The application's end of one decoder worker. Destroying it stops the process.
class WorkerProcess {
  public:
    enum class Outcome { Answered, Cancelled, Stopped, TimedOut, Unavailable };

    // What to watch while the worker is busy.
    struct Wait {
        // Its cancellation flag stops the wait.
        QIODevice* device = nullptr;
        // Once set, the worker is told that the embedded preview is on screen.
        const std::atomic_bool* presented = nullptr;
        int timeoutMs = 0;
    };

    // The spare kept ready for the next picture, or a new worker. Null if none can be started;
    // `installed` is false if the installation has no worker.
    static std::unique_ptr<WorkerProcess> acquire(bool* installed);
    // Starts the next spare, so that the next picture does not wait for a program to load.
    static void keepSpare();

    WorkerProcess(const WorkerProcess&) = delete;
    WorkerProcess& operator=(const WorkerProcess&) = delete;
    ~WorkerProcess();

    bool send(const Request& request, int descriptor = -1) const;
    Outcome receive(QByteArray* message, int* descriptor, const Wait& wait) const;

  private:
    WorkerProcess(int channel, pid_t process) : channel_(channel), process_(process) {}
    static std::unique_ptr<WorkerProcess> start(const QString& program);
    bool exited();

    int channel_;
    pid_t process_;
    bool reaped_ = false;
};

} // namespace Licasa::Isolation
