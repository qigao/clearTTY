#ifndef CLEARTTY_WORKSPACE_RESTORE_H
#define CLEARTTY_WORKSPACE_RESTORE_H

#include <cleartty/workspace.h>
#include <cmeta/interface.h>

typedef struct gty_restore_window {
    uint32_t index;
    const gty_workspace_window *saved;
} gty_restore_window;

typedef struct gty_restore_grid { uint32_t cols, rows, history_rows; } gty_restore_grid;

typedef struct gty_restore_tab {
    uint32_t window, index;
    const gty_workspace_tab *saved;
} gty_restore_tab;

typedef struct gty_restore_pane {
    uint32_t window, tab;
    gty_pane_rect rect; /* rect.pane is the stable slot, including hidden panes. */
    const gty_workspace_pane *saved;
} gty_restore_pane;

#define GTY_WORKSPACE_RESTORE_METHODS(X, I) \
    X(I, R1, gty_status, initialize, const gty_restore_window *, request) \
    X(I, R2, gty_status, surface, const gty_restore_window *, request, gty_restore_grid *, out) \
    X(I, R1, gty_status, tab, const gty_restore_tab *, request) \
    X(I, R1, gty_status, pane, const gty_restore_pane *, request) \
    X(I, R1, gty_status, activate, const gty_restore_window *, request) \
    X(I, R1, gty_status, publish, uint32_t, index) \
    X(I, R1, gty_status, focus, uint32_t, index)
CMETA_INTERFACE(gty_workspace_restore_target, GTY_WORKSPACE_RESTORE_METHODS);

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
 * and the replayed history setting0..GTY_HISTORY_MAX_ROWS. Every surface and
 * archive reflow/capacity is admitted before tab/pane callbacks. No clipping.
 * Then each window's tabs/panes and active worker are prepared, all windows
 * published, and saved.active_window focused. Hidden panes are also launched.
 * Target adopts partial resources even when a callback fails. The calling
 * component host owns synchronous partial cleanup on ANY error; this function
 * owns no target handles and never calls a second destructor/rollback path.
 * Invalid graph/interface fails before callbacks. Port/validation errors stop
 * all later callbacks and propagate unchanged. Publication is not OS-atomic.
 * Example: restore(saved, win32_target); host closes partial owners on error. */
gty_status gty_workspace_restore(const gty_workspace *saved, gty_workspace_restore_target target);

#endif
