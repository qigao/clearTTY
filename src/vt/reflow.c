#include "screen_internal.h"
#include <cleartty/text_navigation.h>
#include "grapheme_internal.h"
#include "image_internal.h"

#include <string.h>

typedef struct gty_reflow_point {
    uint32_t row, col;
    uint64_t packed_row;
    uint32_t packed_col;
    bool cell; /* Browse point owns a cell; VT/image points are boundaries. */
} gty_reflow_point;

typedef struct gty_reflow {
    const gty_screen *source;
    const gty_cell *primary;
    const gty_row_state *states;
    uint32_t width, live_rows, col;
    uint64_t row, first, live_start, limit;
    gty_reflow_point points[4 + GTY_IMAGE_MAX_PLACEMENTS];
    size_t point_count, image_count, browse_point;
    bool browse; /* Active primary browse point, after the image anchors. */
    gty_screen *destination; /* NULL in the counting pass. */
    gty_cell *output;
    gty_row_state *output_states;
    uint64_t *output_tokens;
} gty_reflow;

static gty_cell gty_reflow_blank(const gty_screen *screen) {
    (void)screen;
    return (gty_cell){' ', 0u, 0u, 0u, 1u, GTY_CELL_FG_DEFAULT|GTY_CELL_BG_DEFAULT};
}

static const gty_cell *gty_reflow_source_row(const gty_reflow *flow, uint32_t row,
                                            gty_row_state *state) {
    const gty_screen *screen = flow->source;
    if (row < screen->history_count) {
        uint32_t slot = (screen->history_start + row) % screen->history_capacity;
        *state = screen->history_row_states[slot];
        return screen->history_cells + (size_t)slot * screen->cols;
    }
    row -= screen->history_count;
    *state = flow->states[row];
    return flow->primary + (size_t)row * screen->cols;
}

static const uint8_t *gty_reflow_source_marks(const gty_reflow *flow, uint32_t row) {
    const gty_screen *screen = flow->source;
    if (row < screen->history_count)
        return screen->history_semantic_marks+
            (size_t)((screen->history_start+row)%screen->history_capacity)*(screen->cols+1u);
    return (screen->alternate_active ? screen->other_semantic_marks : screen->semantic_marks)+
        (size_t)(row-screen->history_count)*(screen->cols+1u);
}

static uint32_t gty_reflow_mark_extent(const gty_reflow *flow, uint32_t row, bool *any) {
    const uint8_t *marks = gty_reflow_source_marks(flow,row);
    for (uint32_t col = flow->source->cols+1u; col != 0u; --col)
        if (marks[col-1u] != 0u) { *any = true; return col-1u; }
    *any = false; return 0u;
}

static uint8_t *gty_reflow_target_marks(gty_reflow *flow) {
    gty_screen *screen = flow->destination;
    if (screen == NULL || flow->row < flow->first || flow->row >= flow->limit) return NULL;
    if (flow->row < flow->live_start)
        return screen->history_semantic_marks+(size_t)(flow->row-flow->first)*(screen->cols+1u);
    return (screen->alternate_active ? screen->other_semantic_marks : screen->semantic_marks)+
        (size_t)(flow->row-flow->live_start)*(screen->cols+1u);
}

static uint32_t gty_reflow_text_extent(const gty_grapheme_store *store, const gty_cell *cells, gty_row_state state) {
    uint32_t length = state.wrap_at != 0u ? state.wrap_at : state.used;
    if (state.wrap_at == 0u)
        while (length != 0u && !gty_cell_is_continuation(&cells[length - 1u]) &&
            gty_grapheme_is_plain_space(store, &cells[length - 1u].codepoint)) --length;
    return length;
}

static uint32_t gty_reflow_extent(const gty_reflow *flow, uint32_t row, const gty_cell *cells,
                                  gty_row_state state) {
    uint32_t length = gty_reflow_text_extent(flow->source->graphemes, cells, state);
    bool any;
    uint32_t mark_extent = gty_reflow_mark_extent(flow,row,&any);
    if (state.wrap_at == 0u && mark_extent > length) length = mark_extent;
    if (length != 0u && length < flow->source->cols && gty_cell_is_continuation(&cells[length])) ++length;
    unsigned index;
    /* Hard-line cursor gaps are real positions. Soft-wrap padding is excluded
     * from text; a saved position inside that padding maps to the prefix end. */
    if (state.wrap_at == 0u)
        for (index = 0u; index < flow->point_count; ++index) {
            const gty_reflow_point *point = &flow->points[index];
            if (point->row == row) {
                uint32_t end = point->col+(point->cell ? cells[point->col].width : 0u);
                if (end > length) length = end;
            }
        }
    return length;
}

static gty_status gty_reflow_validate(const gty_reflow *flow) {
    uint32_t row, total = flow->source->history_count + flow->live_rows;
    for (row = 0u; row < total; ++row) {
        gty_row_state state;
        const gty_cell *cells = gty_reflow_source_row(flow, row, &state);
        uint32_t col, length;
        if (state.used > flow->source->cols || state.wrap_at > flow->source->cols ||
            (state.wrap_at != 0u && state.wrap_at < state.used)) return GTY_INVALID_DATA;
        length = gty_reflow_extent(flow, row, cells, state);
        if (state.used > length) length = state.used;
        for (col = 0u; col < length; ++col) {
            gty_grapheme_view text;
            if (gty_grapheme_decode(flow->source->graphemes, &cells[col].codepoint, &text) != GTY_OK)
                return GTY_INVALID_DATA;
            if (gty_cell_is_continuation(&cells[col])) return GTY_INVALID_DATA;
            if (cells[col].width == 2u) {
                if (flow->width < 2u) return GTY_CAPACITY_EXCEEDED;
                if (col + 1u >= length || !gty_cell_is_continuation(&cells[col + 1u]))
                    return GTY_INVALID_DATA;
                ++col;
            } else if (cells[col].width != 1u) return GTY_INVALID_DATA;
        }
    }
    return GTY_OK;
}

static gty_cell *gty_reflow_target(gty_reflow *flow, gty_row_state **state, uint64_t **token) {
    uint32_t index;
    gty_screen *screen = flow->destination;
    if (screen == NULL || flow->row < flow->first || flow->row >= flow->limit) return NULL;
    if (flow->row < flow->live_start) {
        index = (uint32_t)(flow->row - flow->first);
        *state = screen->history_row_states + index;
        *token = screen->history_row_tokens + index;
        return screen->history_cells + (size_t)index * screen->cols;
    }
    index = (uint32_t)(flow->row - flow->live_start);
    *state = flow->output_states + index;
    *token = flow->output_tokens + index;
    return flow->output + (size_t)index * screen->cols;
}

static void gty_reflow_start_row(gty_reflow *flow) {
    gty_row_state *state;
    uint64_t *token;
    gty_cell *cells = gty_reflow_target(flow, &state, &token);
    uint32_t col;
    if (cells == NULL) return;
    const gty_cell blank = gty_reflow_blank(flow->source);
    for (col = 0u; col < flow->width; ++col) cells[col] = blank;
    memset(gty_reflow_target_marks(flow),0,flow->width+1u);
    *state = (gty_row_state){0};
    *token = gty_screen_issue_row_token(flow->destination);
}

static void gty_reflow_finish_row(gty_reflow *flow, bool wrapped) {
    gty_row_state *state;
    uint64_t *token;
    if (gty_reflow_target(flow, &state, &token) != NULL)
        *state = (gty_row_state){flow->col, wrapped ? flow->col : 0u};
    /* Bounded input has at most (10000+4096)*4096 cells, far below UINT64_MAX. */
    ++flow->row;
    flow->col = 0u;
}

static void gty_reflow_padding(gty_reflow *flow, const gty_cell *source, uint32_t length) {
    gty_row_state *state;
    uint64_t *token;
    gty_cell *target;
    uint32_t col;
    target = gty_reflow_target(flow, &state, &token);
    if (target == NULL) return;
    /* Erase paint remains clipped grid padding, not extra logical text. */
    for (col = length; col < flow->source->cols && col - length < flow->width - flow->col; ++col)
        target[flow->col + col - length] = source[col];
}

static void gty_reflow_walk(gty_reflow *flow) {
    uint32_t row, total = flow->source->history_count + flow->live_rows;
    for (row = 0u; row < total; ++row) {
        gty_row_state source_state;
        const gty_cell *source = gty_reflow_source_row(flow, row, &source_state);
        const uint8_t *source_marks = gty_reflow_source_marks(flow,row);
        uint32_t col, length = gty_reflow_extent(flow, row, source, source_state);
        unsigned point;
        for (col = 0u; col < length;) {
            gty_cell cell = source[col];
            uint32_t original_width = cell.width, width = original_width;
            gty_row_state *state;
            uint64_t *token;
            gty_cell *target;
            if (width > flow->width - flow->col) gty_reflow_finish_row(flow, true);
            if (flow->col == 0u) gty_reflow_start_row(flow);
            for (point = 0u; point < flow->point_count; ++point) {
                gty_reflow_point *position = &flow->points[point];
                if (position->row == row && position->col >= col && position->col < col + original_width) {
                    uint32_t offset = position->col - col;
                    position->packed_row = flow->row;
                    position->packed_col = flow->col + (offset < width ? offset : width - 1u);
                }
            }
            target = gty_reflow_target(flow, &state, &token);
            if (target != NULL) {
                target[flow->col] = cell;
                if (width == 2u) target[flow->col + 1u] = source[col + 1u];
                uint8_t *target_marks = gty_reflow_target_marks(flow);
                for (uint32_t offset = 0u; offset < width; ++offset)
                    target_marks[flow->col+offset] |= source_marks[col+offset];
            }
            flow->col += width;
            col += original_width;
        }
        if (flow->col == 0u) gty_reflow_start_row(flow);
        uint8_t *end_marks = gty_reflow_target_marks(flow);
        if (end_marks != NULL)
            for (uint32_t boundary = length; boundary <= flow->source->cols; ++boundary)
                end_marks[flow->col] |= source_marks[boundary];
        for (point = 0u; point < flow->point_count; ++point)
            if (flow->points[point].row == row && flow->points[point].col >= length) {
                flow->points[point].packed_row = flow->row;
                flow->points[point].packed_col = flow->col;
            }
        if (source_state.wrap_at == 0u) {
            gty_reflow_padding(flow, source, length);
            gty_reflow_finish_row(flow, false);
        }
    }
    if (flow->col != 0u) gty_reflow_finish_row(flow, false);
}

static uint32_t gty_reflow_cursor_row(uint64_t row, uint64_t start, uint32_t height) {
    if (row < start) return 0u;
    return row - start < height ? (uint32_t)(row - start) : height - 1u;
}

/* Width is unchanged: copy complete rows, retaining the original wrap edges and
 * every trailing cell rather than repacking or trimming their text. */
static gty_status gty_reflow_height(gty_reflow *flow, gty_screen *destination) {
    const gty_screen *source = flow->source;
    uint32_t row, last_text = 0u, anchor, start, first, count;
    uint32_t total = source->history_count + source->rows;
    gty_cell *primary;
    gty_row_state *states;
    uint64_t *tokens;
    size_t index, cells;
    gty_status status;
    flow->live_rows = source->rows;
    status = gty_reflow_validate(flow);
    if (status != GTY_OK) return status;
    for (row = 0u; row < source->rows; ++row)
    {
        bool any;
        (void)gty_reflow_mark_extent(flow,source->history_count+row,&any);
        if (any || gty_reflow_text_extent(source->graphemes, flow->primary + (size_t)row * source->cols, flow->states[row]) != 0u)
            last_text = row;
    }
    anchor = source->alternate_active ? source->saved_cursor[0].row :
        (source->cursor_visible ? source->cursor_row : last_text);
    start = source->history_count;
    if (destination->rows < source->rows) {
        if (anchor >= destination->rows) start += anchor - destination->rows + 1u;
    }
    /* ConPTY repaints its live rows at the same origin when growing. Rows that
     * entered history must stay there; pulling them live would lose them again
     * on that repaint. They remain available through normal viewport browsing. */
    first = start > destination->history_capacity ? start - destination->history_capacity : 0u;
    status = gty_screen_copy_resized(source, destination);
    if (status != GTY_OK) return status;
    primary = destination->alternate_active ? destination->other_cells : destination->cells;
    states = destination->alternate_active ? destination->other_row_states : destination->row_states;
    tokens = destination->alternate_active ? destination->other_row_tokens : destination->row_tokens;
    cells = (size_t)destination->rows * destination->cols;
    const gty_cell blank = gty_reflow_blank(source);
    for (index = 0u; index < cells; ++index) primary[index] = blank;
    memset(states, 0, (size_t)destination->rows * sizeof(gty_row_state));
    uint8_t *primary_marks = destination->alternate_active ? destination->other_semantic_marks : destination->semantic_marks;
    memset(primary_marks,0,(size_t)destination->rows*(destination->cols+1u));
    destination->history_start = 0u;
    destination->history_count = start - first;
    for (row = first; row < start; ++row) {
        gty_row_state state;
        const gty_cell *input = gty_reflow_source_row(flow, row, &state);
        uint32_t slot = row - first;
        memcpy(destination->history_cells + (size_t)slot * destination->cols, input,
            (size_t)destination->cols * sizeof(gty_cell));
        destination->history_row_states[slot] = state;
        memcpy(destination->history_semantic_marks+(size_t)slot*(destination->cols+1u),
            gty_reflow_source_marks(flow,row),destination->cols+1u);
        destination->history_row_tokens[slot] = gty_screen_issue_row_token(destination);
    }
    count = total - start < destination->rows ? total - start : destination->rows;
    for (row = 0u; row < count; ++row) {
        gty_row_state state;
        const gty_cell *input = gty_reflow_source_row(flow, start + row, &state);
        memcpy(primary + (size_t)row * destination->cols, input, (size_t)destination->cols * sizeof(gty_cell));
        states[row] = state;
        memcpy(primary_marks+(size_t)row*(destination->cols+1u),
            gty_reflow_source_marks(flow,start+row),destination->cols+1u);
        tokens[row] = gty_screen_issue_row_token(destination);
    }
    if (count == destination->rows && start + count < total) states[count - 1u].wrap_at = 0u;
    if (!source->alternate_active && source->cursor_visible) {
        destination->cursor_row = gty_reflow_cursor_row((uint64_t)source->history_count + source->cursor_row,
            start, destination->rows);
        destination->cursor_col = source->cursor_col;
    }
    destination->saved_cursor[0].row = gty_reflow_cursor_row((uint64_t)source->history_count + source->saved_cursor[0].row,
        start, destination->rows);
    destination->saved_cursor[0].col = source->saved_cursor[0].col;
    {
        int64_t image_rows[GTY_IMAGE_MAX_PLACEMENTS]; uint32_t image_cols[GTY_IMAGE_MAX_PLACEMENTS];
        for (size_t i = 3u; i < 3u+flow->image_count; ++i) {
            image_rows[i - 3u] = (int64_t)flow->points[i].row - start;
            image_cols[i - 3u] = flow->points[i].col;
        }
        gty_images_map_points(destination, image_rows, image_cols);
    }
    if (flow->browse) {
        uint32_t source_row = flow->points[flow->browse_point].row;
        uint32_t row_limit = destination->history_count+destination->rows-1u;
        uint32_t mapped = source_row < first ? 0u : source_row-first;
        destination->_browse.point = (gty_text_point){mapped < row_limit ? mapped : row_limit,
            flow->points[flow->browse_point].col};
        gty_screen_browse_reveal(destination);
    }
    gty_screen_mark_all_dirty(destination);
    gty_screen_restore_grapheme_anchor(source, destination);
    return GTY_OK;
}

gty_status gty_screen_copy_reflowed(const gty_screen *source, gty_screen *destination) {
    gty_reflow flow = {0};
    uint64_t total, start, padding, packed_live;
    uint32_t row;
    size_t index, cells;
    gty_status status;
    bool map_current;
    if (source == NULL || destination == NULL || source == destination ||
        source->cells == NULL || destination->cells == NULL ||
        source->row_states == NULL || destination->row_states == NULL ||
        source->other_row_states == NULL || destination->other_row_states == NULL) return GTY_INVALID_ARGUMENT;
    if (source->cols == destination->cols && source->rows == destination->rows)
        return gty_screen_copy_resized(source, destination);
    if (source->history_count > source->history_capacity || source->history_capacity > GTY_HISTORY_MAX_ROWS ||
        (source->history_capacity != 0u && (source->history_cells == NULL || source->history_row_states == NULL ||
            source->history_start >= source->history_capacity)) || source->cursor_row >= source->rows ||
        source->cursor_col > source->cols || source->saved_cursor[0].row >= source->rows ||
        source->saved_cursor[0].col > source->cols) return GTY_INVALID_DATA;
    if (!gty_screen_semantic_valid(source)) return GTY_INVALID_STATE;
    gty_browse_cursor browse;
    status = gty_screen_browse_get(source,&browse);
    if (status != GTY_OK) return status;
    flow.source = source;
    flow.primary = source->alternate_active ? source->other_cells : source->cells;
    flow.states = source->alternate_active ? source->other_row_states : source->row_states;
    flow.width = destination->cols;
    map_current = !source->alternate_active && source->cursor_visible;
    flow.points[0].row = source->history_count + (!map_current ?
        source->saved_cursor[0].row : source->cursor_row);
    flow.points[0].col = !map_current ? source->saved_cursor[0].col : source->cursor_col;
    flow.points[1].row = source->history_count + source->saved_cursor[0].row;
    flow.points[1].col = source->saved_cursor[0].col;
    flow.points[2].row = source->history_count;
    flow.point_count = 3u;
    {
        uint32_t image_rows[GTY_IMAGE_MAX_PLACEMENTS], image_cols[GTY_IMAGE_MAX_PLACEMENTS];
        size_t count = gty_images_points(source, image_rows, image_cols);
        flow.image_count = count;
        for (size_t i = 0u; i < count; ++i) {
            flow.points[3u + i].row = image_rows[i]; flow.points[3u + i].col = image_cols[i];
        }
        flow.point_count += count;
    }
    if (browse.active && !source->alternate_active) {
        flow.browse = true; flow.browse_point = flow.point_count++;
        flow.points[flow.browse_point] = (gty_reflow_point){.row=browse.point.row,.col=browse.point.col,.cell=true};
    }
    if (source->cols == destination->cols) return gty_reflow_height(&flow, destination);
    flow.live_rows = (flow.points[0].row > flow.points[1].row ? flow.points[0].row :
        flow.points[1].row) - source->history_count + 1u;
    for (row = 0u; row < source->rows; ++row) {
        if (flow.states[row].used > source->cols || flow.states[row].wrap_at > source->cols)
            return GTY_INVALID_DATA;
        bool any;
        (void)gty_reflow_mark_extent(&flow,source->history_count+row,&any);
        if (any || gty_reflow_text_extent(source->graphemes, flow.primary + (size_t)row * source->cols, flow.states[row]) != 0u)
            flow.live_rows = row + 1u;
    }
    /* Cursor-only rows below the last painted row must also survive. */
    if (flow.live_rows <= flow.points[0].row - source->history_count)
        flow.live_rows = flow.points[0].row - source->history_count + 1u;
    if (flow.live_rows <= flow.points[1].row - source->history_count)
        flow.live_rows = flow.points[1].row - source->history_count + 1u;
    for (size_t i = 3u; i < flow.point_count; ++i)
        if (flow.points[i].row >= source->history_count && flow.live_rows <= flow.points[i].row - source->history_count)
            flow.live_rows = flow.points[i].row - source->history_count + 1u;
    status = gty_reflow_validate(&flow);
    if (status != GTY_OK) return status;
    gty_reflow_walk(&flow);
    total = flow.row;
    if (total > UINT32_MAX) return GTY_CAPACITY_EXCEEDED;
    packed_live = total - flow.points[2].packed_row;
    padding = source->rows - flow.live_rows;
    if (padding + packed_live > destination->rows)
        padding = destination->rows > packed_live ? destination->rows - packed_live : 0u;
    start = total + padding > destination->rows ? total + padding - destination->rows : 0u;
    if (map_current && start > flow.points[0].packed_row) start = flow.points[0].packed_row;
    /* All possible failures precede destination mutation. The excluded source
     * remains identical for the second packing pass, which performs no I/O. */
    status = gty_screen_copy_resized(source, destination);
    if (status != GTY_OK) return status;
    flow.destination = destination;
    flow.output = destination->alternate_active ? destination->other_cells : destination->cells;
    flow.output_states = destination->alternate_active ? destination->other_row_states : destination->row_states;
    flow.output_tokens = destination->alternate_active ? destination->other_row_tokens : destination->row_tokens;
    flow.live_start = start;
    flow.first = start > destination->history_capacity ? start - destination->history_capacity : 0u;
    flow.limit = start + destination->rows < total ? start + destination->rows : total;
    cells = (size_t)destination->rows * destination->cols;
    for (index = 0u; index < cells; ++index) {
        flow.output[index].codepoint = ' ';
        flow.output[index].width = 1u;
        flow.output[index].flags &= (uint8_t)~GTY_CELL_CONTINUATION;
        flow.output[index].attrs &= GTY_ATTR_CELL_MASK;
    }
    memset(flow.output_states, 0, (size_t)destination->rows * sizeof(gty_row_state));
    memset(destination->alternate_active ? destination->other_semantic_marks : destination->semantic_marks,
        0,(size_t)destination->rows*(destination->cols+1u));
    destination->history_start = 0u;
    destination->history_count = (uint32_t)(start - flow.first);
    flow.row = 0u; flow.col = 0u;
    gty_reflow_walk(&flow);
    if (flow.limit < total) flow.output_states[destination->rows - 1u].wrap_at = 0u;
    if (map_current) {
        destination->cursor_row = gty_reflow_cursor_row(flow.points[0].packed_row, start, destination->rows);
        destination->cursor_col = flow.points[0].packed_col;
        if (!destination->auto_wrap && destination->cursor_col == destination->cols) --destination->cursor_col;
    }
    destination->saved_cursor[0].row = gty_reflow_cursor_row(flow.points[1].packed_row, start, destination->rows);
    destination->saved_cursor[0].col = flow.points[1].packed_col;
    if (!destination->saved_cursor[0].auto_wrap && destination->saved_cursor[0].col == destination->cols)
        --destination->saved_cursor[0].col;
    {
        int64_t image_rows[GTY_IMAGE_MAX_PLACEMENTS]; uint32_t image_cols[GTY_IMAGE_MAX_PLACEMENTS];
        for (size_t i = 3u; i < 3u+flow.image_count; ++i) {
            image_rows[i - 3u] = (int64_t)flow.points[i].packed_row - (int64_t)start;
            image_cols[i - 3u] = flow.points[i].packed_col;
        }
        gty_images_map_points(destination, image_rows, image_cols);
    }
    if (flow.browse) {
        const gty_reflow_point *point = &flow.points[flow.browse_point];
        uint64_t mapped = point->packed_row < flow.first ? 0u : point->packed_row-flow.first;
        uint32_t row_limit = destination->history_count+destination->rows-1u;
        destination->_browse.point = (gty_text_point){mapped < row_limit ? (uint32_t)mapped : row_limit,point->packed_col};
        gty_screen_browse_reveal(destination);
    }
    gty_screen_mark_all_dirty(destination);
    gty_screen_restore_grapheme_anchor(source, destination);
    return GTY_OK;
}
