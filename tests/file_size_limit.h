#pragma once

// Makes writes past a size fail for one scope, as they do on a full disk. Needs
// no privileges and affects only regular files written by this process.

#include <csignal>
#include <sys/resource.h>

class FileSizeLimit final {
  public:
    explicit FileSizeLimit(rlim_t bytes) : previousHandler_(std::signal(SIGXFSZ, SIG_IGN))
    {
        if (getrlimit(RLIMIT_FSIZE, &previous_) == 0) {
            const rlimit limit{bytes, previous_.rlim_max};
            active_ = setrlimit(RLIMIT_FSIZE, &limit) == 0;
        }
    }
    FileSizeLimit(const FileSizeLimit&) = delete;
    FileSizeLimit& operator=(const FileSizeLimit&) = delete;
    ~FileSizeLimit()
    {
        if (active_) {
            setrlimit(RLIMIT_FSIZE, &previous_);
        }
        std::signal(SIGXFSZ, previousHandler_);
    }
    bool active() const { return active_; }

  private:
    rlimit previous_{};
    void (*previousHandler_)(int);
    bool active_ = false;
};
