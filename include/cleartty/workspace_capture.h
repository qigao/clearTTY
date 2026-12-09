#ifndef CLEARTTY_WORKSPACE_CAPTURE_H
#define CLEARTTY_WORKSPACE_CAPTURE_H

#include <cleartty/workspace.h>
#include <cmeta/interface.h>

typedef struct cleartty_workspace_capture_info {
    uint32_t window_count, active_window;
} cleartty_workspace_capture_info;

typedef struct cleartty_workspace_window_view {
    uint32_t rows, cols, active_tab, tab_count;
    int32_t x, y;
    uint32_t width, height;
    bool maximized, keybinds_explicit;
    int generation;
    vstr command, keybind_path;
    const cleartty_config_source *source;
    cleartty_keybind_table keys;
} cleartty_workspace_window_view;

typedef struct cleartty_workspace_tab_ref { uint32_t window, tab; } cleartty_workspace_tab_ref;
typedef struct cleartty_workspace_tab_view {
    cleartty_split_layout split;
    uint32_t focused_pane;
    bool zoomed;
    vstr name, profile, command, directory, title;
} cleartty_workspace_tab_view;
typedef struct cleartty_workspace_pane_ref {
    uint32_t window, tab, pane;
    size_t max_transcript_bytes;
    stl_allocator allocator;
} cleartty_workspace_pane_ref;

#define CLEARTTY_WORKSPACE_SOURCE_METHODS(X, I) \
    X(I, R1, cleartty_status, describe, cleartty_workspace_capture_info *, out) \
    X(I, R2, cleartty_status, window, uint32_t, index, cleartty_workspace_window_view *, out) \
    X(I, R2, cleartty_status, tab, const cleartty_workspace_tab_ref *, ref, cleartty_workspace_tab_view *, out) \
    X(I, R2, cleartty_status, pane, const cleartty_workspace_pane_ref *, ref, cleartty_workspace_pane *, out) \
    X(I, R3, cleartty_status, resolve_path, stl_allocator, allocator, const vstr *, path, cleartty_owned_bytes *, out)
CMETA_INTERFACE(cleartty_workspace_source, CLEARTTY_WORKSPACE_SOURCE_METHODS);

/* One synchronous controller invocation. The explicit allocator
 * is copied and its context/callbacks must survive the returned graph,
 * including transcript validation and restore scratch.
 * Caller freezes topology/enumeration,
 * keeps provider and its resources alive, and excludes concurrent/reentrant
 * capture and native destruction. describe fixes indices for the entire call.
 * Window/tab views (including config source) may expire at the next callback;
 * the controller copies/clones before that callback. No views are retained.
 * pane/resolve_path transfer every output data owner, INCLUDING on error;
 * outputs must be independent and select the required request/argument allocator.
 * Successful malformed views or different allocator descriptors => INVALID_DATA;
 * cleanup uses each returned owner's actual descriptor, without storage changes.
 * Present panes provide an owned nonempty
 * startup directory (not a live OSC7 view); capture resolves the copied owner.
 * Absent panes return a zero record, with no directory/transcript owner.
 * resolve_path returns an absolute path; empty input captures inherited cwd.
 * pane respects its remaining byte allowance without clipping/omitting text.
 * max_transcript_bytes <= WORKSPACE_MAX_BYTES; zero permits only empty text.
 * All port methods are admitted before callbacks. A failed port/validation/
 * quota/allocation destroys the complete partial candidate and preserves out.
 * out initially points to NULL; success transfers an independent graph freed
 * with workspace_destroy. No shell launch, filesystem write or format change.
 * Example: capture(allocator, native_source, CLEARTTY_WORKSPACE_MAX_BYTES, &saved). */
cleartty_status cleartty_workspace_capture(stl_allocator allocator, cleartty_workspace_source source, size_t max_transcript_bytes,
    cleartty_workspace **out);

#endif
