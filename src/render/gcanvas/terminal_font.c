#include "terminal_font.h"

#include "../../platform/file_internal.h"
#include "../../font/source_internal.h"
#include "../../common/allocation_internal.h"
#include "../../font/font_render_internal.h"
#include <cleartty/font.h>
#include <cleartty/glyph_batch.h>
#include <cleartty/render_scene.h>
#include <cleartty/workspace.h>

enum { CANVAS_ATLAS_EDGE = 4096, CANVAS_MAX_CELL_PIXELS = 4096 };

const char *canvas_font_open(const char *path, uint32_t pixel_height, int ligatures,
    cleartty_font **out_font) {
    const stl_allocator allocator = cleartty_heap_allocator();
    cleartty_owned_bytes file = {0};
    const cleartty_font_options options = {
        .pixel_height = pixel_height, .atlas_width = CANVAS_ATLAS_EDGE,
        .atlas_height = CANVAS_ATLAS_EDGE, .max_columns = CANVAS_MAX_COLS,
        .ligatures = ligatures != 0
    };
    cleartty_status status = read_regular_file(allocator, path, FONT_SOURCE_BYTES, &file);
    if (status == CLEARTTY_OK) status = cleartty_font_create(allocator, file.bytes, &options, out_font);
    cleartty_owned_bytes_destroy(&file);
    return status == CLEARTTY_OK ? NULL : cleartty_status_string(status);
}

const char *canvas_font_atlases(const cleartty_font *font, canvas_atlas_set *out) {
    cleartty_font_metrics metrics;
    cleartty_status status = cleartty_font_get_metrics(font, &metrics);
    if (status != CLEARTTY_OK) return cleartty_status_string(status);
    if (metrics.cell_width == 0 || metrics.cell_height == 0 ||
        metrics.cell_width > CANVAS_MAX_CELL_PIXELS || metrics.cell_height > CANVAS_MAX_CELL_PIXELS)
        return cleartty_status_string(CLEARTTY_CAPACITY_EXCEEDED);
    canvas_atlas_set atlases = {.cell_width = metrics.cell_width, .cell_height = metrics.cell_height};
    status = cleartty_font_get_atlas_count(font, &atlases.count);
    if (status != CLEARTTY_OK) return cleartty_status_string(status);
    if (atlases.count == 0 || atlases.count > CLEARTTY_FONT_ATLAS_MAX) return cleartty_status_string(CLEARTTY_INVALID_DATA);
    for (size_t i = 0; i < atlases.count; ++i) {
        cleartty_font_atlas atlas;
        status = cleartty_font_get_atlas_at(font, i, &atlas);
        if (status != CLEARTTY_OK) return cleartty_status_string(status);
        const bool rgba = atlas.format == CLEARTTY_ATLAS_RGBA8;
        atlases.slots[i] = (canvas_atlas){atlas.pixels, atlas.length, atlas.width, atlas.height, rgba ? 4 : 1};
        if (rgba) atlases.rgba_mask |= UINT32_C(1) << i;
    }
    *out = atlases;
    return NULL;
}

void canvas_font_close(cleartty_font *font) {
    cleartty_font_destroy(font);
}

vstr canvas_font_mtsdf_source(const cleartty_font *font, size_t atlas) {
    return font_mtsdf_source(font, atlas);
}

struct canvas_caption { cleartty_screen screen; cleartty_render_state snapshot; };

const char *canvas_caption_open(struct canvas_caption **out) {
    const stl_allocator allocator = cleartty_heap_allocator();
    void *storage = NULL;
    size_t bytes = 0;
    cleartty_status status = array_allocate(allocator, 1, sizeof(struct canvas_caption), &storage, &bytes);
    if (status != CLEARTTY_OK) return cleartty_status_string(status);
    struct canvas_caption *caption = storage;
    const uint32_t width = 2u * CLEARTTY_WORKSPACE_MAX_NAME_UNITS + 1u;
    status = cleartty_screen_init(allocator, &caption->screen, 1, width);
    if (status == CLEARTTY_OK) status = cleartty_render_state_init(allocator, &caption->snapshot, 1, width);
    if (status != CLEARTTY_OK) {
        canvas_caption_close(caption);
        return cleartty_status_string(status);
    }
    *out = caption;
    return NULL;
}

void canvas_caption_close(struct canvas_caption *caption) {
    if (!caption) return;
    cleartty_render_state_destroy(&caption->snapshot);
    cleartty_screen_destroy(&caption->screen);
    const stl_allocator allocator = cleartty_heap_allocator();
    allocator.deallocate(allocator.context, caption, sizeof(*caption));
}

const char *canvas_caption_prepare(struct canvas_caption *caption, vstr text,
    uint32_t *columns, const cleartty_render_state **snapshot) {
    if (text.len > CLEARTTY_WORKSPACE_MAX_NAME_BYTES) return cleartty_status_string(CLEARTTY_CAPACITY_EXCEEDED);
    cleartty_screen_reset(&caption->screen);
    while (text.len) {
        uint32_t scalar = 0;
        if (!vstr_utf8_next(&text, &scalar)) return cleartty_status_string(CLEARTTY_INVALID_DATA);
        const cleartty_status status = cleartty_screen_put(&caption->screen, scalar);
        if (status != CLEARTTY_OK) return cleartty_status_string(status);
    }
    *columns = caption->screen.cursor_col;
    if (snapshot) {
        size_t rows = 0;
        const cleartty_status status = cleartty_render_state_sync(&caption->snapshot, &caption->screen, &rows);
        if (status != CLEARTTY_OK) return cleartty_status_string(status);
        *snapshot = &caption->snapshot;
    }
    return NULL;
}

/* Store the parallel arrays in one allocation, with the outline data after the cells. */
enum { GLYPH_BYTES = sizeof(cleartty_cell_text) + sizeof(font_mtsdf_glyph) };
_Static_assert(sizeof(cleartty_cell_text) % _Alignof(font_mtsdf_glyph) == 0, "unaligned glyph details");

void canvas_glyph_buffer_destroy(canvas_glyph_buffer *buffer) {
    if (!buffer->cells) return;
    const stl_allocator allocator = cleartty_heap_allocator();
    allocator.deallocate(allocator.context, buffer->cells, buffer->capacity * GLYPH_BYTES);
    *buffer = (canvas_glyph_buffer){0};
}

static cleartty_status reserve_glyphs(canvas_glyph_buffer *buffer, size_t capacity) {
    if (capacity <= buffer->capacity) return CLEARTTY_OK;
    if (capacity > CLEARTTY_RENDER_MAX_GRID_CELLS) return CLEARTTY_CAPACITY_EXCEEDED;
    void *storage = NULL;
    size_t bytes = 0;
    cleartty_status status = array_allocate(cleartty_heap_allocator(), capacity, GLYPH_BYTES, &storage, &bytes);
    if (status != CLEARTTY_OK) return status;
    canvas_glyph_buffer_destroy(buffer);
    buffer->cells = storage;
    buffer->details = (font_mtsdf_glyph *)(buffer->cells + capacity);
    buffer->capacity = capacity;
    return CLEARTTY_OK;
}

const char *canvas_font_draw(cleartty_font *font, const canvas_atlas_set *atlas,
    const cleartty_render_state *snapshot, canvas_glyph_buffer *buffer,
    int use_mtsdf, canvas_glyph_fn draw, void *context) {
    if (snapshot->cols > CANVAS_MAX_COLS) return cleartty_status_string(CLEARTTY_CAPACITY_EXCEEDED);
    cleartty_status status = reserve_glyphs(buffer, CANVAS_MAX_COLS);
    if (status != CLEARTTY_OK) return cleartty_status_string(status);
    const cleartty_glyph_layout layout = {
        .cols = snapshot->cols, .rows = snapshot->rows,
        .cell_width = atlas->cell_width, .cell_height = atlas->cell_height,
        .atlas_width = atlas->slots[0].width, .atlas_height = atlas->slots[0].height,
        .atlas_count = atlas->count, .rgba_mask = atlas->rgba_mask
    };
    for (uint32_t row = 0; row < snapshot->rows; ++row) {
        size_t count = 0;
        status = font_build_row(font, snapshot, row, buffer->cells,
            use_mtsdf ? buffer->details : NULL, buffer->capacity, &count);
        /* Only an output shortage reports a completed row's required count. */
        if (status == CLEARTTY_CAPACITY_EXCEEDED && count > buffer->capacity) {
            status = reserve_glyphs(buffer, count);
            if (status != CLEARTTY_OK) return cleartty_status_string(status);
            status = font_build_row(font, snapshot, row, buffer->cells,
                use_mtsdf ? buffer->details : NULL, buffer->capacity, &count);
        }
        if (status != CLEARTTY_OK) return cleartty_status_string(status);
        const cleartty_cell_text *cells = buffer->cells;
        for (size_t i = 0; i < count; ++i) {
            if ((cells[i].flags & CLEARTTY_CELL_LAYERED_COLOR) != 0u)
                return "gCanvas shaped text does not support layered glyph paints";
        }
        /* Each batch must fit the grid, even for a one-row pane. Validate
         * the layout even on empty rows and all glyphs before drawing. */
        size_t start = 0;
        do {
            const size_t remaining = count - start;
            const size_t batch = remaining < layout.cols ? remaining : layout.cols;
            uint64_t paint_work;
            status = cleartty_glyph_batch_validate(&layout, cells + start, batch, &paint_work);
            if (status != CLEARTTY_OK) return cleartty_status_string(status);
            start += batch;
        } while (start < count);
        for (size_t i = 0; i < count; ++i) {
            const cleartty_cell_text *cell = &cells[i];
            const cleartty_glyph_rect rect = cleartty_glyph_destination(&layout, cell);
            if (!rect.width || !rect.height || !cell->glyph_w || !cell->glyph_h) continue;
            const font_mtsdf_glyph outline = use_mtsdf ? buffer->details[i] : (font_mtsdf_glyph){0};
            const canvas_glyph glyph = {rect.x, rect.y, rect.width, rect.height,
                cell->glyph_x, cell->glyph_y, cell->glyph_w, cell->glyph_h, cell->atlas,
                {cell->color[0], cell->color[1], cell->color[2], cell->color[3]},
                (cell->flags & CLEARTTY_CELL_COLOR_GLYPH) != 0u,
                outline.scalar, outline.bitmap_left, outline.bitmap_top};
            if (!draw(context, &glyph)) return cleartty_status_string(CLEARTTY_CALLBACK_ERROR);
        }
    }
    return NULL;
}
