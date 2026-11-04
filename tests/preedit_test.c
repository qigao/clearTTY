#include <cleartty/preedit.h>
#include <cleartty/terminal.h>
#include <tinytest.h>
#include <string.h>

suite("composition snapshots") {
    static gty_preedit *preedit;
    static gty_terminal terminal;
    static gty_render_state state;
    static size_t copied, touched;
    before_each() {
        check_equal(gty_preedit_create(gty_heap_allocator(), &preedit), GTY_OK);
        check_equal(gty_terminal_init(gty_heap_allocator(), &terminal, 4u, 8u), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 4u, 8u), GTY_OK);
        check_equal(gty_render_state_sync(&state, &terminal.screen, &copied), GTY_OK);
        gty_render_state_mark_clean(&state);
    }
    after_each() { gty_render_state_destroy(&state); gty_terminal_destroy(&terminal); gty_preedit_destroy(preedit); preedit = NULL; }

    it("uses original wide and combining owners with target/error styling and a whole-cluster caret") {
        const uint8_t attrs[] = {0u,1u,0u,4u}; gty_grapheme_view text;
        uint64_t generation = terminal.screen.generation;
        check_equal(gty_preedit_update(preedit, vstr_from_cstr("A\xe4\xb8\xad" "e\xcc\x81"), attrs, 4u, 3u), GTY_OK);
        check_equal(gty_preedit_apply(preedit, &state, &touched), GTY_OK);
        check_equal(state.cells[0].codepoint, (uint32_t)'A'); check_equal(state.cells[1].width, (uint8_t)2u);
        check_equal(state.cells[1].background, UINT32_C(0x264f78ff)); check_equal((uint8_t)gty_cell_is_continuation(&state.cells[2]), (uint8_t)1u);
        check_equal(state.cells[3].foreground, UINT32_C(0xff5555ff)); check_true((state.cells[3].attrs & GTY_ATTR_UNDERLINE) != 0u);
        for (size_t i = 0u; i < 4u; ++i)
            check_equal(state.cells[i].flags & ~GTY_CELL_CONTINUATION,0u);
        check_equal(gty_grapheme_decode(state.graphemes, &state.cells[3].codepoint, &text), GTY_OK);
        check_equal(text.length, (size_t)2u); check_equal(text.scalars[1], UINT32_C(0x301));
        check_equal(state.cursor_col, UINT32_C(3)); check_equal(state.cursor_style, GTY_CURSOR_STEADY_BAR);
        check_equal(terminal.screen.generation, generation); check_equal(terminal.screen.cells[0].codepoint, (uint32_t)' ');
    }
    it("restores overlaid rows and the base grapheme namespace without source damage") {
        const uint8_t attrs[] = {0u,0u};
        const char base[] = "a\xcc\x81";
        check_equal(gty_terminal_feed(&terminal, (const uint8_t *)base, sizeof(base) - 1u), GTY_OK);
        terminal.screen.cursor_col = 0u;
        check_equal(gty_render_state_sync(&state, &terminal.screen, &copied), GTY_OK);
        gty_render_state_mark_clean(&state);
        check_equal(gty_preedit_update(preedit, vstr_from_cstr("e\xcc\x81"), attrs, 2u, 2u), GTY_OK);
        check_equal(gty_preedit_apply(preedit, &state, &touched), GTY_OK);
        check_equal(gty_preedit_apply(preedit, &state, &touched), GTY_INVALID_STATE);
        gty_render_state_mark_clean(&state);
        check_equal(gty_preedit_update(preedit, vstr_from_cstr(""), NULL, 0u, 0u), GTY_OK);
        check_equal(gty_render_state_sync(&state, &terminal.screen, &copied), GTY_OK); check_equal(copied, (size_t)1u);
        check_equal(gty_preedit_apply(preedit, &state, &touched), GTY_OK); check_equal(touched, (size_t)0u);
        gty_grapheme_view text;
        check_equal(gty_grapheme_decode(state.graphemes, &state.cells[0].codepoint, &text), GTY_OK);
        check_equal(text.scalars[0], (uint32_t)'a'); check_equal(text.scalars[1], UINT32_C(0x301));
        check_equal(state.cells[0].attrs, (uint16_t)0u); check_false(state.has_preedit);
    }
    it("wraps upward at the bottom while excluding wide-glyph padding and projecting the caret") {
        const uint8_t attrs[] = {0u}; uint32_t row = 99u, col = 99u;
        check_equal(gty_preedit_update(preedit, vstr_from_cstr("\xe4\xb8\xad"), attrs, 1u, 1u), GTY_OK);
        check_equal(gty_preedit_cursor(preedit, 2u, 4u, 1u, 3u, &row, &col), GTY_OK);
        check_equal(row, UINT32_C(1)); check_equal(col, UINT32_C(2));
        check_equal(gty_preedit_cursor(preedit, 1u, 1u, 0u, 0u, &row, &col), GTY_CAPACITY_EXCEEDED);
        check_equal(row, UINT32_C(1)); check_equal(col, UINT32_C(2));
        terminal.screen.cursor_col = 7u; terminal.screen.cursor_row = 3u;
        check_equal(gty_render_state_sync(&state, &terminal.screen, &copied), GTY_OK);
        check_equal(gty_preedit_apply(preedit, &state, &touched), GTY_OK);
        check_equal(state.preedit_first_row, UINT32_C(2)); check_equal(state.preedit_last_row, UINT32_C(3));
        check_equal(state.cells[2u * 8u + 7u].codepoint, (uint32_t)' ');
        check_equal(state.cells[3u * 8u].codepoint, UINT32_C(0x4e2d));
    }
    it("rejects malformed UTF text attributes lengths and split surrogate carets transactionally") {
        const uint8_t attrs[] = {0u,0u}, wrong[] = {0u,1u}, bad[] = {6u};
        check_equal(gty_preedit_update(preedit, vstr_from_cstr("A"), attrs, 1u, 1u), GTY_OK);
        check_equal(gty_preedit_update(preedit, vstr_from_cstr("\xed\xa0\x80"), attrs, 1u, 0u), GTY_INVALID_DATA);
        check_equal(gty_preedit_update(preedit, vstr_from_cstr("A"), bad, 1u, 0u), GTY_INVALID_DATA);
        check_equal(gty_preedit_update(preedit, vstr_from_cstr("A"), attrs, 2u, 0u), GTY_INVALID_DATA);
        check_equal(gty_preedit_update(preedit, vstr_from_cstr("A"), attrs, 1u, 2u), GTY_INVALID_DATA);
        check_equal(gty_preedit_update(preedit, vstr_from_cstr("\xf0\x9f\x98\x80"), attrs, 2u, 1u), GTY_INVALID_DATA);
        check_equal(gty_preedit_update(preedit, vstr_from_cstr("\xf0\x9f\x98\x80"), wrong, 2u, 0u), GTY_INVALID_DATA);
        check_equal(gty_preedit_update(preedit, vstr_from_cstr("\n"), attrs, 1u, 0u), GTY_INVALID_DATA);
        check_equal(gty_preedit_update(preedit, vstr_from_cstr("A"), attrs, GTY_PREEDIT_MAX_UNITS + 1u, 0u), GTY_CAPACITY_EXCEEDED);
        check_equal(gty_preedit_apply(preedit, &state, &touched), GTY_OK); check_equal(state.cells[0].codepoint, (uint32_t)'A');
    }
    it("retains supplementary and ZWJ emoji as original graphemes") {
        const uint8_t attrs[] = {0u,0u,1u,1u,1u}; gty_grapheme_view text;
        check_equal(gty_preedit_update(preedit, vstr_from_cstr("\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb"), attrs, 5u, 5u), GTY_OK);
        check_equal(gty_preedit_apply(preedit, &state, &touched), GTY_OK);
        check_equal(gty_grapheme_decode(state.graphemes, &state.cells[0].codepoint, &text), GTY_OK);
        check_equal(text.length, (size_t)3u); check_equal(text.scalars[1], UINT32_C(0x200d));
        check_equal(state.cells[0].background, UINT32_C(0x264f78ff)); check_equal(state.cursor_col, UINT32_C(2));
    }
    it("clears overlapped wide tails and restores them from the authoritative grid") {
        const char base[] = "A \xe4\xb8\xad"; const uint8_t attrs[] = {0u};
        check_equal(gty_terminal_feed(&terminal, (const uint8_t *)base, sizeof(base) - 1u), GTY_OK);
        terminal.screen.cursor_col = 1u;
        check_equal(gty_render_state_sync(&state, &terminal.screen, &copied), GTY_OK);
        check_equal(gty_preedit_update(preedit, vstr_from_cstr("\xe4\xb8\xad"), attrs, 1u, 1u), GTY_OK);
        check_equal(gty_preedit_apply(preedit, &state, &touched), GTY_OK);
        check_equal(state.cells[3].codepoint, (uint32_t)' '); check_equal((uint8_t)gty_cell_is_continuation(&state.cells[3]), (uint8_t)0u);
        check_equal(gty_render_state_sync(&state, &terminal.screen, &copied), GTY_OK);
        check_equal(state.cells[2].width, (uint8_t)2u); check_equal((uint8_t)gty_cell_is_continuation(&state.cells[3]), (uint8_t)1u);
    }
    it("admits the exact unit budget without heap growth and rejects an unplaceable layout") {
        char text[GTY_PREEDIT_MAX_UNITS + 1u]; uint8_t attrs[GTY_PREEDIT_MAX_UNITS] = {0}; uint32_t row, col;
        memset(text, 'a', sizeof(text) - 1u); text[sizeof(text) - 1u] = '\0';
        check_equal(gty_preedit_update(preedit, vstr_from_cstr(text), attrs, GTY_PREEDIT_MAX_UNITS, GTY_PREEDIT_MAX_UNITS), GTY_OK);
        check_equal(gty_preedit_cursor(preedit, 1u, GTY_PREEDIT_MAX_UNITS, 0u, 0u, &row, &col), GTY_OK);
        check_equal(row, UINT32_C(0)); check_equal(col, UINT32_C(255));
        check_equal(gty_preedit_apply(preedit, &state, &touched), GTY_CAPACITY_EXCEEDED); check_false(state.has_preedit);
        state.cursor_row = state.rows; touched = 99u;
        check_equal(gty_preedit_apply(preedit, &state, &touched), GTY_INVALID_DATA); check_equal(touched, (size_t)99u);
        state.cursor_row = 0u; state.cursor_col = state.cols + 1u;
        check_equal(gty_preedit_apply(preedit, &state, &touched), GTY_INVALID_DATA); check_equal(touched, (size_t)99u);
    }
}
