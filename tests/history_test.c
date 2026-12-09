#include <cleartty/terminal.h>
#include <cleartty/render_state.h>
#include <tinytest.h>
#include <string.h>

static cleartty_status history_feed(cleartty_terminal *terminal, const char *text) {
    return cleartty_terminal_feed(terminal, (const uint8_t *)text, strlen(text));
}

suite("bounded terminal history and viewport") {
    static cleartty_terminal terminal;
    static cleartty_screen resized;
    static cleartty_render_state state;
    before_each() {
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 2u, 4u, 3u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 4u), CLEARTTY_OK);
    }
    after_each() {
        cleartty_render_state_destroy(&state);
        cleartty_screen_destroy(&resized);
        cleartty_terminal_destroy(&terminal);
    }
    it("keeps row identities through live scrolling history admission and ring eviction") {
        uint64_t first, second;
        check_equal(history_feed(&terminal, "A\r\nB"), CLEARTTY_OK);
        first = cleartty_screen_view_row_token(&terminal.screen, 0u);
        second = cleartty_screen_view_row_token(&terminal.screen, 1u);
        check_true(first != 0u && second != 0u && first != second);
        check_equal(history_feed(&terminal, "\r\nC"), CLEARTTY_OK);
        check_equal(cleartty_screen_view_row_token(&terminal.screen, 0u), second);
        check_true(cleartty_screen_scroll_view(&terminal.screen, 1));
        check_equal(cleartty_screen_view_row_token(&terminal.screen, 0u), first);
        check_equal(cleartty_screen_view_row_token(&terminal.screen, 1u), second);
        check_equal(history_feed(&terminal, "\r\nD\r\nE"), CLEARTTY_OK);
        check_equal(cleartty_screen_view_row_token(&terminal.screen, 0u), first);
        check_equal(history_feed(&terminal, "\r\nF"), CLEARTTY_OK);
        check_equal(cleartty_screen_view_row_token(&terminal.screen, 0u), second);
        check_equal(cleartty_screen_view_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'B');
    }
    it("moves identities with regional line edits without changing rows outside the region") {
        uint64_t top, middle, bottom;
        check_equal(cleartty_screen_init(cleartty_heap_allocator(), &resized, 4u, 8u), CLEARTTY_OK);
        cleartty_screen_put(&resized, 'A');
        cleartty_screen_set_cursor(&resized, 1u, 0u); cleartty_screen_put(&resized, 'B');
        cleartty_screen_set_cursor(&resized, 2u, 0u); cleartty_screen_put(&resized, 'C');
        top = cleartty_screen_view_row_token(&resized, 0u);
        middle = cleartty_screen_view_row_token(&resized, 1u);
        bottom = cleartty_screen_view_row_token(&resized, 2u);
        cleartty_screen_set_margins(&resized, 1u, 3u);
        cleartty_screen_set_cursor(&resized, 1u, 0u);
        cleartty_screen_insert_lines(&resized, 1u);
        check_equal(cleartty_screen_view_row_token(&resized, 0u), top);
        check_equal(cleartty_screen_view_row_token(&resized, 2u), middle);
        check_equal(cleartty_screen_view_row_token(&resized, 3u), bottom);
        check_not_equal(cleartty_screen_view_row_token(&resized, 1u), middle);
        cleartty_screen_delete_lines(&resized, 1u);
        check_equal(cleartty_screen_view_row_token(&resized, 1u), middle);
        check_equal(cleartty_screen_view_row_token(&resized, 2u), bottom);
        cleartty_screen_reverse_index(&resized);
        check_equal(cleartty_screen_view_row_token(&resized, 2u), middle);
        check_equal(cleartty_screen_view_row_token(&resized, 3u), bottom);
        check_equal(cleartty_screen_view_row_token(&resized, 0u), top);
    }
    it("invalidates row versions on writes wide repairs erases and character edits") {
        uint64_t token, untouched;
        check_equal(history_feed(&terminal, "\xe4\xb8\xad" "A"), CLEARTTY_OK);
        token = cleartty_screen_view_row_token(&terminal.screen, 0u);
        untouched = cleartty_screen_view_row_token(&terminal.screen, 1u);
        cleartty_screen_set_cursor(&terminal.screen, 0u, 1u);
        cleartty_screen_erase_chars(&terminal.screen, 1u);
        check_not_equal(cleartty_screen_view_row_token(&terminal.screen, 0u), token);
        token = cleartty_screen_view_row_token(&terminal.screen, 0u);
        cleartty_screen_insert_chars(&terminal.screen, 1u);
        check_not_equal(cleartty_screen_view_row_token(&terminal.screen, 0u), token);
        token = cleartty_screen_view_row_token(&terminal.screen, 0u);
        cleartty_screen_delete_chars(&terminal.screen, 1u);
        check_not_equal(cleartty_screen_view_row_token(&terminal.screen, 0u), token);
        token = cleartty_screen_view_row_token(&terminal.screen, 0u);
        cleartty_screen_erase_line(&terminal.screen, 2u);
        check_not_equal(cleartty_screen_view_row_token(&terminal.screen, 0u), token);
        check_equal(cleartty_screen_view_row_token(&terminal.screen, 1u), untouched);
        cleartty_screen_erase_display(&terminal.screen, 2u);
        check_not_equal(cleartty_screen_view_row_token(&terminal.screen, 1u), untouched);
        token = cleartty_screen_view_row_token(&terminal.screen, 0u);
        cleartty_screen_set_cursor(&terminal.screen, 0u, 0u);
        cleartty_screen_put(&terminal.screen, ' ');
        check_not_equal(cleartty_screen_view_row_token(&terminal.screen, 0u), token);
    }
    it("keeps bank identities separate and never reuses reset or erased alternate versions") {
        uint64_t primary, alternate;
        primary = cleartty_screen_view_row_token(&terminal.screen, 0u);
        cleartty_screen_buffer_mode(&terminal.screen, 47u, true);
        alternate = cleartty_screen_view_row_token(&terminal.screen, 0u);
        check_not_equal(alternate, primary);
        cleartty_screen_buffer_mode(&terminal.screen, 47u, false);
        check_equal(cleartty_screen_view_row_token(&terminal.screen, 0u), primary);
        cleartty_screen_buffer_mode(&terminal.screen, 47u, true);
        check_equal(cleartty_screen_view_row_token(&terminal.screen, 0u), alternate);
        cleartty_screen_buffer_mode(&terminal.screen, 47u, false);
        cleartty_screen_buffer_mode(&terminal.screen, 1049u, true);
        check_not_equal(cleartty_screen_view_row_token(&terminal.screen, 0u), alternate);
        cleartty_screen_reset(&terminal.screen);
        check_false(terminal.screen.alternate_active);
        check_not_equal(cleartty_screen_view_row_token(&terminal.screen, 0u), primary);
        primary = cleartty_screen_view_row_token(&terminal.screen, 0u);
        cleartty_screen_soft_reset(&terminal.screen);
        cleartty_screen_mark_all_dirty(&terminal.screen);
        cleartty_screen_clear_history(&terminal.screen);
        check_equal(cleartty_screen_view_row_token(&terminal.screen, 0u), primary);
    }
    it("versions soft connection changes even when row cells remain identical") {
        char text[32]; size_t length; cleartty_cell before[4];
        check_equal(history_feed(&terminal, "abcdE"), CLEARTTY_OK);
        memcpy(before, terminal.screen.cells, sizeof(before));
        uint64_t token = cleartty_screen_view_row_token(&terminal.screen, 0u), generation = terminal.screen.generation;
        check_equal(terminal.screen.row_states[0].wrap_at, UINT32_C(4));
        cleartty_screen_set_cursor(&terminal.screen, 0u, 0u); cleartty_screen_line_feed(&terminal.screen);
        check_not_equal(cleartty_screen_view_row_token(&terminal.screen, 0u), token);
        check_true(terminal.screen.generation > generation);
        check_equal(memcmp(before, terminal.screen.cells, sizeof(before)), 0);
        check_equal(cleartty_screen_copy_logical_lines(&terminal.screen, NULL, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "abcd\r\nE");
    }
    it("cuts an erased continuation from retained history and versions the historical edge") {
        char text[32]; size_t length;
        check_equal(history_feed(&terminal, "abcdefghI"), CLEARTTY_OK);
        check_equal(terminal.screen.history_count, UINT32_C(1));
        uint64_t token = cleartty_screen_logical_row_token(&terminal.screen, 0u);
        check_equal(terminal.screen.history_row_states[0].wrap_at, UINT32_C(4));
        cleartty_screen_set_cursor(&terminal.screen, 0u, 0u); cleartty_screen_erase_line(&terminal.screen, 2u);
        check_equal(terminal.screen.history_row_states[0].wrap_at, UINT32_C(0));
        check_not_equal(cleartty_screen_logical_row_token(&terminal.screen, 0u), token);
        check_true(cleartty_screen_scroll_view(&terminal.screen, INT64_MAX));
        check_equal(cleartty_screen_copy_logical_lines(&terminal.screen, NULL, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "abcd");
    }

    it("reports unavailable identities after issuer exhaustion instead of wrapping or aliasing") {
        cleartty_screen empty = {0};
        check_equal(cleartty_screen_view_row_token(NULL, 0u), UINT64_C(0));
        check_equal(cleartty_screen_view_row_token(&empty, 0u), UINT64_C(0));
        check_equal(cleartty_screen_view_row_token(&terminal.screen, 2u), UINT64_C(0));
        terminal.screen.next_row_token = UINT64_MAX;
        cleartty_screen_put(&terminal.screen, 'A');
        check_equal(cleartty_screen_view_row_token(&terminal.screen, 0u), UINT64_MAX);
        check_equal(terminal.screen.next_row_token, UINT64_C(0));
        cleartty_screen_set_cursor(&terminal.screen, 1u, 0u);
        cleartty_screen_put(&terminal.screen, 'B');
        check_equal(cleartty_screen_view_row_token(&terminal.screen, 1u), UINT64_C(0));
        check_equal(cleartty_screen_view_row_token(&terminal.screen, 0u), UINT64_MAX);
        cleartty_screen_reset(&terminal.screen);
        check_equal(cleartty_screen_view_row_token(&terminal.screen, 0u), UINT64_C(0));
        check_equal(cleartty_screen_view_row_token(&terminal.screen, 1u), UINT64_C(0));
    }
    it("retains ordered rows, clamps navigation and keeps live cells independent") {
        char text[32];
        size_t length;
        check_equal(history_feed(&terminal, "A\r\nB\r\nC\r\nD\r\nE"), CLEARTTY_OK);
        check_equal(terminal.screen.history_count, UINT32_C(3));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'D');
        check_true(cleartty_screen_scroll_view(&terminal.screen, 1));
        check_equal(cleartty_screen_copy_text(&terminal.screen, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "C\r\nD");
        check_true(cleartty_screen_scroll_view(&terminal.screen, INT64_MAX));
        check_false(cleartty_screen_scroll_view(&terminal.screen, INT64_MAX));
        check_equal(cleartty_screen_view_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'A');
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'D');
        check_true(cleartty_screen_scroll_view(&terminal.screen, INT64_MIN));
        check_equal(terminal.screen.view_offset, UINT32_C(0));
        check_false(cleartty_screen_scroll_view(&terminal.screen, INT64_MIN));
    }
    it("anchors surviving history while output continues and evicts only the oldest row") {
        check_equal(history_feed(&terminal, "A\r\nB\r\nC\r\nD\r\nE"), CLEARTTY_OK);
        check_true(cleartty_screen_scroll_view(&terminal.screen, 1));
        check_equal(history_feed(&terminal, "\r\nF"), CLEARTTY_OK);
        check_equal(terminal.screen.view_offset, UINT32_C(2));
        check_equal(cleartty_screen_view_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'C');
        check_equal(history_feed(&terminal, "\r\nG"), CLEARTTY_OK);
        check_equal(terminal.screen.view_offset, UINT32_C(3));
        check_equal(cleartty_screen_view_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'C');
        check_equal(history_feed(&terminal, "\r\nH"), CLEARTTY_OK);
        check_equal(terminal.screen.history_count, UINT32_C(3));
        check_equal(cleartty_screen_view_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'D');
        check_equal(cleartty_screen_cell(&terminal.screen, 1u, 0u)->codepoint, (uint32_t)'H');
    }
    it("copies complete Chinese glyphs from historical rather than live rows") {
        cleartty_selection selection = {0};
        char text[32];
        size_t length;
        check_equal(history_feed(&terminal, "A\xe4\xb8\xad\r\nB\r\nC"), CLEARTTY_OK);
        check_true(cleartty_screen_scroll_view(&terminal.screen, INT64_MAX));
        check_equal(cleartty_selection_set(&selection, &terminal.screen, 0u, 2u, 0u, 2u), CLEARTTY_OK);
        check_equal(selection.first_col, UINT32_C(1));
        check_equal(cleartty_screen_copy_selection(&terminal.screen, &selection,
                                               text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "\xe4\xb8\xad");
        check_equal(length, (size_t)3u);
    }
    it("handles full-screen SU/SD and erases saved lines without erasing live text") {
        check_equal(history_feed(&terminal, "A\r\nB\x1b[S"), CLEARTTY_OK);
        check_equal(terminal.screen.history_count, UINT32_C(1));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'B');
        check_equal(history_feed(&terminal, "\x1b[T"), CLEARTTY_OK);
        check_equal(terminal.screen.history_count, UINT32_C(1));
        check_equal(cleartty_screen_cell(&terminal.screen, 1u, 0u)->codepoint, (uint32_t)'B');
        check_true(cleartty_screen_scroll_view(&terminal.screen, 1));
        check_equal(history_feed(&terminal, "\x1b[3J"), CLEARTTY_OK);
        check_equal(terminal.screen.history_count, UINT32_C(0));
        check_equal(terminal.screen.view_offset, UINT32_C(0));
        check_equal(cleartty_screen_cell(&terminal.screen, 1u, 0u)->codepoint, (uint32_t)'B');
    }
    it("projects history damage and hides the live cursor while browsing") {
        size_t copied;
        check_equal(history_feed(&terminal, "A\r\nB\r\nC\r\nD\r\nE"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_true(state.cursor_visible);
        cleartty_render_state_mark_clean(&state);
        check_true(cleartty_screen_scroll_view(&terminal.screen, 1));
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)2u);
        check_false(state.cursor_visible);
        check_equal(state.cells[0].codepoint, (uint32_t)'C');
        cleartty_screen_set_cursor(&terminal.screen, 0u, 0u);
        cleartty_screen_put(&terminal.screen, 'X');
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)2u);
        check_equal(state.cells[0].codepoint, (uint32_t)'C');
        check_equal(state.cells[4].codepoint, (uint32_t)'X');
    }
    it("preserves history on resize and removes a clipped Chinese pair") {
        char text[32];
        size_t length;
        check_equal(history_feed(&terminal, "ab\xe4\xb8\xad\r\nB\r\nC"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &resized, 3u, 3u, 2u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &resized), CLEARTTY_OK);
        check_equal(resized.history_count, UINT32_C(1));
        check_equal(resized.view_offset, UINT32_C(0));
        check_true(cleartty_screen_scroll_view(&resized, INT64_MAX));
        check_equal(cleartty_screen_view_cell(&resized, 0u, 2u)->width, (uint8_t)1u);
        check_equal(cleartty_screen_view_cell(&resized, 0u, 2u)->codepoint, (uint32_t)' ');
        check_equal(cleartty_screen_copy_text(&resized, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "ab\r\nB\r\nC");
        check_equal(terminal.screen.history_cells[2].codepoint, UINT32_C(0x4e2d));
    }
    it("enforces row/byte bounds before allocation and supports disabled history") {
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &resized, 2u, 4096u, CLEARTTY_HISTORY_MAX_ROWS),
                    CLEARTTY_CAPACITY_EXCEEDED);
        check_null(resized.cells);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &resized, 2u, 4u, CLEARTTY_HISTORY_MAX_ROWS + 1u),
                    CLEARTTY_CAPACITY_EXCEEDED);
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 2u, 4u, 0u), CLEARTTY_OK);
        check_equal(history_feed(&terminal, "A\r\nB\r\nC"), CLEARTTY_OK);
        check_equal(terminal.screen.history_count, UINT32_C(0));
        check_null(terminal.screen.history_cells);
        check_false(cleartty_screen_scroll_view(&terminal.screen, INT64_MAX));
    }
    it("retains the newest rows when resize destination has a smaller history limit") {
        check_equal(history_feed(&terminal, "A\r\nB\r\nC\r\nD\r\nE"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &resized, 2u, 4u, 1u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &resized), CLEARTTY_OK);
        check_equal(resized.history_count, UINT32_C(1));
        check_true(cleartty_screen_scroll_view(&resized, INT64_MAX));
        check_equal(cleartty_screen_view_cell(&resized, 0u, 0u)->codepoint, (uint32_t)'C');
        check_equal(terminal.screen.history_count, UINT32_C(3));
        cleartty_screen_scroll_up(&resized, UINT32_MAX);
        check_equal(resized.history_count, UINT32_C(1));
        check_equal(resized.view_offset, UINT32_C(1));
    }
}
