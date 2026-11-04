#ifndef CLEARTTY_WORKSPACE_H
#define CLEARTTY_WORKSPACE_H
#include <cleartty/config_source.h>
#include <cleartty/actions.h>
#include <cleartty/split_layout.h>
#include <cleartty/owned_bytes.h>

enum { GTY_WORKSPACE_MAX_BYTES = 256*1024*1024,
       GTY_WORKSPACE_MAX_METADATA_BYTES = 256*1024*1024,
       GTY_WORKSPACE_MAX_LAUNCH_BYTES = 131064, GTY_WORKSPACE_MAX_NAME_BYTES = 128,
       GTY_WORKSPACE_MAX_NAME_UNITS = 32 };
/* Immutable field storage uses Common byte owners; copies explicitly pass
 * GTY_WORKSPACE_MAX_BYTES. Text semantics remain with workspace validation. */
typedef struct gty_workspace_pane {
    bool present;
    uint32_t rows, cols;
    gty_owned_bytes transcript, directory; /* Independent owners; present panes require a nonempty startup directory. */
} gty_workspace_pane;
typedef struct gty_workspace_tab {
    gty_split_layout split;
    uint32_t focused_pane;
    bool zoomed;
    gty_owned_bytes name, profile, command, directory, title;
    gty_workspace_pane panes[GTY_SPLIT_MAX_PANES];
} gty_workspace_tab;
typedef struct gty_workspace_window {
    uint32_t rows, cols, active_tab, tab_count;
    int32_t x, y;
    uint32_t width, height;
    bool maximized, keybinds_explicit;
    gty_owned_bytes command, config_path, keybind_path;
    gty_config config; /* Immutable result of load/clone/replay; views borrow source.
                       * Source is the authority; only generation is encoded. */
    gty_config_source *source;
    gty_keybind_table keys;
    gty_workspace_tab *tabs;
    struct vec_alloc *_tabs_storage; /* Private backing owner, never copied/mutated. */
} gty_workspace_window;
/* One synchronous owner; never retain mutable runtime/TermIO views here.
 * Every nonempty data/source owner is unique. Dynamic extents own topology;
 * only window_count/tab_count slots and present panes may contain data.
 * Initialize with create, grow actual extents, populate owned copies, and destroy
 * even after failure. Never copy a live graph/window owning nested storage.
 * No runtime shell/image/parser/selection/IME handles are serialized. */
typedef struct gty_workspace {
    uint32_t window_count, active_window;
    gty_workspace_window *windows;
    struct gty_workspace_storage *_storage; /* Private allocator/backing owner. */
} gty_workspace;
/* Empty graph using an explicit copied allocator; callbacks/context
 * survive destroy and cannot reenter this owner. No allocator replacement on
 * failure. Metadata budget includes root, Vec backing/alignment and growth
 * overlap, not data/config-source payloads or process RSS. Source copies use
 * the original selected allocator outside that metadata budget. Validation/reflow scratch also
 * uses this allocator, under its own Screen bounds. out initially NULL.
 * INVALID_ARGUMENT for invalid allocator/output; OUT_OF_MEMORY/CAPACITY_EXCEEDED
 * propagate without publication. Example: create(alloc,&saved). */
gty_status gty_workspace_create(stl_allocator allocator, gty_workspace **out);
/* Explicit positive actual extents, never configured quota sizes. Grow only;
 * shrinking or malformed existing extent => INVALID_STATE. Invalid pointers/
 * zero count => INVALID_ARGUMENT; overflow/budget => CAPACITY_EXCEEDED. Failure
 * preserves graph/count/borrows. Success moves records and invalidates every
 * borrowed address in that parent's array. Nested data owners/handles survive.
 * Example: grow_windows(saved,2); grow_tabs(saved,0,10); populate owned copies. */
gty_status gty_workspace_grow_windows(gty_workspace *workspace, uint32_t count);
gty_status gty_workspace_grow_tabs(gty_workspace *workspace, uint32_t window, uint32_t count);
void gty_workspace_destroy(gty_workspace *workspace);
/* Same graph/config-view/key/launch/archive bounds as encode; no filesystem IO
 * or output mutation. Borrows the stable graph synchronously, allocating only
 * bounded transient archive validation storage. Example: validate before native
 * preparation; all child creation remains the native owner's responsibility. */
gty_status gty_workspace_validate(const gty_workspace *workspace);
/* Strict version4 LE, CRC32 and bounded strings/counts; no filesystem access.
 * Encode validates the full graph and archive reflow before allocation.
 * Decode checks integrity before creating an independently owned graph and
 * reparses saved config source records. All failure leaves outputs unchanged;
 * outputs must initially be empty. Capacity, allocation and format failures are
 * explicit; no clipping, format migration, repair or fallback. Caller excludes
 * mutation during each synchronous borrow. Encode requires a selected allocator
 * whose context/code survive data destruction; out is entirely zero. Decode out
 * initially NULL. Example: encode(allocator,saved,&bytes);
 * decode(allocator,bytes.bytes,&copy); then destroy graphs/data owners.
 * Decode does not execute launch commands. */
gty_status gty_workspace_encode(stl_allocator allocator,const gty_workspace *workspace,gty_owned_bytes *out);
gty_status gty_workspace_decode(stl_allocator allocator, vstr bytes, gty_workspace **out);
#endif
