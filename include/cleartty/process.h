#ifndef CLEARTTY_PROCESS_H
#define CLEARTTY_PROCESS_H
#include <cleartty/status.h>
#include <cmeta/interface.h>
#include <stddef.h>
#include <stdbool.h>

typedef enum cleartty_process_phase {
    CLEARTTY_PROCESS_NEW = 0, CLEARTTY_PROCESS_ACTIVE, CLEARTTY_PROCESS_FENCED,
    CLEARTTY_PROCESS_CLOSING, CLEARTTY_PROCESS_CLOSED, CLEARTTY_PROCESS_BROKEN
} cleartty_process_phase;
typedef enum cleartty_process_window_state {
    CLEARTTY_PROCESS_WINDOW_ABSENT = 0, CLEARTTY_PROCESS_WINDOW_OPENING,
    CLEARTTY_PROCESS_WINDOW_LIVE, CLEARTTY_PROCESS_WINDOW_RETIRED
} cleartty_process_window_state;
typedef struct cleartty_process_state {
    cleartty_process_phase phase;
    cleartty_status failure;
    int exit_code;
    bool in_backend, running;
} cleartty_process_state;

#define CLEARTTY_PROCESS_BACKEND_METHODS(X, I) \
    X(I, R0, cleartty_status, open, _) \
    X(I, R1, cleartty_process_window_state, inspect, size_t, index) \
    X(I, V1, void, fence, size_t, index) \
    X(I, V1, void, close, size_t, index) \
    X(I, V1, void, release, size_t, index) \
    X(I, R0, cleartty_status, finish, _) \
    X(I, R1, cleartty_status, next, bool *, out_continue)
CMETA_INTERFACE(cleartty_process_backend, CLEARTTY_PROCESS_BACKEND_METHODS);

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
cleartty_status cleartty_process_open(cleartty_process_state *state, cleartty_process_backend backend, size_t capacity);
/* Collect ONLY retired slots, outside native callback borrows. Opening/live
 * windows remain owned. Invalid inventory is INVALID_DATA and marks BROKEN;
 * no guessed release/repair is attempted. */
cleartty_status cleartty_process_collect(cleartty_process_state *state, cleartty_process_backend backend, size_t capacity);
/* Fence ALL present slots before closing any; then close/release each and finish
 * once. Inside open/next this accepts a deferred request (OK), with resources
 * retained until callback return. Repeated requests are idempotent. Outside a
 * callback it completes synchronously and returns the first error, if any.
 * CLOSING/BROKEN reject further driving with INVALID_STATE. */
cleartty_status cleartty_process_shutdown(cleartty_process_state *state, cleartty_process_backend backend, size_t capacity);
/* Reap before each native next step. next publishes out_continue on OK; false
 * ends the loop. Native errors stop before another step. Deferred shutdown drains
 * before return, with the provider still pinned. Otherwise the caller owns final
 * shutdown, including on error. Nested run is rejected with exit1/INVALID_STATE.
 * A closed process returns its recorded result without callbacks. */
int cleartty_process_run(cleartty_process_state *state, cleartty_process_backend backend, size_t capacity);
/* Native error/last-window exit boundaries call these; OK never clears failure.
 * The first failure wins over later native/cleanup errors. state must be valid. */
void cleartty_process_record_error(cleartty_process_state *state, cleartty_status status);
void cleartty_process_note_exit(cleartty_process_state *state, int code);
int cleartty_process_exit_status(const cleartty_process_state *state);
bool cleartty_process_stopping(const cleartty_process_state *state);
#endif
