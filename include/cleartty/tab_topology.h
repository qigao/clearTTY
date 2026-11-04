#ifndef CLEARTTY_TAB_TOPOLOGY_H
#define CLEARTTY_TAB_TOPOLOGY_H
#include <cleartty/split_layout.h>

/* One controller-owned value. Native slot bindings are separate owners; this
 * record contains no session handles, pointers, allocations or native state. */
typedef struct gty_tab_topology {
    gty_split_layout split;
    uint32_t focused_pane;
    bool zoomed;
} gty_tab_topology;
typedef struct gty_tab_projection {
    uint32_t cols, rows, count, focused;
    gty_pane_rect panes[GTY_SPLIT_MAX_PANES];
} gty_tab_projection;

/* Sole controller excludes concurrent mutation. Every failure leaves state and
 * outputs unchanged. Source values may alias destinations. No IO/allocation.
 * validate returns occupied-slot bits; malformed focus/zoom is INVALID_DATA.
 * init admits one slot0..31; restore admits the complete graph before adoption.
 * Native consumers must establish one independent session per occupied slot. */
gty_status gty_tab_topology_validate(const gty_tab_topology *state, uint32_t *mask);
gty_status gty_tab_topology_init(gty_tab_topology *state, uint32_t pane);
gty_status gty_tab_topology_restore(const gty_split_layout *split, uint32_t focused, bool zoomed, gty_tab_topology *out);
gty_status gty_tab_topology_focus(gty_tab_topology *state, uint32_t pane);
/* Split focuses added and unzooms. Remove of the focused slot selects the
 * lowest surviving slot and unzooms; a sole survivor always unzooms.
 * Removing the last pane returns INVALID_STATE so its owner can close the tab. */
gty_status gty_tab_topology_split(gty_tab_topology *state, uint32_t added, bool vertical);
gty_status gty_tab_topology_remove(gty_tab_topology *state, uint32_t pane);
gty_status gty_tab_topology_toggle_zoom(gty_tab_topology *state);
/* Full visual order, including hidden panes; one pane returns its own slot. */
gty_status gty_tab_topology_neighbor(const gty_tab_topology *state, bool backwards, uint32_t *pane);
/* Spatial neighbor in the full geometry, including while zoomed. vertical is
 * left/right, positive is right/down. Candidates must overlap on the other
 * axis; choose smallest gap, largest overlap, closest center, then lowest ID.
 * No neighbor returns the focused slot. O(panes), no allocation; errors leave
 * output unchanged. Uses project's1..4096 grid admission. */
gty_status gty_tab_topology_direction(const gty_tab_topology *state, uint32_t cols, uint32_t rows,
                                     bool vertical, bool positive, uint32_t *pane);
/* Expand a too-small grid to split minima. full ignores zoom for navigation;
 * otherwise a zoomed projection has the requested size and one focused pane.
 * Dimensions follow split_arrange's1..4096 contract. No renderer cell policy. */
gty_status gty_tab_topology_project(const gty_tab_topology *state, uint32_t cols, uint32_t rows, bool full, gty_tab_projection *out);
/* Adopt geometry only with the same occupied slot set. Focus/zoom are retained. */
gty_status gty_tab_topology_geometry(gty_tab_topology *state, const gty_split_layout *split);
/* Nearest ancestor on the requested axis, by5% of its extent (at least1 cell).
 * No ancestor, one pane or zoom returns INVALID_STATE; no movement sets false. */
gty_status gty_tab_topology_resize(gty_tab_topology *state, uint32_t cols, uint32_t rows, bool vertical, bool positive, bool *changed);
gty_status gty_tab_topology_equalize(gty_tab_topology *state);
#endif
