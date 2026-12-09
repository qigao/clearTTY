#include <cleartty/terminal.h>
#include <cleartty/hyperlink.h>
#include <tinytest.h>
#include <string.h>

static cleartty_status reflow_feed(cleartty_terminal *terminal, const char *text) {
    return cleartty_terminal_feed(terminal, (const uint8_t *)text, strlen(text));
}

static bool reflow_text(const cleartty_screen *screen, const char *expected) {
    char text[512]; size_t length;
    return cleartty_screen_copy_text(screen, text, sizeof(text), &length) == CLEARTTY_OK && strcmp(text, expected) == 0;
}

static bool reflow_pairs(const cleartty_screen *screen) {
    uint32_t row, col;
    for (row = 0u; row < screen->rows; ++row)
        for (col = 0u; col < screen->cols; ++col) {
            const cleartty_cell *cell = cleartty_screen_cell(screen, row, col);
            if (cleartty_cell_is_continuation(cell) && (col == 0u || cleartty_screen_cell(screen, row, col - 1u)->width != 2u))
                return false;
            if (cell->width == 2u && (col + 1u == screen->cols || (uint8_t)cleartty_cell_is_continuation(cleartty_screen_cell(screen, row, col + 1u)) == 0u))
                return false;
        }
    return true;
}

suite("bounded primary resize reflow") {
    static cleartty_terminal terminal;
    static cleartty_screen narrow, wide;
    before_each() {
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 4u, 8u, 32u), CLEARTTY_OK);
    }
    after_each() {
        cleartty_screen_destroy(&wide); cleartty_screen_destroy(&narrow);
        cleartty_terminal_destroy(&terminal);
    }

    it("retains session colors and initial cursor policy through width and height reflow including padding") {
        terminal.screen.colors.foreground = UINT32_C(0x89abcdff);
        terminal.screen.colors.background = UINT32_C(0x123456ff);
        terminal.screen.initial_cursor_style = CLEARTTY_CURSOR_BLINK_BAR;
        terminal.screen.colors.palette.color1 = UINT32_C(0x102030ff);
        cleartty_screen_reset(&terminal.screen);
        check_equal(reflow_feed(&terminal, "abcdefghijklmnopqrstuvwxy"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, 5u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 2u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &wide), CLEARTTY_OK);
        const cleartty_screen *copies[] = {&narrow, &wide};
        for (size_t i = 0u; i < 2u; ++i) {
            const cleartty_screen *copy = copies[i];
            check_equal(copy->colors.background, terminal.screen.colors.background);
            check_equal(copy->colors.palette.color1, UINT32_C(0x102030ff));
            check_equal(copy->initial_cursor_style, CLEARTTY_CURSOR_BLINK_BAR);
            for (uint32_t row = 0u; row < copy->history_count + copy->rows; ++row) {
                for (uint32_t col = 0u; col < copy->cols; ++col) {
                    const cleartty_cell *cell = cleartty_screen_logical_cell(copy, row, col);
                    check_equal(cleartty_cell_foreground(&copy->dynamic_colors,cell), terminal.screen.colors.foreground);
                    check_equal(cleartty_cell_background(&copy->dynamic_colors,cell), terminal.screen.colors.background);
                }
            }
        }
    }

    it("moves displaced whole rows into history and keeps them browsable after height growth") {
        check_equal(reflow_feed(&terminal, "A\r\nB\r\nC\r\nD"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 2u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_true(reflow_text(&narrow, "C\r\nD"));
        check_equal(narrow.history_count, UINT32_C(2));
        check_equal(narrow.cursor_row, UINT32_C(1)); check_equal(narrow.cursor_col, UINT32_C(1));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&narrow, &wide), CLEARTTY_OK);
        check_true(reflow_text(&wide, "C\r\nD"));
        check_equal(wide.history_count, UINT32_C(2));
        check_equal(wide.cursor_row, UINT32_C(1)); check_equal(wide.cursor_col, UINT32_C(1));
        check_true(cleartty_screen_scroll_view(&wide, 2));
        check_true(reflow_text(&wide, "A\r\nB\r\nC\r\nD"));
        check_true(reflow_text(&terminal.screen, "A\r\nB\r\nC\r\nD"));
    }

    it("removes lower padding before scrolling and keeps top-aligned grids top-aligned when growing") {
        check_equal(reflow_feed(&terminal, "A\r\nB\r\nC\r\nD\r\nE\x1b[2;1H\x1b[J\x1b[H"), CLEARTTY_OK);
        check_equal(terminal.screen.history_count, UINT32_C(1));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 2u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_true(reflow_text(&narrow, "B"));
        check_equal(narrow.history_count, UINT32_C(1)); check_equal(narrow.cursor_row, UINT32_C(0));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 6u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&narrow, &wide), CLEARTTY_OK);
        check_true(reflow_text(&wide, "B"));
        check_equal(wide.history_count, UINT32_C(1)); check_equal(wide.cursor_row, UINT32_C(0));
        check_equal(wide.row_states[5].used, UINT32_C(0));
        check_equal(cleartty_screen_cell(&wide, 5u, 7u)->width, (uint8_t)1u);
    }

    it("keeps only admitted older rows with limited or disabled height-resize history") {
        uint32_t capacity;
        check_equal(reflow_feed(&terminal, "A\r\nB\r\nC\r\nD"), CLEARTTY_OK);
        for (capacity = 0u; capacity <= 1u; ++capacity) {
            check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 1u, 8u, capacity), CLEARTTY_OK);
            check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
            check_true(reflow_text(&narrow, "D")); check_equal(narrow.history_count, capacity);
            check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 8u, 32u), CLEARTTY_OK);
            check_equal(cleartty_screen_copy_reflowed(&narrow, &wide), CLEARTTY_OK);
            check_true(reflow_text(&wide, "D"));
            check_equal(wide.history_count, capacity);
            if (capacity != 0u) {
                check_true(cleartty_screen_scroll_view(&wide, 1));
                check_true(reflow_text(&wide, "C\r\nD"));
            }
            cleartty_screen_destroy(&wide); cleartty_screen_destroy(&narrow);
        }
    }

    it("preserves pending wrap and saved cursor columns when changing only height") {
        check_equal(reflow_feed(&terminal, "abcdefghijklmnopqrstuvwx\x1b" "7"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 2u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_equal(narrow.cursor_row, UINT32_C(1)); check_equal(narrow.cursor_col, UINT32_C(8));
        check_equal(narrow.saved_cursor[0].row, UINT32_C(1)); check_equal(narrow.saved_cursor[0].col, UINT32_C(8));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&narrow, &wide), CLEARTTY_OK);
        check_equal(wide.cursor_row, UINT32_C(1)); check_equal(wide.cursor_col, UINT32_C(8));
        cleartty_screen_put(&wide, 'Y');
        check_true(reflow_text(&wide, "ijklmnop\r\nqrstuvwx\r\nY"));
        check_true(cleartty_screen_scroll_view(&wide, 1));
        check_true(reflow_text(&wide, "abcdefgh\r\nijklmnop\r\nqrstuvwx\r\nY"));
    }

    for (unsigned reflow = 0u; reflow < 2u; ++reflow) {
    for (unsigned alternate = 0u; alternate < 2u; ++alternate) {
    for (unsigned hidden = 0u; hidden < 2u; ++hidden) {
    it("preserves current and bank-saved pending wraps at identical dimensions, reflow=%u alternate=%u hidden=%u",
        reflow, alternate, hidden) {
        check_equal(reflow_feed(&terminal, "abcdefgh\x1b" "7\x1b[?47h\x1b[H12345678\x1b" "7"), CLEARTTY_OK);
        if (alternate == 0u) check_equal(reflow_feed(&terminal, "\x1b[?47l"), CLEARTTY_OK);
        if (hidden != 0u) check_equal(reflow_feed(&terminal, "\x1b[?25l"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, 8u, 32u), CLEARTTY_OK);
        check_equal(reflow != 0u ? cleartty_screen_copy_reflowed(&terminal.screen, &narrow) :
            cleartty_screen_copy_resized(&terminal.screen, &narrow), CLEARTTY_OK);
        check_equal(narrow.cursor_row, UINT32_C(0)); check_equal(narrow.cursor_col, UINT32_C(8));
        check_equal(narrow.saved_cursor[0].col, UINT32_C(8));
        check_equal(narrow.saved_cursor[1].col, UINT32_C(8));
        check_equal(narrow.cursor_visible, hidden == 0u);
        check_equal(narrow.alternate_active, alternate != 0u);
        check_equal(cleartty_screen_put(&narrow, 'X'), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&narrow, 0u, 7u)->codepoint, (uint32_t)(alternate != 0u ? '8' : 'h'));
        check_equal(cleartty_screen_cell(&narrow, 1u, 0u)->codepoint, (uint32_t)'X');
        check_equal(narrow.cursor_row, UINT32_C(1)); check_equal(narrow.cursor_col, UINT32_C(1));
        cleartty_screen_restore_cursor(&narrow);
        check_equal(cleartty_screen_put(&narrow, 'Y'), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&narrow, 0u, 7u)->codepoint, (uint32_t)(alternate != 0u ? '8' : 'h'));
        check_equal(cleartty_screen_cell(&narrow, 1u, 0u)->codepoint, (uint32_t)'Y');
        cleartty_screen_buffer_mode(&narrow, 47u, alternate == 0u);
        cleartty_screen_restore_cursor(&narrow);
        check_equal(cleartty_screen_put(&narrow, 'Z'), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&narrow, 0u, 7u)->codepoint, (uint32_t)(alternate != 0u ? 'h' : '8'));
        check_equal(cleartty_screen_cell(&narrow, 1u, 0u)->codepoint, (uint32_t)'Z');
    }
    }
    }
    }

    it("retains pending-wrap clipping when the clipping API changes dimensions") {
        check_equal(reflow_feed(&terminal, "abcdefgh\x1b" "7\x1b[?47h\x1b[H12345678\x1b" "7"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 2u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &narrow), CLEARTTY_OK);
        check_equal(narrow.cursor_col, UINT32_C(7));
        check_equal(narrow.saved_cursor[0].col, UINT32_C(7));
        check_equal(narrow.saved_cursor[1].col, UINT32_C(7));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 4u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &wide), CLEARTTY_OK);
        check_equal(wide.cursor_col, UINT32_C(3));
        check_equal(wide.saved_cursor[0].col, UINT32_C(3));
        check_equal(wide.saved_cursor[1].col, UINT32_C(3));
    }

    it("moves Chinese cells and styles byte-for-byte without trimming physical rows") {
        check_equal(reflow_feed(&terminal, "\x1b[31mab\xe4\xb8\xad" "cd\r\nef\xe4\xb8\xad"
            "gh\r\nij\xe4\xb8\xad" "kl\r\nmn\xe4\xb8\xad" "op"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 2u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_equal(memcmp(narrow.cells, terminal.screen.cells + 16u, 16u * sizeof(cleartty_cell)), 0);
        check_true(reflow_pairs(&narrow));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&narrow, &wide), CLEARTTY_OK);
        check_equal(wide.history_count, UINT32_C(2));
        check_true(cleartty_screen_scroll_view(&wide, 2));
        for (uint32_t row = 0u; row < 4u; ++row)
            check_equal(memcmp(cleartty_screen_view_cell(&wide, row, 0u), terminal.screen.cells + (size_t)row * 8u,
                8u * sizeof(cleartty_cell)), 0);
        check_true(reflow_pairs(&wide));
    }

    it("keeps soft-wrap links through a height change for a later width reflow") {
        check_equal(reflow_feed(&terminal, "abcdefghijklmnopqrst"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 2u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_equal(narrow.history_row_states[0].wrap_at, UINT32_C(8));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 16u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&narrow, &wide), CLEARTTY_OK);
        check_true(reflow_text(&wide, "abcdefghijklmnop\r\nqrst"));
    }

    it("clamps hidden paint cursors without pushing top text into history on height shrink") {
        check_equal(reflow_feed(&terminal, "LINK\x1b[?25l\x1b[4;8H"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 2u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_true(reflow_text(&narrow, "LINK")); check_equal(narrow.history_count, UINT32_C(0));
        check_equal(narrow.cursor_row, UINT32_C(1)); check_equal(narrow.cursor_col, UINT32_C(7));
    }

    it("preserves hidden primary history while alternate height changes remain fixed-grid clipped") {
        check_equal(reflow_feed(&terminal, "A\r\nB\r\nC\r\nD\x1b[?1049h\x1b[HALT"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 2u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_true(narrow.alternate_active); check_true(reflow_text(&narrow, "ALT"));
        check_equal(narrow.saved_cursor[0].row, UINT32_C(1));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&narrow, &wide), CLEARTTY_OK);
        check_true(wide.alternate_active); check_true(reflow_text(&wide, "ALT"));
        cleartty_screen_buffer_mode(&wide, 1049u, false);
        check_true(reflow_text(&wide, "C\r\nD"));
        check_equal(wide.cursor_row, UINT32_C(1)); check_equal(wide.cursor_col, UINT32_C(1));
        check_true(cleartty_screen_scroll_view(&wide, 2));
        check_true(reflow_text(&wide, "A\r\nB\r\nC\r\nD"));
    }

    it("keeps an upper cursor visible by clipping lower height overflow") {
        check_equal(reflow_feed(&terminal, "A\r\nB\r\nC\r\nD\x1b[H"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 2u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_true(reflow_text(&narrow, "A\r\nB")); check_equal(narrow.history_count, UINT32_C(0));
        check_equal(narrow.cursor_row, UINT32_C(0));
    }

    it("keeps chronological rows in a wrapped history ring during height growth") {
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 4u, 8u, 3u), CLEARTTY_OK);
        check_equal(reflow_feed(&terminal, "A\r\nB\r\nC\r\nD\r\nE\r\nF\r\nG\r\nH\r\nI"), CLEARTTY_OK);
        check_true(terminal.screen.history_start != 0u);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 6u, 8u, 3u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &wide), CLEARTTY_OK);
        check_true(reflow_text(&wide, "F\r\nG\r\nH\r\nI"));
        check_equal(wide.history_count, UINT32_C(3));
        check_equal(wide.history_cells[0].codepoint, (uint32_t)'C');
        check_equal(wide.cursor_row, UINT32_C(3));
        check_true(cleartty_screen_scroll_view(&wide, 2));
        check_true(reflow_text(&wide, "D\r\nE\r\nF\r\nG\r\nH\r\nI"));
    }

    it("initializes new blank rows up to the maximum supported height") {
        check_equal(reflow_feed(&terminal, "A\r\nB\r\nC\r\nD"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, CLEARTTY_MAX_SCREEN_ROWS, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &wide), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&wide, CLEARTTY_MAX_SCREEN_ROWS - 1u, 7u)->codepoint, (uint32_t)' ');
        check_equal(cleartty_screen_cell(&wide, CLEARTTY_MAX_SCREEN_ROWS - 1u, 7u)->width, (uint8_t)1u);
        check_equal(wide.row_states[CLEARTTY_MAX_SCREEN_ROWS - 1u].used, UINT32_C(0));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&wide, &narrow), CLEARTTY_OK);
        check_true(reflow_text(&narrow, "A\r\nB\r\nC\r\nD"));
    }

    it("rejects invalid height-copy metadata before destination mutation and retains the clipping API") {
        uint64_t generation;
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 2u, 8u, 32u), CLEARTTY_OK);
        cleartty_screen_put(&narrow, 'Q'); generation = narrow.generation;
        terminal.screen.row_states[0].used = 9u;
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_INVALID_DATA);
        check_true(reflow_text(&narrow, "Q")); check_equal(narrow.generation, generation);
        terminal.screen.row_states[0].used = 0u;
        check_equal(reflow_feed(&terminal, "A\r\nB\r\nC\r\nD"), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &narrow), CLEARTTY_OK);
        check_true(reflow_text(&narrow, "A\r\nB")); check_equal(narrow.history_count, UINT32_C(0));
    }

    it("round trips soft-wrapped text through history and preserves a pending-wrap cursor") {
        check_equal(reflow_feed(&terminal, "abcdefghijklmnopqrst"), CLEARTTY_OK);
        check_equal(terminal.screen.row_states[0].wrap_at, UINT32_C(8));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, 4u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_equal(narrow.history_count, UINT32_C(1));
        check_true(reflow_text(&narrow, "efgh\r\nijkl\r\nmnop\r\nqrst"));
        check_equal(narrow.cursor_row, UINT32_C(3)); check_equal(narrow.cursor_col, UINT32_C(4));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&narrow, &wide), CLEARTTY_OK);
        check_true(reflow_text(&wide, "abcdefgh\r\nijklmnop\r\nqrst"));
        check_equal(wide.history_count, UINT32_C(0));
        check_equal(wide.cursor_row, UINT32_C(2)); check_equal(wide.cursor_col, UINT32_C(4));
        check_true(reflow_text(&terminal.screen, "abcdefgh\r\nijklmnop\r\nqrst"));
    }

    it("round trips all destination widths from two to sixteen without losing admitted text") {
        uint32_t width;
        check_equal(reflow_feed(&terminal, "abcdefghijklmnopqrst"), CLEARTTY_OK);
        for (width = 2u; width <= 16u; ++width) {
            check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, width, 32u), CLEARTTY_OK);
            check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
            check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 8u, 32u), CLEARTTY_OK);
            check_equal(cleartty_screen_copy_reflowed(&narrow, &wide), CLEARTTY_OK);
            check_true(reflow_text(&wide, "abcdefgh\r\nijklmnop\r\nqrst"));
            check_equal(wide.cursor_row, UINT32_C(2)); check_equal(wide.cursor_col, UINT32_C(4));
            cleartty_screen_destroy(&wide); cleartty_screen_destroy(&narrow);
        }
    }

    it("keeps explicit hard breaks separate while joining soft continuations across history") {
        check_equal(reflow_feed(&terminal, "abc\r\ndefghijklm\r\nZ"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, 4u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_true(reflow_text(&narrow, "defg\r\nhijk\r\nlm\r\nZ"));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 16u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&narrow, &wide), CLEARTTY_OK);
        check_true(reflow_text(&wide, "abc\r\ndefghijklm\r\nZ"));
        check_equal(wide.cursor_row, UINT32_C(2)); check_equal(wide.cursor_col, UINT32_C(1));
    }

    it("excludes unused wide-glyph padding and never splits Chinese glyphs") {
        check_equal(reflow_feed(&terminal, "abcdefg\xe4\xb8\xadZ"), CLEARTTY_OK);
        check_equal(terminal.screen.row_states[0].wrap_at, UINT32_C(7));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, 3u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_true(reflow_pairs(&narrow));
        check_true(reflow_text(&narrow, "abc\r\ndef\r\ng\xe4\xb8\xad\r\nZ"));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 16u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&narrow, &wide), CLEARTTY_OK);
        check_true(reflow_pairs(&wide));
        check_true(reflow_text(&wide, "abcdefg\xe4\xb8\xadZ"));
        check_equal(cleartty_screen_cell(&wide, 0u, 7u)->width, (uint8_t)2u);
    }

    it("rejects a one-column reflow containing a wide glyph without substitution") {
        check_equal(reflow_feed(&terminal, "A\xe4\xb8\xadZ"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, 1u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_CAPACITY_EXCEEDED);
        check_true(reflow_pairs(&narrow));
        check_true(reflow_text(&narrow, ""));
        check_true(reflow_text(&terminal.screen, "A\xe4\xb8\xadZ"));
    }

    it("retains trailing spaces required by saved cursors and distinguishes erased suffixes") {
        check_equal(reflow_feed(&terminal, "ab  \x1b" "7\r\nq"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, 2u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_equal(narrow.row_states[1].used, UINT32_C(2));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&narrow, &wide), CLEARTTY_OK);
        check_equal(wide.row_states[0].used, UINT32_C(4));
        check_true(reflow_text(&wide, "ab\r\nq"));
        check_equal(reflow_feed(&terminal, "\x1b[1;3H\x1b[K"), CLEARTTY_OK);
        check_equal(terminal.screen.row_states[0].used, UINT32_C(2));
    }

    it("keeps erased background paint without creating wrapped text") {
        uint32_t col;
        check_equal(reflow_feed(&terminal, "\x1b[41m        \x1b[H"), CLEARTTY_OK);
        check_equal(terminal.screen.row_states[0].used, UINT32_C(8));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, 4u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        for (col = 0u; col < 4u; ++col) {
            check_equal(cleartty_cell_background(&narrow.dynamic_colors, cleartty_screen_cell(&narrow, 0u, col)), UINT32_C(0xcd3131ff));
            check_equal(cleartty_cell_background(&narrow.dynamic_colors, cleartty_screen_cell(&narrow, 1u, col)), UINT32_C(0x000000ff));
        }
    }

    it("breaks erased wrap connections instead of joining replacement rows") {
        check_equal(reflow_feed(&terminal, "abcdefghijkl\x1b[2;1H\x1b[2KNEW"), CLEARTTY_OK);
        check_equal(terminal.screen.row_states[0].wrap_at, UINT32_C(0));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 16u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &wide), CLEARTTY_OK);
        check_true(reflow_text(&wide, "abcdefgh\r\nNEW"));
    }

    it("evicts only older overflow according to destination history capacity") {
        check_equal(reflow_feed(&terminal, "abcdefghijklmnopqrst"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, 2u, 1u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_equal(narrow.history_count, UINT32_C(1));
        check_true(reflow_text(&narrow, "mn\r\nop\r\nqr\r\nst"));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 16u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&narrow, &wide), CLEARTTY_OK);
        check_true(reflow_text(&wide, "klmnopqrst"));
    }

    it("clips alternate content while reflowing hidden primary text and its saved cursor") {
        check_equal(reflow_feed(&terminal, "abcdefghijklmnopqrst\x1b[?1049h\x1b[HALT"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, 4u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_true(narrow.alternate_active); check_true(reflow_text(&narrow, "ALT"));
        check_equal(narrow.saved_cursor[0].row, UINT32_C(3));
        check_equal(narrow.saved_cursor[0].col, UINT32_C(4));
        cleartty_screen_buffer_mode(&narrow, 1049u, false);
        check_true(reflow_text(&narrow, "efgh\r\nijkl\r\nmnop\r\nqrst"));
        check_equal(narrow.cursor_row, UINT32_C(3)); check_equal(narrow.cursor_col, UINT32_C(4));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&narrow, &wide), CLEARTTY_OK);
        check_true(reflow_text(&wide, "abcdefgh\r\nijklmnop\r\nqrst"));
    }

    it("maps saved positions and continues output correctly after a pending wrap") {
        check_equal(reflow_feed(&terminal, "abcdefghijkl\x1b" "7mnop"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, 4u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_equal(narrow.cursor_row, UINT32_C(3)); check_equal(narrow.cursor_col, UINT32_C(4));
        check_equal(narrow.saved_cursor[0].row, UINT32_C(3)); check_equal(narrow.saved_cursor[0].col, UINT32_C(0));
        cleartty_screen_put(&narrow, 'X');
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 16u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&narrow, &wide), CLEARTTY_OK);
        check_true(reflow_text(&wide, "abcdefghijklmnop\r\nX"));
    }

    it("keeps an upper primary cursor visible and clips lower overflow") {
        check_equal(reflow_feed(&terminal, "abcdefghijklmnopqrst\x1b[4;1Hbottom\x1b[H"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, 2u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_equal(narrow.cursor_row, UINT32_C(0)); check_equal(narrow.cursor_col, UINT32_C(0));
        check_true(reflow_text(&narrow, "ab\r\ncd\r\nef\r\ngh"));
        check_equal(narrow.row_states[3].wrap_at, UINT32_C(0));
    }

    it("retains hyperlink ownership and colored bold cells after source owners are destroyed") {
        char uri[128]; size_t length;
        check_equal(reflow_feed(&terminal,
            "\x1b]8;;https://reflow.invalid/path\x1b\\\x1b[1;31mabcdefghijklmnopqrst\x1b]8;;\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, 4u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_screen_copy_hyperlink(&narrow, 0u, 0u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://reflow.invalid/path");
        check_equal(cleartty_cell_foreground(&narrow.dynamic_colors, cleartty_screen_cell(&narrow, 0u, 0u)), UINT32_C(0xcd3131ff));
        check_true((cleartty_screen_cell(&narrow, 0u, 0u)->attrs & CLEARTTY_ATTR_BOLD) != 0u);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&narrow, &wide), CLEARTTY_OK);
        cleartty_screen_destroy(&narrow);
        check_equal(cleartty_screen_copy_hyperlink(&wide, 0u, 0u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://reflow.invalid/path");
        check_true(reflow_text(&wide, "abcdefgh\r\nijklmnop\r\nqrst"));
    }

    it("preserves automatic wrap while printable output is in insert mode") {
        check_equal(reflow_feed(&terminal, "\x1b[4habcdefghijklmnopqrst"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 16u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &wide), CLEARTTY_OK);
        check_true(reflow_text(&wide, "abcdefghijklmnop\r\nqrst"));
        check_true(wide.insert_mode);
    }

    it("keeps hidden cursor paint positions from displacing upper text on resize") {
        check_equal(reflow_feed(&terminal, "\x1b[44m\x1b[2JLINK\x1b[?25l\x1b[4;8H"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 3u, 6u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_true(reflow_text(&narrow, "LINK"));
        check_false(narrow.cursor_visible);
        check_equal(narrow.cursor_row, UINT32_C(2)); check_equal(narrow.cursor_col, UINT32_C(5));
        check_equal(narrow.history_count, UINT32_C(0));
        check_equal(cleartty_cell_background(&narrow.dynamic_colors, cleartty_screen_cell(&narrow, 2u, 0u)), UINT32_C(0x2472c8ff));
    }

    it("accepts metadata after character and regional edits which repair split Chinese glyphs") {
        const char *const edits[] = {"\x1b[1;4H\x1b[P", "\x1b[1;4H\x1b[@", "\x1b[1;3H\x1b[X",
            "\x1b[2;1H\x1b[L", "\x1b[2;1H\x1b[M", "\x1b[2;4r\x1b[S"};
        size_t index;
        for (index = 0u; index < sizeof(edits) / sizeof(edits[0]); ++index) {
            cleartty_screen_reset(&terminal.screen);
            check_equal(reflow_feed(&terminal, "ab\xe4\xb8\xad" "cdefghij\xe4\xb8\xad" "klm"), CLEARTTY_OK);
            check_equal(reflow_feed(&terminal, edits[index]), CLEARTTY_OK);
            check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, 3u, 32u), CLEARTTY_OK);
            check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
            check_true(reflow_pairs(&narrow));
            cleartty_screen_destroy(&narrow);
        }
    }

    it("round trips Chinese content across all widths from two to sixteen") {
        uint32_t width;
        check_equal(reflow_feed(&terminal, "ab\xe4\xb8\xad" "cdefghij\xe4\xb8\xad" "klm"), CLEARTTY_OK);
        for (width = 2u; width <= 16u; ++width) {
            check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, width, 32u), CLEARTTY_OK);
            check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
            check_true(reflow_pairs(&narrow));
            check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 8u, 32u), CLEARTTY_OK);
            check_equal(cleartty_screen_copy_reflowed(&narrow, &wide), CLEARTTY_OK);
            check_true(reflow_pairs(&wide));
            check_true(reflow_text(&wide, "ab\xe4\xb8\xad" "cdef\r\nghij\xe4\xb8\xad" "kl\r\nm"));
            check_equal(wide.cursor_row, UINT32_C(2)); check_equal(wide.cursor_col, UINT32_C(1));
            cleartty_screen_destroy(&wide); cleartty_screen_destroy(&narrow);
        }
    }

    it("maps cursor-only gaps without turning them into hard line breaks") {
        cleartty_screen_set_cursor(&terminal.screen, 1u, 7u);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, 3u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_OK);
        check_equal(narrow.cursor_row, UINT32_C(3)); check_equal(narrow.cursor_col, UINT32_C(1));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &wide, 4u, 8u, 32u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&narrow, &wide), CLEARTTY_OK);
        check_equal(wide.cursor_row, UINT32_C(1)); check_equal(wide.cursor_col, UINT32_C(7));
    }

    it("rejects malformed metadata and split pairs without mutating destination") {
        uint64_t generation;
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &narrow, 4u, 4u, 32u), CLEARTTY_OK);
        cleartty_screen_put(&narrow, 'Q'); generation = narrow.generation;
        terminal.screen.row_states[0].used = 9u;
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_INVALID_DATA);
        check_equal(narrow.generation, generation); check_true(reflow_text(&narrow, "Q"));
        terminal.screen.row_states[0].used = 1u;
        terminal.screen.cells[0].width = 2u;
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &narrow), CLEARTTY_INVALID_DATA);
        check_equal(narrow.generation, generation); check_true(reflow_text(&narrow, "Q"));
        check_equal(cleartty_screen_copy_reflowed(&narrow, &narrow), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_screen_copy_reflowed(NULL, &narrow), CLEARTTY_INVALID_ARGUMENT);
    }
}
