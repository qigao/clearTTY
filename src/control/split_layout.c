#include <cleartty/split_layout.h>
#include <string.h>

static gty_status validate_node(const gty_split_layout *s, unsigned index, uint64_t *seen, uint32_t *panes) {
    if (index >= GTY_SPLIT_MAX_NODES || (*seen & (UINT64_C(1) << index)) != 0u || !s->nodes[index].used)
        return GTY_INVALID_DATA;
    *seen |= UINT64_C(1) << index;
    const gty_split_node *node = &s->nodes[index];
    if (node->branch) {
        if (node->ratio == 0u || node->ratio >= GTY_SPLIT_RATIO_SCALE) return GTY_INVALID_DATA;
        gty_status status = validate_node(s, node->first, seen, panes);
        return status == GTY_OK ? validate_node(s, node->second, seen, panes) : status;
    }
    if (node->pane >= GTY_SPLIT_MAX_PANES || (*panes & (UINT32_C(1) << node->pane)) != 0u)
        return GTY_INVALID_DATA;
    *panes |= UINT32_C(1) << node->pane; return GTY_OK;
}
gty_status gty_split_validate(const gty_split_layout *s, uint32_t *mask) {
    if (s == NULL || mask == NULL) return GTY_INVALID_ARGUMENT;
    uint64_t seen = 0u; uint32_t panes = 0u;
    gty_status status = validate_node(s, 0u, &seen, &panes);
    if (status != GTY_OK) return status;
    for (unsigned i = 0u; i < GTY_SPLIT_MAX_NODES; ++i)
        if (s->nodes[i].used != ((seen & (UINT64_C(1) << i)) != 0u)) return GTY_INVALID_DATA;
    *mask = panes; return GTY_OK;
}

static int leaf(const gty_split_layout *s, uint8_t pane) {
    int i;
    for (i = 0; i < GTY_SPLIT_MAX_NODES; ++i)
        if (s->nodes[i].used && !s->nodes[i].branch && s->nodes[i].pane == pane) return i;
    return -1;
}
gty_status gty_split_init(gty_split_layout *s, uint8_t pane) {
    if (s == NULL || pane >= GTY_SPLIT_MAX_PANES) return GTY_INVALID_ARGUMENT;
    *s = (gty_split_layout){0};
    s->nodes[0] = (gty_split_node){.pane = pane, .used = true};
    return GTY_OK;
}
gty_status gty_split_add(gty_split_layout *s, uint8_t existing, uint8_t added, bool vertical) {
    int node, first = -1, second = -1, i;
    if (s == NULL || existing >= GTY_SPLIT_MAX_PANES || added >= GTY_SPLIT_MAX_PANES ||
        leaf(s, added) >= 0 || (node = leaf(s, existing)) < 0) return GTY_INVALID_ARGUMENT;
    for (i = 0; i < GTY_SPLIT_MAX_NODES; ++i) if (!s->nodes[i].used) {
        if (first < 0) first = i; else { second = i; break; }
    }
    if (second < 0) return GTY_CAPACITY_EXCEEDED;
    s->nodes[first] = s->nodes[node];
    s->nodes[second] = (gty_split_node){.pane = added, .used = true};
    s->nodes[node] = (gty_split_node){(uint8_t)first, (uint8_t)second, 0u, true, vertical, true, GTY_SPLIT_RATIO_HALF};
    return GTY_OK;
}
gty_status gty_split_remove(gty_split_layout *s, uint8_t pane) {
    int node, i;
    if (s == NULL || (node = leaf(s, pane)) < 0) return GTY_INVALID_ARGUMENT;
    if (node == 0) return GTY_INVALID_STATE;
    for (i = 0; i < GTY_SPLIT_MAX_NODES; ++i) {
        gty_split_node *parent = &s->nodes[i];
        if (parent->used && parent->branch && (parent->first == node || parent->second == node)) {
            uint8_t sibling = parent->first == node ? parent->second : parent->first;
            *parent = s->nodes[sibling];
            s->nodes[sibling] = s->nodes[node] = (gty_split_node){0};
            return GTY_OK;
        }
    }
    return GTY_INVALID_STATE;
}
static gty_status minimum(const gty_split_layout *s, unsigned index, unsigned depth,
                           uint32_t *cols, uint32_t *rows) {
    const gty_split_node *n;
    uint32_t ac, ar, bc, br;
    gty_status status;
    if (index >= GTY_SPLIT_MAX_NODES || depth >= GTY_SPLIT_MAX_NODES || !s->nodes[index].used)
        return GTY_INVALID_DATA;
    n = &s->nodes[index];
    if (!n->branch) { *cols = *rows = 1u; return GTY_OK; }
    if (n->ratio == 0u || n->ratio >= GTY_SPLIT_RATIO_SCALE) return GTY_INVALID_DATA;
    status = minimum(s, n->first, depth + 1u, &ac, &ar);
    if (status != GTY_OK) return status;
    status = minimum(s, n->second, depth + 1u, &bc, &br);
    if (status != GTY_OK) return status;
    *cols = n->vertical ? ac + bc + 1u : (ac > bc ? ac : bc);
    *rows = n->vertical ? (ar > br ? ar : br) : ar + br + 1u;
    return GTY_OK;
}
gty_status gty_split_minimum(const gty_split_layout *s, uint32_t *cols, uint32_t *rows) {
    uint32_t c, r;
    gty_status status;
    if (s == NULL || cols == NULL || rows == NULL) return GTY_INVALID_ARGUMENT;
    status = minimum(s, 0u, 0u, &c, &r);
    if (status == GTY_OK) { *cols = c; *rows = r; }
    return status;
}
static gty_status arrange(const gty_split_layout *s, unsigned index, gty_pane_rect rect,
                           gty_pane_rect *out, uint32_t *count,
                           gty_split_divider *dividers, uint32_t *divider_count) {
    const gty_split_node *n = &s->nodes[index];
    gty_pane_rect a = rect, b = rect;
    uint32_t ac, ar, bc, br, extent, cut, amin, bmin;
    gty_status status;
    if (!n->branch) {
        if (*count == GTY_SPLIT_MAX_PANES || n->pane >= GTY_SPLIT_MAX_PANES) return GTY_INVALID_DATA;
        rect.pane = n->pane; out[(*count)++] = rect; return GTY_OK;
    }
    status = minimum(s, n->first, 0u, &ac, &ar);
    if (status != GTY_OK) return status;
    status = minimum(s, n->second, 0u, &bc, &br);
    if (status != GTY_OK) return status;
    extent = n->vertical ? rect.cols : rect.rows;
    amin = n->vertical ? ac : ar; bmin = n->vertical ? bc : br;
    cut = (uint32_t)((uint64_t)(extent - 1u) * n->ratio / GTY_SPLIT_RATIO_SCALE);
    if (cut < amin) cut = amin;
    if (extent - 1u - cut < bmin) cut = extent - 1u - bmin;
    if (dividers != NULL) {
        if (*divider_count >= GTY_SPLIT_MAX_PANES - 1u) return GTY_INVALID_DATA;
        dividers[(*divider_count)++] = (gty_split_divider){rect,
            (n->vertical ? rect.col : rect.row) + cut, (uint8_t)index, n->vertical};
    }
    if (n->vertical) { a.cols = cut; b.col += cut + 1u; b.cols = extent - cut - 1u; }
    else { a.rows = cut; b.row += cut + 1u; b.rows = extent - cut - 1u; }
    status = arrange(s, n->first, a, out, count, dividers, divider_count);
    return status == GTY_OK ? arrange(s, n->second, b, out, count, dividers, divider_count) : status;
}
gty_status gty_split_arrange(const gty_split_layout *s, uint32_t cols, uint32_t rows,
                            gty_pane_rect out[GTY_SPLIT_MAX_PANES], uint32_t *count) {
    gty_pane_rect result[GTY_SPLIT_MAX_PANES];
    uint32_t c, r, n = 0u;
    gty_status status;
    if (out == NULL || count == NULL || cols == 0u || rows == 0u || cols > 4096u || rows > 4096u)
        return GTY_INVALID_ARGUMENT;
    status = gty_split_minimum(s, &c, &r);
    if (status != GTY_OK) return status;
    if (cols < c || rows < r) return GTY_CAPACITY_EXCEEDED;
    status = arrange(s, 0u, (gty_pane_rect){0u, 0u, cols, rows, 0u}, result, &n, NULL, NULL);
    if (status == GTY_OK) { memcpy(out, result, n * sizeof(*out)); *count = n; }
    return status;
}

gty_status gty_split_dividers(const gty_split_layout *s, uint32_t cols, uint32_t rows,
                             gty_split_divider out[GTY_SPLIT_MAX_PANES - 1], uint32_t *count) {
    gty_pane_rect leaves[GTY_SPLIT_MAX_PANES];
    gty_split_divider result[GTY_SPLIT_MAX_PANES - 1];
    uint32_t c, r, leaf_count = 0u, n = 0u;
    gty_status status;
    if (out == NULL || count == NULL || cols == 0u || rows == 0u || cols > 4096u || rows > 4096u)
        return GTY_INVALID_ARGUMENT;
    status = gty_split_minimum(s, &c, &r);
    if (status != GTY_OK) return status;
    if (cols < c || rows < r) return GTY_CAPACITY_EXCEEDED;
    status = arrange(s, 0u, (gty_pane_rect){0u, 0u, cols, rows, 0u}, leaves, &leaf_count, result, &n);
    if (status == GTY_OK) { memcpy(out, result, n * sizeof(*out)); *count = n; }
    return status;
}

gty_status gty_split_set_ratio(gty_split_layout *s, uint8_t node, uint16_t ratio) {
    uint32_t cols, rows;
    gty_status status;
    if (s == NULL || node >= GTY_SPLIT_MAX_NODES || !s->nodes[node].used || !s->nodes[node].branch ||
        ratio == 0u || ratio >= GTY_SPLIT_RATIO_SCALE) return GTY_INVALID_ARGUMENT;
    status = gty_split_minimum(s, &cols, &rows);
    if (status == GTY_OK) s->nodes[node].ratio = ratio;
    return status;
}

gty_status gty_split_resize(gty_split_layout *s, uint32_t cols, uint32_t rows,
                           uint8_t node, int32_t position, bool *changed) {
    gty_split_divider dividers[GTY_SPLIT_MAX_PANES - 1];
    uint32_t count, i, ac, ar, bc, br, available, amin, bmin, cut;
    int64_t requested;
    gty_status status;
    if (changed == NULL) return GTY_INVALID_ARGUMENT;
    status = gty_split_dividers(s, cols, rows, dividers, &count);
    if (status != GTY_OK) return status;
    for (i = 0u; i < count; ++i) if (dividers[i].node == node) break;
    if (i == count) return GTY_INVALID_ARGUMENT;
    {
        const gty_split_divider *d = &dividers[i];
        const gty_split_node *n = &s->nodes[node];
        status = minimum(s, n->first, 0u, &ac, &ar);
        if (status != GTY_OK) return status;
        status = minimum(s, n->second, 0u, &bc, &br);
        if (status != GTY_OK) return status;
        available = (d->vertical ? d->bounds.cols : d->bounds.rows) - 1u;
        amin = d->vertical ? ac : ar; bmin = d->vertical ? bc : br;
        requested = (int64_t)position - (d->vertical ? d->bounds.col : d->bounds.row);
        cut = requested < (int64_t)amin ? amin : requested > (int64_t)(available - bmin) ?
            available - bmin : (uint32_t)requested;
        if (cut + (d->vertical ? d->bounds.col : d->bounds.row) == d->position) {
            *changed = false; return GTY_OK;
        }
    }
    /* ceil(cut*S/available) reproduces every cell cut exactly because S>=4096. */
    s->nodes[node].ratio = (uint16_t)(((uint64_t)cut * GTY_SPLIT_RATIO_SCALE + available - 1u) / available);
    *changed = true; return GTY_OK;
}

gty_status gty_split_ancestor(const gty_split_layout *s, uint8_t pane, bool vertical, uint8_t *out) {
    uint32_t cols, rows;
    int node;
    gty_status status;
    if (s == NULL || out == NULL || pane >= GTY_SPLIT_MAX_PANES) return GTY_INVALID_ARGUMENT;
    status = gty_split_minimum(s, &cols, &rows);
    if (status != GTY_OK) return status;
    node = leaf(s, pane);
    if (node < 0) return GTY_INVALID_ARGUMENT;
    for (unsigned depth = 0u; node != 0 && depth < GTY_SPLIT_MAX_NODES; ++depth) {
        int parent;
        for (parent = 0; parent < GTY_SPLIT_MAX_NODES; ++parent)
            if (s->nodes[parent].used && s->nodes[parent].branch &&
                (s->nodes[parent].first == node || s->nodes[parent].second == node)) break;
        if (parent == GTY_SPLIT_MAX_NODES) return GTY_INVALID_DATA;
        if (s->nodes[parent].vertical == vertical) { *out = (uint8_t)parent; return GTY_OK; }
        node = parent;
    }
    return GTY_INVALID_STATE;
}

gty_status gty_split_equalize(gty_split_layout *s) {
    uint32_t cols, rows;
    gty_status status = gty_split_minimum(s, &cols, &rows);
    if (status != GTY_OK) return status;
    for (unsigned i = 0u; i < GTY_SPLIT_MAX_NODES; ++i)
        if (s->nodes[i].used && s->nodes[i].branch) s->nodes[i].ratio = GTY_SPLIT_RATIO_HALF;
    return GTY_OK;
}
