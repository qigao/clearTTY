#include <cleartty/tab_topology.h>
#include <tinytest.h>
#include <string.h>

suite("portable pane topology") {
    static gty_tab_topology state;
    before_each() { check_equal(gty_tab_topology_init(&state, 2u), GTY_OK); }

    it("uses sparse slot identity and full visual navigation while zoomed") {
        uint32_t mask, next; gty_tab_projection view;
        check_equal(gty_tab_topology_split(&state, 0u, true), GTY_OK);
        check_equal(gty_tab_topology_split(&state, 3u, false), GTY_OK);
        check_equal(gty_tab_topology_validate(&state, &mask), GTY_OK);
        check_equal(mask, 13u); check_equal(state.focused_pane, 3u);
        check_equal(gty_tab_topology_project(&state, 81u, 25u, true, &view), GTY_OK);
        check_equal(view.count, 3u); check_equal(view.focused, 2u);
        check_equal(view.panes[0].pane, (uint8_t)2u);
        check_equal(view.panes[1].pane, (uint8_t)0u);
        check_equal(view.panes[2].pane, (uint8_t)3u);
        check_equal(gty_tab_topology_toggle_zoom(&state), GTY_OK);
        check_equal(gty_tab_topology_project(&state, 1u, 1u, false, &view), GTY_OK);
        check_equal(view.count, 1u); check_equal(view.focused, 0u);
        check_equal(view.cols, 1u); check_equal(view.rows, 1u);
        check_equal(view.panes[0].pane, (uint8_t)3u);
        check_equal(gty_tab_topology_neighbor(&state, false, &next), GTY_OK); check_equal(next, 2u);
        check_equal(gty_tab_topology_neighbor(&state, true, &next), GTY_OK); check_equal(next, 0u);
        check_equal(gty_tab_topology_focus(&state, next), GTY_OK); check_true(state.zoomed);
        check_equal(gty_tab_topology_project(&state, 1u, 1u, true, &view), GTY_OK);
        check_equal(view.count, 3u); check_equal(view.cols, 3u); check_equal(view.rows, 3u);
        check_equal(view.focused, 1u);
        check_equal(gty_tab_topology_split(&state, 1u, true), GTY_OK);
        check_false(state.zoomed); check_equal(state.focused_pane, 1u);
    }

    it("closes hidden panes without losing focus and chooses the lowest survivor on focused close") {
        check_equal(gty_tab_topology_split(&state, 0u, true), GTY_OK);
        check_equal(gty_tab_topology_split(&state, 3u, false), GTY_OK);
        check_equal(gty_tab_topology_toggle_zoom(&state), GTY_OK);
        check_equal(gty_tab_topology_remove(&state, 0u), GTY_OK);
        check_true(state.zoomed); check_equal(state.focused_pane, 3u);
        check_equal(gty_tab_topology_remove(&state, 3u), GTY_OK);
        check_false(state.zoomed); check_equal(state.focused_pane, 2u);
        gty_tab_topology saved = state;
        check_equal(gty_tab_topology_remove(&state, 2u), GTY_INVALID_STATE);
        check_equal(memcmp(&state, &saved, sizeof(state)), 0);
        check_equal(gty_tab_topology_toggle_zoom(&state), GTY_INVALID_STATE);
        check_equal(gty_tab_topology_split(&state, 0u, true), GTY_OK);
        check_equal(gty_tab_topology_split(&state, 3u, false), GTY_OK);
        check_equal(gty_tab_topology_remove(&state, 3u), GTY_OK);
        check_equal(state.focused_pane, 0u);
    }

    it("resizes the nearest matching ancestor and preserves focus across geometry changes") {
        bool changed = false; uint8_t root, inner;
        check_equal(gty_tab_topology_split(&state, 0u, true), GTY_OK);
        check_equal(gty_tab_topology_split(&state, 3u, false), GTY_OK);
        check_equal(gty_split_ancestor(&state.split, 3u, true, &root), GTY_OK);
        check_equal(gty_split_ancestor(&state.split, 3u, false, &inner), GTY_OK);
        check_equal(gty_tab_topology_resize(&state, 81u, 41u, false, true, &changed), GTY_OK);
        check_true(changed); check_equal(state.split.nodes[root].ratio, (uint16_t)5000u);
        check_equal(state.split.nodes[inner].ratio, (uint16_t)5500u);
        check_equal(gty_tab_topology_resize(&state, 81u, 41u, true, false, &changed), GTY_OK);
        check_true(changed); check_equal(state.split.nodes[root].ratio, (uint16_t)4500u);
        check_equal(gty_tab_topology_equalize(&state), GTY_OK);
        check_equal(state.split.nodes[root].ratio, (uint16_t)5000u);
        check_equal(state.split.nodes[inner].ratio, (uint16_t)5000u);
        gty_split_layout geometry = state.split;
        check_equal(gty_split_set_ratio(&geometry, root, 6000u), GTY_OK);
        check_equal(gty_tab_topology_toggle_zoom(&state), GTY_OK);
        check_equal(gty_tab_topology_geometry(&state, &geometry), GTY_OK);
        check_equal(state.focused_pane, 3u); check_true(state.zoomed);
        gty_tab_topology saved = state;
        changed = true;
        check_equal(gty_tab_topology_resize(&state, 81u, 41u, true, true, &changed), GTY_INVALID_STATE);
        check_true(changed);
        check_equal(gty_tab_topology_equalize(&state), GTY_INVALID_STATE);
        check_equal(memcmp(&state, &saved, sizeof(state)), 0);
        check_equal(gty_tab_topology_restore(&state.split, 0u, true, &state), GTY_OK);
        check_equal(state.focused_pane, 0u); check_true(state.zoomed);
    }

    it("rejects invalid commands without changing state or outputs") {
        gty_tab_topology saved = state; gty_tab_projection view, original;
        memset(&view, 0x5a, sizeof(view)); original = view;
        uint32_t next = 99u; bool changed = true;
        check_equal(gty_tab_topology_init(&state, GTY_SPLIT_MAX_PANES), GTY_INVALID_ARGUMENT);
        check_equal(gty_tab_topology_focus(&state, 0u), GTY_INVALID_ARGUMENT);
        check_equal(gty_tab_topology_split(&state, 2u, true), GTY_INVALID_ARGUMENT);
        check_equal(gty_tab_topology_remove(&state, GTY_SPLIT_MAX_PANES), GTY_INVALID_ARGUMENT);
        check_equal(gty_tab_topology_restore(&state.split, 2u, true, &state), GTY_INVALID_DATA);
        check_equal(gty_tab_topology_restore(&state.split, 0u, false, &state), GTY_INVALID_DATA);
        gty_split_layout other; check_equal(gty_split_init(&other, 0u), GTY_OK);
        check_equal(gty_tab_topology_geometry(&state, &other), GTY_INVALID_DATA);
        check_equal(gty_tab_topology_project(&state, 0u, 24u, false, &view), GTY_INVALID_ARGUMENT);
        check_equal(gty_tab_topology_project(&state, 4097u, 24u, false, &view), GTY_INVALID_ARGUMENT);
        check_equal(memcmp(&view, &original, sizeof(view)), 0);
        check_equal(gty_tab_topology_resize(&state, 81u, 25u, true, true, &changed), GTY_INVALID_STATE);
        check_true(changed); check_equal(memcmp(&state, &saved, sizeof(state)), 0);
        check_equal(gty_tab_topology_neighbor(&state, false, &next), GTY_OK); check_equal(next, 2u);
        check_equal(gty_tab_topology_split(&state, 0u, true), GTY_OK);
        saved = state;
        check_equal(gty_tab_topology_resize(&state, 81u, 25u, false, true, &changed), GTY_INVALID_STATE);
        check_true(changed); check_equal(memcmp(&state, &saved, sizeof(state)), 0);
    }

    it("selects spatial neighbors by geometry across uneven nested splits and zoom") {
        /* slot2 spans the left side; slots0/3 occupy upper/lower right. */
        check_equal(gty_tab_topology_split(&state, 0u, true), GTY_OK);
        check_equal(gty_tab_topology_split(&state, 3u, false), GTY_OK);
        uint32_t pane = 99u;
        check_equal(gty_tab_topology_direction(&state, 81u, 25u, true, false, &pane), GTY_OK); check_equal(pane, 2u);
        check_equal(gty_tab_topology_direction(&state, 81u, 25u, false, false, &pane), GTY_OK); check_equal(pane, 0u);
        check_equal(gty_tab_topology_direction(&state, 81u, 25u, true, true, &pane), GTY_OK); check_equal(pane, 3u);
        check_equal(gty_tab_topology_focus(&state, 2u), GTY_OK);
        /* Equal overlap/center resolves to the lower slot ID. */
        check_equal(gty_tab_topology_direction(&state, 81u, 25u, true, true, &pane), GTY_OK); check_equal(pane, 0u);
        uint8_t node;
        check_equal(gty_split_ancestor(&state.split, 3u, false, &node), GTY_OK);
        check_equal(gty_split_set_ratio(&state.split, node, 3000u), GTY_OK);
        check_equal(gty_tab_topology_toggle_zoom(&state), GTY_OK);
        check_equal(gty_tab_topology_direction(&state, 81u, 25u, true, true, &pane), GTY_OK); check_equal(pane, 3u);
        check_equal(gty_tab_topology_focus(&state, pane), GTY_OK); check_true(state.zoomed);
        const gty_tab_topology saved = state; pane = 99u;
        check_equal(gty_tab_topology_direction(&state, 0u, 25u, true, true, &pane), GTY_INVALID_ARGUMENT);
        check_equal(pane, 99u); check_equal(memcmp(&state, &saved, sizeof(state)), 0);
        state.focused_pane = 31u;
        check_equal(gty_tab_topology_direction(&state, 81u, 25u, true, true, &pane), GTY_INVALID_DATA);
        check_equal(pane, 99u);
    }
    it("keeps focus on directional edges and admits the smallest full grid") {
        uint32_t pane;
        for (unsigned axis = 0u; axis < 2u; ++axis) for (unsigned sign = 0u; sign < 2u; ++sign) {
            check_equal(gty_tab_topology_direction(&state, 1u, 1u, axis != 0u, sign != 0u, &pane), GTY_OK);
            check_equal(pane, 2u);
        }
        check_equal(gty_tab_topology_split(&state, 31u, true), GTY_OK);
        check_equal(gty_tab_topology_direction(&state, 1u, 1u, true, false, &pane), GTY_OK); check_equal(pane, 2u);
        check_equal(gty_tab_topology_direction(&state, 1u, 1u, false, false, &pane), GTY_OK); check_equal(pane, 31u);
        check_equal(gty_tab_topology_direction(&state, 4096u, 4096u, true, false, &pane), GTY_OK); check_equal(pane, 2u);
    }

    it("shares strict graph admission with persistence and rejects every malformed graph atomically") {
        check_equal(gty_tab_topology_split(&state, 0u, true), GTY_OK);
        gty_tab_topology saved = state;
        for (unsigned variant = 0u; variant < 9u; ++variant) {
            gty_tab_topology invalid = saved;
            gty_split_node *root = &invalid.split.nodes[0];
            switch (variant) {
                case 0: root->first = 0u; break; /* cycle */
                case 1: root->second = root->first; break; /* shared child */
                case 2: invalid.split.nodes[root->second].pane = invalid.split.nodes[root->first].pane; break;
                case 3: invalid.split.nodes[6].used = true; break; /* unreachable */
                case 4: root->ratio = 0u; break;
                case 5: root->ratio = GTY_SPLIT_RATIO_SCALE; break;
                case 6: root->first = GTY_SPLIT_MAX_NODES; break;
                case 7: invalid.focused_pane = 4u; break;
                default: invalid.focused_pane = 1u; break;
            }
            uint32_t mask = 99u, next = 99u;
            check_equal(gty_tab_topology_validate(&invalid, &mask), GTY_INVALID_DATA); check_equal(mask, 99u);
            check_equal(gty_tab_topology_restore(&invalid.split, invalid.focused_pane, false, &state), GTY_INVALID_DATA);
            check_equal(memcmp(&state, &saved, sizeof(state)), 0);
            check_equal(gty_tab_topology_neighbor(&invalid, false, &next), GTY_INVALID_DATA); check_equal(next, 99u);
            gty_tab_topology original = invalid;
            check_equal(gty_tab_topology_remove(&invalid, invalid.focused_pane), GTY_INVALID_DATA);
            check_equal(memcmp(&invalid, &original, sizeof(invalid)), 0);
        }
    }
}
