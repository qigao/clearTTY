#include <cleartty/text_navigation.h>
#include <cleartty/terminal.h>
#include "allocation_fixture.h"
#include <tinytest.h>
#include <string.h>

static cleartty_text_point point(uint32_t row, uint32_t col) { return (cleartty_text_point){row,col}; }
static cleartty_status feed(cleartty_terminal *terminal, const char *text) {
    return cleartty_terminal_feed(terminal,(const uint8_t *)text,strlen(text));
}
static cleartty_status locate(const cleartty_screen *screen, uint32_t scalar, cleartty_text_point *out) {
    uint32_t total = screen->rows+(screen->alternate_active ? 0u : screen->history_count);
    for (uint32_t row = 0u; row < total; ++row) for (uint32_t col = 0u; col < screen->cols; ++col) {
        const cleartty_cell *cell = cleartty_screen_logical_cell(screen,row,col);
        if (cleartty_cell_is_continuation(cell)) continue;
        cleartty_grapheme_view text;
        cleartty_status status = cleartty_grapheme_decode(screen->graphemes,&cell->codepoint,&text);
        if (status != CLEARTTY_OK) return status;
        if (text.length != 0u && text.scalars[0] == scalar) { *out = point(row,col); return CLEARTTY_OK; }
    }
    return CLEARTTY_INVALID_DATA;
}

suite("Screen-owned live browse cursor") {
    static allocation_probe memory;
    static cleartty_terminal terminal;
    static cleartty_screen resized;
    static cleartty_browse_cursor cursor;
    before_each() {
        memory = (allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        terminal = (cleartty_terminal){0}; resized = (cleartty_screen){0};
        cursor = (cleartty_browse_cursor){point(23u,42u),42u,true};
        check_equal(cleartty_terminal_init_with_history(allocation_probe_allocator(&memory),&terminal,4u,8u,3u),CLEARTTY_OK);
    }
    after_each() {
        cleartty_screen_destroy(&resized); cleartty_terminal_destroy(&terminal);
        check_equal(memory.live,(size_t)0u); check_equal(memory.used,(size_t)0u);
    }
    it("enters independently of the VT cursor and exits explicitly without allocation") {
        check_equal(feed(&terminal,"abc"),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_false(cursor.active);
        check_equal(cursor.point.row,0u); check_equal(cursor.point.col,0u); check_equal(cursor.preferred_col,0u);
        size_t calls = memory.calls; memory.fail_at = calls+1u;
        check_equal(cleartty_screen_set_synchronized_output(&terminal.screen,true),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK); check_false(cleartty_screen_synchronized_output(&terminal.screen));
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_true(cursor.active);
        check_equal(cursor.point.row,0u); check_equal(cursor.point.col,3u);
        uint64_t generation = terminal.screen.generation;
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK); check_equal(terminal.screen.generation,generation);
        check_equal(cleartty_screen_browse_move(&terminal.screen,CLEARTTY_TEXT_LEFT,2u),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_equal(cursor.point.col,1u);
        check_equal(terminal.screen.cursor_row,0u); check_equal(terminal.screen.cursor_col,3u);
        check_equal(cleartty_screen_browse_set(&terminal.screen,false),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_false(cursor.active);
        generation = terminal.screen.generation;
        check_equal(cleartty_screen_browse_set(&terminal.screen,false),CLEARTTY_OK); check_equal(terminal.screen.generation,generation);
        check_equal(memory.calls,calls);
    }
    it("enters the last complete cell for a deferred wrap") {
        check_equal(feed(&terminal,"abcdefgX"),CLEARTTY_OK); check_equal(terminal.screen.cursor_col,8u);
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_equal(cursor.point.col,7u);
        check_equal(terminal.screen.cursor_col,8u);
    }
    it("uses the visible bottom when the application cursor is outside a history viewport") {
        check_equal(feed(&terminal,"a\r\nb\r\nc\r\nd\r\ne\r\nf"),CLEARTTY_OK);
        check_true(cleartty_screen_scroll_view(&terminal.screen,2));
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK);
        check_equal(cursor.point.row,3u); check_equal(cursor.point.col,0u); check_equal(terminal.screen.view_offset,2u);
        check_equal(cleartty_screen_browse_move(&terminal.screen,CLEARTTY_TEXT_HISTORY_FIRST,1u),CLEARTTY_OK); check_equal(terminal.screen.view_offset,2u);
        check_equal(cleartty_screen_browse_move(&terminal.screen,CLEARTTY_TEXT_HISTORY_LAST,1u),CLEARTTY_OK); check_equal(terminal.screen.view_offset,0u);
        check_equal(cleartty_screen_browse_move(&terminal.screen,CLEARTTY_TEXT_HISTORY_FIRST,1u),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_set(&terminal.screen,false),CLEARTTY_OK); check_equal(terminal.screen.view_offset,2u);
    }
    it("retains desired columns across wide owners and resets them on horizontal motion") {
        check_equal(feed(&terminal,"abcd\r\nA\xe4\xb8\xad" "B\r\nwxyz"),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_seek(&terminal.screen,point(0,2)),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_move(&terminal.screen,CLEARTTY_TEXT_DOWN,1u),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_equal(cursor.point.col,1u); check_equal(cursor.preferred_col,2u);
        check_equal(cleartty_screen_browse_move(&terminal.screen,CLEARTTY_TEXT_DOWN,1u),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_equal(cursor.point.col,2u);
        check_equal(cleartty_screen_browse_move(&terminal.screen,CLEARTTY_TEXT_UP,1u),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_move(&terminal.screen,CLEARTTY_TEXT_RIGHT,1u),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_equal(cursor.point.col,3u); check_equal(cursor.preferred_col,3u);
        check_equal(cleartty_screen_browse_seek(&terminal.screen,point(1,2)),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_equal(cursor.point.col,1u); check_equal(cursor.preferred_col,1u);
    }
    it("pins newly retained rows from offset zero and clamps only normal history eviction") {
        check_equal(feed(&terminal,"a\r\nb\r\nc\r\nd"),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_seek(&terminal.screen,point(1,0)),CLEARTTY_OK);
        check_equal(feed(&terminal,"\r\ne\r\nf\r\ng"),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK);
        check_equal(cursor.point.row,1u); check_equal(terminal.screen.history_count,3u); check_equal(terminal.screen.view_offset,3u);
        check_equal(feed(&terminal,"\r\nh"),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_equal(cursor.point.row,0u);
        check_equal(cleartty_screen_logical_cell(&terminal.screen,0u,0u)->codepoint,(uint32_t)'b');
        check_equal(feed(&terminal,"\r\ni"),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_true(cursor.active); check_equal(cursor.point.row,0u);
        check_equal(cleartty_screen_logical_cell(&terminal.screen,0u,0u)->codepoint,(uint32_t)'c');
    }
    it("follows full scroll with no retained history without leaving browse mode") {
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_terminal_init_with_history(allocation_probe_allocator(&memory),&terminal,4u,8u,0u),CLEARTTY_OK);
        check_equal(feed(&terminal,"a\r\nb\r\nc\r\nd"),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_seek(&terminal.screen,point(1,0)),CLEARTTY_OK);
        check_equal(feed(&terminal,"\r\ne\r\nf"),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_true(cursor.active); check_equal(cursor.point.row,0u);
        check_equal(terminal.screen.history_count,0u); check_equal(terminal.screen.view_offset,0u);
    }
    it("maps regional scroll survivors and clamps erased rows at the region edge") {
        check_equal(feed(&terminal,"a\r\nb\r\nc\r\nd"),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK);
        cleartty_screen_set_margins(&terminal.screen,1u,3u);
        check_equal(cleartty_screen_browse_seek(&terminal.screen,point(2,3)),CLEARTTY_OK);
        cleartty_screen_scroll_up(&terminal.screen,1u);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_equal(cursor.point.row,1u); check_equal(cursor.point.col,3u);
        cleartty_screen_scroll_up(&terminal.screen,65535u);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_equal(cursor.point.row,1u);
        cleartty_screen_scroll_down(&terminal.screen,65535u);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_equal(cursor.point.row,3u);
        check_equal(cleartty_screen_browse_seek(&terminal.screen,point(0,0)),CLEARTTY_OK);
        cleartty_screen_scroll_up(&terminal.screen,1u);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_equal(cursor.point.row,0u);
        check_equal(terminal.screen.history_count,0u);
    }
    it("maps insert and delete lines through their actual regional scroll") {
        check_equal(feed(&terminal,"a\r\nb\r\nc\r\nd\x1b[2;1H"),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_seek(&terminal.screen,point(2,0)),CLEARTTY_OK);
        cleartty_screen_insert_lines(&terminal.screen,1u);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_equal(cursor.point.row,3u);
        cleartty_screen_delete_lines(&terminal.screen,1u);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_equal(cursor.point.row,2u);
        check_equal(cleartty_screen_logical_cell(&terminal.screen,2u,0u)->codepoint,(uint32_t)'c');
    }
    it("clears history while mapping live points or clamping evicted points") {
        check_equal(feed(&terminal,"a\r\nb\r\nc\r\nd\r\ne\r\nf"),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_seek(&terminal.screen,point(4,2)),CLEARTTY_OK);
        cleartty_screen_clear_history(&terminal.screen);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_equal(cursor.point.row,2u); check_equal(cursor.point.col,2u);
        check_equal(feed(&terminal,"\r\ng\r\nh"),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_seek(&terminal.screen,point(0,1)),CLEARTTY_OK);
        cleartty_screen_clear_history(&terminal.screen);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_true(cursor.active); check_equal(cursor.point.row,0u);
    }
    it("retains active mode across RIS and every supported bank switch") {
        check_equal(feed(&terminal,"abcdefgX"),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK);
        const unsigned modes[] = {47u,1047u,1049u};
        for (size_t i = 0u; i < sizeof(modes)/sizeof(*modes); ++i) {
            cleartty_screen_buffer_mode(&terminal.screen,modes[i],true);
            check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_true(cursor.active); check_less(cursor.point.row,4u); check_less(cursor.point.col,8u);
            cleartty_screen_buffer_mode(&terminal.screen,modes[i],false);
            check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_true(cursor.active);
        }
        check_equal(feed(&terminal,"\x1b" "c"),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_true(cursor.active); check_equal(cursor.point.row,0u); check_equal(cursor.point.col,0u);
        check_equal(cleartty_screen_browse_set(&terminal.screen,false),CLEARTTY_OK);
        check_equal(feed(&terminal,"\x1b" "c"),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_false(cursor.active);
    }
    it("normalizes changed wide text without mutating geometry or the VT cursor") {
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_seek(&terminal.screen,point(0,2)),CLEARTTY_OK);
        check_equal(feed(&terminal,"A\xe4\xb8\xad" "B"),CLEARTTY_OK);
        uint64_t generation = terminal.screen.generation;
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_OK); check_equal(cursor.point.col,1u); check_equal(cursor.preferred_col,2u);
        check_equal(terminal.screen.generation,generation); check_equal(terminal.screen.cursor_col,4u);
    }
    for (uint32_t width = 2u; width <= 12u; ++width) {
    it("reuses reflow geometry for grapheme text at destination width%u",width) {
        check_equal(feed(&terminal,"abe\xcc\x81" "d\xe4\xb8\xad" "fg\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb" "j kl"),CLEARTTY_OK);
        cleartty_text_point target;
        check_equal(locate(&terminal.screen,(uint32_t)'j',&target),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_seek(&terminal.screen,target),CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,2u,width,3u),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen,&resized),CLEARTTY_OK);
        check_equal(locate(&resized,(uint32_t)'j',&target),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&resized,&cursor),CLEARTTY_OK); check_true(cursor.active);
        check_equal(cursor.point.row,target.row); check_equal(cursor.point.col,target.col);
        uint32_t top = resized.history_count-resized.view_offset;
        check_greater_equal(cursor.point.row,top); check_less(cursor.point.row,top+resized.rows);
    }
    }
    it("maps blank cell positions inside the grid rather than to a deferred boundary") {
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_seek(&terminal.screen,point(3,7)),CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,4u,4u,3u),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen,&resized),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&resized,&cursor),CLEARTTY_OK); check_true(cursor.active); check_equal(cursor.point.col,3u);
        check_equal(cursor.point.row,resized.history_count+resized.rows-1u);
    }
    it("retains a resized independent grapheme owner after source destruction") {
        check_equal(feed(&terminal,"a\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb" "b"),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_seek(&terminal.screen,point(0,2)),CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,4u,4u,3u),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen,&resized),CLEARTTY_OK);
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_screen_browse_get(&resized,&cursor),CLEARTTY_OK);
        const cleartty_cell *cell = cleartty_screen_logical_cell(&resized,cursor.point.row,cursor.point.col);
        cleartty_grapheme_view text;
        check_equal(cleartty_grapheme_decode(resized.graphemes,&cell->codepoint,&text),CLEARTTY_OK);
        check_equal(text.length,3u); check_equal(text.scalars[0],UINT32_C(0x1f469)); check_equal(text.scalars[1],UINT32_C(0x200d)); check_equal(text.scalars[2],UINT32_C(0x1f4bb));
    }
    it("maps height-only resize, clipping and alternate-grid copies independently") {
        check_equal(feed(&terminal,"a\r\nb\r\nc\r\nd\r\ne\r\nf"),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_seek(&terminal.screen,point(4,7)),CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,2u,8u,3u),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen,&resized),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&resized,&cursor),CLEARTTY_OK); check_equal(cursor.point.row,3u); check_equal(cursor.point.col,7u);
        cleartty_screen_destroy(&resized);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,2u,2u,0u),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen,&resized),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&resized,&cursor),CLEARTTY_OK); check_equal(cursor.point.row,1u); check_equal(cursor.point.col,1u); check_equal(cursor.preferred_col,1u);
        check_equal(feed(&terminal,"\x1b[?1049h"),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_seek(&terminal.screen,point(3,7)),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen,&resized),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&resized,&cursor),CLEARTTY_OK); check_true(cursor.active); check_equal(cursor.point.row,1u); check_equal(cursor.point.col,1u);
    }
    it("rejects bad arguments and inactive movement without mutation") {
        uint64_t generation = terminal.screen.generation;
        check_equal(cleartty_screen_browse_get(NULL,&cursor),CLEARTTY_INVALID_ARGUMENT); check_equal(cursor.point.row,23u);
        check_equal(cleartty_screen_browse_move(&terminal.screen,CLEARTTY_TEXT_LEFT,1u),CLEARTTY_INVALID_STATE);
        check_equal(cleartty_screen_browse_seek(&terminal.screen,point(0,0)),CLEARTTY_INVALID_STATE);
        check_equal(terminal.screen.generation,generation);
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK); generation = terminal.screen.generation;
        check_equal(cleartty_screen_browse_move(&terminal.screen,CLEARTTY_TEXT_LEFT,0u),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_screen_browse_move(&terminal.screen,(cleartty_text_motion)-1,1u),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_screen_browse_seek(&terminal.screen,point(4,0)),CLEARTTY_INVALID_ARGUMENT);
        check_equal(terminal.screen.generation,generation);
    }
    it("rejects corrupt browse state before changing a copy destination") {
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,2u,4u,1u),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK);
        terminal.screen._browse.point.row = 4u;
        uint64_t generation = resized.generation;
        size_t calls = memory.calls;
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_INVALID_STATE); check_equal(cursor.point.row,23u);
        check_equal(cleartty_screen_browse_set(&terminal.screen,false),CLEARTTY_INVALID_STATE);
        check_equal(cleartty_screen_copy_resized(&terminal.screen,&resized),CLEARTTY_INVALID_STATE);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen,&resized),CLEARTTY_INVALID_STATE);
        check_equal(resized.generation,generation); check_equal(memory.calls,calls); check_false(resized._browse.active);
        terminal.screen._browse.point.row = 0u; terminal.screen.cells[0].codepoint = UINT32_MAX;
        check_equal(cleartty_screen_browse_get(&terminal.screen,&cursor),CLEARTTY_INVALID_DATA); check_equal(cursor.point.row,23u);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen,&resized),CLEARTTY_INVALID_DATA);
        check_equal(resized.generation,generation); check_equal(memory.calls,calls);
    }
}
