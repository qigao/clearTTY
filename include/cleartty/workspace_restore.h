#ifndef CLEARTTY_WORKSPACE_RESTORE_H
#define CLEARTTY_WORKSPACE_RESTORE_H

#include <cleartty/workspace.h>
#include <cmeta/interface.h>

typedef struct cleartty_restore_window {
    uint32_t index;
    const cleartty_workspace_window *saved;
} cleartty_restore_window;

typedef struct cleartty_restore_grid { uint32_t cols, rows, history_rows; } cleartty_restore_grid;

typedef struct cleartty_restore_tab {
    uint32_t window, index;
    const cleartty_workspace_tab *saved;
} cleartty_restore_tab;

typedef struct cleartty_restore_pane {
    uint32_t window, tab;
    cleartty_pane_rect rect; /* rect.pane is the stable slot, including hidden panes. */
    const cleartty_workspace_pane *saved;
} cleartty_restore_pane;

#define CLEARTTY_WORKSPACE_RESTORE_METHODS(X, I) \
    X(I, R1, cleartty_status, initialize, const cleartty_restore_window *, request) \
    X(I, R2, cleartty_status, surface, const cleartty_restore_window *, request, cleartty_restore_grid *, out) \
    X(I, R1, cleartty_status, tab, const cleartty_restore_tab *, request) \
    X(I, R1, cleartty_status, pane, const cleartty_restore_pane *, request) \
    X(I, R1, cleartty_status, activate, const cleartty_restore_window *, request) \
    X(I, R1, cleartty_status, publish, uint32_t, index) \
    X(I, R1, cleartty_status, focus, uint32_t, index)
CMETA_INTERFACE(cleartty_workspace_restore_target, CLEARTTY_WORKSPACE_RESTORE_METHODS);

/* Synchronous, single exclusive controller; no IO/thread/target owner here.
 * Owns a bounded actual-tab-count CSTL metadata plan through return; allocation
 * and transcript reflow use the saved graph's allocator context, which must
 * remain alive.
 * Plan allocation fails before target callbacks; every exit releases its bytes.
 * The caller keeps saved/target alive and immutable through return, excludes
 * reentrant/concurrent restore and mutation, and supplies an initially empty
 * target. Requests and their snapshot fields borrow only through each callback;
 * target runtime objects must copy retained data. No provider is retained.
 * initialize prepares config/font owners; surface returns actual grid1..4096
 * and the replayed history setting0..CLEARTTY_HISTORY_MAX_ROWS. Every surface and
 * archive reflow/capacity is admitted before tab/pane callbacks. No clipping.
 * Then each window's tabs/panes and active worker are prepared, all windows
 * published, and saved.active_window focused. Hidden panes are also launched.
 * Target adopts partial resources even when a callback fails. The calling
 * component host owns synchronous partial cleanup on ANY error; this function
 * owns no target handles and never calls a second destructor/rollback path.
 * Invalid graph/interface fails before callbacks. Port/validation errors stop
 * all later callbacks and propagate unchanged. Publication is not OS-atomic.
 * Example: restore(saved, win32_target); host closes partial owners on error. */
cleartty_status cleartty_workspace_restore(const cleartty_workspace *saved, cleartty_workspace_restore_target target);

#endif
