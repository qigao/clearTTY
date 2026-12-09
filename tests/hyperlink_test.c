#include <cleartty/terminal.h>
#include <cleartty/hyperlink.h>
#include <cleartty/render.h>
#include <tinytest.h>
#include <core/fmt.h>
#include <string.h>
#include "allocation_fixture.h"

suite("independent URI allocation ownership") {
    static allocation_probe memory;
    static cleartty_link_uri owned;
    before_each() { memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}; }
    after_each() {
        cleartty_link_uri_destroy(&owned); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    it("copies exact UTF8 bytes and allocator provenance independently of the producer") {
        char source[]="https://a.test/\xe4\xb8\xad\xf0\x9f\x98\x80";
        stl_allocator selected=allocation_probe_allocator(&memory);
        check_equal(cleartty_link_uri_copy(selected,vstr_from_cstr(source),&owned),CLEARTTY_OK);
        check_equal(memory.calls,(size_t)1u); check_equal(memory.live,(size_t)1u);
        check_equal(memory.used,sizeof(source)); check_equal(owned.uri.len,sizeof(source)-1u);
        check_true(owned.uri.data!=source); source[0]='x'; selected=(stl_allocator){0};
        check_equal(owned.uri.data,"https://a.test/\xe4\xb8\xad\xf0\x9f\x98\x80");
        check_true(owned.allocator.context==&memory);
        cleartty_link_uri_destroy(&owned); check_null(owned.uri.data); check_equal(owned.uri.len,(size_t)0u);
        check_null(owned.allocator.context); check_null(owned.allocator.allocate); check_null(owned.allocator.deallocate);
        cleartty_link_uri_destroy(&owned); cleartty_link_uri_destroy(NULL); check_equal(memory.used,(size_t)0u);
    }
    it("admits the exact URI extent and rejects a one byte short selected domain without another store") {
        char source[CLEARTTY_LINK_MAX_BYTES+2u]; memset(source,'x',sizeof(source));
        memory.limit=CLEARTTY_LINK_MAX_BYTES;
        stl_allocator selected=allocation_probe_allocator(&memory);
        check_equal(cleartty_link_uri_copy(selected,vstr_from_buf(source,CLEARTTY_LINK_MAX_BYTES),&owned),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(owned.uri.data); check_equal(memory.calls,(size_t)1u); check_equal(memory.used,(size_t)0u);
        memory.limit=CLEARTTY_LINK_MAX_BYTES+1u;
        check_equal(cleartty_link_uri_copy(selected,vstr_from_buf(source,CLEARTTY_LINK_MAX_BYTES),&owned),CLEARTTY_OK);
        check_equal(memory.used,(size_t)CLEARTTY_LINK_MAX_BYTES+1u); check_equal(owned.uri.data[CLEARTTY_LINK_MAX_BYTES],'\0');
        cleartty_link_uri_destroy(&owned); size_t calls=memory.calls;
        check_equal(cleartty_link_uri_copy(selected,vstr_from_buf(source,CLEARTTY_LINK_MAX_BYTES+1u),&owned),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memory.calls,calls); check_null(owned.uri.data);
    }
    it("propagates each selected allocation refusal and preserves an empty output") {
        const stl_status failures[]={STL_OUT_OF_MEMORY,STL_CAPACITY_EXCEEDED};
        const cleartty_status expected[]={CLEARTTY_OUT_OF_MEMORY,CLEARTTY_CAPACITY_EXCEEDED};
        for (size_t i=0u;i<2u;++i) {
            memory.fail_at=memory.calls+1u; memory.failure=failures[i]; size_t calls=memory.calls;
            check_equal(cleartty_link_uri_copy(allocation_probe_allocator(&memory),vstr_from_cstr("https://a.test"),&owned),expected[i]);
            check_equal(memory.calls,calls+1u); check_equal(memory.used,(size_t)0u); check_null(owned.uri.data);
            check_equal(owned.uri.len,(size_t)0u); check_null(owned.allocator.context); check_null(owned.allocator.allocate);
        }
    }
    it("rejects malformed text and missing allocators before allocating") {
        stl_allocator selected=allocation_probe_allocator(&memory); vstr target=vstr_from_cstr("https://a.test");
        stl_allocator missing={0},allocate_only={.allocate=selected.allocate},free_only={.deallocate=selected.deallocate};
        vstr invalid_view={.len=1u};
        check_equal(cleartty_link_uri_copy(missing,target,&owned),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_link_uri_copy(allocate_only,target,&owned),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_link_uri_copy(free_only,target,&owned),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_link_uri_copy(selected,target,NULL),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_link_uri_copy(selected,invalid_view,&owned),CLEARTTY_INVALID_ARGUMENT);
        const char *invalid[]={"","https://a.test/\n","https://a.test/\xc2\x85","https://a.test/\xff"};
        for (size_t i=0u;i<4u;++i) check_equal(cleartty_link_uri_copy(selected,vstr_from_cstr(invalid[i]),&owned),CLEARTTY_INVALID_DATA);
        check_equal(memory.calls,(size_t)0u); check_null(owned.uri.data);
    }
    it("preserves live storage and rejects nonempty descriptor fields before allocation") {
        stl_allocator selected=allocation_probe_allocator(&memory); vstr target=vstr_from_cstr("https://a.test");
        owned.allocator.context=&memory;
        check_equal(cleartty_link_uri_copy(selected,target,&owned),CLEARTTY_INVALID_STATE); owned=(cleartty_link_uri){0};
        owned.uri.len=1u;
        check_equal(cleartty_link_uri_copy(selected,target,&owned),CLEARTTY_INVALID_STATE); owned=(cleartty_link_uri){0};
        owned.allocator.allocate=selected.allocate;
        check_equal(cleartty_link_uri_copy(selected,target,&owned),CLEARTTY_INVALID_STATE); owned=(cleartty_link_uri){0};
        check_equal(memory.calls,(size_t)0u);
        check_equal(cleartty_link_uri_copy(selected,target,&owned),CLEARTTY_OK); const char *original=owned.uri.data;
        check_equal(cleartty_link_uri_copy(selected,vstr_from_cstr("https://b.test"),&owned),CLEARTTY_INVALID_STATE);
        check_true(owned.uri.data==original); check_equal(owned.uri.data,"https://a.test"); check_equal(memory.calls,(size_t)1u);
    }
}

static cleartty_status link_feed(cleartty_terminal *terminal, const char *text) {
    size_t i;
    for (i = 0u; text[i] != '\0'; ++i) {
        cleartty_status status = cleartty_terminal_feed(terminal, (const uint8_t *)text + i, 1u);
        if (status != CLEARTTY_OK) return status;
    }
    return CLEARTTY_OK;
}

typedef struct open_probe { unsigned calls; cleartty_status result; char uri[CLEARTTY_LINK_MAX_BYTES + 1]; } open_probe;
static cleartty_status capture_open(void *context, vstr uri) {
    open_probe *probe = context;
    ++probe->calls;
    memcpy(probe->uri, uri.data, uri.len); probe->uri[uri.len] = '\0';
    return probe->result;
}

suite("OSC hyperlinks") {
    static cleartty_terminal terminal;
    static cleartty_screen resized;
    static cleartty_render_state snapshot;
    static char uri[CLEARTTY_LINK_MAX_BYTES + 1];
    static size_t length;
    before_each() {
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 2u, 8u, 3u), CLEARTTY_OK);
        length = 0u; uri[0] = '\0';
    }
    after_each() {
        cleartty_render_state_destroy(&snapshot);
        cleartty_screen_destroy(&resized); cleartty_terminal_destroy(&terminal);
    }
    it("detects ordinary HTTP text across style changes and excludes surrounding prose") {
        static const char target[] = "https://example.org/a_(b)?x=1&y=2";
        uint32_t col;
        uint64_t generation;
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 128u), CLEARTTY_OK);
        check_equal(link_feed(&terminal, "See (https://example.org/\x1b[31ma_(b)?x=1&y=2), done"), CLEARTTY_OK);
        generation = terminal.screen.generation;
        for (col = 5u; col < 5u + strlen(target); ++col) {
            check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, col, uri, sizeof(uri), &length), CLEARTTY_OK);
            check_equal(uri, target);
        }
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 4u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(length, (size_t)0u);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 5u + (uint32_t)strlen(target), uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(length, (size_t)0u);
        check_equal(terminal.screen.generation, generation);
        check_true(terminal.screen.hyperlinks == NULL);
    }
    it("exports every scalar of a URL cluster and stops at an accented space") {
        const char target[] = "https://a.test/e\xcc\x81";
        cleartty_terminal_destroy(&terminal); check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 80u), CLEARTTY_OK);
        check_equal(link_feed(&terminal, "https://a.test/e\xcc\x81 \xcc\x81tail"), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 15u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, target); check_equal(length, strlen(target));
    }
    it("recognizes UTF-8 wide path halves and balanced IPv6 brackets without changing the target") {
        static const char *texts[] = {"https://a.test/\xe4\xb8\xad", "[http://[::1]:80/a_(b)].", "HTTPS://a.test/?x=1"};
        static const char *targets[] = {"https://a.test/\xe4\xb8\xad", "http://[::1]:80/a_(b)", "HTTPS://a.test/?x=1"};
        size_t i;
        cleartty_terminal_destroy(&terminal); check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 80u), CLEARTTY_OK);
        for (i = 0u; i < 3u; ++i) {
            cleartty_screen_reset(&terminal.screen);
            check_equal(link_feed(&terminal, texts[i]), CLEARTTY_OK);
            check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, i == 0u ? 16u : 1u, uri, sizeof(uri), &length), CLEARTTY_OK);
            check_equal(uri, targets[i]);
        }
    }
    it("gives explicit OSC targets priority over a different or forbidden displayed URL") {
        cleartty_terminal_destroy(&terminal); check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 80u), CLEARTTY_OK);
        check_equal(link_feed(&terminal, "\x1b]8;;file:///blocked\x1b\\https://displayed.test/\x1b]8;;\x1b\\ https://plain.test/"), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 10u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "file:///blocked");
        check_false(cleartty_hyperlink_uri_allowed(vstr_from_cstr(uri)));
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 25u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://plain.test/");
    }
    it("enforces the exact plain URL budget and leaves destination intact on copy capacity failure") {
        char text[CLEARTTY_LINK_MAX_BYTES + 2], small[2] = "x";
        cleartty_terminal_destroy(&terminal); check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 1100u), CLEARTTY_OK);
        memcpy(text, "https://a.test/", 15u);
        memset(text + 15u, 'x', CLEARTTY_LINK_MAX_BYTES - 15u); text[CLEARTTY_LINK_MAX_BYTES] = '\0';
        check_equal(link_feed(&terminal, text), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 0u, small, sizeof(small), &length), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(small, "x"); check_equal(length, (size_t)CLEARTTY_LINK_MAX_BYTES);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 999u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, text);
        cleartty_screen_put(&terminal.screen, 'x');
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 0u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(length, (size_t)0u); check_equal(uri, "");
    }
    it("detects retained history and alternate plain targets across soft wraps but stops at hard boundaries") {
        cleartty_terminal_destroy(&terminal); check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 2u, 80u, 3u), CLEARTTY_OK);
        check_equal(link_feed(&terminal, "https://history.test/"), CLEARTTY_OK);
        cleartty_screen_scroll_up(&terminal.screen, 1u); check_true(cleartty_screen_scroll_view(&terminal.screen, 1));
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 5u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://history.test/");
        cleartty_screen_buffer_mode(&terminal.screen, 1049u, true); cleartty_screen_set_cursor(&terminal.screen, 0u, 0u);
        check_equal(link_feed(&terminal, "https://alternate.test/"), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 5u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://alternate.test/");
        cleartty_screen_reset(&terminal.screen);
        check_equal(link_feed(&terminal, "https://\r\na.test"), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 5u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(length, (size_t)0u);
        cleartty_terminal_destroy(&terminal); check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 20u), CLEARTTY_OK);
        check_equal(link_feed(&terminal, "https://example.org/a-much-longer-path"), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 5u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://example.org/a-much-longer-path");
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 1u, 5u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://example.org/a-much-longer-path");
    }
    it("resolves offscreen soft continuations including wide padding and original accented URL text") {
        const char target[] = "https://a.test/\xe4\xb8\xad" "e\xcc\x81_(b)?q=1";
        cleartty_terminal_destroy(&terminal); check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 3u, 8u, 8u), CLEARTTY_OK);
        check_equal(link_feed(&terminal, target), CLEARTTY_OK); check_equal(link_feed(&terminal, " "), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 1u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, target);
        check_true(cleartty_screen_scroll_view(&terminal.screen, INT64_MAX));
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 1u, 7u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(length, (size_t)0u); /* Blank wide-wrap padding is outside the token. */
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 2u, 1u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, target); /* Continuation half resolves the complete target. */
    }
    it("keeps the exact URL byte limit across many wrapped history rows without opening a prefix") {
        char target[CLEARTTY_LINK_MAX_BYTES + 1u];
        memcpy(target, "https://a.test/", 15u); memset(target + 15u, 'x', CLEARTTY_LINK_MAX_BYTES - 15u);
        target[CLEARTTY_LINK_MAX_BYTES] = '\0';
        cleartty_terminal_destroy(&terminal); check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 2u, 16u, 100u), CLEARTTY_OK);
        check_equal(link_feed(&terminal, target), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 1u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(length, (size_t)0u); /* Still at an unresolved right edge. */
        check_equal(link_feed(&terminal, " "), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 1u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, target); check_equal(length, (size_t)CLEARTTY_LINK_MAX_BYTES);
        cleartty_screen_reset(&terminal.screen);
        check_equal(link_feed(&terminal, target), CLEARTTY_OK); check_equal(link_feed(&terminal, "x "), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 1u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(length, (size_t)0u); check_equal(uri, "");
    }
    it("retains balanced URL wrappers across many soft rows and after width reflow") {
        const char target[] = "http://[::1]:80/a_(b)";
        cleartty_terminal_destroy(&terminal); check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 3u, 4u, 16u), CLEARTTY_OK);
        check_equal(link_feed(&terminal, "(http://[::1]:80/a_(b)), "), CLEARTTY_OK);
        check_true(cleartty_screen_scroll_view(&terminal.screen, INT64_MAX));
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 1u, 2u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, target);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 0u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(length, (size_t)0u);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &resized, 3u, 8u, 16u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &resized), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&resized, 0u, 2u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, target);
    }
    it("bounds an oversized candidate walk without recognizing its shorter URL suffix") {
        char wrappers[CLEARTTY_MAX_SCREEN_COLS + 1u];
        memset(wrappers, '(', sizeof(wrappers) - 1u); wrappers[sizeof(wrappers) - 1u] = '\0';
        cleartty_terminal_destroy(&terminal); check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 2u, 64u, 80u), CLEARTTY_OK);
        check_equal(link_feed(&terminal, wrappers), CLEARTTY_OK); check_equal(link_feed(&terminal, "https://a.test/ "), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 1u, 5u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(length, (size_t)0u); check_equal(uri, "");
    }

    it("propagates malformed row or grapheme data without manufacturing an empty target") {
        cleartty_terminal_destroy(&terminal); check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 32u), CLEARTTY_OK);
        check_equal(link_feed(&terminal, "https://a.test/ "), CLEARTTY_OK);
        memcpy(uri, "keep", 5u); length = 77u;
        terminal.screen.row_states[0].wrap_at = 33u;
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 5u, uri, sizeof(uri), &length), CLEARTTY_INVALID_DATA);
        check_equal(uri, "keep"); check_equal(length, (size_t)77u);
        terminal.screen.row_states[0].wrap_at = 0u;
        terminal.screen.cells[4].codepoint = CLEARTTY_GRAPHEME_HANDLE_BASE;
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 5u, uri, sizeof(uri), &length), CLEARTTY_INVALID_DATA);
        check_equal(uri, "keep"); check_equal(length, (size_t)77u);
    }
    it("rejects malformed or unsupported ordinary tokens without recognizing a truncated prefix") {
        static const char *texts[] = {"https://a.test/\\x", "https://a.test/%zz", "https://a@b/", "https:///path",
            "www.example.org", "abchttps://example.org", "file:///a", "https://%61.test/"};
        size_t i;
        cleartty_terminal_destroy(&terminal); check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 80u), CLEARTTY_OK);
        for (i = 0u; i < sizeof(texts) / sizeof(texts[0]); ++i) {
            cleartty_screen_reset(&terminal.screen); check_equal(link_feed(&terminal, texts[i]), CLEARTTY_OK);
            check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 5u, uri, sizeof(uri), &length), CLEARTTY_OK);
            check_equal(length, (size_t)0u);
        }
    }

    it("paints fragmented BEL and ST links independently of SGR and both wide halves") {
        check_equal(link_feed(&terminal, "\x1b]8;id=one:unused=value;https://example.org/a;b\x1b\\A\x1b[0m\xe4\xb8\xad\x1b]8;;\x07Z"), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 0u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://example.org/a;b");
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 2u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://example.org/a;b");
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 3u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(length, (size_t)0u);
        check_equal(terminal.screen.current.attrs, (uint16_t)0u);
        check_equal(link_feed(&terminal, "\x1b]8;;https://example.org/two\x07" "B"), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 4u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://example.org/two");
        check_equal(terminal.screen.hyperlink_rejections, UINT64_C(0));
    }
    it("retains links through character edits while erasures and split wide glyphs clear them") {
        check_equal(link_feed(&terminal, "\x1b]8;;https://a.test\x07" "A\xe4\xb8\xad"), CLEARTTY_OK);
        cleartty_screen_set_cursor(&terminal.screen, 0u, 0u);
        cleartty_screen_insert_chars(&terminal.screen, 1u);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 0u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(length, (size_t)0u);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 3u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://a.test");
        cleartty_screen_set_cursor(&terminal.screen, 0u, 2u);
        cleartty_screen_erase_chars(&terminal.screen, 1u);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 3u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(length, (size_t)0u);
        cleartty_screen_set_cursor(&terminal.screen, 0u, 0u);
        cleartty_screen_delete_chars(&terminal.screen, 1u);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 0u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://a.test");
    }
    it("copies independent history and alternate link storage and clears clipped wide metadata") {
        check_equal(link_feed(&terminal, "\x1b]8;;https://a.test\x07" "A\r\n\x1b]8;;https://b.test\x07" "B\r\n\x1b]8;;\x07"), CLEARTTY_OK);
        check_true(cleartty_screen_scroll_view(&terminal.screen, 1));
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 0u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://a.test");
        cleartty_screen_buffer_mode(&terminal.screen, 1049u, true);
        cleartty_screen_set_cursor(&terminal.screen, 0u, 0u);
        check_equal(link_feed(&terminal, "\x1b]8;;https://alt.test\x07\xe4\xb8\xad"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &resized, 2u, 1u, 3u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &resized), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&resized, 0u, 0u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(length, (size_t)0u);
        cleartty_screen_reset(&terminal.screen); /* Must not release clone's strings. */
        cleartty_screen_put(&resized, 'X');
        check_equal(cleartty_screen_copy_hyperlink(&resized, 0u, 0u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://alt.test");
        cleartty_screen_buffer_mode(&resized, 47u, false);
        check_true(cleartty_screen_scroll_view(&resized, 1));
        check_equal(cleartty_screen_copy_hyperlink(&resized, 0u, 0u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://a.test");
    }
    it("soft reset ends the active link while preserving painted cells and RIS clears the table") {
        check_equal(link_feed(&terminal, "\x1b]8;;https://a.test\x07" "A\x1b[!pB"), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 0u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://a.test");
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 1u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(length, (size_t)0u);
        check_equal(link_feed(&terminal, "\x1b" "c"), CLEARTTY_OK);
        check_true(terminal.screen.hyperlinks == NULL);
        check_equal(terminal.screen.active_hyperlink, (uint16_t)0u);
    }
    it("rejects malformed links whole and clears the prior active target but respects cancellation") {
        static const char *invalid[] = {"\x1b]8;missing\x07", "\x1b]8;;bad\xc0\xaf\x07",
            "\x1b]8;;bad\nline\x07", "\x1b]8;;bad\xc2\x9b\x07", "\x1b]8;bad\n;http://a\x07",
            "\x1b]8;;bad\x1bXdiscard\x1b\\"};
        size_t i;
        for (i = 0u; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
            check_equal(link_feed(&terminal, "\x1b]8;;https://a.test\x07"), CLEARTTY_OK);
            check_equal(link_feed(&terminal, invalid[i]), CLEARTTY_OK);
            check_equal(terminal.screen.active_hyperlink, (uint16_t)0u);
            check_equal(terminal.screen.hyperlink_rejections, (uint64_t)i + 1u);
        }
        check_equal(link_feed(&terminal, "\x1b]8;;https://a.test\x07\x1b]8;;cancel\x18X"), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 0u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://a.test");
        terminal.screen.hyperlink_rejections = UINT64_MAX;
        check_equal(link_feed(&terminal, invalid[0]), CLEARTTY_OK);
        check_equal(terminal.screen.hyperlink_rejections, UINT64_MAX);
    }
    it("accepts exact URI and parameter budgets and rejects overflow without truncation") {
        char protocol[1400];
        size_t size = 0u;
        memcpy(protocol, "\x1b]8;", 4u); size = 4u;
        memset(protocol + size, 'p', CLEARTTY_LINK_MAX_PARAMS); size += CLEARTTY_LINK_MAX_PARAMS;
        protocol[size++] = ';';
        memset(protocol + size, 'u', CLEARTTY_LINK_MAX_BYTES); size += CLEARTTY_LINK_MAX_BYTES;
        protocol[size++] = '\x07';
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)protocol, size), CLEARTTY_OK);
        cleartty_screen_put(&terminal.screen, 'A');
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 0u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(length, (size_t)CLEARTTY_LINK_MAX_BYTES);
        protocol[size - 1u] = 'x'; protocol[size++] = '\x07';
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)protocol, size), CLEARTTY_OK);
        check_equal(terminal.screen.active_hyperlink, (uint16_t)0u);
        check_equal(terminal.screen.hyperlink_rejections, UINT64_C(1));
        memset(protocol + 4u, 'p', CLEARTTY_LINK_MAX_PARAMS + 1u);
        protocol[4u + CLEARTTY_LINK_MAX_PARAMS + 1u] = ';'; protocol[4u + CLEARTTY_LINK_MAX_PARAMS + 2u] = '\x07';
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)protocol, 4u + CLEARTTY_LINK_MAX_PARAMS + 3u), CLEARTTY_OK);
        check_equal(terminal.screen.hyperlink_rejections, UINT64_C(2));
    }
    it("keeps all 4095 referenced targets stable and reclaims only unreachable slots") {
        unsigned i;
        char url[64];
        cleartty_screen_destroy(&terminal.screen);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &terminal.screen, 1u, 4096u, 2u), CLEARTTY_OK);
        for (i = 0u; i < CLEARTTY_LINK_MAX_SLOTS; ++i) {
            check_true(fmt(url, sizeof(url), "https://a.test/{}", i) > 0);
            check_equal(cleartty_screen_set_hyperlink(&terminal.screen, vstr_from_cstr(url)), CLEARTTY_OK);
            cleartty_screen_put(&terminal.screen, 'X');
        }
        check_equal(cleartty_screen_set_hyperlink(&terminal.screen, vstr_from_cstr("https://new.test")), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 0u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://a.test/0");
        check_equal(cleartty_screen_set_hyperlink(&terminal.screen, vstr_from_cstr("https://a.test/0")), CLEARTTY_OK);
        cleartty_screen_buffer_mode(&terminal.screen, 47u, true);
        check_equal(cleartty_screen_set_hyperlink(&terminal.screen, vstr_from_cstr("https://new.test")), CLEARTTY_CAPACITY_EXCEEDED);
        cleartty_screen_buffer_mode(&terminal.screen, 47u, false);
        check_equal(link_feed(&terminal, "\x1b]8;;https://new.test\x07"), CLEARTTY_OK);
        check_equal(terminal.screen.active_hyperlink, (uint16_t)0u);
        check_equal(terminal.screen.hyperlink_rejections, UINT64_C(1));
        cleartty_screen_scroll_up(&terminal.screen, 1u); /* All old links now live only in history. */
        check_equal(cleartty_screen_set_hyperlink(&terminal.screen, vstr_from_cstr("https://new.test")), CLEARTTY_CAPACITY_EXCEEDED);
        cleartty_screen_clear_history(&terminal.screen);
        check_equal(cleartty_screen_set_hyperlink(&terminal.screen, vstr_from_cstr("https://new.test")), CLEARTTY_OK);
        cleartty_screen_set_cursor(&terminal.screen, 0u, 0u); cleartty_screen_put(&terminal.screen, 'Y');
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 0u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://new.test");
    }
    it("preserves the active handle until close even when its last painted cell is erased") {
        unsigned i;
        char url[64]; uint16_t active;
        cleartty_screen_destroy(&terminal.screen);
        check_equal(cleartty_screen_init(cleartty_heap_allocator(), &terminal.screen, 1u, 4096u), CLEARTTY_OK);
        for (i = 0u; i < CLEARTTY_LINK_MAX_SLOTS; ++i) {
            check_true(fmt(url, sizeof(url), "https://a.test/{}", i) > 0);
            check_equal(cleartty_screen_set_hyperlink(&terminal.screen, vstr_from_cstr(url)), CLEARTTY_OK);
            cleartty_screen_put(&terminal.screen, 'X');
        }
        active = terminal.screen.active_hyperlink;
        cleartty_screen_set_cursor(&terminal.screen, 0u, CLEARTTY_LINK_MAX_SLOTS - 1u);
        cleartty_screen_erase_chars(&terminal.screen, 1u);
        check_equal(cleartty_screen_set_hyperlink(&terminal.screen, vstr_from_cstr("bad\n")), CLEARTTY_INVALID_DATA);
        check_equal(terminal.screen.active_hyperlink, active);
        check_equal(cleartty_screen_set_hyperlink(&terminal.screen, vstr_from_cstr("https://new.test")), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(terminal.screen.active_hyperlink, active);
        check_equal(cleartty_screen_set_hyperlink(&terminal.screen, vstr_from_cstr("")), CLEARTTY_OK);
        check_equal(cleartty_screen_set_hyperlink(&terminal.screen, vstr_from_cstr("https://new.test")), CLEARTTY_OK);
        cleartty_screen_put(&terminal.screen, 'Y');
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, CLEARTTY_LINK_MAX_SLOTS - 1u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://new.test");
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 0u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://a.test/0");
    }
    it("exports immutable copies with atomic bounds and excludes metadata from GPU flags") {
        cleartty_cell_text cells[8];
        size_t copied, count;
        check_equal(link_feed(&terminal, "\x1b]8;;https://a.test\x07\x1b[1mA"), CLEARTTY_OK);
        memcpy(uri, "untouched", sizeof("untouched")); length = 99u;
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 0u, uri, 3u, &length), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(uri, "untouched"); check_equal(length, strlen("https://a.test"));
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 8u, 0u, uri, sizeof(uri), &length), CLEARTTY_INVALID_ARGUMENT);
        check_equal(length, strlen("https://a.test"));
        check_equal(cleartty_screen_copy_hyperlink(&terminal.screen, 0u, 0u, NULL, 0u, &length), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &snapshot, 2u, 8u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&snapshot, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_cell_builder_build_row(&snapshot, 0u, cells, 8u, &count), CLEARTTY_OK);
        check_equal(cells[0].flags, (uint8_t)CLEARTTY_ATTR_BOLD);
        cleartty_screen_reset(&terminal.screen);
        check_equal(cleartty_cell_builder_build_row(&snapshot, 0u, cells, 8u, &count), CLEARTTY_OK);
        check_equal(cells[0].flags, (uint8_t)CLEARTTY_ATTR_BOLD); /* Snapshots never dereference link IDs. */
    }
    it("opens only explicit allowed HTTP targets through the synchronous opener and propagates errors") {
        static const char *blocked[] = {"", "file:///C:/x", "javascript:alert(1)", "mailto:a@b", "ftp://a",
            "https://", "https:///path", "https://a@b/", "https://%61.test", "https://a/ bad", "https://a/\"x",
            "https://a/\\x", "https://a/<x>", "https://a/%", "https://a/%zz", "https://a/\n", "https://a/\xc2\x9b"};
        open_probe probe = {0};
        size_t i;
        for (i = 0u; i < sizeof(blocked) / sizeof(blocked[0]); ++i)
            check_equal(cleartty_hyperlink_open(vstr_from_cstr(blocked[i]), &probe, capture_open), CLEARTTY_INVALID_DATA);
        check_equal(probe.calls, 0u);
        check_equal(cleartty_hyperlink_open(vstr_from_cstr("HtTpS://example.org/a%20b?x=1&y=2#z"), &probe, capture_open), CLEARTTY_OK);
        check_equal(probe.calls, 1u);
        check_equal(probe.uri, "HtTpS://example.org/a%20b?x=1&y=2#z");
        probe.result = CLEARTTY_IO_ERROR;
        check_equal(cleartty_hyperlink_open(vstr_from_cstr("http://[::1]:80/"), &probe, capture_open), CLEARTTY_IO_ERROR);
        check_equal(probe.calls, 2u);
    }
}
