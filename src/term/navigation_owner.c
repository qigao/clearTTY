#include "navigation_owner_internal.h"

gty_status gty_navigation_decode(vstr query, uint32_t scalars[GTY_SEARCH_MAX_CODEPOINTS],
    size_t *out_length) {
    size_t length = 0u;
    if (!vstr_is_valid(query) || query.len == 0u) return GTY_INVALID_ARGUMENT;
    if (query.len > GTY_SEARCH_MAX_CODEPOINTS * 4u) return GTY_CAPACITY_EXCEEDED;
    if (!vstr_utf8_valid(query)) return GTY_INVALID_DATA;
    while (query.len != 0u) {
        if (length == GTY_SEARCH_MAX_CODEPOINTS) return GTY_CAPACITY_EXCEEDED;
        if (!vstr_utf8_next(&query, &scalars[length++])) return GTY_INVALID_DATA;
    }
    *out_length = length;
    return GTY_OK;
}

gty_status gty_navigation_find(gty_selection_owner *owner, gty_screen *screen,
    const uint32_t *scalars, size_t length, bool regex, bool backwards, bool restart,
    gty_search_match *out_match) {
    gty_search_match match;
    gty_search_origin origin;
    gty_status status;
    uint32_t history, top;
    history = screen->alternate_active ? 0u : screen->history_count;
    top = history - screen->view_offset;
    gty_browse_cursor browse;
    status = gty_screen_browse_get(screen,&browse);
    if (status != GTY_OK) return status;
    if (browse.active) {
        origin = (gty_search_origin){browse.point.row,browse.point.col,!restart};
    } else if (!restart && owner->selection.active) {
        origin = (gty_search_origin){owner->selection.first_row, owner->selection.first_col, true};
    } else {
        origin = backwards ? (gty_search_origin){top + screen->rows - 1u, screen->cols - 1u, false} :
            (gty_search_origin){top, 0u, false};
    }
    status = regex ? gty_screen_find_regex(screen, scalars, length, origin, backwards, &match) :
        gty_screen_find(screen, scalars, length, origin, backwards, &match);
    if (status == GTY_OK && match.found) {
        if (browse.active) {
            status = gty_screen_browse_seek(screen,(gty_text_point){match.row,match.first_col});
            if (status != GTY_OK) return status;
        }
        uint32_t next_top = match.row < history ? match.row : history;
        screen->view_offset = history - next_top;
        owner->selection = (gty_selection){match.row, match.first_col,
            match.last_row, match.last_col, true, false};
        owner->selection_dragging = false;
        owner->selection_moved = false;
        owner->selection_browsing = false;
        status = gty_selection_owner_remember(owner, screen);
        gty_screen_mark_all_dirty(screen);
    }
    if (status != GTY_OK) return status;
    *out_match = match;
    return GTY_OK;
}

gty_status gty_navigation_shell_action(gty_selection_owner *owner, gty_screen *screen,
    bool output, bool backwards, bool *out_changed) {
    bool changed = false;
    gty_status status;
    uint32_t history = screen->alternate_active ? 0u : screen->history_count;
    if (screen->view_offset > history) {
        return GTY_INVALID_STATE;
    }
    uint32_t top = history-screen->view_offset;
    if (output) {
        gty_search_origin origin;
        if (owner->selection.active) origin = backwards ?
            (gty_search_origin){owner->selection.first_row,owner->selection.first_col,true} :
            (gty_search_origin){owner->selection.last_row,owner->selection.last_col,true};
        else origin = backwards ? (gty_search_origin){top+screen->rows-1u,screen->cols,false} :
            (gty_search_origin){top,0u,false};
        gty_selection selection;
        status = gty_screen_command_output(screen,origin,backwards,&selection);
        if (status == GTY_OK && selection.active) {
            owner->selection = selection;
            owner->selection_dragging = owner->selection_moved = false;
            owner->selection_browsing = false;
            status = gty_selection_owner_remember(owner, screen);
            if (status == GTY_OK) {
                screen->view_offset = history-(selection.first_row < history ? selection.first_row : history);
                changed = true;
            }
        }
    } else {
        gty_semantic_position position;
        gty_search_origin origin = {top,backwards ? 0u : screen->cols,false};
        status = gty_screen_prompt(screen,origin,backwards,&position);
        if (status == GTY_OK && position.found) {
            uint32_t offset = history-(position.row < history ? position.row : history);
            changed = offset != screen->view_offset;
            screen->view_offset = offset;
        }
    }
    if (changed) gty_screen_mark_all_dirty(screen);
    if (status != GTY_OK) return status;
    *out_changed = changed;
    return GTY_OK;
}

static gty_status browse_state(const gty_selection_owner *owner, const gty_screen *screen, gty_browse_state *out) {
    gty_browse_cursor cursor;
    gty_status status = gty_screen_browse_get(screen,&cursor);
    if (status != GTY_OK) return status;
    if (owner->selection_browsing && (!cursor.active || !owner->selection.active || owner->selection_dragging ||
        (unsigned)owner->selection_unit > GTY_SELECT_RECTANGLE ||
        owner->selection_anchor_row < owner->selection.first_row || owner->selection_anchor_row > owner->selection.last_row))
        return GTY_INVALID_STATE;
    *out = (gty_browse_state){cursor,owner->selection_browsing,
        owner->selection_browsing ? owner->selection_unit : GTY_SELECT_CHARACTER};
    return GTY_OK;
}

/* Verify admission before a cursor mutation. The same locked rows are consumed
 * by remember_selection after commit; no second cache or allocation is needed. */
static gty_status browse_admit_selection(const gty_screen *screen, const gty_selection *selection) {
    for (uint32_t row = selection->first_row; row <= selection->last_row; ++row)
        if (gty_screen_logical_row_token(screen,row) == 0u) return GTY_CAPACITY_EXCEEDED;
    return GTY_OK;
}

gty_status gty_navigation_browse(gty_selection_owner *owner, gty_screen *screen,
    const gty_browse_request *request, gty_browse_state *out) {
    gty_browse_state before;
    gty_status status = browse_state(owner,screen,&before);
    if (status != GTY_OK) return status;
    if (request->operation == GTY_BROWSE_GET) { *out = before; return GTY_OK; }
    if (request->operation == GTY_BROWSE_ENTER || request->operation == GTY_BROWSE_LEAVE) {
        bool enter = request->operation == GTY_BROWSE_ENTER;
        status = gty_screen_browse_set(screen,enter);
        if (status != GTY_OK) return status;
        if (before.cursor.active != enter) gty_selection_owner_forget(owner);
        return browse_state(owner,screen,out);
    }
    if (!before.cursor.active) return GTY_INVALID_STATE;
    if (request->operation == GTY_BROWSE_CLEAR) {
        bool changed = owner->selection.active || owner->selection_dragging || owner->selection_browsing;
        gty_selection_owner_forget(owner);
        if (changed) {
            (void)gty_screen_set_synchronized_output(screen,false);
            gty_screen_mark_all_dirty(screen);
        }
        return browse_state(owner,screen,out);
    }
    gty_text_point next = before.cursor.point;
    bool selecting = request->operation == GTY_BROWSE_SELECT || before.selecting;
    gty_selection_unit unit = request->operation == GTY_BROWSE_SELECT ? request->unit : before.unit;
    gty_text_point anchor = request->operation == GTY_BROWSE_SELECT ? next :
        (gty_text_point){owner->selection_anchor_row,owner->selection_anchor_col};
    if (request->operation == GTY_BROWSE_MOVE) {
        status = gty_screen_text_move(screen,next,request->motion,request->count,before.cursor.preferred_col,&next);
    } else if (request->operation == GTY_BROWSE_SEEK) {
        gty_selection normalized;
        status = gty_screen_text_select(screen,request->point,request->point,GTY_SELECT_CHARACTER,&normalized);
        if (status != GTY_OK) return status;
        next = (gty_text_point){normalized.first_row,normalized.first_col};
    }
    if (status != GTY_OK) return status;
    if (selecting) {
        gty_selection candidate;
        status = gty_screen_text_select(screen,anchor,next,unit,&candidate);
        if (status != GTY_OK) return status;
        status = browse_admit_selection(screen,&candidate);
        if (status != GTY_OK) return status;
        if (request->operation == GTY_BROWSE_MOVE) status = gty_screen_browse_move(screen,request->motion,request->count);
        else if (request->operation == GTY_BROWSE_SEEK) status = gty_screen_browse_seek(screen,request->point);
        if (status != GTY_OK) return status;
        owner->selection = candidate;
        owner->selection_anchor_row = anchor.row; owner->selection_anchor_col = anchor.col;
        owner->selection_unit = unit;
        owner->selection_dragging = owner->selection_moved = false; owner->selection_browsing = true;
        status = gty_selection_owner_remember(owner, screen);
        if (status != GTY_OK) return status;
        (void)gty_screen_set_synchronized_output(screen,false);
        gty_screen_mark_all_dirty(screen);
        return browse_state(owner,screen,out);
    }
    if (request->operation == GTY_BROWSE_MOVE) status = gty_screen_browse_move(screen,request->motion,request->count);
    else if (request->operation == GTY_BROWSE_SEEK) status = gty_screen_browse_seek(screen,request->point);
    if (status != GTY_OK) return status;
    gty_selection_owner_forget(owner);
    return browse_state(owner,screen,out);
}

gty_status gty_navigation_regex_capture(stl_allocator allocator, const gty_screen *screen,
    uint64_t namespace_id, gty_regex_capture_request *request) {
    if (namespace_id == 0u || screen->rows == 0u || screen->view_offset > screen->history_count)
        return GTY_INVALID_STATE;
    const uint32_t top = gty_selection_view_top(screen);
    gty_regex_snapshot *snapshot = NULL;
    const gty_status status = gty_screen_regex_snapshot(allocator, screen, request->pattern,
        request->length, top, top + screen->rows - 1u, request->limits, &snapshot);
    if (status == GTY_OK) {
        request->snapshot = snapshot;
        request->namespace_id = namespace_id;
    }
    return status;
}

gty_status gty_navigation_regex_current(const gty_screen *screen, uint64_t namespace_id,
    gty_regex_current_request *request) {
    if (namespace_id == 0u) return GTY_INVALID_STATE;
    gty_regex_target_state state = {0};
    gty_status status = GTY_OK;
    if (namespace_id == request->namespace_id)
        status = gty_screen_regex_snapshot_current(screen, request->snapshot, request->index, &state);
    if (status == GTY_OK) request->state = state;
    return status;
}
