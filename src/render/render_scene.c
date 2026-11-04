#include <cleartty/render_scene.h>
#include "../common/allocation_internal.h"

gty_status gty_render_layout_validate(const gty_render_layout *layout) {
    uint32_t i, j;
    if (layout == NULL || layout->count == 0u || layout->count > GTY_RENDER_MAX_PANES ||
        layout->focused >= layout->count || layout->cols == 0u || layout->rows == 0u ||
        layout->cols > 4096u || layout->rows > 4096u ||
        (size_t)layout->cols * layout->rows > GTY_RENDER_MAX_GRID_CELLS) return GTY_INVALID_ARGUMENT;
    for (i = 0u; i < layout->count; ++i) {
        const gty_render_pane *p = &layout->panes[i];
        if (p->termio == NULL || p->cols == 0u || p->rows == 0u || p->col >= layout->cols ||
            p->row >= layout->rows || p->cols > layout->cols - p->col || p->rows > layout->rows - p->row)
            return GTY_INVALID_ARGUMENT;
        for (j = 0u; j < i; ++j) {
            const gty_render_pane *q = &layout->panes[j];
            if (p->termio == q->termio || (p->col < q->col + q->cols && q->col < p->col + p->cols &&
                p->row < q->row + q->rows && q->row < p->row + p->rows)) return GTY_INVALID_ARGUMENT;
        }
    }
    return GTY_OK;
}

static void gty_render_scene_clear_layout(gty_render_scene *scene) {
    for (size_t i = 0u; i < scene->_pane_state_count; ++i)
        gty_render_state_destroy(&scene->pane_states[i]);
    if (scene->pane_states != NULL)
        scene->_allocator.deallocate(scene->_allocator.context, scene->pane_states, scene->_pane_state_bytes);
    scene->pane_states = NULL; scene->_pane_state_count = scene->_pane_state_bytes = 0u;
    scene->layout = (gty_render_layout){0};
}

static bool gty_render_scene_ready(const gty_render_scene *scene) {
    return scene != NULL && scene->source != NULL && !scene->failed;
}

static gty_status gty_render_scene_size(uint16_t cols, uint16_t rows) {
    if (cols == 0u || rows == 0u || cols > 4096u || rows > 4096u) return GTY_INVALID_ARGUMENT;
    return GTY_OK;
}

gty_status gty_render_scene_init(stl_allocator allocator, gty_render_scene *scene, gty_render_source_backend backend,
                                 gty_termio *source) {
    if (scene == NULL || source == NULL || !gty_allocator_valid(allocator) || !gty_render_source_backend_valid(&backend))
        return GTY_INVALID_ARGUMENT;
    if (scene->source != NULL) return GTY_INVALID_STATE;
    scene->backend = backend;
    scene->source = source;
    scene->_allocator = allocator;
    return GTY_OK;
}

void gty_render_scene_destroy(gty_render_scene *scene) {
    if (scene == NULL) return;
    gty_render_scene_clear_layout(scene);
    *scene = (gty_render_scene){0};
}

gty_status gty_render_scene_set_layout(gty_render_scene *scene, const gty_render_layout *layout) {
    if (!gty_render_scene_ready(scene)) return GTY_INVALID_STATE;
    gty_status status = gty_render_layout_validate(layout);
    if (status != GTY_OK) return status;
    /* Input may be the current scene layout; retire snapshots only after copying. */
    const gty_render_layout candidate = *layout;
    scene->failed = true;
    gty_render_scene_clear_layout(scene);
    void *storage = NULL;
    status = gty_array_allocate(scene->_allocator, candidate.count, sizeof(*scene->pane_states),
        &storage, &scene->_pane_state_bytes);
    if (status != GTY_OK) return status;
    scene->pane_states = storage; scene->_pane_state_count = candidate.count;
    for (uint32_t i = 0u; i < candidate.count; ++i) {
        const gty_render_pane *p = &candidate.panes[i];
        uint32_t rows, cols;
        status = gty_render_source_backend_dimensions(&scene->backend, p->termio, &rows, &cols);
        if (status == GTY_OK && (rows != p->rows || cols != p->cols))
            status = gty_render_source_backend_resize(&scene->backend, p->termio, (uint16_t)p->cols, (uint16_t)p->rows);
        if (status == GTY_OK) status = gty_render_state_init(scene->_allocator, &scene->pane_states[i], p->rows, p->cols);
        if (status != GTY_OK) return status;
    }
    scene->layout = candidate;
    scene->source = candidate.panes[candidate.focused].termio;
    scene->failed = false;
    return GTY_OK;
}

gty_status gty_render_scene_select(gty_render_scene *scene, gty_termio *source,
                                   uint16_t cols, uint16_t rows) {
    if (!gty_render_scene_ready(scene)) return GTY_INVALID_STATE;
    if (source == NULL) return GTY_INVALID_ARGUMENT;
    gty_status status = gty_render_scene_size(cols, rows);
    if (status != GTY_OK) return status;
    scene->failed = true;
    gty_render_scene_clear_layout(scene);
    scene->source = source;
    uint32_t actual_rows, actual_cols;
    status = gty_render_source_backend_dimensions(&scene->backend, source, &actual_rows, &actual_cols);
    if (status == GTY_OK && (actual_rows != rows || actual_cols != cols))
        status = gty_render_source_backend_resize(&scene->backend, source, cols, rows);
    if (status == GTY_OK) scene->failed = false;
    return status;
}

gty_status gty_render_scene_resize(gty_render_scene *scene, uint16_t cols, uint16_t rows) {
    if (!gty_render_scene_ready(scene) || scene->layout.count != 0u) return GTY_INVALID_STATE;
    gty_status status = gty_render_scene_size(cols, rows);
    if (status != GTY_OK) return status;
    scene->failed = true;
    status = gty_render_source_backend_resize(&scene->backend, scene->source, cols, rows);
    if (status == GTY_OK) scene->failed = false;
    return status;
}

static gty_status gty_render_scene_copy(gty_render_scene *t, gty_render_state *output,
                                         uint32_t width, uint32_t height, size_t *out_copied) {
    uint32_t i, row;
    size_t copied = 0u;
    bool fresh = !output->has_snapshot;
    if (t->layout.count == 0u) {
        if (width != 0u || height != 0u) {
            gty_status status = gty_render_source_backend_cell_metrics(&t->backend, t->source, width, height);
            if (status != GTY_OK) return status;
        }
        return gty_render_source_backend_sync(&t->backend, t->source, output, out_copied);
    }
    gty_image_draw_clear(&output->images);
    output->frame_delay_ms = UINT32_MAX;
    if (fresh) {
        size_t cell;
        for (cell = 0u; cell < (size_t)output->rows * output->cols; ++cell)
            output->cells[cell] = (gty_cell){' ', UINT32_C(0xffffffff), UINT32_C(0x404040ff), 0u, 1u, 0u};
        for (row = 0u; row < output->rows; ++row)
            output->dirty_words[row / 64u] |= UINT64_C(1) << (row % 64u);
    }
    for (i = 0u; i < t->layout.count; ++i) {
        const gty_render_pane *p = &t->layout.panes[i];
        gty_render_state *s = &t->pane_states[i];
        size_t changed;
        gty_status status = GTY_OK;
        if (width != 0u || height != 0u)
            status = gty_render_source_backend_cell_metrics(&t->backend, p->termio, width, height);
        if (status == GTY_OK) status = gty_render_source_backend_sync(&t->backend, p->termio, s, &changed);
        if (status != GTY_OK) return status;
        if (s->frame_delay_ms < output->frame_delay_ms)
            output->frame_delay_ms = s->frame_delay_ms;
        for (size_t image = 0u; image < s->images.count; ++image) {
            gty_image_draw draw = s->images.draws[image];
            draw.x += (float)p->col; draw.y += (float)p->row;
            draw.clip_x += (float)p->col; draw.clip_y += (float)p->row;
            status = gty_image_draw_append(&output->images, &draw);
            if (status != GTY_OK) return status;
        }
        for (row = 0u; row < p->rows; ++row) if (gty_render_state_row_dirty(s, row)) {
            uint32_t col;
            for (col = 0u; col < s->cols; ++col) {
                gty_cell cell = s->cells[(size_t)row * s->cols + col];
                status = gty_grapheme_store_import(output->graphemes, output->cells,
                    (size_t)output->rows * output->cols, s->graphemes,
                    cell.codepoint, &cell.codepoint);
                if (status != GTY_OK) return status;
                output->cells[(size_t)(p->row + row) * output->cols + p->col + col] = cell;
            }
            output->dirty_words[(p->row + row) / 64u] |= UINT64_C(1) << ((p->row + row) % 64u);
            ++copied;
        }
        gty_render_state_mark_clean(s);
        if (i == t->layout.focused) {
            output->cursor_row = p->row + s->cursor_row;
            output->cursor_col = p->col + (s->cursor_col < p->cols ? s->cursor_col : p->cols - 1u);
            output->cursor_visible = s->cursor_visible;
            output->cursor_style = s->cursor_style;
            output->background_color = s->background_color;
            output->cursor_color = s->cursor_color;
            output->background_override = s->background_override;
            output->cursor_override = s->cursor_override;
            output->source_generation = s->source_generation;
        }
    }
    output->has_snapshot = true;
    output->dirty = fresh ? GTY_DIRTY_FULL : copied != 0u ? GTY_DIRTY_PARTIAL : GTY_DIRTY_NONE;
    *out_copied = fresh && copied == 0u ? output->rows : copied;
    return GTY_OK;
}

gty_status gty_render_scene_sync(gty_render_scene *scene, gty_render_state *output,
                                 uint32_t cell_width, uint32_t cell_height, size_t *out_copied) {
    if (!gty_render_scene_ready(scene)) return GTY_INVALID_STATE;
    if (output == NULL || out_copied == NULL || output->cells == NULL ||
        output->dirty_words == NULL || output->graphemes == NULL ||
        (cell_width == 0u) != (cell_height == 0u) || cell_width > 4096u || cell_height > 4096u ||
        (scene->layout.count != 0u && (output->rows != scene->layout.rows || output->cols != scene->layout.cols)))
        return GTY_INVALID_ARGUMENT;
    size_t copied = 0u;
    gty_status status = gty_render_scene_copy(scene, output, cell_width, cell_height, &copied);
    if (status != GTY_OK) { scene->failed = true; return status; }
    *out_copied = copied;
    return GTY_OK;
}
