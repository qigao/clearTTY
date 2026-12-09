#include <cleartty/tab_topology.h>
#include <stddef.h>

static unsigned pane_count(uint32_t mask) {
    unsigned count = 0u;
    for (; mask != 0u; mask >>= 1u) count += mask & 1u;
    return count;
}
cleartty_status cleartty_tab_topology_validate(const cleartty_tab_topology *state, uint32_t *mask) {
    if (state == NULL || mask == NULL) return CLEARTTY_INVALID_ARGUMENT;
    uint32_t occupied = 0u;
    cleartty_status status = cleartty_split_validate(&state->split, &occupied);
    if (status != CLEARTTY_OK) return status;
    if (state->focused_pane >= CLEARTTY_SPLIT_MAX_PANES || (occupied & (UINT32_C(1) << state->focused_pane)) == 0u ||
        (state->zoomed && pane_count(occupied) == 1u)) return CLEARTTY_INVALID_DATA;
    *mask = occupied; return CLEARTTY_OK;
}
cleartty_status cleartty_tab_topology_init(cleartty_tab_topology *state, uint32_t pane) {
    if (state == NULL || pane >= CLEARTTY_SPLIT_MAX_PANES) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_tab_topology value = {.focused_pane = pane};
    cleartty_status status = cleartty_split_init(&value.split, (uint8_t)pane);
    if (status == CLEARTTY_OK) *state = value;
    return status;
}
cleartty_status cleartty_tab_topology_restore(const cleartty_split_layout *split, uint32_t focused, bool zoomed, cleartty_tab_topology *out) {
    if (split == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_tab_topology value = {.split = *split, .focused_pane = focused, .zoomed = zoomed}; uint32_t mask;
    cleartty_status status = cleartty_tab_topology_validate(&value, &mask);
    if (status == CLEARTTY_OK) *out = value;
    return status;
}
cleartty_status cleartty_tab_topology_focus(cleartty_tab_topology *state, uint32_t pane) {
    uint32_t mask;
    cleartty_status status = cleartty_tab_topology_validate(state, &mask);
    if (status != CLEARTTY_OK) return status;
    if (pane >= CLEARTTY_SPLIT_MAX_PANES || (mask & (UINT32_C(1) << pane)) == 0u) return CLEARTTY_INVALID_ARGUMENT;
    state->focused_pane = pane; return CLEARTTY_OK;
}
cleartty_status cleartty_tab_topology_split(cleartty_tab_topology *state, uint32_t added, bool vertical) {
    uint32_t mask; cleartty_status status = cleartty_tab_topology_validate(state, &mask);
    if (status != CLEARTTY_OK) return status;
    if (added >= CLEARTTY_SPLIT_MAX_PANES || (mask & (UINT32_C(1) << added)) != 0u) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_tab_topology value = *state;
    status = cleartty_split_add(&value.split, (uint8_t)value.focused_pane, (uint8_t)added, vertical);
    if (status == CLEARTTY_OK) { value.focused_pane = added; value.zoomed = false; *state = value; }
    return status;
}
cleartty_status cleartty_tab_topology_remove(cleartty_tab_topology *state, uint32_t pane) {
    uint32_t mask; cleartty_status status = cleartty_tab_topology_validate(state, &mask);
    if (status != CLEARTTY_OK) return status;
    if (pane >= CLEARTTY_SPLIT_MAX_PANES || (mask & (UINT32_C(1) << pane)) == 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (pane_count(mask) == 1u) return CLEARTTY_INVALID_STATE;
    cleartty_tab_topology value = *state;
    status = cleartty_split_remove(&value.split, (uint8_t)pane);
    if (status != CLEARTTY_OK) return status;
    mask &= ~(UINT32_C(1) << pane);
    if (value.focused_pane == pane) {
        for (uint32_t i = 0u; i < CLEARTTY_SPLIT_MAX_PANES; ++i) if ((mask & (UINT32_C(1) << i)) != 0u) { value.focused_pane = i; break; }
        value.zoomed = false;
    }
    if (pane_count(mask) == 1u) value.zoomed = false;
    *state = value; return CLEARTTY_OK;
}
cleartty_status cleartty_tab_topology_toggle_zoom(cleartty_tab_topology *state) {
    uint32_t mask; cleartty_status status = cleartty_tab_topology_validate(state, &mask);
    if (status != CLEARTTY_OK) return status;
    if (pane_count(mask) <= 1u) return CLEARTTY_INVALID_STATE;
    state->zoomed = !state->zoomed; return CLEARTTY_OK;
}
cleartty_status cleartty_tab_topology_project(const cleartty_tab_topology *state, uint32_t cols, uint32_t rows, bool full, cleartty_tab_projection *out) {
    if (out == NULL || cols == 0u || rows == 0u || cols > 4096u || rows > 4096u) return CLEARTTY_INVALID_ARGUMENT;
    uint32_t mask, minimum_cols, minimum_rows; cleartty_status status = cleartty_tab_topology_validate(state, &mask);
    if (status != CLEARTTY_OK) return status;
    status = cleartty_split_minimum(&state->split, &minimum_cols, &minimum_rows);
    if (status != CLEARTTY_OK) return status;
    cleartty_tab_projection value = {.cols = cols < minimum_cols ? minimum_cols : cols, .rows = rows < minimum_rows ? minimum_rows : rows};
    status = cleartty_split_arrange(&state->split, value.cols, value.rows, value.panes, &value.count);
    if (status != CLEARTTY_OK) return status;
    bool found = false;
    for (uint32_t i = 0u; i < value.count; ++i) if (value.panes[i].pane == state->focused_pane) { value.focused = i; found = true; }
    if (!found) return CLEARTTY_INVALID_STATE;
    if (!full && state->zoomed) value = (cleartty_tab_projection){.cols = cols, .rows = rows, .count = 1u,
        .panes = {{0u, 0u, cols, rows, (uint8_t)state->focused_pane}}};
    *out = value; return CLEARTTY_OK;
}
cleartty_status cleartty_tab_topology_neighbor(const cleartty_tab_topology *state, bool backwards, uint32_t *pane) {
    if (pane == NULL) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_tab_projection order;
    cleartty_status status = cleartty_tab_topology_project(state, 1u, 1u, true, &order);
    if (status == CLEARTTY_OK) *pane = order.panes[(order.focused + (backwards ? order.count-1u : 1u)) % order.count].pane;
    return status;
}
cleartty_status cleartty_tab_topology_direction(const cleartty_tab_topology *state, uint32_t cols, uint32_t rows,
                                     bool vertical, bool positive, uint32_t *pane) {
    if (pane == NULL) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_tab_projection view;
    cleartty_status status = cleartty_tab_topology_project(state, cols, rows, true, &view);
    if (status != CLEARTTY_OK) return status;
    const cleartty_pane_rect from = view.panes[view.focused];
    const uint32_t start = vertical ? from.col : from.row;
    const uint32_t end = start + (vertical ? from.cols : from.rows);
    const uint32_t across = vertical ? from.row : from.col;
    const uint32_t across_end = across + (vertical ? from.rows : from.cols);
    uint32_t selected = from.pane, best_gap = UINT32_MAX, best_overlap = 0u, best_center = UINT32_MAX;
    for (uint32_t i = 0u; i < view.count; ++i) {
        const cleartty_pane_rect to = view.panes[i];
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
    *pane = selected; return CLEARTTY_OK;
}
cleartty_status cleartty_tab_topology_geometry(cleartty_tab_topology *state, const cleartty_split_layout *split) {
    if (split == NULL) return CLEARTTY_INVALID_ARGUMENT;
    uint32_t before, after; cleartty_status status = cleartty_tab_topology_validate(state, &before);
    if (status != CLEARTTY_OK) return status;
    status = cleartty_split_validate(split, &after);
    if (status != CLEARTTY_OK) return status;
    if (before != after) return CLEARTTY_INVALID_DATA;
    state->split = *split; return CLEARTTY_OK;
}
cleartty_status cleartty_tab_topology_resize(cleartty_tab_topology *state, uint32_t cols, uint32_t rows, bool vertical, bool positive, bool *changed) {
    if (changed == NULL) return CLEARTTY_INVALID_ARGUMENT;
    uint32_t mask; cleartty_status status = cleartty_tab_topology_validate(state, &mask);
    if (status != CLEARTTY_OK) return status;
    if (state->zoomed || pane_count(mask) <= 1u) return CLEARTTY_INVALID_STATE;
    uint8_t node; status = cleartty_split_ancestor(&state->split, (uint8_t)state->focused_pane, vertical, &node);
    if (status != CLEARTTY_OK) return status;
    cleartty_split_divider dividers[CLEARTTY_SPLIT_MAX_PANES-1u]; uint32_t count, i;
    status = cleartty_split_dividers(&state->split, cols, rows, dividers, &count);
    if (status != CLEARTTY_OK) return status;
    for (i = 0u; i < count; ++i) if (dividers[i].node == node) break;
    if (i == count) return CLEARTTY_INVALID_STATE;
    uint32_t step = (vertical ? dividers[i].bounds.cols : dividers[i].bounds.rows) / 20u;
    if (step == 0u) step = 1u;
    cleartty_tab_topology value = *state; bool moved;
    status = cleartty_split_resize(&value.split, cols, rows, node, (int32_t)dividers[i].position + (positive ? (int32_t)step : -(int32_t)step), &moved);
    if (status == CLEARTTY_OK) { if (moved) *state = value; *changed = moved; }
    return status;
}
cleartty_status cleartty_tab_topology_equalize(cleartty_tab_topology *state) {
    uint32_t mask; cleartty_status status = cleartty_tab_topology_validate(state, &mask);
    if (status != CLEARTTY_OK) return status;
    if (state->zoomed) return CLEARTTY_INVALID_STATE;
    cleartty_tab_topology value = *state;
    status = cleartty_split_equalize(&value.split);
    if (status == CLEARTTY_OK) *state = value;
    return status;
}
