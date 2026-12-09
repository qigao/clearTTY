#include <cleartty/terminal.h>
#include <tinytest.h>
#include <string.h>
#include <core/vstr.h>

static cleartty_status search_feed(cleartty_terminal *terminal, const char *text) {
    return cleartty_terminal_feed(terminal, (const uint8_t *)text, strlen(text));
}

static cleartty_status regex_find(const cleartty_screen *screen, const char *pattern,
    cleartty_search_origin origin, bool backwards, cleartty_search_match *out) {
    uint32_t scalars[CLEARTTY_SEARCH_MAX_CODEPOINTS]; size_t count = 0u;
    vstr text = vstr_from_cstr(pattern);
    while (text.len != 0u) {
        if (count == CLEARTTY_SEARCH_MAX_CODEPOINTS) return CLEARTTY_CAPACITY_EXCEEDED;
        if (!vstr_utf8_next(&text, &scalars[count++])) return CLEARTTY_INVALID_DATA;
    }
    return cleartty_screen_find_regex(screen, scalars, count, origin, backwards, out);
}

suite("literal Unicode terminal search") {
    static cleartty_terminal terminal;
    before_each() { check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 2u, 12u, 3u), CLEARTTY_OK); }
    after_each() { cleartty_terminal_destroy(&terminal); }

    it("finds overlapping occurrences in both directions and wraps exactly once") {
        const uint32_t query[] = {'a', 'b', 'a'};
        cleartty_search_match match;
        cleartty_search_origin origin = {0u, 0u, false};
        check_equal(search_feed(&terminal, "aba ababa\r\naba"), CLEARTTY_OK);
        check_equal(cleartty_screen_find(&terminal.screen, query, 3u, origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_false(match.wrapped);
        check_equal(match.row, UINT32_C(0)); check_equal(match.first_col, UINT32_C(0));
        check_equal(match.last_col, UINT32_C(2));
        origin.exclusive = true;
        check_equal(cleartty_screen_find(&terminal.screen, query, 3u, origin, false, &match), CLEARTTY_OK);
        check_equal(match.first_col, UINT32_C(4));
        origin.col = 7u;
        check_equal(cleartty_screen_find(&terminal.screen, query, 3u, origin, true, &match), CLEARTTY_OK);
        check_equal(match.first_col, UINT32_C(6)); check_false(match.wrapped);
        origin.col = 0u;
        check_equal(cleartty_screen_find(&terminal.screen, query, 3u, origin, true, &match), CLEARTTY_OK);
        check_true(match.wrapped); check_equal(match.row, UINT32_C(1));
        origin.row = 1u; origin.col = 11u;
        check_equal(cleartty_screen_find(&terminal.screen, query, 3u, origin, false, &match), CLEARTTY_OK);
        check_true(match.wrapped); check_equal(match.row, UINT32_C(0));
    }
    it("matches Chinese and emoji across whole wide cells while skipping continuations") {
        const uint32_t query[] = {0x4e2du, 0x1f600u};
        cleartty_search_match match;
        cleartty_search_origin origin = {0u, 0u, false};
        check_equal(search_feed(&terminal, "A\xe4\xb8\xad\xf0\x9f\x98\x80" "B"), CLEARTTY_OK);
        check_equal(cleartty_screen_find(&terminal.screen, query, 2u, origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.first_col, UINT32_C(1));
        check_equal(match.last_col, UINT32_C(4));
        origin.col = 2u;
        check_equal(cleartty_screen_find(&terminal.screen, query + 1u, 1u, origin, false, &match), CLEARTTY_OK);
        check_equal(match.first_col, UINT32_C(3)); check_equal(match.last_col, UINT32_C(4));
    }
    it("uses chronological ring history without changing the viewport or damage") {
        const uint32_t oldest[] = {'C'}, evicted[] = {'A'};
        cleartty_search_origin origin = {4u, 0u, false};
        cleartty_search_match match;
        uint64_t generation;
        check_equal(search_feed(&terminal, "A\r\nB\r\nC\r\nD\r\nE\r\nF\r\nG"), CLEARTTY_OK);
        check_equal(terminal.screen.history_count, UINT32_C(3));
        check_true(cleartty_screen_scroll_view(&terminal.screen, 2));
        generation = terminal.screen.generation;
        check_equal(cleartty_screen_find(&terminal.screen, oldest, 1u, origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_true(match.wrapped); check_equal(match.row, UINT32_C(0));
        check_equal(cleartty_screen_find(&terminal.screen, evicted, 1u, origin, true, &match), CLEARTTY_OK);
        check_false(match.found);
        check_equal(terminal.screen.view_offset, UINT32_C(2));
        check_equal(terminal.screen.generation, generation);
    }
    it("matches soft continuations while hard boundaries remain separate and case sensitive") {
        const uint32_t crossing[] = {'b', 'c'}, same_row[] = {'a', 'b'}, upper[] = {'A', 'B'};
        cleartty_search_origin origin = {0u, 0u, false};
        cleartty_search_match match;
        check_equal(search_feed(&terminal, "0123456789abc"), CLEARTTY_OK);
        check_equal(cleartty_screen_find(&terminal.screen, crossing, 2u, origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.row, UINT32_C(0));
        check_equal(match.first_col, UINT32_C(11)); check_equal(match.last_row, UINT32_C(1));
        check_equal(match.last_col, UINT32_C(0));
        check_equal(cleartty_screen_find(&terminal.screen, same_row, 2u, origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.first_col, UINT32_C(10));
        check_equal(cleartty_screen_find(&terminal.screen, upper, 2u, origin, false, &match), CLEARTTY_OK);
        check_false(match.found);
        cleartty_screen_reset(&terminal.screen);
        check_equal(search_feed(&terminal, "0123456789ab\r\nc"), CLEARTTY_OK);
        check_equal(cleartty_screen_find(&terminal.screen, crossing, 2u, origin, false, &match), CLEARTTY_OK);
        check_false(match.found);
    }
    it("keeps overlapping cross-row matches ordered by their start in both directions") {
        const uint32_t query[] = {'a','b','a'}; cleartty_search_match match;
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 2u, 4u, 3u), CLEARTTY_OK);
        check_equal(search_feed(&terminal, "ababababa"), CLEARTTY_OK);
        cleartty_search_origin origin = {0u, 0u, true};
        check_equal(cleartty_screen_find(&terminal.screen, query, 3u, origin, false, &match), CLEARTTY_OK);
        check_equal(match.row, UINT32_C(0)); check_equal(match.first_col, UINT32_C(2));
        check_equal(match.last_row, UINT32_C(1)); check_equal(match.last_col, UINT32_C(0));
        check_false(match.wrapped);
        origin.row = 1u; origin.col = 1u;
        check_equal(cleartty_screen_find(&terminal.screen, query, 3u, origin, true, &match), CLEARTTY_OK);
        check_equal(match.row, UINT32_C(1)); check_equal(match.first_col, UINT32_C(0));
        check_equal(match.last_row, UINT32_C(1)); check_equal(match.last_col, UINT32_C(2));
        origin.row = origin.col = 0u;
        check_equal(cleartty_screen_find(&terminal.screen, query, 3u, origin, true, &match), CLEARTTY_OK);
        check_true(match.wrapped); check_equal(match.row, UINT32_C(1));
        check_equal(match.first_col, UINT32_C(2)); check_equal(match.last_row, UINT32_C(2));
    }
    it("matches original graphemes across a wide wrap without searching the padding cell") {
        const uint32_t query[] = {'g',0x4e2du,'e',0x301u}, padded[] = {'g',' ',0x4e2du};
        cleartty_search_match match; cleartty_search_origin origin = {0u,0u,false};
        cleartty_terminal_destroy(&terminal); check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 8u), CLEARTTY_OK);
        check_equal(search_feed(&terminal, "abcdefg\xe4\xb8\xad" "e\xcc\x81"), CLEARTTY_OK);
        check_equal(cleartty_screen_find(&terminal.screen, query, 4u, origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.first_col, UINT32_C(6));
        check_equal(match.last_row, UINT32_C(1)); check_equal(match.last_col, UINT32_C(2));
        check_equal(cleartty_screen_find(&terminal.screen, padded, 3u, origin, false, &match), CLEARTTY_OK);
        check_false(match.found);
        cleartty_screen_reset(&terminal.screen); check_equal(search_feed(&terminal, "a"), CLEARTTY_OK);
        const uint32_t spaces[] = {'a',' '};
        check_equal(cleartty_screen_find(&terminal.screen, spaces, 2u, origin, false, &match), CLEARTTY_OK);
        check_false(match.found);
        check_equal(search_feed(&terminal, " "), CLEARTTY_OK);
        check_equal(cleartty_screen_find(&terminal.screen, spaces, 2u, origin, false, &match), CLEARTTY_OK);
        check_true(match.found);
    }
    it("finds the maximum query across256 one-column history rows and copies it without inserted breaks") {
        uint32_t query[CLEARTTY_SEARCH_MAX_CODEPOINTS]; char text[CLEARTTY_SEARCH_MAX_CODEPOINTS + 1u], copied[sizeof(text)];
        cleartty_search_match match; cleartty_search_origin origin = {0u,0u,false}; size_t length;
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 2u, 1u, CLEARTTY_SEARCH_MAX_CODEPOINTS), CLEARTTY_OK);
        for (unsigned i = 0u; i < CLEARTTY_SEARCH_MAX_CODEPOINTS; ++i) { query[i] = 'a'; text[i] = 'a'; }
        query[CLEARTTY_SEARCH_MAX_CODEPOINTS - 1u] = 'b'; text[CLEARTTY_SEARCH_MAX_CODEPOINTS - 1u] = 'b';
        text[CLEARTTY_SEARCH_MAX_CODEPOINTS] = '\0'; check_equal(search_feed(&terminal, text), CLEARTTY_OK);
        check_equal(cleartty_screen_find(&terminal.screen, query, CLEARTTY_SEARCH_MAX_CODEPOINTS, origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.row, UINT32_C(0));
        check_equal(match.last_row, (uint32_t)CLEARTTY_SEARCH_MAX_CODEPOINTS - 1u);
        cleartty_selection selection = {match.row, match.first_col, match.last_row, match.last_col, true, false};
        check_equal(cleartty_screen_copy_logical_lines(&terminal.screen, &selection, copied, sizeof(copied), &length), CLEARTTY_OK);
        check_equal(copied, text); check_equal(length, (size_t)CLEARTTY_SEARCH_MAX_CODEPOINTS);
    }
    it("reports invalid wrap metadata without replacing the caller's match") {
        const uint32_t query[] = {'x'}; cleartty_search_origin origin = {0u,0u,false};
        cleartty_search_match match = {99u,98u,97u,true,true,96u};
        terminal.screen.row_states[0].wrap_at = terminal.screen.cols + 1u;
        check_equal(cleartty_screen_find(&terminal.screen, query, 1u, origin, false, &match), CLEARTTY_INVALID_DATA);
        check_equal(match.row, UINT32_C(99)); check_equal(match.last_row, UINT32_C(96));
    }
    it("isolates alternate content and exposes primary content again after leaving") {
        const uint32_t main_text[] = {'m', 'a', 'i', 'n'}, alt_text[] = {'a', 'l', 't'};
        cleartty_search_origin origin = {0u, 0u, false};
        cleartty_search_match match;
        check_equal(search_feed(&terminal, "main\x1b[?1049halt"), CLEARTTY_OK);
        check_equal(cleartty_screen_find(&terminal.screen, main_text, 4u, origin, false, &match), CLEARTTY_OK);
        check_false(match.found);
        check_equal(cleartty_screen_find(&terminal.screen, alt_text, 3u, origin, true, &match), CLEARTTY_OK);
        check_true(match.found);
        check_equal(search_feed(&terminal, "\x1b[?1049l"), CLEARTTY_OK);
        check_equal(cleartty_screen_find(&terminal.screen, main_text, 4u, origin, false, &match), CLEARTTY_OK);
        check_true(match.found);
    }
    it("handles a maximum-length repeated prefix without losing its final occurrence") {
        uint32_t query[CLEARTTY_SEARCH_MAX_CODEPOINTS];
        char text[302];
        cleartty_search_match match;
        cleartty_search_origin origin = {0u, 0u, false};
        size_t index;
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 512u), CLEARTTY_OK);
        for (index = 0u; index < CLEARTTY_SEARCH_MAX_CODEPOINTS; ++index) query[index] = 'a';
        query[CLEARTTY_SEARCH_MAX_CODEPOINTS - 1u] = 'b';
        memset(text, 'a', 300u); text[300] = 'b'; text[301] = '\0';
        check_equal(search_feed(&terminal, text), CLEARTTY_OK);
        check_equal(cleartty_screen_find(&terminal.screen, query, CLEARTTY_SEARCH_MAX_CODEPOINTS,
            origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.first_col, UINT32_C(45));
        check_equal(match.last_col, UINT32_C(300));
    }
    it("leaves result and state intact for invalid queries and coordinates") {
        uint32_t query[CLEARTTY_SEARCH_MAX_CODEPOINTS + 1] = {'a'};
        cleartty_search_match match = {99u, 98u, 97u, true, true, 0u};
        cleartty_search_origin origin = {0u, 0u, false};
        uint64_t generation = terminal.screen.generation;
        check_equal(cleartty_screen_find(&terminal.screen, query, sizeof(query) / sizeof(query[0]),
            origin, false, &match), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_screen_find(&terminal.screen, query, 0u, origin, false, &match), CLEARTTY_INVALID_ARGUMENT);
        origin.col = UINT32_MAX;
        check_equal(cleartty_screen_find(&terminal.screen, query, 1u, origin, false, &match), CLEARTTY_INVALID_ARGUMENT);
        origin.col = 0u; query[0] = 0xd800u;
        check_equal(cleartty_screen_find(&terminal.screen, query, 1u, origin, false, &match), CLEARTTY_INVALID_DATA);
        query[0] = '\n';
        check_equal(cleartty_screen_find(&terminal.screen, query, 1u, origin, false, &match), CLEARTTY_INVALID_DATA);
        check_equal(match.row, UINT32_C(99)); check_equal(match.first_col, UINT32_C(98));
        check_true(match.found); check_true(match.wrapped);
        check_equal(terminal.screen.generation, generation);
    }
    it("rejects invalid input scalars without inserting replacement text") {
        const uint32_t query[] = {0xfffdu};
        cleartty_search_match match;
        cleartty_search_origin origin = {0u, 0u, false};
        check_equal(cleartty_screen_put(&terminal.screen, 0x110000u), CLEARTTY_INVALID_DATA);
        check_equal(cleartty_screen_find(&terminal.screen, query, 1u, origin, false, &match), CLEARTTY_OK);
        check_false(match.found);
    }
    it("TRE matches POSIX alternatives classes repetitions and complete logical anchors") {
        cleartty_search_match match; cleartty_search_origin origin = {0u,0u,false};
        check_equal(search_feed(&terminal, "ab123\r\ncd45\r\nab1\r\nZab123"), CLEARTTY_OK);
        check_equal(regex_find(&terminal.screen, "^(ab|cd)[0-9]{2,3}$", origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.row, UINT32_C(0)); check_equal(match.last_col, UINT32_C(4));
        origin = (cleartty_search_origin){match.row,match.first_col,true};
        check_equal(regex_find(&terminal.screen, "^(ab|cd)[0-9]{2,3}$", origin, false, &match), CLEARTTY_OK);
        check_equal(match.row, UINT32_C(1)); check_equal(match.last_col, UINT32_C(3));
        origin.row = 3u; origin.col = 1u;
        check_equal(regex_find(&terminal.screen, "^ab123$", origin, false, &match), CLEARTTY_OK);
        check_true(match.wrapped); check_equal(match.row, UINT32_C(0));
    }
    it("TRE joins soft wraps without wide padding and exports original complete graphemes") {
        cleartty_search_match match; cleartty_search_origin origin = {0u,0u,false}; char copied[64]; size_t length;
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 3u, 8u, 3u), CLEARTTY_OK);
        check_equal(search_feed(&terminal, "abcdefg\xe4\xb8\xad" "e\xcc\x81 tail"), CLEARTTY_OK);
        check_equal(regex_find(&terminal.screen, "g\xe4\xb8\xad" "e.", origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.row, UINT32_C(0)); check_equal(match.first_col, UINT32_C(6));
        check_equal(match.last_row, UINT32_C(1)); check_equal(match.last_col, UINT32_C(2));
        cleartty_selection selected = {match.row,match.first_col,match.last_row,match.last_col,true, false};
        check_equal(cleartty_screen_copy_logical_lines(&terminal.screen, &selected, copied, sizeof(copied), &length), CLEARTTY_OK);
        check_equal(copied, "g\xe4\xb8\xad" "e\xcc\x81");
        check_equal(regex_find(&terminal.screen, "g \xe4\xb8\xad", origin, false, &match), CLEARTTY_OK);
        check_false(match.found);
        cleartty_screen_reset(&terminal.screen);
        check_equal(search_feed(&terminal, "abcdefg\r\n\xe4\xb8\xad"), CLEARTTY_OK);
        check_equal(regex_find(&terminal.screen, "g.*\xe4\xb8\xad", origin, false, &match), CLEARTTY_OK);
        check_false(match.found);
    }
    it("TRE defines UTF-16 emoji matching while selecting whole wide owners") {
        cleartty_search_match match; cleartty_search_origin origin = {0u,0u,false};
        check_equal(search_feed(&terminal, "\xf0\x9f\x98\x80"), CLEARTTY_OK);
        check_equal(regex_find(&terminal.screen, "^.$", origin, false, &match), CLEARTTY_OK); check_false(match.found);
        check_equal(regex_find(&terminal.screen, "^..$", origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.first_col, UINT32_C(0)); check_equal(match.last_col, UINT32_C(1));
        check_equal(regex_find(&terminal.screen, ".", origin, false, &match), CLEARTTY_OK);
        check_equal(match.last_col, UINT32_C(1));
        check_equal(search_feed(&terminal, "\xf0\x9f\x98\x80" "e\xcc\x81"), CLEARTTY_OK);
        check_equal(regex_find(&terminal.screen, "^(\xf0\x9f\x98\x80)+e.$", origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.last_col, UINT32_C(4));
    }
    it("TRE enumerates leftmost-longest nonoverlapping hits in both directions and wraps once") {
        cleartty_search_match match; cleartty_search_origin origin = {0u,0u,false};
        check_equal(search_feed(&terminal, "ababa ababa"), CLEARTTY_OK);
        check_equal(regex_find(&terminal.screen, "a|aba", origin, false, &match), CLEARTTY_OK);
        check_equal(match.first_col, UINT32_C(0)); check_equal(match.last_col, UINT32_C(2));
        origin.exclusive = true;
        check_equal(regex_find(&terminal.screen, "aba", origin, false, &match), CLEARTTY_OK);
        check_equal(match.first_col, UINT32_C(6)); check_false(match.wrapped);
        origin.col = 6u;
        check_equal(regex_find(&terminal.screen, "aba", origin, true, &match), CLEARTTY_OK);
        check_equal(match.first_col, UINT32_C(0)); check_false(match.wrapped);
        origin.col = 0u;
        check_equal(regex_find(&terminal.screen, "aba", origin, true, &match), CLEARTTY_OK);
        check_equal(match.first_col, UINT32_C(6)); check_true(match.wrapped);
    }
    it("TRE skips zero-width results with bounded forward progress") {
        cleartty_search_match match; cleartty_search_origin origin = {0u,0u,false};
        check_equal(search_feed(&terminal, "ba"), CLEARTTY_OK);
        check_equal(regex_find(&terminal.screen, "a*", origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.first_col, UINT32_C(1));
        check_equal(regex_find(&terminal.screen, "^|$", origin, false, &match), CLEARTTY_OK); check_false(match.found);
        check_equal(regex_find(&terminal.screen, "^|a", origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.first_col, UINT32_C(1));
        cleartty_screen_reset(&terminal.screen);
        check_equal(regex_find(&terminal.screen, "^$", origin, false, &match), CLEARTTY_OK); check_false(match.found);
    }
    it("TRE does not treat suffix origins as new beginning-of-line positions") {
        cleartty_search_match match; cleartty_search_origin origin = {0u,0u,true};
        check_equal(search_feed(&terminal, "fooXfoo"), CLEARTTY_OK);
        check_equal(regex_find(&terminal.screen, "^foo|foo$", origin, false, &match), CLEARTTY_OK);
        check_equal(match.first_col, UINT32_C(4)); check_false(match.wrapped);
        check_equal(regex_find(&terminal.screen, "^foo", origin, false, &match), CLEARTTY_OK);
        check_equal(match.first_col, UINT32_C(0)); check_true(match.wrapped);
    }
    it("TRE rejects invalid patterns unsupported matchers and malformed screen data transactionally") {
        static const char *patterns[] = {"[", "a{256}", "(a)\\1", "a{~1}", "\\bword", "\\B", "\\<a", "a\\>"};
        cleartty_search_match match = {99u,98u,97u,true,true,96u}; cleartty_search_origin origin = {0u,0u,false};
        uint64_t generation = terminal.screen.generation;
        for (size_t i = 0u; i < sizeof(patterns) / sizeof(patterns[0]); ++i) {
            check_equal(regex_find(&terminal.screen, patterns[i], origin, false, &match), CLEARTTY_INVALID_DATA);
            check_equal(match.row, UINT32_C(99)); check_equal(match.last_row, UINT32_C(96));
        }
        check_equal(terminal.screen.generation, generation);
        check_equal(search_feed(&terminal, "x"), CLEARTTY_OK);
        terminal.screen.cells[0].codepoint = CLEARTTY_GRAPHEME_HANDLE_BASE + CLEARTTY_GRAPHEME_MAX_ENTRIES;
        check_equal(regex_find(&terminal.screen, ".", origin, false, &match), CLEARTTY_INVALID_DATA);
        check_equal(match.row, UINT32_C(99));
        terminal.screen.cells[0].codepoint = 'x'; terminal.screen.row_states[0].used = terminal.screen.cols + 1u;
        check_equal(regex_find(&terminal.screen, ".", origin, false, &match), CLEARTTY_INVALID_DATA);
        check_equal(match.row, UINT32_C(99));
    }
    it("TRE bounds query scalars and rejects invalid coordinates controls and Unicode") {
        uint32_t pattern[CLEARTTY_SEARCH_MAX_CODEPOINTS + 1];
        cleartty_search_match match = {99u,98u,97u,true,true,96u}; cleartty_search_origin origin = {0u,0u,false};
        for (size_t i = 0u; i < CLEARTTY_SEARCH_MAX_CODEPOINTS + 1u; ++i) pattern[i] = 'a';
        check_equal(cleartty_screen_find_regex(&terminal.screen, pattern, CLEARTTY_SEARCH_MAX_CODEPOINTS + 1u,
            origin, false, &match), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_screen_find_regex(&terminal.screen, pattern, 0u, origin, false, &match), CLEARTTY_INVALID_ARGUMENT);
        pattern[0] = 0xd800u;
        check_equal(cleartty_screen_find_regex(&terminal.screen, pattern, 1u, origin, false, &match), CLEARTTY_INVALID_DATA);
        pattern[0] = '\n';
        check_equal(cleartty_screen_find_regex(&terminal.screen, pattern, 1u, origin, false, &match), CLEARTTY_INVALID_DATA);
        origin.row = UINT32_MAX; pattern[0] = 'a';
        check_equal(cleartty_screen_find_regex(&terminal.screen, pattern, 1u, origin, false, &match), CLEARTTY_INVALID_ARGUMENT);
        check_equal(match.row, UINT32_C(99));
    }
    it("TRE distinguishes printed spaces from grid padding and propagates late source errors") {
        cleartty_search_match match = {99u,98u,97u,true,true,96u}; cleartty_search_origin origin = {0u,0u,false};
        check_equal(search_feed(&terminal, "x  "), CLEARTTY_OK);
        check_equal(regex_find(&terminal.screen, " +$", origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.first_col, UINT32_C(1)); check_equal(match.last_col, UINT32_C(2));
        terminal.screen.cells[2].width = 0u; match.row = 99u;
        check_equal(regex_find(&terminal.screen, "z", origin, false, &match), CLEARTTY_INVALID_DATA);
        check_equal(match.row, UINT32_C(99));
        terminal.screen.cells[2].width = 1u;
        check_equal(regex_find(&terminal.screen, " +x", origin, false, &match), CLEARTTY_OK); check_false(match.found);
        cleartty_screen_reset(&terminal.screen);
        check_equal(search_feed(&terminal, "x"), CLEARTTY_OK);
        check_equal(regex_find(&terminal.screen, " +$", origin, false, &match), CLEARTTY_OK); check_false(match.found);
    }
    it("TRE streams matches longer than the query budget through retained history") {
        cleartty_search_match match; cleartty_search_origin origin = {0u,0u,false}; char text[514];
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 2u, 1u, 600u), CLEARTTY_OK);
        memset(text, 'a', sizeof(text) - 2u); text[sizeof(text) - 2u] = 'b'; text[sizeof(text) - 1u] = '\0';
        check_equal(search_feed(&terminal, text), CLEARTTY_OK);
        check_equal(regex_find(&terminal.screen, "^a+b$", origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.row, UINT32_C(0)); check_equal(match.last_row, UINT32_C(512));
        check_equal(match.last_col, UINT32_C(0));
        uint32_t maximum[CLEARTTY_SEARCH_MAX_CODEPOINTS];
        for (size_t i = 0u; i < CLEARTTY_SEARCH_MAX_CODEPOINTS; ++i) maximum[i] = 'a';
        check_equal(cleartty_screen_find_regex(&terminal.screen, maximum, CLEARTTY_SEARCH_MAX_CODEPOINTS,
            origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.row, UINT32_C(0)); check_equal(match.last_row, UINT32_C(255));
        check_equal(search_feed(&terminal, "\x1b[?1049halt"), CLEARTTY_OK);
        check_equal(regex_find(&terminal.screen, "^a+b$", origin, false, &match), CLEARTTY_OK); check_false(match.found);
        check_equal(search_feed(&terminal, "\x1b[?1049l"), CLEARTTY_OK);
        check_equal(regex_find(&terminal.screen, "^a+b$", origin, false, &match), CLEARTTY_OK); check_true(match.found);
    }
    it("TRE rejects excessive counted expansion before compilation without charging class literals") {
        cleartty_search_match match = {99u,98u,97u,true,true,96u}; cleartty_search_origin origin = {0u,0u,false};
        check_equal(regex_find(&terminal.screen, "(a{255}){255}", origin, false, &match), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(regex_find(&terminal.screen, "a{255}b{255}", origin, false, &match), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(regex_find(&terminal.screen, "(a{255}){16,}", origin, false, &match), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(regex_find(&terminal.screen, "[\\](a{255}){255}", origin, false, &match), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(regex_find(&terminal.screen, "[[:digit:X](a{255}){255}", origin, false, &match), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(match.row, UINT32_C(99)); check_equal(match.last_row, UINT32_C(96));
        check_equal(search_feed(&terminal, "{255}"), CLEARTTY_OK);
        check_equal(regex_find(&terminal.screen, "\\{255\\}", origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.last_col, UINT32_C(4));
        check_equal(regex_find(&terminal.screen, "[[:digit:]{255}]+", origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.last_col, UINT32_C(4));
        check_equal(regex_find(&terminal.screen, "[^]{255}]+", origin, false, &match), CLEARTTY_OK);
        check_false(match.found);
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 2u, 12u, 32u), CLEARTTY_OK);
        char text[256]; memset(text, 'a', sizeof(text) - 1u); text[sizeof(text) - 1u] = '\0';
        check_equal(search_feed(&terminal, text), CLEARTTY_OK);
        check_equal(regex_find(&terminal.screen, "a{255}", origin, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.last_row, UINT32_C(21)); check_equal(match.last_col, UINT32_C(2));
    }
}
