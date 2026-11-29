#include <cleartty/pty_posix.h>
#include "../../common/allocation_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <libproc.h>
#endif

struct gty_posix_pty {
    stl_allocator allocator;
    int master;
    /* Immutable after publication, retained through close until final destroy. */
    int wake[2];
    pid_t child;
    uint16_t cols, rows;
    bool reaped;
    uint32_t exit_code;
};

static void release_fd(int fd) {
    if (fd >= 0 && close(fd) != 0) {
        const int error = errno;
        fprintf(stderr, "ClearTTY POSIX PTY: close(fd=%d) failed, errno=%d\n", fd, error);
        abort();
    }
}

static bool private_fd(int *fd) {
    if (*fd < 0) return false;
    if (*fd < 3) {
        int moved = fcntl(*fd, F_DUPFD_CLOEXEC, 3);
        if (moved < 0) return false;
        release_fd(*fd);
        *fd = moved;
    }
    return fcntl(*fd, F_SETFD, FD_CLOEXEC) == 0;
}

static bool private_pipe(int fd[2], bool nonblocking) {
#if defined(__linux__)
    if (pipe2(fd, O_CLOEXEC | (nonblocking ? O_NONBLOCK : 0)) != 0)
        return false;
#elif defined(__APPLE__)
    if (pipe(fd) != 0) return false;
#else
#error "Select an explicitly supported POSIX PTY platform"
#endif
    if (!private_fd(&fd[0]) || !private_fd(&fd[1])) return false;
#if defined(__APPLE__)
    if (nonblocking &&
        (fcntl(fd[0], F_SETFL, O_NONBLOCK) != 0 ||
         fcntl(fd[1], F_SETFL, O_NONBLOCK) != 0))
        return false;
#endif
    return true;
}

static bool set_size(int fd, uint16_t cols, uint16_t rows) {
    struct winsize size = {0};
    size.ws_col = cols;
    size.ws_row = rows;
    return ioctl(fd, TIOCSWINSZ, &size) == 0;
}

static _Noreturn void child_failure(int fd) {
    const uint8_t failed = 1u;
    ssize_t n;
    do { n = write(fd, &failed, 1u); } while (n < 0 && errno == EINTR);
    _exit(127);
}

static _Noreturn void launch_child(const gty_posix_pty_options *options, int master, int slave,
    int report_read, int report_write, const int wake[2]) {
    /* Native child path: no allocator, stdio, locale, logging or host locks. */
    if (close(report_read) != 0 || close(master) != 0 ||
        close(wake[0]) != 0 || close(wake[1]) != 0 ||
        setsid() < 0 || ioctl(slave, TIOCSCTTY, 0) != 0)
        child_failure(report_write);

    const int signals[] = {SIGHUP, SIGINT, SIGQUIT, SIGTERM, SIGPIPE, SIGCHLD,
        SIGTSTP, SIGTTIN, SIGTTOU, SIGWINCH};
    struct sigaction action = {0};
    action.sa_handler = SIG_DFL;
    if (sigemptyset(&action.sa_mask) != 0) child_failure(report_write);
    for (size_t i = 0u; i < sizeof(signals) / sizeof(signals[0]); ++i)
        if (sigaction(signals[i], &action, NULL) != 0) child_failure(report_write);
    sigset_t empty;
    if (sigemptyset(&empty) != 0 || sigprocmask(SIG_SETMASK, &empty, NULL) != 0)
        child_failure(report_write);

    for (int fd = 0; fd < 3; ++fd)
        if (dup2(slave, fd) < 0) child_failure(report_write);
    if (close(slave) != 0 ||
        (options->directory != NULL && chdir(options->directory) != 0))
        child_failure(report_write);
    execve(options->executable, options->argv, options->envp);
    child_failure(report_write);
}

static pid_t reap(pid_t child, int *status, int flags) {
    pid_t result;
    do { result = waitpid(child, status, flags); } while (result < 0 && errno == EINTR);
    return result;
}

gty_status gty_posix_pty_launch(stl_allocator allocator,
    const gty_posix_pty_options *options, gty_posix_pty **out_pty) {
    if (!gty_allocator_valid(allocator) || options == NULL || out_pty == NULL ||
        options->cols == 0u || options->rows == 0u ||
        options->executable == NULL || options->executable[0] != '/' ||
        options->argv == NULL || options->argv[0] == NULL ||
        options->argv[0][0] == '\0' || options->envp == NULL ||
        (options->directory != NULL && options->directory[0] != '/'))
        return GTY_INVALID_ARGUMENT;
    *out_pty = NULL;
    void *storage = NULL;
    size_t bytes = 0u;
    gty_status status = gty_array_allocate(allocator, 1u, sizeof(gty_posix_pty),
                                          &storage, &bytes);
    if (status != GTY_OK) return status;
    gty_posix_pty *pty = storage;
    pty->allocator = allocator;
    pty->master = -1;
    pty->wake[0] = pty->wake[1] = -1;
    pty->cols = options->cols;
    pty->rows = options->rows;

    int slave = -1, report[2] = {-1, -1};
    char name[PATH_MAX];
    status = GTY_DEPENDENCY_ERROR;
    pty->master = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (!private_fd(&pty->master) || grantpt(pty->master) != 0 ||
        unlockpt(pty->master) != 0 || ptsname_r(pty->master, name, sizeof(name)) != 0)
        goto fail;
    if (fcntl(pty->master, F_SETFL, O_NONBLOCK) != 0) goto fail;
    slave = open(name, O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (!private_fd(&slave) || !set_size(slave, options->cols, options->rows))
        goto fail;
    if (!private_pipe(report, false) || !private_pipe(pty->wake, true)) goto fail;

    pid_t child = fork();
    if (child < 0) goto fail;
    if (child == 0) launch_child(options, pty->master, slave, report[0], report[1], pty->wake);

    release_fd(slave);
    slave = -1;
    release_fd(report[1]);
    report[1] = -1;
    uint8_t result;
    ssize_t n;
    do { n = read(report[0], &result, 1u); } while (n < 0 && errno == EINTR);
    release_fd(report[0]);
    report[0] = -1;
    if (n != 0) {
        if (n < 0 && kill(child, SIGKILL) != 0 && errno != ESRCH) abort();
        int child_status;
        if (reap(child, &child_status, 0) != child) abort();
        goto fail;
    }
    pty->child = child;
    *out_pty = pty;
    return GTY_OK;

fail:
    release_fd(report[0]);
    release_fd(report[1]);
    release_fd(slave);
    release_fd(pty->master);
    release_fd(pty->wake[0]);
    release_fd(pty->wake[1]);
    allocator.deallocate(allocator.context, storage, bytes);
    return status;
}

static gty_status clock_ms(uint64_t *out) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return GTY_DEPENDENCY_ERROR;
    *out = (uint64_t)now.tv_sec * UINT64_C(1000) + (uint64_t)now.tv_nsec / UINT64_C(1000000);
    return GTY_OK;
}

gty_status gty_posix_pty_wake(gty_posix_pty *pty) {
    if (pty == NULL) return GTY_INVALID_ARGUMENT;
    /* The read end stays live until every producer has quiesced. */
    const uint8_t byte = 1u;
    ssize_t n;
    do { n = write(pty->wake[1], &byte, 1u); } while (n < 0 && errno == EINTR);
    if (n == 1 || (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)))
        return GTY_OK;
    return GTY_DEPENDENCY_ERROR;
}

static gty_status consume_wake(int fd) {
    /* Bounded drain: a constantly active producer cannot monopolize poll.
     * Excess pending bytes remain readable on the next dispatch. */
    uint8_t bytes[4096];
    ssize_t n;
    do { n = read(fd, bytes, sizeof(bytes)); } while (n < 0 && errno == EINTR);
    return n > 0 ? GTY_OK : GTY_DEPENDENCY_ERROR;
}

gty_status gty_posix_pty_poll(gty_posix_pty *pty, unsigned events,
    uint32_t timeout_ms, unsigned *out_ready) {
    const unsigned mask = GTY_POSIX_PTY_READ | GTY_POSIX_PTY_WRITE | GTY_POSIX_PTY_WAKE;
    if (pty == NULL || out_ready == NULL || events == 0u || (events & ~mask) != 0u)
        return GTY_INVALID_ARGUMENT;
    if (pty->master < 0) return GTY_CLOSED;
    struct pollfd fds[2] = {
        {.fd = (events & (GTY_POSIX_PTY_READ | GTY_POSIX_PTY_WRITE)) != 0u
            ? pty->master : -1},
        {.fd = (events & GTY_POSIX_PTY_WAKE) != 0u ? pty->wake[0] : -1,
         .events = POLLIN}
    };
    if ((events & GTY_POSIX_PTY_READ) != 0u) fds[0].events |= POLLIN;
    if ((events & GTY_POSIX_PTY_WRITE) != 0u) fds[0].events |= POLLOUT;
    const bool infinite = timeout_ms == UINT32_MAX;
    uint64_t start = 0u;
    if (!infinite) {
        gty_status status = clock_ms(&start);
        if (status != GTY_OK) return status;
    }
    uint64_t remaining = timeout_ms;
    for (;;) {
        const int delay = infinite ? -1 : remaining > (uint64_t)INT_MAX ? INT_MAX : (int)remaining;
        int result = poll(fds, 2u, delay);
        if (result > 0) {
            if ((fds[0].revents & POLLNVAL) != 0 ||
                (fds[1].revents & (POLLNVAL | POLLHUP | POLLERR)) != 0)
                return GTY_DEPENDENCY_ERROR;
            unsigned ready = 0u;
            if ((fds[0].revents & (POLLIN | POLLHUP | POLLERR)) != 0)
                ready |= GTY_POSIX_PTY_READ;
            if ((fds[0].revents & POLLOUT) != 0 &&
                (fds[0].revents & (POLLHUP | POLLERR)) == 0)
                ready |= GTY_POSIX_PTY_WRITE;
            if ((fds[1].revents & POLLIN) != 0) {
                gty_status status = consume_wake(pty->wake[0]);
                if (status != GTY_OK) return status;
                ready |= GTY_POSIX_PTY_WAKE;
            }
            ready &= events;
            if (ready == 0u) return GTY_CLOSED;
            *out_ready = ready;
            return GTY_OK;
        }
        if (result < 0 && errno != EINTR) return GTY_DEPENDENCY_ERROR;
        if (!infinite) {
            if (result == 0 && remaining <= (uint64_t)INT_MAX) return GTY_TIMEOUT;
            uint64_t now;
            gty_status status = clock_ms(&now);
            if (status != GTY_OK) return status;
            if (now < start) return GTY_INVALID_DATA;
            if (now - start >= timeout_ms) return GTY_TIMEOUT;
            remaining = timeout_ms - (now - start);
        }
    }
}

gty_status gty_posix_pty_read(gty_posix_pty *pty, uint8_t *buffer,
    size_t capacity, size_t *out_read) {
    if (pty == NULL || buffer == NULL || capacity == 0u || out_read == NULL)
        return GTY_INVALID_ARGUMENT;
    if (capacity > (size_t)SSIZE_MAX) return GTY_CAPACITY_EXCEEDED;
    if (pty->master < 0) return GTY_CLOSED;
    ssize_t n;
    do { n = read(pty->master, buffer, capacity); } while (n < 0 && errno == EINTR);
    if (n == 0 || (n < 0 && errno == EIO)) return GTY_CLOSED;
    if (n < 0) return errno == EAGAIN || errno == EWOULDBLOCK ? GTY_TIMEOUT : GTY_IO_ERROR;
    *out_read = (size_t)n;
    return GTY_OK;
}

gty_status gty_posix_pty_write(gty_posix_pty *pty, const uint8_t *bytes,
    size_t length, size_t *out_written) {
    if (pty == NULL || out_written == NULL || (length != 0u && bytes == NULL))
        return GTY_INVALID_ARGUMENT;
    if (length > (size_t)SSIZE_MAX) return GTY_CAPACITY_EXCEEDED;
    if (pty->master < 0) return GTY_CLOSED;
    if (length == 0u) { *out_written = 0u; return GTY_OK; }
    ssize_t n;
    do { n = write(pty->master, bytes, length); } while (n < 0 && errno == EINTR);
    if (n == 0 || (n < 0 && errno == EIO)) return GTY_CLOSED;
    if (n < 0) return errno == EAGAIN || errno == EWOULDBLOCK ? GTY_TIMEOUT : GTY_IO_ERROR;
    *out_written = (size_t)n;
    return GTY_OK;
}

gty_status gty_posix_pty_resize(gty_posix_pty *pty, uint16_t cols, uint16_t rows) {
    if (pty == NULL || cols == 0u || rows == 0u) return GTY_INVALID_ARGUMENT;
    if (pty->master < 0) return GTY_CLOSED;
    if (cols == pty->cols && rows == pty->rows) return GTY_OK;
    if (!set_size(pty->master, cols, rows)) return GTY_DEPENDENCY_ERROR;
    pty->cols = cols;
    pty->rows = rows;
    return GTY_OK;
}

static gty_status wait_child(gty_posix_pty *pty, int flags, uint32_t *out_code) {
    if (pty == NULL || out_code == NULL) return GTY_INVALID_ARGUMENT;
    if (!pty->reaped) {
        int status;
        pid_t result = reap(pty->child, &status, flags);
        if (result == 0) return GTY_TIMEOUT;
        if (result != pty->child) {
            const int error = errno;
            fprintf(stderr, "ClearTTY POSIX PTY: waitpid(child=%ld, flags=%d) returned %ld, errno=%d\n",
                (long)pty->child, flags, (long)result, error);
            return GTY_DEPENDENCY_ERROR;
        }
        if (WIFEXITED(status)) pty->exit_code = (uint32_t)WEXITSTATUS(status);
        else if (WIFSIGNALED(status)) pty->exit_code = 128u + (uint32_t)WTERMSIG(status);
        else {
            fprintf(stderr, "ClearTTY POSIX PTY: waitpid(child=%ld) returned nonterminal status=%d\n",
                (long)pty->child, status);
            abort();
        }
        pty->reaped = true;
        pty->child = 0;
    }
    *out_code = pty->exit_code;
    return GTY_OK;
}

gty_status gty_posix_pty_poll_exit(gty_posix_pty *pty, uint32_t *out_code) {
    return wait_child(pty, WNOHANG, out_code);
}
gty_status gty_posix_pty_wait(gty_posix_pty *pty, uint32_t *out_code) {
    return wait_child(pty, 0, out_code);
}
/* A group signal can fail even though the still-owned leader is
 * irreversibly exiting. Darwin removes the leader from normal proc_find
 * before waitpid can reap it (XNU proc_refdrain precedes SZOMB). Query the
 * native exit phase, including the dead process reference, rather than
 * interpreting WNOHANG's not-yet-waitable result as a live process.
 * On Linux the ordinary nonconsuming terminal wait state suffices.
 * A true permission failure against a live child stays an error. */
static gty_status observe_child_retiring(pid_t child, bool *out_retiring) {
#if defined(__APPLE__)
    struct proc_bsdshortinfo info = {0};
    /* Nonzero arg includes the unreaped/dead process reference. The
     * original PID is pinned by our sole wait/reap ownership. */
    int size = proc_pidinfo(child, PROC_PIDT_SHORTBSDINFO, 1u, &info, (int)sizeof(info));
    if (size != (int)sizeof(info)) {
        const int error = errno;
        fprintf(stderr, "ClearTTY POSIX PTY: proc_pidinfo(child=%ld) returned %d, errno=%d\n",
            (long)child, size, error);
        return GTY_DEPENDENCY_ERROR;
    }
    *out_retiring = info.pbsi_pid == (uint32_t)child &&
        info.pbsi_ppid == (uint32_t)getpid() &&
        (info.pbsi_flags & PROC_FLAG_INEXIT) != 0u;
#else
    siginfo_t info = {0};
    int result;
    do { result = waitid(P_PID, (id_t)child, &info, WEXITED | WNOHANG | WNOWAIT); }
    while (result < 0 && errno == EINTR);
    if (result != 0) {
        const int error = errno;
        fprintf(stderr, "ClearTTY POSIX PTY: waitid(child=%ld, WEXITED|WNOHANG|WNOWAIT) failed, errno=%d\n",
            (long)child, error);
        return GTY_DEPENDENCY_ERROR;
    }
    *out_retiring = info.si_pid == child &&
        (info.si_code == CLD_EXITED || info.si_code == CLD_KILLED ||
         info.si_code == CLD_DUMPED);
#endif
    return GTY_OK;
}

gty_status gty_posix_pty_close(gty_posix_pty *pty) {
    if (pty == NULL) return GTY_INVALID_ARGUMENT;
    if (!pty->reaped) {
        if (kill(-pty->child, SIGKILL) != 0 && errno != ESRCH) {
            const int error = errno;
            if (error != EPERM) {
                fprintf(stderr, "ClearTTY POSIX PTY: kill(group=%ld, SIGKILL) failed, errno=%d\n",
                    (long)pty->child, error);
                return GTY_DEPENDENCY_ERROR;
            }
            bool retiring;
            gty_status status = observe_child_retiring(pty->child, &retiring);
            if (status != GTY_OK) return status;
            if (!retiring) {
                fprintf(stderr, "ClearTTY POSIX PTY: group=%ld returned EPERM without confirmed leader exit\n",
                    (long)pty->child);
                return GTY_DEPENDENCY_ERROR;
            }
            /* The exact leader is committed to exit. Wait for its natural
             * terminal status without polling, re-signalling or reaping
             * any other child. This does not claim group delivery. */
            fprintf(stderr, "ClearTTY POSIX PTY: group=%ld EPERM with confirmed leader exit; reaping\n",
                (long)pty->child);
        }
        uint32_t code;
        gty_status status = gty_posix_pty_wait(pty, &code);
        if (status != GTY_OK) return status;
    }
    release_fd(pty->master);
    pty->master = -1;
    return GTY_OK;
}
void gty_posix_pty_destroy(gty_posix_pty *pty) {
    if (pty == NULL) return;
    const gty_status status = gty_posix_pty_close(pty);
    if (status != GTY_OK) {
        fprintf(stderr, "ClearTTY POSIX PTY: destroy cannot retire child, status=%d\n", (int)status);
        abort();
    }
    release_fd(pty->wake[0]);
    release_fd(pty->wake[1]);
    stl_allocator allocator = pty->allocator;
    allocator.deallocate(allocator.context, pty, sizeof(*pty));
}
