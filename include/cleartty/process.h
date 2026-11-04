#ifndef CLEARTTY_PROCESS_H
#define CLEARTTY_PROCESS_H
#include <cleartty/status.h>
#include <cmeta/interface.h>
#include <stddef.h>
#include <stdbool.h>

typedef enum gty_process_phase {
    GTY_PROCESS_NEW = 0, GTY_PROCESS_ACTIVE, GTY_PROCESS_FENCED,
    GTY_PROCESS_CLOSING, GTY_PROCESS_CLOSED, GTY_PROCESS_BROKEN
} gty_process_phase;
typedef enum gty_process_window_state {
    GTY_PROCESS_WINDOW_ABSENT = 0, GTY_PROCESS_WINDOW_OPENING,
    GTY_PROCESS_WINDOW_LIVE, GTY_PROCESS_WINDOW_RETIRED
} gty_process_window_state;
typedef struct gty_process_state {
    gty_process_phase phase;
    gty_status failure;
    int exit_code;
    bool in_backend, running;
} gty_process_state;

#define GTY_PROCESS_BACKEND_METHODS(X, I) \
    X(I, R0, gty_status, open, _) \
    X(I, R1, gty_process_window_state, inspect, size_t, index) \
    X(I, V1, void, fence, size_t, index) \
    X(I, V1, void, close, size_t, index) \
    X(I, V1, void, release, size_t, index) \
    X(I, R0, gty_status, finish, _) \
    X(I, R1, gty_status, next, bool *, out_continue)
CMETA_INTERFACE(gty_process_backend, GTY_PROCESS_BACKEND_METHODS);

/* Single GUI-thread lifecycle state, initially zero. Use the SAME borrowed
 * backend/self/vtable and positive inventory capacity for its entire lifetime;
 * their owner outlives shutdown AND run return. Control never owns the provider.
 * The indexed native inventory owns address-stable windows; absent slots may be
 * reused between calls. No Control product count limit or allocation is added.
 * inspect/fence/release must not dispatch callbacks or change other slots.
 * fence prevents new operations without releasing anything. close synchronously
 * ends workers/Session/window borrows or terminates on an unsafe native failure.
 * release clears the inventory slot before freeing retired window storage.
 * finish retires process-native resources after all windows have been released;
 * it may report failure but must leave no window/Session/provider borrows.
 * Only open/next may reenter shutdown; a blocking next must wake and return
 * after that request so Control can drain. close may report errors but must not
 * recursively drive this controller. All methods admit before any callback. */

/* open borrows backend only during callbacks; its native partial outputs remain
 * owned by the inventory on error and require shutdown. A shutdown request in
 * open fences immediately, drains after the callback returns and returns CLOSED
 * (or the first error). Example: open(&state,port,n); if OK run(...); shutdown(...).
 * Invalid arguments/state return an error before calling the backend. */
gty_status gty_process_open(gty_process_state *state, gty_process_backend backend, size_t capacity);
/* Collect ONLY retired slots, outside native callback borrows. Opening/live
 * windows remain owned. Invalid inventory is INVALID_DATA and marks BROKEN;
 * no guessed release/repair is attempted. */
gty_status gty_process_collect(gty_process_state *state, gty_process_backend backend, size_t capacity);
/* Fence ALL present slots before closing any; then close/release each and finish
 * once. Inside open/next this accepts a deferred request (OK), with resources
 * retained until callback return. Repeated requests are idempotent. Outside a
 * callback it completes synchronously and returns the first error, if any.
 * CLOSING/BROKEN reject further driving with INVALID_STATE. */
gty_status gty_process_shutdown(gty_process_state *state, gty_process_backend backend, size_t capacity);
/* Reap before each native next step. next publishes out_continue on OK; false
 * ends the loop. Native errors stop before another step. Deferred shutdown drains
 * before return, with the provider still pinned. Otherwise the caller owns final
 * shutdown, including on error. Nested run is rejected with exit1/INVALID_STATE.
 * A closed process returns its recorded result without callbacks. */
int gty_process_run(gty_process_state *state, gty_process_backend backend, size_t capacity);
/* Native error/last-window exit boundaries call these; OK never clears failure.
 * The first failure wins over later native/cleanup errors. state must be valid. */
void gty_process_record_error(gty_process_state *state, gty_status status);
void gty_process_note_exit(gty_process_state *state, int code);
int gty_process_exit_status(const gty_process_state *state);
bool gty_process_stopping(const gty_process_state *state);
#endif
