#include <cleartty/tab_topology.h>
#include <stddef.h>

static unsigned pane_count(uint32_t mask) {
    unsigned count = 0u;
    for (; mask != 0u; mask >>= 1u) count += mask & 1u;
    return count;
}
gty_status gty_tab_topology_validate(const gty_tab_topology *state, uint32_t *mask) {
    if (state == NULL || mask == NULL) return GTY_INVALID_ARGUMENT;
    uint32_t occupied = 0u;
    gty_status status = gty_split_validate(&state->split, &occupied);
    if (status != GTY_OK) return status;
    if (state->focused_pane >= GTY_SPLIT_MAX_PANES || (occupied & (UINT32_C(1) << state->focused_pane)) == 0u ||
        (state->zoomed && pane_count(occupied) == 1u)) return GTY_INVALID_DATA;
    *mask = occupied; return GTY_OK;
}
gty_status gty_tab_topology_init(gty_tab_topology *state, uint32_t pane) {
    if (state == NULL || pane >= GTY_SPLIT_MAX_PANES) return GTY_INVALID_ARGUMENT;
    gty_tab_topology value = {.focused_pane = pane};
    gty_status status = gty_split_init(&value.split, (uint8_t)pane);
    if (status == GTY_OK) *state = value;
    return status;
}
gty_status gty_tab_topology_restore(const gty_split_layout *split, uint32_t focused, bool zoomed, gty_tab_topology *out) {
    if (split == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    gty_tab_topology value = {.split = *split, .focused_pane = focused, .zoomed = zoomed}; uint32_t mask;
    gty_status status = gty_tab_topology_validate(&value, &mask);
    if (status == GTY_OK) *out = value;
    return status;
}
gty_status gty_tab_topology_focus(gty_tab_topology *state, uint32_t pane) {
    uint32_t mask;
    gty_status status = gty_tab_topology_validate(state, &mask);
    if (status != GTY_OK) return status;
    if (pane >= GTY_SPLIT_MAX_PANES || (mask & (UINT32_C(1) << pane)) == 0u) return GTY_INVALID_ARGUMENT;
    state->focused_pane = pane; return GTY_OK;
}
gty_status gty_tab_topology_split(gty_tab_topology *state, uint32_t added, bool vertical) {
    uint32_t mask; gty_status status = gty_tab_topology_validate(state, &mask);
    if (status != GTY_OK) return status;
    if (added >= GTY_SPLIT_MAX_PANES || (mask & (UINT32_C(1) << added)) != 0u) return GTY_INVALID_ARGUMENT;
    gty_tab_topology value = *state;
    status = gty_split_add(&value.split, (uint8_t)value.focused_pane, (uint8_t)added, vertical);
    if (status == GTY_OK) { value.focused_pane = added; value.zoomed = false; *state = value; }
    return status;
}
gty_status gty_tab_topology_remove(gty_tab_topology *state, uint32_t pane) {
    uint32_t mask; gty_status status = gty_tab_topology_validate(state, &mask);
    if (status != GTY_OK) return status;
    if (pane >= GTY_SPLIT_MAX_PANES || (mask & (UINT32_C(1) << pane)) == 0u) return GTY_INVALID_ARGUMENT;
    if (pane_count(mask) == 1u) return GTY_INVALID_STATE;
    gty_tab_topology value = *state;
    status = gty_split_remove(&value.split, (uint8_t)pane);
    if (status != GTY_OK) return status;
    mask &= ~(UINT32_C(1) << pane);
    if (value.focused_pane == pane) {
        for (uint32_t i = 0u; i < GTY_SPLIT_MAX_PANES; ++i) if ((mask & (UINT32_C(1) << i)) != 0u) { value.focused_pane = i; break; }
        value.zoomed = false;
    }
    if (pane_count(mask) == 1u) value.zoomed = false;
    *state = value; return GTY_OK;
}
gty_status gty_tab_topology_toggle_zoom(gty_tab_topology *state) {
    uint32_t mask; gty_status status = gty_tab_topology_validate(state, &mask);
    if (status != GTY_OK) return status;
    if (pane_count(mask) <= 1u) return GTY_INVALID_STATE;
    state->zoomed = !state->zoomed; return GTY_OK;
}
gty_status gty_tab_topology_project(const gty_tab_topology *state, uint32_t cols, uint32_t rows, bool full, gty_tab_projection *out) {
    if (out == NULL || cols == 0u || rows == 0u || cols > 4096u || rows > 4096u) return GTY_INVALID_ARGUMENT;
    uint32_t mask, minimum_cols, minimum_rows; gty_status status = gty_tab_topology_validate(state, &mask);
    if (status != GTY_OK) return status;
    status = gty_split_minimum(&state->split, &minimum_cols, &minimum_rows);
    if (status != GTY_OK) return status;
    gty_tab_projection value = {.cols = cols < minimum_cols ? minimum_cols : cols, .rows = rows < minimum_rows ? minimum_rows : rows};
    status = gty_split_arrange(&state->split, value.cols, value.rows, value.panes, &value.count);
    if (status != GTY_OK) return status;
    bool found = false;
    for (uint32_t i = 0u; i < value.count; ++i) if (value.panes[i].pane == state->focused_pane) { value.focused = i; found = true; }
    if (!found) return GTY_INVALID_STATE;
    if (!full && state->zoomed) value = (gty_tab_projection){.cols = cols, .rows = rows, .count = 1u,
        .panes = {{0u, 0u, cols, rows, (uint8_t)state->focused_pane}}};
    *out = value; return GTY_OK;
}
gty_status gty_tab_topology_neighbor(const gty_tab_topology *state, bool backwards, uint32_t *pane) {
    if (pane == NULL) return GTY_INVALID_ARGUMENT;
    gty_tab_projection order;
    gty_status status = gty_tab_topology_project(state, 1u, 1u, true, &order);
    if (status == GTY_OK) *pane = order.panes[(order.focused + (backwards ? order.count-1u : 1u)) % order.count].pane;
    return status;
}
gty_status gty_tab_topology_direction(const gty_tab_topology *state, uint32_t cols, uint32_t rows,
                                     bool vertical, bool positive, uint32_t *pane) {
    if (pane == NULL) return GTY_INVALID_ARGUMENT;
    gty_tab_projection view;
    gty_status status = gty_tab_topology_project(state, cols, rows, true, &view);
    if (status != GTY_OK) return status;
    const gty_pane_rect from = view.panes[view.focused];
    const uint32_t start = vertical ? from.col : from.row;
    const uint32_t end = start + (vertical ? from.cols : from.rows);
    const uint32_t across = vertical ? from.row : from.col;
    const uint32_t across_end = across + (vertical ? from.rows : from.cols);
    uint32_t selected = from.pane, best_gap = UINT32_MAX, best_overlap = 0u, best_center = UINT32_MAX;
    for (uint32_t i = 0u; i < view.count; ++i) {
        const gty_pane_rect to = view.panes[i];
        const uint32_t to_start = vertical ? to.col : to.row;
        const uint32_t to_end = to_start + (vertical ? to.cols : to.rows);
        if (to.pane == from.pane || (positive ? to_start < end : to_end > start)) continue;
        const uint32_t other = vertical ? to.row : to.col;
        const uint32_t other_end = other + (vertical ? to.rows : to.cols);
        const uint32_t low = across > other ? across : other;
        const uint32_t high = across_end < other_end ? across_end : other_end;
        if (low >= high) continue;
        const uint32_t gap = positive ? to_start - end : start - to_end;
        const uint32_t overlap = high - low;
        const uint32_t a = across + across_end, b = other + other_end;
        const uint32_t center = a > b ? a-b : b-a;
        if (gap < best_gap || (gap == best_gap && (overlap > best_overlap ||
            (overlap == best_overlap && (center < best_center || (center == best_center && to.pane < selected)))))) {
            selected = to.pane; best_gap = gap; best_overlap = overlap; best_center = center;
        }
    }
    *pane = selected; return GTY_OK;
}
gty_status gty_tab_topology_geometry(gty_tab_topology *state, const gty_split_layout *split) {
    if (split == NULL) return GTY_INVALID_ARGUMENT;
    uint32_t before, after; gty_status status = gty_tab_topology_validate(state, &before);
    if (status != GTY_OK) return status;
    status = gty_split_validate(split, &after);
    if (status != GTY_OK) return status;
    if (before != after) return GTY_INVALID_DATA;
    state->split = *split; return GTY_OK;
}
gty_status gty_tab_topology_resize(gty_tab_topology *state, uint32_t cols, uint32_t rows, bool vertical, bool positive, bool *changed) {
    if (changed == NULL) return GTY_INVALID_ARGUMENT;
    uint32_t mask; gty_status status = gty_tab_topology_validate(state, &mask);
    if (status != GTY_OK) return status;
    if (state->zoomed || pane_count(mask) <= 1u) return GTY_INVALID_STATE;
    uint8_t node; status = gty_split_ancestor(&state->split, (uint8_t)state->focused_pane, vertical, &node);
    if (status != GTY_OK) return status;
    gty_split_divider dividers[GTY_SPLIT_MAX_PANES-1u]; uint32_t count, i;
    status = gty_split_dividers(&state->split, cols, rows, dividers, &count);
    if (status != GTY_OK) return status;
    for (i = 0u; i < count; ++i) if (dividers[i].node == node) break;
    if (i == count) return GTY_INVALID_STATE;
    uint32_t step = (vertical ? dividers[i].bounds.cols : dividers[i].bounds.rows) / 20u;
    if (step == 0u) step = 1u;
    gty_tab_topology value = *state; bool moved;
    status = gty_split_resize(&value.split, cols, rows, node, (int32_t)dividers[i].position + (positive ? (int32_t)step : -(int32_t)step), &moved);
    if (status == GTY_OK) { if (moved) *state = value; *changed = moved; }
    return status;
}
gty_status gty_tab_topology_equalize(gty_tab_topology *state) {
    uint32_t mask; gty_status status = gty_tab_topology_validate(state, &mask);
    if (status != GTY_OK) return status;
    if (state->zoomed) return GTY_INVALID_STATE;
    gty_tab_topology value = *state;
    status = gty_split_equalize(&value.split);
    if (status == GTY_OK) *state = value;
    return status;
}
