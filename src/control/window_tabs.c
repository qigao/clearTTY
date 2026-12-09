#include <cleartty/window_tabs.h>

cleartty_status cleartty_window_tabs_validate(const cleartty_window_tabs *state) {
    if (state == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (state->next_id == 0u || state->count >= state->next_id ||
        (state->count == 0u ? state->selected != 0u : state->selected >= state->count)) return CLEARTTY_INVALID_DATA;
    return CLEARTTY_OK;
}
cleartty_status cleartty_window_tabs_init(cleartty_window_tabs *out, size_t count, size_t selected, uint32_t next_id) {
    if (out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_window_tabs value = {count, selected, next_id};
    cleartty_status status = cleartty_window_tabs_validate(&value);
    if (status == CLEARTTY_OK) *out = value;
    return status;
}
cleartty_status cleartty_window_tabs_append(cleartty_window_tabs *state, size_t capacity, uint32_t *id) {
    if (id == NULL || capacity == 0u) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_status status = cleartty_window_tabs_validate(state);
    if (status != CLEARTTY_OK) return status;
    if (state->count >= capacity || state->next_id == UINT32_MAX) return CLEARTTY_CAPACITY_EXCEEDED;
    uint32_t added = state->next_id;
    state->selected = state->count++; ++state->next_id; *id = added;
    return CLEARTTY_OK;
}
cleartty_status cleartty_window_tabs_select(cleartty_window_tabs *state, size_t index) {
    cleartty_status status = cleartty_window_tabs_validate(state);
    if (status != CLEARTTY_OK) return status;
    if (index >= state->count) return CLEARTTY_INVALID_ARGUMENT;
    state->selected = index; return CLEARTTY_OK;
}
cleartty_status cleartty_window_tabs_remove(cleartty_window_tabs *state, size_t index) {
    cleartty_status status = cleartty_window_tabs_validate(state);
    if (status != CLEARTTY_OK) return status;
    if (index >= state->count) return CLEARTTY_INVALID_ARGUMENT;
    if (state->count == 1u) {
        state->count = state->selected = 0u; return CLEARTTY_OK;
    }
    size_t retained = state->selected;
    if (index == retained) retained = index+1u < state->count ? index+1u : index-1u;
    --state->count; state->selected = retained > index ? retained-1u : retained;
    return CLEARTTY_OK;
}
cleartty_status cleartty_window_tabs_reorder(cleartty_window_tabs *state, size_t from, size_t to) {
    cleartty_status status = cleartty_window_tabs_validate(state);
    if (status != CLEARTTY_OK) return status;
    if (from >= state->count || to >= state->count) return CLEARTTY_INVALID_ARGUMENT;
    if (state->selected == from) state->selected = to;
    else if (from < to && state->selected > from && state->selected <= to) --state->selected;
    else if (from > to && state->selected >= to && state->selected < from) ++state->selected;
    return CLEARTTY_OK;
}
cleartty_status cleartty_window_tabs_neighbor(const cleartty_window_tabs *state, bool backwards, size_t *index) {
    if (index == NULL) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_status status = cleartty_window_tabs_validate(state);
    if (status != CLEARTTY_OK) return status;
    if (state->count == 0u) return CLEARTTY_INVALID_STATE;
    *index = backwards ? (state->selected == 0u ? state->count-1u : state->selected-1u) :
        (state->selected+1u == state->count ? 0u : state->selected+1u);
    return CLEARTTY_OK;
}
