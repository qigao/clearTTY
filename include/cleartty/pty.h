#ifndef CLEARTTY_PTY_H
#define CLEARTTY_PTY_H

#include <cleartty/status.h>
#include <cleartty/allocation.h>
#include <stddef.h>
#include <stdint.h>
#include <core/vstr.h>

typedef struct cleartty_pty cleartty_pty;

/*
 * Starts command_line in a new pseudoterminal. The UTF-8 command line is
 * borrowed only for this call. The returned object owns the child process,
 * pseudoterminal, a kill-on-close process job, and both host pipe ends.
 * Required allocator is copied for metadata and temporary UTF-16/attribute-list
 * storage. Its context/code outlive destroy, including native close. OS/ConPTY
 * private storage is separate. No substitution or retry. Example:
 * create(cleartty_heap_allocator(),80,24,command,&pty); destroy(pty).
 */
cleartty_status cleartty_pty_create(stl_allocator allocator, uint16_t cols, uint16_t rows, vstr command_line,
                          cleartty_pty **out_pty);

typedef struct cleartty_pty_launch_options {
    uint16_t cols, rows;
    vstr command_line, directory;
} cleartty_pty_launch_options;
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
cleartty_status cleartty_pty_launch(stl_allocator allocator, const cleartty_pty_launch_options *options, cleartty_pty **out_pty);

/*
 * These synchronous operations are blocking and not safe for concurrent calls
 * on the same direction. Production code must service reads and writes on
 * separate owner threads so a full ConPTY channel cannot deadlock the other.
 */
cleartty_status cleartty_pty_read(cleartty_pty *pty, uint8_t *buffer, size_t capacity,
                        size_t *out_read);
cleartty_status cleartty_pty_write(cleartty_pty *pty, const uint8_t *bytes, size_t length,
                         size_t *out_written);
cleartty_status cleartty_pty_resize(cleartty_pty *pty, uint16_t cols, uint16_t rows);
cleartty_status cleartty_pty_close_input(cleartty_pty *pty);
/* Terminates the owned process tree and closes the console session. On
 * Windows, keep draining output on another thread until close returns.
 * With quiescent I/O, destroy can instead discard the pending output. */
cleartty_status cleartty_pty_close(cleartty_pty *pty);

/* UINT32_MAX requests an infinite wait. */
cleartty_status cleartty_pty_wait(cleartty_pty *pty, uint32_t timeout_ms,
                        uint32_t *out_exit_code);

/*
 * The caller must first quiesce all I/O operations. Closing a live ConPTY
 * signals console closure to the attached process; it is not a graceful shell
 * exit protocol and can block while Windows drains the session.
 */
void cleartty_pty_destroy(cleartty_pty *pty);

#endif
