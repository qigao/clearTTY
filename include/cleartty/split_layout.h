#ifndef CLEARTTY_SPLIT_LAYOUT_H
#define CLEARTTY_SPLIT_LAYOUT_H
#include <cleartty/status.h>
#include <stdbool.h>
#include <stdint.h>

enum { GTY_SPLIT_MAX_PANES = 32, GTY_SPLIT_MAX_NODES = 2 * GTY_SPLIT_MAX_PANES - 1, GTY_SPLIT_RATIO_SCALE = 10000,
       GTY_SPLIT_RATIO_HALF = GTY_SPLIT_RATIO_SCALE / 2 };
typedef struct gty_pane_rect { uint32_t col, row, cols, rows; uint8_t pane; } gty_pane_rect;
typedef struct gty_split_node {
    uint8_t first, second, pane;
    bool branch, vertical, used;
    uint16_t ratio; /* First child's requested fraction, 1..9999; leaves ignore it. */
} gty_split_node;
typedef struct gty_split_divider {
    gty_pane_rect bounds; /* Entire branch rectangle, not a pane owner. */
    uint32_t position; /* Absolute column when vertical, otherwise absolute row. */
    uint8_t node;
    bool vertical;
} gty_split_divider;
/* GUI-owned value. Leaf IDs are caller-owned slots in [0,32); no pointers or
 * allocation. Mutations reject invalid IDs/capacity without changing the tree. */
typedef struct gty_split_layout { gty_split_node nodes[GTY_SPLIT_MAX_NODES]; } gty_split_layout;

/* Strict graph admission: no cycles/shared nodes, duplicate pane IDs or
 * unreachable used nodes. Branch ratios are1..9999. On success mask contains
 * exactly the occupied pane slots; errors preserve it. No allocation/mutation. */
gty_status gty_split_validate(const gty_split_layout *layout, uint32_t *mask);
gty_status gty_split_init(gty_split_layout *layout, uint8_t pane);
/* New branches start at half, with a one-cell separator. vertical is left/right. */
gty_status gty_split_add(gty_split_layout *layout, uint8_t existing, uint8_t added, bool vertical);
/* Collapses the removed leaf's parent. Last leaf cannot be removed. */
gty_status gty_split_remove(gty_split_layout *layout, uint8_t pane);
/* Minimum grid fits one cell per leaf and all separators. Outputs change only
 * on success. arrange returns leaves in visual traversal order, at most32;
 * insufficient geometry is CAPACITY_EXCEEDED, dimensions above 4096 invalid.
 * Example: init(&s,0); add(&s,0,1,true); arrange(&s,81,24,r,&count). */
gty_status gty_split_minimum(const gty_split_layout *layout, uint32_t *cols, uint32_t *rows);
gty_status gty_split_arrange(const gty_split_layout *layout, uint32_t cols, uint32_t rows,
                            gty_pane_rect out[GTY_SPLIT_MAX_PANES], uint32_t *count);
/* Same geometry/validation/output protocol as arrange; at most31 branches.
 * Node handles remain valid only until topology changes. Single leaf returns zero. */
gty_status gty_split_dividers(const gty_split_layout *layout, uint32_t cols, uint32_t rows,
                             gty_split_divider out[GTY_SPLIT_MAX_PANES - 1], uint32_t *count);
/* Set a requested first-child fraction (1..9999 / 10000). Actual arrangement
 * clamps to subtree minima without overwriting the requested ratio. Node must
 * be a used branch. Invalid arguments/data leave layout intact. */
gty_status gty_split_set_ratio(gty_split_layout *layout, uint8_t node, uint16_t ratio);
/* Move one divider to an absolute cell, clamped to both subtree minima. Signed
 * outside-grid positions are allowed. No visible movement preserves its ratio.
 * changed is set on success only. Error leaves tree/output intact. */
gty_status gty_split_resize(gty_split_layout *layout, uint32_t cols, uint32_t rows,
                           uint8_t node, int32_t position, bool *changed);
/* Nearest ancestor on the requested axis; INVALID_STATE if none. Error leaves
 * output unchanged. Example: ancestor(&s, pane, true, &node), then resize(...). */
gty_status gty_split_ancestor(const gty_split_layout *layout, uint8_t pane, bool vertical, uint8_t *node);
/* Reset every branch's requested fraction to half, preserving topology/owners. */
gty_status gty_split_equalize(gty_split_layout *layout);
#endif
