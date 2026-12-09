#include <cleartty/pty_posix.h>
#include "allocation_fixture.h"
#include <tinytest.h>
#include <signal.h>
#include <errno.h>
#include <sys/wait.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

static cleartty_status read_exact(cleartty_posix_pty *pty, uint8_t *data, size_t size) {
    size_t used = 0u;
    while (used < size) {
        unsigned ready;
        cleartty_status status = cleartty_posix_pty_poll(pty, CLEARTTY_POSIX_PTY_READ, 4000u, &ready);
        if (status != CLEARTTY_OK) return status;
        size_t count;
        const size_t remaining = size - used;
        status = cleartty_posix_pty_read(pty, data + used, remaining > 257u ? 257u : remaining, &count);
        if (status != CLEARTTY_OK) return status;
        used += count;
    }
    return CLEARTTY_OK;
}

static cleartty_status write_exact(cleartty_posix_pty *pty, const uint8_t *data, size_t size) {
    size_t used = 0u;
    while (used < size) {
        unsigned ready;
        cleartty_status status = cleartty_posix_pty_poll(pty, CLEARTTY_POSIX_PTY_WRITE, 4000u, &ready);
        if (status != CLEARTTY_OK) return status;
        size_t count;
        status = cleartty_posix_pty_write(pty, data + used, size - used, &count);
        if (status != CLEARTTY_OK) return status;
        used += count;
    }
    return CLEARTTY_OK;
}

static cleartty_status launch(stl_allocator allocator, char *mode, const char *exe,
    const char *directory, cleartty_posix_pty **owner) {
    char *argv[] = {"cleartty-posix-child", mode, "/", NULL};
    char *envp[] = {"CLEARTTY_PTY_MARKER=explicit environment", "TERM=xterm-256color", NULL};
    const cleartty_posix_pty_options options = {80u, 24u, exe, argv, envp, directory};
    return cleartty_posix_pty_launch(allocator, &options, owner);
}

typedef struct wake_wait {
    cleartty_posix_pty *pty;
    cleartty_status status;
    unsigned ready;
} wake_wait;

static void *wait_for_wake(void *context) {
    wake_wait *wait = context;
    wait->status = cleartty_posix_pty_poll(wait->pty, CLEARTTY_POSIX_PTY_WAKE, 4000u, &wait->ready);
    return NULL;
}

suite("real Linux and macOS POSIX PTY") {
    static allocation_probe memory;
    static cleartty_posix_pty *owner;
    before_each() {
        memory = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        owner = NULL;
    }
    after_each() {
        cleartty_posix_pty_destroy(owner); owner = NULL;
        check_equal(memory.used, (size_t)0u);
        check_equal(memory.live, (size_t)0u);
    }

    it("launches an exact child with controlling terminal, argv, env and cwd; resizes and transfers bytes") {
        check_equal(launch(allocation_probe_allocator(&memory), "roundtrip",
            CLEARTTY_POSIX_PTY_CHILD, "/", &owner), CLEARTTY_OK);
        check_equal(memory.live, (size_t)1u);
        uint8_t ready[9];
        check_equal(read_exact(owner, ready, sizeof(ready)), CLEARTTY_OK);
        check_equal(memcmp(ready, "PTY-READY", sizeof(ready)), 0);
        uint32_t code = 99u;
        check_equal(cleartty_posix_pty_poll_exit(owner, &code), CLEARTTY_TIMEOUT);
        check_equal(code, 99u);
        size_t count = 99u;
        uint8_t unused;
        check_equal(cleartty_posix_pty_read(owner, &unused, 1u, &count), CLEARTTY_TIMEOUT);
        check_equal(count, (size_t)99u);
        unsigned events = 99u;
        check_equal(cleartty_posix_pty_poll(owner, CLEARTTY_POSIX_PTY_READ, 0u, &events), CLEARTTY_TIMEOUT);
        check_equal(events, 99u);
        check_equal(cleartty_posix_pty_resize(owner, 80u, 24u), CLEARTTY_OK);
        check_equal(cleartty_posix_pty_resize(owner, 101u, 37u), CLEARTTY_OK);

        uint8_t input[8192], output[8192];
        for (size_t i = 0u; i < sizeof(input); ++i) input[i] = (uint8_t)(i % 251u);
        check_equal(write_exact(owner, input, sizeof(input)), CLEARTTY_OK);
        check_equal(read_exact(owner, output, sizeof(output)), CLEARTTY_OK);
        check_equal(memcmp(input, output, sizeof(input)), 0);
        check_equal(cleartty_posix_pty_wait(owner, &code), CLEARTTY_OK);
        check_equal(code, 23u);
        check_equal(cleartty_posix_pty_poll_exit(owner, &code), CLEARTTY_OK);
        check_equal(code, 23u);
        check_equal(cleartty_posix_pty_poll(owner, CLEARTTY_POSIX_PTY_READ, 4000u, &events), CLEARTTY_OK);
        check_equal(events, (unsigned)CLEARTTY_POSIX_PTY_READ);
        check_equal(cleartty_posix_pty_read(owner, &unused, 1u, &count), CLEARTTY_CLOSED);
        check_equal(count, (size_t)99u);
        check_equal(cleartty_posix_pty_close(owner), CLEARTTY_OK);
    }

    it("consumes a preposted wake without losing simultaneous real child output") {
        check_equal(launch(allocation_probe_allocator(&memory), "hold",
            CLEARTTY_POSIX_PTY_CHILD, "/", &owner), CLEARTTY_OK);
        unsigned events = 0u;
        check_equal(cleartty_posix_pty_poll(owner, CLEARTTY_POSIX_PTY_READ, 4000u, &events), CLEARTTY_OK);
        check_equal(events, (unsigned)CLEARTTY_POSIX_PTY_READ);
        for (unsigned i = 0u; i < 128u; ++i)
            check_equal(cleartty_posix_pty_wake(owner), CLEARTTY_OK);
        check_equal(cleartty_posix_pty_poll(owner, CLEARTTY_POSIX_PTY_READ | CLEARTTY_POSIX_PTY_WAKE,
            UINT32_MAX, &events), CLEARTTY_OK);
        check_equal(events, (unsigned)(CLEARTTY_POSIX_PTY_READ | CLEARTTY_POSIX_PTY_WAKE));
        uint8_t ready[9];
        check_equal(read_exact(owner, ready, sizeof(ready)), CLEARTTY_OK);
        check_equal(memcmp(ready, "PTY-READY", sizeof(ready)), 0);
        events = 99u;
        check_equal(cleartty_posix_pty_poll(owner, CLEARTTY_POSIX_PTY_WAKE, 0u, &events), CLEARTTY_TIMEOUT);
        check_equal(events, 99u);
    }

    it("wakes a different I/O owner thread without closing or terminating its child") {
        check_equal(launch(allocation_probe_allocator(&memory), "hold",
            CLEARTTY_POSIX_PTY_CHILD, "/", &owner), CLEARTTY_OK);
        uint8_t ready[9];
        check_equal(read_exact(owner, ready, sizeof(ready)), CLEARTTY_OK);
        check_equal(memcmp(ready, "PTY-READY", sizeof(ready)), 0);
        wake_wait wait = {owner, CLEARTTY_INVALID_STATE, 99u};
        pthread_t thread;
        /* Transfer poll ownership until join. The only concurrent call is
         * wake; a notification before poll entry must work just as well. */
        int created = pthread_create(&thread, NULL, wait_for_wake, &wait);
        check_equal(created, 0);
        if (created != 0) return;
        cleartty_status posted = cleartty_posix_pty_wake(owner);
        int joined = pthread_join(thread, NULL);
        if (joined != 0) abort(); /* Never release a potentially borrowed PTY. */
        check_equal(posted, CLEARTTY_OK);
        check_equal(wait.status, CLEARTTY_OK);
        check_equal(wait.ready, (unsigned)CLEARTTY_POSIX_PTY_WAKE);
        uint32_t code = 99u;
        check_equal(cleartty_posix_pty_poll_exit(owner, &code), CLEARTTY_TIMEOUT);
        check_equal(code, 99u);
    }

    it("coalesces a large wake burst without blocking and retains the channel through close") {
        check_equal(launch(allocation_probe_allocator(&memory), "hold",
            CLEARTTY_POSIX_PTY_CHILD, "/", &owner), CLEARTTY_OK);
        uint8_t ready[9];
        check_equal(read_exact(owner, ready, sizeof(ready)), CLEARTTY_OK);
        cleartty_status posted = CLEARTTY_OK;
        enum { burst = 131072 };
        for (unsigned i = 0u; i < burst && posted == CLEARTTY_OK; ++i)
            posted = cleartty_posix_pty_wake(owner);
        check_equal(posted, CLEARTTY_OK);
        unsigned events = 99u;
        cleartty_status status;
        unsigned drained = 0u;
        do {
            status = cleartty_posix_pty_poll(owner, CLEARTTY_POSIX_PTY_WAKE, 0u, &events);
            if (status == CLEARTTY_OK) {
                check_equal(events, (unsigned)CLEARTTY_POSIX_PTY_WAKE);
                ++drained;
            }
        } while (status == CLEARTTY_OK && drained <= burst);
        check_greater(drained, 0u);
        check_equal(status, CLEARTTY_TIMEOUT);
        check_equal(cleartty_posix_pty_close(owner), CLEARTTY_OK);
        check_equal(cleartty_posix_pty_wake(owner), CLEARTTY_OK);
        events = 99u;
        check_equal(cleartty_posix_pty_poll(owner, CLEARTTY_POSIX_PTY_WAKE, 0u, &events), CLEARTTY_CLOSED);
        check_equal(events, 99u);
    }

    it("closes a naturally exited but unreaped child without losing its exit status") {
        check_equal(launch(allocation_probe_allocator(&memory), "exit-unreaped",
            CLEARTTY_POSIX_PTY_CHILD, "/", &owner), CLEARTTY_OK);
        uint8_t ready[9];
        check_equal(read_exact(owner, ready, sizeof(ready)), CLEARTTY_OK);
        check_equal(memcmp(ready, "PTY-READY", sizeof(ready)), 0);
        pid_t child = 0;
        check_equal(read_exact(owner, (uint8_t *)&child, sizeof(child)), CLEARTTY_OK);
        check_greater(child, (pid_t)0);
        if (child <= 0) return;
        /* Observe a real exited child without reaping or modifying it. The
         * production owner still owns its PID and sole wait/reap obligation. */
        siginfo_t info = {0};
        int result;
        do { result = waitid(P_PID, (id_t)child, &info, WEXITED | WNOWAIT); }
        while (result < 0 && errno == EINTR);
        check_equal(result, 0);
        check_equal(info.si_pid, child);
        check_equal(info.si_code, CLD_EXITED);
        check_equal(info.si_status, 24);
        uint32_t code = 0u;
        check_equal(cleartty_posix_pty_poll_exit(owner, &code), CLEARTTY_OK);
        check_equal(code, 24u);
        check_equal(cleartty_posix_pty_poll_exit(owner, &code), CLEARTTY_OK);
        /* Poll must not reap: close still owns the original leader/group. */
        info = (siginfo_t){0};
        do { result = waitid(P_PID, (id_t)child, &info, WEXITED | WNOHANG | WNOWAIT); }
        while (result < 0 && errno == EINTR);
        check_equal(result, 0);
        check_equal(info.si_pid, child);
        check_equal(info.si_status, 24);
        check_equal(cleartty_posix_pty_close(owner), CLEARTTY_OK);
        check_equal(cleartty_posix_pty_wait(owner, &code), CLEARTTY_OK);
        check_equal(code, 24u);
        check_equal(cleartty_posix_pty_close(owner), CLEARTTY_OK);
    }

    it("terminates and reaps the owned child, preserves status, and closes the master once") {
        check_equal(launch(allocation_probe_allocator(&memory), "hold",
            CLEARTTY_POSIX_PTY_CHILD, "/", &owner), CLEARTTY_OK);
        uint8_t ready[9];
        check_equal(read_exact(owner, ready, sizeof(ready)), CLEARTTY_OK);
        check_equal(memcmp(ready, "PTY-READY", sizeof(ready)), 0);
        check_equal(cleartty_posix_pty_close(owner), CLEARTTY_OK);
        check_equal(cleartty_posix_pty_close(owner), CLEARTTY_OK);
        uint32_t code = 0u;
        check_equal(cleartty_posix_pty_wait(owner, &code), CLEARTTY_OK);
        check_equal(code, 128u + (uint32_t)SIGKILL);
        unsigned events = 99u;
        check_equal(cleartty_posix_pty_poll(owner, CLEARTTY_POSIX_PTY_READ, 0u, &events), CLEARTTY_CLOSED);
        check_equal(events, 99u);
    }

    it("reports exact exec and directory failures without publishing a child owner") {
        check_equal(launch(allocation_probe_allocator(&memory), "hold",
            "/cleartty-no-such-executable-5b0df", "/", &owner), CLEARTTY_DEPENDENCY_ERROR);
        check_null(owner); check_equal(memory.live, (size_t)0u);
        check_equal(launch(allocation_probe_allocator(&memory), "hold",
            CLEARTTY_POSIX_PTY_CHILD, "/cleartty-no-such-directory-5b0df", &owner),
            CLEARTTY_DEPENDENCY_ERROR);
        check_null(owner); check_equal(memory.live, (size_t)0u);
    }

    it("rejects a relative executable or allocation failure before native launch") {
        check_equal(launch(allocation_probe_allocator(&memory), "hold",
            "relative-command", "/", &owner), CLEARTTY_INVALID_ARGUMENT);
        check_equal(memory.calls, (size_t)0u);
        memory.fail_at = 1u;
        check_equal(launch(allocation_probe_allocator(&memory), "hold",
            CLEARTTY_POSIX_PTY_CHILD, "/", &owner), CLEARTTY_OUT_OF_MEMORY);
        check_equal(memory.calls, (size_t)1u);
        check_null(owner); check_equal(memory.live, (size_t)0u);
    }
}
