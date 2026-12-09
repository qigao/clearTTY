#ifndef CLEARTTY_PTY_POSIX_H
#define CLEARTTY_PTY_POSIX_H

#include <cleartty/allocation.h>
#include <cleartty/status.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct cleartty_posix_pty cleartty_posix_pty;
typedef struct cleartty_posix_pty_options {
    uint16_t cols, rows;
    const char *executable; /* Absolute path; no PATH lookup or shell parsing. */
    char *const *argv; /* Required NUL-terminated vector, including argv[0]. */
    char *const *envp; /* Required NUL-terminated vector; empty is explicit. */
    const char *directory; /* NULL inherits cwd; otherwise absolute path. */
} cleartty_posix_pty_options;

/* Single lifecycle/I/O owner; serialize operations other than wake, including launches.
 * Host must coordinate fork/spawn with descriptor creation (Darwin pipe +
 * CLOEXEC), keep unrelated descriptors CLOEXEC and not reap this child or
 * suppress SIGCHLD reaping. No allocator calls in the forked child.
 * Creates a real session leader and controlling terminal, installs initial
 * window size, resets terminal-related signal dispositions/mask, then execs
 * the exact image. Child setup/exec failures report through a CLOEXEC pipe.
 * Launch views borrow through return. Admitted failure clears out_pty;
 * selected allocator owns metadata, never native kernel storage. */
cleartty_status cleartty_posix_pty_launch(stl_allocator allocator,
    const cleartty_posix_pty_options *options, cleartty_posix_pty **out_pty);

enum {
    CLEARTTY_POSIX_PTY_READ = 1u, CLEARTTY_POSIX_PTY_WRITE = 2u,
    CLEARTTY_POSIX_PTY_WAKE = 4u
};
/* Publish a coalescible owner wake, including from a different thread. This is
 * the only concurrent operation: it neither reads nor mutates lifecycle state,
 * closes the master, nor cancels a child. Callers pin the owner through return;
 * all wake producers must be fenced and joined before destroy. Wakes may still
 * be published after close while the owner remains pinned. A full wake pipe
 * already contains a pending notification. It is not a counted message queue.
 * Request data and its synchronization belong to the caller. */
cleartty_status cleartty_posix_pty_wake(cleartty_posix_pty *pty);

/* Poll the live master and/or wake channel; UINT32_MAX waits indefinitely.
 * HUP is readable so queued output can drain before EOF. Finite waits use one
 * monotonic budget across EINTR. A selected wake consumes a bounded batch of
 * pending notifications; simultaneous terminal readiness is preserved.
 * No busy loop; output changes only on OK. A wake is not a terminal EOF or an
 * input message. Independent half-close remains unsupported. */
cleartty_status cleartty_posix_pty_poll(cleartty_posix_pty *pty, unsigned events,
    uint32_t timeout_ms, unsigned *out_ready);

/* Nonblocking, one syscall result (apart from EINTR). Partial writes are
 * successful; caller retains the remainder. TIMEOUT means would block.
 * CLOSED means EOF/hangup; neither failure publishes a byte count. */
cleartty_status cleartty_posix_pty_read(cleartty_posix_pty *pty, uint8_t *buffer,
    size_t capacity, size_t *out_read);
cleartty_status cleartty_posix_pty_write(cleartty_posix_pty *pty, const uint8_t *bytes,
    size_t length, size_t *out_written);
cleartty_status cleartty_posix_pty_resize(cleartty_posix_pty *pty, uint16_t cols, uint16_t rows);

/* Poll observes the root child without reaping, signalling or closing its PTY.
 * TIMEOUT means not yet exited; output is unchanged on non-OK. This retains the
 * leader PID for process-group retirement. Wait blocks until root exit, reaps
 * exactly once, and retains its code for subsequent wait/poll. Signals map to
 * 128+signal. Terminal EOF and root exit are independent; drain before wait. */
cleartty_status cleartty_posix_pty_poll_exit(cleartty_posix_pty *pty, uint32_t *out_code);
cleartty_status cleartty_posix_pty_wait(cleartty_posix_pty *pty, uint32_t *out_code);

/* Close the live master and terminate/reap the initial child process group
 * while its leader PID is still owned. This is not an arbitrary descendant
 * tree guarantee (other groups/sessions can escape). Never signal a reaped
 * PID. Group-signal EPERM is a failure unless native observation confirms
 * that the exact still-owned leader is committed to exit (Darwin) or already
 * waitable (Linux). In that case wait/reap that child once and preserve its
 * status; no claim that other group members were signalled. No repeated signal
 * or polling loop. Close is idempotent and retains the wake channel until destroy.
 * Destroy requires successful retirement and all wake producers joined. */
cleartty_status cleartty_posix_pty_close(cleartty_posix_pty *pty);
void cleartty_posix_pty_destroy(cleartty_posix_pty *pty);

#endif
