#include <cleartty/window_tabs.h>
#include <tinytest.h>
#include <string.h>

suite("portable ordered window tab state") {
    static cleartty_window_tabs state;
    before_each() { check_equal(cleartty_window_tabs_init(&state, 0u, 0u, 1u), CLEARTTY_OK); }
    it("appends with explicit capacity and never recycles a removed ID") {
        uint32_t id = 99u; size_t index;
        check_equal(cleartty_window_tabs_neighbor(&state, false, &index), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_window_tabs_append(&state, 2u, &id), CLEARTTY_OK); check_equal(id, 1u);
        check_equal(state.count, (size_t)1u); check_equal(state.selected, (size_t)0u);
        check_equal(cleartty_window_tabs_append(&state, 2u, &id), CLEARTTY_OK); check_equal(id, 2u);
        check_equal(state.selected, (size_t)1u);
        cleartty_window_tabs saved = state; id = 99u;
        check_equal(cleartty_window_tabs_append(&state, 2u, &id), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(id, 99u); check_equal(memcmp(&state, &saved, sizeof(state)), 0);
        check_equal(cleartty_window_tabs_remove(&state, 1u), CLEARTTY_OK);
        check_equal(state.selected, (size_t)0u);
        check_equal(cleartty_window_tabs_append(&state, 2u, &id), CLEARTTY_OK); check_equal(id, 3u);
        check_equal(cleartty_window_tabs_remove(&state, 0u), CLEARTTY_OK);
        check_equal(cleartty_window_tabs_remove(&state, 0u), CLEARTTY_OK);
        check_equal(state.count, (size_t)0u); check_equal(state.selected, (size_t)0u); check_equal(state.next_id, 4u);
        check_equal(cleartty_window_tabs_append(&state, 32u, &id), CLEARTTY_OK); check_equal(id, 4u);
        check_equal(cleartty_window_tabs_init(&state, 20u, 19u, 100u), CLEARTTY_OK);
        check_equal(cleartty_window_tabs_append(&state, 32u, &id), CLEARTTY_OK); check_equal(id, 100u);
        check_equal(state.count, (size_t)21u); check_equal(state.selected, (size_t)20u);
    }
    it("tracks selected identity across every move through seventeen ordered slots") {
        for (size_t count = 1u; count <= 17u; ++count) for (size_t selected = 0u; selected < count; ++selected)
            for (size_t from = 0u; from < count; ++from) for (size_t to = 0u; to < count; ++to) {
                check_equal(cleartty_window_tabs_init(&state, count, selected, 99u), CLEARTTY_OK);
                size_t order[17], read = 0u;
                for (size_t i = 0u; i < count; ++i) {
                    if (i == to) order[i] = from;
                    else { if (read == from) ++read; order[i] = read++; }
                }
                check_equal(cleartty_window_tabs_reorder(&state, from, to), CLEARTTY_OK);
                check_equal(order[state.selected], selected);
                check_equal(state.count, count); check_equal(state.next_id, 99u);
            }
    }
    it("retains hidden selection or chooses its neighbour for every removal position") {
        for (size_t count = 1u; count <= 17u; ++count) for (size_t selected = 0u; selected < count; ++selected)
            for (size_t removed = 0u; removed < count; ++removed) {
                check_equal(cleartty_window_tabs_init(&state, count, selected, 99u), CLEARTTY_OK);
                size_t expected = selected;
                if (selected == removed && count > 1u) expected = selected+1u < count ? selected+1u : selected-1u;
                check_equal(cleartty_window_tabs_remove(&state, removed), CLEARTTY_OK);
                check_equal(state.count, count-1u); check_equal(state.next_id, 99u);
                if (count == 1u) check_equal(state.selected, (size_t)0u);
                else {
                    size_t at = 0u;
                    for (size_t original = 0u; original < count; ++original) if (original != removed) {
                        if (at == state.selected) check_equal(original, expected);
                        ++at;
                    }
                }
            }
    }
    it("wraps cycling and rejects ID exhaustion without size arithmetic overflow") {
        size_t next = SIZE_MAX; uint32_t id = 99u;
        check_equal(cleartty_window_tabs_init(&state, 3u, 0u, 4u), CLEARTTY_OK);
        check_equal(cleartty_window_tabs_neighbor(&state, true, &next), CLEARTTY_OK); check_equal(next, (size_t)2u);
        check_equal(cleartty_window_tabs_select(&state, 2u), CLEARTTY_OK);
        check_equal(cleartty_window_tabs_neighbor(&state, false, &next), CLEARTTY_OK); check_equal(next, (size_t)0u);
        check_equal(cleartty_window_tabs_init(&state, (size_t)UINT32_MAX-2u, (size_t)UINT32_MAX-3u, UINT32_MAX-1u), CLEARTTY_OK);
        check_equal(cleartty_window_tabs_append(&state, SIZE_MAX, &id), CLEARTTY_OK); check_equal(id, UINT32_MAX-1u);
        check_equal(state.next_id, UINT32_MAX);
        check_equal(cleartty_window_tabs_neighbor(&state, false, &next), CLEARTTY_OK); check_equal(next, (size_t)0u);
        check_equal(cleartty_window_tabs_neighbor(&state, true, &next), CLEARTTY_OK); check_equal(next, (size_t)UINT32_MAX-3u);
        cleartty_window_tabs saved = state; id = 99u;
        check_equal(cleartty_window_tabs_append(&state, SIZE_MAX, &id), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(id, 99u); check_equal(memcmp(&state, &saved, sizeof(state)), 0);
    }
    it("rejects malformed state and commands without changing values or outputs") {
        const cleartty_window_tabs invalid[] = {{0u, 0u, 0u}, {0u, 1u, 1u}, {2u, 0u, 2u}, {2u, 2u, 3u}, {SIZE_MAX, 0u, UINT32_MAX}};
        for (size_t i = 0u; i < sizeof(invalid)/sizeof(*invalid); ++i) {
            state = invalid[i]; uint32_t id = 99u; size_t next = 99u;
            check_equal(cleartty_window_tabs_validate(&state), CLEARTTY_INVALID_DATA);
            check_equal(cleartty_window_tabs_append(&state, SIZE_MAX, &id), CLEARTTY_INVALID_DATA); check_equal(id, 99u);
            check_equal(cleartty_window_tabs_select(&state, 0u), CLEARTTY_INVALID_DATA);
            check_equal(cleartty_window_tabs_remove(&state, 0u), CLEARTTY_INVALID_DATA);
            check_equal(cleartty_window_tabs_reorder(&state, 0u, 0u), CLEARTTY_INVALID_DATA);
            check_equal(cleartty_window_tabs_neighbor(&state, true, &next), CLEARTTY_INVALID_DATA); check_equal(next, (size_t)99u);
            check_equal(memcmp(&state, &invalid[i], sizeof(state)), 0);
        }
        check_equal(cleartty_window_tabs_init(&state, 2u, 0u, 3u), CLEARTTY_OK); cleartty_window_tabs saved = state;
        uint32_t id = 99u;
        check_equal(cleartty_window_tabs_init(&state, 2u, 2u, 3u), CLEARTTY_INVALID_DATA);
        check_equal(cleartty_window_tabs_append(&state, 0u, &id), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_window_tabs_select(&state, SIZE_MAX), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_window_tabs_remove(&state, SIZE_MAX), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_window_tabs_reorder(&state, 0u, 2u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(memcmp(&state, &saved, sizeof(state)), 0);
    }
}
