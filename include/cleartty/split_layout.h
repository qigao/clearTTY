#ifndef CLEARTTY_SPLIT_LAYOUT_H
#define CLEARTTY_SPLIT_LAYOUT_H
#include <cleartty/status.h>
#include <stdbool.h>
#include <stdint.h>

enum { CLEARTTY_SPLIT_MAX_PANES = 32, CLEARTTY_SPLIT_MAX_NODES = 2 * CLEARTTY_SPLIT_MAX_PANES - 1, CLEARTTY_SPLIT_RATIO_SCALE = 10000,
       CLEARTTY_SPLIT_RATIO_HALF = CLEARTTY_SPLIT_RATIO_SCALE / 2 };
typedef struct cleartty_pane_rect { uint32_t col, row, cols, rows; uint8_t pane; } cleartty_pane_rect;
typedef struct cleartty_split_node {
    uint8_t first, second, pane;
    bool branch, vertical, used;
    uint16_t ratio; /* First child's requested fraction, 1..9999; leaves ignore it. */
} cleartty_split_node;
typedef struct cleartty_split_divider {
    cleartty_pane_rect bounds; /* Entire branch rectangle, not a pane owner. */
    uint32_t position; /* Absolute column when vertical, otherwise absolute row. */
    uint8_t node;
    bool vertical;
} cleartty_split_divider;
/* GUI-owned value. Leaf IDs are caller-owned slots in [0,32); no pointers or
 * allocation. Mutations reject invalid IDs/capacity without changing the tree. */
typedef struct cleartty_split_layout { cleartty_split_node nodes[CLEARTTY_SPLIT_MAX_NODES]; } cleartty_split_layout;

/* Strict graph admission: no cycles/shared nodes, duplicate pane IDs or
 * unreachable used nodes. Branch ratios are1..9999. On success mask contains
 * exactly the occupied pane slots; errors preserve it. No allocation/mutation. */
cleartty_status cleartty_split_validate(const cleartty_split_layout *layout, uint32_t *mask);
cleartty_status cleartty_split_init(cleartty_split_layout *layout, uint8_t pane);
/* New branches start at half, with a one-cell separator. vertical is left/right. */
cleartty_status cleartty_split_add(cleartty_split_layout *layout, uint8_t existing, uint8_t added, bool vertical);
/* Collapses the removed leaf's parent. Last leaf cannot be removed. */
cleartty_status cleartty_split_remove(cleartty_split_layout *layout, uint8_t pane);
/* Minimum grid fits one cell per leaf and all separators. Outputs change only
 * on success. arrange returns leaves in visual traversal order, at most32;
 * insufficient geometry is CAPACITY_EXCEEDED, dimensions above 4096 invalid.
 * Example: init(&s,0); add(&s,0,1,true); arrange(&s,81,24,r,&count). */
cleartty_status cleartty_split_minimum(const cleartty_split_layout *layout, uint32_t *cols, uint32_t *rows);
cleartty_status cleartty_split_arrange(const cleartty_split_layout *layout, uint32_t cols, uint32_t rows,
                            cleartty_pane_rect out[CLEARTTY_SPLIT_MAX_PANES], uint32_t *count);
/* Same geometry/validation/output protocol as arrange; at most31 branches.
 * Node handles remain valid only until topology changes. Single leaf returns zero. */
cleartty_status cleartty_split_dividers(const cleartty_split_layout *layout, uint32_t cols, uint32_t rows,
                             cleartty_split_divider out[CLEARTTY_SPLIT_MAX_PANES - 1], uint32_t *count);
/* Set a requested first-child fraction (1..9999 / 10000). Actual arrangement
 * clamps to subtree minima without overwriting the requested ratio. Node must
 * be a used branch. Invalid arguments/data leave layout intact. */
cleartty_status cleartty_split_set_ratio(cleartty_split_layout *layout, uint8_t node, uint16_t ratio);
/* Move one divider to an absolute cell, clamped to both subtree minima. Signed
 * outside-grid positions are allowed. No visible movement preserves its ratio.
 * changed is set on success only. Error leaves tree/output intact. */
cleartty_status cleartty_split_resize(cleartty_split_layout *layout, uint32_t cols, uint32_t rows,
                           uint8_t node, int32_t position, bool *changed);
/* Nearest ancestor on the requested axis; INVALID_STATE if none. Error leaves
 * output unchanged. Example: ancestor(&s, pane, true, &node), then resize(...). */
cleartty_status cleartty_split_ancestor(const cleartty_split_layout *layout, uint8_t pane, bool vertical, uint8_t *node);
/* Reset every branch's requested fraction to half, preserving topology/owners. */
cleartty_status cleartty_split_equalize(cleartty_split_layout *layout);
#endif
