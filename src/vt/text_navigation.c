#include <cleartty/text_navigation.h>
#include "screen_internal.h"

static uint32_t total_rows(const cleartty_screen *screen) {
    return screen->rows+(screen->alternate_active ? 0u : screen->history_count);
}
static bool equal_point(cleartty_text_point a, cleartty_text_point b) { return a.row == b.row && a.col == b.col; }
static bool before(cleartty_text_point a, cleartty_text_point b) { return a.row < b.row || (a.row == b.row && a.col < b.col); }

static cleartty_status query(const cleartty_screen *screen, cleartty_text_point point, const void *out) {
    if (screen == NULL || screen->cells == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (screen->rows == 0u || screen->rows > CLEARTTY_MAX_SCREEN_ROWS || screen->cols == 0u ||
        screen->cols > CLEARTTY_MAX_SCREEN_COLS || screen->history_count > screen->history_capacity ||
        screen->history_capacity > CLEARTTY_HISTORY_MAX_ROWS || screen->row_states == NULL || screen->graphemes == NULL ||
        screen->view_offset > (screen->alternate_active ? 0u : screen->history_count) ||
        (screen->history_capacity != 0u && screen->history_start >= screen->history_capacity) ||
        (screen->history_count != 0u && (screen->history_cells == NULL || screen->history_row_states == NULL)))
        return CLEARTTY_INVALID_STATE;
    if (point.row >= total_rows(screen) || point.col >= screen->cols) return CLEARTTY_INVALID_ARGUMENT;
    return CLEARTTY_OK;
}

static cleartty_status owner(const cleartty_screen *screen, cleartty_text_point point, cleartty_text_point *out,
                        uint32_t *width, unsigned *kind) {
    const cleartty_cell *cells; cleartty_row_state state;
    cleartty_status status = screen_text_row(screen,point.row,&cells,&state);
    if (status != CLEARTTY_OK) return status;
    if (state.wrap_at != 0u && point.col >= state.wrap_at) point.col = state.wrap_at-1u;
    if (cleartty_cell_is_continuation(&cells[point.col])) {
        if (point.col == 0u) return CLEARTTY_INVALID_DATA;
        --point.col;
        if (cells[point.col].width != 2u) return CLEARTTY_INVALID_DATA;
    }
    const cleartty_cell *cell = &cells[point.col];
    if (cleartty_cell_is_continuation(cell) || (cell->width != 1u && cell->width != 2u) ||
        (cell->width == 2u && (point.col+1u >= screen->cols || !cleartty_cell_is_continuation(cell+1)))) return CLEARTTY_INVALID_DATA;
    cleartty_grapheme_view text;
    if (cleartty_grapheme_decode(screen->graphemes,&cell->codepoint,&text) != CLEARTTY_OK || text.length == 0u ||
        text.scalars[0] < 0x20u || (text.scalars[0] >= 0x7fu && text.scalars[0] <= 0x9fu)) return CLEARTTY_INVALID_DATA;
    if (width != NULL) *width = cell->width;
    if (kind != NULL) *kind = screen_word_class(text.scalars[0]);
    *out = point; return CLEARTTY_OK;
}

static cleartty_status row_extent(const cleartty_screen *screen, uint32_t row, uint32_t *extent, bool *soft) {
    const cleartty_cell *cells; cleartty_row_state state;
    cleartty_status status = screen_text_row(screen,row,&cells,&state);
    if (status != CLEARTTY_OK) return status;
    *extent = state.wrap_at != 0u ? state.wrap_at : state.used;
    *soft = state.wrap_at != 0u; return CLEARTTY_OK;
}

/* Text traversal skips erased hard-row padding, representing an empty row by
 * its first blank. A hard crossing is reported independently of movement. */
static cleartty_status step(const cleartty_screen *screen, cleartty_text_point point, bool forward,
                        bool cross_hard, cleartty_text_point *out, bool *hard) {
    uint32_t extent, width; bool soft;
    cleartty_status status = row_extent(screen,point.row,&extent,&soft);
    if (status != CLEARTTY_OK) return status;
    cleartty_text_point next = point;
    bool boundary = false;
    if (forward) {
        status = owner(screen,point,&next,&width,NULL);
        if (status != CLEARTTY_OK) return status;
        if (point.col < extent && width < extent-point.col) next.col += width;
        else if (point.row+1u < total_rows(screen) && (cross_hard || soft)) {
            next = (cleartty_text_point){point.row+1u,0u}; boundary = !soft;
        }
    } else if (point.col != 0u) {
        next.col = extent == 0u ? 0u : point.col > extent ? extent-1u : point.col-1u;
    } else if (point.row != 0u) {
        status = row_extent(screen,point.row-1u,&extent,&soft);
        if (status != CLEARTTY_OK) return status;
        if (cross_hard || soft) {
            next = (cleartty_text_point){point.row-1u,extent == 0u ? 0u : extent-1u}; boundary = !soft;
        }
    }
    status = owner(screen,next,&next,NULL,NULL);
    if (status != CLEARTTY_OK) return status;
    *out = next; *hard = boundary; return CLEARTTY_OK;
}

static cleartty_status classification(const cleartty_screen *screen, cleartty_text_point point, bool large, unsigned *out) {
    cleartty_text_point normalized; unsigned kind;
    cleartty_status status = owner(screen,point,&normalized,NULL,&kind);
    if (status == CLEARTTY_OK) *out = large && kind != 0u ? 1u : kind;
    return status;
}

/* Expand one run, respecting hard row boundaries. Punctuation is a single
 * grapheme in semantic mode, matching the existing pointer-word policy. */
static cleartty_status run_edge(const cleartty_screen *screen, cleartty_text_point point, bool forward,
                           bool large, cleartty_text_point *out) {
    unsigned kind; cleartty_status status = classification(screen,point,large,&kind);
    if (status != CLEARTTY_OK) return status;
    if (!large && kind == 2u) { *out = point; return CLEARTTY_OK; }
    for (;;) {
        cleartty_text_point next; bool hard; unsigned next_kind;
        status = step(screen,point,forward,false,&next,&hard);
        if (status != CLEARTTY_OK) return status;
        if (equal_point(point,next) || hard) break;
        status = classification(screen,next,large,&next_kind);
        if (status != CLEARTTY_OK) return status;
        if (kind != next_kind) break;
        point = next;
    }
    *out = point; return CLEARTTY_OK;
}

static cleartty_status skip_space(const cleartty_screen *screen, cleartty_text_point point, bool forward,
                             cleartty_text_point *out) {
    for (;;) {
        unsigned kind; cleartty_status status = classification(screen,point,false,&kind);
        if (status != CLEARTTY_OK) return status;
        if (kind != 0u) break;
        cleartty_text_point next; bool hard;
        status = step(screen,point,forward,true,&next,&hard);
        if (status != CLEARTTY_OK) return status;
        if (equal_point(point,next)) break;
        point = next;
    }
    *out = point; return CLEARTTY_OK;
}

static cleartty_status word_motion(const cleartty_screen *screen, cleartty_text_point point, bool forward,
                              bool end, bool large, cleartty_text_point *out) {
    cleartty_status status; cleartty_text_point next; bool hard;
    if (!forward) {
        status = step(screen,point,false,true,&next,&hard);
        if (status == CLEARTTY_OK) status = skip_space(screen,next,false,&next);
        if (status == CLEARTTY_OK) status = run_edge(screen,next,false,large,&next);
    } else if (!end) {
        unsigned kind;
        status = classification(screen,point,large,&kind);
        if (status != CLEARTTY_OK) return status;
        next = point;
        if (kind != 0u) {
            status = run_edge(screen,point,true,large,&next);
            if (status != CLEARTTY_OK) return status;
        }
        status = step(screen,next,true,true,&next,&hard);
        if (status == CLEARTTY_OK) status = skip_space(screen,next,true,&next);
    } else {
        unsigned kind, next_kind;
        status = classification(screen,point,large,&kind);
        if (status != CLEARTTY_OK) return status;
        status = step(screen,point,true,true,&next,&hard);
        if (status != CLEARTTY_OK) return status;
        status = classification(screen,next,large,&next_kind);
        if (status != CLEARTTY_OK) return status;
        if (kind != 0u && kind == next_kind && !hard && (large || kind != 2u))
            return run_edge(screen,next,true,large,out);
        status = skip_space(screen,next,true,&next);
        if (status == CLEARTTY_OK) status = run_edge(screen,next,true,large,&next);
    }
    if (status == CLEARTTY_OK) *out = next;
    return status;
}

static cleartty_status line_bounds(const cleartty_screen *screen, uint32_t row, uint32_t *first, uint32_t *last) {
    uint32_t begin = row, end = row, extent; bool soft;
    while (begin != 0u) {
        cleartty_status status = row_extent(screen,begin-1u,&extent,&soft);
        if (status != CLEARTTY_OK) return status;
        if (!soft) break;
        --begin;
    }
    while (end+1u < total_rows(screen)) {
        cleartty_status status = row_extent(screen,end,&extent,&soft);
        if (status != CLEARTTY_OK) return status;
        if (!soft) break;
        ++end;
    }
    *first = begin; *last = end; return CLEARTTY_OK;
}

static cleartty_status first_occupied(const cleartty_screen *screen, uint32_t first, uint32_t last,
                                cleartty_text_point *out) {
    for (uint32_t row = first; row <= last; ++row) {
        uint32_t extent; bool soft;
        cleartty_status status = row_extent(screen,row,&extent,&soft);
        if (status != CLEARTTY_OK) return status;
        for (uint32_t col = 0u; col < extent;) {
            cleartty_text_point point = {row,col}; uint32_t width; unsigned kind;
            status = owner(screen,point,&point,&width,&kind);
            if (status != CLEARTTY_OK) return status;
            if (kind != 0u) { *out = point; return CLEARTTY_OK; }
            col += width;
        }
    }
    *out = (cleartty_text_point){first,0u}; return CLEARTTY_OK;
}

static cleartty_status relative(const cleartty_screen *screen, cleartty_text_point origin, cleartty_text_motion motion,
                           uint32_t count, cleartty_text_point *out) {
    cleartty_text_point point = origin;
    for (uint32_t i = 0u; i < count; ++i) {
        cleartty_text_point next = point; cleartty_status status;
        if (motion == CLEARTTY_TEXT_LEFT || motion == CLEARTTY_TEXT_RIGHT) {
            if (motion == CLEARTTY_TEXT_LEFT) {
                if (next.col != 0u) --next.col;
                else { bool hard; status = step(screen,point,false,false,&next,&hard); if (status != CLEARTTY_OK) return status; }
            } else {
                uint32_t width, extent; bool soft;
                status = owner(screen,point,&next,&width,NULL);
                if (status != CLEARTTY_OK) return status;
                status = row_extent(screen,point.row,&extent,&soft);
                if (status != CLEARTTY_OK) return status;
                if (soft && width >= extent-point.col && point.row+1u < total_rows(screen))
                    next = (cleartty_text_point){point.row+1u,0u};
                else if (width < screen->cols-point.col) next.col += width;
            }
            status = owner(screen,next,&next,NULL,NULL);
        } else {
            bool backwards = motion == CLEARTTY_TEXT_WORD_PREVIOUS || motion == CLEARTTY_TEXT_BIG_WORD_PREVIOUS;
            bool large = motion >= CLEARTTY_TEXT_BIG_WORD_NEXT && motion <= CLEARTTY_TEXT_BIG_WORD_END;
            bool end = motion == CLEARTTY_TEXT_WORD_END || motion == CLEARTTY_TEXT_BIG_WORD_END;
            status = word_motion(screen,point,!backwards,end,large,&next);
        }
        if (status != CLEARTTY_OK) return status;
        if (equal_point(point,next)) break;
        point = next;
    }
    *out = point; return CLEARTTY_OK;
}

cleartty_status cleartty_screen_text_move(const cleartty_screen *screen, cleartty_text_point origin,
    cleartty_text_motion motion, uint32_t count, uint32_t preferred_col, cleartty_text_point *out) {
    cleartty_status status = query(screen,origin,out);
    if (status != CLEARTTY_OK) return status;
    if ((unsigned)motion >= CLEARTTY_TEXT_MOTION_COUNT || count == 0u || count > CLEARTTY_TEXT_MAX_COUNT ||
        preferred_col >= screen->cols) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_text_point point;
    status = owner(screen,origin,&point,NULL,NULL);
    if (status != CLEARTTY_OK) return status;
    uint32_t first, last;
    switch (motion) {
    case CLEARTTY_TEXT_LEFT: case CLEARTTY_TEXT_RIGHT:
    case CLEARTTY_TEXT_WORD_NEXT: case CLEARTTY_TEXT_WORD_PREVIOUS: case CLEARTTY_TEXT_WORD_END:
    case CLEARTTY_TEXT_BIG_WORD_NEXT: case CLEARTTY_TEXT_BIG_WORD_PREVIOUS: case CLEARTTY_TEXT_BIG_WORD_END:
        status = relative(screen,point,motion,count,&point); break;
    case CLEARTTY_TEXT_UP: case CLEARTTY_TEXT_DOWN:
    case CLEARTTY_TEXT_PAGE_UP: case CLEARTTY_TEXT_PAGE_DOWN: case CLEARTTY_TEXT_HALF_PAGE_UP: case CLEARTTY_TEXT_HALF_PAGE_DOWN: {
        bool up = motion == CLEARTTY_TEXT_UP || motion == CLEARTTY_TEXT_PAGE_UP || motion == CLEARTTY_TEXT_HALF_PAGE_UP;
        uint32_t step_rows = motion == CLEARTTY_TEXT_UP || motion == CLEARTTY_TEXT_DOWN ? 1u :
            motion == CLEARTTY_TEXT_HALF_PAGE_UP || motion == CLEARTTY_TEXT_HALF_PAGE_DOWN ? (screen->rows+1u)/2u :
            screen->rows > 1u ? screen->rows-1u : 1u;
        uint64_t distance = (uint64_t)step_rows*count;
        uint32_t available = up ? point.row : total_rows(screen)-1u-point.row;
        uint32_t amount = distance < available ? (uint32_t)distance : available;
        point.row = up ? point.row-amount : point.row+amount; point.col = preferred_col;
        status = owner(screen,point,&point,NULL,NULL); break;
    }
    case CLEARTTY_TEXT_LINE_FIRST: case CLEARTTY_TEXT_LINE_LAST: case CLEARTTY_TEXT_FIRST_NONBLANK:
        status = line_bounds(screen,point.row,&first,&last);
        if (status != CLEARTTY_OK) break;
        if (motion == CLEARTTY_TEXT_LINE_FIRST) point = (cleartty_text_point){first,0u};
        else if (motion == CLEARTTY_TEXT_FIRST_NONBLANK) status = first_occupied(screen,first,last,&point);
        else {
            uint32_t extent; bool soft;
            for (;;) {
                status = row_extent(screen,last,&extent,&soft);
                if (status != CLEARTTY_OK || extent != 0u || last == first) break;
                --last;
            }
            if (status == CLEARTTY_OK) {
                point = (cleartty_text_point){last,extent == 0u ? 0u : extent-1u};
                status = owner(screen,point,&point,NULL,NULL);
            }
        }
        break;
    case CLEARTTY_TEXT_VIEW_HIGH: case CLEARTTY_TEXT_VIEW_MIDDLE: case CLEARTTY_TEXT_VIEW_LOW:
    case CLEARTTY_TEXT_HISTORY_FIRST: case CLEARTTY_TEXT_HISTORY_LAST: {
        uint32_t row = screen->alternate_active ? 0u : screen->history_count-screen->view_offset;
        if (motion == CLEARTTY_TEXT_VIEW_MIDDLE) row += (screen->rows-1u)/2u;
        else if (motion == CLEARTTY_TEXT_VIEW_LOW) row += screen->rows-1u;
        else if (motion == CLEARTTY_TEXT_HISTORY_FIRST) row = 0u;
        else if (motion == CLEARTTY_TEXT_HISTORY_LAST) row = total_rows(screen)-1u;
        status = first_occupied(screen,row,row,&point); break;
    }
    default: return CLEARTTY_INVALID_ARGUMENT;
    }
    if (status == CLEARTTY_OK) *out = point;
    return status;
}

cleartty_status cleartty_screen_text_select(const cleartty_screen *screen, cleartty_text_point anchor,
    cleartty_text_point extent, cleartty_selection_unit unit, cleartty_selection *out) {
    cleartty_status status = query(screen,anchor,out);
    if (status == CLEARTTY_OK) status = query(screen,extent,out);
    if (status != CLEARTTY_OK) return status;
    if (unit != CLEARTTY_SELECT_CHARACTER && unit != CLEARTTY_SELECT_WORD && unit != CLEARTTY_SELECT_LINE &&
        unit != CLEARTTY_SELECT_RECTANGLE) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_text_point a,b;
    status = owner(screen,anchor,&a,NULL,NULL);
    if (status != CLEARTTY_OK) return status;
    status = owner(screen,extent,&b,NULL,NULL);
    if (status != CLEARTTY_OK) return status;
    if (unit == CLEARTTY_SELECT_RECTANGLE) {
        cleartty_selection candidate;
        status = cleartty_selection_set_logical_unit(&candidate,screen,anchor.row,anchor.col,extent.row,extent.col,unit);
        if (status == CLEARTTY_OK) *out = candidate;
        return status;
    }
    if (before(b,a)) { cleartty_text_point swap = a; a = b; b = swap; }
    if (unit == CLEARTTY_SELECT_WORD) {
        status = run_edge(screen,a,false,false,&a);
        if (status == CLEARTTY_OK) status = run_edge(screen,b,true,false,&b);
    } else if (unit == CLEARTTY_SELECT_LINE) {
        uint32_t unused;
        status = line_bounds(screen,a.row,&a.row,&unused);
        if (status == CLEARTTY_OK) status = line_bounds(screen,b.row,&unused,&b.row);
        a.col = 0u; b.col = screen->cols-1u;
    }
    if (status != CLEARTTY_OK) return status;
    cleartty_selection candidate;
    status = cleartty_selection_set_logical_unit(&candidate,screen,a.row,a.col,b.row,b.col,CLEARTTY_SELECT_CHARACTER);
    if (status == CLEARTTY_OK) *out = candidate;
    return status;
}

cleartty_status cleartty_screen_browse_get(const cleartty_screen *screen, cleartty_browse_cursor *out) {
    cleartty_status status = query(screen,(cleartty_text_point){0u,0u},out);
    if (status != CLEARTTY_OK) return status;
    cleartty_browse_cursor value = screen->_browse;
    if (!value.active) { *out = (cleartty_browse_cursor){0}; return CLEARTTY_OK; }
    if (value.point.row >= total_rows(screen) || value.point.col >= screen->cols ||
        value.preferred_col >= screen->cols) return CLEARTTY_INVALID_STATE;
    status = owner(screen,value.point,&value.point,NULL,NULL);
    if (status == CLEARTTY_OK) *out = value;
    return status;
}

void screen_browse_reveal(cleartty_screen *screen) {
    if (!screen->_browse.active || screen->alternate_active) return;
    uint32_t top = screen->history_count-screen->view_offset;
    uint32_t row = screen->_browse.point.row;
    if (row < top) screen->view_offset = screen->history_count-row;
    else if (row-top >= screen->rows)
        screen->view_offset = screen->history_count-(row-screen->rows+1u);
}

static void publish_browse(cleartty_screen *screen, cleartty_browse_cursor value) {
    screen->_browse = value;
    screen_browse_reveal(screen);
    (void)cleartty_screen_set_synchronized_output(screen,false);
    cleartty_screen_mark_all_dirty(screen);
}

cleartty_status cleartty_screen_browse_set(cleartty_screen *screen, bool active) {
    cleartty_browse_cursor current;
    cleartty_status status = cleartty_screen_browse_get(screen,&current);
    if (status != CLEARTTY_OK) return status;
    if (current.active == active) return CLEARTTY_OK;
    if (!active) { publish_browse(screen,(cleartty_browse_cursor){0}); return CLEARTTY_OK; }
    if (screen->cursor_row >= screen->rows || screen->cursor_col > screen->cols) return CLEARTTY_INVALID_STATE;
    uint32_t history = screen->alternate_active ? 0u : screen->history_count;
    uint32_t top = history-screen->view_offset;
    cleartty_text_point point = {history+screen->cursor_row,
        screen->cursor_col == screen->cols ? screen->cols-1u : screen->cursor_col};
    if (point.row < top || point.row-top >= screen->rows) point = (cleartty_text_point){top+screen->rows-1u,0u};
    status = owner(screen,point,&point,NULL,NULL);
    if (status != CLEARTTY_OK) return status;
    publish_browse(screen,(cleartty_browse_cursor){point,point.col,true}); return CLEARTTY_OK;
}

cleartty_status cleartty_screen_browse_move(cleartty_screen *screen, cleartty_text_motion motion, uint32_t count) {
    cleartty_browse_cursor value;
    cleartty_status status = cleartty_screen_browse_get(screen,&value);
    if (status != CLEARTTY_OK) return status;
    if (!value.active) return CLEARTTY_INVALID_STATE;
    status = cleartty_screen_text_move(screen,value.point,motion,count,value.preferred_col,&value.point);
    if (status != CLEARTTY_OK) return status;
    if (motion != CLEARTTY_TEXT_UP && motion != CLEARTTY_TEXT_DOWN && motion != CLEARTTY_TEXT_PAGE_UP &&
        motion != CLEARTTY_TEXT_PAGE_DOWN && motion != CLEARTTY_TEXT_HALF_PAGE_UP && motion != CLEARTTY_TEXT_HALF_PAGE_DOWN)
        value.preferred_col = value.point.col;
    publish_browse(screen,value); return CLEARTTY_OK;
}

cleartty_status cleartty_screen_browse_seek(cleartty_screen *screen, cleartty_text_point point) {
    cleartty_browse_cursor value;
    cleartty_status status = cleartty_screen_browse_get(screen,&value);
    if (status != CLEARTTY_OK) return status;
    if (!value.active) return CLEARTTY_INVALID_STATE;
    status = query(screen,point,&value);
    if (status != CLEARTTY_OK) return status;
    status = owner(screen,point,&point,NULL,NULL);
    if (status != CLEARTTY_OK) return status;
    value.point = point; value.preferred_col = point.col;
    publish_browse(screen,value); return CLEARTTY_OK;
}
