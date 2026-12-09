#ifndef CLEARTTY_WINDOW_H
#define CLEARTTY_WINDOW_H
#include <cleartty/status.h>
#include <cmeta/interface.h>
#include <stdbool.h>

typedef enum cleartty_window_close_phase {
    CLEARTTY_WINDOW_CLOSE_READY = 0, CLEARTTY_WINDOW_CLOSE_ACTIVE,
    CLEARTTY_WINDOW_CLOSE_DONE, CLEARTTY_WINDOW_CLOSE_FAILED
} cleartty_window_close_phase;
/* One GUI-owner value, initially {0}. No copy while a native callback borrows it.
 * opening is the native constructor's live-borrow fact, independent of fencing;
 * only its startup/completion adapters update that marker. Actual HWND/storage
 * ownership stays native through process callback return. No error/phase mirror. */
typedef struct cleartty_window_state {
    cleartty_status failure;
    int exit_code;
    bool stopping, opening;
    cleartty_window_close_phase close_phase;
} cleartty_window_state;

#define CLEARTTY_WINDOW_BACKEND_METHODS(X, I) \
    X(I, V1, void, report_error, cleartty_status, status) \
    X(I, R0, cleartty_status, request_close, _) \
    X(I, R0, cleartty_status, quiesce_ui, _) \
    X(I, R0, cleartty_status, join_render, _) \
    X(I, R0, cleartty_status, release_sessions, _) \
    X(I, R0, cleartty_status, release_graphics, _) \
    X(I, R0, cleartty_status, destroy_surface, _)
CMETA_INTERFACE(cleartty_window_backend, CLEARTTY_WINDOW_BACKEND_METHODS);

/* These pure state operations require a valid exclusive state pointer.
 * Exit status gives the first failure priority; note_exit never clears failure. */
void cleartty_window_fence(cleartty_window_state *state);
void cleartty_window_note_exit(cleartty_window_state *state, int code);
int cleartty_window_exit_status(const cleartty_window_state *state);
bool cleartty_window_accept_work(const cleartty_window_state *state);

/* Original provider/self/vtable outlive the entire call and every callback.
 * All methods admit before mutation/callbacks. Invalid arguments reject unchanged.
 * report_error cannot dispatch or mutate this controller. request_close may post
 * only: no nested cleanup drive or owner release. With no native surface it need
 * not post. First error reports before a single close request. Repeated errors
 * return the latched error without side effects; OK input does nothing. A post
 * error propagates unchanged but cannot replace the original latched failure.
 * No close request during/after cleanup. Example: fail(&s,port,io_status), then
 * consume its non-OK result at the process error boundary, preserving first error. */
cleartty_status cleartty_window_fail(cleartty_window_state *state, cleartty_window_backend backend, cleartty_status status);
/* Fence, then quiesce/join/Sessions/graphics/surface on the GUI owner. Opening,
 * nested or previously failed drives => INVALID_STATE; completed close => OK/no callbacks.
 * Cleanup error stops later stages, latches/reports first error and marks FAILED;
 * no retry/rollback. Cleanup success returns OK even when failure remains latched.
 * Providers may deliver native messages but cannot recursively drive cleanup or
 * release the outer owner. Native void-close boundaries must terminate on failure
 * rather than free still-borrowed storage. Example: close(&s,port); release only
 * after OK AND the enclosing native/process callback has returned. */
cleartty_status cleartty_window_close(cleartty_window_state *state, cleartty_window_backend backend);

#endif
