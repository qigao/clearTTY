#include <cleartty/terminal.h>
#include <cleartty/render.h>
#include <tinytest.h>
#include <string.h>
#include "allocation_fixture.h"

suite("grapheme allocation ownership") {
    static allocation_probe source_memory, destination_memory;
    static gty_grapheme_store *source, *destination;
    static gty_terminal seed;
    static uint32_t handle;
    static gty_grapheme_metadata metadata;
    before_each() {
        source = destination = NULL; seed = (gty_terminal){0};
        source_memory = destination_memory = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        check_equal(gty_terminal_init(gty_heap_allocator(), &seed, 2u, 8u), GTY_OK);
        /* Only the protocol placeholder retains palette indices. */
        const uint8_t text[] = "\x1b[2;3;9;4:5;38;5;196;58;5;33m\xf4\x8e\xbb\xae\xcc\x81";
        check_equal(gty_terminal_feed(&seed, text, sizeof(text)-1u), GTY_OK);
        handle = seed.screen.cells[0].codepoint;
        check_equal(gty_grapheme_get_metadata(seed.screen.graphemes, &handle, &metadata), GTY_OK);
        check_equal(metadata.foreground_index, UINT32_C(196)); check_equal(metadata.underline_index, UINT32_C(33));
        check_equal(metadata.attributes,(uint32_t)(GTY_TEXT_FAINT|GTY_TEXT_ITALIC|GTY_TEXT_STRIKETHROUGH|(4u<<GTY_TEXT_UNDERLINE_SHIFT)));
    }
    after_each() {
        gty_grapheme_store_destroy(destination); destination = NULL;
        gty_grapheme_store_destroy(source); source = NULL;
        gty_terminal_destroy(&seed);
        check_equal(source_memory.used, (size_t)0u); check_equal(source_memory.live, (size_t)0u);
        check_equal(destination_memory.used, (size_t)0u); check_equal(destination_memory.live, (size_t)0u);
    }
    for (unsigned missing = 0u; missing < 3u; ++missing) {
    it("rejects an incomplete explicit allocator and clears output missing=%u", missing) {
        stl_allocator allocator = allocation_probe_allocator(&destination_memory);
        if (missing != 2u) allocator.allocate = NULL;
        if (missing != 1u) allocator.deallocate = NULL;
        destination = seed.screen.graphemes; /* Borrowed sentinel, never transferred. */
        gty_status status = gty_grapheme_store_create(allocator, &destination);
        bool cleared = destination == NULL; destination = NULL;
        check_equal(status, GTY_INVALID_ARGUMENT); check_true(cleared);
        check_equal(destination_memory.calls, (size_t)0u);
        check_equal(gty_grapheme_store_create(allocator, NULL), GTY_INVALID_ARGUMENT);
    }
    }
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    it("propagates one selected store allocation failure without retry capacity=%u", capacity) {
        destination_memory.fail_at = 1u;
        destination_memory.failure = capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY;
        check_equal(gty_grapheme_store_create(allocation_probe_allocator(&destination_memory), &destination),
            capacity != 0u ? GTY_CAPACITY_EXCEEDED : GTY_OUT_OF_MEMORY);
        check_null(destination); check_equal(destination_memory.calls, (size_t)1u);
        check_equal(destination_memory.used, (size_t)0u);
    }
    }
    it("copies text and metadata while retaining its independent allocator after the source dies") {
        stl_allocator selected = allocation_probe_allocator(&source_memory);
        check_equal(gty_grapheme_store_create(selected, &source), GTY_OK);
        selected = allocation_probe_allocator(&destination_memory);
        check_equal(gty_grapheme_store_create(selected, &destination), GTY_OK);
        selected = (stl_allocator){0}; /* Neither owner borrows this descriptor. */
        check_equal(source_memory.calls, (size_t)1u); check_equal(destination_memory.calls, (size_t)1u);
        check_equal(source_memory.live, (size_t)1u); check_equal(destination_memory.live, (size_t)1u);
        size_t retained = destination_memory.used; check_greater(retained, (size_t)0u);
        source_memory.fail_at = destination_memory.fail_at = 2u;
        check_equal(gty_grapheme_store_copy(source, seed.screen.graphemes), GTY_OK);
        check_equal(gty_grapheme_store_copy(destination, source), GTY_OK);
        gty_grapheme_view original, copied;
        check_equal(gty_grapheme_decode(source, &handle, &original), GTY_OK);
        check_equal(gty_grapheme_decode(destination, &handle, &copied), GTY_OK);
        check_true(original.scalars != copied.scalars);
        gty_grapheme_store_clear(source); gty_grapheme_store_destroy(source); source = NULL;
        gty_terminal_destroy(&seed);
        const uint32_t expected[] = {0x10eeeeu, 0x301u};
        check_equal(gty_grapheme_decode(destination, &handle, &copied), GTY_OK);
        check_equal(copied.length, (size_t)2u); check_equal(copied.scalars, expected, sizeof(expected));
        gty_grapheme_metadata actual;
        check_equal(gty_grapheme_get_metadata(destination, &handle, &actual), GTY_OK);
        check_equal(actual.foreground_index, metadata.foreground_index);
        check_equal(actual.underline_index, metadata.underline_index);
        check_equal(actual.underline_color, metadata.underline_color);
        check_equal(actual.attributes, metadata.attributes);
        check_equal(source_memory.used, (size_t)0u); check_equal(destination_memory.used, retained);
        check_equal(gty_grapheme_store_copy(destination, NULL), GTY_OK);
        check_equal(gty_grapheme_decode(destination, &handle, &copied), GTY_INVALID_DATA);
        check_equal(source_memory.calls, (size_t)1u); check_equal(destination_memory.calls, (size_t)1u);
        check_equal(destination_memory.used, retained);
    }
    it("keeps allocator ownership through repeated clear copy and rejected self-copy") {
        check_equal(gty_grapheme_store_create(allocation_probe_allocator(&destination_memory), &destination), GTY_OK);
        size_t retained = destination_memory.used; destination_memory.fail_at = 2u;
        for (unsigned i = 0u; i < 4u; ++i) {
            check_equal(gty_grapheme_store_copy(destination, seed.screen.graphemes), GTY_OK);
            check_equal(gty_grapheme_store_copy(destination, destination), GTY_INVALID_ARGUMENT);
            gty_grapheme_view view;
            check_equal(gty_grapheme_decode(destination, &handle, &view), GTY_OK);
            gty_grapheme_store_clear(destination);
            check_equal(gty_grapheme_decode(destination, &handle, &view), GTY_INVALID_DATA);
            check_equal(destination_memory.used, retained);
        }
        check_equal(destination_memory.calls, (size_t)1u);
    }
    it("imports into independent storage without allocating or adopting the source allocator") {
        check_equal(gty_grapheme_store_create(allocation_probe_allocator(&source_memory), &source), GTY_OK);
        check_equal(gty_grapheme_store_create(allocation_probe_allocator(&destination_memory), &destination), GTY_OK);
        check_equal(gty_grapheme_store_copy(source, seed.screen.graphemes), GTY_OK);
        source_memory.fail_at = destination_memory.fail_at = 2u;
        gty_cell roots[1] = {0};
        check_equal(gty_grapheme_store_import(destination, roots, 1u, source, handle, &roots[0].codepoint), GTY_OK);
        gty_grapheme_store_destroy(source); source = NULL; gty_terminal_destroy(&seed);
        gty_grapheme_view view; const uint32_t expected[] = {0x10eeeeu, 0x301u};
        check_equal(gty_grapheme_decode(destination, &roots[0].codepoint, &view), GTY_OK);
        check_equal(view.length, (size_t)2u); check_equal(view.scalars, expected, sizeof(expected));
        gty_grapheme_metadata actual;
        check_equal(gty_grapheme_get_metadata(destination, &roots[0].codepoint, &actual), GTY_OK);
        check_equal(actual.foreground_index, metadata.foreground_index);
        check_equal(actual.underline_index, metadata.underline_index);
        check_equal(actual.underline_color, metadata.underline_color);
        check_equal(actual.attributes, metadata.attributes);
        check_equal(source_memory.calls, (size_t)1u); check_equal(destination_memory.calls, (size_t)1u);
    }
}

static bool cluster_is(const gty_screen *screen, uint32_t row, uint32_t col,
    const uint32_t *scalars, size_t length) {
    gty_grapheme_view text;
    const gty_cell *cell = gty_screen_cell(screen, row, col);
    return cell != NULL && gty_grapheme_decode(screen->graphemes, &cell->codepoint, &text) == GTY_OK &&
        text.length == length && memcmp(text.scalars, scalars, length * sizeof(*scalars)) == 0;
}
static bool copy_is(const gty_screen *screen, const char *expected) {
    char buffer[1024]; size_t length;
    return gty_screen_copy_text(screen, buffer, sizeof(buffer), &length) == GTY_OK &&
        length == strlen(expected) && memcmp(buffer, expected, length + 1u) == 0;
}

suite("bounded Unicode grapheme cells") {
    static gty_terminal terminal;
    static gty_screen resized;
    static gty_render_state snapshot, composite;
    before_each() { check_equal(gty_terminal_init_with_history(gty_heap_allocator(), &terminal, 3u, 8u, 4u), GTY_OK); }
    after_each() {
        gty_render_state_destroy(&composite); gty_render_state_destroy(&snapshot);
        gty_screen_destroy(&resized); gty_terminal_destroy(&terminal);
    }
    it("joins UTF-8 across every feed boundary and exports original scalar order") {
        const uint8_t input[] = "e\xcc\x81\xcc\xa7X";
        const uint32_t expected[] = {'e', 0x301u, 0x327u};
        const uint32_t query[] = {0x301u, 0x327u, 'X'};
        gty_search_match match; gty_selection selection = {0};
        gty_search_origin origin = {0u, 0u, false};
        size_t index, length; char text[32];
        for (index = 0u; index < sizeof(input) - 1u; ++index)
            check_equal(gty_terminal_feed(&terminal, input + index, 1u), GTY_OK);
        check_true(cluster_is(&terminal.screen, 0u, 0u, expected, 3u));
        check_equal(terminal.screen.cursor_col, UINT32_C(2));
        check_true(copy_is(&terminal.screen, "e\xcc\x81\xcc\xa7X"));
        check_equal(gty_screen_find(&terminal.screen, query, 3u,
            origin, false, &match), GTY_OK);
        check_true(match.found); check_equal(match.first_col, UINT32_C(0));
        check_equal(match.last_col, UINT32_C(1));
        check_equal(gty_selection_set(&selection, &terminal.screen, 0u, 0u, 0u, 0u), GTY_OK);
        check_equal(gty_screen_copy_selection(&terminal.screen, &selection, text, sizeof(text), &length), GTY_OK);
        check_equal(strcmp(text, "e\xcc\x81\xcc\xa7"), 0);
        check_equal(gty_selection_set_unit(&selection, &terminal.screen, 0u, 0u, 0u, 0u, GTY_SELECT_WORD), GTY_OK);
        check_equal(selection.last_col, UINT32_C(1));
    }
    it("groups Hangul jamo, paired flags, emoji modifiers and ZWJ sequences") {
        const uint32_t hangul[] = {0x1100u, 0x1161u, 0x11a8u};
        const uint32_t flag[] = {0x1f1e8u, 0x1f1f3u};
        const uint32_t family[] = {0x1f469u, 0x1f3fdu, 0x200du, 0x1f4bbu};
        size_t index;
        for (index = 0u; index < 3u; ++index) check_equal(gty_screen_put(&terminal.screen, hangul[index]), GTY_OK);
        for (index = 0u; index < 2u; ++index) check_equal(gty_screen_put(&terminal.screen, flag[index]), GTY_OK);
        for (index = 0u; index < 4u; ++index) check_equal(gty_screen_put(&terminal.screen, family[index]), GTY_OK);
        check_true(cluster_is(&terminal.screen, 0u, 0u, hangul, 3u));
        check_true(cluster_is(&terminal.screen, 0u, 2u, flag, 2u));
        check_true(cluster_is(&terminal.screen, 0u, 4u, family, 4u));
        check_equal(terminal.screen.cursor_col, UINT32_C(6));
        for (uint32_t col = 0u; col < 6u; col += 2u) {
            check_equal(gty_screen_cell(&terminal.screen, 0u, col)->width, (uint8_t)2u);
            check_equal((uint8_t)gty_cell_is_continuation(gty_screen_cell(&terminal.screen, 0u, col + 1u)), (uint8_t)1u);
        }
    }
    it("changes presentation width without leaving stale text at the wrap edge") {
        const uint32_t heart[] = {0x2764u, 0xfe0fu};
        gty_screen_set_cursor(&terminal.screen, 0u, 7u);
        check_equal(gty_screen_put(&terminal.screen, heart[0]), GTY_OK);
        check_equal(gty_screen_put(&terminal.screen, heart[1]), GTY_OK);
        check_equal(gty_screen_cell(&terminal.screen, 0u, 7u)->codepoint, (uint32_t)' ');
        check_true(cluster_is(&terminal.screen, 1u, 0u, heart, 2u));
        check_equal(terminal.screen.cursor_col, UINT32_C(2));
        check_equal(gty_screen_put(&terminal.screen, 'X'), GTY_OK);
        check_true(copy_is(&terminal.screen, "\r\n\xe2\x9d\xa4\xef\xb8\x8fX"));
    }
    it("keeps narrow text presentation and widens keycaps as a whole cell") {
        const uint32_t input[] = {0x2764u, 0xfe0eu, '1', 0xfe0fu, 0x20e3u, 'X'};
        for (size_t i = 0u; i < sizeof(input) / sizeof(*input); ++i)
            check_equal(gty_screen_put(&terminal.screen, input[i]), GTY_OK);
        check_equal(gty_screen_cell(&terminal.screen, 0u, 0u)->width, (uint8_t)1u);
        check_equal(gty_screen_cell(&terminal.screen, 0u, 1u)->width, (uint8_t)2u);
        check_equal(gty_screen_cell(&terminal.screen, 0u, 3u)->codepoint, (uint32_t)'X');
    }
    it("retains base rendition across SGR and clears a wide cluster through either half") {
        const uint8_t input[] = "\x1b[31me\x1b[32m\xcc\x81X";
        const uint32_t expected[] = {'e', 0x301u};
        check_equal(gty_terminal_feed(&terminal, input, sizeof(input) - 1u), GTY_OK);
        check_true(cluster_is(&terminal.screen, 0u, 0u, expected, 2u));
        check_not_equal(gty_cell_foreground(&terminal.screen.dynamic_colors, gty_screen_cell(&terminal.screen, 0u, 0u)),
            gty_cell_foreground(&terminal.screen.dynamic_colors, gty_screen_cell(&terminal.screen, 0u, 1u)));
        gty_screen_set_cursor(&terminal.screen, 1u, 0u);
        check_equal(gty_screen_put(&terminal.screen, 0x2764u), GTY_OK);
        check_equal(gty_screen_put(&terminal.screen, 0xfe0fu), GTY_OK);
        gty_screen_set_cursor(&terminal.screen, 1u, 1u);
        check_equal(gty_screen_put(&terminal.screen, 'Y'), GTY_OK);
        check_equal(gty_screen_cell(&terminal.screen, 1u, 0u)->codepoint, (uint32_t)' ');
        check_equal(gty_screen_cell(&terminal.screen, 1u, 1u)->codepoint, (uint32_t)'Y');
        check_equal((uint8_t)gty_cell_is_continuation(gty_screen_cell(&terminal.screen, 1u, 1u)), (uint8_t)0u);
    }
    it("attaches marks at pending wrap and no-wrap edges without inserting or moving text") {
        const uint32_t expected[] = {'e', 0x301u};
        gty_screen_set_cursor(&terminal.screen, 0u, 7u);
        check_equal(gty_screen_put(&terminal.screen, 'e'), GTY_OK);
        check_equal(gty_screen_put(&terminal.screen, 0x301u), GTY_OK);
        check_true(cluster_is(&terminal.screen, 0u, 7u, expected, 2u));
        check_equal(terminal.screen.cursor_row, UINT32_C(0)); check_equal(terminal.screen.cursor_col, UINT32_C(8));
        gty_screen_reset(&terminal.screen); terminal.screen.auto_wrap = false;
        gty_screen_set_cursor(&terminal.screen, 0u, 7u);
        check_equal(gty_screen_put(&terminal.screen, 'e'), GTY_OK);
        check_equal(gty_screen_put(&terminal.screen, 0x301u), GTY_OK);
        check_true(cluster_is(&terminal.screen, 0u, 7u, expected, 2u));
        check_equal(terminal.screen.cursor_col, UINT32_C(7));
        gty_screen_reset(&terminal.screen); terminal.screen.insert_mode = true;
        check_equal(gty_screen_put(&terminal.screen, 'X'), GTY_OK);
        gty_screen_set_cursor(&terminal.screen, 0u, 0u);
        check_equal(gty_screen_put(&terminal.screen, 'e'), GTY_OK);
        check_equal(gty_screen_put(&terminal.screen, 0x301u), GTY_OK);
        check_true(cluster_is(&terminal.screen, 0u, 0u, expected, 2u));
        check_equal(terminal.screen.cells[1].codepoint, (uint32_t)'X');
    }
    it("rejects one-column wide text and cancels joining after cursor edits") {
        check_equal(gty_screen_init(gty_heap_allocator(), &resized, 2u, 1u), GTY_OK);
        check_equal(gty_screen_put(&resized, 0x4e2du), GTY_CAPACITY_EXCEEDED);
        check_equal(resized.cells[0].codepoint, (uint32_t)' ');
        check_equal(gty_screen_put(&terminal.screen, 'e'), GTY_OK);
        gty_screen_backspace(&terminal.screen);
        check_equal(gty_screen_put(&terminal.screen, 0x301u), GTY_OK);
        check_equal(terminal.screen.cells[0].codepoint, UINT32_C(0x301));
        check_equal(terminal.screen.cursor_col, UINT32_C(1));
    }
    it("preserves a pending cluster through resize and reflow") {
        const uint8_t input[] = "ABCe\xcc\x81";
        const uint32_t expected[] = {'e', 0x301u, 0x327u};
        check_equal(gty_terminal_feed(&terminal, input, sizeof(input) - 1u), GTY_OK);
        check_equal(gty_screen_init_with_history(gty_heap_allocator(), &resized, 3u, 4u, 4u), GTY_OK);
        check_equal(gty_screen_copy_reflowed(&terminal.screen, &resized), GTY_OK);
        check_equal(gty_screen_put(&resized, 0x327u), GTY_OK);
        check_true(cluster_is(&resized, 0u, 3u, expected, 3u));
        check_equal(gty_screen_put(&resized, 'X'), GTY_OK);
        check_equal(resized.cursor_row, UINT32_C(1)); check_equal(resized.cursor_col, UINT32_C(1));
        check_true(copy_is(&resized, "ABCe\xcc\x81\xcc\xa7\r\nX"));
    }
    it("keeps independent render snapshots and translates colliding pane handles") {
        const uint32_t first[] = {'e', 0x301u}, second[] = {'a', 0x327u};
        size_t copied, count; gty_cell_text records[16]; gty_grapheme_view text;
        check_equal(gty_screen_put(&terminal.screen, first[0]), GTY_OK);
        check_equal(gty_screen_put(&terminal.screen, first[1]), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &snapshot, 3u, 8u), GTY_OK);
        check_equal(gty_render_state_sync(&snapshot, &terminal.screen, &copied), GTY_OK);
        gty_screen_reset(&terminal.screen);
        check_equal(gty_screen_put(&terminal.screen, second[0]), GTY_OK);
        check_equal(gty_screen_put(&terminal.screen, second[1]), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &composite, 1u, 2u), GTY_OK);
        check_equal(gty_grapheme_store_import(composite.graphemes, composite.cells, 2u,
            snapshot.graphemes, snapshot.cells[0].codepoint, &composite.cells[0].codepoint), GTY_OK);
        check_equal(gty_grapheme_store_import(composite.graphemes, composite.cells, 2u,
            terminal.screen.graphemes, terminal.screen.cells[0].codepoint, &composite.cells[1].codepoint), GTY_OK);
        check_not_equal(composite.cells[0].codepoint, composite.cells[1].codepoint);
        check_equal(gty_grapheme_decode(composite.graphemes, &composite.cells[0].codepoint, &text), GTY_OK);
        check_equal(memcmp(text.scalars, first, sizeof(first)), 0);
        check_equal(gty_grapheme_decode(composite.graphemes, &composite.cells[1].codepoint, &text), GTY_OK);
        check_equal(memcmp(text.scalars, second, sizeof(second)), 0);
        check_equal(gty_cell_builder_build_row(&snapshot, 0u, records, 16u, &count), GTY_OK);
        check_equal(count, (size_t)2u); check_equal(records[0].glyph_x, (uint32_t)'e');
        check_equal(records[1].glyph_x, UINT32_C(0x301)); check_equal(records[1].grid_x, (uint16_t)0u);
    }
    it("rejects the seventeenth scalar before committing it and discards the feed suffix") {
        uint64_t token; uint32_t handle; gty_grapheme_view text;
        const uint8_t excess[] = {0xccu, 0x81u, 'X'};
        check_equal(gty_screen_put(&terminal.screen, 'e'), GTY_OK);
        for (size_t i = 1u; i < GTY_GRAPHEME_MAX_SCALARS; ++i)
            check_equal(gty_screen_put(&terminal.screen, 0x301u), GTY_OK);
        token = gty_screen_view_row_token(&terminal.screen, 0u); handle = terminal.screen.cells[0].codepoint;
        check_equal(gty_terminal_feed(&terminal, excess, sizeof(excess)), GTY_CAPACITY_EXCEEDED);
        check_equal(gty_screen_view_row_token(&terminal.screen, 0u), token);
        check_equal(terminal.screen.cells[0].codepoint, handle); check_equal(terminal.screen.cursor_col, UINT32_C(1));
        check_equal(gty_grapheme_decode(terminal.screen.graphemes, &handle, &text), GTY_OK);
        check_equal(text.length, (size_t)GTY_GRAPHEME_MAX_SCALARS);
        check_equal(gty_terminal_feed(&terminal, (const uint8_t *)"Y", 1u), GTY_OK);
        check_equal(terminal.screen.cells[1].codepoint, (uint32_t)'Y');
    }
    it("reclaims unreachable slots while protecting live history, the other bank and snapshots") {
        const uint32_t retained[] = {'e', 0x301u};
        gty_grapheme_view text; uint32_t handle; size_t copied;
        check_equal(gty_screen_put(&terminal.screen, retained[0]), GTY_OK);
        check_equal(gty_screen_put(&terminal.screen, retained[1]), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &snapshot, 3u, 8u), GTY_OK);
        check_equal(gty_render_state_sync(&snapshot, &terminal.screen, &copied), GTY_OK);
        gty_screen_scroll_up(&terminal.screen, 1u);
        gty_screen_buffer_mode(&terminal.screen, 47u, true);
        gty_screen_set_cursor(&terminal.screen, 0u, 0u);
        check_equal(gty_screen_put(&terminal.screen, 'a'), GTY_OK);
        check_equal(gty_screen_put(&terminal.screen, 0x327u), GTY_OK);
        gty_screen_buffer_mode(&terminal.screen, 47u, false);
        for (uint32_t i = 0u; i < GTY_GRAPHEME_MAX_ENTRIES + 8u; ++i) {
            gty_screen_set_cursor(&terminal.screen, 0u, 0u);
            check_equal(gty_screen_put(&terminal.screen, 0x4000u + i), GTY_OK);
            check_equal(gty_screen_put(&terminal.screen, 0x301u), GTY_OK);
        }
        handle = snapshot.cells[0].codepoint;
        check_equal(gty_grapheme_decode(snapshot.graphemes, &handle, &text), GTY_OK);
        check_equal(memcmp(text.scalars, retained, sizeof(retained)), 0);
        check_true(gty_screen_scroll_view(&terminal.screen, 1));
        handle = gty_screen_view_cell(&terminal.screen, 0u, 0u)->codepoint;
        check_equal(gty_grapheme_decode(terminal.screen.graphemes, &handle, &text), GTY_OK);
        check_equal(memcmp(text.scalars, retained, sizeof(retained)), 0);
        gty_screen_buffer_mode(&terminal.screen, 47u, true);
        check_equal(gty_grapheme_decode(terminal.screen.graphemes, &terminal.screen.cells[0].codepoint, &text), GTY_OK);
        check_equal(text.scalars[0], (uint32_t)'a'); check_equal(text.scalars[1], UINT32_C(0x327));
    }
    it("fails a full live slot budget without aliasing existing clusters") {
        uint64_t token; uint32_t handle;
        check_equal(gty_screen_init(gty_heap_allocator(), &resized, 65u, 128u), GTY_OK);
        for (uint32_t i = 0u; i < GTY_GRAPHEME_MAX_ENTRIES; ++i) {
            check_equal(gty_screen_put(&resized, 0x4000u + i), GTY_OK);
            check_equal(gty_screen_put(&resized, 0x301u), GTY_OK);
        }
        check_equal(gty_screen_put(&resized, 'e'), GTY_OK);
        token = gty_screen_view_row_token(&resized, resized.cursor_row); handle = resized.cells[0].codepoint;
        check_equal(gty_screen_put(&resized, 0x327u), GTY_CAPACITY_EXCEEDED);
        check_equal(gty_screen_view_row_token(&resized, resized.cursor_row), token);
        check_equal(resized.cells[0].codepoint, handle);
    }
    it("rejects unallocated handles and invalid scalar input without replacement") {
        gty_grapheme_view text = {NULL, 99u}; uint32_t value = GTY_GRAPHEME_HANDLE_BASE;
        check_equal(gty_grapheme_decode(terminal.screen.graphemes, &value, &text), GTY_INVALID_DATA);
        check_null(text.scalars); check_equal(text.length, (size_t)99u);
        check_equal(gty_screen_put(&terminal.screen, value), GTY_INVALID_DATA);
        check_equal(terminal.screen.cells[0].codepoint, (uint32_t)' ');
    }
}
