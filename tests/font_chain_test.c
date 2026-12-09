#include "font_queries_fixture.h"
#include "bdf_font_fixture.h"
#include "font_style_fixture.h"
#include "colr_font_fixture.h"
#include "allocation_fixture.h"
#include <cleartty/terminal.h>
#include <string.h>
static vstr chain_blob(hb_blob_t *blob) {
    unsigned length; const char *bytes = hb_blob_get_data(blob, &length);
    return vstr_from_buf(bytes, length);
}
suite("explicit font coverage chain") {
    static hb_blob_t *primary_blob, *secondary_blob, *color_blob;
    static tstr primary_text;
    static cleartty_font_source sources[CLEARTTY_FONT_CHAIN_MAX];
    static cleartty_font *font, *clone, *single;
    static cleartty_terminal terminal;
    static cleartty_render_state state;
    static allocation_probe memory, clones;
    static hb_blob_t *style_blobs[CLEARTTY_FONT_STYLE_COUNT-1];
    static cleartty_font_style_source styles[CLEARTTY_FONT_STYLE_COUNT-1];
    static const cleartty_font_options options = {16u, 128u, 128u, 16u, true};
    static const cleartty_font_axes no_axes = {0};
    before_each() {
        memory = (allocation_probe){.limit = SIZE_MAX}; clones = (allocation_probe){.limit = SIZE_MAX};
        primary_blob = test_bdf_font(TEST_BDF_REGULAR); check_not_null(primary_blob);
        secondary_blob = test_bdf_font(TEST_BDF_MISSING_M); check_not_null(secondary_blob);
        primary_text = tstr_from_v(chain_blob(primary_blob)); check_not_null(primary_text);
        char *wide = strstr(primary_text, "ENCODING 19968"); check_not_null(wide); wide[13] = '9';
        char *acute = strstr(primary_text, "ENCODING 769"); check_not_null(acute); memcpy(acute+9u,"770",3u);
        char *emoji = strstr(primary_text, "ENCODING 128512"); check_not_null(emoji); emoji[14] = '3';
        sources[0] = (cleartty_font_source){tstr_to_v(primary_text),0u};
        for (size_t i = 1u; i < CLEARTTY_FONT_CHAIN_MAX; ++i) sources[i] = (cleartty_font_source){chain_blob(secondary_blob),0u};
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 1u, 16u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 1u, 16u), CLEARTTY_OK);
    }
    after_each() {
        cleartty_font_destroy(clone); clone = NULL; cleartty_font_destroy(font); font = NULL;
        cleartty_font_destroy(single); single = NULL;
        for (size_t i = 0u; i < CLEARTTY_FONT_STYLE_COUNT-1u; ++i) { hb_blob_destroy(style_blobs[i]); style_blobs[i] = NULL; }
        hb_blob_destroy(color_blob); color_blob = NULL; hb_blob_destroy(primary_blob); hb_blob_destroy(secondary_blob);
        tstr_free(primary_text); primary_text = NULL;
        cleartty_render_state_destroy(&state); cleartty_terminal_destroy(&terminal);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        check_equal(clones.used,(size_t)0u); check_equal(clones.live,(size_t)0u);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity) {
    for(size_t point=1u;point<=2u;++point) {
    it("charges cloned shaping arrays and returns the original refusal capacity=%u point=%zu",capacity,point) {
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),sources[0].bytes,&options,&font),CLEARTTY_OK);
        check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)"M",1u),CLEARTTY_OK);
        size_t copied;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        size_t calls=clones.calls,retained=memory.used,parent_calls=memory.calls;
        clones.fail_at=calls+point;clones.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        cleartty_cell_text cells[64],untouched[64];memset(cells,0xa5,sizeof(cells));memcpy(untouched,cells,sizeof(cells));size_t count=23u;
        cleartty_status failure=capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY;
        check_equal(cleartty_font_build_row(clone,&state,0u,cells,64u,&count),failure);
        check_equal(count,(size_t)0u);check_equal(cells,untouched,sizeof(cells));check_equal(clones.calls,calls+point);
        check_equal(cleartty_font_build_row(clone,&state,0u,cells,64u,&count),failure);
        check_equal(clones.calls,calls+point);check_equal(memory.used,retained);check_equal(memory.calls,parent_calls);
        check_equal(cleartty_font_build_row(font,&state,0u,cells,64u,&count),CLEARTTY_OK);check_greater(count,(size_t)0u);
        cleartty_font_destroy(clone);clone=NULL;check_equal(clones.used,(size_t)0u);
    }
    }
    }
    for(unsigned short_limit=0u;short_limit<2u;++short_limit) {
    it("admits the actual independent clone and first shaping peak short=%u",short_limit) {
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),sources[0].bytes,&options,&font),CLEARTTY_OK);
        check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)"M",1u),CLEARTTY_OK);
        size_t copied;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        cleartty_cell_text cells[64];size_t count;
        check_equal(cleartty_font_build_row(clone,&state,0u,cells,64u,&count),CLEARTTY_OK);size_t peak=clones.peak;
        /* Three retained clone objects plus two first-row arrays. */
        check_equal(clones.calls,(size_t)5u);cleartty_font_destroy(clone);clone=NULL;
        clones.limit=peak-short_limit;
        check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);
        check_equal(cleartty_font_build_row(clone,&state,0u,cells,64u,&count),short_limit!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OK);
    }
    }
    it("selects four physical style primaries and shares only the explicit whole-cluster coverage chain") {
        for (size_t i = 0u; i < CLEARTTY_FONT_STYLE_COUNT-1u; ++i) {
            style_blobs[i] = test_style_font((unsigned)i+1u,false); check_not_null(style_blobs[i]);
            styles[i] = (cleartty_font_style_source){{chain_blob(style_blobs[i]),0u},i == 1u ? 400u : 700u};
        }
        check_equal(cleartty_font_create_styled_chain(allocation_probe_allocator(&memory),sources,2u,styles,&options,1.f,&no_axes,400u,&font),CLEARTTY_OK);
        size_t atlases; check_equal(cleartty_font_get_atlas_count(font,&atlases),CLEARTTY_OK); check_equal(atlases,(size_t)5u);
        const char input[] = "A\x1b[1mA\x1b[22;3mA\x1b[1mA\xe4\xb8\x80\x1b[0m\xe4\xb8\x80";
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)input,sizeof(input)-1u),CLEARTTY_OK);
        size_t copied; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        cleartty_cell_text cells[64]; size_t count;
        check_equal(cleartty_font_build_row(font,&state,0u,cells,64u,&count),CLEARTTY_OK); check_equal(count,(size_t)6u);
        const uint8_t expected[] = {0u,2u,3u,4u,1u,1u};
        for (size_t i = 0u; i < count; ++i) check_equal(cells[i].atlas,expected[i]);
        check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);
        cleartty_font_destroy(font); font = NULL;
        for (size_t i = 0u; i < CLEARTTY_FONT_STYLE_COUNT-1u; ++i) { hb_blob_destroy(style_blobs[i]); style_blobs[i] = NULL; }
        check_equal(cleartty_font_build_row(clone,&state,0u,cells,64u,&count),CLEARTTY_OK);
        check_equal(count,(size_t)6u);
        for (size_t i = 0u; i < count; ++i) check_equal(cells[i].atlas,expected[i]);
    }
    it("keeps unavailable styles and missing styled glyphs from borrowing another primary") {
        styles[0] = styles[2] = (cleartty_font_style_source){0};
        style_blobs[1] = test_style_font(2u,true); check_not_null(style_blobs[1]);
        styles[1] = (cleartty_font_style_source){{chain_blob(style_blobs[1]),0u},400u};
        check_equal(cleartty_font_create_styled_chain(allocation_probe_allocator(&memory),sources,2u,styles,&options,1.f,&no_axes,400u,&font),CLEARTTY_OK);
        const char input[] = "M\x1b[1mM\x1b[22;3mM\x1b[0mM";
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)input,sizeof(input)-1u),CLEARTTY_OK);
        size_t copied,count; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        cleartty_cell_text cells[64]; check_equal(cleartty_font_build_row(font,&state,0u,cells,64u,&count),CLEARTTY_OK);
        check_equal(count,(size_t)2u); check_equal(cells[0].grid_x,(uint16_t)0u); check_equal(cells[1].grid_x,(uint16_t)3u);
    }
    for (unsigned mismatch = 0u; mismatch < 3u; ++mismatch) {
    it("rejects a requested physical style or weight mismatch before publication mismatch=%u", mismatch) {
        for (size_t i = 0u; i < CLEARTTY_FONT_STYLE_COUNT-1u; ++i) styles[i] = (cleartty_font_style_source){0};
        style_blobs[0] = test_style_font(mismatch == 1u ? 2u : 0u,false); check_not_null(style_blobs[0]);
        size_t slot = mismatch == 0u ? 1u : 0u;
        styles[slot] = (cleartty_font_style_source){{chain_blob(style_blobs[0]),0u},mismatch == 2u ? 700u : 400u};
        check_equal(cleartty_font_create_styled_chain(allocation_probe_allocator(&memory),sources,2u,styles,&options,1.f,&no_axes,400u,&font),CLEARTTY_INVALID_DATA);
        check_null(font); check_equal(memory.used,(size_t)0u);
    }
    }
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    it("unwinds every selected styled-constructor and cloned-style failure capacity=%u", capacity) {
        for (size_t i = 0u; i < CLEARTTY_FONT_STYLE_COUNT-1u; ++i) {
            style_blobs[i] = test_style_font((unsigned)i+1u,false); check_not_null(style_blobs[i]);
            styles[i] = (cleartty_font_style_source){{chain_blob(style_blobs[i]),0u},i == 1u ? 400u : 700u};
        }
        check_equal(cleartty_font_create_styled_chain(allocation_probe_allocator(&memory),sources,2u,styles,&options,1.f,&no_axes,400u,&font),CLEARTTY_OK);
        size_t calls = memory.calls, peak = memory.peak;
        check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);
        size_t clone_calls = clones.calls, retained = memory.used;
        cleartty_font_destroy(clone); clone = NULL;
        for (size_t point = 1u; point <= clone_calls; ++point) {
            clones = (allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY};
            check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),capacity ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
            check_null(clone); check_equal(clones.used,(size_t)0u); check_equal(memory.used,retained);
        }
        cleartty_font_destroy(font); font = NULL;
        for (size_t point = 1u; point <= calls; ++point) {
            memory = (allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY};
            check_equal(cleartty_font_create_styled_chain(allocation_probe_allocator(&memory),sources,2u,styles,&options,1.f,&no_axes,400u,&font),
                capacity ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
            check_null(font); check_equal(memory.used,(size_t)0u); check_equal(memory.calls,point);
        }
        memory = (allocation_probe){.limit=peak};
        check_equal(cleartty_font_create_styled_chain(allocation_probe_allocator(&memory),sources,2u,styles,&options,1.f,&no_axes,400u,&font),CLEARTTY_OK);
        check_equal(memory.peak,peak); cleartty_font_destroy(font); font = NULL;
        memory = (allocation_probe){.limit=peak-1u};
        check_equal(cleartty_font_create_styled_chain(allocation_probe_allocator(&memory),sources,2u,styles,&options,1.f,&no_axes,400u,&font),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(font); check_equal(memory.used,(size_t)0u);
    }
    }
    it("reports the same ordered whole-cluster face choice without splitting a cluster") {
        check_equal(cleartty_font_create_chain(allocation_probe_allocator(&memory),sources,2u,&options,1.f,&no_axes,0u,&font),CLEARTTY_OK);
        const uint32_t values[][3] = {{'M'},{0x4e00u},{'A',0x301u},{'M',0x301u},{0x10ffffu},{'A',0xfe0fu},{0x1f600u}};
        const size_t lengths[] = {1u,1u,2u,2u,1u,2u,1u},expected[] = {0u,1u,1u,SIZE_MAX,SIZE_MAX,0u,1u};
        for (size_t i = 0u; i < sizeof(lengths)/sizeof(*lengths); ++i) {
            size_t slot = 99u; cleartty_grapheme_view text = {values[i],lengths[i]};
            check_equal(cleartty_font_resolve_grapheme(font,text,&slot),CLEARTTY_OK); check_equal(slot,expected[i]);
        }
        check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);
        cleartty_font_destroy(font); font = NULL;
        size_t slot; cleartty_grapheme_view chinese = {values[1],1u};
        check_equal(cleartty_font_resolve_grapheme(clone,chinese,&slot),CLEARTTY_OK); check_equal(slot,(size_t)1u);
    }
    it("preserves coverage output on invalid scalar view and size admission") {
        check_equal(cleartty_font_create_chain(allocation_probe_allocator(&memory),sources,2u,&options,1.f,&no_axes,0u,&font),CLEARTTY_OK);
        const uint32_t bad[] = {0xd800u,0x110000u}; size_t slot = 99u;
        for (size_t i = 0u; i < 2u; ++i) {
            cleartty_grapheme_view text = {bad+i,1u};
            check_equal(cleartty_font_resolve_grapheme(font,text,&slot),CLEARTTY_INVALID_ARGUMENT); check_equal(slot,(size_t)99u);
        }
        cleartty_grapheme_view empty = {bad,0u},missing = {NULL,1u},long_text = {bad,17u};
        check_equal(cleartty_font_resolve_grapheme(font,empty,&slot),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_font_resolve_grapheme(font,missing,&slot),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_font_resolve_grapheme(font,long_text,&slot),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_font_resolve_grapheme(NULL,empty,&slot),CLEARTTY_INVALID_ARGUMENT); check_equal(slot,(size_t)99u);
    }
    it("keeps primary precedence and grid while selecting complete CJK and combining clusters") {
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(),sources[0],&options,1.f,&no_axes,0u,&single),CLEARTTY_OK);
        check_false(test_font_has_codepoint(single,0x4e00u)); check_false(test_font_has_codepoint(single,0x301u));
        check_equal(cleartty_font_create_chain(allocation_probe_allocator(&memory),sources,2u,&options,1.f,&no_axes,0u,&font),CLEARTTY_OK);
        check_true(test_font_has_codepoint(font,0x4e00u)); check_true(test_font_has_codepoint(font,0x301u));
        cleartty_font_metrics a = test_font_metrics(single), b = test_font_metrics(font);
        check_equal(&a,&b,sizeof(a)); check_equal(test_font_atlas(font).format,CLEARTTY_ATLAS_R8);
        size_t atlas_count; check_equal(cleartty_font_get_atlas_count(font,&atlas_count),CLEARTTY_OK); check_equal(atlas_count,(size_t)2u);
        cleartty_font_atlas second; check_equal(cleartty_font_get_atlas_at(font,1u,&second),CLEARTTY_OK);
        check_equal(second.format,CLEARTTY_ATLAS_R8); check_true(second.pixels != test_font_atlas(font).pixels);
        cleartty_font_atlas before = second; check_equal(cleartty_font_get_atlas_at(font,2u,&second),CLEARTTY_INVALID_ARGUMENT);
        check_equal(&second,&before,sizeof(second));
        const char *text = "A\xe4\xb8\x80" "A\xcc\x81" "A";
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,strlen(text)),CLEARTTY_OK);
        size_t copied,count,reference_count; cleartty_cell_text cells[16],reference[16];
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_build_row(single,&state,0u,reference,16u,&reference_count),CLEARTTY_OK);
        check_equal(reference_count,(size_t)2u);
        check_equal(cleartty_font_build_row(font,&state,0u,cells,16u,&count),CLEARTTY_OK); check_equal(count,(size_t)5u);
        check_equal(&cells[0],&reference[0],sizeof(cells[0]));
        check_equal(&cells[4],&reference[1],sizeof(cells[4]));
        check_equal(cells[1].grid_x,(uint16_t)1u); check_equal(cells[2].grid_x,(uint16_t)3u);
        check_equal(cells[3].grid_x,(uint16_t)3u); check_equal(cells[4].grid_x,(uint16_t)4u);
        /* The A in A+acute must also come from the secondary face. */
        check_equal(cells[2].atlas,(uint8_t)1u); check_equal(cells[3].atlas,(uint8_t)1u);
        check_equal(terminal.screen.cursor_col,5u);
    }
    it("keeps the complete chain alive after source handles and input bytes are destroyed") {
        stl_allocator allocator = allocation_probe_allocator(&memory);
        check_equal(cleartty_font_create_chain(allocator,sources,2u,&options,1.f,&no_axes,0u,&font),CLEARTTY_OK);
        size_t used = memory.used;
        check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);
        check_equal(memory.used,used); check_equal(clones.live,(size_t)6u);
        const uint8_t *atlas = test_font_atlas(font).pixels;
        cleartty_font_destroy(font); font = NULL; tstr_free(primary_text); primary_text = NULL;
        check_true(test_font_atlas(clone).pixels == atlas); check_true(test_font_has_codepoint(clone,0x4e00u));
        cleartty_screen_put(&terminal.screen,0x4e00u);
        size_t copied,count; cleartty_cell_text cells[16];
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_build_row(clone,&state,0u,cells,16u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u);
    }
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    for (unsigned colored = 0u; colored < 2u; ++colored) {
    it("unwinds every selected constructor allocation failure capacity=%u colored=%u",capacity,colored) {
        if (colored != 0u) {
            color_blob = test_colr_font(TEST_COLR_DYNAMIC_BLEND_FIRST); check_not_null(color_blob);
            sources[1] = (cleartty_font_source){chain_blob(color_blob),0u};
        }
        stl_allocator allocator = allocation_probe_allocator(&memory);
        check_equal(cleartty_font_create_chain(allocator,sources,2u,&options,1.f,&no_axes,0u,&font),CLEARTTY_OK);
        size_t calls = memory.calls; cleartty_font_destroy(font); font = NULL;
        for (size_t i = 1u; i <= calls; ++i) {
            info("Selected allocation %zu/%zu capacity=%u",i,calls,capacity);
            memory = (allocation_probe){.limit=SIZE_MAX,.fail_at=i,
                .failure=capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY};
            check_equal(cleartty_font_create_chain(allocator,sources,2u,&options,1.f,&no_axes,0u,&font),
                capacity != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
            check_null(font); check_equal(memory.used,(size_t)0u);
        }
    }
    }
    it("unwinds every clone handle failure without modifying the original chain capacity=%u",capacity) {
        check_equal(cleartty_font_create_chain(allocation_probe_allocator(&memory),sources,2u,&options,1.f,&no_axes,0u,&font),CLEARTTY_OK);
        size_t retained = memory.used;
        check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);
        size_t points=clones.calls;check_equal(points,(size_t)6u);
        cleartty_font_destroy(clone);clone=NULL;
        for (size_t i = 1u; i <= points; ++i) {
            clones = (allocation_probe){.limit=SIZE_MAX,.fail_at=i,
                .failure=capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY};
            check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),
                capacity != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
            check_null(clone); check_equal(clones.used,(size_t)0u); check_equal(memory.used,retained);
            check_true(test_font_has_codepoint(font,0x4e00u));
        }
    }
    }
    it("admits all eight sources and rejects missing or excessive source counts") {
        check_equal(cleartty_font_create_chain(cleartty_heap_allocator(),sources,CLEARTTY_FONT_CHAIN_MAX,&options,1.f,&no_axes,0u,&font),CLEARTTY_OK);
        check_equal(cleartty_font_clone(cleartty_heap_allocator(),font,&clone),CLEARTTY_OK);
        size_t atlas_count; check_equal(cleartty_font_get_atlas_count(clone,&atlas_count),CLEARTTY_OK); check_equal(atlas_count,(size_t)8u);
        check_equal(cleartty_font_create_chain(cleartty_heap_allocator(),sources,0u,&options,1.f,&no_axes,0u,&clone),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_font_create_chain(cleartty_heap_allocator(),sources,CLEARTTY_FONT_CHAIN_MAX+1u,&options,1.f,&no_axes,0u,&clone),CLEARTTY_INVALID_ARGUMENT);
    }
    it("rejects malformed configured secondary data even when primary covers the current text") {
        sources[1].bytes = vstr_from_cstr("malformed font");
        check_equal(cleartty_font_create_chain(allocation_probe_allocator(&memory),sources,2u,&options,1.f,&no_axes,0u,&font),CLEARTTY_INVALID_DATA);
        check_null(font); check_equal(memory.used,(size_t)0u);
    }
    it("keeps independent atlases and a combined paint tape for a color supplemental face") {
        char *ascii = strstr(primary_text,"ENCODING 65"); check_not_null(ascii); ascii[10] = '6';
        char *default_char = strstr(primary_text,"DEFAULT_CHAR 65"); check_not_null(default_char);
        memcpy(default_char+13u,"77",2u);
        color_blob = test_colr_font(TEST_COLR_DYNAMIC_BLEND_FIRST); check_not_null(color_blob);
        sources[1] = (cleartty_font_source){chain_blob(color_blob),0u};
        check_equal(cleartty_font_create_chain(allocation_probe_allocator(&memory),sources,2u,&options,1.f,&no_axes,0u,&font),CLEARTTY_OK);
        const cleartty_paint_instruction *paints; uint32_t count;
        check_equal(cleartty_font_get_paints(font,&paints,&count),CLEARTTY_OK); check_not_null(paints); check_greater(count,0u);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,drawn; cleartty_cell_text cells[16];
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font,&state,0u,cells,16u,&drawn),CLEARTTY_OK); check_equal(drawn,(size_t)1u);
        check_equal(cells[0].atlas,(uint8_t)1u);
        check_true((cells[0].flags & CLEARTTY_CELL_PAINT_GRAPH) != 0u);
        check_less((uint32_t)cells[0].padding[0]+((uint32_t)cells[0].padding[1]<<8u),count);
    }
}
