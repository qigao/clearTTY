#ifndef CLEARTTY_POSIX_IO_INTERNAL_H
#define CLEARTTY_POSIX_IO_INTERNAL_H

#include <cleartty/status.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

/* Private descriptors, never 0/1/2, always close-on-exec. Caller owns
 * cleanup on every partial construction failure. Darwin retains the
 * existing host requirement to serialize descriptor creation with fork. */
static inline void release_fd(int fd) {
    if (fd >= 0 && close(fd) != 0) {
        const int error = errno;
        fprintf(stderr, "ClearTTY POSIX: close(fd=%d) failed, errno=%d\n", fd, error);
        abort();
    }
}

static inline bool private_fd(int *fd) {
    if (*fd < 0) return false;
    if (*fd < 3) {
        int moved = fcntl(*fd, F_DUPFD_CLOEXEC, 3);
        if (moved < 0) return false;
        release_fd(*fd);
        *fd = moved;
    }
    return fcntl(*fd, F_SETFD, FD_CLOEXEC) == 0;
}

static inline bool private_pipe(int fd[2], bool nonblocking) {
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

static inline cleartty_status clock_ms(uint64_t *out) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return CLEARTTY_DEPENDENCY_ERROR;
    *out = (uint64_t)now.tv_sec * UINT64_C(1000) + (uint64_t)now.tv_nsec / UINT64_C(1000000);
    return CLEARTTY_OK;
}

/* One monotonic budget across EINTR and INT_MAX chunks. The caller owns
 * descriptor lifetimes and interprets returned revents. */
static inline cleartty_status poll_ready(struct pollfd *fds, nfds_t count, uint32_t timeout_ms) {
    const bool infinite = timeout_ms == UINT32_MAX;
    uint64_t start = 0u;
    if (!infinite) {
        const cleartty_status status = clock_ms(&start);
        if (status != CLEARTTY_OK) return status;
    }
    uint64_t remaining = timeout_ms;
    for (;;) {
        const int delay = infinite ? -1 : remaining > (uint64_t)INT_MAX ? INT_MAX : (int)remaining;
        const int result = poll(fds, count, delay);
        if (result > 0) return CLEARTTY_OK;
        if (result < 0 && errno != EINTR) return CLEARTTY_DEPENDENCY_ERROR;
        if (!infinite) {
            if (result == 0 && remaining <= (uint64_t)INT_MAX) return CLEARTTY_TIMEOUT;
            uint64_t now;
            const cleartty_status status = clock_ms(&now);
            if (status != CLEARTTY_OK) return status;
            if (now < start) return CLEARTTY_INVALID_DATA;
            if (now - start >= timeout_ms) return CLEARTTY_TIMEOUT;
            remaining = timeout_ms - (now - start);
        }
    }
}

#endif
