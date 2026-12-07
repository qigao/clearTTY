#ifndef CLEARTTY_PTY_H
#define CLEARTTY_PTY_H

#include <cleartty/status.h>
#include <cleartty/allocation.h>
#include <stddef.h>
#include <stdint.h>
#include <core/vstr.h>

typedef struct gty_pty gty_pty;

/*
 * Starts command_line in a new pseudoterminal. The UTF-8 command line is
 * borrowed only for this call. The returned object owns the child process,
 * pseudoterminal, a kill-on-close process job, and both host pipe ends.
 * Required allocator is copied for metadata and temporary UTF-16/attribute-list
 * storage. Its context/code outlive destroy, including native close. OS/ConPTY
 * private storage is separate. No substitution or retry. Example:
 * create(gty_heap_allocator(),80,24,command,&pty); destroy(pty).
 */
gty_status gty_pty_create(stl_allocator allocator, uint16_t cols, uint16_t rows, vstr command_line,
                          gty_pty **out_pty);

typedef struct gty_pty_launch_options {
    uint16_t cols, rows;
    vstr command_line, directory;
} gty_pty_launch_options;
/* Exact process launch; both views borrow only through this synchronous call.
 * Empty directory inherits the parent's directory; a nonempty UTF-8 path is
 * passed directly to CreateProcessW without changing the parent's directory.
 * Strings cannot contain NUL and admit <=32766 UTF-16 units. Invalid encoding
 * -> INVALID_DATA, excess -> CAPACITY_EXCEEDED, native creation failure ->
 * DEPENDENCY_ERROR. After valid argument admission, failure clears out_pty and
 * releases every unpublished resource. Existing create allocator ownership
 * applies; all selected launch buffers admit before child creation and release
 * on return. Only native metadata remains charged until destroy.
 * Example: {80,24,vstr_from_cstr("cmd.exe /d"),vstr_from_cstr("C:/work")}.
 */
gty_status gty_pty_launch(stl_allocator allocator, const gty_pty_launch_options *options, gty_pty **out_pty);

/*
 * These synchronous operations are blocking and not safe for concurrent calls
 * on the same direction. Production code must service reads and writes on
 * separate owner threads so a full ConPTY channel cannot deadlock the other.
 */
gty_status gty_pty_read(gty_pty *pty, uint8_t *buffer, size_t capacity,
                        size_t *out_read);
gty_status gty_pty_write(gty_pty *pty, const uint8_t *bytes, size_t length,
                         size_t *out_written);
gty_status gty_pty_resize(gty_pty *pty, uint16_t cols, uint16_t rows);
gty_status gty_pty_close_input(gty_pty *pty);
/* Terminates the owned process tree and closes the console session. On
 * Windows, keep draining output on another thread until close returns.
 * With quiescent I/O, destroy can instead discard the pending output. */
gty_status gty_pty_close(gty_pty *pty);

/* UINT32_MAX requests an infinite wait. */
gty_status gty_pty_wait(gty_pty *pty, uint32_t timeout_ms,
                        uint32_t *out_exit_code);

/*
 * The caller must first quiesce all I/O operations. Closing a live ConPTY
 * signals console closure to the attached process; it is not a graceful shell
 * exit protocol and can block while Windows drains the session.
 */
void gty_pty_destroy(gty_pty *pty);

#endif
