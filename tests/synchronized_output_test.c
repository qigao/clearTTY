#include <cleartty/terminal.h>
#include <cleartty/render_state.h>
#include <tinytest.h>
#include "allocation_fixture.h"
#include <string.h>

static cleartty_status sync_feed(cleartty_terminal *terminal, const char *text) {
    return cleartty_terminal_feed(terminal,(const uint8_t *)text,strlen(text));
}

suite("bounded synchronized output publication") {
    static allocation_probe memory;
    static cleartty_terminal terminal;
    static cleartty_render_state state;
    static cleartty_screen resized;
    before_each() {
        memory = (allocation_probe){.limit = SIZE_MAX,.failure = STL_OUT_OF_MEMORY};
        stl_allocator allocator = allocation_probe_allocator(&memory);
        check_equal(cleartty_terminal_init_with_history(allocator,&terminal,3u,8u,4u),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(allocator,&state,3u,8u),CLEARTTY_OK);
    }
    after_each() {
        cleartty_screen_destroy(&resized); cleartty_render_state_destroy(&state); cleartty_terminal_destroy(&terminal);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    it("retains text graphemes cursor colors and immutable image references until end") {
        terminal.screen.cell_width = 8u; terminal.screen.cell_height = 16u;
        check_equal(sync_feed(&terminal,"A\xcc\x81\x1b_Ga=T,i=1,C=1,q=2,c=1,r=1,f=32,s=1,v=1;/wAA/w==\x1b\\"),CLEARTTY_OK);
        size_t copied; uint32_t width,height;
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(state.images.count,(size_t)1u);
        cleartty_cell before[24]; memcpy(before,state.cells,sizeof(before));
        uint64_t generation = state.source_generation;
        uint32_t cursor = state.cursor_col;
        cleartty_image_pixels *pixels = state.images.draws[0].pixels;
        cleartty_render_state_mark_clean(&state);
        check_equal(sync_feed(&terminal,"\x1b[?2026h\x1b[H\x1b[2JZ\x1b[5 q\x1b]10;red;blue;green\x07"
            "\x1b_Ga=T,i=1,C=1,q=2,c=1,r=1,f=32,s=1,v=1;AP8A/w==\x1b\\"),CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(copied,(size_t)0u); check_equal(memcmp(before,state.cells,sizeof(before)),0);
        check_equal(state.source_generation,generation); check_equal(state.cursor_col,cursor);
        check_equal(state.cursor_style,CLEARTTY_CURSOR_DEFAULT_STYLE); check_false(state.background_override);
        check_true(state.images.draws[0].pixels == pixels);
        const uint8_t *rgba = cleartty_image_pixels_data(pixels,&width,&height);
        check_not_null(rgba); check_equal(rgba[0],(uint8_t)255u); check_equal(rgba[1],(uint8_t)0u);
        cleartty_grapheme_view text;
        check_equal(cleartty_grapheme_decode(state.graphemes,&state.cells[0].codepoint,&text),CLEARTTY_OK);
        check_equal(text.length,(size_t)2u); check_equal(text.scalars[1],UINT32_C(0x301));
        check_true(cleartty_screen_row_dirty(&terminal.screen,0u));
        check_equal(state.frame_delay_ms,(uint32_t)CLEARTTY_SYNCHRONIZED_OUTPUT_TIMEOUT_MS);
        check_equal(sync_feed(&terminal,"\x1b[?2026l"),CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(copied,(size_t)3u); check_equal(state.cells[0].codepoint,(uint32_t)'Z');
        check_equal(state.cells[0].foreground,UINT32_C(0xff0000ff));
        check_equal(state.cursor_style,CLEARTTY_CURSOR_BLINK_BAR); check_true(state.background_override);
        rgba = cleartty_image_pixels_data(state.images.draws[0].pixels,&width,&height);
        check_not_null(rgba); check_equal(rgba[0],(uint8_t)0u); check_equal(rgba[1],(uint8_t)255u);
        check_equal(state.frame_delay_ms,UINT32_MAX);
    }
    it("publishes configured initial blanks without consuming first held output") {
        terminal.screen.colors.foreground = UINT32_C(0x112233ff);
        terminal.screen.colors.background = UINT32_C(0x445566ff); cleartty_screen_reset(&terminal.screen);
        check_equal(sync_feed(&terminal,"\x1b[?2026hpartial\x1b]10;green;blue;red\x07"),CLEARTTY_OK);
        size_t copied;
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(copied,(size_t)3u); check_true(state.has_snapshot); check_false(state.cursor_visible);
        for (size_t i = 0u; i < 24u; ++i) {
            check_equal(state.cells[i].codepoint,(uint32_t)' ');
            check_equal(state.cells[i].foreground,UINT32_C(0x112233ff));
            check_equal(state.cells[i].background,UINT32_C(0x445566ff));
        }
        check_true(cleartty_screen_row_dirty(&terminal.screen,0u));
        cleartty_render_state_mark_clean(&state);
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(copied,(size_t)0u);
        check_equal(sync_feed(&terminal,"\x1b[?2026l"),CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(state.cells[0].codepoint,(uint32_t)'p'); check_true(state.cursor_visible);
        check_equal(state.cells[0].foreground,UINT32_C(0x00ff00ff));
    }
    it("releases on the first deadline without extending it for repeated enable") {
        uint32_t delay; size_t copied;
        check_equal(cleartty_terminal_advance_time(&terminal,100u,&delay),CLEARTTY_OK);
        check_equal(sync_feed(&terminal,"\x1b[?2026hW"),CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&terminal,500u,&delay),CLEARTTY_OK); check_equal(delay,600u);
        check_equal(sync_feed(&terminal,"\x1b[?2026h"),CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&terminal,1099u,&delay),CLEARTTY_OK); check_equal(delay,1u);
        check_true(cleartty_screen_synchronized_output(&terminal.screen));
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(state.frame_delay_ms,1u);
        check_equal(cleartty_terminal_advance_time(&terminal,1100u,&delay),CLEARTTY_OK);
        check_false(cleartty_screen_synchronized_output(&terminal.screen)); check_equal(delay,UINT32_MAX);
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(state.cells[0].codepoint,(uint32_t)'W'); check_equal(copied,(size_t)3u);
    }
    it("retains input modes and shared hold across alternate-screen changes") {
        check_equal(sync_feed(&terminal,"A"),CLEARTTY_OK);
        size_t copied; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        cleartty_render_state_mark_clean(&state);
        check_equal(sync_feed(&terminal,"\x1b[?2026h\x1b[?1049h\x1b[H\x1b[?1;2004hX"),CLEARTTY_OK);
        check_true(terminal.screen.alternate_active); check_true(terminal.screen.input_modes.application_cursor);
        check_true(terminal.screen.input_modes.bracketed_paste); check_true(cleartty_screen_synchronized_output(&terminal.screen));
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(state.cells[0].codepoint,(uint32_t)'A'); check_equal(copied,(size_t)0u);
        check_equal(sync_feed(&terminal,"\x1b[?2026l"),CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(state.cells[0].codepoint,(uint32_t)'X');
    }
    for (unsigned reset = 0u; reset < 3u; ++reset) {
    it("distinguishes terminal reset from parser-only syntax reset variant=%u",reset) {
        check_equal(sync_feed(&terminal,"\x1b[?2026hW"),CLEARTTY_OK);
        if (reset == 0u) check_equal(sync_feed(&terminal,"\x1b[!p"),CLEARTTY_OK);
        else if (reset == 1u) check_equal(sync_feed(&terminal,"\x1b" "c"),CLEARTTY_OK);
        else cleartty_vt_parser_reset(&terminal.parser);
        check_equal(cleartty_screen_synchronized_output(&terminal.screen),reset == 2u);
    }
    }
    for (unsigned reflow = 0u; reflow < 2u; ++reflow) {
    it("clears hold in successful resized ownership without mutating the source reflow=%u",reflow) {
        check_equal(sync_feed(&terminal,"\x1b[?2026hW"),CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,3u,6u,4u),CLEARTTY_OK);
        check_equal(reflow ? cleartty_screen_copy_reflowed(&terminal.screen,&resized) : cleartty_screen_copy_resized(&terminal.screen,&resized),CLEARTTY_OK);
        check_false(cleartty_screen_synchronized_output(&resized)); check_true(cleartty_screen_synchronized_output(&terminal.screen));
        check_equal(resized.clock_ms,terminal.screen.clock_ms);
    }
    }
    it("rejects backward clocks and unrepresentable begin deadlines without mutation") {
        uint32_t delay = 99u;
        check_equal(cleartty_terminal_advance_time(&terminal,100u,&delay),CLEARTTY_OK);
        check_equal(sync_feed(&terminal,"\x1b[?2026h"),CLEARTTY_OK);
        delay = 99u;
        check_equal(cleartty_terminal_advance_time(&terminal,99u,&delay),CLEARTTY_INVALID_ARGUMENT);
        check_equal(delay,99u); check_equal(terminal.screen.clock_ms,UINT64_C(100));
        check_true(cleartty_screen_synchronized_output(&terminal.screen));
        check_equal(cleartty_terminal_advance_time(&terminal,UINT64_MAX-1000u,&delay),CLEARTTY_OK);
        check_equal(cleartty_screen_set_synchronized_output(&terminal.screen,true),CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&terminal,UINT64_MAX-1u,&delay),CLEARTTY_OK); check_equal(delay,1u);
        check_equal(cleartty_terminal_advance_time(&terminal,UINT64_MAX,&delay),CLEARTTY_OK);
        check_equal(cleartty_screen_set_synchronized_output(&terminal.screen,true),CLEARTTY_CAPACITY_EXCEEDED);
        check_false(cleartty_screen_synchronized_output(&terminal.screen));
    }
    it("holds and releases ordinary text without new storage or an allocation retry") {
        size_t calls = memory.calls, copied;
        memory.fail_at = calls+1u;
        check_equal(sync_feed(&terminal,"\x1b[?2026hW"),CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(sync_feed(&terminal,"\x1b[?2026l"),CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(state.cells[0].codepoint,(uint32_t)'W'); check_equal(memory.calls,calls);
    }
}
