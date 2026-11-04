#include "screen_internal.h"
#include "hyperlink_internal.h"
#include "grapheme_internal.h"

typedef struct gty_url_point { uint32_t row, col; } gty_url_point;

static int gty_url_compare(gty_url_point a, gty_url_point b) {
    if (a.row != b.row) return a.row < b.row ? -1 : 1;
    return a.col == b.col ? 0 : a.col < b.col ? -1 : 1;
}

static gty_status gty_url_read(const gty_screen *screen, gty_url_point point,
    gty_grapheme_view *out_text, bool *out_delimiter) {
    const gty_cell *cells; gty_row_state state;
    gty_status status = gty_screen_text_row(screen, point.row, &cells, &state);
    if (status != GTY_OK) return status;
    if (point.col >= screen->cols || gty_cell_is_continuation(&cells[point.col]) ||
        (cells[point.col].width != 1u && cells[point.col].width != 2u) ||
        cells[point.col].width > screen->cols - point.col) return GTY_INVALID_DATA;
    status = gty_grapheme_decode(screen->graphemes, &cells[point.col].codepoint, out_text);
    if (status != GTY_OK) return status;
    uint32_t c = out_text->scalars[0];
    *out_delimiter = (cells[point.col].attrs >> GTY_ATTR_LINK_SHIFT) != 0u ||
        gty_link_text_delimiter(c);
    return GTY_OK;
}

/* A point always addresses a whole-cell owner. Only recorded soft connections
 * cross rows; the contributed prefix excludes padding before a wide glyph. */
static gty_status gty_url_step(const gty_screen *screen, gty_url_point *point,
    bool forward, bool *out_moved) {
    const gty_cell *cells; gty_row_state state;
    gty_url_point next = *point;
    gty_status status = gty_screen_text_row(screen, next.row, &cells, &state);
    if (status != GTY_OK) return status;
    *out_moved = false;
    uint32_t end = state.wrap_at != 0u ? state.wrap_at : screen->cols;
    if (next.col >= end || gty_cell_is_continuation(&cells[next.col]) ||
        (cells[next.col].width != 1u && cells[next.col].width != 2u) ||
        cells[next.col].width > end - next.col) return GTY_INVALID_DATA;
    if (forward) {
        next.col += cells[next.col].width;
        if (next.col == end) {
            uint32_t total = screen->rows + (screen->alternate_active ? 0u : screen->history_count);
            if (state.wrap_at == 0u || next.row + 1u == total) return GTY_OK;
            ++next.row; next.col = 0u;
        }
    } else if (next.col != 0u) --next.col;
    else {
        if (next.row == 0u) return GTY_OK;
        status = gty_screen_text_row(screen, next.row - 1u, &cells, &state);
        if (status != GTY_OK) return status;
        if (state.wrap_at == 0u) return GTY_OK;
        --next.row; next.col = state.wrap_at - 1u;
    }
    status = gty_screen_text_row(screen, next.row, &cells, &state);
    if (status != GTY_OK) return status;
    if (gty_cell_is_continuation(&cells[next.col])) {
        if (next.col == 0u || cells[next.col - 1u].width != 2u) return GTY_INVALID_DATA;
        --next.col;
    }
    *point = next; *out_moved = true;
    return GTY_OK;
}

gty_status gty_screen_plain_hyperlink(const gty_screen *screen, uint32_t row, uint32_t col,
    char *destination, size_t *out_length) {
    uint32_t top = screen->alternate_active ? 0u : screen->history_count - screen->view_offset;
    gty_url_point hit = {top + row, col}, first, last, point;
    gty_grapheme_view text; bool delimiter, moved;
    const gty_cell *cell = gty_screen_logical_cell(screen, hit.row, hit.col);
    if (gty_cell_is_continuation(cell)) {
        if (hit.col == 0u) return GTY_INVALID_DATA;
        --hit.col;
    }
    gty_status status = gty_url_read(screen, hit, &text, &delimiter);
    if (status != GTY_OK) return status;
    *out_length = 0u;
    if (delimiter) return GTY_OK;
    first = last = hit;
    unsigned scanned = 1u;
    for (;;) {
        point = first;
        status = gty_url_step(screen, &point, false, &moved);
        if (status != GTY_OK) return status;
        if (!moved) break;
        status = gty_url_read(screen, point, &text, &delimiter);
        if (status != GTY_OK) return status;
        if (delimiter) break;
        if (++scanned > GTY_MAX_SCREEN_COLS) return GTY_OK;
        first = point;
    }
    for (;;) {
        point = last;
        status = gty_url_step(screen, &point, true, &moved);
        if (status != GTY_OK) return status;
        if (!moved) return GTY_OK; /* Unresolved full right edge: never open a prefix. */
        status = gty_url_read(screen, point, &text, &delimiter);
        if (status != GTY_OK) return status;
        if (delimiter) break;
        if (++scanned > GTY_MAX_SCREEN_COLS) return GTY_OK;
        last = point;
    }
    for (;;) {
        status = gty_url_read(screen, first, &text, &delimiter);
        if (status != GTY_OK) return status;
        uint32_t c = text.scalars[0];
        if (!gty_link_text_wrapper(c)) break;
        if (gty_url_compare(first, last) == 0) return GTY_OK;
        status = gty_url_step(screen, &first, true, &moved);
        if (status != GTY_OK) return status;
        if (!moved) return GTY_INVALID_DATA;
    }
    int parens = 0, brackets = 0, braces = 0;
    point = first;
    for (;;) {
        status = gty_url_read(screen, point, &text, &delimiter);
        if (status != GTY_OK) return status;
        uint32_t c = text.scalars[0];
        if (c == '(') ++parens; else if (c == ')') --parens;
        if (c == '[') ++brackets; else if (c == ']') --brackets;
        if (c == '{') ++braces; else if (c == '}') --braces;
        if (gty_url_compare(point, last) == 0) break;
        status = gty_url_step(screen, &point, true, &moved);
        if (status != GTY_OK) return status;
        if (!moved) return GTY_INVALID_DATA;
    }
    for (;;) {
        status = gty_url_read(screen, last, &text, &delimiter);
        if (status != GTY_OK) return status;
        uint32_t c = text.scalars[0];
        if (c == ')' && parens < 0) ++parens;
        else if (c == ']' && brackets < 0) ++brackets;
        else if (c == '}' && braces < 0) ++braces;
        else if (c != '.' && c != ',' && c != ';' && c != ':' && c != '!') break;
        if (gty_url_compare(first, last) == 0) return GTY_OK;
        status = gty_url_step(screen, &last, false, &moved);
        if (status != GTY_OK) return status;
        if (!moved) return GTY_INVALID_DATA;
    }
    if (gty_url_compare(hit, first) < 0 || gty_url_compare(hit, last) > 0) return GTY_OK;
    size_t length = 0u;
    point = first;
    for (;;) {
        status = gty_url_read(screen, point, &text, &delimiter);
        if (status != GTY_OK) return status;
        for (size_t i = 0u; i < text.length; ++i) {
            size_t bytes = gty_grapheme_utf8(text.scalars[i], NULL);
            if (bytes > GTY_LINK_MAX_BYTES - length) return GTY_OK;
            (void)gty_grapheme_utf8(text.scalars[i], destination + length); length += bytes;
        }
        if (gty_url_compare(point, last) == 0) break;
        status = gty_url_step(screen, &point, true, &moved);
        if (status != GTY_OK) return status;
        if (!moved) return GTY_INVALID_DATA;
    }
    destination[length] = '\0';
    if (gty_hyperlink_uri_allowed(vstr_from_buf(destination, length))) *out_length = length;
    return GTY_OK;
}
