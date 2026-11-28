#include <cleartty/text_navigation.h>
#include <cleartty/terminal.h>
#include "allocation_fixture.h"
#include <tinytest.h>
#include <string.h>

static gty_text_point point(uint32_t row, uint32_t col) { return (gty_text_point){row,col}; }
static gty_status feed(gty_terminal *terminal, const char *text) {
    return gty_terminal_feed(terminal,(const uint8_t *)text,strlen(text));
}
typedef struct motion_case {
    gty_text_motion motion;
    uint32_t row, col, count, preferred, expected_row, expected_col;
} motion_case;

suite("logical terminal text navigation") {
    static allocation_probe memory;
    static gty_terminal terminal;
    static gty_screen resized;
    static gty_text_point result;
    static gty_selection selection;
    static char text[256];
    static size_t length;
    before_each() {
        memory = (allocation_probe){.limit = SIZE_MAX,.failure = STL_OUT_OF_MEMORY};
        terminal = (gty_terminal){0}; resized = (gty_screen){0};
        result = point(23u,42u); selection = (gty_selection){23u,42u,24u,43u,true,true};
        check_equal(gty_terminal_init_with_history(allocation_probe_allocator(&memory),&terminal,4u,8u,8u),GTY_OK);
    }
    after_each() {
        gty_screen_destroy(&resized); gty_terminal_destroy(&terminal);
        check_equal(memory.live,(size_t)0u); check_equal(memory.used,(size_t)0u);
    }
    static const motion_case cases[] = {
        {GTY_TEXT_LEFT,1,2,1,2,1,1}, {GTY_TEXT_RIGHT,1,3,2,3,1,5},
        {GTY_TEXT_UP,3,3,2,6,1,6}, {GTY_TEXT_DOWN,0,1,65535,4,3,4},
        {GTY_TEXT_PAGE_UP,3,7,1,2,0,2}, {GTY_TEXT_PAGE_DOWN,0,0,1,5,3,5},
        {GTY_TEXT_HALF_PAGE_UP,3,7,1,4,1,4}, {GTY_TEXT_HALF_PAGE_DOWN,0,0,1,2,2,2},
        {GTY_TEXT_WORD_NEXT,0,0,1,0,0,3}, {GTY_TEXT_WORD_NEXT,1,3,1,3,1,4},
        {GTY_TEXT_WORD_NEXT,1,4,1,4,1,5}, {GTY_TEXT_WORD_NEXT,0,3,1,3,1,2},
        {GTY_TEXT_WORD_PREVIOUS,1,6,1,6,1,5}, {GTY_TEXT_WORD_PREVIOUS,1,2,1,2,0,3},
        {GTY_TEXT_WORD_END,1,2,1,2,1,3}, {GTY_TEXT_WORD_END,0,4,1,4,1,3},
        {GTY_TEXT_BIG_WORD_NEXT,1,2,1,2,2,0}, {GTY_TEXT_BIG_WORD_PREVIOUS,1,6,1,6,1,2},
        {GTY_TEXT_BIG_WORD_END,1,2,1,2,1,6}, {GTY_TEXT_LINE_FIRST,1,6,1,6,1,0},
        {GTY_TEXT_LINE_LAST,1,2,1,2,1,6}, {GTY_TEXT_FIRST_NONBLANK,1,0,1,0,1,2}
    };
    for (size_t i = 0u; i < sizeof(cases)/sizeof(*cases); ++i) {
    it("moves through authored text with motion%u case%zu",(unsigned)cases[i].motion,i) {
        check_equal(feed(&terminal,"ab cd\r\n  ef,gh\r\nij  k\r\n   z"),GTY_OK);
        const motion_case *c = &cases[i];
        check_equal(gty_screen_text_move(&terminal.screen,point(c->row,c->col),c->motion,c->count,c->preferred,&result),GTY_OK);
        check_equal(result.row,c->expected_row); check_equal(result.col,c->expected_col);
    }
    }
    it("crosses soft wraps for glyphs and words but preserves hard boundaries") {
        check_equal(feed(&terminal,"abcdefghij kl"),GTY_OK);
        check_equal(gty_screen_text_move(&terminal.screen,point(0,7),GTY_TEXT_RIGHT,1u,7u,&result),GTY_OK);
        check_equal(result.row,1u); check_equal(result.col,0u);
        check_equal(gty_screen_text_move(&terminal.screen,result,GTY_TEXT_LEFT,1u,0u,&result),GTY_OK);
        check_equal(result.row,0u); check_equal(result.col,7u);
        check_equal(gty_screen_text_move(&terminal.screen,point(0,2),GTY_TEXT_WORD_NEXT,1u,2u,&result),GTY_OK);
        check_equal(result.row,1u); check_equal(result.col,3u);
        check_equal(gty_screen_text_move(&terminal.screen,point(1,1),GTY_TEXT_WORD_PREVIOUS,1u,1u,&result),GTY_OK);
        check_equal(result.row,0u); check_equal(result.col,0u);
        check_equal(gty_screen_text_move(&terminal.screen,point(0,0),GTY_TEXT_WORD_END,1u,0u,&result),GTY_OK);
        check_equal(result.row,1u); check_equal(result.col,1u);
        check_equal(feed(&terminal,"\r\nend"),GTY_OK);
        check_equal(gty_screen_text_move(&terminal.screen,point(2,0),GTY_TEXT_LEFT,1u,0u,&result),GTY_OK);
        check_equal(result.row,2u); check_equal(result.col,0u);
    }
    it("finds complete logical-line boundaries and the first nonblank across wrapped rows") {
        check_equal(feed(&terminal,"  abcdefgh ij"),GTY_OK);
        check_equal(gty_screen_text_move(&terminal.screen,point(1,3),GTY_TEXT_LINE_FIRST,1u,3u,&result),GTY_OK);
        check_equal(result.row,0u); check_equal(result.col,0u);
        check_equal(gty_screen_text_move(&terminal.screen,point(0,3),GTY_TEXT_LINE_LAST,1u,3u,&result),GTY_OK);
        check_equal(result.row,1u); check_equal(result.col,4u);
        check_equal(gty_screen_text_move(&terminal.screen,point(1,4),GTY_TEXT_FIRST_NONBLANK,1u,4u,&result),GTY_OK);
        check_equal(result.row,0u); check_equal(result.col,2u);
    }
    it("keeps CJK and emoji owners complete with semantic punctuation and wide wrap padding") {
        check_equal(feed(&terminal,"abcdefg\xe4\xb8\xadX"),GTY_OK);
        check_equal(gty_screen_text_move(&terminal.screen,point(0,6),GTY_TEXT_RIGHT,1u,6u,&result),GTY_OK);
        check_equal(result.row,1u); check_equal(result.col,0u);
        check_equal(gty_screen_text_move(&terminal.screen,result,GTY_TEXT_LEFT,1u,0u,&result),GTY_OK);
        check_equal(result.row,0u); check_equal(result.col,6u);
        check_equal(gty_screen_text_move(&terminal.screen,point(0,7),GTY_TEXT_UP,1u,7u,&result),GTY_OK);
        check_equal(result.row,0u); check_equal(result.col,6u);
        gty_screen_reset(&terminal.screen);
        check_equal(feed(&terminal,"\xe4\xb8\xad\xef\xbc\x8c\xe6\x96\x87\xf0\x9f\x98\x80x"),GTY_OK);
        check_equal(gty_screen_text_move(&terminal.screen,point(0,0),GTY_TEXT_WORD_NEXT,1u,0u,&result),GTY_OK);
        check_equal(result.col,2u);
        check_equal(gty_screen_text_move(&terminal.screen,result,GTY_TEXT_WORD_NEXT,1u,2u,&result),GTY_OK);
        check_equal(result.col,4u);
        check_equal(gty_screen_text_move(&terminal.screen,result,GTY_TEXT_WORD_END,1u,4u,&result),GTY_OK);
        check_equal(result.row,1u); check_equal(result.col,0u);
    }
    it("moves and selects complete combining and ZWJ graphemes while preserving a preferred visual column") {
        check_equal(feed(&terminal,"e\xcc\x81\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbbZ"),GTY_OK);
        check_equal(gty_screen_text_move(&terminal.screen,point(0,0),GTY_TEXT_RIGHT,1u,0u,&result),GTY_OK); check_equal(result.col,1u);
        check_equal(gty_screen_text_move(&terminal.screen,result,GTY_TEXT_RIGHT,1u,1u,&result),GTY_OK); check_equal(result.col,3u);
        check_equal(gty_screen_text_move(&terminal.screen,point(1,2),GTY_TEXT_UP,1u,2u,&result),GTY_OK); check_equal(result.col,1u);
        check_equal(gty_screen_text_move(&terminal.screen,result,GTY_TEXT_DOWN,1u,2u,&result),GTY_OK); check_equal(result.col,2u);
        check_equal(gty_screen_text_select(&terminal.screen,point(0,2),point(0,2),GTY_SELECT_CHARACTER,&selection),GTY_OK);
        check_equal(selection.first_col,1u); check_equal(selection.last_col,2u);
        check_equal(gty_screen_copy_logical_lines(&terminal.screen,&selection,text,sizeof(text),&length),GTY_OK);
        check_equal(text,"\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb");
    }
    it("shares Unicode whitespace classes with terminal word selection") {
        check_equal(feed(&terminal,"a\xc2\xa0" "b\xe3\x80\x80" "c"),GTY_OK);
        check_equal(gty_screen_text_move(&terminal.screen,point(0,0),GTY_TEXT_WORD_NEXT,1u,0u,&result),GTY_OK); check_equal(result.col,2u);
        check_equal(gty_screen_text_move(&terminal.screen,result,GTY_TEXT_WORD_NEXT,1u,2u,&result),GTY_OK); check_equal(result.col,5u);
    }
    it("keeps committed text navigable after rejecting UTF-8 C1 terminal output") {
        check_equal(feed(&terminal,"one two\xc2\x85" "tail"),GTY_INVALID_DATA);
        check_equal(gty_screen_text_move(&terminal.screen,point(0,0),GTY_TEXT_WORD_NEXT,1u,0u,&result),GTY_OK);
        check_equal(result.row,0u); check_equal(result.col,4u);
        check_equal(gty_screen_text_select(&terminal.screen,result,result,GTY_SELECT_WORD,&selection),GTY_OK);
        check_equal(gty_screen_copy_logical_lines(&terminal.screen,&selection,text,sizeof(text),&length),GTY_OK);
        check_equal(text,"two");
    }
    it("selects a complete wrapped word and logical line in either direction") {
        check_equal(feed(&terminal,"abcdefghij kl"),GTY_OK);
        check_equal(gty_screen_text_select(&terminal.screen,point(1,0),point(0,2),GTY_SELECT_WORD,&selection),GTY_OK);
        check_equal(selection.first_row,0u); check_equal(selection.first_col,0u); check_equal(selection.last_row,1u); check_equal(selection.last_col,1u);
        check_equal(gty_screen_copy_logical_lines(&terminal.screen,&selection,text,sizeof(text),&length),GTY_OK); check_equal(text,"abcdefghij");
        check_equal(gty_screen_text_select(&terminal.screen,point(1,0),point(1,1),GTY_SELECT_LINE,&selection),GTY_OK);
        check_equal(selection.first_row,0u); check_equal(selection.last_row,1u); check_equal(selection.last_col,7u);
        check_equal(gty_screen_copy_logical_lines(&terminal.screen,&selection,text,sizeof(text),&length),GTY_OK); check_equal(text,"abcdefghij kl");
    }
    it("keeps rectangle columns geometric while exporting each row's complete glyph owners") {
        check_equal(feed(&terminal,"A\xe4\xb8\xad" "B\r\nabcd"),GTY_OK);
        check_equal(gty_screen_text_select(&terminal.screen,point(0,2),point(1,2),GTY_SELECT_RECTANGLE,&selection),GTY_OK);
        check_true(selection.rectangular); check_equal(selection.first_col,2u); check_equal(selection.last_col,2u);
        check_equal(gty_screen_copy_logical_lines(&terminal.screen,&selection,text,sizeof(text),&length),GTY_OK); check_equal(text,"\xe4\xb8\xad\r\nc");
        check_equal(gty_screen_text_select(&terminal.screen,point(1,2),point(0,2),GTY_SELECT_CHARACTER,&selection),GTY_OK);
        check_equal(selection.first_col,1u);
        check_equal(gty_screen_copy_logical_lines(&terminal.screen,&selection,text,sizeof(text),&length),GTY_OK); check_equal(text,"\xe4\xb8\xad" "B\r\nabc");
    }
    it("treats punctuation as single semantic owners and BIG_WORD as nonspace groups") {
        check_equal(feed(&terminal,"a::b c"),GTY_OK);
        check_equal(gty_screen_text_move(&terminal.screen,point(0,0),GTY_TEXT_WORD_NEXT,2u,0u,&result),GTY_OK); check_equal(result.col,2u);
        check_equal(gty_screen_text_select(&terminal.screen,result,result,GTY_SELECT_WORD,&selection),GTY_OK);
        check_equal(gty_screen_copy_logical_lines(&terminal.screen,&selection,text,sizeof(text),&length),GTY_OK); check_equal(text,":");
        check_equal(gty_screen_text_move(&terminal.screen,point(0,0),GTY_TEXT_BIG_WORD_END,1u,0u,&result),GTY_OK); check_equal(result.col,3u);
    }
    it("uses retained chronological history and the actual viewport while excluding the inactive bank") {
        check_equal(feed(&terminal,"A0\r\nB1\r\nC2\r\nD3\r\nE4\r\nF5"),GTY_OK); check_equal(terminal.screen.history_count,2u);
        check_true(gty_screen_scroll_view(&terminal.screen,2));
        const gty_text_motion motions[] = {GTY_TEXT_VIEW_HIGH,GTY_TEXT_VIEW_MIDDLE,GTY_TEXT_VIEW_LOW,GTY_TEXT_HISTORY_FIRST,GTY_TEXT_HISTORY_LAST};
        const uint32_t rows[] = {0u,1u,3u,0u,5u};
        for (size_t i = 0u; i < sizeof(motions)/sizeof(*motions); ++i) {
            check_equal(gty_screen_text_move(&terminal.screen,point(3,1),motions[i],65535u,1u,&result),GTY_OK);
            check_equal(result.row,rows[i]); check_equal(result.col,0u);
        }
        check_equal(feed(&terminal,"\x1b[?47h\x1b[Halt"),GTY_OK);
        check_equal(gty_screen_text_move(&terminal.screen,point(0,0),GTY_TEXT_HISTORY_LAST,1u,0u,&result),GTY_OK); check_equal(result.row,3u);
        result = point(23u,42u);
        check_equal(gty_screen_text_move(&terminal.screen,point(5,0),GTY_TEXT_UP,1u,0u,&result),GTY_INVALID_ARGUMENT); check_equal(result.row,23u);
    }
    it("navigates a resized independent grapheme namespace after the source is destroyed") {
        check_equal(feed(&terminal,"abe\xcc\x81" "defghij kl"),GTY_OK);
        check_equal(gty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,4u,5u,8u),GTY_OK);
        check_equal(gty_screen_copy_reflowed(&terminal.screen,&resized),GTY_OK);
        gty_terminal_destroy(&terminal);
        check_equal(gty_screen_text_move(&resized,point(0,1),GTY_TEXT_WORD_NEXT,1u,1u,&result),GTY_OK);
        check_equal(result.row,2u); check_equal(result.col,1u);
        check_equal(gty_screen_text_select(&resized,point(1,4),point(1,4),GTY_SELECT_WORD,&selection),GTY_OK);
        check_equal(gty_screen_copy_logical_lines(&resized,&selection,text,sizeof(text),&length),GTY_OK); check_equal(text,"abe\xcc\x81" "defghij");
    }
    for (unsigned motion = 0u; motion < GTY_TEXT_MOTION_COUNT; ++motion) {
    it("bounds count and preserves outputs for every motion%u",motion) {
        check_equal(gty_screen_text_move(&terminal.screen,point(0,0),(gty_text_motion)motion,0u,0u,&result),GTY_INVALID_ARGUMENT);
        check_equal(result.row,23u); check_equal(result.col,42u);
        check_equal(gty_screen_text_move(&terminal.screen,point(0,0),(gty_text_motion)motion,65536u,0u,&result),GTY_INVALID_ARGUMENT);
        check_equal(result.row,23u); check_equal(result.col,42u);
    }
    }
    it("performs all maximum-count queries without allocation mutation or text loss") {
        check_equal(feed(&terminal,"\xe4\xb8\xad" "e\xcc\x81:: word\r\nlast"),GTY_OK);
        size_t calls = memory.calls, bytes = memory.used; uint64_t generation = terminal.screen.generation;
        char original[256]; size_t original_length;
        check_equal(gty_screen_copy_transcript(&terminal.screen,original,sizeof(original),&original_length),GTY_OK);
        uint32_t cursor_row = terminal.screen.cursor_row, cursor_col = terminal.screen.cursor_col;
        memory.fail_at = calls+1u;
        for (unsigned motion = 0u; motion < GTY_TEXT_MOTION_COUNT; ++motion) {
            check_equal(gty_screen_text_move(&terminal.screen,point(0,0),(gty_text_motion)motion,65535u,4u,&result),GTY_OK);
            check_less(result.row,4u); check_less(result.col,8u);
            const gty_cell *cell = gty_screen_logical_cell(&terminal.screen,result.row,result.col); check_not_null(cell); check_false(gty_cell_is_continuation(cell));
        }
        check_equal(memory.calls,calls); check_equal(memory.used,bytes); check_equal(terminal.screen.generation,generation);
        check_equal(terminal.screen.cursor_row,cursor_row); check_equal(terminal.screen.cursor_col,cursor_col);
        check_equal(gty_screen_copy_transcript(&terminal.screen,text,sizeof(text),&length),GTY_OK);
        check_equal(length,original_length); check_equal(text,original);
    }
    it("rejects broken geometry row metadata glyphs and argument domains before publishing outputs") {
        check_equal(gty_screen_text_move(NULL,point(0,0),GTY_TEXT_LEFT,1u,0u,&result),GTY_INVALID_ARGUMENT);
        check_equal(gty_screen_text_move(&terminal.screen,point(4,0),GTY_TEXT_LEFT,1u,0u,&result),GTY_INVALID_ARGUMENT);
        check_equal(gty_screen_text_move(&terminal.screen,point(0,0),(gty_text_motion)-1,1u,0u,&result),GTY_INVALID_ARGUMENT);
        check_equal(gty_screen_text_move(&terminal.screen,point(0,0),GTY_TEXT_LEFT,1u,8u,&result),GTY_INVALID_ARGUMENT);
        check_equal(gty_screen_text_select(&terminal.screen,point(0,0),point(0,0),(gty_selection_unit)99,&selection),GTY_INVALID_ARGUMENT);
        check_equal(selection.first_row,23u); check_equal(selection.first_col,42u);
        terminal.screen.history_count = 9u;
        check_equal(gty_screen_text_move(&terminal.screen,point(0,0),GTY_TEXT_LEFT,1u,0u,&result),GTY_INVALID_STATE);
        terminal.screen.history_count = 0u; terminal.screen.row_states[0].used = 9u;
        check_equal(gty_screen_text_move(&terminal.screen,point(0,0),GTY_TEXT_LEFT,1u,0u,&result),GTY_INVALID_DATA);
        terminal.screen.row_states[0].used = 0u; terminal.screen.cells[0].flags |= GTY_CELL_CONTINUATION;
        check_equal(gty_screen_text_move(&terminal.screen,point(0,0),GTY_TEXT_LEFT,1u,0u,&result),GTY_INVALID_DATA);
        terminal.screen.cells[0].flags &= (uint8_t)~GTY_CELL_CONTINUATION; terminal.screen.cells[0].width = 3u;
        check_equal(gty_screen_text_select(&terminal.screen,point(0,0),point(0,0),GTY_SELECT_CHARACTER,&selection),GTY_INVALID_DATA);
        check_equal(result.row,23u); check_equal(result.col,42u); check_equal(selection.first_row,23u);
    }
    it("rejects an invalid grapheme handle instead of treating it as a scalar or blank") {
        terminal.screen.cells[0].codepoint = UINT32_MAX;
        check_equal(gty_screen_text_move(&terminal.screen,point(0,0),GTY_TEXT_WORD_NEXT,1u,0u,&result),GTY_INVALID_DATA);
        check_equal(result.row,23u); check_equal(result.col,42u);
        check_equal(gty_screen_text_select(&terminal.screen,point(0,0),point(0,0),GTY_SELECT_WORD,&selection),GTY_INVALID_DATA);
        check_equal(selection.first_row,23u); check_equal(selection.first_col,42u);
    }
}
