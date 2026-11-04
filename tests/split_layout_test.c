#include <cleartty/split_layout.h>
#include <tinytest.h>
#include <string.h>

suite("bounded split tree geometry") {
    static gty_split_layout tree;
    before_each() { check_equal(gty_split_init(&tree, 0u), GTY_OK); }
    it("admits all32 pane bits and63 node bits and reuses the highest slot") {
        gty_pane_rect r[GTY_SPLIT_MAX_PANES]; uint32_t count, cols, rows, mask;
        for (uint32_t pane = 1u; pane < GTY_SPLIT_MAX_PANES; ++pane)
            check_equal(gty_split_add(&tree, 0u, (uint8_t)pane, true), GTY_OK);
        check_equal(gty_split_validate(&tree, &mask), GTY_OK);
        check_equal(mask, UINT32_MAX);
        check_true(tree.nodes[GTY_SPLIT_MAX_NODES-1u].used);
        check_equal(gty_split_minimum(&tree, &cols, &rows), GTY_OK);
        check_equal(cols, 63u); check_equal(rows, 1u);
        check_equal(gty_split_arrange(&tree, cols, rows, r, &count), GTY_OK);
        check_equal(count, 32u);
        for (uint32_t i = 0u; i < count; ++i) check_equal(r[i].cols, 1u);
        check_equal(gty_split_remove(&tree, 31u), GTY_OK);
        check_equal(gty_split_validate(&tree, &mask), GTY_OK);
        check_equal(mask, UINT32_C(0x7fffffff));
        check_equal(gty_split_add(&tree, 0u, 31u, false), GTY_OK);
        check_equal(gty_split_validate(&tree, &mask), GTY_OK); check_equal(mask, UINT32_MAX);
        gty_split_layout saved = tree;
        tree.nodes[62].used = false;
        check_equal(gty_split_validate(&tree, &mask), GTY_INVALID_DATA);
        tree = saved;
    }
    it("partitions odd and even grids with a one-cell separator") {
        gty_pane_rect r[4]; uint32_t count;
        check_equal(gty_split_add(&tree, 0u, 1u, true), GTY_OK);
        check_equal(gty_split_arrange(&tree, 80u, 24u, r, &count), GTY_OK);
        check_equal(count, 2u); check_equal(r[0].cols, 39u); check_equal(r[1].col, 40u);
        check_equal(r[1].cols, 40u); check_equal(r[1].rows, 24u);
        check_equal(gty_split_arrange(&tree, 81u, 24u, r, &count), GTY_OK);
        check_equal(r[0].cols, 40u); check_equal(r[1].cols, 40u);
    }
    it("nests both orientations and keeps visual leaf order") {
        gty_pane_rect r[4]; uint32_t count;
        check_equal(gty_split_add(&tree, 0u, 1u, true), GTY_OK);
        check_equal(gty_split_add(&tree, 1u, 2u, false), GTY_OK);
        check_equal(gty_split_add(&tree, 0u, 3u, false), GTY_OK);
        check_equal(gty_split_arrange(&tree, 81u, 25u, r, &count), GTY_OK);
        check_equal(count, 4u);
        check_equal(r[0].pane, (uint8_t)0u); check_equal(r[1].pane, (uint8_t)3u);
        check_equal(r[2].pane, (uint8_t)1u); check_equal(r[3].pane, (uint8_t)2u);
        check_equal(r[3].row, 13u); check_equal(r[3].col, 41u);
    }
    it("collapses branches on removal and reuses freed node slots") {
        gty_pane_rect r[4]; uint32_t count;
        check_equal(gty_split_add(&tree, 0u, 1u, true), GTY_OK);
        check_equal(gty_split_add(&tree, 1u, 2u, false), GTY_OK);
        check_equal(gty_split_remove(&tree, 0u), GTY_OK);
        check_equal(gty_split_arrange(&tree, 40u, 21u, r, &count), GTY_OK);
        check_equal(count, 2u); check_equal(r[0].cols, 40u); check_equal(r[1].row, 11u);
        check_equal(gty_split_add(&tree, 2u, 0u, true), GTY_OK);
        check_equal(gty_split_remove(&tree, 2u), GTY_OK);
        check_equal(gty_split_remove(&tree, 1u), GTY_OK);
        check_equal(gty_split_remove(&tree, 0u), GTY_INVALID_STATE);
        check_equal(gty_split_arrange(&tree, 40u, 21u, r, &count), GTY_OK);
        check_equal(count, 1u); check_equal(r[0].pane, (uint8_t)0u); check_equal(r[0].rows, 21u);
    }
    it("fits asymmetric minimum subtrees without starving the deeper branch") {
        gty_pane_rect r[4]; uint32_t count, cols, rows;
        check_equal(gty_split_add(&tree, 0u, 1u, true), GTY_OK);
        check_equal(gty_split_add(&tree, 0u, 2u, true), GTY_OK);
        check_equal(gty_split_add(&tree, 0u, 3u, true), GTY_OK);
        check_equal(gty_split_minimum(&tree, &cols, &rows), GTY_OK);
        check_equal(cols, 7u); check_equal(rows, 1u);
        check_equal(gty_split_arrange(&tree, cols, rows, r, &count), GTY_OK);
        for (uint32_t i = 0u; i < count; ++i) check_equal(r[i].cols, 1u);
    }
    it("rejects invalid IDs and insufficient geometry without changing outputs") {
        gty_split_layout before = tree;
        gty_pane_rect r[4] = {{.cols = 123u}}; uint32_t count = 99u;
        check_equal(gty_split_add(&tree, 0u, 0u, true), GTY_INVALID_ARGUMENT);
        check_equal(gty_split_add(&tree, 3u, 1u, true), GTY_INVALID_ARGUMENT);
        check_equal(gty_split_add(&tree, 0u, GTY_SPLIT_MAX_PANES, true), GTY_INVALID_ARGUMENT);
        check_equal(memcmp(&tree, &before, sizeof(tree)), 0);
        check_equal(gty_split_add(&tree, 0u, 1u, true), GTY_OK);
        check_equal(gty_split_arrange(&tree, 2u, 1u, r, &count), GTY_CAPACITY_EXCEEDED);
        check_equal(r[0].cols, 123u); check_equal(count, 99u);
        check_equal(gty_split_arrange(&tree, UINT32_MAX, 24u, r, &count), GTY_INVALID_ARGUMENT);
        check_equal(gty_split_remove(&tree, 3u), GTY_INVALID_ARGUMENT);
    }
    it("rejects cyclic corrupted layouts with bounded traversal") {
        uint32_t cols = 123u, rows = 456u;
        tree.nodes[0] = (gty_split_node){0u, 0u, 0u, true, true, true, GTY_SPLIT_RATIO_HALF};
        check_equal(gty_split_minimum(&tree, &cols, &rows), GTY_INVALID_DATA);
        check_equal(cols, 123u); check_equal(rows, 456u);
    }
    it("retains requested proportions through resize and minimum clamping") {
        gty_pane_rect r[4]; uint32_t count;
        check_equal(gty_split_add(&tree, 0u, 1u, true), GTY_OK);
        check_equal(gty_split_set_ratio(&tree, 0u, 2500u), GTY_OK);
        check_equal(gty_split_arrange(&tree, 81u, 24u, r, &count), GTY_OK);
        check_equal(r[0].cols, 20u); check_equal(r[1].cols, 60u);
        check_equal(gty_split_arrange(&tree, 3u, 1u, r, &count), GTY_OK);
        check_equal(r[0].cols, 1u); check_equal(tree.nodes[0].ratio, (uint16_t)2500u);
        check_equal(gty_split_arrange(&tree, 161u, 24u, r, &count), GTY_OK);
        check_equal(r[0].cols, 40u); check_equal(r[1].cols, 120u);
    }
    it("maps every supported cell cut exactly without changing a stationary ratio") {
        gty_split_divider d[3]; uint32_t count; bool changed = true;
        check_equal(gty_split_add(&tree, 0u, 1u, true), GTY_OK);
        check_equal(gty_split_resize(&tree, 80u, 24u, 0u, 39, &changed), GTY_OK);
        check_false(changed); check_equal(tree.nodes[0].ratio, (uint16_t)GTY_SPLIT_RATIO_HALF);
        for (int32_t cut = 1; cut < 4095; ++cut) {
            check_equal(gty_split_resize(&tree, 4096u, 24u, 0u, cut, &changed), GTY_OK);
            check_equal(gty_split_dividers(&tree, 4096u, 24u, d, &count), GTY_OK);
            check_equal(d[0].position, (uint32_t)cut);
        }
    }
    it("clamps signed pointer coordinates to both nested subtree minima") {
        gty_split_divider d[3]; uint32_t count; bool changed;
        check_equal(gty_split_add(&tree, 0u, 1u, true), GTY_OK);
        check_equal(gty_split_add(&tree, 0u, 2u, true), GTY_OK);
        check_equal(gty_split_resize(&tree, 81u, 24u, 0u, INT32_MIN, &changed), GTY_OK);
        check_true(changed);
        check_equal(gty_split_dividers(&tree, 81u, 24u, d, &count), GTY_OK);
        check_equal(d[0].position, 3u);
        check_equal(gty_split_resize(&tree, 81u, 24u, 0u, INT32_MAX, &changed), GTY_OK);
        check_equal(gty_split_dividers(&tree, 81u, 24u, d, &count), GTY_OK);
        check_equal(d[0].position, 79u);
    }
    it("moves an offset nested divider without moving its parent") {
        gty_split_divider d[3]; gty_pane_rect r[4]; uint32_t count; bool changed;
        check_equal(gty_split_add(&tree, 0u, 1u, true), GTY_OK);
        check_equal(gty_split_add(&tree, 1u, 2u, true), GTY_OK);
        check_equal(gty_split_dividers(&tree, 81u, 24u, d, &count), GTY_OK);
        check_equal(count, 2u); check_equal(d[1].bounds.col, 41u); check_equal(d[1].position, 60u);
        check_equal(gty_split_resize(&tree, 81u, 24u, d[1].node, 70, &changed), GTY_OK);
        check_equal(gty_split_arrange(&tree, 81u, 24u, r, &count), GTY_OK);
        check_equal(r[0].cols, 40u); check_equal(r[1].cols, 29u); check_equal(r[2].col, 71u);
    }
    it("finds nearest ancestors by axis and equalizes every retained branch") {
        uint8_t vertical, horizontal, absent = 99u;
        gty_pane_rect r[4]; uint32_t count;
        check_equal(gty_split_add(&tree, 0u, 1u, true), GTY_OK);
        check_equal(gty_split_add(&tree, 1u, 2u, false), GTY_OK);
        check_equal(gty_split_add(&tree, 2u, 3u, true), GTY_OK);
        check_equal(gty_split_ancestor(&tree, 3u, true, &vertical), GTY_OK);
        check_equal(gty_split_ancestor(&tree, 3u, false, &horizontal), GTY_OK);
        check_not_equal(vertical, horizontal); check_not_equal(vertical, (uint8_t)0u);
        check_equal(gty_split_ancestor(&tree, 0u, false, &absent), GTY_INVALID_STATE);
        check_equal(absent, (uint8_t)99u);
        check_equal(gty_split_set_ratio(&tree, vertical, 8500u), GTY_OK);
        check_equal(gty_split_set_ratio(&tree, horizontal, 2500u), GTY_OK);
        check_equal(gty_split_equalize(&tree), GTY_OK);
        check_equal(gty_split_arrange(&tree, 81u, 25u, r, &count), GTY_OK);
        check_equal(count, 4u); check_equal(r[2].row, 13u); check_equal(r[3].col, 61u);
        check_equal(gty_split_remove(&tree, 2u), GTY_OK);
        check_equal(gty_split_ancestor(&tree, 3u, true, &vertical), GTY_OK); check_equal(vertical, (uint8_t)0u);
    }
    it("preserves tree and outputs on invalid divider and ratio requests") {
        gty_split_layout before;
        gty_split_divider d[3] = {{.position = 123u}}; uint32_t count = 99u;
        bool changed = true;
        check_equal(gty_split_add(&tree, 0u, 1u, true), GTY_OK); before = tree;
        check_equal(gty_split_set_ratio(&tree, 0u, 0u), GTY_INVALID_ARGUMENT);
        check_equal(gty_split_set_ratio(&tree, 0u, 10000u), GTY_INVALID_ARGUMENT);
        check_equal(gty_split_set_ratio(&tree, 1u, 2500u), GTY_INVALID_ARGUMENT);
        check_equal(gty_split_resize(&tree, 81u, 24u, 6u, 20, &changed), GTY_INVALID_ARGUMENT);
        check_equal(gty_split_resize(&tree, 2u, 24u, 0u, 20, &changed), GTY_CAPACITY_EXCEEDED);
        check_true(changed); check_equal(memcmp(&tree, &before, sizeof(tree)), 0);
        check_equal(gty_split_dividers(&tree, 2u, 24u, d, &count), GTY_CAPACITY_EXCEEDED);
        check_equal(d[0].position, 123u); check_equal(count, 99u);
    }
}
