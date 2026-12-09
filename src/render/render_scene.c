#include <cleartty/render_scene.h>
#include "../common/allocation_internal.h"

cleartty_status cleartty_render_layout_validate(const cleartty_render_layout *layout) {
    uint32_t i, j;
    if (layout == NULL || layout->count == 0u || layout->count > CLEARTTY_RENDER_MAX_PANES ||
        layout->focused >= layout->count || layout->cols == 0u || layout->rows == 0u ||
        layout->cols > 4096u || layout->rows > 4096u ||
        (size_t)layout->cols * layout->rows > CLEARTTY_RENDER_MAX_GRID_CELLS) return CLEARTTY_INVALID_ARGUMENT;
    for (i = 0u; i < layout->count; ++i) {
        const cleartty_render_pane *p = &layout->panes[i];
        if (p->termio == NULL || p->cols == 0u || p->rows == 0u || p->col >= layout->cols ||
            p->row >= layout->rows || p->cols > layout->cols - p->col || p->rows > layout->rows - p->row)
            return CLEARTTY_INVALID_ARGUMENT;
        for (j = 0u; j < i; ++j) {
            const cleartty_render_pane *q = &layout->panes[j];
            if (p->termio == q->termio || (p->col < q->col + q->cols && q->col < p->col + p->cols &&
                p->row < q->row + q->rows && q->row < p->row + p->rows)) return CLEARTTY_INVALID_ARGUMENT;
        }
    }
    return CLEARTTY_OK;
}

static void render_scene_clear_layout(cleartty_render_scene *scene) {
    for (size_t i = 0u; i < scene->_pane_state_count; ++i)
        cleartty_render_state_destroy(&scene->pane_states[i]);
    if (scene->pane_states != NULL)
        scene->_allocator.deallocate(scene->_allocator.context, scene->pane_states, scene->_pane_state_bytes);
    scene->pane_states = NULL; scene->_pane_state_count = scene->_pane_state_bytes = 0u;
    scene->layout = (cleartty_render_layout){0};
}

static bool render_scene_ready(const cleartty_render_scene *scene) {
    return scene != NULL && scene->source != NULL && !scene->failed;
}

static cleartty_status render_scene_size(uint16_t cols, uint16_t rows) {
    if (cols == 0u || rows == 0u || cols > 4096u || rows > 4096u) return CLEARTTY_INVALID_ARGUMENT;
    return CLEARTTY_OK;
}

cleartty_status cleartty_render_scene_init(stl_allocator allocator, cleartty_render_scene *scene, cleartty_render_source_backend backend,
                                 cleartty_termio *source) {
    if (scene == NULL || source == NULL || !allocator_valid(allocator) || !cleartty_render_source_backend_valid(&backend))
        return CLEARTTY_INVALID_ARGUMENT;
    if (scene->source != NULL) return CLEARTTY_INVALID_STATE;
    scene->backend = backend;
    scene->source = source;
    scene->_allocator = allocator;
    return CLEARTTY_OK;
}

void cleartty_render_scene_destroy(cleartty_render_scene *scene) {
    if (scene == NULL) return;
    render_scene_clear_layout(scene);
    *scene = (cleartty_render_scene){0};
}

cleartty_status cleartty_render_scene_set_layout(cleartty_render_scene *scene, const cleartty_render_layout *layout) {
    if (!render_scene_ready(scene)) return CLEARTTY_INVALID_STATE;
    cleartty_status status = cleartty_render_layout_validate(layout);
    if (status != CLEARTTY_OK) return status;
    /* Input may be the current scene layout; retire snapshots only after copying. */
    const cleartty_render_layout candidate = *layout;
    scene->failed = true;
    render_scene_clear_layout(scene);
    void *storage = NULL;
    status = array_allocate(scene->_allocator, candidate.count, sizeof(*scene->pane_states),
        &storage, &scene->_pane_state_bytes);
    if (status != CLEARTTY_OK) return status;
    scene->pane_states = storage; scene->_pane_state_count = candidate.count;
    for (uint32_t i = 0u; i < candidate.count; ++i) {
        const cleartty_render_pane *p = &candidate.panes[i];
        uint32_t rows, cols;
        status = cleartty_render_source_backend_dimensions(&scene->backend, p->termio, &rows, &cols);
        if (status == CLEARTTY_OK && (rows != p->rows || cols != p->cols))
            status = cleartty_render_source_backend_resize(&scene->backend, p->termio, (uint16_t)p->cols, (uint16_t)p->rows);
        if (status == CLEARTTY_OK) status = cleartty_render_state_init(scene->_allocator, &scene->pane_states[i], p->rows, p->cols);
        if (status != CLEARTTY_OK) return status;
    }
    scene->layout = candidate;
    scene->source = candidate.panes[candidate.focused].termio;
    scene->failed = false;
    return CLEARTTY_OK;
}

cleartty_status cleartty_render_scene_select(cleartty_render_scene *scene, cleartty_termio *source,
                                   uint16_t cols, uint16_t rows) {
    if (!render_scene_ready(scene)) return CLEARTTY_INVALID_STATE;
    if (source == NULL) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_status status = render_scene_size(cols, rows);
    if (status != CLEARTTY_OK) return status;
    scene->failed = true;
    render_scene_clear_layout(scene);
    scene->source = source;
    uint32_t actual_rows, actual_cols;
    status = cleartty_render_source_backend_dimensions(&scene->backend, source, &actual_rows, &actual_cols);
    if (status == CLEARTTY_OK && (actual_rows != rows || actual_cols != cols))
        status = cleartty_render_source_backend_resize(&scene->backend, source, cols, rows);
    if (status == CLEARTTY_OK) scene->failed = false;
    return status;
}

cleartty_status cleartty_render_scene_resize(cleartty_render_scene *scene, uint16_t cols, uint16_t rows) {
    if (!render_scene_ready(scene) || scene->layout.count != 0u) return CLEARTTY_INVALID_STATE;
    cleartty_status status = render_scene_size(cols, rows);
    if (status != CLEARTTY_OK) return status;
    scene->failed = true;
    status = cleartty_render_source_backend_resize(&scene->backend, scene->source, cols, rows);
    if (status == CLEARTTY_OK) scene->failed = false;
    return status;
}

static cleartty_status render_scene_copy(cleartty_render_scene *t, cleartty_render_state *output,
                                         uint32_t width, uint32_t height, size_t *out_copied) {
    uint32_t i, row;
    size_t copied = 0u;
    bool fresh = !output->has_snapshot;
    if (t->layout.count == 0u) {
        if (width != 0u || height != 0u) {
            cleartty_status status = cleartty_render_source_backend_cell_metrics(&t->backend, t->source, width, height);
            if (status != CLEARTTY_OK) return status;
        }
        return cleartty_render_source_backend_sync(&t->backend, t->source, output, out_copied);
    }
    cleartty_image_draw_clear(&output->images);
    output->frame_delay_ms = UINT32_MAX;
    if (fresh) {
        size_t cell;
        for (cell = 0u; cell < (size_t)output->rows * output->cols; ++cell)
            output->cells[cell] = (cleartty_cell){' ', UINT32_C(0xffffffff), UINT32_C(0x404040ff), 0u, 1u, 0u};
        for (row = 0u; row < output->rows; ++row)
            output->dirty_words[row / 64u] |= UINT64_C(1) << (row % 64u);
    }
    for (i = 0u; i < t->layout.count; ++i) {
        const cleartty_render_pane *p = &t->layout.panes[i];
        cleartty_render_state *s = &t->pane_states[i];
        size_t changed;
        cleartty_status status = CLEARTTY_OK;
        if (width != 0u || height != 0u)
            status = cleartty_render_source_backend_cell_metrics(&t->backend, p->termio, width, height);
        if (status == CLEARTTY_OK) status = cleartty_render_source_backend_sync(&t->backend, p->termio, s, &changed);
        if (status != CLEARTTY_OK) return status;
        if (s->frame_delay_ms < output->frame_delay_ms)
            output->frame_delay_ms = s->frame_delay_ms;
        for (size_t image = 0u; image < s->images.count; ++image) {
            cleartty_image_draw draw = s->images.draws[image];
            draw.x += (float)p->col; draw.y += (float)p->row;
            draw.clip_x += (float)p->col; draw.clip_y += (float)p->row;
            status = cleartty_image_draw_append(&output->images, &draw);
            if (status != CLEARTTY_OK) return status;
        }
        for (row = 0u; row < p->rows; ++row) if (cleartty_render_state_row_dirty(s, row)) {
            uint32_t col;
            for (col = 0u; col < s->cols; ++col) {
                cleartty_cell cell = s->cells[(size_t)row * s->cols + col];
                status = cleartty_grapheme_store_import(output->graphemes, output->cells,
                    (size_t)output->rows * output->cols, s->graphemes,
                    cell.codepoint, &cell.codepoint);
                if (status != CLEARTTY_OK) return status;
                output->cells[(size_t)(p->row + row) * output->cols + p->col + col] = cell;
            }
            output->dirty_words[(p->row + row) / 64u] |= UINT64_C(1) << ((p->row + row) % 64u);
            ++copied;
        }
        cleartty_render_state_mark_clean(s);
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
    output->dirty = fresh ? CLEARTTY_DIRTY_FULL : copied != 0u ? CLEARTTY_DIRTY_PARTIAL : CLEARTTY_DIRTY_NONE;
    *out_copied = fresh && copied == 0u ? output->rows : copied;
    return CLEARTTY_OK;
}

cleartty_status cleartty_render_scene_sync(cleartty_render_scene *scene, cleartty_render_state *output,
                                 uint32_t cell_width, uint32_t cell_height, size_t *out_copied) {
    if (!render_scene_ready(scene)) return CLEARTTY_INVALID_STATE;
    if (output == NULL || out_copied == NULL || output->cells == NULL ||
        output->dirty_words == NULL || output->graphemes == NULL ||
        (cell_width == 0u) != (cell_height == 0u) || cell_width > 4096u || cell_height > 4096u ||
        (scene->layout.count != 0u && (output->rows != scene->layout.rows || output->cols != scene->layout.cols)))
        return CLEARTTY_INVALID_ARGUMENT;
    size_t copied = 0u;
    cleartty_status status = render_scene_copy(scene, output, cell_width, cell_height, &copied);
    if (status != CLEARTTY_OK) { scene->failed = true; return status; }
    *out_copied = copied;
    return CLEARTTY_OK;
}
