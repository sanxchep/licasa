#include "worker_sandbox.h"

#include <cerrno>
#include <cstddef>
#include <cstring>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sched.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/sysinfo.h>
#include <unistd.h>
#include <vector>

#ifndef PR_SET_VMA
#define PR_SET_VMA 0x53564d41
#endif

// GCC defines these macros; Clang answers __has_feature.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define LICASA_SANITIZER_SHADOW 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define LICASA_SANITIZER_SHADOW 1
#endif
#endif

namespace Licasa::Isolation {
namespace {
#if defined(__x86_64__)
constexpr unsigned auditArchitecture = AUDIT_ARCH_X86_64;
#elif defined(__aarch64__)
constexpr unsigned auditArchitecture = AUDIT_ARCH_AARCH64;
#elif defined(__riscv) && __riscv_xlen == 64
constexpr unsigned auditArchitecture = AUDIT_ARCH_RISCV64;
#else
constexpr unsigned auditArchitecture = 0;
#endif

using Filter = std::vector<sock_filter>;
constexpr unsigned refuse = SECCOMP_RET_ERRNO | EPERM;

void statement(Filter& filter, unsigned code, unsigned value)
{
    filter.push_back({static_cast<unsigned short>(code), 0, 0, value});
}

void jump(Filter& filter, unsigned test, unsigned value, unsigned char yes, unsigned char no)
{
    filter.push_back({static_cast<unsigned short>(BPF_JMP | test | BPF_K), yes, no, value});
}

void allow(Filter& filter, long call)
{
    jump(filter, BPF_JEQ, static_cast<unsigned>(call), 0, 1);
    statement(filter, BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
}

// `call` only when the low half of its first argument passes the test.
void allowWhen(Filter& filter, long call, unsigned test, unsigned value)
{
    jump(filter, BPF_JEQ, static_cast<unsigned>(call), 0, 4);
    statement(filter, BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, args[0]));
    jump(filter, test, value, 0, 1);
    statement(filter, BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    statement(filter, BPF_RET | BPF_K, refuse);
}

// fcntl, but not the commands that choose whom the kernel signals about a descriptor: with them a
// decoder could signal, or kill, any other process of the same user.
void allowDescriptorControl(Filter& filter)
{
    jump(filter, BPF_JEQ, SYS_fcntl, 0, 6);
    statement(filter, BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, args[1]));
    jump(filter, BPF_JEQ, F_SETOWN, 3, 0);
    jump(filter, BPF_JEQ, F_SETOWN_EX, 2, 0);
    jump(filter, BPF_JEQ, F_SETSIG, 1, 0);
    statement(filter, BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    statement(filter, BPF_RET | BPF_K, refuse);
}

Filter decoderFilter()
{
    Filter filter;
    statement(filter, BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, arch));
    jump(filter, BPF_JEQ, auditArchitecture, 1, 0);
    statement(filter, BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS);
    statement(filter, BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, nr));
#if defined(__x86_64__)
    // The x32 ABI reports this architecture with numbers of its own.
    jump(filter, BPF_JGE, 0x40000000, 0, 1);
    statement(filter, BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS);
#endif
    for (const long call : {
// Only some processors have these.
#ifdef SYS_poll
             SYS_poll,
#endif
#ifdef SYS_dup2
             SYS_dup2,
#endif
#ifdef SYS_time
             SYS_time,
#endif
#ifdef SYS_arch_prctl
             SYS_arch_prctl,
#endif
             // The descriptors it was given: the picture, the connection and shared memory.
             SYS_read, SYS_write, SYS_pread64, SYS_pwrite64, SYS_readv, SYS_writev, SYS_lseek,
             SYS_close, SYS_fstat, SYS_newfstatat, SYS_statx, SYS_dup, SYS_dup3, SYS_ftruncate,
             SYS_memfd_create, SYS_fadvise64, SYS_sendmsg, SYS_recvmsg, SYS_sendto, SYS_recvfrom,
             SYS_ppoll, SYS_pipe2, SYS_eventfd2,
             // Memory.
             SYS_mmap, SYS_mprotect, SYS_munmap, SYS_mremap, SYS_madvise, SYS_brk,
             // Its own threads.
             SYS_futex, SYS_set_robust_list, SYS_rseq, SYS_sched_yield, SYS_sched_getaffinity,
             SYS_sched_getparam, SYS_sched_getscheduler, SYS_getcpu, SYS_membarrier,
             SYS_set_tid_address, SYS_gettid, SYS_exit, SYS_exit_group, SYS_restart_syscall,
             SYS_rt_sigaction, SYS_rt_sigprocmask, SYS_rt_sigreturn, SYS_sigaltstack,
             // Facts about itself, and the time.
             SYS_getpid, SYS_getppid, SYS_getuid, SYS_geteuid, SYS_getgid, SYS_getegid, SYS_uname,
             SYS_sysinfo, SYS_getrusage, SYS_getrandom, SYS_clock_gettime, SYS_clock_getres,
             SYS_clock_nanosleep, SYS_nanosleep, SYS_gettimeofday}) {
        allow(filter, call);
    }
    // New threads, never new processes or namespaces. glibc falls back from clone3 to clone.
    allowWhen(filter, SYS_clone, BPF_JSET, CLONE_THREAD);
#ifdef SYS_clone3
    jump(filter, BPF_JEQ, SYS_clone3, 0, 1);
    statement(filter, BPF_RET | BPF_K, SECCOMP_RET_ERRNO | ENOSYS);
#endif
    // Signals to itself only (abort raises one), and its own limits only.
    allowWhen(filter, SYS_tgkill, BPF_JEQ, static_cast<unsigned>(getpid()));
    allowWhen(filter, SYS_prlimit64, BPF_JEQ, 0);
    allowDescriptorControl(filter);
    // Thread and memory names.
    jump(filter, BPF_JEQ, SYS_prctl, 0, 6);
    statement(filter, BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, args[0]));
    jump(filter, BPF_JEQ, PR_SET_NAME, 3, 0);
    jump(filter, BPF_JEQ, PR_GET_NAME, 2, 0);
    jump(filter, BPF_JEQ, PR_SET_VMA, 1, 0);
    statement(filter, BPF_RET | BPF_K, refuse);
    statement(filter, BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    statement(filter, BPF_RET | BPF_K, refuse);
    return filter;
}

void lower(decltype(RLIMIT_CORE) resource, rlim_t value)
{
    rlimit limit{};
    if (getrlimit(resource, &limit) != 0) {
        return;
    }
    if (limit.rlim_max != RLIM_INFINITY && value > limit.rlim_max) {
        value = limit.rlim_max;
    }
    limit.rlim_cur = limit.rlim_max = value;
    setrlimit(resource, &limit);
}

void limitResources()
{
    lower(RLIMIT_CORE, 0);
    lower(RLIMIT_NOFILE, 64);
#ifndef LICASA_SANITIZER_SHADOW
    // No decoder needs more than the machine holds. Sanitizers reserve far more than that.
    struct sysinfo machine {};
    if (sysinfo(&machine) == 0) {
        lower(RLIMIT_DATA, rlim_t(machine.totalram) * machine.mem_unit);
    }
#endif
    // Under memory pressure the decoder goes before the viewer and the desktop.
    const int preference = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);
    if (preference >= 0) {
        [[maybe_unused]] const ssize_t written = write(preference, "500", 3);
        close(preference);
    }
}
} // namespace

bool sandboxDecodeWorker(std::string* failure)
{
    const auto fail = [failure](const char* what) {
        if (failure) {
            *failure = std::string(what) + ": " + std::strerror(errno);
        }
        return false;
    };
    if (auditArchitecture == 0) {
        errno = ENOSYS;
        return fail("no system call filter for this processor");
    }
    limitResources();
    // Nothing may read this process, and it can never gain privileges.
    if (prctl(PR_SET_DUMPABLE, 0, 0, 0, 0) != 0 || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) {
        return fail("cannot drop privileges");
    }
    Filter filter = decoderFilter();
    sock_fprog program{static_cast<unsigned short>(filter.size()), filter.data()};
    if (syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, SECCOMP_FILTER_FLAG_TSYNC, &program) != 0) {
        return fail("cannot filter system calls");
    }
    // Check that the filter is in force before anything is parsed.
    const int probe = open("/dev/null", O_RDONLY | O_CLOEXEC);
    if (probe >= 0) {
        close(probe);
        errno = EPERM;
        return fail("files can still be opened");
    }
    return true;
}
} // namespace Licasa::Isolation
