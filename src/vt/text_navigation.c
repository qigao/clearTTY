#include <cleartty/text_navigation.h>
#include "screen_internal.h"

static uint32_t total_rows(const gty_screen *screen) {
    return screen->rows+(screen->alternate_active ? 0u : screen->history_count);
}
static bool equal_point(gty_text_point a, gty_text_point b) { return a.row == b.row && a.col == b.col; }
static bool before(gty_text_point a, gty_text_point b) { return a.row < b.row || (a.row == b.row && a.col < b.col); }

static gty_status query(const gty_screen *screen, gty_text_point point, const void *out) {
    if (screen == NULL || screen->cells == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    if (screen->rows == 0u || screen->rows > GTY_MAX_SCREEN_ROWS || screen->cols == 0u ||
        screen->cols > GTY_MAX_SCREEN_COLS || screen->history_count > screen->history_capacity ||
        screen->history_capacity > GTY_HISTORY_MAX_ROWS || screen->row_states == NULL || screen->graphemes == NULL ||
        screen->view_offset > (screen->alternate_active ? 0u : screen->history_count) ||
        (screen->history_capacity != 0u && screen->history_start >= screen->history_capacity) ||
        (screen->history_count != 0u && (screen->history_cells == NULL || screen->history_row_states == NULL)))
        return GTY_INVALID_STATE;
    if (point.row >= total_rows(screen) || point.col >= screen->cols) return GTY_INVALID_ARGUMENT;
    return GTY_OK;
}

static gty_status owner(const gty_screen *screen, gty_text_point point, gty_text_point *out,
                        uint32_t *width, unsigned *kind) {
    const gty_cell *cells; gty_row_state state;
    gty_status status = gty_screen_text_row(screen,point.row,&cells,&state);
    if (status != GTY_OK) return status;
    if (state.wrap_at != 0u && point.col >= state.wrap_at) point.col = state.wrap_at-1u;
    if (gty_cell_is_continuation(&cells[point.col])) {
        if (point.col == 0u) return GTY_INVALID_DATA;
        --point.col;
        if (cells[point.col].width != 2u) return GTY_INVALID_DATA;
    }
    const gty_cell *cell = &cells[point.col];
    if (gty_cell_is_continuation(cell) || (cell->width != 1u && cell->width != 2u) ||
        (cell->width == 2u && (point.col+1u >= screen->cols || !gty_cell_is_continuation(cell+1)))) return GTY_INVALID_DATA;
    gty_grapheme_view text;
    if (gty_grapheme_decode(screen->graphemes,&cell->codepoint,&text) != GTY_OK || text.length == 0u ||
        text.scalars[0] < 0x20u || (text.scalars[0] >= 0x7fu && text.scalars[0] <= 0x9fu)) return GTY_INVALID_DATA;
    if (width != NULL) *width = cell->width;
    if (kind != NULL) *kind = gty_screen_word_class(text.scalars[0]);
    *out = point; return GTY_OK;
}

static gty_status row_extent(const gty_screen *screen, uint32_t row, uint32_t *extent, bool *soft) {
    const gty_cell *cells; gty_row_state state;
    gty_status status = gty_screen_text_row(screen,row,&cells,&state);
    if (status != GTY_OK) return status;
    *extent = state.wrap_at != 0u ? state.wrap_at : state.used;
    *soft = state.wrap_at != 0u; return GTY_OK;
}

/* Text traversal skips erased hard-row padding, representing an empty row by
 * its first blank. A hard crossing is reported independently of movement. */
static gty_status step(const gty_screen *screen, gty_text_point point, bool forward,
                        bool cross_hard, gty_text_point *out, bool *hard) {
    uint32_t extent, width; bool soft;
    gty_status status = row_extent(screen,point.row,&extent,&soft);
    if (status != GTY_OK) return status;
    gty_text_point next = point;
    bool boundary = false;
    if (forward) {
        status = owner(screen,point,&next,&width,NULL);
        if (status != GTY_OK) return status;
        if (point.col < extent && width < extent-point.col) next.col += width;
        else if (point.row+1u < total_rows(screen) && (cross_hard || soft)) {
            next = (gty_text_point){point.row+1u,0u}; boundary = !soft;
        }
    } else if (point.col != 0u) {
        next.col = extent == 0u ? 0u : point.col > extent ? extent-1u : point.col-1u;
    } else if (point.row != 0u) {
        status = row_extent(screen,point.row-1u,&extent,&soft);
        if (status != GTY_OK) return status;
        if (cross_hard || soft) {
            next = (gty_text_point){point.row-1u,extent == 0u ? 0u : extent-1u}; boundary = !soft;
        }
    }
    status = owner(screen,next,&next,NULL,NULL);
    if (status != GTY_OK) return status;
    *out = next; *hard = boundary; return GTY_OK;
}

static gty_status classification(const gty_screen *screen, gty_text_point point, bool large, unsigned *out) {
    gty_text_point normalized; unsigned kind;
    gty_status status = owner(screen,point,&normalized,NULL,&kind);
    if (status == GTY_OK) *out = large && kind != 0u ? 1u : kind;
    return status;
}

/* Expand one run, respecting hard row boundaries. Punctuation is a single
 * grapheme in semantic mode, matching the existing pointer-word policy. */
static gty_status run_edge(const gty_screen *screen, gty_text_point point, bool forward,
                           bool large, gty_text_point *out) {
    unsigned kind; gty_status status = classification(screen,point,large,&kind);
    if (status != GTY_OK) return status;
    if (!large && kind == 2u) { *out = point; return GTY_OK; }
    for (;;) {
        gty_text_point next; bool hard; unsigned next_kind;
        status = step(screen,point,forward,false,&next,&hard);
        if (status != GTY_OK) return status;
        if (equal_point(point,next) || hard) break;
        status = classification(screen,next,large,&next_kind);
        if (status != GTY_OK) return status;
        if (kind != next_kind) break;
        point = next;
    }
    *out = point; return GTY_OK;
}

static gty_status skip_space(const gty_screen *screen, gty_text_point point, bool forward,
                             gty_text_point *out) {
    for (;;) {
        unsigned kind; gty_status status = classification(screen,point,false,&kind);
        if (status != GTY_OK) return status;
        if (kind != 0u) break;
        gty_text_point next; bool hard;
        status = step(screen,point,forward,true,&next,&hard);
        if (status != GTY_OK) return status;
        if (equal_point(point,next)) break;
        point = next;
    }
    *out = point; return GTY_OK;
}

static gty_status word_motion(const gty_screen *screen, gty_text_point point, bool forward,
                              bool end, bool large, gty_text_point *out) {
    gty_status status; gty_text_point next; bool hard;
    if (!forward) {
        status = step(screen,point,false,true,&next,&hard);
        if (status == GTY_OK) status = skip_space(screen,next,false,&next);
        if (status == GTY_OK) status = run_edge(screen,next,false,large,&next);
    } else if (!end) {
        unsigned kind;
        status = classification(screen,point,large,&kind);
        if (status != GTY_OK) return status;
        next = point;
        if (kind != 0u) {
            status = run_edge(screen,point,true,large,&next);
            if (status != GTY_OK) return status;
        }
        status = step(screen,next,true,true,&next,&hard);
        if (status == GTY_OK) status = skip_space(screen,next,true,&next);
    } else {
        unsigned kind, next_kind;
        status = classification(screen,point,large,&kind);
        if (status != GTY_OK) return status;
        status = step(screen,point,true,true,&next,&hard);
        if (status != GTY_OK) return status;
        status = classification(screen,next,large,&next_kind);
        if (status != GTY_OK) return status;
        if (kind != 0u && kind == next_kind && !hard && (large || kind != 2u))
            return run_edge(screen,next,true,large,out);
        status = skip_space(screen,next,true,&next);
        if (status == GTY_OK) status = run_edge(screen,next,true,large,&next);
    }
    if (status == GTY_OK) *out = next;
    return status;
}

static gty_status line_bounds(const gty_screen *screen, uint32_t row, uint32_t *first, uint32_t *last) {
    uint32_t begin = row, end = row, extent; bool soft;
    while (begin != 0u) {
        gty_status status = row_extent(screen,begin-1u,&extent,&soft);
        if (status != GTY_OK) return status;
        if (!soft) break;
        --begin;
    }
    while (end+1u < total_rows(screen)) {
        gty_status status = row_extent(screen,end,&extent,&soft);
        if (status != GTY_OK) return status;
        if (!soft) break;
        ++end;
    }
    *first = begin; *last = end; return GTY_OK;
}

static gty_status first_occupied(const gty_screen *screen, uint32_t first, uint32_t last,
                                gty_text_point *out) {
    for (uint32_t row = first; row <= last; ++row) {
        uint32_t extent; bool soft;
        gty_status status = row_extent(screen,row,&extent,&soft);
        if (status != GTY_OK) return status;
        for (uint32_t col = 0u; col < extent;) {
            gty_text_point point = {row,col}; uint32_t width; unsigned kind;
            status = owner(screen,point,&point,&width,&kind);
            if (status != GTY_OK) return status;
            if (kind != 0u) { *out = point; return GTY_OK; }
            col += width;
        }
    }
    *out = (gty_text_point){first,0u}; return GTY_OK;
}

static gty_status relative(const gty_screen *screen, gty_text_point origin, gty_text_motion motion,
                           uint32_t count, gty_text_point *out) {
    gty_text_point point = origin;
    for (uint32_t i = 0u; i < count; ++i) {
        gty_text_point next = point; gty_status status;
        if (motion == GTY_TEXT_LEFT || motion == GTY_TEXT_RIGHT) {
            if (motion == GTY_TEXT_LEFT) {
                if (next.col != 0u) --next.col;
                else { bool hard; status = step(screen,point,false,false,&next,&hard); if (status != GTY_OK) return status; }
            } else {
                uint32_t width, extent; bool soft;
                status = owner(screen,point,&next,&width,NULL);
                if (status != GTY_OK) return status;
                status = row_extent(screen,point.row,&extent,&soft);
                if (status != GTY_OK) return status;
                if (soft && width >= extent-point.col && point.row+1u < total_rows(screen))
                    next = (gty_text_point){point.row+1u,0u};
                else if (width < screen->cols-point.col) next.col += width;
            }
            status = owner(screen,next,&next,NULL,NULL);
        } else {
            bool backwards = motion == GTY_TEXT_WORD_PREVIOUS || motion == GTY_TEXT_BIG_WORD_PREVIOUS;
            bool large = motion >= GTY_TEXT_BIG_WORD_NEXT && motion <= GTY_TEXT_BIG_WORD_END;
            bool end = motion == GTY_TEXT_WORD_END || motion == GTY_TEXT_BIG_WORD_END;
            status = word_motion(screen,point,!backwards,end,large,&next);
        }
        if (status != GTY_OK) return status;
        if (equal_point(point,next)) break;
        point = next;
    }
    *out = point; return GTY_OK;
}

gty_status gty_screen_text_move(const gty_screen *screen, gty_text_point origin,
    gty_text_motion motion, uint32_t count, uint32_t preferred_col, gty_text_point *out) {
    gty_status status = query(screen,origin,out);
    if (status != GTY_OK) return status;
    if ((unsigned)motion >= GTY_TEXT_MOTION_COUNT || count == 0u || count > GTY_TEXT_MAX_COUNT ||
        preferred_col >= screen->cols) return GTY_INVALID_ARGUMENT;
    gty_text_point point;
    status = owner(screen,origin,&point,NULL,NULL);
    if (status != GTY_OK) return status;
    uint32_t first, last;
    switch (motion) {
    case GTY_TEXT_LEFT: case GTY_TEXT_RIGHT:
    case GTY_TEXT_WORD_NEXT: case GTY_TEXT_WORD_PREVIOUS: case GTY_TEXT_WORD_END:
    case GTY_TEXT_BIG_WORD_NEXT: case GTY_TEXT_BIG_WORD_PREVIOUS: case GTY_TEXT_BIG_WORD_END:
        status = relative(screen,point,motion,count,&point); break;
    case GTY_TEXT_UP: case GTY_TEXT_DOWN:
    case GTY_TEXT_PAGE_UP: case GTY_TEXT_PAGE_DOWN: case GTY_TEXT_HALF_PAGE_UP: case GTY_TEXT_HALF_PAGE_DOWN: {
        bool up = motion == GTY_TEXT_UP || motion == GTY_TEXT_PAGE_UP || motion == GTY_TEXT_HALF_PAGE_UP;
        uint32_t step_rows = motion == GTY_TEXT_UP || motion == GTY_TEXT_DOWN ? 1u :
            motion == GTY_TEXT_HALF_PAGE_UP || motion == GTY_TEXT_HALF_PAGE_DOWN ? (screen->rows+1u)/2u :
            screen->rows > 1u ? screen->rows-1u : 1u;
        uint64_t distance = (uint64_t)step_rows*count;
        uint32_t available = up ? point.row : total_rows(screen)-1u-point.row;
        uint32_t amount = distance < available ? (uint32_t)distance : available;
        point.row = up ? point.row-amount : point.row+amount; point.col = preferred_col;
        status = owner(screen,point,&point,NULL,NULL); break;
    }
    case GTY_TEXT_LINE_FIRST: case GTY_TEXT_LINE_LAST: case GTY_TEXT_FIRST_NONBLANK:
        status = line_bounds(screen,point.row,&first,&last);
        if (status != GTY_OK) break;
        if (motion == GTY_TEXT_LINE_FIRST) point = (gty_text_point){first,0u};
        else if (motion == GTY_TEXT_FIRST_NONBLANK) status = first_occupied(screen,first,last,&point);
        else {
            uint32_t extent; bool soft;
            for (;;) {
                status = row_extent(screen,last,&extent,&soft);
                if (status != GTY_OK || extent != 0u || last == first) break;
                --last;
            }
            if (status == GTY_OK) {
                point = (gty_text_point){last,extent == 0u ? 0u : extent-1u};
                status = owner(screen,point,&point,NULL,NULL);
            }
        }
        break;
    case GTY_TEXT_VIEW_HIGH: case GTY_TEXT_VIEW_MIDDLE: case GTY_TEXT_VIEW_LOW:
    case GTY_TEXT_HISTORY_FIRST: case GTY_TEXT_HISTORY_LAST: {
        uint32_t row = screen->alternate_active ? 0u : screen->history_count-screen->view_offset;
        if (motion == GTY_TEXT_VIEW_MIDDLE) row += (screen->rows-1u)/2u;
        else if (motion == GTY_TEXT_VIEW_LOW) row += screen->rows-1u;
        else if (motion == GTY_TEXT_HISTORY_FIRST) row = 0u;
        else if (motion == GTY_TEXT_HISTORY_LAST) row = total_rows(screen)-1u;
        status = first_occupied(screen,row,row,&point); break;
    }
    default: return GTY_INVALID_ARGUMENT;
    }
    if (status == GTY_OK) *out = point;
    return status;
}

gty_status gty_screen_text_select(const gty_screen *screen, gty_text_point anchor,
    gty_text_point extent, gty_selection_unit unit, gty_selection *out) {
    gty_status status = query(screen,anchor,out);
    if (status == GTY_OK) status = query(screen,extent,out);
    if (status != GTY_OK) return status;
    if (unit != GTY_SELECT_CHARACTER && unit != GTY_SELECT_WORD && unit != GTY_SELECT_LINE &&
        unit != GTY_SELECT_RECTANGLE) return GTY_INVALID_ARGUMENT;
    gty_text_point a,b;
    status = owner(screen,anchor,&a,NULL,NULL);
    if (status != GTY_OK) return status;
    status = owner(screen,extent,&b,NULL,NULL);
    if (status != GTY_OK) return status;
    if (unit == GTY_SELECT_RECTANGLE) {
        gty_selection candidate;
        status = gty_selection_set_logical_unit(&candidate,screen,anchor.row,anchor.col,extent.row,extent.col,unit);
        if (status == GTY_OK) *out = candidate;
        return status;
    }
    if (before(b,a)) { gty_text_point swap = a; a = b; b = swap; }
    if (unit == GTY_SELECT_WORD) {
        status = run_edge(screen,a,false,false,&a);
        if (status == GTY_OK) status = run_edge(screen,b,true,false,&b);
    } else if (unit == GTY_SELECT_LINE) {
        uint32_t unused;
        status = line_bounds(screen,a.row,&a.row,&unused);
        if (status == GTY_OK) status = line_bounds(screen,b.row,&unused,&b.row);
        a.col = 0u; b.col = screen->cols-1u;
    }
    if (status != GTY_OK) return status;
    gty_selection candidate;
    status = gty_selection_set_logical_unit(&candidate,screen,a.row,a.col,b.row,b.col,GTY_SELECT_CHARACTER);
    if (status == GTY_OK) *out = candidate;
    return status;
}

gty_status gty_screen_browse_get(const gty_screen *screen, gty_browse_cursor *out) {
    gty_status status = query(screen,(gty_text_point){0u,0u},out);
    if (status != GTY_OK) return status;
    gty_browse_cursor value = screen->_browse;
    if (!value.active) { *out = (gty_browse_cursor){0}; return GTY_OK; }
    if (value.point.row >= total_rows(screen) || value.point.col >= screen->cols ||
        value.preferred_col >= screen->cols) return GTY_INVALID_STATE;
    status = owner(screen,value.point,&value.point,NULL,NULL);
    if (status == GTY_OK) *out = value;
    return status;
}

void gty_screen_browse_reveal(gty_screen *screen) {
    if (!screen->_browse.active || screen->alternate_active) return;
    uint32_t top = screen->history_count-screen->view_offset;
    uint32_t row = screen->_browse.point.row;
    if (row < top) screen->view_offset = screen->history_count-row;
    else if (row-top >= screen->rows)
        screen->view_offset = screen->history_count-(row-screen->rows+1u);
}

static void publish_browse(gty_screen *screen, gty_browse_cursor value) {
    screen->_browse = value;
    gty_screen_browse_reveal(screen);
    (void)gty_screen_set_synchronized_output(screen,false);
    gty_screen_mark_all_dirty(screen);
}

gty_status gty_screen_browse_set(gty_screen *screen, bool active) {
    gty_browse_cursor current;
    gty_status status = gty_screen_browse_get(screen,&current);
    if (status != GTY_OK) return status;
    if (current.active == active) return GTY_OK;
    if (!active) { publish_browse(screen,(gty_browse_cursor){0}); return GTY_OK; }
    if (screen->cursor_row >= screen->rows || screen->cursor_col > screen->cols) return GTY_INVALID_STATE;
    uint32_t history = screen->alternate_active ? 0u : screen->history_count;
    uint32_t top = history-screen->view_offset;
    gty_text_point point = {history+screen->cursor_row,
        screen->cursor_col == screen->cols ? screen->cols-1u : screen->cursor_col};
    if (point.row < top || point.row-top >= screen->rows) point = (gty_text_point){top+screen->rows-1u,0u};
    status = owner(screen,point,&point,NULL,NULL);
    if (status != GTY_OK) return status;
    publish_browse(screen,(gty_browse_cursor){point,point.col,true}); return GTY_OK;
}

gty_status gty_screen_browse_move(gty_screen *screen, gty_text_motion motion, uint32_t count) {
    gty_browse_cursor value;
    gty_status status = gty_screen_browse_get(screen,&value);
    if (status != GTY_OK) return status;
    if (!value.active) return GTY_INVALID_STATE;
    status = gty_screen_text_move(screen,value.point,motion,count,value.preferred_col,&value.point);
    if (status != GTY_OK) return status;
    if (motion != GTY_TEXT_UP && motion != GTY_TEXT_DOWN && motion != GTY_TEXT_PAGE_UP &&
        motion != GTY_TEXT_PAGE_DOWN && motion != GTY_TEXT_HALF_PAGE_UP && motion != GTY_TEXT_HALF_PAGE_DOWN)
        value.preferred_col = value.point.col;
    publish_browse(screen,value); return GTY_OK;
}

gty_status gty_screen_browse_seek(gty_screen *screen, gty_text_point point) {
    gty_browse_cursor value;
    gty_status status = gty_screen_browse_get(screen,&value);
    if (status != GTY_OK) return status;
    if (!value.active) return GTY_INVALID_STATE;
    status = query(screen,point,&value);
    if (status != GTY_OK) return status;
    status = owner(screen,point,&point,NULL,NULL);
    if (status != GTY_OK) return status;
    value.point = point; value.preferred_col = point.col;
    publish_browse(screen,value); return GTY_OK;
}
