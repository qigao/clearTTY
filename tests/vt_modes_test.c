#include <cleartty/terminal.h>
#include <cleartty/render_state.h>
#include <tinytest.h>
#include <core/fmt.h>
#include <string.h>

/* Every control and UTF-8 scalar is split at every byte boundary. */
static cleartty_status modes_feed(cleartty_terminal *terminal, const char *text) {
    size_t index;
    for (index = 0u; text[index] != '\0'; ++index) {
        cleartty_status status = cleartty_terminal_feed(terminal, (const uint8_t *)text + index, 1u);
        if (status != CLEARTTY_OK) return status;
    }
    return CLEARTTY_OK;
}

static bool modes_text(const cleartty_screen *screen, const char *expected) {
    char text[256];
    size_t length;
    return cleartty_screen_copy_text(screen, text, sizeof(text), &length) == CLEARTTY_OK &&
        strcmp(text, expected) == 0;
}

static bool modes_pairs_valid(const cleartty_screen *screen) {
    uint32_t row, col;
    for (row = 0u; row < screen->rows; ++row) {
        for (col = 0u; col < screen->cols; ++col) {
            const cleartty_cell *cell = cleartty_screen_cell(screen, row, col);
            if (cell->width == 2u) {
                if (col + 1u == screen->cols ||
                    (uint8_t)cleartty_cell_is_continuation(cleartty_screen_cell(screen, row, col + 1u)) == 0u) return false;
            } else if (cleartty_cell_is_continuation(cell)) {
                if (cell->width != 0u || cell->codepoint != 0u || col == 0u ||
                    cleartty_screen_cell(screen, row, col - 1u)->width != 2u) return false;
            } else if (cell->width != 1u) return false;
        }
    }
    return true;
}

suite("VT buffers, margins and editing") {
    static cleartty_terminal terminal;
    static cleartty_screen resized;
    static cleartty_render_state state;

    before_each() { check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 5u, 8u, 4u), CLEARTTY_OK); }
    after_each() {
        cleartty_render_state_destroy(&state);
        cleartty_screen_destroy(&resized);
        cleartty_terminal_destroy(&terminal);
    }

    it("selects mouse modes with independent encodings and preserves them through resize and soft reset") {
        check_equal(modes_feed(&terminal, "\x1b[?1002;1005;1006;1004h"), CLEARTTY_OK);
        check_equal(terminal.screen.input_modes.mouse_tracking, (uint16_t)CLEARTTY_MOUSE_BUTTON);
        check_true(terminal.screen.input_modes.mouse_utf8);
        check_true(terminal.screen.input_modes.mouse_sgr);
        check_true(terminal.screen.input_modes.focus_events);
        check_equal(modes_feed(&terminal, "\x1b[?1003h\x1b[?1002l\x1b[?1049h\x1b[?1049l\x1b[!p"), CLEARTTY_OK);
        check_equal(terminal.screen.input_modes.mouse_tracking, (uint16_t)CLEARTTY_MOUSE_ANY);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &resized, 3u, 6u, 3u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &resized), CLEARTTY_OK);
        check_equal(resized.input_modes.mouse_tracking, (uint16_t)CLEARTTY_MOUSE_ANY);
        check_true(resized.input_modes.mouse_sgr);
        check_equal(modes_feed(&terminal, "\x1b[?1003l\x1b[?9h\x1b[?1005;1006;1004l"), CLEARTTY_OK);
        check_equal(terminal.screen.input_modes.mouse_tracking, (uint16_t)CLEARTTY_MOUSE_X10);
        check_false(terminal.screen.input_modes.mouse_sgr);
        check_false(terminal.screen.input_modes.mouse_utf8);
        check_false(terminal.screen.input_modes.focus_events);
        check_equal(modes_feed(&terminal, "\x1b" "c"), CLEARTTY_OK);
        check_equal(terminal.screen.input_modes.mouse_tracking, (uint16_t)CLEARTTY_MOUSE_OFF);
    }

    it("restores the session initial cursor style on soft and hard reset and retains it across resize") {
        terminal.screen.initial_cursor_style = terminal.screen.cursor_style = CLEARTTY_CURSOR_BLINK_BAR;
        check_equal(modes_feed(&terminal, "A\x1b[2 q"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_style, CLEARTTY_CURSOR_STEADY_BLOCK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &resized, 6u, 10u, 4u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &resized), CLEARTTY_OK);
        check_equal(resized.cursor_style, CLEARTTY_CURSOR_STEADY_BLOCK);
        check_equal(resized.initial_cursor_style, CLEARTTY_CURSOR_BLINK_BAR);
        cleartty_screen_soft_reset(&resized);
        check_equal(resized.cursor_style, CLEARTTY_CURSOR_BLINK_BAR);
        check_equal(modes_feed(&terminal, "\x1b[!p"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_style, CLEARTTY_CURSOR_BLINK_BAR);
        check_true(modes_text(&terminal.screen, "A"));
        check_equal(modes_feed(&terminal, "\x1b[4 q\x1b" "c"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_style, CLEARTTY_CURSOR_BLINK_BAR);
        check_equal(terminal.screen.initial_cursor_style, CLEARTTY_CURSOR_BLINK_BAR);
    }

    it("uses session colors for SGR defaults erasure and screen resets without altering ANSI colors") {
        terminal.screen.colors.foreground = UINT32_C(0x89abcdff);
        terminal.screen.colors.background = UINT32_C(0x123456ff);
        cleartty_screen_reset(&terminal.screen);
        check_equal(modes_feed(&terminal, "A\x1b[31;44mB\x1b[39;49mC\x1b[38;2;1;2;3mD\x1b[0mE"), CLEARTTY_OK);
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.cells[0]), UINT32_C(0x89abcdff));
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.cells[1]), UINT32_C(0xcd3131ff));
        check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.cells[1]), UINT32_C(0x2472c8ff));
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.cells[2]), UINT32_C(0x89abcdff));
        check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.cells[2]), UINT32_C(0x123456ff));
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.cells[3]), UINT32_C(0x010203ff));
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.cells[4]), UINT32_C(0x89abcdff));
        check_equal(modes_feed(&terminal, "\x1b[!p\x1b[2J\x1b[?1049h"), CLEARTTY_OK);
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0x89abcdff));
        check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.cells[0]), UINT32_C(0x123456ff));
        check_equal(modes_feed(&terminal, "\x1b" "c"), CLEARTTY_OK);
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.cells[0]), UINT32_C(0x89abcdff));
        check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.cells[0]), UINT32_C(0x123456ff));
    }

    it("resolves basic bright and indexed colors through the session palette while retaining protocol indices") {
        terminal.screen.colors.palette = (cleartty_terminal_palette){UINT32_C(0x010000ff), UINT32_C(0x020000ff), UINT32_C(0x030000ff), UINT32_C(0x040000ff), UINT32_C(0x050000ff), UINT32_C(0x060000ff), UINT32_C(0x070000ff), UINT32_C(0x080000ff), UINT32_C(0x090000ff), UINT32_C(0x0a0000ff), UINT32_C(0x0b0000ff), UINT32_C(0x0c0000ff), UINT32_C(0x0d0000ff), UINT32_C(0x0e0000ff), UINT32_C(0x0f0000ff), UINT32_C(0x100000ff)};
        for (unsigned extended = 0u; extended < 2u; ++extended) {
            cleartty_screen_reset(&terminal.screen);
            for (unsigned i = 0u; i < 16u; ++i) {
                tstr sequence = extended != 0u ? tstr_format("\x1b[38;5;{};48;5;{};58;5;{}m" "\xf4\x8e\xbb\xae", i, i, i) :
                    tstr_format("\x1b[{};{}m" "\xf4\x8e\xbb\xae", i < 8u ? 30u + i : 90u + i - 8u, i < 8u ? 40u + i : 100u + i - 8u);
                check_not_null(sequence);
                cleartty_status status = modes_feed(&terminal, sequence); tstr_free(sequence);
                check_equal(status, CLEARTTY_OK);
                uint32_t expected = ((i + 1u) << 24u) | UINT32_C(255);
                check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.cells[i]), expected);
                check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.cells[i]), expected);
                cleartty_grapheme_metadata metadata;
                check_equal(cleartty_grapheme_get_metadata(terminal.screen.graphemes, &terminal.screen.cells[i].codepoint, &metadata), CLEARTTY_OK);
                check_equal(metadata.foreground_index, i);
                if (extended != 0u) { check_equal(metadata.underline_index, i); check_equal(metadata.underline_color, expected); }
            }
        }
        cleartty_screen_reset(&terminal.screen);
        check_equal(modes_feed(&terminal, "\x1b[38;5;16;48;5;232mA\x1b[38;2;17;34;51mB"), CLEARTTY_OK);
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.cells[0]), UINT32_C(0x000000ff));
        check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.cells[0]), UINT32_C(0x080808ff));
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.cells[1]), UINT32_C(0x112233ff));
        check_equal(modes_feed(&terminal, "\x1b" "c\x1b[31mC"), CLEARTTY_OK);
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.cells[0]), UINT32_C(0x020000ff));
    }

    it("sets every cursor shape through fragmented DECSCUSR without changing cells") {
        const char *sequences[] = {"\x1b[0 q", "\x1b[1 q", "\x1b[2 q", "\x1b[3 q",
            "\x1b[4 q", "\x1b[5 q", "\x1b[6 q", "\x1b[7 q", "\x1b[ q"};
        const cleartty_cursor_style styles[] = {CLEARTTY_CURSOR_BLINK_BLOCK, CLEARTTY_CURSOR_BLINK_BLOCK,
            CLEARTTY_CURSOR_STEADY_BLOCK, CLEARTTY_CURSOR_BLINK_UNDERLINE, CLEARTTY_CURSOR_STEADY_UNDERLINE,
            CLEARTTY_CURSOR_BLINK_BAR, CLEARTTY_CURSOR_STEADY_BAR, CLEARTTY_CURSOR_STEADY_UNDERLINE, CLEARTTY_CURSOR_BLINK_BLOCK};
        size_t index, copied;
        check_equal(modes_feed(&terminal, "A"), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 5u, 8u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        cleartty_render_state_mark_clean(&state);
        for (index = 0u; index < sizeof(styles) / sizeof(styles[0]); ++index) {
            check_equal(modes_feed(&terminal, sequences[index]), CLEARTTY_OK);
            check_equal(terminal.screen.cursor_style, styles[index]);
            check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
            check_equal(copied, (size_t)0u);
            check_equal(state.cursor_style, styles[index]);
            check_equal(cleartty_render_state_cell(&state, 0u, 0u)->codepoint, (uint32_t)'A');
        }
    }

    it("ignores malformed cursor styles and preserves global style across saved cursor and resize") {
        check_equal(modes_feed(&terminal, "\x1b[6 q\x1b[99 q\x1b[1;2 q\x1b[1:2 q\x1b[?1 q\x1b[1  q"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_style, CLEARTTY_CURSOR_STEADY_BAR);
        check_equal(modes_feed(&terminal, "\x1b" "7\x1b[3 q\x1b" "8\x1b[?1049h\x1b[?1049l"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_style, CLEARTTY_CURSOR_BLINK_UNDERLINE);
        check_equal(cleartty_screen_init(cleartty_heap_allocator(), &resized, 3u, 6u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &resized), CLEARTTY_OK);
        check_equal(resized.cursor_style, CLEARTTY_CURSOR_BLINK_UNDERLINE);
        check_equal(modes_feed(&terminal, "\x1b[!p"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_style, CLEARTTY_CURSOR_STEADY_UNDERLINE);
        check_equal(modes_feed(&terminal, "\x1b[5 q\x1b" "c"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_style, CLEARTTY_CURSOR_STEADY_UNDERLINE);
    }

    it("1049 restores primary content, saved rendition, wrap and cursor without alternate history") {
        uint32_t history;
        check_equal(modes_feed(&terminal, "old\r\nA\r\nB\r\nC\r\nD\r\nE\x1b[31m\x1b[3;4H"), CLEARTTY_OK);
        history = terminal.screen.history_count;
        check_true(history > 0u);
        check_true(cleartty_screen_scroll_view(&terminal.screen, INT64_MAX));
        check_equal(modes_feed(&terminal, "\x1b[?1049h"), CLEARTTY_OK);
        check_true(terminal.screen.alternate_active);
        check_equal(terminal.screen.view_offset, UINT32_C(0));
        check_true(modes_text(&terminal.screen, ""));
        check_false(cleartty_screen_scroll_view(&terminal.screen, INT64_MAX));
        check_equal(modes_feed(&terminal, "\x1b[Halt\r\n1\r\n2\r\n3\r\n4\r\n5\x1b[3J\x1b[32m\x1b[?7l"), CLEARTTY_OK);
        check_equal(terminal.screen.history_count, history);
        check_equal(modes_feed(&terminal, "\x1b[?1049lR"), CLEARTTY_OK);
        check_false(terminal.screen.alternate_active);
        check_true(terminal.screen.auto_wrap);
        check_equal(terminal.screen.cursor_row, UINT32_C(2));
        check_equal(terminal.screen.cursor_col, UINT32_C(4));
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, cleartty_screen_cell(&terminal.screen, 2u, 3u)), UINT32_C(0xcd3131ff));
        check_true(modes_text(&terminal.screen, "A\r\nB\r\nC  R\r\nD\r\nE"));
        check_true(cleartty_screen_scroll_view(&terminal.screen, INT64_MAX));
        check_equal(cleartty_screen_view_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'o');
    }

    it("47 preserves alternate cells and 1047 clears them only when leaving") {
        check_equal(modes_feed(&terminal, "main\x1b[?47h\x1b[Halt\x1b[?47l"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, "main"));
        check_equal(modes_feed(&terminal, "\x1b[?1047h"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, "alt"));
        check_equal(modes_feed(&terminal, "\x1b[?1047l\x1b[?47h"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, ""));
    }

    it("repeated 1049 entry does not overwrite the primary saved cursor") {
        check_equal(modes_feed(&terminal, "main\x1b[?1049h\x1b[Halt\x1b[?1049h\x1b[?1049l!"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, "main!"));
        check_equal(modes_feed(&terminal, "\x1b[?1049l"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(5));
    }

    it("1049 clears alternate on entry while a subsequent 47 can inspect its prior contents") {
        check_equal(modes_feed(&terminal, "main\x1b[?1049h\x1b[Halt\x1b[?1049l\x1b[?47h"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, "alt"));
        check_equal(modes_feed(&terminal, "\x1b[?47l\x1b[?1049h"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, ""));
    }

    it("saved cursors are independent per buffer and restore origin mode") {
        check_equal(modes_feed(&terminal,
            "\x1b[2;4r\x1b[?6h\x1b[2;3H\x1b" "7\x1b[?47h\x1b[?6l\x1b[5;7H"
            "\x1b[?1048h\x1b[H\x1b[?1048l"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_row, UINT32_C(4));
        check_equal(terminal.screen.cursor_col, UINT32_C(6));
        check_false(terminal.screen.origin_mode);
        check_equal(modes_feed(&terminal, "\x1b[?47l\x1b" "8"), CLEARTTY_OK);
        check_true(terminal.screen.origin_mode);
        check_equal(terminal.screen.cursor_row, UINT32_C(2));
        check_equal(terminal.screen.cursor_col, UINT32_C(2));
    }

    it("resize retains both buffers, primary history and clipped saved cursors") {
        check_equal(modes_feed(&terminal,
            "old\r\nA\r\nB\r\nC\r\nD\r\nE\x1b[5;7H\xe4\xb8\xad\x1b[?1049h\x1b[Halt"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &resized, 3u, 7u, 4u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &resized), CLEARTTY_OK);
        check_true(resized.alternate_active);
        check_true(modes_text(&resized, "alt"));
        check_equal(resized.scroll_top, UINT32_C(0));
        check_equal(resized.scroll_bottom, UINT32_C(2));
        cleartty_screen_buffer_mode(&resized, 1049u, false);
        check_true(modes_text(&resized, "A\r\nB\r\nC"));
        check_equal(resized.cursor_row, UINT32_C(2));
        check_equal(resized.cursor_col, UINT32_C(6));
        check_true(cleartty_screen_scroll_view(&resized, INT64_MAX));
        check_equal(cleartty_screen_view_cell(&resized, 0u, 0u)->codepoint, (uint32_t)'o');
        check_true(modes_pairs_valid(&resized));
    }

    it("buffer switches invalidate all snapshot rows and expose only the active grid") {
        size_t copied;
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 5u, 8u), CLEARTTY_OK);
        check_equal(modes_feed(&terminal, "main"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        cleartty_render_state_mark_clean(&state);
        check_equal(modes_feed(&terminal, "\x1b[?1049h\x1b[Halt"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)5u);
        check_equal(state.cells[0].codepoint, (uint32_t)'a');
        cleartty_render_state_mark_clean(&state);
        check_equal(modes_feed(&terminal, "\x1b[?1049l"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)5u);
        check_equal(state.cells[0].codepoint, (uint32_t)'m');
    }

    it("narrowing clips incomplete Chinese pairs in both grids") {
        check_equal(modes_feed(&terminal,
            "\x1b[1;7H\xe4\xb8\xad\x1b[?47h\x1b[1;7H\xe6\x96\x87"), CLEARTTY_OK);
        check_equal(cleartty_screen_init(cleartty_heap_allocator(), &resized, 5u, 7u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &resized), CLEARTTY_OK);
        check_true(modes_pairs_valid(&resized));
        check_equal(cleartty_screen_cell(&resized, 0u, 6u)->codepoint, (uint32_t)' ');
        cleartty_screen_buffer_mode(&resized, 47u, false);
        check_true(modes_pairs_valid(&resized));
        check_equal(cleartty_screen_cell(&resized, 0u, 6u)->codepoint, (uint32_t)' ');
    }

    it("LF, IND and RI scroll only the margins without adding partial rows to history") {
        check_equal(modes_feed(&terminal, "A\r\nB\r\nC\r\nD\r\nE\x1b[2;4r\x1b[4;1H\n"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, "A\r\nC\r\nD\r\n\r\nE"));
        check_equal(modes_feed(&terminal, "\x1b[2;1H\x1bM"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, "A\r\n\r\nC\r\nD\r\nE"));
        check_equal(modes_feed(&terminal, "\x1b[4;1H\x1b" "D"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, "A\r\nC\r\nD\r\n\r\nE"));
        check_equal(terminal.screen.history_count, UINT32_C(0));
        check_equal(modes_feed(&terminal, "\x1b[5;1H\n"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_row, UINT32_C(4));
        check_equal(cleartty_screen_cell(&terminal.screen, 4u, 0u)->codepoint, (uint32_t)'E');
    }

    it("SU and SD clamp to region height and preserve surrounding rows") {
        check_equal(modes_feed(&terminal, "A\r\nB\r\nC\r\nD\r\nE\x1b[2;4r\x1b[4294967295S"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, "A\r\n\r\n\r\n\r\nE"));
        check_equal(modes_feed(&terminal, "\x1b[2;1HX\x1b[T"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, "A\r\n\r\nX\r\n\r\nE"));
        check_equal(terminal.screen.history_count, UINT32_C(0));
    }

    it("origin-relative positions and relative movement clamp to margins") {
        check_equal(modes_feed(&terminal, "\x1b[2;4r\x1b[?6h"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_row, UINT32_C(1));
        check_equal(modes_feed(&terminal, "\x1b[4294967295;4294967295H"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_row, UINT32_C(3));
        check_equal(terminal.screen.cursor_col, UINT32_C(7));
        check_equal(modes_feed(&terminal, "\x1b[4294967295A\x1b[4294967295D"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_row, UINT32_C(1));
        check_equal(terminal.screen.cursor_col, UINT32_C(0));
        check_equal(modes_feed(&terminal, "\x1b[2d\x1b[4G\x1b[E"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_row, UINT32_C(3));
        check_equal(terminal.screen.cursor_col, UINT32_C(0));
        check_equal(modes_feed(&terminal, "\x1b[?6l\x1b[4294967295B"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_row, UINT32_C(3));
        check_equal(modes_feed(&terminal, "\x1b[5;1H\x1b[4294967295B"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_row, UINT32_C(4));
    }

    it("invalid margins leave state intact and omitted margins restore full height") {
        check_equal(modes_feed(&terminal, "\x1b[2;4r\x1b[3;2H\x1b[4;2r\x1b[0;99r\x1b[3;3r"), CLEARTTY_OK);
        check_equal(terminal.screen.scroll_top, UINT32_C(1));
        check_equal(terminal.screen.scroll_bottom, UINT32_C(3));
        check_equal(terminal.screen.cursor_row, UINT32_C(2));
        check_equal(modes_feed(&terminal, "\x1b[r"), CLEARTTY_OK);
        check_equal(terminal.screen.scroll_bottom, UINT32_C(4));
        check_equal(terminal.screen.cursor_row, UINT32_C(0));
    }

    it("IL and DL edit cursor through bottom margin without touching history") {
        check_equal(modes_feed(&terminal, "A\r\nB\r\nC\r\nD\r\nE\x1b[2;4r\x1b[3;2H\x1b[L"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, "A\r\nB\r\n\r\nC\r\nE"));
        check_equal(modes_feed(&terminal, "\x1b[M"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, "A\r\nB\r\nC\r\n\r\nE"));
        check_equal(modes_feed(&terminal, "\x1b[1;1H\x1b[L\x1b[M"), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'A');
        check_equal(modes_feed(&terminal, "\x1b[r\x1b[H\x1b[M"), CLEARTTY_OK);
        check_equal(terminal.screen.history_count, UINT32_C(0));
    }

    it("ICH, DCH and ECH use current background and preserve cursor and neighboring rows") {
        check_equal(modes_feed(&terminal, "abcdef\r\nother\x1b[1;3H\x1b[41m\x1b[2@"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, "ab  cdef\r\nother"));
        check_equal(terminal.screen.cursor_col, UINT32_C(2));
        check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, cleartty_screen_cell(&terminal.screen, 0u, 2u)), UINT32_C(0xcd3131ff));
        check_equal(modes_feed(&terminal, "\x1b[3P"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, "abdef\r\nother"));
        check_equal(modes_feed(&terminal, "\x1b[4294967295X"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, "ab\r\nother"));
        check_equal(terminal.screen.cursor_col, UINT32_C(2));
    }

    it("column edits preserve complete wide pairs and erase split halves") {
        unsigned col, count, command;
        static const char commands[] = {'@', 'P', 'X'};
        for (command = 0u; command < 3u; ++command) {
            for (col = 0u; col < 8u; ++col) {
                for (count = 1u; count <= 8u; ++count) {
                    char edit[] = "\x1b[1;1H\x1b[1@";
                    cleartty_screen_reset(&terminal.screen);
                    check_equal(modes_feed(&terminal, "A\xe4\xb8\xad" "B\xe6\x96\x87" "CD"), CLEARTTY_OK);
                    edit[4] = (char)('1' + col);
                    edit[8] = (char)('0' + count);
                    edit[9] = commands[command];
                    capture(command, "%u");
                    capture(col, "%u");
                    capture(count, "%u");
                    check_equal(modes_feed(&terminal, edit), CLEARTTY_OK);
                    check_true(modes_pairs_valid(&terminal.screen));
                    check_equal(terminal.screen.cursor_row, UINT32_C(0));
                }
            }
        }
        cleartty_screen_reset(&terminal.screen);
        check_equal(modes_feed(&terminal, "A\xe4\xb8\xad" "B\x1b[1;2H\x1b[@"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, "A \xe4\xb8\xad" "B"));
    }

    it("insert and wrap modes work with multi-parameter private modes") {
        check_equal(modes_feed(&terminal, "abcd\x1b[1;2H\x1b[4hX\x1b[4lY"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, "aXYcd"));
        check_equal(modes_feed(&terminal, "\x1b[?7;25l\x1b[1;8HXYZ"), CLEARTTY_OK);
        check_false(terminal.screen.cursor_visible);
        check_true(modes_text(&terminal.screen, "aXYcd  Z"));
        check_equal(modes_feed(&terminal, "\x1b[?7;25hAB"), CLEARTTY_OK);
        check_true(terminal.screen.cursor_visible);
        check_true(modes_text(&terminal.screen, "aXYcd  A\r\nB"));
        check_equal(modes_feed(&terminal, "\x1b[?7l\x1b[1;8H\xe4\xb8\xad"), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 7u)->codepoint, (uint32_t)'A');
        check_equal(terminal.screen.cursor_row, UINT32_C(0));
        check_true(modes_pairs_valid(&terminal.screen));
    }

    it("save and restore retain pending wrap, while tabs and line feed cancel it") {
        check_equal(modes_feed(&terminal, "12345678\x1b[s\x1b[H\x1b[uX"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, "12345678\r\nX"));
        check_equal(modes_feed(&terminal, "\x1b[2;1Habcdefgh\tZ"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, "12345678\r\nabcdefgZ"));
        check_equal(modes_feed(&terminal, "\n!"), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&terminal.screen, 2u, 7u)->codepoint, (uint32_t)'!');
        check_equal(terminal.screen.cursor_row, UINT32_C(2));
    }

    it("one-cell screens bound editing, region scrolling and alternate output") {
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 1u, 1u, 2u), CLEARTTY_OK);
        check_equal(modes_feed(&terminal, "\x1b[r\x1b[?1049h\x1b[4294967295@\x1b[4294967295P"
            "X\x1b[4294967295X\x1b[L\x1b[M\x1bM\x1b[?1049l"), CLEARTTY_OK);
        check_true(modes_pairs_valid(&terminal.screen));
        check_equal(terminal.screen.history_count, UINT32_C(0));
        check_equal(terminal.screen.cursor_row, UINT32_C(0));
    }

    it("rejects overflowing, excess-parameter and unsupported CSI sequences as a whole") {
        check_equal(modes_feed(&terminal,
            "\x1b[3;4H\x1b[42949672960A\x1b[1$A\x1b[>2J\x1b[?25;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1l"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_row, UINT32_C(2));
        check_equal(terminal.screen.cursor_col, UINT32_C(3));
        check_true(terminal.screen.cursor_visible);
        check_equal(modes_feed(&terminal, "\x1b[9\x18X\x1b(BY\x1b[99\x1b[H!"), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&terminal.screen, 2u, 3u)->codepoint, (uint32_t)'X');
        check_equal(cleartty_screen_cell(&terminal.screen, 2u, 4u)->codepoint, (uint32_t)'Y');
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'!');
    }

    it("RIS clears both buffers and resets history, modes and saved cursors") {
        check_equal(modes_feed(&terminal, "main\x1b[?1049h\x1b[Halt\x1b[2;4r\x1b[?6h\x1b[4h\x1b" "c"), CLEARTTY_OK);
        check_false(terminal.screen.alternate_active);
        check_false(terminal.screen.origin_mode);
        check_false(terminal.screen.insert_mode);
        check_true(terminal.screen.auto_wrap);
        check_equal(terminal.screen.scroll_bottom, UINT32_C(4));
        check_equal(terminal.screen.history_count, UINT32_C(0));
        check_true(modes_text(&terminal.screen, ""));
        check_equal(modes_feed(&terminal, "\x1b[?47h"), CLEARTTY_OK);
        check_true(modes_text(&terminal.screen, ""));
    }

    it("tracks application keypad modes from split ESC and CSI sequences without restoring saved modes") {
        check_false(terminal.screen.input_modes.application_keypad);
        check_equal(modes_feed(&terminal, "\x1b="), CLEARTTY_OK);
        check_true(terminal.screen.input_modes.application_keypad);
        check_equal(modes_feed(&terminal, "\x1b" "7\x1b>\x1b" "8"), CLEARTTY_OK);
        check_false(terminal.screen.input_modes.application_keypad);
        check_equal(modes_feed(&terminal, "\x1b[?66h\x1b[?1049h\x1b[?1049l"), CLEARTTY_OK);
        check_true(terminal.screen.input_modes.application_keypad);
        check_equal(cleartty_screen_init(cleartty_heap_allocator(), &resized, 3u, 6u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &resized), CLEARTTY_OK);
        check_true(resized.input_modes.application_keypad);
        check_equal(modes_feed(&terminal, "\x1b[?66l\x1b[66h"), CLEARTTY_OK);
        check_false(terminal.screen.input_modes.application_keypad);
        check_equal(modes_feed(&terminal, "\x1b[?66h\x1b" "c"), CLEARTTY_OK);
        check_false(terminal.screen.input_modes.application_keypad);
        cleartty_screen_reset(&resized);
        check_false(resized.input_modes.application_keypad);
    }

    it("tracks global input modes through alternate buffers, resize and reset") {
        check_false(terminal.screen.input_modes.application_cursor);
        check_false(terminal.screen.input_modes.bracketed_paste);
        check_equal(modes_feed(&terminal, "\x1b[?1;2004h\x1b[?1049h\x1b[?1049l"), CLEARTTY_OK);
        check_true(terminal.screen.input_modes.application_cursor);
        check_true(terminal.screen.input_modes.bracketed_paste);
        check_equal(cleartty_screen_init(cleartty_heap_allocator(), &resized, 3u, 6u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &resized), CLEARTTY_OK);
        check_true(resized.input_modes.application_cursor);
        check_true(resized.input_modes.bracketed_paste);
        check_equal(modes_feed(&terminal, "\x1b[?1l"), CLEARTTY_OK);
        check_false(terminal.screen.input_modes.application_cursor);
        check_true(terminal.screen.input_modes.bracketed_paste);
        check_equal(modes_feed(&terminal, "\x1b[?2004l\x1b[1;2004h"), CLEARTTY_OK);
        check_false(terminal.screen.input_modes.application_cursor);
        check_false(terminal.screen.input_modes.bracketed_paste);
        check_equal(modes_feed(&terminal, "\x1b[?1;2004h\x1b" "c"), CLEARTTY_OK);
        check_false(terminal.screen.input_modes.application_cursor);
        check_false(terminal.screen.input_modes.bracketed_paste);
        cleartty_screen_reset(&resized);
        check_false(resized.input_modes.application_cursor);
        check_false(resized.input_modes.bracketed_paste);
    }
}
