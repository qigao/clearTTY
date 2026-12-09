#ifndef CLEARTTY_WORKSPACE_H
#define CLEARTTY_WORKSPACE_H
#include <cleartty/config_source.h>
#include <cleartty/actions.h>
#include <cleartty/split_layout.h>
#include <cleartty/owned_bytes.h>

enum { CLEARTTY_WORKSPACE_MAX_BYTES = 256*1024*1024,
       CLEARTTY_WORKSPACE_MAX_METADATA_BYTES = 256*1024*1024,
       CLEARTTY_WORKSPACE_MAX_LAUNCH_BYTES = 131064, CLEARTTY_WORKSPACE_MAX_NAME_BYTES = 128,
       CLEARTTY_WORKSPACE_MAX_NAME_UNITS = 32 };
/* Immutable field storage uses Common byte owners; copies explicitly pass
 * CLEARTTY_WORKSPACE_MAX_BYTES. Text semantics remain with workspace validation. */
typedef struct cleartty_workspace_pane {
    bool present;
    uint32_t rows, cols;
    cleartty_owned_bytes transcript, directory; /* Independent owners; present panes require a nonempty startup directory. */
} cleartty_workspace_pane;
typedef struct cleartty_workspace_tab {
    cleartty_split_layout split;
    uint32_t focused_pane;
    bool zoomed;
    cleartty_owned_bytes name, profile, command, directory, title;
    cleartty_workspace_pane panes[CLEARTTY_SPLIT_MAX_PANES];
} cleartty_workspace_tab;
typedef struct cleartty_workspace_window {
    uint32_t rows, cols, active_tab, tab_count;
    int32_t x, y;
    uint32_t width, height;
    bool maximized, keybinds_explicit;
    cleartty_owned_bytes command, config_path, keybind_path;
    cleartty_config config; /* Immutable result of load/clone/replay; views borrow source.
                       * Source is the authority; only generation is encoded. */
    cleartty_config_source *source;
    cleartty_keybind_table keys;
    cleartty_workspace_tab *tabs;
    struct vec_alloc *_tabs_storage; /* Private backing owner, never copied/mutated. */
} cleartty_workspace_window;
/* One synchronous owner; never retain mutable runtime/TermIO views here.
 * Every nonempty data/source owner is unique. Dynamic extents own topology;
 * only window_count/tab_count slots and present panes may contain data.
 * Initialize with create, grow actual extents, populate owned copies, and destroy
 * even after failure. Never copy a live graph/window owning nested storage.
 * No runtime shell/image/parser/selection/IME handles are serialized. */
typedef struct cleartty_workspace {
    uint32_t window_count, active_window;
    cleartty_workspace_window *windows;
    struct cleartty_workspace_storage *_storage; /* Private allocator/backing owner. */
} cleartty_workspace;
/* Empty graph using an explicit copied allocator; callbacks/context
 * survive destroy and cannot reenter this owner. No allocator replacement on
 * failure. Metadata budget includes root, Vec backing/alignment and growth
 * overlap, not data/config-source payloads or process RSS. Source copies use
 * the original selected allocator outside that metadata budget. Validation/reflow scratch also
 * uses this allocator, under its own Screen bounds. out initially NULL.
 * INVALID_ARGUMENT for invalid allocator/output; OUT_OF_MEMORY/CAPACITY_EXCEEDED
 * propagate without publication. Example: create(alloc,&saved). */
cleartty_status cleartty_workspace_create(stl_allocator allocator, cleartty_workspace **out);
/* Explicit positive actual extents, never configured quota sizes. Grow only;
 * shrinking or malformed existing extent => INVALID_STATE. Invalid pointers/
 * zero count => INVALID_ARGUMENT; overflow/budget => CAPACITY_EXCEEDED. Failure
 * preserves graph/count/borrows. Success moves records and invalidates every
 * borrowed address in that parent's array. Nested data owners/handles survive.
 * Example: grow_windows(saved,2); grow_tabs(saved,0,10); populate owned copies. */
cleartty_status cleartty_workspace_grow_windows(cleartty_workspace *workspace, uint32_t count);
cleartty_status cleartty_workspace_grow_tabs(cleartty_workspace *workspace, uint32_t window, uint32_t count);
void cleartty_workspace_destroy(cleartty_workspace *workspace);
/* Same graph/config-view/key/launch/archive bounds as encode; no filesystem IO
 * or output mutation. Borrows the stable graph synchronously, allocating only
 * bounded transient archive validation storage. Example: validate before native
 * preparation; all child creation remains the native owner's responsibility. */
cleartty_status cleartty_workspace_validate(const cleartty_workspace *workspace);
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
cleartty_status cleartty_workspace_encode(stl_allocator allocator,const cleartty_workspace *workspace,cleartty_owned_bytes *out);
cleartty_status cleartty_workspace_decode(stl_allocator allocator, vstr bytes, cleartty_workspace **out);
#endif
