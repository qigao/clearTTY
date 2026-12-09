#ifndef CLEARTTY_TAB_TOPOLOGY_H
#define CLEARTTY_TAB_TOPOLOGY_H
#include <cleartty/split_layout.h>

/* One controller-owned value. Native slot bindings are separate owners; this
 * record contains no session handles, pointers, allocations or native state. */
typedef struct cleartty_tab_topology {
    cleartty_split_layout split;
    uint32_t focused_pane;
    bool zoomed;
} cleartty_tab_topology;
typedef struct cleartty_tab_projection {
    uint32_t cols, rows, count, focused;
    cleartty_pane_rect panes[CLEARTTY_SPLIT_MAX_PANES];
} cleartty_tab_projection;

/* Sole controller excludes concurrent mutation. Every failure leaves state and
 * outputs unchanged. Source values may alias destinations. No IO/allocation.
 * validate returns occupied-slot bits; malformed focus/zoom is INVALID_DATA.
 * init admits one slot0..31; restore admits the complete graph before adoption.
 * Native consumers must establish one independent session per occupied slot. */
cleartty_status cleartty_tab_topology_validate(const cleartty_tab_topology *state, uint32_t *mask);
cleartty_status cleartty_tab_topology_init(cleartty_tab_topology *state, uint32_t pane);
cleartty_status cleartty_tab_topology_restore(const cleartty_split_layout *split, uint32_t focused, bool zoomed, cleartty_tab_topology *out);
cleartty_status cleartty_tab_topology_focus(cleartty_tab_topology *state, uint32_t pane);
/* Split focuses added and unzooms. Remove of the focused slot selects the
 * lowest surviving slot and unzooms; a sole survivor always unzooms.
 * Removing the last pane returns INVALID_STATE so its owner can close the tab. */
cleartty_status cleartty_tab_topology_split(cleartty_tab_topology *state, uint32_t added, bool vertical);
cleartty_status cleartty_tab_topology_remove(cleartty_tab_topology *state, uint32_t pane);
cleartty_status cleartty_tab_topology_toggle_zoom(cleartty_tab_topology *state);
/* Full visual order, including hidden panes; one pane returns its own slot. */
cleartty_status cleartty_tab_topology_neighbor(const cleartty_tab_topology *state, bool backwards, uint32_t *pane);
/* Spatial neighbor in the full geometry, including while zoomed. vertical is
 * left/right, positive is right/down. Candidates must overlap on the other
 * axis; choose smallest gap, largest overlap, closest center, then lowest ID.
 * No neighbor returns the focused slot. O(panes), no allocation; errors leave
 * output unchanged. Uses project's1..4096 grid admission. */
cleartty_status cleartty_tab_topology_direction(const cleartty_tab_topology *state, uint32_t cols, uint32_t rows,
                                     bool vertical, bool positive, uint32_t *pane);
/* Expand a too-small grid to split minima. full ignores zoom for navigation;
 * otherwise a zoomed projection has the requested size and one focused pane.
 * Dimensions follow split_arrange's1..4096 contract. No renderer cell policy. */
cleartty_status cleartty_tab_topology_project(const cleartty_tab_topology *state, uint32_t cols, uint32_t rows, bool full, cleartty_tab_projection *out);
/* Adopt geometry only with the same occupied slot set. Focus/zoom are retained. */
cleartty_status cleartty_tab_topology_geometry(cleartty_tab_topology *state, const cleartty_split_layout *split);
/* Nearest ancestor on the requested axis, by5% of its extent (at least1 cell).
 * No ancestor, one pane or zoom returns INVALID_STATE; no movement sets false. */
cleartty_status cleartty_tab_topology_resize(cleartty_tab_topology *state, uint32_t cols, uint32_t rows, bool vertical, bool positive, bool *changed);
cleartty_status cleartty_tab_topology_equalize(cleartty_tab_topology *state);
#endif
