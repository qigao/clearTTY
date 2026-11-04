#include <cleartty/terminal.h>
#include <tinytest.h>
#include <string.h>

static gty_status selection_feed(gty_terminal *terminal, const char *text) {
    return gty_terminal_feed(terminal, (const uint8_t *)text, strlen(text));
}

suite("whole-unit viewport selection") {
    static gty_terminal terminal;
    static gty_selection selection;
    static char text[128];
    static size_t length;
    before_each() {
        check_equal(gty_terminal_init_with_history(gty_heap_allocator(), &terminal, 3u, 32u, 3u), GTY_OK);
        selection = (gty_selection){0}; length = 0u;
    }
    after_each() { gty_terminal_destroy(&terminal); }

    it("selects terminal words across style and hyperlink boundaries and reverses whole endpoints") {
        check_equal(selection_feed(&terminal, "one alpha_\x1b[31mbeta2, three"), GTY_OK);
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 0u, 8u, 0u, 8u, GTY_SELECT_WORD), GTY_OK);
        check_equal(selection.first_col, UINT32_C(4)); check_equal(selection.last_col, UINT32_C(14));
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "alpha_beta2");
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 0u, 12u, 0u, 1u, GTY_SELECT_WORD), GTY_OK);
        check_equal(selection.first_col, UINT32_C(0)); check_equal(selection.last_col, UINT32_C(14));
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "one alpha_beta2");
        gty_screen_reset(&terminal.screen);
        check_equal(selection_feed(&terminal, "\x1b]8;;https://one.test\x1b\\first\x1b]8;;https://two.test\x1b\\second"), GTY_OK);
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 0u, 2u, 0u, 2u, GTY_SELECT_WORD), GTY_OK);
        check_equal(selection.first_col, UINT32_C(0)); check_equal(selection.last_col, UINT32_C(10));
    }
    it("treats both halves of Chinese words and punctuation as the same whole glyph span") {
        check_equal(selection_feed(&terminal, "\xe4\xb8\xad\xe6\x96\x87\xef\xbc\x8c\xe6\xb5\x8b\xe8\xaf\x95"), GTY_OK);
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 0u, 1u, 0u, 1u, GTY_SELECT_WORD), GTY_OK);
        check_equal(selection.first_col, UINT32_C(0)); check_equal(selection.last_col, UINT32_C(3));
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "\xe4\xb8\xad\xe6\x96\x87");
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 0u, 5u, 0u, 5u, GTY_SELECT_WORD), GTY_OK);
        check_equal(selection.first_col, UINT32_C(4)); check_equal(selection.last_col, UINT32_C(5));
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "\xef\xbc\x8c");
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 0u, 7u, 0u, 7u, GTY_SELECT_CHARACTER), GTY_OK);
        check_equal(selection.first_col, UINT32_C(6)); check_equal(selection.last_col, UINT32_C(7));
    }
    it("selects whitespace runs and individual ASCII punctuation without joining adjacent words") {
        check_equal(selection_feed(&terminal, "left \xc2\xa0 right::end"), GTY_OK);
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 0u, 5u, 0u, 5u, GTY_SELECT_WORD), GTY_OK);
        check_equal(selection.first_col, UINT32_C(4)); check_equal(selection.last_col, UINT32_C(6));
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, " \xc2\xa0 ");
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 0u, 12u, 0u, 12u, GTY_SELECT_WORD), GTY_OK);
        check_equal(selection.first_col, UINT32_C(12)); check_equal(selection.last_col, UINT32_C(12));
    }
    it("extends word units across rows and line units across blank visual rows in either direction") {
        check_equal(selection_feed(&terminal, "first alpha\r\n\r\nlast omega"), GTY_OK);
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 0u, 8u, 2u, 2u, GTY_SELECT_WORD), GTY_OK);
        check_equal(selection.first_col, UINT32_C(6)); check_equal(selection.last_col, UINT32_C(3));
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "alpha\r\n\r\nlast");
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 2u, 2u, 0u, 8u, GTY_SELECT_LINE), GTY_OK);
        check_equal(selection.first_row, UINT32_C(0)); check_equal(selection.first_col, UINT32_C(0));
        check_equal(selection.last_row, UINT32_C(2)); check_equal(selection.last_col, UINT32_C(31));
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "first alpha\r\n\r\nlast omega");
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 1u, 5u, 1u, 5u, GTY_SELECT_LINE), GTY_OK);
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(length, (size_t)0u); check_true(selection.active);
    }
    it("uses the visible history or alternate row and never crosses a visual row for one word") {
        check_equal(selection_feed(&terminal, "history_word\r\nsecond\r\nthird\r\nfourth"), GTY_OK);
        check_true(gty_screen_scroll_view(&terminal.screen, 1));
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 0u, 4u, 0u, 4u, GTY_SELECT_WORD), GTY_OK);
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "history_word");
        gty_screen_buffer_mode(&terminal.screen, 1049u, true); gty_screen_set_cursor(&terminal.screen, 0u, 0u);
        check_equal(selection_feed(&terminal, "alternate"), GTY_OK);
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 0u, 4u, 0u, 4u, GTY_SELECT_WORD), GTY_OK);
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "alternate");
    }
    it("orders rectangular columns independently and exports only the box in either direction") {
        check_equal(selection_feed(&terminal, "abcd\r\n1234\r\nWXYZ"), GTY_OK);
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 2u, 1u, 0u, 2u, GTY_SELECT_RECTANGLE), GTY_OK);
        check_true(selection.rectangular);
        check_equal(selection.first_col, UINT32_C(1)); check_equal(selection.last_col, UINT32_C(2));
        check_true(gty_selection_contains(&selection, 1u, 1u));
        check_false(gty_selection_contains(&selection, 1u, 0u));
        check_false(gty_selection_contains(&selection, 1u, 3u));
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "bc\r\n23\r\nXY");
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 0u, 2u, 2u, 1u, GTY_SELECT_RECTANGLE), GTY_OK);
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "bc\r\n23\r\nXY");
    }
    it("includes each intersected wide glyph and original grapheme without widening other rectangle rows") {
        check_equal(selection_feed(&terminal, "A\xe4\xb8\xad" "B\r\ne\xcc\x81" "FGH"), GTY_OK);
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 0u, 2u, 1u, 2u, GTY_SELECT_RECTANGLE), GTY_OK);
        check_equal(selection.first_col, UINT32_C(2));
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "\xe4\xb8\xad\r\nG");
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 1u, 1u, 0u, 0u, GTY_SELECT_RECTANGLE), GTY_OK);
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "A\xe4\xb8\xad\r\ne\xcc\x81" "F");
    }
    it("exports logical history and live rows independently of the current viewport") {
        check_equal(selection_feed(&terminal, "one\r\ntwo\r\nthree\r\nfour\r\nfive"), GTY_OK);
        check_equal(terminal.screen.history_count, UINT32_C(2));
        check_equal(gty_selection_set_logical_unit(&selection, &terminal.screen, 3u, 2u, 1u, 1u, GTY_SELECT_CHARACTER), GTY_OK);
        check_equal(gty_screen_copy_logical_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "wo\r\nthree\r\nfou");
        uint64_t token = gty_screen_logical_row_token(&terminal.screen, 1u);
        check_true(token != 0u);
        check_true(gty_screen_scroll_view(&terminal.screen, 2));
        check_equal(gty_screen_logical_row_token(&terminal.screen, 1u), token);
        check_equal(gty_screen_view_row_token(&terminal.screen, 1u), token);
        check_equal(gty_screen_copy_logical_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "wo\r\nthree\r\nfou");
        check_equal(gty_selection_set_logical_unit(&selection, &terminal.screen, 4u, 1u, 0u, 2u, GTY_SELECT_RECTANGLE), GTY_OK);
        check_equal(gty_screen_copy_logical_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "ne\r\nwo\r\nhr\r\nou\r\niv");
        check_null(gty_screen_logical_cell(&terminal.screen, 5u, 0u));
        check_equal(gty_screen_logical_row_token(&terminal.screen, 5u), UINT64_C(0));
    }
    it("bounds logical rectangles transactionally and trims blank row tails") {
        check_equal(selection_feed(&terminal, "ab  \r\n\r\n1234"), GTY_OK);
        check_equal(gty_selection_set_logical_unit(&selection, &terminal.screen, 0u, 1u, 2u, 3u, GTY_SELECT_RECTANGLE), GTY_OK);
        gty_selection before = selection;
        check_equal(gty_selection_set_logical_unit(&selection, &terminal.screen, 3u, 0u, 0u, 0u, GTY_SELECT_RECTANGLE), GTY_INVALID_ARGUMENT);
        check_equal(memcmp(&selection, &before, sizeof(selection)), 0);
        char small[3] = "ok";
        check_equal(gty_screen_copy_logical_selection(&terminal.screen, &selection, small, sizeof(small), &length), GTY_CAPACITY_EXCEEDED);
        check_equal(small, "ok"); check_equal(length, (size_t)8u);
        check_equal(gty_screen_copy_logical_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "b\r\n\r\n234");
    }

    it("preserves selection and export destination on invalid inputs or insufficient capacity") {
        char small[3] = "ok";
        check_equal(selection_feed(&terminal, "alpha beta"), GTY_OK);
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 0u, 1u, 0u, 1u, GTY_SELECT_WORD), GTY_OK);
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 0u, 1u, 0u, 1u, (gty_selection_unit)99), GTY_INVALID_ARGUMENT);
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 3u, 1u, 0u, 1u, GTY_SELECT_LINE), GTY_INVALID_ARGUMENT);
        check_equal(selection.first_col, UINT32_C(0)); check_equal(selection.last_col, UINT32_C(4));
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection, small, sizeof(small), &length), GTY_CAPACITY_EXCEEDED);
        check_equal(length, (size_t)5u); check_equal(small, "ok");
        check_equal(gty_selection_set_unit(NULL, &terminal.screen, 0u, 1u, 0u, 1u, GTY_SELECT_WORD), GTY_INVALID_ARGUMENT);
    }
    it("copies logical soft lines without wide padding while keeping explicit breaks and grid export distinct") {
        const char expected[] = "abcdefg\xe4\xb8\xad" "e\xcc\x81X\r\nhard";
        gty_terminal_destroy(&terminal); check_equal(gty_terminal_init(gty_heap_allocator(), &terminal, 3u, 8u), GTY_OK);
        check_equal(selection_feed(&terminal, "abcdefg\xe4\xb8\xad" "e\xcc\x81X\r\nhard"), GTY_OK);
        check_equal(gty_screen_copy_logical_lines(&terminal.screen, NULL, text, sizeof(text), &length), GTY_OK);
        check_equal(text, expected);
        check_equal(gty_screen_copy_text(&terminal.screen, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "abcdefg\r\n\xe4\xb8\xad" "e\xcc\x81X\r\nhard");
        check_equal(gty_selection_set_logical_unit(&selection, &terminal.screen, 0u, 5u, 1u, 3u, GTY_SELECT_CHARACTER), GTY_OK);
        check_equal(gty_screen_copy_logical_lines(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "fg\xe4\xb8\xad" "e\xcc\x81X");
    }
    it("retains printable soft-wrap spaces but keeps rectangles as trimmed independent rows") {
        gty_terminal_destroy(&terminal); check_equal(gty_terminal_init(gty_heap_allocator(), &terminal, 3u, 4u), GTY_OK);
        check_equal(selection_feed(&terminal, "ab  cd\r\nE "), GTY_OK);
        check_equal(gty_screen_copy_logical_lines(&terminal.screen, NULL, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "ab  cd\r\nE");
        check_equal(gty_selection_set_logical_unit(&selection, &terminal.screen, 0u, 0u, 1u, 3u, GTY_SELECT_RECTANGLE), GTY_OK);
        check_equal(gty_screen_copy_logical_lines(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "ab\r\ncd");
    }
    it("limits default logical copy to the viewport while explicit retained ranges include hidden continuations") {
        gty_terminal_destroy(&terminal); check_equal(gty_terminal_init_with_history(gty_heap_allocator(), &terminal, 2u, 4u, 3u), GTY_OK);
        check_equal(selection_feed(&terminal, "abcdefghijkl"), GTY_OK);
        check_equal(gty_screen_copy_logical_lines(&terminal.screen, NULL, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "efghijkl");
        check_equal(gty_selection_set_logical_unit(&selection, &terminal.screen, 0u, 0u, 2u, 3u, GTY_SELECT_CHARACTER), GTY_OK);
        check_equal(gty_screen_copy_logical_lines(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "abcdefghijkl");
        check_true(gty_screen_scroll_view(&terminal.screen, INT64_MAX));
        check_equal(gty_screen_copy_logical_lines(&terminal.screen, NULL, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "abcdefgh");
        char small[4] = "old";
        check_equal(gty_screen_copy_logical_lines(&terminal.screen, &selection, small, sizeof(small), &length), GTY_CAPACITY_EXCEEDED);
        check_equal(small, "old"); check_equal(length, (size_t)12u);
    }
    it("fails logical export on malformed row metadata without changing output") {
        char unchanged[8] = "keep";
        check_equal(selection_feed(&terminal, "abcd"), GTY_OK);
        length = 99u; terminal.screen.row_states[0].wrap_at = terminal.screen.cols + 1u;
        check_equal(gty_screen_copy_logical_lines(&terminal.screen, NULL, unchanged, sizeof(unchanged), &length), GTY_INVALID_DATA);
        check_equal(unchanged, "keep"); check_equal(length, (size_t)99u);
    }

    it("exports the full bounded logical history plus maximum live height") {
        enum { total_rows = GTY_HISTORY_MAX_ROWS + GTY_MAX_SCREEN_ROWS };
        static char all_text[total_rows * 3u];
        gty_terminal_destroy(&terminal);
        check_equal(gty_terminal_init_with_history(gty_heap_allocator(), &terminal, GTY_MAX_SCREEN_ROWS, 1u, GTY_HISTORY_MAX_ROWS), GTY_OK);
        for (unsigned row = 0u; row < total_rows - 1u; ++row)
            check_equal(selection_feed(&terminal, "x\r\n"), GTY_OK);
        check_equal(terminal.screen.history_count, (uint32_t)GTY_HISTORY_MAX_ROWS);
        check_equal(gty_selection_set_logical_unit(&selection, &terminal.screen,
            total_rows - 1u, 0u, 0u, 0u, GTY_SELECT_RECTANGLE), GTY_OK);
        check_equal(gty_screen_copy_logical_selection(&terminal.screen, &selection, NULL, 0u, &length), GTY_CAPACITY_EXCEEDED);
        check_equal(length, (size_t)(total_rows - 1u) * 3u);
        check_equal(gty_screen_copy_logical_selection(&terminal.screen, &selection, all_text, sizeof(all_text), &length), GTY_OK);
        for (unsigned row = 0u; row < total_rows - 1u; ++row) {
            check_equal(all_text[row * 3u], 'x'); check_equal(all_text[row * 3u + 1u], '\r');
            check_equal(all_text[row * 3u + 2u], '\n');
        }
        check_equal(all_text[length], '\0');
    }

    it("handles a word filling all 4096 columns without crossing or allocating an extra row") {
        uint32_t col;
        gty_terminal_destroy(&terminal); check_equal(gty_terminal_init(gty_heap_allocator(), &terminal, 1u, 4096u), GTY_OK);
        for (col = 0u; col < 4096u; ++col) gty_screen_put(&terminal.screen, 'a');
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 0u, 4095u, 0u, 0u, GTY_SELECT_WORD), GTY_OK);
        check_equal(selection.first_col, UINT32_C(0)); check_equal(selection.last_col, UINT32_C(4095));
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_CAPACITY_EXCEEDED);
        check_equal(length, (size_t)4096u);
    }
}
