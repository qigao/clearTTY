#include "terminal_font.h"

#include "../../platform/font_file_internal.h"
#include "../../common/allocation_internal.h"
#include <cleartty/font.h>
#include <cleartty/glyph_batch.h>
#include <cleartty/workspace.h>

enum { GTY_CANVAS_ATLAS_EDGE = 4096, GTY_CANVAS_MAX_CELL_PIXELS = 4096 };

const char *canvas_font_open(const char *path, uint32_t pixel_height, int ligatures,
    gty_font **out_font) {
    const stl_allocator allocator = gty_heap_allocator();
    gty_owned_bytes file = {0};
    const gty_font_options options = {
        .pixel_height = pixel_height, .atlas_width = GTY_CANVAS_ATLAS_EDGE,
        .atlas_height = GTY_CANVAS_ATLAS_EDGE, .max_columns = GTY_CANVAS_MAX_COLS,
        .ligatures = ligatures != 0
    };
    gty_status status = gty_native_font_file_read(allocator, path, &file);
    if (status == GTY_OK) status = gty_font_create(allocator, file.bytes, &options, out_font);
    gty_owned_bytes_destroy(&file);
    return status == GTY_OK ? NULL : gty_status_string(status);
}

const char *canvas_font_atlases(const gty_font *font, canvas_atlas_set *out) {
    gty_font_metrics metrics;
    gty_status status = gty_font_get_metrics(font, &metrics);
    if (status != GTY_OK) return gty_status_string(status);
    if (metrics.cell_width == 0 || metrics.cell_height == 0 ||
        metrics.cell_width > GTY_CANVAS_MAX_CELL_PIXELS || metrics.cell_height > GTY_CANVAS_MAX_CELL_PIXELS)
        return gty_status_string(GTY_CAPACITY_EXCEEDED);
    canvas_atlas_set atlases = {.cell_width = metrics.cell_width, .cell_height = metrics.cell_height};
    status = gty_font_get_atlas_count(font, &atlases.count);
    if (status != GTY_OK) return gty_status_string(status);
    if (atlases.count == 0 || atlases.count > GTY_FONT_ATLAS_MAX) return gty_status_string(GTY_INVALID_DATA);
    for (size_t i = 0; i < atlases.count; ++i) {
        gty_font_atlas atlas;
        status = gty_font_get_atlas_at(font, i, &atlas);
        if (status != GTY_OK) return gty_status_string(status);
        const bool rgba = atlas.format == GTY_ATLAS_RGBA8;
        atlases.slots[i] = (canvas_atlas){atlas.pixels, atlas.length, atlas.width, atlas.height, rgba ? 4 : 1};
        if (rgba) atlases.rgba_mask |= UINT32_C(1) << i;
    }
    *out = atlases;
    return NULL;
}

void canvas_font_close(gty_font *font) {
    gty_font_destroy(font);
}

struct canvas_caption { gty_screen screen; gty_render_state snapshot; };

const char *canvas_caption_open(struct canvas_caption **out) {
    const stl_allocator allocator = gty_heap_allocator();
    void *storage = NULL;
    size_t bytes = 0;
    gty_status status = gty_array_allocate(allocator, 1, sizeof(struct canvas_caption), &storage, &bytes);
    if (status != GTY_OK) return gty_status_string(status);
    struct canvas_caption *caption = storage;
    const uint32_t width = 2u * GTY_WORKSPACE_MAX_NAME_UNITS + 1u;
    status = gty_screen_init(allocator, &caption->screen, 1, width);
    if (status == GTY_OK) status = gty_render_state_init(allocator, &caption->snapshot, 1, width);
    if (status != GTY_OK) {
        canvas_caption_close(caption);
        return gty_status_string(status);
    }
    *out = caption;
    return NULL;
}

void canvas_caption_close(struct canvas_caption *caption) {
    if (!caption) return;
    gty_render_state_destroy(&caption->snapshot);
    gty_screen_destroy(&caption->screen);
    const stl_allocator allocator = gty_heap_allocator();
    allocator.deallocate(allocator.context, caption, sizeof(*caption));
}

const char *canvas_caption_prepare(struct canvas_caption *caption, vstr text,
    uint32_t *columns, const gty_render_state **snapshot) {
    if (text.len > GTY_WORKSPACE_MAX_NAME_BYTES) return gty_status_string(GTY_CAPACITY_EXCEEDED);
    gty_screen_reset(&caption->screen);
    while (text.len) {
        uint32_t scalar = 0;
        if (!vstr_utf8_next(&text, &scalar)) return gty_status_string(GTY_INVALID_DATA);
        const gty_status status = gty_screen_put(&caption->screen, scalar);
        if (status != GTY_OK) return gty_status_string(status);
    }
    *columns = caption->screen.cursor_col;
    if (snapshot) {
        size_t rows = 0;
        const gty_status status = gty_render_state_sync(&caption->snapshot, &caption->screen, &rows);
        if (status != GTY_OK) return gty_status_string(status);
        *snapshot = &caption->snapshot;
    }
    return NULL;
}

const char *canvas_font_draw(gty_font *font, const canvas_atlas_set *atlas,
    const gty_render_state *snapshot, canvas_glyph_fn draw, void *context) {
    if (snapshot->cols > GTY_CANVAS_MAX_COLS) return gty_status_string(GTY_CAPACITY_EXCEEDED);
    gty_cell_text cells[GTY_CANVAS_MAX_COLS];
    const gty_glyph_layout layout = {
        .cols = snapshot->cols, .rows = snapshot->rows,
        .cell_width = atlas->cell_width, .cell_height = atlas->cell_height,
        .atlas_width = atlas->slots[0].width, .atlas_height = atlas->slots[0].height,
        .atlas_count = atlas->count, .rgba_mask = atlas->rgba_mask
    };
    for (uint32_t row = 0; row < snapshot->rows; ++row) {
        size_t count = 0;
        uint64_t paint_work;
        gty_status status = gty_font_build_row(font, snapshot, row, cells, layout.cols, &count);
        if (status != GTY_OK) return gty_status_string(status);
        for (size_t i = 0; i < count; ++i) {
            if ((cells[i].flags & GTY_CELL_LAYERED_COLOR) != 0u)
                return "gCanvas shaped text does not support layered glyph paints";
        }
        status = gty_glyph_batch_validate(&layout, cells, count, &paint_work);
        if (status != GTY_OK) return gty_status_string(status);
        for (size_t i = 0; i < count; ++i) {
            const gty_cell_text *cell = &cells[i];
            const gty_glyph_rect rect = gty_glyph_destination(&layout, cell);
            if (!rect.width || !rect.height || !cell->glyph_w || !cell->glyph_h) continue;
            const canvas_glyph glyph = {rect.x, rect.y, rect.width, rect.height,
                cell->glyph_x, cell->glyph_y, cell->glyph_w, cell->glyph_h, cell->atlas,
                {cell->color[0], cell->color[1], cell->color[2], cell->color[3]},
                (cell->flags & GTY_CELL_COLOR_GLYPH) != 0u};
            if (!draw(context, &glyph)) return gty_status_string(GTY_CALLBACK_ERROR);
        }
    }
    return NULL;
}
