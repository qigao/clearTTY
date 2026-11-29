#include <cleartty/font_discovery.h>
#include <cleartty/terminal.h>
#include "font_queries_fixture.h"
#include "allocation_fixture.h"
#include <string.h>

suite("native explicit font file assets") {
    static allocation_probe memory;
    static gty_font_asset regular, sized, bold;
    static gty_font *font;
    static gty_terminal terminal;
    static gty_render_state snapshot;

    before_each() {
        memory = (allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
    }
    after_each() {
        gty_font_destroy(font); font = NULL;
        gty_render_state_destroy(&snapshot);
        gty_terminal_destroy(&terminal);
        gty_font_asset_destroy(&regular);
        gty_font_asset_destroy(&sized);
        gty_font_asset_destroy(&bold);
        check_equal(memory.used,(size_t)0u);
        check_equal(memory.live,(size_t)0u);
    }
    it("loads physical weights and builds a real glyph row from the retained font bytes") {
        stl_allocator allocator = allocation_probe_allocator(&memory);
        check_equal(gty_font_asset_file(allocator,CLEARTTY_FONT_REGULAR_PATH,400u,&regular),GTY_OK);
        check_equal(regular.weight,400u); check_equal(regular.face_index,0u);
        check_equal(gty_font_asset_file_sized(allocator,CLEARTTY_FONT_REGULAR_PATH,400u,18u,&sized),GTY_OK);
        check_equal(sized.face_index,regular.face_index); check_equal(sized.weight,regular.weight);
        check_equal(sized.bytes.len,regular.bytes.len);
        check_equal(sized.bytes.data,regular.bytes.data,regular.bytes.len);
        check_equal(gty_font_asset_file(allocator,CLEARTTY_FONT_BOLD_PATH,700u,&bold),GTY_OK);
        check_equal(bold.weight,700u); check_equal(bold.face_index,0u);
        check_equal(regular.bytes.data[regular.bytes.len],'\0');
        check_equal(sized.bytes.data[sized.bytes.len],'\0');
        check_equal(bold.bytes.data[bold.bytes.len],'\0');
        check_equal(memory.live,(size_t)3u);
        check_equal(memory.used,regular.bytes.len+sized.bytes.len+bold.bytes.len+3u);

        const gty_font_options options = {18u,4096u,4096u,8u,true};
        const gty_font_axes axes = {0};
        const gty_font_source source = {regular.bytes,regular.face_index};
        check_equal(gty_font_create_configured(gty_heap_allocator(),source,&options,1.0f,&axes,400u,&font),GTY_OK);
        gty_font_asset_destroy(&regular);
        check_true(test_font_has_codepoint(font,0xf002u));
        check_equal(gty_terminal_init(gty_heap_allocator(),&terminal,2u,8u),GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(),&snapshot,2u,8u),GTY_OK);
        const char content[] = "A\xef\x80\x82";
        check_equal(gty_terminal_feed(&terminal,(const uint8_t *)content,sizeof(content)-1u),GTY_OK);
        size_t copied,count;
        gty_cell_text cells[8];
        check_equal(gty_render_state_sync(&snapshot,&terminal.screen,&copied),GTY_OK);
        check_equal(gty_font_build_row(font,&snapshot,0u,cells,8u,&count),GTY_OK);
        check_equal(count,(size_t)2u);
        check_greater(test_font_atlas(font).length,(size_t)0u);
    }
    it("discovers actual installed upright faces with exact weights and rejects family substitution") {
#if defined(_WIN32)
        const char *family = "Consolas";
#elif defined(__APPLE__)
        const char *family = "Menlo";
#else
        const char *family = "DejaVu Sans Mono";
#endif
        stl_allocator allocator = allocation_probe_allocator(&memory);
        check_equal(gty_font_asset_family(allocator,vstr_from_cstr(family),400u,&regular),GTY_OK);
        check_equal(regular.weight,400u);
        check_equal(gty_font_asset_family(allocator,vstr_from_cstr(family),700u,&bold),GTY_OK);
        check_equal(bold.weight,700u);
        check_equal(memory.live,(size_t)2u);
        check_equal(memory.used,regular.bytes.len+bold.bytes.len+2u);
        check_equal(gty_font_asset_family(allocator,vstr_from_cstr("ClearTTY no such family 7"),400u,&sized),GTY_INVALID_DATA);
        check_null(sized.bytes.data);
        const char bad[] = {'A','\0','B'};
        check_equal(gty_font_asset_family(allocator,vstr_from_buf(bad,sizeof(bad)),400u,&sized),GTY_INVALID_DATA);
        check_equal(gty_font_asset_family(allocator,vstr_from_cstr("12345678901234567890123456789012"),400u,&sized),GTY_CAPACITY_EXCEEDED);
        check_equal(gty_font_asset_family(allocator,vstr_from_cstr(family),700u,&regular),GTY_INVALID_STATE);
        const gty_font_options options = {18u,4096u,4096u,8u,true};
        const gty_font_axes axes = {0};
        check_equal(gty_font_create_configured(gty_heap_allocator(),
            (gty_font_source){bold.bytes,bold.face_index},&options,1.0f,&axes,700u,&font),GTY_OK);
        gty_font_asset_destroy(&bold);
        check_true(test_font_has_codepoint(font,'A'));
    }
    it("rejects non-file sources wrong physical weight and selected allocation failure without publication") {
        stl_allocator allocator = allocation_probe_allocator(&memory);
        check_equal(gty_font_asset_file(allocator,CLEARTTY_FONT_DIRECTORY,400u,&regular),GTY_IO_ERROR);
        check_equal(gty_font_asset_file(allocator,CLEARTTY_FONT_DIRECTORY "/missing.ttf",400u,&regular),GTY_IO_ERROR);
        check_equal(gty_font_asset_file(allocator,"\xc0\xaf",400u,&regular),GTY_INVALID_DATA);
        check_equal(gty_font_asset_file(allocator,CLEARTTY_FONT_REGULAR_PATH,700u,&regular),GTY_INVALID_DATA);
        check_null(regular.bytes.data); check_equal(memory.used,(size_t)0u);
        memory.fail_at = memory.calls+1u;
        check_equal(gty_font_asset_file(allocator,CLEARTTY_FONT_REGULAR_PATH,400u,&regular),GTY_OUT_OF_MEMORY);
        check_null(regular.bytes.data); check_equal(memory.used,(size_t)0u);
    }
}
