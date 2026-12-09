#include "navigation_owner_internal.h"

cleartty_status navigation_decode(vstr query, uint32_t scalars[CLEARTTY_SEARCH_MAX_CODEPOINTS],
    size_t *out_length) {
    size_t length = 0u;
    if (!vstr_is_valid(query) || query.len == 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (query.len > CLEARTTY_SEARCH_MAX_CODEPOINTS * 4u) return CLEARTTY_CAPACITY_EXCEEDED;
    if (!vstr_utf8_valid(query)) return CLEARTTY_INVALID_DATA;
    while (query.len != 0u) {
        if (length == CLEARTTY_SEARCH_MAX_CODEPOINTS) return CLEARTTY_CAPACITY_EXCEEDED;
        if (!vstr_utf8_next(&query, &scalars[length++])) return CLEARTTY_INVALID_DATA;
    }
    *out_length = length;
    return CLEARTTY_OK;
}

cleartty_status navigation_find(selection_owner *owner, cleartty_screen *screen,
    const uint32_t *scalars, size_t length, bool regex, bool backwards, bool restart,
    cleartty_search_match *out_match) {
    cleartty_search_match match;
    cleartty_search_origin origin;
    cleartty_status status;
    uint32_t history, top;
    history = screen->alternate_active ? 0u : screen->history_count;
    top = history - screen->view_offset;
    cleartty_browse_cursor browse;
    status = cleartty_screen_browse_get(screen,&browse);
    if (status != CLEARTTY_OK) return status;
    if (browse.active) {
        origin = (cleartty_search_origin){browse.point.row,browse.point.col,!restart};
    } else if (!restart && owner->selection.active) {
        origin = (cleartty_search_origin){owner->selection.first_row, owner->selection.first_col, true};
    } else {
        origin = backwards ? (cleartty_search_origin){top + screen->rows - 1u, screen->cols - 1u, false} :
            (cleartty_search_origin){top, 0u, false};
    }
    status = regex ? cleartty_screen_find_regex(screen, scalars, length, origin, backwards, &match) :
        cleartty_screen_find(screen, scalars, length, origin, backwards, &match);
    if (status == CLEARTTY_OK && match.found) {
        if (browse.active) {
            status = cleartty_screen_browse_seek(screen,(cleartty_text_point){match.row,match.first_col});
            if (status != CLEARTTY_OK) return status;
        }
        uint32_t next_top = match.row < history ? match.row : history;
        screen->view_offset = history - next_top;
        owner->selection = (cleartty_selection){match.row, match.first_col,
            match.last_row, match.last_col, true, false};
        owner->selection_dragging = false;
        owner->selection_moved = false;
        owner->selection_browsing = false;
        status = selection_owner_remember(owner, screen);
        cleartty_screen_mark_all_dirty(screen);
    }
    if (status != CLEARTTY_OK) return status;
    *out_match = match;
    return CLEARTTY_OK;
}

cleartty_status navigation_shell_action(selection_owner *owner, cleartty_screen *screen,
    bool output, bool backwards, bool *out_changed) {
    bool changed = false;
    cleartty_status status;
    uint32_t history = screen->alternate_active ? 0u : screen->history_count;
    if (screen->view_offset > history) {
        return CLEARTTY_INVALID_STATE;
    }
    uint32_t top = history-screen->view_offset;
    if (output) {
        cleartty_search_origin origin;
        if (owner->selection.active) origin = backwards ?
            (cleartty_search_origin){owner->selection.first_row,owner->selection.first_col,true} :
            (cleartty_search_origin){owner->selection.last_row,owner->selection.last_col,true};
        else origin = backwards ? (cleartty_search_origin){top+screen->rows-1u,screen->cols,false} :
            (cleartty_search_origin){top,0u,false};
        cleartty_selection selection;
        status = cleartty_screen_command_output(screen,origin,backwards,&selection);
        if (status == CLEARTTY_OK && selection.active) {
            owner->selection = selection;
            owner->selection_dragging = owner->selection_moved = false;
            owner->selection_browsing = false;
            status = selection_owner_remember(owner, screen);
            if (status == CLEARTTY_OK) {
                screen->view_offset = history-(selection.first_row < history ? selection.first_row : history);
                changed = true;
            }
        }
    } else {
        cleartty_semantic_position position;
        cleartty_search_origin origin = {top,backwards ? 0u : screen->cols,false};
        status = cleartty_screen_prompt(screen,origin,backwards,&position);
        if (status == CLEARTTY_OK && position.found) {
            uint32_t offset = history-(position.row < history ? position.row : history);
            changed = offset != screen->view_offset;
            screen->view_offset = offset;
        }
    }
    if (changed) cleartty_screen_mark_all_dirty(screen);
    if (status != CLEARTTY_OK) return status;
    *out_changed = changed;
    return CLEARTTY_OK;
}

static cleartty_status browse_state(const selection_owner *owner, const cleartty_screen *screen, cleartty_browse_state *out) {
    cleartty_browse_cursor cursor;
    cleartty_status status = cleartty_screen_browse_get(screen,&cursor);
    if (status != CLEARTTY_OK) return status;
    if (owner->selection_browsing && (!cursor.active || !owner->selection.active || owner->selection_dragging ||
        (unsigned)owner->selection_unit > CLEARTTY_SELECT_RECTANGLE ||
        owner->selection_anchor_row < owner->selection.first_row || owner->selection_anchor_row > owner->selection.last_row))
        return CLEARTTY_INVALID_STATE;
    *out = (cleartty_browse_state){cursor,owner->selection_browsing,
        owner->selection_browsing ? owner->selection_unit : CLEARTTY_SELECT_CHARACTER};
    return CLEARTTY_OK;
}

/* Verify admission before a cursor mutation. The same locked rows are consumed
 * by remember_selection after commit; no second cache or allocation is needed. */
static cleartty_status browse_admit_selection(const cleartty_screen *screen, const cleartty_selection *selection) {
    for (uint32_t row = selection->first_row; row <= selection->last_row; ++row)
        if (cleartty_screen_logical_row_token(screen,row) == 0u) return CLEARTTY_CAPACITY_EXCEEDED;
    return CLEARTTY_OK;
}

cleartty_status navigation_browse(selection_owner *owner, cleartty_screen *screen,
    const cleartty_browse_request *request, cleartty_browse_state *out) {
    cleartty_browse_state before;
    cleartty_status status = browse_state(owner,screen,&before);
    if (status != CLEARTTY_OK) return status;
    if (request->operation == CLEARTTY_BROWSE_GET) { *out = before; return CLEARTTY_OK; }
    if (request->operation == CLEARTTY_BROWSE_ENTER || request->operation == CLEARTTY_BROWSE_LEAVE) {
        bool enter = request->operation == CLEARTTY_BROWSE_ENTER;
        status = cleartty_screen_browse_set(screen,enter);
        if (status != CLEARTTY_OK) return status;
        if (before.cursor.active != enter) selection_owner_forget(owner);
        return browse_state(owner,screen,out);
    }
    if (!before.cursor.active) return CLEARTTY_INVALID_STATE;
    if (request->operation == CLEARTTY_BROWSE_CLEAR) {
        bool changed = owner->selection.active || owner->selection_dragging || owner->selection_browsing;
        selection_owner_forget(owner);
        if (changed) {
            (void)cleartty_screen_set_synchronized_output(screen,false);
            cleartty_screen_mark_all_dirty(screen);
        }
        return browse_state(owner,screen,out);
    }
    cleartty_text_point next = before.cursor.point;
    bool selecting = request->operation == CLEARTTY_BROWSE_SELECT || before.selecting;
    cleartty_selection_unit unit = request->operation == CLEARTTY_BROWSE_SELECT ? request->unit : before.unit;
    cleartty_text_point anchor = request->operation == CLEARTTY_BROWSE_SELECT ? next :
        (cleartty_text_point){owner->selection_anchor_row,owner->selection_anchor_col};
    if (request->operation == CLEARTTY_BROWSE_MOVE) {
        status = cleartty_screen_text_move(screen,next,request->motion,request->count,before.cursor.preferred_col,&next);
    } else if (request->operation == CLEARTTY_BROWSE_SEEK) {
        cleartty_selection normalized;
        status = cleartty_screen_text_select(screen,request->point,request->point,CLEARTTY_SELECT_CHARACTER,&normalized);
        if (status != CLEARTTY_OK) return status;
        next = (cleartty_text_point){normalized.first_row,normalized.first_col};
    }
    if (status != CLEARTTY_OK) return status;
    if (selecting) {
        cleartty_selection candidate;
        status = cleartty_screen_text_select(screen,anchor,next,unit,&candidate);
        if (status != CLEARTTY_OK) return status;
        status = browse_admit_selection(screen,&candidate);
        if (status != CLEARTTY_OK) return status;
        if (request->operation == CLEARTTY_BROWSE_MOVE) status = cleartty_screen_browse_move(screen,request->motion,request->count);
        else if (request->operation == CLEARTTY_BROWSE_SEEK) status = cleartty_screen_browse_seek(screen,request->point);
        if (status != CLEARTTY_OK) return status;
        owner->selection = candidate;
        owner->selection_anchor_row = anchor.row; owner->selection_anchor_col = anchor.col;
        owner->selection_unit = unit;
        owner->selection_dragging = owner->selection_moved = false; owner->selection_browsing = true;
        status = selection_owner_remember(owner, screen);
        if (status != CLEARTTY_OK) return status;
        (void)cleartty_screen_set_synchronized_output(screen,false);
        cleartty_screen_mark_all_dirty(screen);
        return browse_state(owner,screen,out);
    }
    if (request->operation == CLEARTTY_BROWSE_MOVE) status = cleartty_screen_browse_move(screen,request->motion,request->count);
    else if (request->operation == CLEARTTY_BROWSE_SEEK) status = cleartty_screen_browse_seek(screen,request->point);
    if (status != CLEARTTY_OK) return status;
    selection_owner_forget(owner);
    return browse_state(owner,screen,out);
}

cleartty_status navigation_regex_capture(stl_allocator allocator, const cleartty_screen *screen,
    uint64_t namespace_id, cleartty_regex_capture_request *request) {
    if (namespace_id == 0u || screen->rows == 0u || screen->view_offset > screen->history_count)
        return CLEARTTY_INVALID_STATE;
    const uint32_t top = selection_view_top(screen);
    cleartty_regex_snapshot *snapshot = NULL;
    const cleartty_status status = cleartty_screen_regex_snapshot(allocator, screen, request->pattern,
        request->length, top, top + screen->rows - 1u, request->limits, &snapshot);
    if (status == CLEARTTY_OK) {
        request->snapshot = snapshot;
        request->namespace_id = namespace_id;
    }
    return status;
}

cleartty_status navigation_regex_current(const cleartty_screen *screen, uint64_t namespace_id,
    cleartty_regex_current_request *request) {
    if (namespace_id == 0u) return CLEARTTY_INVALID_STATE;
    cleartty_regex_target_state state = {0};
    cleartty_status status = CLEARTTY_OK;
    if (namespace_id == request->namespace_id)
        status = cleartty_screen_regex_snapshot_current(screen, request->snapshot, request->index, &state);
    if (status == CLEARTTY_OK) request->state = state;
    return status;
}
