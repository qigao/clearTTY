#ifndef CLEARTTY_TEST_BROWSE_TERMIO_CASES_H
#define CLEARTTY_TEST_BROWSE_TERMIO_CASES_H

/* Actual locked native owner with deterministic row-token/event faults. Real
 * ConPTY and original Session provider routing are covered in app_startup_test. */
static gty_status browse_test_op(gty_termio *io, gty_browse_operation operation, gty_browse_state *out) {
    gty_browse_request request = {.operation=operation}; return gty_termio_browse(io,&request,out);
}
static gty_status browse_test_seek(gty_termio *io, uint32_t row, uint32_t col, gty_browse_state *out) {
    gty_browse_request request = {.operation=GTY_BROWSE_SEEK,.point={row,col}};
    return gty_termio_browse(io,&request,out);
}
static gty_status browse_test_move(gty_termio *io, gty_text_motion motion, uint32_t count, gty_browse_state *out) {
    gty_browse_request request = {.operation=GTY_BROWSE_MOVE,.motion=motion,.count=count};
    return gty_termio_browse(io,&request,out);
}
static gty_status browse_test_select(gty_termio *io, gty_selection_unit unit, gty_browse_state *out) {
    gty_browse_request request = {.operation=GTY_BROWSE_SELECT,.unit=unit}; return gty_termio_browse(io,&request,out);
}
static gty_status browse_test_feed(gty_termio *io, const char *text) {
    return gty_terminal_feed(&io->terminal,(const uint8_t *)text,strlen(text));
}
suite("native browse selection owner") {
    static gty_termio io;
    static allocation_probe memory;
    static gty_browse_state state;
    static gty_render_state snapshot;
    static char text[256];
    static size_t length;
    before_each() {
        io = (gty_termio){0}; memory = (allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        state = (gty_browse_state){.cursor={{23u,42u},42u,true}};
        snapshot = (gty_render_state){0};
        InitializeCriticalSection(&io.terminal_lock);
        check_equal(gty_terminal_init_with_history(allocation_probe_allocator(&memory),&io.terminal,4u,8u,3u),GTY_OK);
        io.damage_event = CreateEventW(NULL,FALSE,FALSE,NULL); check_not_null(io.damage_event);
        io.lifecycle = GTY_TERMIO_RUNNING;
    }
    after_each() {
        if (io.damage_event != NULL) check_true(CloseHandle(io.damage_event) != 0);
        gty_render_state_destroy(&snapshot); gty_preedit_destroy(io.preedit);
        gty_terminal_destroy(&io.terminal); DeleteCriticalSection(&io.terminal_lock);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    it("observes without waking and idempotently enters and leaves without allocation") {
        size_t calls = memory.calls;
        check_equal(browse_test_op(&io,GTY_BROWSE_GET,&state),GTY_OK); check_false(state.cursor.active);
        check_equal(WaitForSingleObject(io.damage_event,0u),(DWORD)WAIT_TIMEOUT);
        check_equal(browse_test_op(&io,GTY_BROWSE_ENTER,&state),GTY_OK); check_true(state.cursor.active);
        check_equal(WaitForSingleObject(io.damage_event,0u),(DWORD)WAIT_OBJECT_0);
        check_equal(browse_test_op(&io,GTY_BROWSE_ENTER,&state),GTY_OK);
        check_equal(WaitForSingleObject(io.damage_event,0u),(DWORD)WAIT_TIMEOUT);
        check_equal(browse_test_op(&io,GTY_BROWSE_LEAVE,&state),GTY_OK); check_false(state.cursor.active);
        check_equal(WaitForSingleObject(io.damage_event,0u),(DWORD)WAIT_OBJECT_0);
        check_equal(browse_test_op(&io,GTY_BROWSE_LEAVE,&state),GTY_OK);
        check_equal(WaitForSingleObject(io.damage_event,0u),(DWORD)WAIT_TIMEOUT); check_equal(memory.calls,calls);
    }
    it("selects whole Chinese characters immediately and extends in either direction") {
        check_equal(browse_test_feed(&io,"ab\xe4\xb8\xad" "cd"),GTY_OK);
        check_equal(browse_test_op(&io,GTY_BROWSE_ENTER,&state),GTY_OK);
        check_equal(browse_test_seek(&io,0u,3u,&state),GTY_OK); check_equal(state.cursor.point.col,2u);
        size_t calls = memory.calls; memory.fail_at = calls+1u;
        check_equal(browse_test_select(&io,GTY_SELECT_CHARACTER,&state),GTY_OK); check_true(state.selecting);
        check_equal(gty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),GTY_OK); check_equal(text,"\xe4\xb8\xad");
        check_equal(browse_test_move(&io,GTY_TEXT_RIGHT,1u,&state),GTY_OK);
        check_equal(gty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),GTY_OK); check_equal(text,"\xe4\xb8\xad" "c");
        check_equal(browse_test_move(&io,GTY_TEXT_LEFT,2u,&state),GTY_OK);
        check_equal(gty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),GTY_OK); check_equal(text,"b\xe4\xb8\xad");
        check_equal(memory.calls,calls); check_equal(io.selected.selection_row_count,1u);
    }
    it("extends word selections through soft wraps with the shared separator policy") {
        check_equal(browse_test_feed(&io,"abcdefghij kl"),GTY_OK);
        check_equal(browse_test_op(&io,GTY_BROWSE_ENTER,&state),GTY_OK);
        check_equal(browse_test_seek(&io,1u,1u,&state),GTY_OK);
        check_equal(browse_test_select(&io,GTY_SELECT_WORD,&state),GTY_OK);
        check_equal(gty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),GTY_OK); check_equal(text,"abcdefghij");
        check_equal(browse_test_move(&io,GTY_TEXT_WORD_NEXT,1u,&state),GTY_OK);
        check_equal(gty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),GTY_OK); check_equal(text,"abcdefghij kl");
        check_equal(state.unit,GTY_SELECT_WORD); check_equal(io.selected.selection_row_count,2u);
    }
    it("selects logical lines across soft wraps and retains hard copy boundaries") {
        check_equal(browse_test_feed(&io,"abcdefghij\r\nnext"),GTY_OK);
        check_equal(browse_test_op(&io,GTY_BROWSE_ENTER,&state),GTY_OK);
        check_equal(browse_test_seek(&io,1u,0u,&state),GTY_OK);
        check_equal(browse_test_select(&io,GTY_SELECT_LINE,&state),GTY_OK);
        check_equal(gty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),GTY_OK); check_equal(text,"abcdefghij");
        check_equal(browse_test_move(&io,GTY_TEXT_DOWN,1u,&state),GTY_OK);
        check_equal(gty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),GTY_OK); check_equal(text,"abcdefghij\r\nnext");
    }
    it("copies rectangular columns with independent whole glyph expansion on each row") {
        check_equal(browse_test_feed(&io,"A\xe4\xb8\xad" "B\r\nabcd"),GTY_OK);
        check_equal(browse_test_op(&io,GTY_BROWSE_ENTER,&state),GTY_OK);
        check_equal(browse_test_seek(&io,0u,1u,&state),GTY_OK);
        check_equal(browse_test_select(&io,GTY_SELECT_RECTANGLE,&state),GTY_OK);
        check_equal(browse_test_move(&io,GTY_TEXT_DOWN,1u,&state),GTY_OK);
        check_equal(gty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),GTY_OK); check_equal(text,"\xe4\xb8\xad\r\nb");
        check_true(io.selected.selection.rectangular); check_equal(state.unit,GTY_SELECT_RECTANGLE);
    }
    it("exports complete combining and ZWJ graphemes through the existing clipboard-copy path") {
        check_equal(browse_test_feed(&io,"e\xcc\x81 \xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb"),GTY_OK);
        check_equal(browse_test_op(&io,GTY_BROWSE_ENTER,&state),GTY_OK);
        check_equal(browse_test_seek(&io,0u,0u,&state),GTY_OK);
        check_equal(browse_test_select(&io,GTY_SELECT_CHARACTER,&state),GTY_OK);
        check_equal(browse_test_move(&io,GTY_TEXT_RIGHT,2u,&state),GTY_OK);
        check_equal(gty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),GTY_OK);
        check_equal(text,"e\xcc\x81 \xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb");
    }
    it("ends selection on clear while keeping mode and clears a prior pointer range on entry") {
        check_equal(browse_test_feed(&io,"abc"),GTY_OK);
        check_equal(gty_termio_selection_begin_unit(&io,0u,0u,GTY_SELECT_WORD),GTY_OK); check_true(io.selected.selection.active);
        check_equal(browse_test_op(&io,GTY_BROWSE_ENTER,&state),GTY_OK); check_false(io.selected.selection.active);
        check_equal(browse_test_select(&io,GTY_SELECT_CHARACTER,&state),GTY_OK);
        check_equal(browse_test_op(&io,GTY_BROWSE_CLEAR,&state),GTY_OK); check_true(state.cursor.active); check_false(state.selecting); check_false(io.selected.selection.active);
        check_equal(browse_test_move(&io,GTY_TEXT_LEFT,1u,&state),GTY_OK); check_false(io.selected.selection.active);
    }
    it("remaps the same visual anchor with surviving rows and cancels it on eviction") {
        check_equal(browse_test_feed(&io,"abc\r\ndef\r\nghi\r\njkl"),GTY_OK);
        check_equal(browse_test_op(&io,GTY_BROWSE_ENTER,&state),GTY_OK);
        check_equal(browse_test_seek(&io,1u,1u,&state),GTY_OK);
        check_equal(browse_test_select(&io,GTY_SELECT_CHARACTER,&state),GTY_OK);
        check_equal(browse_test_feed(&io,"\r\nmno\r\npqr\r\nstu\r\nvwx"),GTY_OK);
        gty_selection_owner_revalidate(&io.selected, &io.terminal.screen);
        check_equal(browse_test_op(&io,GTY_BROWSE_GET,&state),GTY_OK); check_true(state.selecting);
        check_equal(io.selected.selection_anchor_row,0u); check_equal(state.cursor.point.row,0u);
        check_equal(browse_test_move(&io,GTY_TEXT_RIGHT,1u,&state),GTY_OK);
        check_equal(gty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),GTY_OK); check_equal(text,"ef");
        check_equal(browse_test_feed(&io,"\r\nyz"),GTY_OK); gty_selection_owner_revalidate(&io.selected, &io.terminal.screen);
        check_equal(browse_test_op(&io,GTY_BROWSE_GET,&state),GTY_OK); check_true(state.cursor.active); check_false(state.selecting);
    }
    it("cancels overwritten selection without leaving mode or extending an expired anchor") {
        check_equal(browse_test_feed(&io,"abc"),GTY_OK);
        check_equal(browse_test_op(&io,GTY_BROWSE_ENTER,&state),GTY_OK);
        check_equal(browse_test_seek(&io,0u,1u,&state),GTY_OK);
        check_equal(browse_test_select(&io,GTY_SELECT_WORD,&state),GTY_OK);
        check_equal(browse_test_feed(&io,"\x1b[Hxxx"),GTY_OK); gty_selection_owner_revalidate(&io.selected, &io.terminal.screen);
        check_equal(browse_test_op(&io,GTY_BROWSE_GET,&state),GTY_OK); check_true(state.cursor.active); check_false(state.selecting);
        check_equal(browse_test_move(&io,GTY_TEXT_RIGHT,1u,&state),GTY_OK); check_false(io.selected.selection.active);
    }
    it("retains mode while reset and bank changes invalidate selected rows") {
        check_equal(browse_test_feed(&io,"abc"),GTY_OK);
        check_equal(browse_test_op(&io,GTY_BROWSE_ENTER,&state),GTY_OK);
        check_equal(browse_test_select(&io,GTY_SELECT_LINE,&state),GTY_OK);
        check_equal(browse_test_feed(&io,"\x1b[?1049h"),GTY_OK); gty_selection_owner_revalidate(&io.selected, &io.terminal.screen);
        check_equal(browse_test_op(&io,GTY_BROWSE_GET,&state),GTY_OK); check_true(state.cursor.active); check_false(state.selecting);
        check_equal(browse_test_select(&io,GTY_SELECT_CHARACTER,&state),GTY_OK);
        check_equal(browse_test_feed(&io,"\x1b" "c"),GTY_OK); gty_selection_owner_revalidate(&io.selected, &io.terminal.screen);
        check_equal(browse_test_op(&io,GTY_BROWSE_GET,&state),GTY_OK); check_true(state.cursor.active); check_false(state.selecting);
    }
    it("searches from the browse point and moves it through exact and existing TRE results") {
        check_equal(browse_test_feed(&io,"one two one"),GTY_OK);
        check_equal(browse_test_op(&io,GTY_BROWSE_ENTER,&state),GTY_OK);
        check_equal(browse_test_seek(&io,0u,4u,&state),GTY_OK);
        check_equal(browse_test_select(&io,GTY_SELECT_CHARACTER,&state),GTY_OK);
        gty_search_match match;
        check_equal(gty_termio_find(&io,vstr_from_cstr("one"),false,true,&match),GTY_OK); check_true(match.found); check_equal(match.row,1u);
        check_equal(browse_test_op(&io,GTY_BROWSE_GET,&state),GTY_OK); check_false(state.selecting); check_equal(state.cursor.point.row,1u); check_equal(state.cursor.point.col,0u);
        check_equal(gty_termio_find(&io,vstr_from_cstr("one"),false,false,&match),GTY_OK); check_true(match.wrapped); check_equal(match.row,0u);
        check_equal(browse_test_move(&io,GTY_TEXT_WORD_NEXT,1u,&state),GTY_OK); check_false(io.selected.selection.active); check_equal(state.cursor.point.col,4u);
        check_equal(gty_termio_find_regex(&io,vstr_from_cstr("o.e"),true,true,&match),GTY_OK); check_true(match.found); check_equal(match.row,0u); check_equal(match.first_col,0u);
        check_equal(browse_test_op(&io,GTY_BROWSE_GET,&state),GTY_OK); check_equal(state.cursor.point.col,0u);
        check_equal(gty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),GTY_OK); check_equal(text,"one");
        check_equal(gty_termio_find(&io,vstr_from_cstr("absent"),false,false,&match),GTY_OK); check_false(match.found);
        check_equal(gty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),GTY_OK); check_equal(text,"one");
    }
    it("preflights every selected row version before committing a cursor or selection") {
        check_equal(browse_test_feed(&io,"abc\r\ndef"),GTY_OK);
        check_equal(browse_test_op(&io,GTY_BROWSE_ENTER,&state),GTY_OK);
        check_equal(browse_test_seek(&io,0u,0u,&state),GTY_OK);
        io.terminal.screen.row_tokens[0] = 0u;
        uint64_t generation = io.terminal.screen.generation;
        check_equal(browse_test_select(&io,GTY_SELECT_LINE,&state),GTY_CAPACITY_EXCEEDED); check_false(io.selected.selection.active);
        check_equal(io.terminal.screen.generation,generation);
        io.terminal.screen.row_tokens[0] = 42u;
        check_equal(browse_test_select(&io,GTY_SELECT_CHARACTER,&state),GTY_OK);
        io.terminal.screen.row_tokens[1] = 0u; generation = io.terminal.screen.generation;
        check_equal(browse_test_move(&io,GTY_TEXT_DOWN,1u,&state),GTY_CAPACITY_EXCEEDED);
        check_equal(io.terminal.screen.generation,generation); check_equal(io.terminal.screen._browse.point.row,0u);
        check_true(io.selected.selection_browsing); check_equal(io.selected.selection.last_row,0u);
    }
    it("propagates malformed target data before cursor commit and preserves caller state") {
        check_equal(browse_test_op(&io,GTY_BROWSE_ENTER,&state),GTY_OK);
        io.terminal.screen.cells[1].width = 3u;
        state.cursor.point.row = 23u; uint64_t generation = io.terminal.screen.generation;
        check_equal(browse_test_move(&io,GTY_TEXT_RIGHT,1u,&state),GTY_INVALID_DATA);
        check_equal(state.cursor.point.row,23u); check_equal(io.terminal.screen._browse.point.col,0u);
        check_equal(io.terminal.screen.generation,generation);
    }
    it("propagates wake failure once after commit while preserving caller output") {
        check_true(CloseHandle(io.damage_event) != 0); io.damage_event = NULL;
        check_equal(browse_test_op(&io,GTY_BROWSE_ENTER,&state),GTY_DEPENDENCY_ERROR); check_equal(state.cursor.point.row,23u);
        check_equal(browse_test_op(&io,GTY_BROWSE_GET,&state),GTY_OK); check_true(state.cursor.active);
        check_equal(browse_test_op(&io,GTY_BROWSE_LEAVE,&state),GTY_DEPENDENCY_ERROR); check_true(state.cursor.active);
        check_equal(browse_test_op(&io,GTY_BROWSE_GET,&state),GTY_OK); check_false(state.cursor.active);
    }
    it("rejects stopped, inactive and malformed requests before mutation or output publication") {
        gty_browse_request request = {.operation=GTY_BROWSE_MOVE,.motion=GTY_TEXT_LEFT,.count=0u};
        check_equal(gty_termio_browse(&io,&request,&state),GTY_INVALID_ARGUMENT); check_equal(state.cursor.point.row,23u);
        check_equal(browse_test_move(&io,GTY_TEXT_LEFT,1u,&state),GTY_INVALID_STATE);
        check_equal(browse_test_select(&io,GTY_SELECT_WORD,&state),GTY_INVALID_STATE);
        check_equal(browse_test_op(&io,GTY_BROWSE_CLEAR,&state),GTY_INVALID_STATE);
        io.lifecycle = GTY_TERMIO_STOPPED;
        check_equal(browse_test_op(&io,GTY_BROWSE_GET,&state),GTY_INVALID_STATE);
        check_equal(state.cursor.point.row,23u); check_false(io.terminal.screen._browse.active);
        check_equal(WaitForSingleObject(io.damage_event,0u),(DWORD)WAIT_TIMEOUT);
    }
    it("keeps preedit ink and caret from replacing the independent browse snapshot cursor") {
        check_equal(gty_preedit_create(allocation_probe_allocator(&memory),&io.preedit),GTY_OK);
        check_equal(gty_render_state_init(allocation_probe_allocator(&memory),&snapshot,4u,8u),GTY_OK);
        check_equal(browse_test_feed(&io,"abc"),GTY_OK);
        uint8_t attribute = 0u;
        check_equal(gty_termio_preedit(&io,vstr_from_cstr("X"),&attribute,1u,1u),GTY_OK);
        size_t copied;
        check_equal(gty_termio_sync_render_state(&io,&snapshot,&copied),GTY_OK);
        check_equal(gty_render_state_cell(&snapshot,0u,3u)->codepoint,(uint32_t)'X');
        check_equal(browse_test_op(&io,GTY_BROWSE_ENTER,&state),GTY_OK);
        check_equal(browse_test_seek(&io,0u,0u,&state),GTY_OK);
        check_equal(gty_termio_sync_render_state(&io,&snapshot,&copied),GTY_OK);
        check_equal(gty_render_state_cell(&snapshot,0u,3u)->codepoint,(uint32_t)' ');
        check_true(snapshot.cursor_visible); check_equal(snapshot.cursor_col,0u); check_equal(snapshot.cursor_style,GTY_CURSOR_STEADY_BLOCK);
        /* The native IME context owner explicitly cancels composition before a
         * user mode change; the browse query does not rewrite that owner. */
        vstr empty = {0}; check_equal(gty_termio_preedit(&io,empty,NULL,0u,0u),GTY_OK);
        check_equal(browse_test_op(&io,GTY_BROWSE_LEAVE,&state),GTY_OK);
        check_equal(gty_termio_sync_render_state(&io,&snapshot,&copied),GTY_OK);
        check_equal(snapshot.cursor_col,3u); check_equal(snapshot.cursor_style,GTY_CURSOR_DEFAULT_STYLE);
    }
}
#endif
