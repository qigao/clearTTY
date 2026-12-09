#ifndef CLEARTTY_TEST_HEADLESS_FRAME_FIXTURE_H
#define CLEARTTY_TEST_HEADLESS_FRAME_FIXTURE_H

#include "png_fixture.h"
#include <cleartty/render.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <hb-ft.h>
#include <limits.h>
#include <string.h>

enum { HEADLESS_ROWS = 6, HEADLESS_COLS = 40 };

typedef struct headless_frame {
    cleartty_cell_text cells[HEADLESS_ROWS][HEADLESS_COLS];
    size_t counts[HEADLESS_ROWS];
    cleartty_cell_text flat[HEADLESS_ROWS * HEADLESS_COLS];
    size_t count;
    cleartty_recording_backend recording;
} headless_frame;

static cleartty_status headless_record(headless_frame *frame, cleartty_render_state *state,
    uint32_t clear, size_t *out_rebuilt) {
    uint32_t row;
    size_t rebuilt = 0u, count = 0u;
    cleartty_pass pass;
    cleartty_render_backend backend;
    cleartty_status status;
    if (frame == NULL || state == NULL || out_rebuilt == NULL || state->rows == 0u ||
        state->rows > HEADLESS_ROWS || state->cols == 0u || state->cols > HEADLESS_COLS)
        return CLEARTTY_INVALID_ARGUMENT;
    for (row = 0u; row < state->rows; ++row) {
        if (cleartty_render_state_row_dirty(state, row)) {
            status = cleartty_cell_builder_build_row(state, row, frame->cells[row], HEADLESS_COLS, &frame->counts[row]);
            if (status != CLEARTTY_OK) return status;
            cleartty_render_state_mark_row_clean(state, row); ++rebuilt;
        }
        if (frame->counts[row] > HEADLESS_COLS) return CLEARTTY_INVALID_DATA;
        memcpy(frame->flat + count, frame->cells[row], frame->counts[row] * sizeof(*frame->flat));
        count += frame->counts[row];
    }
    frame->count = count;
    status = cleartty_frame_build(&pass, clear, (uint32_t)count);
    if (status != CLEARTTY_OK) return status;
    backend = cleartty_recording_backend_view(&frame->recording);
    status = cleartty_render_frame(&backend, &pass);
    if (status != CLEARTTY_OK) return status;
    *out_rebuilt = rebuilt;
    return CLEARTTY_OK;
}

static void headless_color(uint32_t packed, uint8_t rgba[4]) {
    rgba[0] = (uint8_t)(packed >> 24u); rgba[1] = (uint8_t)(packed >> 16u);
    rgba[2] = (uint8_t)(packed >> 8u); rgba[3] = (uint8_t)packed;
}

static cleartty_status headless_glyph(FT_Face face, const cleartty_render_state *state,
    const cleartty_cell_text *record, UINT cell_width, UINT cell_height, int baseline,
    uint8_t *pixels, UINT width, UINT height, FT_UInt glyph, int offset_x, int offset_y) {
    FT_Bitmap *bitmap;
    uint8_t foreground[4];
    uint32_t x, y;
    const cleartty_cell *cell;
    if (record->grid_x >= state->cols || record->grid_y >= state->rows || record->atlas != 0u ||
        record->glyph_y != 0u || record->glyph_w != 1u || record->glyph_h != 1u ||
        record->bearing_x != 0 || record->bearing_y != 0 ||
        (record->flags & ~(unsigned)CLEARTTY_ATTR_STYLE_MASK) != 0u) return CLEARTTY_INVALID_DATA;
    if (glyph == 0u || FT_Load_Glyph(face, glyph, FT_LOAD_DEFAULT | FT_LOAD_NO_BITMAP) != 0 ||
        FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL) != 0) return CLEARTTY_INVALID_DATA;
    bitmap = &face->glyph->bitmap;
    if (bitmap->width == 0u || bitmap->rows == 0u) return CLEARTTY_OK;
    if (bitmap->pixel_mode != FT_PIXEL_MODE_GRAY || bitmap->num_grays != 256u ||
        bitmap->pitch < 0 || (unsigned)bitmap->pitch < bitmap->width) return CLEARTTY_INVALID_DATA;
    cell = cleartty_render_state_cell(state, record->grid_y, record->grid_x);
    memcpy(foreground, record->color, sizeof(foreground));
    if ((record->flags & CLEARTTY_ATTR_INVERSE) != 0u) headless_color(cell->background, foreground);
    if (foreground[3] != 255u) return CLEARTTY_INVALID_DATA;
    for (y = 0u; y < bitmap->rows; ++y) {
        int64_t target_y = (int64_t)record->grid_y * cell_height + baseline - face->glyph->bitmap_top + y - offset_y;
        if (target_y < 0 || target_y >= height) continue;
        for (x = 0u; x < bitmap->width; ++x) {
            int64_t target_x = (int64_t)record->grid_x * cell_width + face->glyph->bitmap_left + x + offset_x;
            uint32_t coverage;
            unsigned channel;
            uint8_t *destination;
            if (target_x < 0 || target_x >= width) continue;
            coverage = bitmap->buffer[(size_t)y * (size_t)bitmap->pitch + x];
            destination = pixels + ((size_t)target_y * width + (size_t)target_x) * 4u;
            for (channel = 0u; channel < 3u; ++channel)
                destination[channel] = (uint8_t)((coverage * foreground[channel] +
                    (255u - coverage) * destination[channel] + 127u) / 255u);
        }
    }
    return CLEARTTY_OK;
}

static cleartty_status headless_paint(const headless_frame *frame, const cleartty_render_state *state,
    FT_Face face, UINT cell_width, UINT cell_height, int baseline, uint8_t *pixels,
    UINT width, UINT height, size_t capacity) {
    const cleartty_pass *pass;
    uint32_t step;
    if (frame == NULL || state == NULL || face == NULL || pixels == NULL ||
        !test_png_size(width, height, 4u) || capacity < (size_t)width * height * 4u ||
        state->rows == 0u || state->rows > HEADLESS_ROWS || state->cols == 0u ||
        state->cols > HEADLESS_COLS || cell_width == 0u || cell_height == 0u ||
        (uint64_t)state->cols * cell_width != width || (uint64_t)state->rows * cell_height != height)
        return CLEARTTY_INVALID_ARGUMENT;
    if (frame->recording.pass_count != 1u || frame->count > HEADLESS_ROWS * HEADLESS_COLS)
        return CLEARTTY_INVALID_STATE;
    pass = &frame->recording.passes[0];
    if (pass->step_count != 3u || pass->steps[0].kind != CLEARTTY_STEP_BACKGROUND ||
        pass->steps[1].kind != CLEARTTY_STEP_CELL_BACKGROUND || pass->steps[2].kind != CLEARTTY_STEP_CELL_TEXT)
        return CLEARTTY_INVALID_DATA;
    for (step = 0u; step < pass->step_count; ++step) {
        const cleartty_step *draw = &pass->steps[step];
        if (step < 2u && (draw->first != 0u || draw->count != 1u)) return CLEARTTY_INVALID_DATA;
        if (draw->kind == CLEARTTY_STEP_BACKGROUND) {
            uint8_t clear[4]; size_t i;
            headless_color(pass->clear_rgba, clear);
            if (clear[3] != 255u) return CLEARTTY_INVALID_DATA;
            for (i = 0u; i < (size_t)width * height; ++i) memcpy(pixels + i * 4u, clear, 4u);
        } else if (draw->kind == CLEARTTY_STEP_CELL_BACKGROUND) {
            uint32_t row, col;
            for (row = 0u; row < state->rows; ++row) {
                for (col = 0u; col < state->cols; ++col) {
                    const cleartty_cell *cell = cleartty_render_state_cell(state, row, col);
                    uint32_t packed = (cell->attrs & CLEARTTY_ATTR_INVERSE) != 0u ? cell->foreground : cell->background;
                    uint8_t background[4]; UINT x, y;
                    headless_color(packed, background);
                    if (background[3] != 255u) return CLEARTTY_INVALID_DATA;
                    for (y = 0u; y < cell_height; ++y)
                        for (x = 0u; x < cell_width; ++x)
                            memcpy(pixels + (((size_t)row * cell_height + y) * width +
                                (size_t)col * cell_width + x) * 4u, background, 4u);
                }
            }
        } else {
            size_t i;
            if (draw->first > frame->count || draw->count > frame->count - draw->first) return CLEARTTY_INVALID_DATA;
            for (i = draw->first; i < (size_t)draw->first + draw->count; ++i) {
                const cleartty_cell_text *record = &frame->flat[i];
                const cleartty_cell *cell = cleartty_render_state_cell(state, record->grid_y, record->grid_x);
                cleartty_grapheme_view text;
                cleartty_status status;
                if (cell == NULL || cleartty_grapheme_decode(state->graphemes, &cell->codepoint, &text) != CLEARTTY_OK)
                    return CLEARTTY_INVALID_DATA;
                if (text.length > 1u) {
                    hb_font_t *font = hb_ft_font_create_referenced(face);
                    hb_buffer_t *buffer = hb_buffer_create();
                    unsigned glyph_count, j;
                    int64_t advance = 0;
                    hb_glyph_info_t *info;
                    hb_glyph_position_t *positions;
                    status = CLEARTTY_OK;
                    if (text.length > (size_t)draw->first + draw->count - i) status = CLEARTTY_INVALID_DATA;
                    for (size_t scalar = 0u; status == CLEARTTY_OK && scalar < text.length; ++scalar) {
                        const cleartty_cell_text *part = &frame->flat[i + scalar];
                        if (part->grid_x != record->grid_x || part->grid_y != record->grid_y ||
                            part->glyph_x != text.scalars[scalar]) status = CLEARTTY_INVALID_DATA;
                        hb_buffer_add(buffer, text.scalars[scalar], 0u);
                    }
                    hb_buffer_set_content_type(buffer, HB_BUFFER_CONTENT_TYPE_UNICODE);
                    hb_buffer_guess_segment_properties(buffer);
                    hb_shape(font, buffer, NULL, 0u);
                    if (!hb_buffer_allocation_successful(buffer)) status = CLEARTTY_OUT_OF_MEMORY;
                    info = hb_buffer_get_glyph_infos(buffer, &glyph_count);
                    positions = hb_buffer_get_glyph_positions(buffer, NULL);
                    for (j = 0u; status == CLEARTTY_OK && j < glyph_count; ++j) {
                        status = headless_glyph(face, state, record, cell_width, cell_height,
                            baseline, pixels, width, height, info[j].codepoint,
                            (int)((advance + positions[j].x_offset) / 64), positions[j].y_offset / 64);
                        advance += positions[j].x_advance;
                    }
                    hb_buffer_destroy(buffer); hb_font_destroy(font);
                    i += text.length - 1u;
                } else status = headless_glyph(face, state, record, cell_width,
                    cell_height, baseline, pixels, width, height, FT_Get_Char_Index(face, record->glyph_x), 0, 0);
                if (status != CLEARTTY_OK) return status;
            }
        }
    }
    return CLEARTTY_OK;
}

#endif
