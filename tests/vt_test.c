#include <cleartty/terminal.h>
#include <tinytest.h>

#include <string.h>

suite("VT core") {
    static gty_terminal terminal;

    before_each() { check_equal(gty_terminal_init(gty_heap_allocator(), &terminal, 2u, 8u), GTY_OK); }
    after_each() { gty_terminal_destroy(&terminal); }

    it("fails malformed UTF-8 without emitting replacement text") {
        static const uint8_t sequences[][4] = {
            {0xc0u, 0x80u, 0u, 0u}, {0xe0u, 0x80u, 0x80u, 0u},
            {0xedu, 0xa0u, 0x80u, 0u}, {0xf4u, 0x90u, 0x80u, 0x80u},
            {0xf5u, 0x80u, 0x80u, 0x80u}, {0xe2u, 'A', 0u, 0u}
        };
        static const size_t lengths[] = {2u, 3u, 3u, 4u, 4u, 2u};
        for (size_t i = 0u; i < sizeof(lengths) / sizeof(*lengths); ++i) {
            if (i != 0u) {
                gty_terminal_destroy(&terminal);
                check_equal(gty_terminal_init(gty_heap_allocator(), &terminal, 2u, 8u), GTY_OK);
            }
            check_equal(gty_terminal_feed(&terminal, sequences[i], lengths[i]), GTY_INVALID_DATA);
            check_equal(gty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)' ');
            check_equal(terminal.screen.cursor_col, (uint32_t)0u);
        }
    }

    it("fails an impossible UTF-8 prefix without waiting for another read") {
        static const uint8_t first[] = {0xf4u}, invalid[] = {0x90u};
        check_equal(gty_terminal_feed(&terminal, first, sizeof(first)), GTY_OK);
        check_equal(gty_terminal_feed(&terminal, invalid, sizeof(invalid)), GTY_INVALID_DATA);
        check_equal(terminal.screen.cursor_col, (uint32_t)0u);
    }

    for (unsigned split = 0u; split < 2u; ++split) {
    for (unsigned control = 0x80u; control <= 0x9fu; ++control) {
    it("rejects UTF-8 C1 control U+%04X before printing it, split=%u", control, split) {
        const uint8_t bytes[] = {'A', 0xc2u, (uint8_t)control, 'B'};
        if (split != 0u) {
            check_equal(gty_terminal_feed(&terminal, bytes, 2u), GTY_OK);
            check_equal(gty_terminal_feed(&terminal, bytes + 2u, sizeof(bytes) - 2u), GTY_INVALID_DATA);
        } else {
            check_equal(gty_terminal_feed(&terminal, bytes, sizeof(bytes)), GTY_INVALID_DATA);
        }
        check_equal(gty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'A');
        check_equal(gty_screen_cell(&terminal.screen, 0u, 1u)->codepoint, (uint32_t)' ');
        check_equal(terminal.screen.cursor_row, UINT32_C(0));
        check_equal(terminal.screen.cursor_col, UINT32_C(1));
        check_equal(terminal.screen.row_states[0].used, UINT32_C(1));
    }
    }
    }

    it("keeps C0 and DEL handling and accepts text immediately above the C1 range") {
        const char *text = "A\x7f\xc2\xa0\r\nB";
        check_equal(gty_terminal_feed(&terminal, (const uint8_t *)text, strlen(text)), GTY_OK);
        check_equal(gty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'A');
        check_equal(gty_screen_cell(&terminal.screen, 0u, 1u)->codepoint, UINT32_C(0xa0));
        check_equal(gty_screen_cell(&terminal.screen, 1u, 0u)->codepoint, (uint32_t)'B');
        check_equal(terminal.screen.cursor_row, UINT32_C(1));
        check_equal(terminal.screen.cursor_col, UINT32_C(1));
    }

    it("normalizes reversed selection endpoints and copies only selected text") {
        const char *text = "abcdef\r\nXYZ";
        gty_selection selection = {0};
        char copied[32] = "unchanged";
        size_t length = 0u;
        uint64_t generation;
        check_equal(gty_terminal_feed(&terminal, (const uint8_t *)text, strlen(text)), GTY_OK);
        generation = terminal.screen.generation;
        check_equal(gty_selection_set(&selection, &terminal.screen, 1u, 1u, 0u, 3u), GTY_OK);
        check_true(gty_selection_contains(&selection, 0u, 3u));
        check_false(gty_selection_contains(&selection, 0u, 2u));
        check_true(gty_selection_contains(&selection, 1u, 1u));
        check_false(gty_selection_contains(&selection, 1u, 2u));
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection, copied, 3u, &length),
                    GTY_CAPACITY_EXCEEDED);
        check_equal(length, (size_t)7u);
        check_equal(copied, "unchanged");
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection,
                                               copied, sizeof(copied), &length), GTY_OK);
        check_equal(copied, "def\r\nXY");
        check_equal(terminal.screen.generation, generation);
        check_true(gty_screen_row_dirty(&terminal.screen, 0u));
        check_equal(gty_selection_set(&selection, &terminal.screen, 2u, 0u, 0u, 0u),
                    GTY_INVALID_ARGUMENT);
        check_equal(selection.first_col, UINT32_C(3));
    }

    it("selects a complete Chinese glyph when either endpoint hits its trailing half") {
        gty_selection selection = {0};
        char copied[32];
        size_t length;
        gty_screen_put(&terminal.screen, 'A');
        gty_screen_put(&terminal.screen, 0x4e2du);
        gty_screen_put(&terminal.screen, 'B');
        check_equal(gty_selection_set(&selection, &terminal.screen, 0u, 2u, 0u, 2u), GTY_OK);
        check_equal(selection.first_col, UINT32_C(1));
        check_equal(selection.last_col, UINT32_C(2));
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection,
                                               copied, sizeof(copied), &length), GTY_OK);
        check_equal(copied, "\xe4\xb8\xad");
        check_equal(length, (size_t)3u);
        check_equal(gty_selection_set(&selection, &terminal.screen, 0u, 3u, 0u, 1u), GTY_OK);
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection,
                                               copied, sizeof(copied), &length), GTY_OK);
        check_equal(copied, "\xe4\xb8\xad" "B");
    }

    it("keeps selected empty-row breaks and trims trailing spaces without changing columns") {
        gty_selection selection = {0};
        char copied[32];
        size_t length;
        gty_screen_put(&terminal.screen, 'A');
        check_equal(gty_selection_set(&selection, &terminal.screen, 0u, 0u, 1u, 7u), GTY_OK);
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection,
                                               copied, sizeof(copied), &length), GTY_OK);
        check_equal(copied, "A\r\n");
        selection.active = false;
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection,
                                               copied, sizeof(copied), &length), GTY_INVALID_ARGUMENT);
    }

    it("reserves both Chinese cells and clears the complete glyph on overwrite") {
        gty_screen_put(&terminal.screen, 'A');
        gty_screen_put(&terminal.screen, 0x4e2du);
        gty_screen_put(&terminal.screen, 'B');
        check_equal(terminal.screen.cursor_col, UINT32_C(4));
        check_equal(gty_screen_cell(&terminal.screen, 0u, 1u)->width, (uint8_t)2u);
        check_equal((uint8_t)gty_cell_is_continuation(gty_screen_cell(&terminal.screen, 0u, 2u)), (uint8_t)1u);
        gty_screen_set_cursor(&terminal.screen, 0u, 2u);
        gty_screen_put(&terminal.screen, 'X');
        check_equal(gty_screen_cell(&terminal.screen, 0u, 1u)->codepoint, (uint32_t)' ');
        check_equal(gty_screen_cell(&terminal.screen, 0u, 2u)->codepoint, (uint32_t)'X');
        check_equal((uint8_t)gty_cell_is_continuation(gty_screen_cell(&terminal.screen, 0u, 2u)), (uint8_t)0u);
        gty_screen_set_cursor(&terminal.screen, 0u, 7u);
        gty_screen_put(&terminal.screen, 0x6587u);
        check_equal(terminal.screen.cursor_row, UINT32_C(1));
        check_equal(terminal.screen.cursor_col, UINT32_C(2));
        check_equal(gty_screen_cell(&terminal.screen, 1u, 0u)->codepoint, UINT32_C(0x6587));
        gty_screen_set_cursor(&terminal.screen, 1u, 1u);
        gty_screen_erase_line(&terminal.screen, 0u);
        check_equal(gty_screen_cell(&terminal.screen, 1u, 0u)->codepoint, (uint32_t)' ');
        check_equal((uint8_t)gty_cell_is_continuation(gty_screen_cell(&terminal.screen, 1u, 1u)), (uint8_t)0u);
    }

    it("exports each wide scalar once and leaves no partial pair after erase") {
        char text[32];
        size_t length;
        gty_screen_put(&terminal.screen, 0x4e2du);
        gty_screen_put(&terminal.screen, 0x6587u);
        check_equal(gty_screen_copy_text(&terminal.screen, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "\xe4\xb8\xad\xe6\x96\x87");
        check_equal(length, (size_t)6u);
        gty_screen_set_cursor(&terminal.screen, 0u, 1u);
        gty_screen_erase_line(&terminal.screen, 1u);
        check_equal(gty_screen_cell(&terminal.screen, 0u, 0u)->width, (uint8_t)1u);
        check_equal((uint8_t)gty_cell_is_continuation(gty_screen_cell(&terminal.screen, 0u, 1u)), (uint8_t)0u);
        check_equal(gty_screen_cell(&terminal.screen, 0u, 2u)->codepoint, UINT32_C(0x6587));
        gty_terminal_destroy(&terminal);
        check_equal(gty_terminal_init(gty_heap_allocator(), &terminal, 1u, 1u), GTY_OK);
        check_equal(gty_screen_put(&terminal.screen, 0x4e2du), GTY_CAPACITY_EXCEEDED);
        check_equal(gty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)' ');
    }

    it("exports UTF-8 viewport text without clearing damage or partial writes") {
        char bytes[32] = "unchanged";
        size_t length = 0u;
        const char *text = " A\xe2\x82\xac\r\nB  ";
        uint64_t generation;
        check_equal(gty_terminal_feed(&terminal, (const uint8_t *)text, strlen(text)), GTY_OK);
        generation = terminal.screen.generation;
        check_equal(gty_screen_copy_text(&terminal.screen, bytes, 3u, &length), GTY_CAPACITY_EXCEEDED);
        check_equal(length, (size_t)8u);
        check_equal(bytes, "unchanged");
        check_equal(gty_screen_copy_text(&terminal.screen, bytes, sizeof(bytes), &length), GTY_OK);
        check_equal(bytes, " A\xe2\x82\xac\r\nB");
        check_equal(terminal.screen.generation, generation);
        check_true(gty_screen_row_dirty(&terminal.screen, 0u));
        check_true(gty_screen_row_dirty(&terminal.screen, 1u));
        gty_screen_reset(&terminal.screen);
        check_equal(gty_screen_copy_text(&terminal.screen, bytes, sizeof(bytes), &length), GTY_OK);
        check_equal(length, (size_t)0u);
        check_equal(bytes, "");
    }

    it("parses text, cursor motion and SGR incrementally") {
        const char *text = "abc\x1b[31mR\x1b[2;2HX";
        check_equal(gty_terminal_feed(&terminal, (const uint8_t *)text, strlen(text)), GTY_OK);
        check_equal(gty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'a');
        check_equal(gty_cell_foreground(&terminal.screen.dynamic_colors, gty_screen_cell(&terminal.screen, 0u, 3u)), UINT32_C(0xcd3131ff));
        check_equal(gty_screen_cell(&terminal.screen, 1u, 1u)->codepoint, (uint32_t)'X');
    }

    it("scrolls at the bottom while retaining the newest rows") {
        const char *text = "one\r\ntwo\r\nx";
        check_equal(gty_terminal_feed(&terminal, (const uint8_t *)text, strlen(text)), GTY_OK);
        check_equal(gty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'t');
        check_equal(gty_screen_cell(&terminal.screen, 0u, 2u)->codepoint, (uint32_t)'o');
        check_equal(gty_screen_cell(&terminal.screen, 1u, 0u)->codepoint, (uint32_t)'x');
    }

    it("decodes UTF-8 split across feed calls") {
        const uint8_t first[] = {UINT8_C(0xe2), UINT8_C(0x82)};
        const uint8_t last[] = {UINT8_C(0xac)};
        check_equal(gty_terminal_feed(&terminal, first, sizeof(first)), GTY_OK);
        check_equal(gty_terminal_feed(&terminal, last, sizeof(last)), GTY_OK);
        check_equal(gty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, UINT32_C(0x20ac));
    }

    it("consumes split OSC and DCS strings without printing their payloads") {
        const char *first = "A\x1b]0;window title\x1b";
        const char *last = "\\B\x1bPignored\x1b\\C\x1b]2;title\x07";
        check_equal(gty_terminal_feed(&terminal, (const uint8_t *)first,
                                      strlen(first)), GTY_OK);
        check_equal(gty_terminal_feed(&terminal, (const uint8_t *)last,
                                      strlen(last)), GTY_OK);
        check_equal(gty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'A');
        check_equal(gty_screen_cell(&terminal.screen, 0u, 1u)->codepoint, (uint32_t)'B');
        check_equal(gty_screen_cell(&terminal.screen, 0u, 2u)->codepoint, (uint32_t)'C');
        check_equal(gty_screen_cell(&terminal.screen, 0u, 3u)->codepoint, (uint32_t)' ');
    }

    it("tracks cursor visibility without treating private modes as cursor motion") {
        const char *text = "\x1b[?25l";
        check_equal(gty_terminal_feed(&terminal, (const uint8_t *)text, strlen(text)), GTY_OK);
        check_false(terminal.screen.cursor_visible);
        text = "\x1b[?25h";
        check_equal(gty_terminal_feed(&terminal, (const uint8_t *)text, strlen(text)), GTY_OK);
        check_true(terminal.screen.cursor_visible);
    }

    it("erases safely while the cursor has a pending right-margin wrap") {
        const char *text = "\x1b[2;1H12345678\x1b[1K\x1b[1J";
        size_t index;
        check_equal(gty_terminal_feed(&terminal, (const uint8_t *)text, strlen(text)), GTY_OK);
        for (index = 0u; index < 16u; ++index)
            check_equal(terminal.screen.cells[index].codepoint, (uint32_t)' ');
    }
}
