#include <cleartty/terminal.h>
#include <tinytest.h>
#include <string.h>

static cleartty_status selection_feed(cleartty_terminal *terminal, const char *text) {
    return cleartty_terminal_feed(terminal, (const uint8_t *)text, strlen(text));
}

suite("whole-unit viewport selection") {
    static cleartty_terminal terminal;
    static cleartty_selection selection;
    static char text[128];
    static size_t length;
    before_each() {
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 3u, 32u, 3u), CLEARTTY_OK);
        selection = (cleartty_selection){0}; length = 0u;
    }
    after_each() { cleartty_terminal_destroy(&terminal); }

    it("selects terminal words across style and hyperlink boundaries and reverses whole endpoints") {
        check_equal(selection_feed(&terminal, "one alpha_\x1b[31mbeta2, three"), CLEARTTY_OK);
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 0u, 8u, 0u, 8u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(selection.first_col, UINT32_C(4)); check_equal(selection.last_col, UINT32_C(14));
        check_equal(cleartty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "alpha_beta2");
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 0u, 12u, 0u, 1u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(selection.first_col, UINT32_C(0)); check_equal(selection.last_col, UINT32_C(14));
        check_equal(cleartty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "one alpha_beta2");
        cleartty_screen_reset(&terminal.screen);
        check_equal(selection_feed(&terminal, "\x1b]8;;https://one.test\x1b\\first\x1b]8;;https://two.test\x1b\\second"), CLEARTTY_OK);
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 0u, 2u, 0u, 2u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(selection.first_col, UINT32_C(0)); check_equal(selection.last_col, UINT32_C(10));
    }
    it("treats both halves of Chinese words and punctuation as the same whole glyph span") {
        check_equal(selection_feed(&terminal, "\xe4\xb8\xad\xe6\x96\x87\xef\xbc\x8c\xe6\xb5\x8b\xe8\xaf\x95"), CLEARTTY_OK);
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 0u, 1u, 0u, 1u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(selection.first_col, UINT32_C(0)); check_equal(selection.last_col, UINT32_C(3));
        check_equal(cleartty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "\xe4\xb8\xad\xe6\x96\x87");
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 0u, 5u, 0u, 5u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(selection.first_col, UINT32_C(4)); check_equal(selection.last_col, UINT32_C(5));
        check_equal(cleartty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "\xef\xbc\x8c");
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 0u, 7u, 0u, 7u, CLEARTTY_SELECT_CHARACTER), CLEARTTY_OK);
        check_equal(selection.first_col, UINT32_C(6)); check_equal(selection.last_col, UINT32_C(7));
    }
    it("selects whitespace runs and individual ASCII punctuation without joining adjacent words") {
        check_equal(selection_feed(&terminal, "left \xc2\xa0 right::end"), CLEARTTY_OK);
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 0u, 5u, 0u, 5u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(selection.first_col, UINT32_C(4)); check_equal(selection.last_col, UINT32_C(6));
        check_equal(cleartty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, " \xc2\xa0 ");
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 0u, 12u, 0u, 12u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(selection.first_col, UINT32_C(12)); check_equal(selection.last_col, UINT32_C(12));
    }
    it("extends word units across rows and line units across blank visual rows in either direction") {
        check_equal(selection_feed(&terminal, "first alpha\r\n\r\nlast omega"), CLEARTTY_OK);
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 0u, 8u, 2u, 2u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(selection.first_col, UINT32_C(6)); check_equal(selection.last_col, UINT32_C(3));
        check_equal(cleartty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "alpha\r\n\r\nlast");
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 2u, 2u, 0u, 8u, CLEARTTY_SELECT_LINE), CLEARTTY_OK);
        check_equal(selection.first_row, UINT32_C(0)); check_equal(selection.first_col, UINT32_C(0));
        check_equal(selection.last_row, UINT32_C(2)); check_equal(selection.last_col, UINT32_C(31));
        check_equal(cleartty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "first alpha\r\n\r\nlast omega");
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 1u, 5u, 1u, 5u, CLEARTTY_SELECT_LINE), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(length, (size_t)0u); check_true(selection.active);
    }
    it("uses the visible history or alternate row and never crosses a visual row for one word") {
        check_equal(selection_feed(&terminal, "history_word\r\nsecond\r\nthird\r\nfourth"), CLEARTTY_OK);
        check_true(cleartty_screen_scroll_view(&terminal.screen, 1));
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 0u, 4u, 0u, 4u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "history_word");
        cleartty_screen_buffer_mode(&terminal.screen, 1049u, true); cleartty_screen_set_cursor(&terminal.screen, 0u, 0u);
        check_equal(selection_feed(&terminal, "alternate"), CLEARTTY_OK);
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 0u, 4u, 0u, 4u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "alternate");
    }
    it("orders rectangular columns independently and exports only the box in either direction") {
        check_equal(selection_feed(&terminal, "abcd\r\n1234\r\nWXYZ"), CLEARTTY_OK);
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 2u, 1u, 0u, 2u, CLEARTTY_SELECT_RECTANGLE), CLEARTTY_OK);
        check_true(selection.rectangular);
        check_equal(selection.first_col, UINT32_C(1)); check_equal(selection.last_col, UINT32_C(2));
        check_true(cleartty_selection_contains(&selection, 1u, 1u));
        check_false(cleartty_selection_contains(&selection, 1u, 0u));
        check_false(cleartty_selection_contains(&selection, 1u, 3u));
        check_equal(cleartty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "bc\r\n23\r\nXY");
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 0u, 2u, 2u, 1u, CLEARTTY_SELECT_RECTANGLE), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "bc\r\n23\r\nXY");
    }
    it("includes each intersected wide glyph and original grapheme without widening other rectangle rows") {
        check_equal(selection_feed(&terminal, "A\xe4\xb8\xad" "B\r\ne\xcc\x81" "FGH"), CLEARTTY_OK);
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 0u, 2u, 1u, 2u, CLEARTTY_SELECT_RECTANGLE), CLEARTTY_OK);
        check_equal(selection.first_col, UINT32_C(2));
        check_equal(cleartty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "\xe4\xb8\xad\r\nG");
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 1u, 1u, 0u, 0u, CLEARTTY_SELECT_RECTANGLE), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "A\xe4\xb8\xad\r\ne\xcc\x81" "F");
    }
    it("exports logical history and live rows independently of the current viewport") {
        check_equal(selection_feed(&terminal, "one\r\ntwo\r\nthree\r\nfour\r\nfive"), CLEARTTY_OK);
        check_equal(terminal.screen.history_count, UINT32_C(2));
        check_equal(cleartty_selection_set_logical_unit(&selection, &terminal.screen, 3u, 2u, 1u, 1u, CLEARTTY_SELECT_CHARACTER), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_logical_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "wo\r\nthree\r\nfou");
        uint64_t token = cleartty_screen_logical_row_token(&terminal.screen, 1u);
        check_true(token != 0u);
        check_true(cleartty_screen_scroll_view(&terminal.screen, 2));
        check_equal(cleartty_screen_logical_row_token(&terminal.screen, 1u), token);
        check_equal(cleartty_screen_view_row_token(&terminal.screen, 1u), token);
        check_equal(cleartty_screen_copy_logical_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "wo\r\nthree\r\nfou");
        check_equal(cleartty_selection_set_logical_unit(&selection, &terminal.screen, 4u, 1u, 0u, 2u, CLEARTTY_SELECT_RECTANGLE), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_logical_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "ne\r\nwo\r\nhr\r\nou\r\niv");
        check_null(cleartty_screen_logical_cell(&terminal.screen, 5u, 0u));
        check_equal(cleartty_screen_logical_row_token(&terminal.screen, 5u), UINT64_C(0));
    }
    it("bounds logical rectangles transactionally and trims blank row tails") {
        check_equal(selection_feed(&terminal, "ab  \r\n\r\n1234"), CLEARTTY_OK);
        check_equal(cleartty_selection_set_logical_unit(&selection, &terminal.screen, 0u, 1u, 2u, 3u, CLEARTTY_SELECT_RECTANGLE), CLEARTTY_OK);
        cleartty_selection before = selection;
        check_equal(cleartty_selection_set_logical_unit(&selection, &terminal.screen, 3u, 0u, 0u, 0u, CLEARTTY_SELECT_RECTANGLE), CLEARTTY_INVALID_ARGUMENT);
        check_equal(memcmp(&selection, &before, sizeof(selection)), 0);
        char small[3] = "ok";
        check_equal(cleartty_screen_copy_logical_selection(&terminal.screen, &selection, small, sizeof(small), &length), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(small, "ok"); check_equal(length, (size_t)8u);
        check_equal(cleartty_screen_copy_logical_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "b\r\n\r\n234");
    }

    it("preserves selection and export destination on invalid inputs or insufficient capacity") {
        char small[3] = "ok";
        check_equal(selection_feed(&terminal, "alpha beta"), CLEARTTY_OK);
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 0u, 1u, 0u, 1u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 0u, 1u, 0u, 1u, (cleartty_selection_unit)99), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 3u, 1u, 0u, 1u, CLEARTTY_SELECT_LINE), CLEARTTY_INVALID_ARGUMENT);
        check_equal(selection.first_col, UINT32_C(0)); check_equal(selection.last_col, UINT32_C(4));
        check_equal(cleartty_screen_copy_selection(&terminal.screen, &selection, small, sizeof(small), &length), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(length, (size_t)5u); check_equal(small, "ok");
        check_equal(cleartty_selection_set_unit(NULL, &terminal.screen, 0u, 1u, 0u, 1u, CLEARTTY_SELECT_WORD), CLEARTTY_INVALID_ARGUMENT);
    }
    it("copies logical soft lines without wide padding while keeping explicit breaks and grid export distinct") {
        const char expected[] = "abcdefg\xe4\xb8\xad" "e\xcc\x81X\r\nhard";
        cleartty_terminal_destroy(&terminal); check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 3u, 8u), CLEARTTY_OK);
        check_equal(selection_feed(&terminal, "abcdefg\xe4\xb8\xad" "e\xcc\x81X\r\nhard"), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_logical_lines(&terminal.screen, NULL, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, expected);
        check_equal(cleartty_screen_copy_text(&terminal.screen, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "abcdefg\r\n\xe4\xb8\xad" "e\xcc\x81X\r\nhard");
        check_equal(cleartty_selection_set_logical_unit(&selection, &terminal.screen, 0u, 5u, 1u, 3u, CLEARTTY_SELECT_CHARACTER), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_logical_lines(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "fg\xe4\xb8\xad" "e\xcc\x81X");
    }
    it("retains printable soft-wrap spaces but keeps rectangles as trimmed independent rows") {
        cleartty_terminal_destroy(&terminal); check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 3u, 4u), CLEARTTY_OK);
        check_equal(selection_feed(&terminal, "ab  cd\r\nE "), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_logical_lines(&terminal.screen, NULL, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "ab  cd\r\nE");
        check_equal(cleartty_selection_set_logical_unit(&selection, &terminal.screen, 0u, 0u, 1u, 3u, CLEARTTY_SELECT_RECTANGLE), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_logical_lines(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "ab\r\ncd");
    }
    it("limits default logical copy to the viewport while explicit retained ranges include hidden continuations") {
        cleartty_terminal_destroy(&terminal); check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 2u, 4u, 3u), CLEARTTY_OK);
        check_equal(selection_feed(&terminal, "abcdefghijkl"), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_logical_lines(&terminal.screen, NULL, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "efghijkl");
        check_equal(cleartty_selection_set_logical_unit(&selection, &terminal.screen, 0u, 0u, 2u, 3u, CLEARTTY_SELECT_CHARACTER), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_logical_lines(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "abcdefghijkl");
        check_true(cleartty_screen_scroll_view(&terminal.screen, INT64_MAX));
        check_equal(cleartty_screen_copy_logical_lines(&terminal.screen, NULL, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "abcdefgh");
        char small[4] = "old";
        check_equal(cleartty_screen_copy_logical_lines(&terminal.screen, &selection, small, sizeof(small), &length), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(small, "old"); check_equal(length, (size_t)12u);
    }
    it("fails logical export on malformed row metadata without changing output") {
        char unchanged[8] = "keep";
        check_equal(selection_feed(&terminal, "abcd"), CLEARTTY_OK);
        length = 99u; terminal.screen.row_states[0].wrap_at = terminal.screen.cols + 1u;
        check_equal(cleartty_screen_copy_logical_lines(&terminal.screen, NULL, unchanged, sizeof(unchanged), &length), CLEARTTY_INVALID_DATA);
        check_equal(unchanged, "keep"); check_equal(length, (size_t)99u);
    }

    it("exports the full bounded logical history plus maximum live height") {
        enum { total_rows = CLEARTTY_HISTORY_MAX_ROWS + CLEARTTY_MAX_SCREEN_ROWS };
        static char all_text[total_rows * 3u];
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, CLEARTTY_MAX_SCREEN_ROWS, 1u, CLEARTTY_HISTORY_MAX_ROWS), CLEARTTY_OK);
        for (unsigned row = 0u; row < total_rows - 1u; ++row)
            check_equal(selection_feed(&terminal, "x\r\n"), CLEARTTY_OK);
        check_equal(terminal.screen.history_count, (uint32_t)CLEARTTY_HISTORY_MAX_ROWS);
        check_equal(cleartty_selection_set_logical_unit(&selection, &terminal.screen,
            total_rows - 1u, 0u, 0u, 0u, CLEARTTY_SELECT_RECTANGLE), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_logical_selection(&terminal.screen, &selection, NULL, 0u, &length), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(length, (size_t)(total_rows - 1u) * 3u);
        check_equal(cleartty_screen_copy_logical_selection(&terminal.screen, &selection, all_text, sizeof(all_text), &length), CLEARTTY_OK);
        for (unsigned row = 0u; row < total_rows - 1u; ++row) {
            check_equal(all_text[row * 3u], 'x'); check_equal(all_text[row * 3u + 1u], '\r');
            check_equal(all_text[row * 3u + 2u], '\n');
        }
        check_equal(all_text[length], '\0');
    }

    it("handles a word filling all 4096 columns without crossing or allocating an extra row") {
        uint32_t col;
        cleartty_terminal_destroy(&terminal); check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 1u, 4096u), CLEARTTY_OK);
        for (col = 0u; col < 4096u; ++col) cleartty_screen_put(&terminal.screen, 'a');
        check_equal(cleartty_selection_set_unit(&selection, &terminal.screen, 0u, 4095u, 0u, 0u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(selection.first_col, UINT32_C(0)); check_equal(selection.last_col, UINT32_C(4095));
        check_equal(cleartty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(length, (size_t)4096u);
    }
}
