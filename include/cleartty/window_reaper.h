#ifndef CLEARTTY_WINDOW_REAPER_H
#define CLEARTTY_WINDOW_REAPER_H
#include <cleartty/status.h>
#include <cmeta/interface.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

typedef struct cleartty_window_session_inventory {
    size_t tabs, slots, sessions; /* Derived current extent/count, not a registry. */
} cleartty_window_session_inventory;
typedef enum cleartty_window_session_phase {
    CLEARTTY_WINDOW_SESSION_EMPTY = 0, CLEARTTY_WINDOW_SESSION_RUNNING, CLEARTTY_WINDOW_SESSION_EXITED
} cleartty_window_session_phase;
typedef struct cleartty_window_session_observation {
    cleartty_window_session_phase phase;
    uint32_t exit_code; /* Meaningful only for EXITED. */
} cleartty_window_session_observation;

#define CLEARTTY_WINDOW_REAP_METHODS(X, I) \
    X(I, R1, cleartty_status, inspect, cleartty_window_session_inventory *, out) \
    X(I, R3, cleartty_status, poll, size_t, tab, size_t, slot, cleartty_window_session_observation *, out) \
    X(I, R2, cleartty_status, remove, size_t, tab, size_t, slot) \
    X(I, R1, cleartty_status, close, uint32_t, exit_code)
CMETA_INTERFACE(cleartty_window_reap_backend, CLEARTTY_WINDOW_REAP_METHODS);

/* One exclusive GUI-owner value per window, initially {0}; no copying while
 * active, no concurrent or nested drive. Provider self/vtable and native owner
 * stay alive through the call, including callbacks. inspect/poll are stable,
 * synchronous, non-dispatching reads of the original inventory. poll reports
 * RUNNING for the Session API's normal TIMEOUT; errors must not become EMPTY.
 * remove may compact/free owners or dispatch UI callbacks; success must strictly
 * reduce sessions. close requests final-window closure and preserves32-bit code;
 * no callback occurs after it returns. This API never borrows/destroys Sessions. */
typedef struct cleartty_window_reaper { bool active; } cleartty_window_reaper;

/* All methods admit before callbacks. Invalid call => INVALID_ARGUMENT, nested
 * drive => INVALID_STATE. Invalid extent/observation/no progress => INVALID_DATA;
 * extent arithmetic overflow => CAPACITY_EXCEEDED. Native errors pass unchanged.
 * After an execution error the existing window/process owner must fence work and
 * shut down; no retry or rollback of partial removal. Active guard always clears
 * on return; this is not a second error latch. No allocation/product count cap.
 * Example: reap(&window.reaper, bind(&window,&native_vtable)); feed any non-OK
 * result into the window's existing first-error/shutdown boundary. */
cleartty_status cleartty_window_reap_exits(cleartty_window_reaper *state, cleartty_window_reap_backend backend);

#endif
