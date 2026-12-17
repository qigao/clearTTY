#ifndef CLEARTTY_TEST_BROWSE_TERMIO_CASES_H
#define CLEARTTY_TEST_BROWSE_TERMIO_CASES_H

/* Actual locked native owner with deterministic row-token/event faults. Real
 * ConPTY and original Session provider routing are covered in app_startup_test. */
static cleartty_status browse_test_op(cleartty_termio *io, cleartty_browse_operation operation, cleartty_browse_state *out) {
    cleartty_browse_request request = {.operation=operation}; return cleartty_termio_browse(io,&request,out);
}
static cleartty_status browse_test_seek(cleartty_termio *io, uint32_t row, uint32_t col, cleartty_browse_state *out) {
    cleartty_browse_request request = {.operation=CLEARTTY_BROWSE_SEEK,.point={row,col}};
    return cleartty_termio_browse(io,&request,out);
}
static cleartty_status browse_test_move(cleartty_termio *io, cleartty_text_motion motion, uint32_t count, cleartty_browse_state *out) {
    cleartty_browse_request request = {.operation=CLEARTTY_BROWSE_MOVE,.motion=motion,.count=count};
    return cleartty_termio_browse(io,&request,out);
}
static cleartty_status browse_test_select(cleartty_termio *io, cleartty_selection_unit unit, cleartty_browse_state *out) {
    cleartty_browse_request request = {.operation=CLEARTTY_BROWSE_SELECT,.unit=unit}; return cleartty_termio_browse(io,&request,out);
}
static cleartty_status browse_test_feed(cleartty_termio *io, const char *text) {
    return cleartty_terminal_feed(&io->terminal,(const uint8_t *)text,strlen(text));
}
suite("native browse selection owner") {
    static cleartty_termio io;
    static allocation_probe memory;
    static cleartty_browse_state state;
    static cleartty_render_state snapshot;
    static char text[256];
    static size_t length;
    before_each() {
        io = (cleartty_termio){0}; memory = (allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        state = (cleartty_browse_state){.cursor={{23u,42u},42u,true}};
        snapshot = (cleartty_render_state){0};
        check_equal(mtx_init(&io.terminal_lock, mtx_recursive), thrd_success);
        check_equal(cleartty_terminal_init_with_history(allocation_probe_allocator(&memory),&io.terminal,4u,8u,3u),CLEARTTY_OK);
        io.damage_event = CreateEventW(NULL,FALSE,FALSE,NULL); check_not_null(io.damage_event);
        state_exchange(&io.lifecycle, TERMIO_RUNNING);
    }
    after_each() {
        if (io.damage_event != NULL) check_true(CloseHandle(io.damage_event) != 0);
        cleartty_render_state_destroy(&snapshot); cleartty_preedit_destroy(io.preedit);
        cleartty_terminal_destroy(&io.terminal); mtx_destroy(&io.terminal_lock);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    it("observes without waking and idempotently enters and leaves without allocation") {
        size_t calls = memory.calls;
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_GET,&state),CLEARTTY_OK); check_false(state.cursor.active);
        check_equal(WaitForSingleObject(io.damage_event,0u),(DWORD)WAIT_TIMEOUT);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_ENTER,&state),CLEARTTY_OK); check_true(state.cursor.active);
        check_equal(WaitForSingleObject(io.damage_event,0u),(DWORD)WAIT_OBJECT_0);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_ENTER,&state),CLEARTTY_OK);
        check_equal(WaitForSingleObject(io.damage_event,0u),(DWORD)WAIT_TIMEOUT);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_LEAVE,&state),CLEARTTY_OK); check_false(state.cursor.active);
        check_equal(WaitForSingleObject(io.damage_event,0u),(DWORD)WAIT_OBJECT_0);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_LEAVE,&state),CLEARTTY_OK);
        check_equal(WaitForSingleObject(io.damage_event,0u),(DWORD)WAIT_TIMEOUT); check_equal(memory.calls,calls);
    }
    it("selects whole Chinese characters immediately and extends in either direction") {
        check_equal(browse_test_feed(&io,"ab\xe4\xb8\xad" "cd"),CLEARTTY_OK);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_ENTER,&state),CLEARTTY_OK);
        check_equal(browse_test_seek(&io,0u,3u,&state),CLEARTTY_OK); check_equal(state.cursor.point.col,2u);
        size_t calls = memory.calls; memory.fail_at = calls+1u;
        check_equal(browse_test_select(&io,CLEARTTY_SELECT_CHARACTER,&state),CLEARTTY_OK); check_true(state.selecting);
        check_equal(cleartty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"\xe4\xb8\xad");
        check_equal(browse_test_move(&io,CLEARTTY_TEXT_RIGHT,1u,&state),CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"\xe4\xb8\xad" "c");
        check_equal(browse_test_move(&io,CLEARTTY_TEXT_LEFT,2u,&state),CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"b\xe4\xb8\xad");
        check_equal(memory.calls,calls); check_equal(io.selected.selection_row_count,1u);
    }
    it("extends word selections through soft wraps with the shared separator policy") {
        check_equal(browse_test_feed(&io,"abcdefghij kl"),CLEARTTY_OK);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_ENTER,&state),CLEARTTY_OK);
        check_equal(browse_test_seek(&io,1u,1u,&state),CLEARTTY_OK);
        check_equal(browse_test_select(&io,CLEARTTY_SELECT_WORD,&state),CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"abcdefghij");
        check_equal(browse_test_move(&io,CLEARTTY_TEXT_WORD_NEXT,1u,&state),CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"abcdefghij kl");
        check_equal(state.unit,CLEARTTY_SELECT_WORD); check_equal(io.selected.selection_row_count,2u);
    }
    it("selects logical lines across soft wraps and retains hard copy boundaries") {
        check_equal(browse_test_feed(&io,"abcdefghij\r\nnext"),CLEARTTY_OK);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_ENTER,&state),CLEARTTY_OK);
        check_equal(browse_test_seek(&io,1u,0u,&state),CLEARTTY_OK);
        check_equal(browse_test_select(&io,CLEARTTY_SELECT_LINE,&state),CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"abcdefghij");
        check_equal(browse_test_move(&io,CLEARTTY_TEXT_DOWN,1u,&state),CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"abcdefghij\r\nnext");
    }
    it("copies rectangular columns with independent whole glyph expansion on each row") {
        check_equal(browse_test_feed(&io,"A\xe4\xb8\xad" "B\r\nabcd"),CLEARTTY_OK);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_ENTER,&state),CLEARTTY_OK);
        check_equal(browse_test_seek(&io,0u,1u,&state),CLEARTTY_OK);
        check_equal(browse_test_select(&io,CLEARTTY_SELECT_RECTANGLE,&state),CLEARTTY_OK);
        check_equal(browse_test_move(&io,CLEARTTY_TEXT_DOWN,1u,&state),CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"\xe4\xb8\xad\r\nb");
        check_true(io.selected.selection.rectangular); check_equal(state.unit,CLEARTTY_SELECT_RECTANGLE);
    }
    it("exports complete combining and ZWJ graphemes through the existing clipboard-copy path") {
        check_equal(browse_test_feed(&io,"e\xcc\x81 \xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb"),CLEARTTY_OK);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_ENTER,&state),CLEARTTY_OK);
        check_equal(browse_test_seek(&io,0u,0u,&state),CLEARTTY_OK);
        check_equal(browse_test_select(&io,CLEARTTY_SELECT_CHARACTER,&state),CLEARTTY_OK);
        check_equal(browse_test_move(&io,CLEARTTY_TEXT_RIGHT,2u,&state),CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),CLEARTTY_OK);
        check_equal(text,"e\xcc\x81 \xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb");
    }
    it("ends selection on clear while keeping mode and clears a prior pointer range on entry") {
        check_equal(browse_test_feed(&io,"abc"),CLEARTTY_OK);
        check_equal(cleartty_termio_selection_begin_unit(&io,0u,0u,CLEARTTY_SELECT_WORD),CLEARTTY_OK); check_true(io.selected.selection.active);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_ENTER,&state),CLEARTTY_OK); check_false(io.selected.selection.active);
        check_equal(browse_test_select(&io,CLEARTTY_SELECT_CHARACTER,&state),CLEARTTY_OK);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_CLEAR,&state),CLEARTTY_OK); check_true(state.cursor.active); check_false(state.selecting); check_false(io.selected.selection.active);
        check_equal(browse_test_move(&io,CLEARTTY_TEXT_LEFT,1u,&state),CLEARTTY_OK); check_false(io.selected.selection.active);
    }
    it("remaps the same visual anchor with surviving rows and cancels it on eviction") {
        check_equal(browse_test_feed(&io,"abc\r\ndef\r\nghi\r\njkl"),CLEARTTY_OK);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_ENTER,&state),CLEARTTY_OK);
        check_equal(browse_test_seek(&io,1u,1u,&state),CLEARTTY_OK);
        check_equal(browse_test_select(&io,CLEARTTY_SELECT_CHARACTER,&state),CLEARTTY_OK);
        check_equal(browse_test_feed(&io,"\r\nmno\r\npqr\r\nstu\r\nvwx"),CLEARTTY_OK);
        selection_owner_revalidate(&io.selected, &io.terminal.screen);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_GET,&state),CLEARTTY_OK); check_true(state.selecting);
        check_equal(io.selected.selection_anchor_row,0u); check_equal(state.cursor.point.row,0u);
        check_equal(browse_test_move(&io,CLEARTTY_TEXT_RIGHT,1u,&state),CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"ef");
        check_equal(browse_test_feed(&io,"\r\nyz"),CLEARTTY_OK); selection_owner_revalidate(&io.selected, &io.terminal.screen);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_GET,&state),CLEARTTY_OK); check_true(state.cursor.active); check_false(state.selecting);
    }
    it("cancels overwritten selection without leaving mode or extending an expired anchor") {
        check_equal(browse_test_feed(&io,"abc"),CLEARTTY_OK);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_ENTER,&state),CLEARTTY_OK);
        check_equal(browse_test_seek(&io,0u,1u,&state),CLEARTTY_OK);
        check_equal(browse_test_select(&io,CLEARTTY_SELECT_WORD,&state),CLEARTTY_OK);
        check_equal(browse_test_feed(&io,"\x1b[Hxxx"),CLEARTTY_OK); selection_owner_revalidate(&io.selected, &io.terminal.screen);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_GET,&state),CLEARTTY_OK); check_true(state.cursor.active); check_false(state.selecting);
        check_equal(browse_test_move(&io,CLEARTTY_TEXT_RIGHT,1u,&state),CLEARTTY_OK); check_false(io.selected.selection.active);
    }
    it("retains mode while reset and bank changes invalidate selected rows") {
        check_equal(browse_test_feed(&io,"abc"),CLEARTTY_OK);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_ENTER,&state),CLEARTTY_OK);
        check_equal(browse_test_select(&io,CLEARTTY_SELECT_LINE,&state),CLEARTTY_OK);
        check_equal(browse_test_feed(&io,"\x1b[?1049h"),CLEARTTY_OK); selection_owner_revalidate(&io.selected, &io.terminal.screen);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_GET,&state),CLEARTTY_OK); check_true(state.cursor.active); check_false(state.selecting);
        check_equal(browse_test_select(&io,CLEARTTY_SELECT_CHARACTER,&state),CLEARTTY_OK);
        check_equal(browse_test_feed(&io,"\x1b" "c"),CLEARTTY_OK); selection_owner_revalidate(&io.selected, &io.terminal.screen);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_GET,&state),CLEARTTY_OK); check_true(state.cursor.active); check_false(state.selecting);
    }
    it("searches from the browse point and moves it through exact and existing TRE results") {
        check_equal(browse_test_feed(&io,"one two one"),CLEARTTY_OK);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_ENTER,&state),CLEARTTY_OK);
        check_equal(browse_test_seek(&io,0u,4u,&state),CLEARTTY_OK);
        check_equal(browse_test_select(&io,CLEARTTY_SELECT_CHARACTER,&state),CLEARTTY_OK);
        cleartty_search_match match;
        check_equal(cleartty_termio_find(&io,vstr_from_cstr("one"),false,true,&match),CLEARTTY_OK); check_true(match.found); check_equal(match.row,1u);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_GET,&state),CLEARTTY_OK); check_false(state.selecting); check_equal(state.cursor.point.row,1u); check_equal(state.cursor.point.col,0u);
        check_equal(cleartty_termio_find(&io,vstr_from_cstr("one"),false,false,&match),CLEARTTY_OK); check_true(match.wrapped); check_equal(match.row,0u);
        check_equal(browse_test_move(&io,CLEARTTY_TEXT_WORD_NEXT,1u,&state),CLEARTTY_OK); check_false(io.selected.selection.active); check_equal(state.cursor.point.col,4u);
        check_equal(cleartty_termio_find_regex(&io,vstr_from_cstr("o.e"),true,true,&match),CLEARTTY_OK); check_true(match.found); check_equal(match.row,0u); check_equal(match.first_col,0u);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_GET,&state),CLEARTTY_OK); check_equal(state.cursor.point.col,0u);
        check_equal(cleartty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"one");
        check_equal(cleartty_termio_find(&io,vstr_from_cstr("absent"),false,false,&match),CLEARTTY_OK); check_false(match.found);
        check_equal(cleartty_termio_copy_for_clipboard(&io,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"one");
    }
    it("preflights every selected row version before committing a cursor or selection") {
        check_equal(browse_test_feed(&io,"abc\r\ndef"),CLEARTTY_OK);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_ENTER,&state),CLEARTTY_OK);
        check_equal(browse_test_seek(&io,0u,0u,&state),CLEARTTY_OK);
        io.terminal.screen.row_tokens[0] = 0u;
        uint64_t generation = io.terminal.screen.generation;
        check_equal(browse_test_select(&io,CLEARTTY_SELECT_LINE,&state),CLEARTTY_CAPACITY_EXCEEDED); check_false(io.selected.selection.active);
        check_equal(io.terminal.screen.generation,generation);
        io.terminal.screen.row_tokens[0] = 42u;
        check_equal(browse_test_select(&io,CLEARTTY_SELECT_CHARACTER,&state),CLEARTTY_OK);
        io.terminal.screen.row_tokens[1] = 0u; generation = io.terminal.screen.generation;
        check_equal(browse_test_move(&io,CLEARTTY_TEXT_DOWN,1u,&state),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(io.terminal.screen.generation,generation); check_equal(io.terminal.screen._browse.point.row,0u);
        check_true(io.selected.selection_browsing); check_equal(io.selected.selection.last_row,0u);
    }
    it("propagates malformed target data before cursor commit and preserves caller state") {
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_ENTER,&state),CLEARTTY_OK);
        io.terminal.screen.cells[1].width = 3u;
        state.cursor.point.row = 23u; uint64_t generation = io.terminal.screen.generation;
        check_equal(browse_test_move(&io,CLEARTTY_TEXT_RIGHT,1u,&state),CLEARTTY_INVALID_DATA);
        check_equal(state.cursor.point.row,23u); check_equal(io.terminal.screen._browse.point.col,0u);
        check_equal(io.terminal.screen.generation,generation);
    }
    it("propagates wake failure once after commit while preserving caller output") {
        check_true(CloseHandle(io.damage_event) != 0); io.damage_event = NULL;
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_ENTER,&state),CLEARTTY_DEPENDENCY_ERROR); check_equal(state.cursor.point.row,23u);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_GET,&state),CLEARTTY_OK); check_true(state.cursor.active);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_LEAVE,&state),CLEARTTY_DEPENDENCY_ERROR); check_true(state.cursor.active);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_GET,&state),CLEARTTY_OK); check_false(state.cursor.active);
    }
    it("rejects stopped, inactive and malformed requests before mutation or output publication") {
        cleartty_browse_request request = {.operation=CLEARTTY_BROWSE_MOVE,.motion=CLEARTTY_TEXT_LEFT,.count=0u};
        check_equal(cleartty_termio_browse(&io,&request,&state),CLEARTTY_INVALID_ARGUMENT); check_equal(state.cursor.point.row,23u);
        check_equal(browse_test_move(&io,CLEARTTY_TEXT_LEFT,1u,&state),CLEARTTY_INVALID_STATE);
        check_equal(browse_test_select(&io,CLEARTTY_SELECT_WORD,&state),CLEARTTY_INVALID_STATE);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_CLEAR,&state),CLEARTTY_INVALID_STATE);
        state_exchange(&io.lifecycle, TERMIO_STOPPED);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_GET,&state),CLEARTTY_INVALID_STATE);
        check_equal(state.cursor.point.row,23u); check_false(io.terminal.screen._browse.active);
        check_equal(WaitForSingleObject(io.damage_event,0u),(DWORD)WAIT_TIMEOUT);
    }
    it("keeps preedit ink and caret from replacing the independent browse snapshot cursor") {
        check_equal(cleartty_preedit_create(allocation_probe_allocator(&memory),&io.preedit),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(allocation_probe_allocator(&memory),&snapshot,4u,8u),CLEARTTY_OK);
        check_equal(browse_test_feed(&io,"abc"),CLEARTTY_OK);
        uint8_t attribute = 0u;
        check_equal(cleartty_termio_preedit(&io,vstr_from_cstr("X"),&attribute,1u,1u),CLEARTTY_OK);
        size_t copied;
        check_equal(cleartty_termio_sync_render_state(&io,&snapshot,&copied),CLEARTTY_OK);
        check_equal(cleartty_render_state_cell(&snapshot,0u,3u)->codepoint,(uint32_t)'X');
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_ENTER,&state),CLEARTTY_OK);
        check_equal(browse_test_seek(&io,0u,0u,&state),CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(&io,&snapshot,&copied),CLEARTTY_OK);
        check_equal(cleartty_render_state_cell(&snapshot,0u,3u)->codepoint,(uint32_t)' ');
        check_true(snapshot.cursor_visible); check_equal(snapshot.cursor_col,0u); check_equal(snapshot.cursor_style,CLEARTTY_CURSOR_STEADY_BLOCK);
        /* The native IME context owner explicitly cancels composition before a
         * user mode change; the browse query does not rewrite that owner. */
        vstr empty = {0}; check_equal(cleartty_termio_preedit(&io,empty,NULL,0u,0u),CLEARTTY_OK);
        check_equal(browse_test_op(&io,CLEARTTY_BROWSE_LEAVE,&state),CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(&io,&snapshot,&copied),CLEARTTY_OK);
        check_equal(snapshot.cursor_col,3u); check_equal(snapshot.cursor_style,CLEARTTY_CURSOR_DEFAULT_STYLE);
    }
}
#endif
