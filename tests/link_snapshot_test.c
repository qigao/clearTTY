#include <cleartty/terminal.h>
#include <cleartty/hyperlink.h>
#include <tinytest.h>
#include <string.h>
#include "allocation_fixture.h"

static gty_status feed_links(gty_terminal *terminal, const char *text) {
    return gty_terminal_feed(terminal, (const uint8_t *)text, strlen(text));
}

suite("visible link snapshots") {
    static gty_terminal terminal;
    static gty_link_snapshot *links;
    before_each() { check_equal(gty_terminal_init_with_history(gty_heap_allocator(), &terminal, 4u, 40u, 8u), GTY_OK); }
    after_each() { gty_link_snapshot_destroy(links); links = NULL; gty_terminal_destroy(&terminal); }

    it("owns deduplicated OSC and plain targets in visible reading order") {
        check_equal(feed_links(&terminal, "\x1b]8;;https://first.invalid\x07" "A\x1b]8;;\x07 "
            "https://second.invalid/ \x1b]8;;https://first.invalid\x07" "B\x1b]8;;\x07 "
            "\x1b]8;;file:///blocked\x07" "https://hidden.invalid/ \x1b]8;;\x07"), GTY_OK);
        check_equal(gty_screen_links_snapshot(&terminal.screen, &links), GTY_OK);
        check_equal(links->count, (size_t)2u); check_true(vstr_eq(links->targets[0].uri, vstr_from_cstr("https://first.invalid")));
        check_true(vstr_eq(links->targets[1].uri, vstr_from_cstr("https://second.invalid/")));
        check_equal(links->targets[0].row, UINT32_C(0)); check_equal(links->targets[0].col, UINT32_C(0));
        check_equal(links->generation, terminal.screen.generation);
        gty_screen_reset(&terminal.screen);
        check_true(vstr_eq(links->targets[0].uri, vstr_from_cstr("https://first.invalid")));
    }
    it("recovers full wrapped targets from a visible middle and from leading wrappers") {
        gty_terminal_destroy(&terminal);
        check_equal(gty_terminal_init_with_history(gty_heap_allocator(), &terminal, 2u, 8u, 12u), GTY_OK);
        check_equal(feed_links(&terminal, "(https://example.invalid/a/long/path) "), GTY_OK);
        check_true(terminal.screen.history_count > 0u);
        check_equal(gty_screen_links_snapshot(&terminal.screen, &links), GTY_OK);
        check_equal(links->count, (size_t)1u); check_true(vstr_eq(links->targets[0].uri, vstr_from_cstr("https://example.invalid/a/long/path")));
        check_equal(links->targets[0].row, UINT32_C(0));
        gty_link_snapshot_destroy(links); links = NULL;
        check_true(gty_screen_scroll_view(&terminal.screen, INT64_MAX));
        check_equal(gty_screen_links_snapshot(&terminal.screen, &links), GTY_OK);
        check_equal(links->count, (size_t)1u); check_true(vstr_eq(links->targets[0].uri, vstr_from_cstr("https://example.invalid/a/long/path")));
    }
    it("includes wide and printed-space OSC labels but excludes hidden history and the inactive bank") {
        check_equal(gty_screen_set_hyperlink(&terminal.screen, vstr_from_cstr("https://wide.invalid")), GTY_OK);
        check_equal(gty_screen_put(&terminal.screen, 0x4e2du), GTY_OK);
        check_equal(gty_screen_put(&terminal.screen, ' '), GTY_OK);
        check_equal(gty_screen_set_hyperlink(&terminal.screen, vstr_from_cstr("")), GTY_OK);
        check_equal(gty_screen_links_snapshot(&terminal.screen, &links), GTY_OK);
        check_equal(links->count, (size_t)1u); check_equal(links->targets[0].col, UINT32_C(0));
        gty_link_snapshot_destroy(links); links = NULL;
        check_equal(feed_links(&terminal, "\x1b[?1049halt"), GTY_OK);
        check_equal(gty_screen_links_snapshot(&terminal.screen, &links), GTY_OK); check_equal(links->count, (size_t)0u);
        gty_link_snapshot_destroy(links); links = NULL;
        check_equal(feed_links(&terminal, "\x1b[?1049l\r\n\r\n\r\n\r\n"), GTY_OK);
        check_equal(gty_screen_links_snapshot(&terminal.screen, &links), GTY_OK); check_equal(links->count, (size_t)0u);
    }
    it("rejects a sixty-fifth unique target without truncating or replacing the published snapshot") {
        static const char digits[] = "0123456789abcdef"; char target[] = "https://e.invalid/00";
        gty_terminal_destroy(&terminal); check_equal(gty_terminal_init_with_history(gty_heap_allocator(), &terminal, 1u, 80u, 0u), GTY_OK);
        for (unsigned i = 0u; i < GTY_LINK_MAX_VISIBLE_TARGETS; ++i) {
            target[sizeof(target) - 3u] = digits[i >> 4u]; target[sizeof(target) - 2u] = digits[i & 15u];
            check_equal(gty_screen_set_hyperlink(&terminal.screen, vstr_from_cstr(target)), GTY_OK);
            check_equal(gty_screen_put(&terminal.screen, 'x'), GTY_OK);
        }
        check_equal(gty_screen_links_snapshot(&terminal.screen, &links), GTY_OK);
        check_equal(links->count, (size_t)GTY_LINK_MAX_VISIBLE_TARGETS); gty_link_snapshot *previous = links;
        check_equal(gty_screen_set_hyperlink(&terminal.screen, vstr_from_cstr("https://extra.invalid")), GTY_OK);
        check_equal(gty_screen_put(&terminal.screen, 'x'), GTY_OK);
        check_equal(gty_screen_links_snapshot(&terminal.screen, &links), GTY_CAPACITY_EXCEEDED);
        check_true(links == previous); check_equal(links->count, (size_t)64u);
    }
    it("preserves outputs on malformed metadata graphemes and hyperlink handles") {
        check_equal(gty_screen_links_snapshot(&terminal.screen, &links), GTY_OK); gty_link_snapshot *previous = links;
        check_equal(feed_links(&terminal, "x"), GTY_OK);
        terminal.screen.row_states[0].used = terminal.screen.cols + 1u;
        check_equal(gty_screen_links_snapshot(&terminal.screen, &links), GTY_INVALID_DATA); check_true(links == previous);
        terminal.screen.row_states[0].used = 1u;
        terminal.screen.cells[0].codepoint = GTY_GRAPHEME_HANDLE_BASE + GTY_GRAPHEME_MAX_ENTRIES;
        check_equal(gty_screen_links_snapshot(&terminal.screen, &links), GTY_INVALID_DATA);
        terminal.screen.cells[0].codepoint = 'x'; terminal.screen.cells[0].attrs = 1u << GTY_ATTR_LINK_SHIFT;
        check_equal(gty_screen_links_snapshot(&terminal.screen, &links), GTY_INVALID_STATE); check_true(links == previous);
    }
    it("bounds leading-wrapper discovery and recognizes a visible wrapper inside an older URL") {
        gty_terminal_destroy(&terminal); check_equal(gty_terminal_init_with_history(gty_heap_allocator(), &terminal, 2u, 80u, 64u), GTY_OK);
        for (unsigned i = 0u; i < 4100u; ++i) check_equal(gty_screen_put(&terminal.screen, '('), GTY_OK);
        check_equal(feed_links(&terminal, "https://a.invalid/ "), GTY_OK);
        check_equal(gty_screen_links_snapshot(&terminal.screen, &links), GTY_OK); check_equal(links->count, (size_t)0u);
        gty_link_snapshot_destroy(links); links = NULL;
        gty_terminal_destroy(&terminal); check_equal(gty_terminal_init_with_history(gty_heap_allocator(), &terminal, 1u, 1u, 32u), GTY_OK);
        check_equal(feed_links(&terminal, "https://a/( "), GTY_OK);
        check_true(gty_screen_scroll_view(&terminal.screen, 1));
        check_equal(gty_screen_links_snapshot(&terminal.screen, &links), GTY_OK);
        check_equal(links->count, (size_t)1u); check_true(vstr_eq(links->targets[0].uri, vstr_from_cstr("https://a/(")));
    }
}

suite("allocator-owned immutable link snapshots") {
    static allocation_probe memory;
    static gty_terminal source;
    static gty_link_snapshot *snapshot,*previous;
    static char bytes[GTY_LINK_MAX_VISIBLE_TARGETS][GTY_LINK_MAX_BYTES+1];
    static gty_link_target inputs[GTY_LINK_MAX_VISIBLE_TARGETS];
    before_each() {
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        for (size_t i=0u;i<GTY_LINK_MAX_VISIBLE_TARGETS;++i) {
            memset(bytes[i],'a',GTY_LINK_MAX_BYTES); memcpy(bytes[i],"https://e/",10u);
            bytes[i][GTY_LINK_MAX_BYTES-2u]="0123456789abcdef"[i>>4u];
            bytes[i][GTY_LINK_MAX_BYTES-1u]="0123456789abcdef"[i&15u];
            bytes[i][GTY_LINK_MAX_BYTES]='\0';
            inputs[i]=(gty_link_target){vstr_from_buf(bytes[i],GTY_LINK_MAX_BYTES),(uint32_t)i,(uint32_t)(i*2u)};
        }
    }
    after_each() {
        if (snapshot!=previous) gty_link_snapshot_destroy(snapshot);
        gty_link_snapshot_destroy(previous); snapshot=previous=NULL;
        gty_terminal_destroy(&source);
        check_equal(memory.live,(size_t)0u); check_equal(memory.used,(size_t)0u);
    }
    it("allocates only metadata for an empty immutable snapshot") {
        check_equal(gty_link_snapshot_create(allocation_probe_allocator(&memory),NULL,0u,71u,&snapshot),GTY_OK);
        check_equal(snapshot->count,(size_t)0u); check_equal(snapshot->generation,UINT64_C(71));
        check_equal(memory.calls,(size_t)1u); check_equal(memory.live,(size_t)1u);
    }
    it("owns all64 maximal URI payloads across backing relocation and source mutation") {
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(gty_link_snapshot_create(allocator,inputs,GTY_LINK_MAX_VISIBLE_TARGETS,72u,&snapshot),GTY_OK);
        allocator=(stl_allocator){0}; check_null(allocator.allocate);
        check_equal(snapshot->count,(size_t)GTY_LINK_MAX_VISIBLE_TARGETS);
        for (size_t i=0u;i<snapshot->count;++i) {
            check_true(vstr_eq(snapshot->targets[i].uri,inputs[i].uri));
            check_true(snapshot->targets[i].uri.data!=inputs[i].uri.data);
            check_equal(snapshot->targets[i].uri.len,(size_t)GTY_LINK_MAX_BYTES);
            check_equal(snapshot->targets[i].uri.data[GTY_LINK_MAX_BYTES],'\0');
            check_equal(snapshot->targets[i].row,(uint32_t)i); check_equal(snapshot->targets[i].col,(uint32_t)(i*2u));
            bytes[i][20]='z'; check_equal(snapshot->targets[i].uri.data[20],'a');
        }
        check_true(memory.calls>3u);
    }
    it("deduplicates exact Unicode bytes while preserving first occurrence coordinates") {
        inputs[0]=(gty_link_target){vstr_from_cstr("https://e/\xe4\xb8\xad\xf0\x9f\x98\x80"),2u,3u};
        inputs[1]=inputs[0]; inputs[1].row=9u; inputs[2]=(gty_link_target){vstr_from_cstr("https://e/other"),4u,5u};
        check_equal(gty_link_snapshot_create(allocation_probe_allocator(&memory),inputs,3u,7u,&snapshot),GTY_OK);
        check_equal(snapshot->count,(size_t)2u); check_true(vstr_eq(snapshot->targets[0].uri,inputs[0].uri));
        check_true(vstr_eq(snapshot->targets[1].uri,inputs[2].uri));
        check_equal(snapshot->targets[0].row,2u); check_equal(snapshot->targets[0].col,3u);
        check_equal(snapshot->targets[1].row,4u); check_equal(snapshot->targets[1].col,5u);
    }
    it("rejects invalid arguments and malformed or disallowed producer targets before allocation") {
        stl_allocator allocator=allocation_probe_allocator(&memory),absent={0};
        check_equal(gty_link_snapshot_create(absent,NULL,0u,0u,&snapshot),GTY_INVALID_ARGUMENT);
        check_equal(gty_link_snapshot_create(allocator,NULL,1u,0u,&snapshot),GTY_INVALID_ARGUMENT);
        check_equal(gty_link_snapshot_create(allocator,inputs,1u,0u,NULL),GTY_INVALID_ARGUMENT);
        check_equal(gty_link_snapshot_create(allocator,inputs,GTY_LINK_MAX_VISIBLE_TARGETS+1u,0u,&snapshot),GTY_CAPACITY_EXCEEDED);
        inputs[0].uri=(vstr){NULL,1u};
        check_equal(gty_link_snapshot_create(allocator,inputs,1u,0u,&snapshot),GTY_INVALID_ARGUMENT);
        inputs[0].uri=vstr_from_buf(bytes[0],GTY_LINK_MAX_BYTES+1u);
        check_equal(gty_link_snapshot_create(allocator,inputs,1u,0u,&snapshot),GTY_CAPACITY_EXCEEDED);
        const char *bad[]={"","file:///blocked","https://e/\xff","https://e/\n"};
        for (size_t i=0u;i<4u;++i) {
            inputs[0].uri=vstr_from_cstr(bad[i]);
            check_equal(gty_link_snapshot_create(allocator,inputs,1u,0u,&snapshot),GTY_INVALID_DATA);
        }
        inputs[0].uri=vstr_from_buf("https://e/x\0y",13u);
        check_equal(gty_link_snapshot_create(allocator,inputs,1u,0u,&snapshot),GTY_INVALID_DATA);
        check_null(snapshot); check_equal(memory.calls,(size_t)0u);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("releases every partial producer allocation on refusal=%u and preserves the prior output",capacity) {
        check_equal(gty_link_snapshot_create(allocation_probe_allocator(&memory),inputs,GTY_LINK_MAX_VISIBLE_TARGETS,1u,&snapshot),GTY_OK);
        size_t calls=memory.calls; gty_link_snapshot_destroy(snapshot); snapshot=NULL;
        check_equal(memory.used,(size_t)0u);
        check_equal(gty_link_snapshot_create(gty_heap_allocator(),NULL,0u,71u,&previous),GTY_OK);
        for (size_t point=1u;point<=calls;++point) {
            memory=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            snapshot=previous;
            check_equal(gty_link_snapshot_create(allocation_probe_allocator(&memory),inputs,GTY_LINK_MAX_VISIBLE_TARGETS,2u,&snapshot),
                capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
            check_true(snapshot==previous); check_equal(snapshot->generation,UINT64_C(71));
            check_equal(memory.calls,point); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        }
    }
    }
    it("admits its exact selected peak and refuses one byte less without publishing") {
        check_equal(gty_link_snapshot_create(allocation_probe_allocator(&memory),inputs,GTY_LINK_MAX_VISIBLE_TARGETS,1u,&snapshot),GTY_OK);
        size_t peak=memory.peak; gty_link_snapshot_destroy(snapshot); snapshot=NULL;
        memory=(allocation_probe){.limit=peak,.failure=STL_OUT_OF_MEMORY};
        check_equal(gty_link_snapshot_create(allocation_probe_allocator(&memory),inputs,GTY_LINK_MAX_VISIBLE_TARGETS,1u,&snapshot),GTY_OK);
        check_equal(memory.peak,peak); gty_link_snapshot_destroy(snapshot); snapshot=NULL;
        memory=(allocation_probe){.limit=peak-1u,.failure=STL_OUT_OF_MEMORY};
        check_equal(gty_link_snapshot_create(allocation_probe_allocator(&memory),inputs,GTY_LINK_MAX_VISIBLE_TARGETS,1u,&snapshot),GTY_CAPACITY_EXCEEDED);
        check_null(snapshot); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("charges actual Screen capture and releases all partial storage on refusal=%u",capacity) {
        check_equal(gty_terminal_init_with_history(allocation_probe_allocator(&memory),&source,1u,80u,0u),GTY_OK);
        for (size_t i=0u;i<GTY_LINK_MAX_VISIBLE_TARGETS;++i) {
            check_equal(gty_screen_set_hyperlink(&source.screen,inputs[i].uri),GTY_OK);
            check_equal(gty_screen_put(&source.screen,'x'),GTY_OK);
        }
        size_t base_calls=memory.calls,retained=memory.used,live=memory.live;
        check_equal(gty_screen_links_snapshot(&source.screen,&snapshot),GTY_OK);
        size_t calls=memory.calls-base_calls;
        gty_link_snapshot_destroy(snapshot); snapshot=NULL; check_equal(memory.used,retained);
        check_equal(gty_link_snapshot_create(gty_heap_allocator(),NULL,0u,71u,&previous),GTY_OK);
        for (size_t point=1u;point<=calls;++point) {
            size_t before=memory.calls; memory.fail_at=before+point;
            memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY; snapshot=previous;
            check_equal(gty_screen_links_snapshot(&source.screen,&snapshot),capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
            check_true(snapshot==previous); check_equal(memory.calls,before+point);
            check_equal(memory.used,retained); check_equal(memory.live,live);
        }
        memory.fail_at=0u; snapshot=NULL;
        check_equal(gty_screen_links_snapshot(&source.screen,&snapshot),GTY_OK);
        gty_terminal_destroy(&source);
        check_equal(snapshot->count,(size_t)GTY_LINK_MAX_VISIBLE_TARGETS);
        for (size_t i=0u;i<snapshot->count;++i) check_true(vstr_eq(snapshot->targets[i].uri,inputs[i].uri));
    }
    }
}
