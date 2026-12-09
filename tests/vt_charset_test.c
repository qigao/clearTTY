#include <cleartty/terminal.h>
#include <cleartty/render_state.h>
#include <tinytest.h>
#include <string.h>

static cleartty_status charset_feed(cleartty_terminal *terminal, const char *text) {
    size_t index;
    for (index = 0u; text[index] != '\0'; ++index) {
        cleartty_status status = cleartty_terminal_feed(terminal, (const uint8_t *)text + index, 1u);
        if (status != CLEARTTY_OK) return status;
    }
    return CLEARTTY_OK;
}

suite("VT graphic character sets") {
    static cleartty_terminal terminal;
    static cleartty_screen resized;
    static cleartty_render_state state;
    before_each() { check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 3u, 40u, 3u), CLEARTTY_OK); }
    after_each() {
        cleartty_render_state_destroy(&state);
        cleartty_screen_destroy(&resized);
        cleartty_terminal_destroy(&terminal);
    }

    it("maps a traditional DEC frame into Unicode cells and copies its visible characters") {
        char text[128];
        size_t length;
        check_equal(charset_feed(&terminal, "\x1b(0lqqk\r\nx  x\r\nmqqj\x1b(B"), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_text(&terminal.screen, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "\xe2\x94\x8c\xe2\x94\x80\xe2\x94\x80\xe2\x94\x90\r\n"
            "\xe2\x94\x82  \xe2\x94\x82\r\n\xe2\x94\x94\xe2\x94\x80\xe2\x94\x80\xe2\x94\x98");
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->width, (uint8_t)1u);
        check_equal(terminal.screen.cursor_col, UINT32_C(4));
    }

    it("maps junctions and tees as single-column graphic cells") {
        static const uint32_t expected[] = {0x253cu, 0x251cu, 0x2524u, 0x2534u, 0x252cu};
        uint32_t col;
        check_equal(charset_feed(&terminal, "\x1b(0ntuvw"), CLEARTTY_OK);
        for (col = 0u; col < 5u; ++col) {
            check_equal(cleartty_screen_cell(&terminal.screen, 0u, col)->codepoint, expected[col]);
            check_equal(cleartty_screen_cell(&terminal.screen, 0u, col)->width, (uint8_t)1u);
            check_equal((uint8_t)cleartty_cell_is_continuation(cleartty_screen_cell(&terminal.screen, 0u, col)), (uint8_t)0u);
        }
    }

    it("distinguishes visible control pictures from actual control bytes") {
        check_equal(charset_feed(&terminal, "\x1b(0bcdehi\x1b(B"), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, UINT32_C(0x2409));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 1u)->codepoint, UINT32_C(0x240c));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 2u)->codepoint, UINT32_C(0x240d));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 3u)->codepoint, UINT32_C(0x240a));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 4u)->codepoint, UINT32_C(0x2424));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 5u)->codepoint, UINT32_C(0x240b));
        check_equal(terminal.screen.cursor_row, UINT32_C(0));
        check_equal(terminal.screen.cursor_col, UINT32_C(6));
    }

    it("maps math and scan-line symbols while leaving the rest of ASCII intact") {
        static const uint32_t symbols[] = {
            0x20u, 0x25c6u, 0x2592u, 0xb0u, 0xb1u, 0x23bau, 0x23bbu,
            0x23bcu, 0x23bdu, 0x2264u, 0x2265u, 0x3c0u, 0x2260u, 0xa3u, 0xb7u
        };
        size_t index;
        check_equal(charset_feed(&terminal, "\x1b(0_`afgoprsyz{|}~AZ#\x1b(B"), CLEARTTY_OK);
        for (index = 0u; index < sizeof(symbols) / sizeof(symbols[0]); ++index)
            check_equal(cleartty_screen_cell(&terminal.screen, 0u, (uint32_t)index)->codepoint, symbols[index]);
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 15u)->codepoint, (uint32_t)'A');
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 17u)->codepoint, (uint32_t)'#');
    }

    it("uses SO and SI to invoke independent G1 and G0 designations") {
        check_equal(charset_feed(&terminal, "\x1b)0q\x0eq\x0fq\x1b(A#\x1b(B#"), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'q');
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 1u)->codepoint, UINT32_C(0x2500));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 2u)->codepoint, (uint32_t)'q');
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 3u)->codepoint, UINT32_C(0xa3));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 4u)->codepoint, (uint32_t)'#');
    }

    it("supports G2 G3 single shifts and locking invocation without consuming shifts on controls") {
        check_equal(charset_feed(&terminal, "\x1b*0\x1b+A\x1bN\r\x1b[31mq#\x1bO##\x1bnq\x1bo#\x0fq"), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, UINT32_C(0x2500));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 1u)->codepoint, (uint32_t)'#');
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 2u)->codepoint, UINT32_C(0xa3));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 3u)->codepoint, (uint32_t)'#');
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 4u)->codepoint, UINT32_C(0x2500));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 5u)->codepoint, UINT32_C(0xa3));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 6u)->codepoint, (uint32_t)'q');
    }

    it("preserves UTF-8 and consumes a pending single shift on the next decoded glyph") {
        check_equal(charset_feed(&terminal, "\x1b(0\xe4\xb8\xad\xe2\x94\x80\x1b(B\x1b*0\x1bN\xe4\xb8\xadq"), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, UINT32_C(0x4e2d));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 2u)->codepoint, UINT32_C(0x2500));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 3u)->codepoint, UINT32_C(0x4e2d));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 5u)->codepoint, (uint32_t)'q');
    }

    it("saves per-buffer designation and invocation state across 1049 and cursor restore") {
        check_equal(charset_feed(&terminal, "\x1b)0\x0eq\x1b[?1049h\x1b)Bq\x1b" "7\x1b[?1049lq"), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, UINT32_C(0x2500));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 1u)->codepoint, UINT32_C(0x2500));
        check_equal(charset_feed(&terminal, "\x1b[?47h\x1b" "8q"), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 2u)->codepoint, (uint32_t)'q');
    }

    it("copies character state through resize and resets all designations on RIS") {
        check_equal(charset_feed(&terminal, "\x1b)0\x0e\x1b" "7"), CLEARTTY_OK);
        check_equal(cleartty_screen_init(cleartty_heap_allocator(), &resized, 4u, 20u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &resized), CLEARTTY_OK);
        check_equal(resized.charsets.gl, (uint8_t)1u);
        check_equal(resized.charsets.sets[1], (uint8_t)CLEARTTY_CHARSET_DEC_SPECIAL);
        check_equal(resized.saved_cursor[0].charsets.gl, (uint8_t)1u);
        check_equal(charset_feed(&terminal, "\x1b" "cq"), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'q');
        check_equal(terminal.screen.charsets.single_shift, (uint8_t)CLEARTTY_CHARSET_NO_SINGLE_SHIFT);
    }

    it("restores a pending single shift as part of saved cursor state") {
        check_equal(charset_feed(&terminal, "\x1b*0\x1bN\x1b" "7q\x1b" "8qq"), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, UINT32_C(0x2500));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 1u)->codepoint, (uint32_t)'q');
        check_equal(terminal.screen.charsets.single_shift, (uint8_t)CLEARTTY_CHARSET_NO_SINGLE_SHIFT);
    }

    it("consumes unsupported designations and cancellations without changing the current set") {
        check_equal(charset_feed(&terminal, "\x1b(0\x1b(%0q\x1b(Qq\x1b(\x18q\x1b(\x1b(Bq"), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, UINT32_C(0x2500));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 1u)->codepoint, UINT32_C(0x2500));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 2u)->codepoint, UINT32_C(0x2500));
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 3u)->codepoint, (uint32_t)'q');
    }

    it("does not reinterpret old cells or create damage for designation alone") {
        size_t copied;
        uint64_t generation;
        check_equal(charset_feed(&terminal, "q"), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 3u, 40u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        cleartty_render_state_mark_clean(&state);
        generation = terminal.screen.generation;
        check_equal(charset_feed(&terminal, "\x1b(0"), CLEARTTY_OK);
        check_equal(terminal.screen.generation, generation);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)0u);
        check_equal(charset_feed(&terminal, "q"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)1u);
        check_equal(state.cells[0].codepoint, (uint32_t)'q');
        check_equal(state.cells[1].codepoint, UINT32_C(0x2500));
    }
}
