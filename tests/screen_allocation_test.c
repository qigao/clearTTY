#include <cleartty/transcript.h>
#include <cleartty/preedit.h>
#include "allocation_fixture.h"
#include <tinytest.h>

static size_t screen_requested_bytes(uint32_t rows, uint32_t cols, uint32_t history, size_t graphemes) {
    return 2u*(size_t)rows*cols*sizeof(cleartty_cell)+(((size_t)rows+63u)/64u)*sizeof(uint64_t)+
        2u*rows*(sizeof(uint64_t)+sizeof(cleartty_row_state))+
        (size_t)history*(cols*sizeof(cleartty_cell)+sizeof(uint64_t)+sizeof(cleartty_row_state))+
        (2u*(size_t)rows+history)*(cols+1u)+graphemes;
}
suite("selected Screen allocation ownership") {
    static allocation_probe memory, other;
    static stl_allocator allocator;
    static cleartty_terminal terminal;
    static cleartty_screen candidate;
    static cleartty_preedit *preedit;
    static cleartty_grapheme_store *measured;
    static size_t grapheme_bytes;
    before_each() {
        memory = other = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        allocator = allocation_probe_allocator(&memory);
        terminal = (cleartty_terminal){0}; candidate = (cleartty_screen){0}; preedit = NULL;
        check_equal(cleartty_grapheme_store_create(allocator, &measured), CLEARTTY_OK);
        grapheme_bytes = memory.used; cleartty_grapheme_store_destroy(measured); measured = NULL;
        memory.calls = memory.peak = 0u;
    }
    after_each() {
        cleartty_grapheme_store_destroy(measured); measured = NULL;
        cleartty_preedit_destroy(preedit); preedit = NULL;
        cleartty_screen_destroy(&candidate); cleartty_terminal_destroy(&terminal);
        check_equal(memory.used, (size_t)0u); check_equal(memory.live, (size_t)0u);
        check_equal(other.used, (size_t)0u); check_equal(other.live, (size_t)0u);
    }
    it("requires an explicit allocator even for empty transcript measurement") {
        stl_allocator invalid = {0}; uint32_t rows = 42u; vstr empty = {0};
        check_equal(cleartty_screen_init(invalid, &candidate, 2u, 4u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_terminal_init(invalid, &terminal, 2u, 4u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_transcript_measure(invalid, empty, 4u, &rows), CLEARTTY_INVALID_ARGUMENT);
        check_equal(rows, UINT32_C(42));
        check_equal(cleartty_terminal_init_transcript(invalid, &terminal, 2u, 4u, 0u, empty, cleartty_terminal_colors_defaults()), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_preedit_create(invalid, &preedit), CLEARTTY_INVALID_ARGUMENT);
        check_equal(memory.calls, (size_t)0u);
    }
    for (unsigned history = 0u; history < 2u; ++history) {
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    for (size_t failure = 1u; failure <= (history != 0u ? 14u : 10u); ++failure) {
    it("cleans first failed Screen allocation history=%u capacity=%u point=%zu", history, capacity, failure) {
        memory.fail_at = failure; memory.failure = capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY;
        check_equal(cleartty_terminal_init_with_history(allocator, &terminal, 2u, 4u, history != 0u ? 3u : 0u),
            capacity != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
        check_equal(memory.calls, failure); check_equal(memory.used, (size_t)0u);
        check_null(terminal.screen.cells); check_null(terminal.screen.graphemes);
    }
    }
    }
    it("charges exact retained arrays through bank swap reset and destruction history=%u", history) {
        uint32_t retained = history != 0u ? 3u : 0u;
        check_equal(cleartty_terminal_init_with_history(allocator, &terminal, 2u, 4u, retained), CLEARTTY_OK);
        check_equal(memory.calls, history != 0u ? (size_t)14u : (size_t)10u);
        check_equal(memory.used, screen_requested_bytes(2u, 4u, retained, grapheme_bytes));
        const uint8_t text[] = "primary\x1b[?1049hother";
        size_t bytes = memory.used, calls = memory.calls;
        check_equal(cleartty_terminal_feed(&terminal, text, sizeof(text)-1u), CLEARTTY_OK);
        check_true(terminal.screen.alternate_active); cleartty_screen_reset(&terminal.screen);
        check_equal(memory.used, bytes); check_equal(memory.calls, calls);
        terminal.screen.rows = terminal.screen.cols = UINT32_MAX;
        terminal.screen.history_capacity = UINT32_MAX; terminal.screen.dirty_word_count = SIZE_MAX;
        cleartty_terminal_destroy(&terminal); check_equal(memory.used, (size_t)0u);
    }
    }
    it("rejects impossible history storage before making an allocation") {
        check_equal(cleartty_screen_init_with_history(allocator, &candidate, 2u, 4096u, 10000u), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memory.calls, (size_t)0u); check_null(candidate.cells);
    }
    it("retains independent allocator ownership when reflow copies a grapheme namespace") {
        check_equal(cleartty_terminal_init_with_history(allocator, &terminal, 2u, 4u, 3u), CLEARTTY_OK);
        const uint8_t text[] = "Ae\xcc\x81";
        check_equal(cleartty_terminal_feed(&terminal, text, sizeof(text)-1u), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&other), &candidate, 3u, 6u, 3u), CLEARTTY_OK);
        memory.fail_at = memory.calls+1u; other.fail_at = other.calls+1u;
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &candidate), CLEARTTY_OK);
        cleartty_terminal_destroy(&terminal); check_equal(memory.used, (size_t)0u);
        char copied[64]; size_t length;
        check_equal(cleartty_screen_copy_text(&candidate, copied, sizeof(copied), &length), CLEARTTY_OK);
        check_equal(copied, "Ae\xcc\x81");
        check_equal(other.calls, (size_t)14u); check_equal(other.used, screen_requested_bytes(3u, 6u, 3u, grapheme_bytes));
    }
    it("counts old and candidate Screens until replacement releases the old owner") {
        check_equal(cleartty_terminal_init_with_history(allocator, &terminal, 2u, 4u, 3u), CLEARTTY_OK);
        size_t old = memory.used, next = screen_requested_bytes(3u, 6u, 3u, grapheme_bytes);
        check_equal(cleartty_screen_init_with_history(allocator, &candidate, 3u, 6u, 3u), CLEARTTY_OK);
        check_equal(memory.peak, old+next);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &candidate), CLEARTTY_OK);
        cleartty_terminal_destroy(&terminal); check_equal(memory.used, next);
    }
    for (size_t failure = 1u; failure <= 42u; ++failure) {
    it("releases transcript counter history and final Screen after allocation failure point=%zu", failure) {
        memory.fail_at = failure;
        check_equal(cleartty_terminal_init_transcript(allocator, &terminal, 2u, 4u, 2u,
            vstr_from_cstr("Ae\xcc\x81\n"), cleartty_terminal_colors_defaults()), CLEARTTY_OUT_OF_MEMORY);
        check_equal(memory.calls, failure); check_equal(memory.used, (size_t)0u); check_null(terminal.screen.cells);
    }
    }
    it("releases transcript scratch owners and retains only the completed terminal") {
        check_equal(cleartty_terminal_init_transcript(allocator, &terminal, 2u, 4u, 2u,
            vstr_from_cstr("Ae\xcc\x81\n"), cleartty_terminal_colors_defaults()), CLEARTTY_OK);
        check_equal(memory.calls, (size_t)42u);
        check_equal(memory.used, screen_requested_bytes(2u, 4u, 2u, grapheme_bytes));
        char copied[64]; size_t length;
        check_equal(cleartty_screen_copy_transcript(&terminal.screen, copied, sizeof(copied), &length), CLEARTTY_OK);
        check_equal(copied, "Ae\xcc\x81\n");
    }
    for (size_t failure = 1u; failure <= 28u; ++failure) {
    it("releases transcript measurement scratch and preserves output on failure point=%zu", failure) {
        memory.fail_at = failure; uint32_t rows = 42u;
        check_equal(cleartty_transcript_measure(allocator, vstr_from_cstr("Ae\xcc\x81\n"), 4u, &rows), CLEARTTY_OUT_OF_MEMORY);
        check_equal(rows, UINT32_C(42)); check_equal(memory.calls, failure); check_equal(memory.used, (size_t)0u);
    }
    }
    for (size_t failure = 1u; failure <= 21u; ++failure) {
    it("releases partial IME owner and both selected workspaces after allocation failure point=%zu", failure) {
        memory.fail_at = failure;
        check_equal(cleartty_preedit_create(allocator, &preedit), CLEARTTY_OUT_OF_MEMORY);
        check_null(preedit); check_equal(memory.calls, failure); check_equal(memory.used, (size_t)0u);
    }
    }
    it("keeps preallocated IME workspaces through repeated updates without further allocation") {
        check_equal(cleartty_preedit_create(allocator, &preedit), CLEARTTY_OK);
        check_equal(memory.calls, (size_t)21u); size_t retained = memory.used;
        memory.fail_at = 22u; const uint8_t attributes[] = {0u, 0u, 1u}; vstr empty = {0};
        for (unsigned i = 0u; i < 4u; ++i) {
            check_equal(cleartty_preedit_update(preedit, vstr_from_cstr("Ae\xcc\x81"), attributes, 3u, 3u), CLEARTTY_OK);
            check_equal(cleartty_preedit_update(preedit, empty, NULL, 0u, 0u), CLEARTTY_OK);
        }
        check_equal(memory.calls, (size_t)21u); check_equal(memory.used, retained);
    }
}
