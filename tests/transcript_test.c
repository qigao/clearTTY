#include <cleartty/transcript.h>
#include <tinytest.h>
#include <string.h>
#include <core/tstr.h>

static cleartty_status feed(cleartty_terminal *terminal, const char *text) {
    return cleartty_terminal_feed(terminal, (const uint8_t *)text, strlen(text));
}

suite("plain text session archives") {
    static cleartty_terminal source, restored;
    static char large[10001];
    static tstr clusters;
    before_each() {
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &source, 3u, 8u, 16u), CLEARTTY_OK);
    }
    after_each() {
        tstr_free(clusters); clusters = NULL;
        cleartty_terminal_destroy(&restored);
        cleartty_terminal_destroy(&source);
    }
    it("colors imported history and live padding from one session value and rejects transparency") {
        cleartty_terminal_colors colors = cleartty_terminal_colors_defaults();
        colors.foreground = UINT32_C(0x89abcdff); colors.background = UINT32_C(0x123456ff);
        colors.palette.color15 = UINT32_C(0x102030ff);
        check_equal(cleartty_terminal_init_transcript(cleartty_heap_allocator(), &restored, 3u, 5u, 2u, vstr_from_cstr("archive\n"), colors), CLEARTTY_OK);
        check_equal(restored.screen.colors.palette.color15, UINT32_C(0x102030ff));
        for (uint32_t row = 0u; row < restored.screen.rows + restored.screen.history_count; ++row) {
            for (uint32_t col = 0u; col < restored.screen.cols; ++col) {
                const cleartty_cell *cell = cleartty_screen_logical_cell(&restored.screen, row, col);
                check_equal(cleartty_cell_foreground(&restored.screen.dynamic_colors,cell), colors.foreground);
                check_equal(cleartty_cell_background(&restored.screen.dynamic_colors,cell), colors.background);
            }
        }
        check_equal(feed(&restored, "\x1b[0mnew"), CLEARTTY_OK);
        check_equal(cleartty_cell_foreground(&restored.screen.dynamic_colors, &restored.screen.cells[0]), colors.foreground);
        cleartty_terminal_destroy(&restored); colors.selection_background &= UINT32_C(0xffffff00);
        check_equal(cleartty_terminal_init_transcript(cleartty_heap_allocator(), &restored, 3u, 5u, 2u, vstr_from_cstr("archive\n"), colors), CLEARTTY_INVALID_ARGUMENT);
        check_null(restored.screen.cells);
    }
    it("joins soft wraps preserves printed spaces and survives startup clearing") {
        const char *expected = "one  \n1234567890\nlast\n";
        char text[128]; size_t length = 0u;
        check_equal(feed(&source, "one  \r\n1234567890\r\nlast"), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_transcript(&source.screen, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, expected);
        check_equal(length, strlen(expected));
        check_equal(cleartty_terminal_init_transcript(cleartty_heap_allocator(), &restored, 3u, 5u, 2u, vstr_from_cstr(text), cleartty_terminal_colors_defaults()), CLEARTTY_OK);
        check_equal(restored.screen.history_capacity, UINT32_C(4));
        check_equal(restored.screen.history_count, UINT32_C(4));
        check_equal(restored.screen.cursor_row, UINT32_C(0));
        check_equal(cleartty_screen_copy_transcript(&restored.screen, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, expected);
        check_equal(feed(&restored, "\x1b[2J\x1b[Hnew"), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_transcript(&restored.screen, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "one  \n1234567890\nlast\nnew\n");
        check_true(cleartty_screen_scroll_view(&restored.screen, INT64_MAX));
        check_equal(cleartty_screen_view_cell(&restored.screen, 0u, 0u)->codepoint, (uint32_t)'o');
    }
    it("retains original CJK combining and emoji scalars with independent ownership") {
        const char *unicode = "A\xe4\xb8\xad" "e\xcc\x81\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb\n";
        char text[128]; size_t length = 0u; uint32_t rows = 0u;
        check_equal(cleartty_transcript_measure(cleartty_heap_allocator(), vstr_from_cstr(unicode), 4u, &rows), CLEARTTY_OK);
        check_equal(rows, UINT32_C(2));
        check_equal(cleartty_terminal_init_transcript(cleartty_heap_allocator(), &restored, 2u, 4u, 0u, vstr_from_cstr(unicode), cleartty_terminal_colors_defaults()), CLEARTTY_OK);
        cleartty_terminal_destroy(&source);
        check_equal(cleartty_screen_copy_transcript(&restored.screen, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, unicode);
        check_equal(length, strlen(unicode));
    }
    it("captures primary and active alternate text without switching the live bank") {
        char text[128]; size_t length = 0u;
        check_equal(feed(&source, "primary\x1b[?1049h\x1b[Halt  "), CLEARTTY_OK);
        uint64_t generation = source.screen.generation;
        uint32_t row = source.screen.cursor_row, col = source.screen.cursor_col;
        check_equal(cleartty_screen_copy_transcript(&source.screen, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "primary\nalt  \n");
        check_true(source.screen.alternate_active);
        check_equal(source.screen.generation, generation);
        check_equal(source.screen.cursor_row, row);
        check_equal(source.screen.cursor_col, col);
    }
    it("distinguishes empty live padding from explicit blank archival lines") {
        char text[16]; size_t length = 99u; uint32_t rows = 99u;
        check_equal(cleartty_screen_copy_transcript(&source.screen, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, ""); check_equal(length, (size_t)0u);
        check_equal(cleartty_transcript_measure(cleartty_heap_allocator(), vstr_from_cstr(""), 8u, &rows), CLEARTTY_OK);
        check_equal(rows, UINT32_C(0));
        check_equal(cleartty_terminal_init_transcript(cleartty_heap_allocator(), &restored, 2u, 8u, 0u, vstr_from_cstr("\n"), cleartty_terminal_colors_defaults()), CLEARTTY_OK);
        check_equal(restored.screen.history_count, UINT32_C(1));
        check_equal(cleartty_screen_copy_transcript(&restored.screen, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "\n");
    }
    it("counts required bytes and leaves short or invalid export destinations untouched") {
        char text[8] = "guard"; size_t length = 99u;
        check_equal(feed(&source, "abcd"), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_transcript(&source.screen, NULL, 0u, &length), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(length, (size_t)5u);
        check_equal(cleartty_screen_copy_transcript(&source.screen, text, 5u, &length), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(text, "guard");
        check_equal(cleartty_screen_copy_transcript(&source.screen, text, 6u, &length), CLEARTTY_OK);
        check_equal(text, "abcd\n");
        source.screen.cells[0].codepoint = 0x1bu;
        memcpy(text, "guard", 6u); length = 99u;
        check_equal(cleartty_screen_copy_transcript(&source.screen, text, sizeof(text), &length), CLEARTTY_INVALID_DATA);
        check_equal(text, "guard"); check_equal(length, (size_t)99u);
    }
    it("exports the committed prefix after rejecting UTF-8 C1 terminal output") {
        char text[32] = "guard"; size_t length = 99u;
        check_equal(feed(&source, "kept\xc2\x85" "discarded"), CLEARTTY_INVALID_DATA);
        check_equal(cleartty_screen_copy_transcript(&source.screen, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "kept\n"); check_equal(length, (size_t)5u);
        check_equal(cleartty_terminal_init_transcript(cleartty_heap_allocator(), &restored, 3u, 8u, 16u,
            vstr_from_cstr(text), cleartty_terminal_colors_defaults()), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_transcript(&restored.screen, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "kept\n");
    }
    it("rejects malformed UTF8 controls and incomplete lines without publishing output") {
        const char *invalid[] = {"missing LF", "\xc0\xaf\n", "\r\n", "\x1b[2J\n", "\xc2\x85\n", "\xed\xa0\x80\n"};
        for (size_t i = 0u; i < sizeof(invalid)/sizeof(invalid[0]); ++i) {
            uint32_t rows = 77u;
            check_equal(cleartty_transcript_measure(cleartty_heap_allocator(), vstr_from_cstr(invalid[i]), 8u, &rows), CLEARTTY_INVALID_DATA);
            check_equal(rows, UINT32_C(77));
            check_equal(cleartty_terminal_init_transcript(cleartty_heap_allocator(), &restored, 2u, 8u, 0u, vstr_from_cstr(invalid[i]), cleartty_terminal_colors_defaults()), CLEARTTY_INVALID_DATA);
            check_null(restored.screen.cells);
        }
        const char nul[] = {'a', '\0', '\n'};
        uint32_t rows = 77u;
        check_equal(cleartty_transcript_measure(cleartty_heap_allocator(), vstr_from_buf(nul, sizeof(nul)), 8u, &rows), CLEARTTY_INVALID_DATA);
        check_equal(rows, UINT32_C(77));
    }
    it("enforces encoded quota before inspecting an oversized view") {
        uint32_t rows = 77u;
        vstr oversized = vstr_from_buf("x", (size_t)CLEARTTY_TRANSCRIPT_MAX_BYTES+1u);
        check_equal(cleartty_transcript_measure(cleartty_heap_allocator(), oversized, 8u, &rows), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(rows, UINT32_C(77));
    }
    it("accepts exactly the row limit and refuses clipping the next archival row") {
        memset(large, '\n', sizeof(large)); uint32_t rows = 0u;
        check_equal(cleartty_transcript_measure(cleartty_heap_allocator(), vstr_from_buf(large, 10000u), 1u, &rows), CLEARTTY_OK);
        check_equal(rows, UINT32_C(10000));
        check_equal(cleartty_terminal_init_transcript(cleartty_heap_allocator(), &restored, 2u, 1u, 1u, vstr_from_buf(large, 10000u), cleartty_terminal_colors_defaults()), CLEARTTY_OK);
        check_equal(restored.screen.history_count, UINT32_C(10000));
        rows = 77u;
        check_equal(cleartty_transcript_measure(cleartty_heap_allocator(), vstr_from_buf(large, sizeof(large)), 1u, &rows), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(rows, UINT32_C(77));
    }
    it("enforces the history byte limit at wide restoration geometry") {
        memset(large, '\n', 1025u); uint32_t rows = 0u;
        check_equal(cleartty_transcript_measure(cleartty_heap_allocator(), vstr_from_buf(large, 1024u), 4096u, &rows), CLEARTTY_OK);
        check_equal(rows, UINT32_C(1024));
        rows = 77u;
        check_equal(cleartty_transcript_measure(cleartty_heap_allocator(), vstr_from_buf(large, 1025u), 4096u, &rows), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(rows, UINT32_C(77));
    }
    it("rejects an overlong grapheme rather than discarding combining scalars") {
        char cluster[36]; cluster[0] = 'x';
        for (size_t i = 0u; i < 16u; ++i) { cluster[1u+i*2u] = '\xcc'; cluster[2u+i*2u] = '\x81'; }
        cluster[31] = '\n'; uint32_t rows = 0u;
        check_equal(cleartty_transcript_measure(cleartty_heap_allocator(), vstr_from_buf(cluster, 32u), 8u, &rows), CLEARTTY_OK);
        cluster[31] = '\xcc'; cluster[33] = '\n'; rows = 77u;
        check_equal(cleartty_transcript_measure(cleartty_heap_allocator(), vstr_from_buf(cluster, 34u), 8u, &rows), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(rows, UINT32_C(77));
    }
    it("validates the complete retained cluster set before accepting a measured archive") {
        clusters = tstr_new(); check_not_null(clusters);
        for (uint32_t i = 0u; i < CLEARTTY_GRAPHEME_MAX_ENTRIES; ++i) {
            tstr next = tstr_utf8_append_cp(clusters, 0x4e00u+i); check_not_null(next); clusters = next;
            next = tstr_cat(clusters, "\xcc\x81\n"); check_not_null(next); clusters = next;
        }
        uint32_t rows = 0u;
        check_equal(cleartty_transcript_measure(cleartty_heap_allocator(), tstr_to_v(clusters), 4u, &rows), CLEARTTY_OK);
        check_equal(rows, (uint32_t)CLEARTTY_GRAPHEME_MAX_ENTRIES);
        tstr next = tstr_utf8_append_cp(clusters, 0x4e00u+CLEARTTY_GRAPHEME_MAX_ENTRIES); check_not_null(next); clusters = next;
        next = tstr_cat(clusters, "\xcc\x81\n"); check_not_null(next); clusters = next;
        rows = 77u;
        check_equal(cleartty_transcript_measure(cleartty_heap_allocator(), tstr_to_v(clusters), 4u, &rows), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(rows, UINT32_C(77));
        check_equal(cleartty_terminal_init_transcript(cleartty_heap_allocator(), &restored, 3u, 4u, 0u, tstr_to_v(clusters), cleartty_terminal_colors_defaults()), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(restored.screen.cells);
    }
    it("does not archive the unused cell before a wide glyph wraps") {
        char text[64]; size_t length = 0u;
        check_equal(feed(&source, "1234567\xe4\xb8\xad"), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_transcript(&source.screen, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "1234567\xe4\xb8\xad\n");
        check_equal(cleartty_terminal_init_transcript(cleartty_heap_allocator(), &restored, 2u, 5u, 0u, vstr_from_cstr(text), cleartty_terminal_colors_defaults()), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_transcript(&restored.screen, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "1234567\xe4\xb8\xad\n");
    }
}
