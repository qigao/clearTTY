#include <cleartty/terminal.h>
#include <cleartty/render_state.h>
#include <tinytest.h>
#include "allocation_fixture.h"
#include <string.h>

static gty_status sync_feed(gty_terminal *terminal, const char *text) {
    return gty_terminal_feed(terminal,(const uint8_t *)text,strlen(text));
}

suite("bounded synchronized output publication") {
    static allocation_probe memory;
    static gty_terminal terminal;
    static gty_render_state state;
    static gty_screen resized;
    before_each() {
        memory = (allocation_probe){.limit = SIZE_MAX,.failure = STL_OUT_OF_MEMORY};
        stl_allocator allocator = allocation_probe_allocator(&memory);
        check_equal(gty_terminal_init_with_history(allocator,&terminal,3u,8u,4u),GTY_OK);
        check_equal(gty_render_state_init(allocator,&state,3u,8u),GTY_OK);
    }
    after_each() {
        gty_screen_destroy(&resized); gty_render_state_destroy(&state); gty_terminal_destroy(&terminal);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    it("retains text graphemes cursor colors and immutable image references until end") {
        terminal.screen.cell_width = 8u; terminal.screen.cell_height = 16u;
        check_equal(sync_feed(&terminal,"A\xcc\x81\x1b_Ga=T,i=1,C=1,q=2,c=1,r=1,f=32,s=1,v=1;/wAA/w==\x1b\\"),GTY_OK);
        size_t copied; uint32_t width,height;
        check_equal(gty_render_state_sync(&state,&terminal.screen,&copied),GTY_OK);
        check_equal(state.images.count,(size_t)1u);
        gty_cell before[24]; memcpy(before,state.cells,sizeof(before));
        uint64_t generation = state.source_generation;
        uint32_t cursor = state.cursor_col;
        gty_image_pixels *pixels = state.images.draws[0].pixels;
        gty_render_state_mark_clean(&state);
        check_equal(sync_feed(&terminal,"\x1b[?2026h\x1b[H\x1b[2JZ\x1b[5 q\x1b]10;red;blue;green\x07"
            "\x1b_Ga=T,i=1,C=1,q=2,c=1,r=1,f=32,s=1,v=1;AP8A/w==\x1b\\"),GTY_OK);
        check_equal(gty_render_state_sync(&state,&terminal.screen,&copied),GTY_OK);
        check_equal(copied,(size_t)0u); check_equal(memcmp(before,state.cells,sizeof(before)),0);
        check_equal(state.source_generation,generation); check_equal(state.cursor_col,cursor);
        check_equal(state.cursor_style,GTY_CURSOR_DEFAULT_STYLE); check_false(state.background_override);
        check_true(state.images.draws[0].pixels == pixels);
        const uint8_t *rgba = gty_image_pixels_data(pixels,&width,&height);
        check_not_null(rgba); check_equal(rgba[0],(uint8_t)255u); check_equal(rgba[1],(uint8_t)0u);
        gty_grapheme_view text;
        check_equal(gty_grapheme_decode(state.graphemes,&state.cells[0].codepoint,&text),GTY_OK);
        check_equal(text.length,(size_t)2u); check_equal(text.scalars[1],UINT32_C(0x301));
        check_true(gty_screen_row_dirty(&terminal.screen,0u));
        check_equal(state.frame_delay_ms,(uint32_t)GTY_SYNCHRONIZED_OUTPUT_TIMEOUT_MS);
        check_equal(sync_feed(&terminal,"\x1b[?2026l"),GTY_OK);
        check_equal(gty_render_state_sync(&state,&terminal.screen,&copied),GTY_OK);
        check_equal(copied,(size_t)3u); check_equal(state.cells[0].codepoint,(uint32_t)'Z');
        check_equal(state.cells[0].foreground,UINT32_C(0xff0000ff));
        check_equal(state.cursor_style,GTY_CURSOR_BLINK_BAR); check_true(state.background_override);
        rgba = gty_image_pixels_data(state.images.draws[0].pixels,&width,&height);
        check_not_null(rgba); check_equal(rgba[0],(uint8_t)0u); check_equal(rgba[1],(uint8_t)255u);
        check_equal(state.frame_delay_ms,UINT32_MAX);
    }
    it("publishes configured initial blanks without consuming first held output") {
        terminal.screen.colors.foreground = UINT32_C(0x112233ff);
        terminal.screen.colors.background = UINT32_C(0x445566ff); gty_screen_reset(&terminal.screen);
        check_equal(sync_feed(&terminal,"\x1b[?2026hpartial\x1b]10;green;blue;red\x07"),GTY_OK);
        size_t copied;
        check_equal(gty_render_state_sync(&state,&terminal.screen,&copied),GTY_OK);
        check_equal(copied,(size_t)3u); check_true(state.has_snapshot); check_false(state.cursor_visible);
        for (size_t i = 0u; i < 24u; ++i) {
            check_equal(state.cells[i].codepoint,(uint32_t)' ');
            check_equal(state.cells[i].foreground,UINT32_C(0x112233ff));
            check_equal(state.cells[i].background,UINT32_C(0x445566ff));
        }
        check_true(gty_screen_row_dirty(&terminal.screen,0u));
        gty_render_state_mark_clean(&state);
        check_equal(gty_render_state_sync(&state,&terminal.screen,&copied),GTY_OK); check_equal(copied,(size_t)0u);
        check_equal(sync_feed(&terminal,"\x1b[?2026l"),GTY_OK);
        check_equal(gty_render_state_sync(&state,&terminal.screen,&copied),GTY_OK);
        check_equal(state.cells[0].codepoint,(uint32_t)'p'); check_true(state.cursor_visible);
        check_equal(state.cells[0].foreground,UINT32_C(0x00ff00ff));
    }
    it("releases on the first deadline without extending it for repeated enable") {
        uint32_t delay; size_t copied;
        check_equal(gty_terminal_advance_time(&terminal,100u,&delay),GTY_OK);
        check_equal(sync_feed(&terminal,"\x1b[?2026hW"),GTY_OK);
        check_equal(gty_terminal_advance_time(&terminal,500u,&delay),GTY_OK); check_equal(delay,600u);
        check_equal(sync_feed(&terminal,"\x1b[?2026h"),GTY_OK);
        check_equal(gty_terminal_advance_time(&terminal,1099u,&delay),GTY_OK); check_equal(delay,1u);
        check_true(gty_screen_synchronized_output(&terminal.screen));
        check_equal(gty_render_state_sync(&state,&terminal.screen,&copied),GTY_OK); check_equal(state.frame_delay_ms,1u);
        check_equal(gty_terminal_advance_time(&terminal,1100u,&delay),GTY_OK);
        check_false(gty_screen_synchronized_output(&terminal.screen)); check_equal(delay,UINT32_MAX);
        check_equal(gty_render_state_sync(&state,&terminal.screen,&copied),GTY_OK);
        check_equal(state.cells[0].codepoint,(uint32_t)'W'); check_equal(copied,(size_t)3u);
    }
    it("retains input modes and shared hold across alternate-screen changes") {
        check_equal(sync_feed(&terminal,"A"),GTY_OK);
        size_t copied; check_equal(gty_render_state_sync(&state,&terminal.screen,&copied),GTY_OK);
        gty_render_state_mark_clean(&state);
        check_equal(sync_feed(&terminal,"\x1b[?2026h\x1b[?1049h\x1b[H\x1b[?1;2004hX"),GTY_OK);
        check_true(terminal.screen.alternate_active); check_true(terminal.screen.input_modes.application_cursor);
        check_true(terminal.screen.input_modes.bracketed_paste); check_true(gty_screen_synchronized_output(&terminal.screen));
        check_equal(gty_render_state_sync(&state,&terminal.screen,&copied),GTY_OK);
        check_equal(state.cells[0].codepoint,(uint32_t)'A'); check_equal(copied,(size_t)0u);
        check_equal(sync_feed(&terminal,"\x1b[?2026l"),GTY_OK);
        check_equal(gty_render_state_sync(&state,&terminal.screen,&copied),GTY_OK);
        check_equal(state.cells[0].codepoint,(uint32_t)'X');
    }
    for (unsigned reset = 0u; reset < 3u; ++reset) {
    it("distinguishes terminal reset from parser-only syntax reset variant=%u",reset) {
        check_equal(sync_feed(&terminal,"\x1b[?2026hW"),GTY_OK);
        if (reset == 0u) check_equal(sync_feed(&terminal,"\x1b[!p"),GTY_OK);
        else if (reset == 1u) check_equal(sync_feed(&terminal,"\x1b" "c"),GTY_OK);
        else gty_vt_parser_reset(&terminal.parser);
        check_equal(gty_screen_synchronized_output(&terminal.screen),reset == 2u);
    }
    }
    for (unsigned reflow = 0u; reflow < 2u; ++reflow) {
    it("clears hold in successful resized ownership without mutating the source reflow=%u",reflow) {
        check_equal(sync_feed(&terminal,"\x1b[?2026hW"),GTY_OK);
        check_equal(gty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,3u,6u,4u),GTY_OK);
        check_equal(reflow ? gty_screen_copy_reflowed(&terminal.screen,&resized) : gty_screen_copy_resized(&terminal.screen,&resized),GTY_OK);
        check_false(gty_screen_synchronized_output(&resized)); check_true(gty_screen_synchronized_output(&terminal.screen));
        check_equal(resized.clock_ms,terminal.screen.clock_ms);
    }
    }
    it("rejects backward clocks and unrepresentable begin deadlines without mutation") {
        uint32_t delay = 99u;
        check_equal(gty_terminal_advance_time(&terminal,100u,&delay),GTY_OK);
        check_equal(sync_feed(&terminal,"\x1b[?2026h"),GTY_OK);
        delay = 99u;
        check_equal(gty_terminal_advance_time(&terminal,99u,&delay),GTY_INVALID_ARGUMENT);
        check_equal(delay,99u); check_equal(terminal.screen.clock_ms,UINT64_C(100));
        check_true(gty_screen_synchronized_output(&terminal.screen));
        check_equal(gty_terminal_advance_time(&terminal,UINT64_MAX-1000u,&delay),GTY_OK);
        check_equal(gty_screen_set_synchronized_output(&terminal.screen,true),GTY_OK);
        check_equal(gty_terminal_advance_time(&terminal,UINT64_MAX-1u,&delay),GTY_OK); check_equal(delay,1u);
        check_equal(gty_terminal_advance_time(&terminal,UINT64_MAX,&delay),GTY_OK);
        check_equal(gty_screen_set_synchronized_output(&terminal.screen,true),GTY_CAPACITY_EXCEEDED);
        check_false(gty_screen_synchronized_output(&terminal.screen));
    }
    it("holds and releases ordinary text without new storage or an allocation retry") {
        size_t calls = memory.calls, copied;
        memory.fail_at = calls+1u;
        check_equal(sync_feed(&terminal,"\x1b[?2026hW"),GTY_OK);
        check_equal(gty_render_state_sync(&state,&terminal.screen,&copied),GTY_OK);
        check_equal(sync_feed(&terminal,"\x1b[?2026l"),GTY_OK);
        check_equal(gty_render_state_sync(&state,&terminal.screen,&copied),GTY_OK);
        check_equal(state.cells[0].codepoint,(uint32_t)'W'); check_equal(memory.calls,calls);
    }
}
