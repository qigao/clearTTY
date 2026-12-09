#include <cleartty/terminal.h>
#include <tinytest.h>
#include <string.h>

static cleartty_status tabs_feed(cleartty_terminal *terminal, const char *text) {
    size_t index;
    for (index = 0u; text[index] != '\0'; ++index) {
        cleartty_status status = cleartty_terminal_feed(terminal, (const uint8_t *)text + index, 1u);
        if (status != CLEARTTY_OK) return status;
    }
    return CLEARTTY_OK;
}

suite("VT tab stops and soft reset") {
    static cleartty_terminal terminal;
    static cleartty_screen narrow, expanded;

    before_each() { check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 3u, 25u, 4u), CLEARTTY_OK); }
    after_each() {
        cleartty_screen_destroy(&expanded);
        cleartty_screen_destroy(&narrow);
        cleartty_terminal_destroy(&terminal);
    }

    it("HT and CHT use default stops while CBT walks strictly previous stops") {
        check_equal(tabs_feed(&terminal, "\t"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(8));
        check_equal(tabs_feed(&terminal, "\x1b[I"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(16));
        check_equal(tabs_feed(&terminal, "\x1b[0I"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(24));
        check_equal(tabs_feed(&terminal, "\x1b[2Z"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(8));
        check_equal(tabs_feed(&terminal, "\x1b[0Z\x1b[Z"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(0));
    }

    it("HTS creates stops and TBC clears current or every stop") {
        check_equal(tabs_feed(&terminal, "\x1b[3g\x1b[5G\x1bH\x1b[13G\x1bH\r\t"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(4));
        check_equal(tabs_feed(&terminal, "\x1b[g\r\t"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(12));
        check_equal(tabs_feed(&terminal, "\x1b[0g\r\t"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(24));
        check_equal(tabs_feed(&terminal, "\x1b[Z"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(0));
    }

    it("repeat counts clamp at edges without wrapping, edits or damage") {
        uint64_t generation;
        uint32_t row;
        check_equal(tabs_feed(&terminal, "kept\x1b[2;7H"), CLEARTTY_OK);
        for (row = 0u; row < terminal.screen.rows; ++row)
            cleartty_screen_clear_row_dirty(&terminal.screen, row);
        generation = terminal.screen.generation;
        check_equal(tabs_feed(&terminal, "\x1b[4294967295I\t"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(24));
        check_equal(tabs_feed(&terminal, "\x1b[4294967295Z"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(0));
        check_equal(terminal.screen.cursor_row, UINT32_C(1));
        check_equal(terminal.screen.history_count, UINT32_C(0));
        check_equal(terminal.screen.generation, generation);
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'k');
        for (row = 0u; row < terminal.screen.rows; ++row)
            check_false(cleartty_screen_row_dirty(&terminal.screen, row));
    }

    it("tab movement cancels pending wrap and can land on a wide continuation") {
        check_equal(tabs_feed(&terminal, "\x1b[8G\xe4\xb8\xad\r\tX"), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 7u)->codepoint, (uint32_t)' ');
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 8u)->codepoint, (uint32_t)'X');
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 8u)->width, (uint8_t)1u);
        check_equal(tabs_feed(&terminal, "\x1b[25GQ\tR"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_row, UINT32_C(0));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 24u)->codepoint, (uint32_t)'R');
        check_equal(tabs_feed(&terminal, "\x1b[Z"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(16));
    }

    it("one-column screens safely clamp forward and backward tabs") {
        check_equal(cleartty_screen_init(cleartty_heap_allocator(), &narrow, 1u, 1u), CLEARTTY_OK);
        cleartty_screen_put(&narrow, 'A');
        cleartty_screen_set_tab(&narrow);
        cleartty_screen_clear_tabs(&narrow, 0u);
        cleartty_screen_tabs(&narrow, UINT32_MAX, false);
        cleartty_screen_tabs(&narrow, UINT32_MAX, true);
        check_equal(narrow.cursor_col, UINT32_C(0));
        check_equal(narrow.cursor_row, UINT32_C(0));
        check_equal(cleartty_screen_cell(&narrow, 0u, 0u)->codepoint, (uint32_t)'A');
    }

    it("tab stops are shared across buffers and are not restored with saved cursors") {
        check_equal(tabs_feed(&terminal, "\x1b" "7\x1b[?47h\x1b[3g\x1b[6G\x1bH\x1b[?47l"
            "\x1b" "8\t"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(5));
        check_false(terminal.screen.alternate_active);
    }

    it("resize retains hidden custom stops and clear-all applies to future widths") {
        check_equal(tabs_feed(&terminal, "\x1b[3g\x1b[21G\x1bH"), CLEARTTY_OK);
        check_equal(cleartty_screen_init(cleartty_heap_allocator(), &narrow, 3u, 9u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &narrow), CLEARTTY_OK);
        check_equal(cleartty_screen_init(cleartty_heap_allocator(), &expanded, 3u, 33u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&narrow, &expanded), CLEARTTY_OK);
        cleartty_screen_carriage_return(&expanded);
        cleartty_screen_tab(&expanded);
        check_equal(expanded.cursor_col, UINT32_C(20));
        cleartty_screen_tab(&expanded);
        check_equal(expanded.cursor_col, UINT32_C(32));
        cleartty_screen_clear_tabs(&narrow, 3u);
        check_equal(cleartty_screen_copy_resized(&narrow, &expanded), CLEARTTY_OK);
        cleartty_screen_carriage_return(&expanded);
        cleartty_screen_tab(&expanded);
        check_equal(expanded.cursor_col, UINT32_C(32));
    }

    it("unsupported and malformed tab controls are consumed without changing stops or cursor") {
        check_equal(tabs_feed(&terminal,
            "\x1b[3;0g\x1b[?3g\x1b[3:g\x1b[4294967296g\x1b[1g"
            "\x1b[2;1I\x1b[1:2Z\x1b[?I\x1b[!I\x1b[1$I\x1b[4294967296I"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(0));
        check_equal(tabs_feed(&terminal, "\t"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(8));
    }

    it("custom stops cross bit-word boundaries up to the maximum column") {
        check_equal(cleartty_screen_init(cleartty_heap_allocator(), &expanded, 1u, CLEARTTY_MAX_SCREEN_COLS), CLEARTTY_OK);
        cleartty_screen_clear_tabs(&expanded, 3u);
        cleartty_screen_set_cursor(&expanded, 0u, 64u);
        cleartty_screen_set_tab(&expanded);
        cleartty_screen_set_cursor(&expanded, 0u, 4095u);
        cleartty_screen_set_tab(&expanded);
        cleartty_screen_carriage_return(&expanded);
        cleartty_screen_tab(&expanded);
        check_equal(expanded.cursor_col, UINT32_C(64));
        cleartty_screen_tab(&expanded);
        check_equal(expanded.cursor_col, UINT32_C(4095));
        cleartty_screen_clear_tabs(&expanded, 0u);
        cleartty_screen_tabs(&expanded, 1u, true);
        check_equal(expanded.cursor_col, UINT32_C(64));
        cleartty_screen_tabs(&expanded, UINT32_MAX, false);
        check_equal(expanded.cursor_col, UINT32_C(4095));
    }

    it("DECSTR resets supported modes, rendition and graphic sets without moving the cursor") {
        uint32_t slot;
        check_equal(tabs_feed(&terminal,
            "\x1b[2;3r\x1b[?6h\x1b[4h\x1b[?1;66;2004h\x1b[?7;25l"
            "\x1b[1;7;31;44m\x1b(0\x1b*0\x1bN\x1b[2;6H\x1b[!p"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_row, UINT32_C(2));
        check_equal(terminal.screen.cursor_col, UINT32_C(5));
        check_equal(terminal.screen.scroll_top, UINT32_C(0));
        check_equal(terminal.screen.scroll_bottom, UINT32_C(2));
        check_false(terminal.screen.origin_mode);
        check_false(terminal.screen.insert_mode);
        check_true(terminal.screen.auto_wrap);
        check_true(terminal.screen.cursor_visible);
        check_false(terminal.screen.input_modes.application_cursor);
        check_false(terminal.screen.input_modes.application_keypad);
        check_true(terminal.screen.input_modes.bracketed_paste);
        for (slot = 0u; slot < CLEARTTY_CHARSET_SLOTS; ++slot)
            check_equal(terminal.screen.charsets.sets[slot], (uint8_t)CLEARTTY_CHARSET_ASCII);
        check_equal(terminal.screen.charsets.gl, (uint8_t)0u);
        check_equal(tabs_feed(&terminal, "q"), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&terminal.screen, 2u, 5u)->codepoint, (uint32_t)'q');
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, cleartty_screen_cell(&terminal.screen, 2u, 5u)), UINT32_C(0xffffffff));
        check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, cleartty_screen_cell(&terminal.screen, 2u, 5u)), UINT32_C(0x000000ff));
        check_equal(cleartty_screen_cell(&terminal.screen, 2u, 5u)->attrs, (uint16_t)0u);
        check_equal(terminal.screen.charsets.single_shift, (uint8_t)CLEARTTY_CHARSET_NO_SINGLE_SHIFT);
    }

    it("DECSTR preserves history view, both grids, custom tabs and content generation") {
        uint64_t generation;
        uint32_t history, offset;
        cleartty_cell cells[75];
        check_equal(tabs_feed(&terminal, "old\r\nA\r\nB\r\nC\x1b[3g\x1b[6G\x1bH"
            "\x1b[?47h\x1b[Halt\x1b[?47l"), CLEARTTY_OK);
        check_true(cleartty_screen_scroll_view(&terminal.screen, INT64_MAX));
        memcpy(cells, terminal.screen.cells, sizeof(cells));
        generation = terminal.screen.generation;
        history = terminal.screen.history_count;
        offset = terminal.screen.view_offset;
        check_equal(tabs_feed(&terminal, "\x1b[!p"), CLEARTTY_OK);
        check_equal(terminal.screen.cells, cells, sizeof(cells));
        check_equal(terminal.screen.generation, generation);
        check_equal(terminal.screen.history_count, history);
        check_equal(terminal.screen.view_offset, offset);
        check_equal(tabs_feed(&terminal, "\r\t"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(5));
        check_equal(tabs_feed(&terminal, "\x1b[?47h"), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'a');
    }

    it("soft reset in alternate preserves primary saved state and resets only active saved cursor") {
        check_equal(tabs_feed(&terminal, "\x1b[2;4H\x1b[31m\x1b[?1049h\x1b[3;9H"
            "\x1b" "7\x1b[!p"), CLEARTTY_OK);
        check_true(terminal.screen.alternate_active);
        check_equal(terminal.screen.cursor_row, UINT32_C(2));
        check_equal(terminal.screen.cursor_col, UINT32_C(8));
        check_equal(tabs_feed(&terminal, "\x1b" "8"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_row, UINT32_C(0));
        check_equal(terminal.screen.cursor_col, UINT32_C(0));
        check_equal(tabs_feed(&terminal, "\x1b[?1049lX"), CLEARTTY_OK);
        check_false(terminal.screen.alternate_active);
        check_equal(cleartty_screen_cell(&terminal.screen, 1u, 3u)->codepoint, (uint32_t)'X');
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, cleartty_screen_cell(&terminal.screen, 1u, 3u)), UINT32_C(0xcd3131ff));
    }

    it("DECSTR cancels delayed wrap while RIS also clears content, modes and custom stops") {
        check_equal(tabs_feed(&terminal, "\x1b[3g\x1b[25GQ\x1b[!pR"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_row, UINT32_C(0));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 24u)->codepoint, (uint32_t)'R');
        check_equal(tabs_feed(&terminal, "\x1b[?2004h\x1b[?47h\x1b" "c\t"), CLEARTTY_OK);
        check_false(terminal.screen.alternate_active);
        check_false(terminal.screen.input_modes.bracketed_paste);
        check_equal(terminal.screen.cursor_col, UINT32_C(8));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 24u)->codepoint, (uint32_t)' ');
    }

    it("unsupported reset variants and canceled intermediates cannot trigger a reset") {
        check_equal(tabs_feed(&terminal, "\x1b[?1h\x1b[2;5H"
            "\x1b[0!p\x1b[? !p\x1b[!!p\x1b[!0p\x1b[!;p\x1b[!A"
            "\x1b[!\x18p\x1b[!\x1b[1C"), CLEARTTY_OK);
        check_true(terminal.screen.input_modes.application_cursor);
        check_equal(terminal.screen.cursor_row, UINT32_C(1));
        check_equal(terminal.screen.cursor_col, UINT32_C(6));
        check_equal(cleartty_screen_cell(&terminal.screen, 1u, 4u)->codepoint, (uint32_t)'p');
        check_equal(tabs_feed(&terminal, "\x1b[!\rp"), CLEARTTY_OK);
        check_false(terminal.screen.input_modes.application_cursor);
        check_equal(terminal.screen.cursor_row, UINT32_C(1));
        check_equal(terminal.screen.cursor_col, UINT32_C(0));
    }
}
