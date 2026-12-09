#include <cleartty/font.h>
#include <cleartty/font_discovery.h>
#include <cleartty/terminal.h>
#include <tinytest.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_PARAMETER_TAGS_H
#include <file/fs.h>
#include <core/fmt.h>
#include <windows.h>
#include "bitmap_font_fixture.h"
#include "sbix_overlay_fixture.h"
#include "bdf_font_fixture.h"
#include "pcf_font_fixture.h"
#include "winfont_fixture.h"
#include "pe_font_fixture.h"
#include "font_compression_fixture.h"
#include "font_charset_fixture.h"
#include "fnt_charset_fixture.h"
#include "../src/font/legacy_internal.h"

suite("exact OpenType bitmap strikes") {
    static hb_blob_t *blob;
    static cleartty_font *font, *candidate;
    static cleartty_terminal terminal;
    static cleartty_render_state state;
    static FT_Library library;
    static FT_Face face;
    static cleartty_font_asset asset;
    static char path[1024];
    static bool file_created;
    static tstr atlas_copy;
    static tstr transport;
    before_each() {
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 8u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 8u), CLEARTTY_OK);
        check_equal(FT_Init_FreeType(&library), 0);
    }
    after_each() {
        tstr_free(atlas_copy); atlas_copy = NULL;
        tstr_free(transport); transport = NULL;
        cleartty_font_asset_destroy(&asset);
        if (file_created) { check_equal(fs_unlink(path), 0); file_created = false; }
        if (face != NULL) (void)FT_Done_Face(face); face = NULL;
        if (library != NULL) (void)FT_Done_FreeType(library); library = NULL;
        cleartty_font_destroy(candidate); candidate = NULL; cleartty_font_destroy(font); font = NULL;
        if (blob != NULL) hb_blob_destroy(blob); blob = NULL;
        cleartty_render_state_destroy(&state); cleartty_terminal_destroy(&terminal);
    }
    for (unsigned layout = 0; layout < 9u; ++layout) for (unsigned kind = 0; kind < 12u; ++kind) for (unsigned header = 0; header < 3u; ++header) for (unsigned route = 0; route < 3u; ++route) {
    it("constructs exact compressed font sources through direct sized-file and weight-file paths layout=%u kind=%u header=%u route=%u",layout,kind,header,route) {
        blob = kind >= 10u ? test_pe_font(kind == 11u,true,3u,TEST_PE_REGULAR) : kind == 0u ? test_bdf_font(TEST_BDF_REGULAR) : kind == 1u ? test_bdf_depth_font(4u,3u,2u,TEST_BDF_DEPTH_GOOD) : kind == 2u ? test_pcf_font(63u,true,true,TEST_PCF_REGULAR) : kind == 3u ? test_fnt_font(false,TEST_FNT_REGULAR) : kind == 4u ? test_fnt_font(true,TEST_FNT_REGULAR) : kind == 5u ? test_fon_font(true,TEST_FON_REGULAR) : kind == 9u ? test_sbix_overlay_font(TEST_SBIX_OVERLAY) : test_bitmap_font(kind-6u,false,false); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob,&length); transport = test_font_transport(vstr_from_buf(bytes,length),layout,header); check_not_null(transport); unsigned index = kind == 5u || kind >= 10u ? 1u : 0u,weight = index ? 700u : 400u; const cleartty_font_axes axes = {0}; const cleartty_font_options options = {16u,256u,256u,8u,true}; cleartty_font_source source = {vstr_from_buf(bytes,length),index}; check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,weight,&candidate),CLEARTTY_OK);
        if (route) {
            int n = fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/gzip-font-{}-{}.bin",GetCurrentProcessId(),GetTickCount64()); check_true(n > 0 && (size_t)n < sizeof(path)); fs_buf_t file = fs_buf_init(transport,tstr_len(transport)); check_equal(fs_write_file(path,&file),0); file_created = true;
            check_equal(route == 1u ? cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,weight,16u,&asset) : cleartty_font_asset_file(cleartty_heap_allocator(), path,weight,&asset),CLEARTTY_OK); check_equal(asset.face_index,index); check_equal(asset.weight,weight); check_equal(asset.bytes.len,(size_t)length); check_equal(asset.bytes.data,bytes,length); source = (cleartty_font_source){asset.bytes,asset.face_index};
        } else source.bytes = tstr_to_v(transport);
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,weight,&font),CLEARTTY_OK); hb_blob_destroy(blob); blob = NULL; tstr_free(transport); transport = NULL; cleartty_font_asset_destroy(&asset);
        cleartty_font_metrics actual,expected; check_equal(cleartty_font_get_metrics(font,&actual),CLEARTTY_OK); check_equal(cleartty_font_get_metrics(candidate,&expected),CLEARTTY_OK); check_equal(actual.cell_width,expected.cell_width); check_equal(actual.cell_height,expected.cell_height); check_equal(actual.baseline,expected.baseline);
        for (unsigned stage = 0; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0x40c08080) : UINT32_C(0xffa040ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x0060ffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK); size_t copied,a_count,b_count; cleartty_cell_text a[8],b[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,a,8u,&a_count),CLEARTTY_OK); check_equal(cleartty_font_build_row(candidate,&state,0u,b,8u,&b_count),CLEARTTY_OK); check_equal(a_count,b_count); check_greater(a_count,(size_t)0u);
            for (size_t i = 0; i < a_count; ++i) { check_equal(a[i].glyph_x,b[i].glyph_x); check_equal(a[i].glyph_y,b[i].glyph_y); check_equal(a[i].glyph_w,b[i].glyph_w); check_equal(a[i].glyph_h,b[i].glyph_h); check_equal(a[i].bearing_x,b[i].bearing_x); check_equal(a[i].bearing_y,b[i].bearing_y); check_equal(a[i].grid_x,b[i].grid_x); check_equal(a[i].flags,b[i].flags); check_equal(a[i].color,b[i].color,sizeof(a[i].color)); }
            cleartty_font_atlas first,second; check_equal(cleartty_font_get_atlas(font,&first),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(candidate,&second),CLEARTTY_OK); check_equal(first.format,second.format); check_equal(first.length,second.length); check_equal(first.pixels,second.pixels,first.length);
        }
    }
    }
    for (unsigned layout = 0; layout < 9u; ++layout) for (unsigned kind = 0; kind < 4u; ++kind) {
    it("still rejects malformed raw fonts after a valid compressed envelope without publishing a font kind=%u layout=%u",kind,layout) {
        blob = kind == 0u ? test_bdf_font(TEST_BDF_MISSING_ROW) : kind == 1u ? test_pcf_font(0u,false,false,TEST_PCF_UNENCODED_CORRUPT) : kind == 2u ? test_fnt_font(true,TEST_FNT_BAD_FACE_NUL) : test_fon_font(false,TEST_FON_UNSELECTED_CORRUPT); check_not_null(blob); unsigned length; const char *bytes = hb_blob_get_data(blob,&length); transport = test_font_transport(vstr_from_buf(bytes,length),layout,1u); check_not_null(transport); const cleartty_font_options options = {16u,256u,256u,8u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), tstr_to_v(transport),&options,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned layout = 0; layout < 9u; ++layout) for (unsigned route = 0; route < 3u; ++route) for (unsigned fault = 0; fault < 3u; ++fault) {
    it("propagates transport corruption before construction or native file selection layout=%u route=%u fault=%u",layout,route,fault) {
        blob = test_bdf_font(TEST_BDF_REGULAR); check_not_null(blob); unsigned length; const char *bytes = hb_blob_get_data(blob,&length); transport = test_font_transport(vstr_from_buf(bytes,length),layout,0u); check_not_null(transport);
        if (!fault) { if (layout < 3u) transport[tstr_len(transport)-8u] ^= 1; else if (layout < 6u) ((unsigned char *)transport)[tstr_len(transport)-1u] ^= 128u; else { ((unsigned char *)transport)[3] = 255u; transport[4] |= 1; } }
        else if (fault == 1u) { if (layout < 3u) transport[2] = 0; else if (layout < 6u) transport[3] = '0'; else transport[2] |= 32; }
        else { tstr nested = test_font_transport(tstr_to_v(transport),layout,1u); check_not_null(nested); tstr_free(transport); transport = nested; }
        if (!route) { const cleartty_font_options options = {16u,256u,256u,8u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), tstr_to_v(transport),&options,&font),CLEARTTY_INVALID_DATA); check_null(font); }
        else { int n = fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/bad-gzip-font-{}-{}.bin",GetCurrentProcessId(),GetTickCount64()); check_true(n > 0 && (size_t)n < sizeof(path)); fs_buf_t file = fs_buf_init(transport,tstr_len(transport)); check_equal(fs_write_file(path,&file),0); file_created = true; check_equal(route == 1u ? cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,400u,16u,&asset) : cleartty_font_asset_file(cleartty_heap_allocator(), path,400u,&asset),CLEARTTY_INVALID_DATA); check_null(asset.bytes.data); check_equal(asset.face_index,0u); check_equal(asset.weight,0u); }
    }
    }
    for (unsigned layout = 0; layout < 9u; ++layout) for (unsigned fault = 0; fault < 4u; ++fault) {
    it("preserves exact index weight size and axis failures through compression without a construction retry layout=%u fault=%u",layout,fault) {
        blob = test_fon_font(true,TEST_FON_SAME_WEIGHT_SIZES); check_not_null(blob); unsigned length; const char *bytes = hb_blob_get_data(blob,&length); transport = test_font_transport(vstr_from_buf(bytes,length),layout,0u); check_not_null(transport); cleartty_font_source source = {tstr_to_v(transport),fault == 0u ? 2u : 0u}; cleartty_font_options options = {fault == 1u ? 20u : 16u,256u,256u,8u,true}; cleartty_font_axes axes = {0}; if (fault == 3u) { axes.count = 1u; axes.values[0].tag = HB_TAG('w','g','h','t'); axes.values[0].value = 400.f; } check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,fault == 2u ? 700u : 400u,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned pe64 = 0; pe64 < 2u; ++pe64) for (unsigned version = 0; version < 2u; ++version) for (unsigned layout = 0; layout < 8u; ++layout) for (unsigned kind = TEST_PE_REGULAR; kind <= TEST_PE_SHARED; ++kind) for (unsigned index = 0; index < (kind >= TEST_PE_MULTILINGUAL ? 4u : 2u); ++index) {
    it("preserves PE resource leaf indices language views source lifetime and raw FNT pixels pe64=%u version=%u layout=%u kind=%u index=%u",pe64,version,layout,kind,index) {
        blob = test_pe_font(pe64 != 0u,version != 0u,layout,kind); check_not_null(blob); unsigned length; const char *bytes = hb_blob_get_data(blob,&length);
        fnt_container directory; check_equal(font_collect_winfont(cleartty_heap_allocator(),vstr_from_buf(bytes,length),&directory),CLEARTTY_OK); check_equal(directory.count,kind >= TEST_PE_MULTILINGUAL ? 4u : 2u);
        unsigned langs = kind >= TEST_PE_MULTILINGUAL ? 2u : 1u; check_equal(directory.fonts[index].ordinal,(uint16_t)(index/langs+1u)); check_equal(directory.fonts[index].language,(uint16_t)(index%langs ? 0x804u : 0x409u));
        const uint8_t *raw = (const uint8_t *)directory.fonts[index].bytes.data; unsigned weight = (unsigned)raw[83]|((unsigned)raw[84]<<8u),pixels = (unsigned)raw[88]|((unsigned)raw[89]<<8u);
        const cleartty_font_options options = {pixels,256u,256u,8u,true}; const cleartty_font_axes axes = {0}; cleartty_font_source source = {directory.fonts[index].bytes,0u};
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,weight,&candidate),CLEARTTY_OK); source = (cleartty_font_source){vstr_from_buf(bytes,length),index}; check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,weight,&font),CLEARTTY_OK);
        hb_blob_destroy(blob); blob = NULL; cleartty_font_metrics actual,expected; check_equal(cleartty_font_get_metrics(font,&actual),CLEARTTY_OK); check_equal(cleartty_font_get_metrics(candidate,&expected),CLEARTTY_OK); check_equal(actual.cell_width,expected.cell_width); check_equal(actual.cell_height,expected.cell_height); check_equal(actual.baseline,expected.baseline);
        for (unsigned stage = 0; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0x8040c080) : UINT32_C(0xffff00ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,0x20acu),CLEARTTY_OK);
            size_t copied,a_count,b_count; cleartty_cell_text a[8],b[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,a,8u,&a_count),CLEARTTY_OK); check_equal(cleartty_font_build_row(candidate,&state,0u,b,8u,&b_count),CLEARTTY_OK); check_equal(a_count,b_count);
            for (size_t i = 0; i < a_count; ++i) { check_equal(a[i].glyph_w,b[i].glyph_w); check_equal(a[i].glyph_h,b[i].glyph_h); check_equal(a[i].bearing_x,b[i].bearing_x); check_equal(a[i].bearing_y,b[i].bearing_y); check_equal(a[i].flags,b[i].flags); check_equal(a[i].color,b[i].color,sizeof(a[i].color)); }
            cleartty_font_atlas one,two; check_equal(cleartty_font_get_atlas(font,&one),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(candidate,&two),CLEARTTY_OK); check_equal(one.length,two.length); check_equal(one.pixels,two.pixels,one.length);
        }
    }
    }
    for (unsigned pe64 = 0; pe64 < 2u; ++pe64) for (unsigned fault = 0; fault < 50u; ++fault) {
    it("rejects malformed selected and unselected PE resources before publication pe64=%u fault=%u",pe64,fault) {
        blob = test_pe_font(pe64 != 0u,true,3u,TEST_PE_MULTILINGUAL); check_not_null(blob); unsigned length; const char *bytes = hb_blob_get_data(blob,&length); transport = tstr_new_len(bytes,length); check_not_null(transport); uint8_t *p = (uint8_t *)transport,*opt = p+0x98u,*tree = p+0x480u,*section = opt+(pe64 ? 240u : 224u); unsigned data = pe64 ? 112u : 96u;
        uint8_t *dir = p+0x1000u+(test_winfont_read32(tree+0x128u)-0x4000u),*unselected = p+0x1000u+(test_winfont_read32(tree+0x168u)-0x4000u);
        switch (fault) {
        case 0: test_winfont_u16(opt,0x10cu); break;
        case 1: p[0x82u] = 1u; break;
        case 2: test_winfont_u32(p+60u,UINT32_MAX); break;
        case 3: test_winfont_u16(p+0x86u,0u); break;
        case 4: test_winfont_u16(p+0x86u,97u); break;
        case 5: test_winfont_u16(p+0x94u,data); break;
        case 6: test_winfont_u32(opt+data-4u,2u); break;
        case 7: test_winfont_u32(opt+data-4u,UINT32_MAX); break;
        case 8: test_winfont_u32(opt+data+16u,0x2400u); break;
        case 9: test_winfont_u32(opt+data+20u,UINT32_MAX); break;
        case 10: test_winfont_u32(opt+60u,length+1u); break;
        case 11: test_winfont_u32(section+20u,UINT32_MAX); break;
        case 12: test_winfont_u32(section+60u,0x400u); break;
        case 13: test_winfont_u32(section+52u,0x2000u); break;
        case 14: test_winfont_u32(section+8u,UINT32_MAX); break;
        case 15: test_winfont_u32(tree,1u); break;
        case 16: test_winfont_u16(tree+12u,4u); break;
        case 17: test_winfont_u16(tree+14u,16u); break;
        case 18: test_winfont_u32(tree+20u,0x28u); break;
        case 19: test_winfont_u32(tree+32u,7u); break;
        case 20: test_winfont_u32(tree+0xacu,0xb8u); break;
        case 21: test_winfont_u32(tree+0xccu,UINT32_C(0x80000138)); break;
        case 22: test_winfont_u32(tree+20u,UINT32_C(0x80000000)); break;
        case 23: test_winfont_u16(tree+0x182u,0xdc00u); break;
        case 24: test_winfont_u16(tree+0x180u,1025u); break;
        case 25: test_winfont_u32(tree+16u,UINT32_MAX); break;
        case 26: test_winfont_u32(tree+20u,UINT32_C(0x80000029)); break;
        case 27: test_winfont_u16(tree+0x70u+14u,0u); break;
        case 28: test_winfont_u32(tree+0x88u,0x409u); break;
        case 29: test_winfont_u32(tree+0xa8u,0u); break;
        case 30: test_winfont_u32(tree+0xa8u,UINT32_C(0x800001a0)); break;
        case 31: test_winfont_u32(tree+0x168u,UINT32_MAX); break;
        case 32: test_winfont_u32(tree+0x16cu,UINT32_MAX); break;
        case 33: test_winfont_u32(tree+0x16cu,test_winfont_read32(tree+0x16cu)-1u); break;
        case 34: test_winfont_u32(tree+0x174u,1u); break;
        case 35: test_winfont_u32(tree+0xccu,0x139u); break;
        case 36: test_winfont_u32(tree+0xd4u,0x140u); break;
        case 37: test_winfont_u32(tree+0x138u,0x2080u); test_winfont_u32(tree+0x13cu,32u); break;
        case 38: test_winfont_u32(tree+0x148u,test_winfont_read32(tree+0x138u)+4u); break;
        case 39: test_winfont_u16(dir,1u); break;
        case 40: test_winfont_u16(dir+2u,3u); break;
        case 41: dir[118u] = 'X'; break;
        case 42: unselected[85u] = 1u; break;
        case 43: unselected[test_winfont_read32(unselected+2u)-1u] = 'X'; break;
        case 44: test_winfont_u32(tree+0x88u,0x999u); break;
        case 45: test_winfont_u32(tree+0x50u,1u); break;
        case 46: test_winfont_u16(unselected+83u,800u); break;
        case 47: check_true(tstr_set_len_checked(transport,(size_t)(unselected-p)+test_winfont_read32(unselected+2u)-1u)); break;
        case 48: test_winfont_u16(tree+0x190u,0xd800u); break;
        case 49: test_winfont_u32(tree+0x168u,0x2200u); test_winfont_u32(tree+0x16cu,16u); break;
        }
        cleartty_status expected = fault == 4u || fault == 17u || fault == 24u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA; fnt_container directory = {.count = 91u}; check_equal(font_collect_winfont(cleartty_heap_allocator(),tstr_to_v(transport),&directory),expected); check_equal(directory.count,91u);
        const cleartty_font_options options = {16u,256u,256u,8u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), tstr_to_v(transport),&options,&font),expected); check_null(font);
        int n = fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/bad-pe-font-{}-{}.bin",GetCurrentProcessId(),GetTickCount64()); check_true(n > 0 && (size_t)n < sizeof(path)); fs_buf_t file = fs_buf_init(transport,tstr_len(transport)); check_equal(fs_write_file(path,&file),0); file_created = true;
        check_equal(cleartty_font_asset_file(cleartty_heap_allocator(), path,400u,&asset),expected); check_null(asset.bytes.data); check_equal(asset.face_index,0u); check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,400u,16u,&asset),expected); check_null(asset.bytes.data); check_equal(asset.face_index,0u);
    }
    }
    for (unsigned pe64 = 0; pe64 < 2u; ++pe64) for (unsigned profile = TEST_PE_SIZES; profile <= TEST_PE_SHARED; ++profile) for (unsigned request = 0; request < 3u; ++request) {
    it("selects exact PE weight size and language leaf or reports ambiguity pe64=%u profile=%u request=%u",pe64,profile,request) {
        blob = test_pe_font(pe64 != 0u,true,7u,profile); check_not_null(blob); unsigned length; const char *bytes = hb_blob_get_data(blob,&length); int n = fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/sized-pe-{}-{}.bin",GetCurrentProcessId(),GetTickCount64()); check_true(n > 0 && (size_t)n < sizeof(path)); fs_buf_t file = fs_buf_init((char *)bytes,length); check_equal(fs_write_file(path,&file),0); file_created = true;
        unsigned weight = request == 2u ? 700u : 400u,pixels = request == 1u ? 20u : 16u;
        bool valid = profile == TEST_PE_SIZES ? request != 2u : profile == TEST_PE_MULTILINGUAL ? request != 0u : false;
        check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,weight,pixels,&asset),valid ? CLEARTTY_OK : CLEARTTY_INVALID_DATA);
        if (valid) { unsigned index = profile == TEST_PE_SIZES ? (request == 1u ? 1u : 0u) : request == 1u ? 3u : 2u; check_equal(asset.face_index,index); check_equal(asset.weight,weight); check_equal(asset.bytes.data,bytes,length); const cleartty_font_options options = {pixels,256u,256u,8u,true}; const cleartty_font_axes axes = {0}; cleartty_font_source source = {asset.bytes,index}; check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,weight,&font),CLEARTTY_OK); }
        else check_null(asset.bytes.data);
        cleartty_font_asset_destroy(&asset); check_equal(cleartty_font_asset_file(cleartty_heap_allocator(), path,400u,&asset),CLEARTTY_OK); check_equal(asset.face_index,0u);
    }
    }
    for (unsigned pe64 = 0; pe64 < 2u; ++pe64) for (unsigned fault = 0; fault < 4u; ++fault) {
    it("keeps explicit PE index strike weight and axes exact through raw FNT extraction pe64=%u fault=%u",pe64,fault) {
        blob = test_pe_font(pe64 != 0u,true,3u,TEST_PE_MULTILINGUAL); check_not_null(blob); unsigned length; const char *bytes = hb_blob_get_data(blob,&length);
        cleartty_font_source source = {vstr_from_buf(bytes,length),fault == 0u ? 4u : 0u}; const cleartty_font_options options = {fault == 1u ? 18u : 16u,256u,256u,8u,true}; cleartty_font_axes axes = {0}; if (fault == 3u) { axes.count = 1u; axes.values[0].tag = HB_TAG('w','g','h','t'); axes.values[0].value = 400.f; }
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,fault == 2u ? 700u : 400u,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned excess = 0; excess < 3u; ++excess) {
    it("bounds exact PE font and resource leaf counts including shared storage excess=%u",excess) {
        blob = test_pe_capacity(excess); check_not_null(blob); unsigned length; const char *bytes = hb_blob_get_data(blob,&length); fnt_container directory = {.count = 91u}; check_equal(font_collect_winfont(cleartty_heap_allocator(),vstr_from_buf(bytes,length),&directory),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); check_equal(directory.count,excess ? 91u : 256u);
        const cleartty_font_options options = {16u,256u,256u,8u,true}; const cleartty_font_axes axes = {0}; cleartty_font_source source = {vstr_from_buf(bytes,length),255u}; check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
        else { bool present; check_equal(cleartty_font_has_codepoint(font,0x20acu,&present),CLEARTTY_OK); check_true(present); }
    }
    }
    for (unsigned sample = 1u; sample < TEST_CHARSET_COUNT; ++sample) {
        if (!test_charsets[sample].ascii) continue;
    for (unsigned layout = 0; layout < 4u; ++layout) for (unsigned route = 0; route < 3u; ++route) {
    it("maps explicit non-Unicode PCF cells to Unicode with owned identical glyph caches sample=%u layout=%u route=%u",sample,layout,route) {
        const test_charset_case *entry = &test_charsets[sample]; unsigned format = layout == 0u ? 0u : layout == 1u ? 12u : layout == 2u ? 25u : 63u;
        blob = test_pcf_font_charset(format,layout%2u != 0u,layout != 0u,TEST_PCF_REGULAR,entry->registry,entry->encoding,entry->raw,0x7eu); check_not_null(blob); unsigned length; const char *bytes = hb_blob_get_data(blob,&length);
        hb_blob_t *reference = test_pcf_font_charset(format,layout%2u != 0u,layout != 0u,TEST_PCF_REGULAR,"ISO10646","1",entry->scalar,strcmp(entry->registry,"JISX0201.1976") == 0 ? 0x203eu : 0x7eu); check_not_null(reference);
        unsigned reference_length; const char *reference_bytes = hb_blob_get_data(reference,&reference_length); const cleartty_font_options options = {16u,256u,256u,8u,true}; cleartty_status made = cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(reference_bytes,reference_length),&options,&candidate); hb_blob_destroy(reference); check_equal(made,CLEARTTY_OK);
        cleartty_font_source source = {vstr_from_buf(bytes,length),0u}; const cleartty_font_axes axes = {0};
        if (route) { int n = fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/charset-pcf-{}-{}.bin",GetCurrentProcessId(),GetTickCount64()); check_true(n > 0 && (size_t)n < sizeof(path)); fs_buf_t file = fs_buf_init((char *)bytes,length); check_equal(fs_write_file(path,&file),0); file_created = true; check_equal(route == 1u ? cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,400u,16u,&asset) : cleartty_font_asset_file(cleartty_heap_allocator(), path,400u,&asset),CLEARTTY_OK); check_equal(asset.face_index,0u); check_equal(asset.bytes.data,bytes,length); source.bytes = asset.bytes; }
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),CLEARTTY_OK); hb_blob_destroy(blob); blob = NULL; cleartty_font_asset_destroy(&asset);
        bool present; check_equal(cleartty_font_has_codepoint(font,entry->scalar,&present),CLEARTTY_OK); check_true(present); if (entry->raw != entry->scalar && entry->raw != 0x7eu) { bool surrogate = entry->raw >= 0xd800u && entry->raw <= 0xdfffu; check_equal(cleartty_font_has_codepoint(font,entry->raw,&present),surrogate ? CLEARTTY_INVALID_ARGUMENT : CLEARTTY_OK); check_equal(present,surrogate); }
        cleartty_font_metrics actual,expected; check_equal(cleartty_font_get_metrics(font,&actual),CLEARTTY_OK); check_equal(cleartty_font_get_metrics(candidate,&expected),CLEARTTY_OK); check_equal(actual.cell_width,expected.cell_width); check_equal(actual.cell_height,expected.cell_height); check_equal(actual.baseline,expected.baseline);
        for (unsigned stage = 0; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0x8040c080) : UINT32_C(0xffff00ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,entry->scalar),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
            size_t copied,a_count,b_count; cleartty_cell_text a[8],b[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,a,8u,&a_count),CLEARTTY_OK); check_equal(cleartty_font_build_row(candidate,&state,0u,b,8u,&b_count),CLEARTTY_OK); check_equal(a_count,b_count);
            for (size_t i = 0; i < a_count; ++i) { check_equal(a[i].glyph_x,b[i].glyph_x); check_equal(a[i].glyph_y,b[i].glyph_y); check_equal(a[i].glyph_w,b[i].glyph_w); check_equal(a[i].glyph_h,b[i].glyph_h); check_equal(a[i].bearing_x,b[i].bearing_x); check_equal(a[i].bearing_y,b[i].bearing_y); check_equal(a[i].flags,b[i].flags); check_equal(a[i].color,b[i].color,sizeof(a[i].color)); }
            cleartty_font_atlas one,two; check_equal(cleartty_font_get_atlas(font,&one),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(candidate,&two),CLEARTTY_OK); check_equal(one.length,two.length); check_equal(one.pixels,two.pixels,one.length);
        }
    }
    }
    }
    for (unsigned sample = 0; sample < 6u; ++sample) for (unsigned layout = 0; layout < 9u; ++layout) for (unsigned flavor = 0; flavor < 3u; ++flavor) for (unsigned route = 0; route < 3u; ++route) {
    it("keeps compressed legacy PCF charset mapping exact through direct and file paths sample=%u layout=%u flavor=%u route=%u",sample,layout,flavor,route) {
        static const unsigned choices[] = {3u,6u,15u,17u,32u,44u}; const test_charset_case *entry = &test_charsets[choices[sample]]; blob = test_pcf_font_charset(63u,true,true,TEST_PCF_REGULAR,entry->registry,entry->encoding,entry->raw,0x7eu); check_not_null(blob); unsigned length; const char *bytes = hb_blob_get_data(blob,&length);
        transport = test_font_transport(vstr_from_buf(bytes,length),layout,flavor); check_not_null(transport); cleartty_font_source source = {tstr_to_v(transport),0u}; const cleartty_font_options options = {16u,256u,256u,8u,true}; const cleartty_font_axes axes = {0};
        if (route) { int n = fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/compressed-charset-{}-{}.bin",GetCurrentProcessId(),GetTickCount64()); check_true(n > 0 && (size_t)n < sizeof(path)); fs_buf_t file = fs_buf_init(transport,tstr_len(transport)); check_equal(fs_write_file(path,&file),0); file_created = true; check_equal(route == 1u ? cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,400u,16u,&asset) : cleartty_font_asset_file(cleartty_heap_allocator(), path,400u,&asset),CLEARTTY_OK); check_equal(asset.bytes.data,bytes,length); source.bytes = asset.bytes; }
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),CLEARTTY_OK); tstr_free(transport); transport = NULL; cleartty_font_asset_destroy(&asset); hb_blob_destroy(blob); blob = NULL; bool present; check_equal(cleartty_font_has_codepoint(font,entry->scalar,&present),CLEARTTY_OK); check_true(present);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,entry->scalar),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_greater(count,(size_t)0u);
    }
    }
    for (unsigned order = 0; order < 2u; ++order) for (unsigned alias = 0; alias < 2u; ++alias) {
    it("admits identical Unicode aliases and rejects conflicting glyph collisions without replacing a map entry order=%u alias=%u",order,alias) {
        blob = test_pcf_font_charset(order ? 63u : 0u,true,true,alias ? TEST_PCF_CHARSET_ALIAS : TEST_PCF_REGULAR,"MICROSOFT","CP950",0xa2a4u,0xf9f9u); check_not_null(blob); unsigned length; const char *bytes = hb_blob_get_data(blob,&length); const cleartty_font_options options = {16u,256u,256u,8u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),alias ? CLEARTTY_OK : CLEARTTY_INVALID_DATA);
        if (alias) { bool present; check_equal(cleartty_font_has_codepoint(font,0x2550u,&present),CLEARTTY_OK); check_true(present); check_equal(cleartty_screen_put(&terminal.screen,0x2550u),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_greater(count,(size_t)0u); } else check_null(font);
    }
    }
    for (unsigned order = 0; order < 2u; ++order) for (unsigned fault = 0; fault < 8u; ++fault) {
    it("rejects assigned invalid PCF units or unsupported charset metadata without character substitution order=%u fault=%u",order,fault) {
        const char *registry = fault == 0u ? "Unknown" : fault == 1u ? "" : fault == 2u ? "ISO8859" : fault == 3u ? "MICROSOFT" : fault == 6u ? "MICROSOFT" : "ISO8859";
        const char *encoding = fault == 2u ? "1//IGNORE" : fault == 3u ? "CP1252" : fault == 4u ? "3" : fault == 6u ? "CP932" : fault == 7u ? "12" : "2";
        uint32_t code = fault == 3u || fault == 6u ? 0x81u : fault == 4u ? 0xa5u : fault == 5u ? 0x100u : 0xa1u;
        blob = test_pcf_font_charset(order ? 63u : 0u,true,true,TEST_PCF_REGULAR,registry,encoding,code,0x7eu); check_not_null(blob); unsigned length; const char *bytes = hb_blob_get_data(blob,&length); const cleartty_font_options options = {16u,256u,256u,8u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_INVALID_DATA); check_null(font);
        int n = fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/bad-charset-{}-{}.bin",GetCurrentProcessId(),GetTickCount64()); check_true(n > 0 && (size_t)n < sizeof(path)); fs_buf_t file = fs_buf_init((char *)bytes,length); check_equal(fs_write_file(path,&file),0); file_created = true;
        bool metadata_bad = fault < 3u || fault == 7u; check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,400u,16u,&asset),metadata_bad ? CLEARTTY_INVALID_DATA : CLEARTTY_OK);
        if (metadata_bad) check_null(asset.bytes.data); else { cleartty_font_source source = {asset.bytes,asset.face_index}; const cleartty_font_axes axes = {0}; check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),CLEARTTY_INVALID_DATA); check_null(font); check_equal(asset.bytes.data,bytes,length); }
    }
    }
    for (unsigned sample = 0; sample < TEST_FNT_CHARSET_COUNT; ++sample) for (unsigned version = 0; version < 2u; ++version) for (unsigned form = 0; form < 4u; ++form) for (unsigned compression = 0; compression < 10u; ++compression) for (unsigned route = 0; route < 3u; ++route) {
    it("owns exact Unicode FNT glyphs across explicit charset container compression and file routes charset=%u version=%u form=%u compression=%u route=%u",sample,version,form,compression,route) {
        const test_fnt_charset_case *entry = &test_fnt_charsets[sample]; blob = !form ? test_fnt_font_charset(version != 0u,TEST_FNT_REGULAR,entry->id,entry->probe) : form == 1u ? test_fon_font_charset(version != 0u,TEST_FON_REGULAR,entry->id,entry->probe) : test_pe_font_charset(form == 3u,version != 0u,7u,TEST_PE_MULTILINGUAL,entry->id,entry->probe); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob,&length); unsigned index = !form ? 0u : form == 1u ? 1u : 2u,weight = form ? 700u : 400u; bool proportional = form ? version == 0u : version != 0u;
        if (compression) { transport = test_font_transport(vstr_from_buf(bytes,length),compression-1u,sample%3u); check_not_null(transport); }
        cleartty_font_source source = {compression ? tstr_to_v(transport) : vstr_from_buf(bytes,length),index};
        if (route) { int n = fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/fnt-charset-{}-{}.bin",GetCurrentProcessId(),GetTickCount64()); check_true(n > 0 && (size_t)n < sizeof(path)); fs_buf_t file = fs_buf_init((char *)source.bytes.data,source.bytes.len); check_equal(fs_write_file(path,&file),0); file_created = true; check_equal(route == 1u ? cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,weight,16u,&asset) : cleartty_font_asset_file(cleartty_heap_allocator(), path,weight,&asset),CLEARTTY_OK); check_equal(asset.face_index,index); check_equal(asset.weight,weight); check_equal(asset.bytes.len,(size_t)length); check_equal(asset.bytes.data,bytes,length); source = (cleartty_font_source){asset.bytes,asset.face_index}; }
        const cleartty_font_options options = {16u,256u,256u,8u,true}; const cleartty_font_axes axes = {0}; check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,weight,&font),CLEARTTY_OK); hb_blob_destroy(blob); blob = NULL; tstr_free(transport); transport = NULL; cleartty_font_asset_destroy(&asset);
        bool present; check_equal(cleartty_font_has_codepoint(font,entry->scalar,&present),CLEARTTY_OK); check_true(present); check_equal(cleartty_font_has_codepoint(font,0x10ffffu,&present),CLEARTTY_OK); check_false(present);
        cleartty_font_metrics metrics; check_equal(cleartty_font_get_metrics(font,&metrics),CLEARTTY_OK); check_equal(metrics.cell_width,8u); check_equal(metrics.cell_height,16u); check_equal(metrics.baseline,12);
        cleartty_font_atlas atlas; check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); atlas_copy = tstr_new_len((const char *)atlas.pixels,atlas.length); check_not_null(atlas_copy);
        for (unsigned stage = 0; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0x8040c080) : UINT32_C(0xffff00ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u;
            /* M+grave has no precomposed Unicode form; A+grave could legally
             * select the font's separate U+00C0 instead of this probe glyph. */
            bool combining = entry->scalar == 0x300u; check_equal(cleartty_screen_put(&terminal.screen,combining ? 'M' : 'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,entry->scalar),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[16]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,16u,&count),CLEARTTY_OK); check_equal(count,(size_t)(combining ? 9u : 8u));
            check_equal(cells[1].glyph_w,proportional ? 9u : 8u); check_equal(cells[1].glyph_h,16u);
            const uint8_t *pixels = atlas.pixels+(size_t)cells[1].glyph_y*atlas.width+cells[1].glyph_x;
            for (unsigned y = 0; y < 5u; ++y) for (unsigned x = 0; x < cells[1].glyph_w; ++x) {
                unsigned bits = y == 0u || y == 4u ? 0x7eu : y == 2u ? 0x7cu : 0x40u; bool ink = x < 8u ? (bits&(0x80u>>x)) != 0u : y == 0u || y == 4u; check_equal(pixels[(size_t)(y+3u)*atlas.width+x],(uint8_t)(ink ? 255u : 0u));
            }
            check_equal(atlas.pixels,(const uint8_t *)atlas_copy,atlas.length);
        }
        cleartty_screen_carriage_return(&terminal.screen); check_equal(cleartty_screen_put(&terminal.screen,0x10ffffu),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK);
    }
    }
    for (unsigned sample = 0; sample < TEST_FNT_CHARSET_COUNT; ++sample) for (unsigned version = 0; version < 2u; ++version) for (unsigned form = 0; form < 4u; ++form) for (unsigned fault = 0; fault < 4u; ++fault) {
        if (fault != 2u && test_fnt_charsets[sample].hole >= 256u) continue;
    it("rejects undefined defaults break declarations unsupported or corrupt unselected FNT resources charset=%u version=%u form=%u fault=%u",sample,version,form,fault) {
        const test_fnt_charset_case *entry = &test_fnt_charsets[sample]; unsigned probe = fault == 2u ? entry->probe : entry->hole;
        unsigned fnt_kind = fault == 0u ? TEST_FNT_HOLE_DEFAULT : fault == 1u ? TEST_FNT_HOLE_BREAK : fault == 2u ? TEST_FNT_UNKNOWN_CHARSET : TEST_FNT_PROBE_CORRUPT;
        unsigned fon_kind = fault == 0u ? TEST_FON_HOLE_DEFAULT : fault == 1u ? TEST_FON_HOLE_BREAK : fault == 2u ? TEST_FON_UNKNOWN_CHARSET : TEST_FON_PROBE_CORRUPT;
        unsigned pe_kind = fault == 0u ? TEST_PE_HOLE_DEFAULT : fault == 1u ? TEST_PE_HOLE_BREAK : fault == 2u ? TEST_PE_UNKNOWN_CHARSET : TEST_PE_PROBE_CORRUPT;
        blob = !form ? test_fnt_font_charset(version != 0u,fnt_kind,entry->id,probe) : form == 1u ? test_fon_font_charset(version != 0u,fon_kind,entry->id,probe) : test_pe_font_charset(form == 3u,version != 0u,3u,pe_kind,entry->id,probe); check_not_null(blob); unsigned length; const char *bytes = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,256u,256u,8u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_INVALID_DATA); check_null(font);
        transport = test_font_transport(vstr_from_buf(bytes,length),fault == 0u ? 0u : fault == 1u ? 3u : fault == 2u ? 6u : 8u,sample%3u); check_not_null(transport); check_equal(cleartty_font_create(cleartty_heap_allocator(), tstr_to_v(transport),&options,&font),CLEARTTY_INVALID_DATA); check_null(font);
        int n = fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/bad-fnt-charset-{}-{}.bin",GetCurrentProcessId(),GetTickCount64()); check_true(n > 0 && (size_t)n < sizeof(path)); fs_buf_t file = fs_buf_init(transport,tstr_len(transport)); check_equal(fs_write_file(path,&file),0); file_created = true;
        check_equal(cleartty_font_asset_file(cleartty_heap_allocator(), path,400u,&asset),CLEARTTY_INVALID_DATA); check_null(asset.bytes.data); check_equal(asset.face_index,0u); check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,400u,16u,&asset),CLEARTTY_INVALID_DATA); check_null(asset.bytes.data); check_equal(asset.face_index,0u);
    }
    }
    for (unsigned kind = TEST_BITMAP_SBIX; kind <= TEST_BITMAP_GRAY8; ++kind) {
    it("preserves authored bitmap pixels at an exact16ppem strike kind=%u", kind) {
        blob = test_bitmap_font(kind, false, false); check_not_null(blob);
        unsigned length; const char *data = hb_blob_get_data(blob, &length);
        check_equal(FT_New_Memory_Face(library, (const FT_Byte *)data, (FT_Long)length, 0, &face), 0);
        check_false(FT_IS_SCALABLE(face)); check_true(FT_IS_SFNT(face)); check_true(FT_HAS_FIXED_SIZES(face));
        check_equal(face->num_fixed_sizes, 1); check_equal(face->available_sizes[0].y_ppem, (FT_Pos)1024);
        const cleartty_font_options options = {16u, 128u, 128u, 8u, true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data, length), &options, &font), CLEARTTY_OK);
        cleartty_font_metrics metrics; check_equal(cleartty_font_get_metrics(font, &metrics), CLEARTTY_OK);
        check_equal(metrics.cell_width, 8u); check_true(metrics.cell_height > 0u);
        check_equal(cleartty_screen_put(&terminal.screen, 'A'), CLEARTTY_OK);
        size_t copied, count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas;
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 8u, &count), CLEARTTY_OK);
        check_true(count > 0u); check_equal(cleartty_font_get_atlas(font, &atlas), CLEARTTY_OK);
        bool colored = kind <= TEST_BITMAP_CBDT;
        check_equal(atlas.format, colored ? CLEARTTY_ATLAS_RGBA8 : CLEARTTY_ATLAS_R8);
        check_equal(cells[0].glyph_w, colored ? 2u : 4u); check_equal(cells[0].glyph_h, 2u);
        if (colored) {
            static const uint8_t expected[] = {255,0,0,255,0,128,0,128,0,0,255,255,0,0,0,0};
            check_true((cells[0].flags & CLEARTTY_CELL_COLOR_GLYPH) != 0u);
            for (unsigned y = 0u; y < 2u; ++y) {
                const uint8_t *actual = atlas.pixels + ((size_t)(cells[0].glyph_y + y) * atlas.width + cells[0].glyph_x) * 4u;
                check_equal(actual, expected + y * 8u, 8u);
            }
        } else {
            static const uint8_t expected[][8] = {{255,0,255,0,0,255,0,255}, {0,85,170,255,255,170,85,0},
                {0,85,170,255,255,170,85,0}, {0,85,170,255,255,170,85,0}};
            check_false((cells[0].flags & CLEARTTY_CELL_COLOR_GLYPH) != 0u);
            for (unsigned y = 0u; y < 2u; ++y) {
                const uint8_t *actual = atlas.pixels + (size_t)(cells[0].glyph_y + y) * atlas.width + cells[0].glyph_x;
                check_equal(actual, expected[kind - TEST_BITMAP_MONO] + y * 4u, 4u);
            }
        }
        bool present;
        check_equal(cleartty_font_has_codepoint(font, 0x1f600u, &present), CLEARTTY_OK); check_true(present);
        check_equal(cleartty_screen_put(&terminal.screen, 'Z'), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 8u, &count), CLEARTTY_OK);
    }
    }
    for (unsigned kind = TEST_SBIX_OVERLAY; kind <= TEST_SBIX_NO_OVERLAY; ++kind) {
    it("packs declared sbix bitmap and foreground outlines in an immutable union kind=%u",kind) {
        blob = test_sbix_overlay_font(kind); check_not_null(blob);
        unsigned length; const char *data = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&font),CLEARTTY_OK);
        cleartty_font_atlas atlas; check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        atlas_copy = tstr_new_len((const char *)atlas.pixels,atlas.length); check_not_null(atlas_copy);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xffff00ff) : UINT32_C(0xff00ff80);
            terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x00ffffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u;
            check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[8];
            check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
            check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)8u);
            bool outline_ink = kind == TEST_SBIX_OVERLAY;
            check_equal(cells[0].bearing_x,(int16_t)1); check_equal(cells[0].bearing_y,(int16_t)0);
            check_equal(cells[0].glyph_w,(uint32_t)(outline_ink ? 5u : 2u)); check_equal(cells[0].glyph_h,(uint32_t)(outline_ink ? 3u : 2u));
            const uint8_t *base = atlas.pixels+((size_t)cells[0].glyph_y*atlas.width+cells[0].glyph_x)*4u;
            const uint8_t red[] = {255,0,0,255},green[] = {0,128,0,128};
            check_equal(base,red,sizeof(red)); check_equal(base+4u,green,sizeof(green));
            if (kind != TEST_SBIX_NO_OVERLAY) {
                check_equal(cells[0].flags & CLEARTTY_CELL_LINEAR_COLOR,CLEARTTY_CELL_LINEAR_COLOR); check_equal(cells[0].padding[0],(uint8_t)2u);
                const uint8_t *mask = base+(size_t)cells[0].glyph_h*atlas.width*4u;
                check_equal(mask[3],(uint8_t)0u);
                if (outline_ink) { check_within((double)mask[7],128.,1.); check_equal(mask[11],(uint8_t)255u); check_within((double)mask[19],128.,1.); }
                else for (unsigned y = 0u; y < 2u; ++y) for (unsigned x = 0u; x < 2u; ++x) check_equal(mask[((size_t)y*atlas.width+x)*4u+3u],(uint8_t)0u);
            } else check_false((cells[0].flags & CLEARTTY_CELL_LAYERED_COLOR) != 0u);
            check_equal(atlas.pixels,(const uint8_t *)atlas_copy,atlas.length);
        }
    }
    }
    for (unsigned kind = TEST_SBIX_MISSING_BITMAP; kind <= TEST_SBIX_UNSUPPORTED_IMAGE; ++kind) {
    it("rejects a failed sbix overlay component or declaration without drawing another representation kind=%u",kind) {
        blob = test_sbix_overlay_font(kind); check_not_null(blob);
        unsigned length; const char *data = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    it("keeps overlay exact-size admission and rejects union atlas exhaustion") {
        blob = test_sbix_overlay_font(TEST_SBIX_OVERLAY); check_not_null(blob);
        unsigned length; const char *data = hb_blob_get_data(blob,&length);
        cleartty_font_options options = {15u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&font),CLEARTTY_INVALID_DATA); check_null(font);
        options.pixel_height = 16u; options.atlas_width = 4u;
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    it("rejects neighboring sizes, missing bitmap entries and duplicate exact strikes") {
        cleartty_font_options options = {15u, 128u, 128u, 8u, true};
        blob = test_bitmap_font(TEST_BITMAP_SBIX, false, false); check_not_null(blob);
        unsigned length; const char *data = hb_blob_get_data(blob, &length);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data, length), &options, &font), CLEARTTY_INVALID_DATA); check_null(font);
        options.pixel_height = 17u;
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data, length), &options, &font), CLEARTTY_INVALID_DATA); check_null(font);
        hb_blob_destroy(blob); blob = test_bitmap_font(TEST_BITMAP_SBIX, true, false); check_not_null(blob);
        data = hb_blob_get_data(blob, &length); options.pixel_height = 16u;
        check_equal(FT_New_Memory_Face(library, (const FT_Byte *)data, (FT_Long)length, 0, &face), 0);
        check_equal(FT_Done_Face(face), 0); face = NULL;
        FT_Parameter parameter = {FT_PARAM_TAG_IGNORE_SBIX, NULL};
        FT_Open_Args args = {0}; args.flags = FT_OPEN_MEMORY | FT_OPEN_PARAMS;
        args.memory_base = (const FT_Byte *)data; args.memory_size = (FT_Long)length;
        args.num_params = 1; args.params = &parameter;
        check_equal(FT_Open_Face(library, &args, 0, &face), 0);
        check_true(FT_IS_SCALABLE(face)); check_equal(FT_Set_Pixel_Sizes(face, 0u, 16u), 0);
        check_equal(FT_Load_Char(face, 'A', FT_LOAD_NO_BITMAP), 0);
        check_equal(face->glyph->format, FT_GLYPH_FORMAT_OUTLINE);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data, length), &options, &font), CLEARTTY_INVALID_DATA); check_null(font);
        hb_blob_destroy(blob); blob = test_bitmap_font(TEST_BITMAP_CBDT, false, true); check_not_null(blob);
        data = hb_blob_get_data(blob, &length);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data, length), &options, &font), CLEARTTY_INVALID_DATA); check_null(font);
    }
    for (unsigned missing_kind = TEST_BITMAP_SBIX; missing_kind <= TEST_BITMAP_GRAY8; ++missing_kind) {
    it("rejects reachable missing bitmap entries kind=%u", missing_kind) {
        blob = test_bitmap_font(missing_kind, true, false); check_not_null(blob);
        unsigned length; const char *data = hb_blob_get_data(blob, &length);
        const cleartty_font_options options = {16u, 128u, 128u, 8u, true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data, length), &options, &font), CLEARTTY_INVALID_DATA);
        check_null(font);
    }
    }
    for (unsigned format = 2u; format <= 5u; ++format) {
    it("validates fixed, short and sparse bitmap indices format=%u", format) {
        blob = test_bitmap_index_font(format, false); check_not_null(blob);
        unsigned length; const char *data = hb_blob_get_data(blob, &length);
        const cleartty_font_options options = {16u, 128u, 128u, 8u, true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data, length), &options, &font), CLEARTTY_OK);
        if (format != 2u) {
            hb_blob_destroy(blob); blob = test_bitmap_index_font(format, true); check_not_null(blob);
            data = hb_blob_get_data(blob, &length);
            check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data, length), &options, &candidate), CLEARTTY_INVALID_DATA);
            check_null(candidate);
        }
    }
    }
    it("rejects an embedded PNG allocation beyond the constructor budget") {
        blob = test_bitmap_font(TEST_BITMAP_HUGE, false, false); check_not_null(blob);
        unsigned length; const char *data = hb_blob_get_data(blob, &length);
        const cleartty_font_options options = {16u, 128u, 128u, 8u, true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data, length), &options, &font), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(font);
    }
    for (unsigned version = 0u; version < 2u; ++version) for (unsigned kind = TEST_FNT_REGULAR; kind <= TEST_FNT_HEIGHT20; ++kind) {
    it("shapes immutable CP1252 FNT pixels with explicit weight and leading version=%u kind=%u",version,kind) {
        blob = test_fnt_font(version != 0u,kind); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length);
        unsigned height = kind == TEST_FNT_LEADING ? 18u : kind == TEST_FNT_HEIGHT20 ? 20u : 16u;
        const cleartty_font_options options = {kind == TEST_FNT_HEIGHT20 ? 20u : 16u,256u,256u,8u,true};
        const cleartty_font_source source = {vstr_from_buf(data,length),0u}; const cleartty_font_axes axes = {0};
        check_equal(font_preflight_winfont(cleartty_heap_allocator(),source.bytes),CLEARTTY_OK);
        check_equal(FT_New_Memory_Face(library,(const FT_Byte *)data,(FT_Long)length,0,&face),0);
        check_equal(face->num_charmaps,1); check_equal(face->charmaps[0]->encoding,FT_ENCODING_NONE);
        check_equal(FT_Set_Charmap(face,face->charmaps[0]),0);
        check_equal(FT_Get_Char_Index(face,'M'),46u);
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,kind == TEST_FNT_BOLD ? 700u : 400u,&font),CLEARTTY_OK);
        cleartty_font_metrics metrics; check_equal(cleartty_font_get_metrics(font,&metrics),CLEARTTY_OK); check_equal(metrics.cell_width,8u);
        check_equal(metrics.cell_height,kind == TEST_FNT_LEADING || kind == TEST_FNT_HEIGHT20 ? 20u : 16u);
        check_equal(metrics.baseline,kind == TEST_FNT_LEADING ? 14 : kind == TEST_FNT_HEIGHT20 ? 15 : 12);
        cleartty_font_atlas atlas; check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(atlas.format,CLEARTTY_ATLAS_R8);
        atlas_copy = tstr_new_len((const char *)atlas.pixels,atlas.length); check_not_null(atlas_copy);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,0x20acu),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen,0x152u),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,0xe9u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            if (stage != 0u) { cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = UINT32_C(0x8040c080);
                terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x00ffffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u;
                check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); }
            size_t copied,count; cleartty_cell_text cells[8];
            check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
            check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)8u);
            check_equal(cells[0].glyph_w,8u); check_equal(cells[0].glyph_h,height); check_equal(cells[0].bearing_x,(int16_t)0); check_equal(cells[0].bearing_y,(int16_t)0);
            const uint8_t rows[] = {0x38,0x44,0x44,0x7c,0x44};
            const uint8_t *a = atlas.pixels+(size_t)cells[0].glyph_y*atlas.width+cells[0].glyph_x;
            for (unsigned y = 0u; y < height; ++y) for (unsigned x = 0u; x < 8u; ++x) {
                unsigned row_bits = y >= 3u && y < 8u ? rows[y-3u] : 0u;
                check_equal(a[(size_t)y*atlas.width+x],(uint8_t)((row_bits&(0x80u>>x)) != 0u ? 255u : 0u));
            }
            check_equal(cells[1].glyph_w,version != 0u ? 9u : 8u);
            const uint8_t *euro = atlas.pixels+(size_t)(cells[1].glyph_y+3u)*atlas.width+cells[1].glyph_x;
            const uint8_t expected[] = {0,255,255,255,255,255,255,0,255};
            check_equal(euro,expected,(size_t)cells[1].glyph_w);
            check_equal(atlas.pixels,(const uint8_t *)atlas_copy,atlas.length);
        }
        bool present; check_equal(cleartty_font_has_codepoint(font,0x20acu,&present),CLEARTTY_OK); check_true(present);
        check_equal(cleartty_font_has_codepoint(font,0x152u,&present),CLEARTTY_OK); check_true(present);
        check_equal(cleartty_font_has_codepoint(font,0x178u,&present),CLEARTTY_OK); check_true(present);
        check_equal(cleartty_font_has_codepoint(font,0x192u,&present),CLEARTTY_OK); check_true(present);
        check_equal(cleartty_font_has_codepoint(font,0x2014u,&present),CLEARTTY_OK); check_true(present);
        for (uint32_t cp = 0x80u; cp <= 0x9fu; ++cp) { check_equal(cleartty_font_has_codepoint(font,cp,&present),CLEARTTY_OK); check_false(present); }
        check_equal(cleartty_font_has_codepoint(font,0x4e00u,&present),CLEARTTY_OK); check_false(present);
        check_equal(cleartty_screen_put(&terminal.screen,0x4e00u),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8];
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK);
    }
    }
    for (unsigned version = 0u; version < 2u; ++version) for (unsigned kind = TEST_FNT_DEFAULT_CHARSET; kind <= TEST_FNT_MISSING_SPACE; ++kind) {
    it("rejects unsupported or repaired FNT bytes version=%u kind=%u",version,kind) {
        blob = test_fnt_font(version != 0u,kind); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,256u,256u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned version = 0u; version < 2u; ++version) for (unsigned kind = TEST_FON_NO_FONTDIR; kind <= TEST_FON_NO_TERMINATOR; ++kind) {
    it("preflights malformed FON resources before Font and native discovery decode version=%u kind=%u",version,kind) {
        blob = test_fon_font(version != 0u,kind); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,256u,256u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&font),CLEARTTY_INVALID_DATA); check_null(font);
        int n = fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/bad-fon-{}-{}.fon",GetCurrentProcessId(),GetTickCount64()); check_true(n > 0 && (size_t)n < sizeof(path));
        fs_buf_t file_bytes = fs_buf_init((char *)data,length);
        check_equal(fs_write_file(path,&file_bytes),0); file_created = true;
        check_equal(cleartty_font_asset_file(cleartty_heap_allocator(), path,400u,&asset),CLEARTTY_INVALID_DATA); check_null(asset.bytes.data);
    }
    }
    for (unsigned reverse = 0u; reverse < 2u; ++reverse) for (unsigned pixels = 16u; pixels <= 20u; pixels += 4u) {
    it("preselects a unique exact FON nominal size before construction reverse=%u pixels=%u",reverse,pixels) {
        blob = test_fon_font(true,reverse != 0u ? TEST_FON_REVERSED_SIZES : TEST_FON_SAME_WEIGHT_SIZES); check_not_null(blob);
        unsigned length; const char *data = hb_blob_get_data(blob,&length);
        int n = fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/sized-fon-{}-{}.fon",GetCurrentProcessId(),GetTickCount64());
        check_true(n > 0 && (size_t)n < sizeof(path)); fs_buf_t file_bytes = fs_buf_init((char *)data,length);
        check_equal(fs_write_file(path,&file_bytes),0); file_created = true;
        check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,400u,pixels,&asset),CLEARTTY_OK);
        check_equal(asset.face_index,reverse != 0u ? (pixels == 20u ? 0u : 1u) : (pixels == 20u ? 1u : 0u));
        check_equal(asset.weight,400u); check_equal(asset.bytes.len,(size_t)length); check_equal(asset.bytes.data,data,length);
        const cleartty_font_axes axes = {0}; const cleartty_font_options options = {pixels,256u,256u,8u,true};
        const cleartty_font_source source = {asset.bytes,asset.face_index};
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),CLEARTTY_OK);
        cleartty_font_metrics metrics; check_equal(cleartty_font_get_metrics(font,&metrics),CLEARTTY_OK); check_equal(metrics.cell_height,pixels);
        const char *identity = asset.bytes.data; uint32_t index = asset.face_index;
        check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,400u,pixels,&asset),CLEARTTY_INVALID_STATE);
        check_true(asset.bytes.data == identity); check_equal(asset.face_index,index);
        cleartty_font_asset_destroy(&asset);
        check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,400u,18u,&asset),CLEARTTY_INVALID_DATA); check_null(asset.bytes.data);
        check_equal(asset.face_index,0u); check_equal(asset.weight,0u);
        check_equal(cleartty_font_asset_file(cleartty_heap_allocator(), path,400u,&asset),CLEARTTY_OK); check_equal(asset.face_index,0u);
    }
    }
    for (unsigned kind = TEST_FON_DUPLICATE_SIZE; kind <= TEST_FON_WEIGHTED_SIZES; ++kind) {
    it("rejects ambiguous FON sizes and family style or weight substitutions kind=%u",kind) {
        blob = test_fon_font(true,kind); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length);
        int n = fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/sized-fon-reject-{}-{}.fon",GetCurrentProcessId(),GetTickCount64());
        check_true(n > 0 && (size_t)n < sizeof(path)); fs_buf_t file_bytes = fs_buf_init((char *)data,length);
        check_equal(fs_write_file(path,&file_bytes),0); file_created = true;
        check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,400u,kind == TEST_FON_DUPLICATE_SIZE ? 16u : 20u,&asset),CLEARTTY_INVALID_DATA);
        check_null(asset.bytes.data); check_equal(asset.face_index,0u); check_equal(asset.weight,0u);
        if (kind == TEST_FON_WEIGHTED_SIZES) {
            check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,700u,16u,&asset),CLEARTTY_INVALID_DATA); check_null(asset.bytes.data);
            check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,700u,20u,&asset),CLEARTTY_OK); check_equal(asset.face_index,1u); check_equal(asset.weight,700u);
        } else if (kind == TEST_FON_DUPLICATE_SIZE) {
            check_equal(cleartty_font_asset_file(cleartty_heap_allocator(), path,400u,&asset),CLEARTTY_OK); check_equal(asset.face_index,0u);
        }
    }
    }
    it("rejects malformed sized-file queries before allocating an asset") {
        check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), NULL,400u,16u,&asset),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), "",400u,16u,&asset),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), "unused.fon",99u,16u,&asset),CLEARTTY_INVALID_ARGUMENT);
        const uint32_t heights[] = {0u,3u,129u,UINT32_MAX};
        for (unsigned i = 0u; i < 4u; ++i) check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), "unused.fon",400u,heights[i],&asset),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), "unused.fon",400u,16u,NULL),CLEARTTY_INVALID_ARGUMENT);
        check_null(asset.bytes.data); check_equal(asset.face_index,0u); check_equal(asset.weight,0u);
    }
    it("rejects duplicate exact strikes within a file face during sized selection") {
        blob = test_bitmap_font(TEST_BITMAP_SBIX,false,true); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length);
        int n = fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/ambiguous-strike-{}-{}.ttf",GetCurrentProcessId(),GetTickCount64());
        check_true(n > 0 && (size_t)n < sizeof(path)); fs_buf_t file_bytes = fs_buf_init((char *)data,length);
        check_equal(fs_write_file(path,&file_bytes),0); file_created = true;
        check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,400u,16u,&asset),CLEARTTY_INVALID_DATA);
        check_null(asset.bytes.data); check_equal(asset.face_index,0u); check_equal(asset.weight,0u);
    }
    it("preserves exact FON face indices instead of searching for another size after failure") {
        blob = test_fon_font(true,TEST_FON_SAME_WEIGHT_SIZES); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length);
        cleartty_font_options options = {20u,256u,256u,8u,true}; cleartty_font_source source = {vstr_from_buf(data,length),0u}; const cleartty_font_axes axes = {0};
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),CLEARTTY_INVALID_DATA); check_null(font);
        source.face_index = 1u; check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),CLEARTTY_OK);
        cleartty_font_metrics metrics; check_equal(cleartty_font_get_metrics(font,&metrics),CLEARTTY_OK); check_equal(metrics.cell_height,20u);
        options.pixel_height = 16u; check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&candidate),CLEARTTY_INVALID_DATA); check_null(candidate);
    }
    it("requires exact FNT axes weight size and atlas capacity") {
        blob = test_fnt_font(true,TEST_FNT_REGULAR); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length);
        cleartty_font_options options = {15u,256u,256u,8u,true}; cleartty_font_axes axes = {0}; const cleartty_font_source source = {vstr_from_buf(data,length),0u};
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),CLEARTTY_INVALID_DATA); check_null(font);
        options.pixel_height = 16u; check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,700u,&font),CLEARTTY_INVALID_DATA); check_null(font);
        check_equal(cleartty_font_axes_parse(vstr_from_cstr("wght:400"),&axes),CLEARTTY_OK);
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),CLEARTTY_INVALID_DATA); check_null(font);
        axes = (cleartty_font_axes){0}; options.atlas_width = options.atlas_height = 4u;
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    for (unsigned format = 0u; format < 64u; ++format) for (unsigned compressed = 0u; compressed < 2u; ++compressed) {
    it("admits exact PCF bits bytes padding scan units and metric encodings format=%u compressed=%u",format,compressed) {
        blob = test_pcf_font(format,compressed != 0u,((format>>1u)^compressed)%2u != 0u,TEST_PCF_REGULAR); check_not_null(blob);
        unsigned length; const char *data = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        unsigned pad = 1u<<(format&3u),unit = 1u<<((format>>4u)&3u); bool mismatched = ((format&4u) != 0u) != ((format&8u) != 0u);
        if (mismatched && (unit == 8u || unit > pad)) {
            check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&font),CLEARTTY_INVALID_DATA); check_null(font);
        } else {
            check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&font),CLEARTTY_OK);
            cleartty_font_metrics metrics; check_equal(cleartty_font_get_metrics(font,&metrics),CLEARTTY_OK);
            check_equal(metrics.cell_width,8u); check_equal(metrics.cell_height,16u); check_equal(metrics.baseline,12);
            cleartty_font_atlas atlas; check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(atlas.format,CLEARTTY_ATLAS_R8);
            atlas_copy = tstr_new_len((const char *)atlas.pixels,atlas.length); check_not_null(atlas_copy);
            check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'B'),CLEARTTY_OK);
            check_equal(cleartty_screen_put(&terminal.screen,0x4e00u),CLEARTTY_OK);
            for (unsigned stage = 0u; stage < 3u; ++stage) {
                if (stage != 0u) { cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = UINT32_C(0x8040c080);
                    terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x00ffffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u;
                    check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); }
                size_t copied,count; cleartty_cell_text cells[8];
                check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
                check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)3u);
                check_equal(cells[0].bearing_x,(int16_t)1); check_equal(cells[0].bearing_y,(int16_t)3);
                check_equal(cells[0].glyph_w,5u); check_equal(cells[0].glyph_h,5u);
                check_equal(cells[1].glyph_x,cells[0].glyph_x); check_equal(cells[1].glyph_y,cells[0].glyph_y);
                const uint8_t rows[] = {0x70,0x88,0x88,0xf8,0x88};
                const uint8_t *a = atlas.pixels+(size_t)cells[0].glyph_y*atlas.width+cells[0].glyph_x;
                for (unsigned y = 0u; y < 5u; ++y) for (unsigned x = 0u; x < 5u; ++x)
                    check_equal(a[(size_t)y*atlas.width+x],(uint8_t)((rows[y]&(0x80u>>x)) != 0u ? 255u : 0u));
                check_equal(cells[2].grid_x,(uint16_t)2u); check_equal(cells[2].glyph_w,9u);
                check_equal(atlas.pixels,(const uint8_t *)atlas_copy,atlas.length);
            }
            bool present; check_equal(cleartty_font_has_codepoint(font,'Z',&present),CLEARTTY_OK); check_false(present);
            check_equal(cleartty_font_has_codepoint(font,0x1f600u,&present),CLEARTTY_OK); check_false(present);
            check_equal(cleartty_screen_put(&terminal.screen,'Z'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8];
            check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
            check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK);
        }
    }
    }
    for (unsigned format = 24u; format <= 40u; format += 16u) {
    it("admits complete PCF scan units crossing byte-padded rows format=%u",format) {
        blob = test_pcf_font(format,false,true,TEST_PCF_CROSS_ROW); check_not_null(blob);
        unsigned length; const char *data = hb_blob_get_data(blob,&length); const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&font),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8];
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u);
        check_equal(cells[0].glyph_h,4u); check_equal(cells[0].glyph_w,5u);
        cleartty_font_atlas atlas; check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t rows[] = {0x70,0x88,0x88,0xf8}; const uint8_t *a = atlas.pixels+(size_t)cells[0].glyph_y*atlas.width+cells[0].glyph_x;
        for (unsigned y = 0u; y < 4u; ++y) for (unsigned x = 0u; x < 5u; ++x)
            check_equal(a[(size_t)y*atlas.width+x],(uint8_t)((rows[y]&(0x80u>>x)) != 0u ? 255u : 0u));
    }
    }
    for (unsigned kind = TEST_PCF_BAD_DIRECTORY; kind <= TEST_PCF_UNENCODED_CORRUPT; ++kind) for (unsigned variant = 0u; variant < 4u; ++variant) {
    it("rejects corrupt PCF tables and decoder repairs including unencoded glyphs kind=%u variant=%u",kind,variant) {
        blob = test_pcf_font((variant&2u) != 0u ? 38u : 8u,(variant&1u) != 0u,true,kind); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    it("keeps PCF exact size weight and atlas admission and positions combining marks") {
        blob = test_pcf_font(8u,false,true,TEST_PCF_REGULAR); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length);
        cleartty_font_options options = {15u,128u,128u,8u,true}; cleartty_font_axes axes = {0};
        const cleartty_font_source source = {vstr_from_buf(data,length),0u};
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),CLEARTTY_INVALID_DATA); check_null(font);
        options.pixel_height = 16u;
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,700u,&font),CLEARTTY_INVALID_DATA); check_null(font);
        check_equal(cleartty_font_axes_parse(vstr_from_cstr("wght:400"),&axes),CLEARTTY_OK);
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),CLEARTTY_INVALID_DATA); check_null(font);
        axes = (cleartty_font_axes){0};
        options.atlas_width = 4u;
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
        options.atlas_width = 128u; check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,0x301u),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8];
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)3u);
        check_equal(cells[0].grid_x,(uint16_t)0u); check_equal(cells[1].grid_x,(uint16_t)0u);
        check_equal(cells[1].glyph_w,2u); check_equal(cells[2].grid_x,(uint16_t)1u); check_equal(cells[2].bearing_x,(int16_t)0);
    }
    for (unsigned kind = 0u; kind < 4u; ++kind) {
    it("clones immutable font construction settings into independent mutable caches after the original owners expire kind=%u",kind) {
        blob = kind == 0u ? test_bdf_decimal_font(4u,5u,2u) : kind == 1u ? test_pcf_font(8u,false,true,TEST_PCF_REGULAR) : kind == 2u ? test_pe_font(true,true,7u,TEST_PE_MULTILINGUAL) : test_bitmap_font(TEST_BITMAP_CBDT,false,false);
        check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length); const cleartty_font_options options = {16u,256u,256u,8u,true}; const cleartty_font_source input = {vstr_from_buf(data,length),kind == 2u ? 2u : 0u}; const cleartty_font_axes axes = {0};
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), input,&options,1.f,&axes,0u,&font),CLEARTTY_OK); check_equal(cleartty_font_clone(cleartty_heap_allocator(), font,&candidate),CLEARTTY_OK); cleartty_font_atlas first_atlas,second_atlas; check_equal(cleartty_font_get_atlas(font,&first_atlas),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(candidate,&second_atlas),CLEARTTY_OK); check_equal((const void *)first_atlas.pixels,(const void *)second_atlas.pixels); check_equal(first_atlas.length,second_atlas.length); check_equal(first_atlas.pixels,second_atlas.pixels,first_atlas.length);
        cleartty_font_destroy(font); font = NULL; hb_blob_destroy(blob); blob = NULL; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(candidate,&state,0u,cells,8u,&count),CLEARTTY_OK); check_greater(count,(size_t)0u);
    }
    }
    for (unsigned profile = 0u; profile < 6u; ++profile) for (unsigned depth = 0u; depth < 4u; ++depth) for (unsigned variant = 0u; variant < 4u; ++variant) {
    it("admits exact decimal scalable BDF source metrics without altering authored device coverage profile=%u depth=%u variant=%u",profile,depth,variant) {
        const cleartty_font_options options = {16u,128u,128u,8u,true}; blob = test_bdf_decimal_base(1u<<depth,profile); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length); check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&candidate),CLEARTTY_OK); hb_blob_destroy(blob);
        blob = test_bdf_decimal_font(1u<<depth,profile,variant); check_not_null(blob); data = hb_blob_get_data(blob,&length); unsigned envelope = (profile+depth+variant)%10u,route = (profile+depth+variant)%3u; transport = envelope ? test_font_transport(vstr_from_buf(data,length),envelope-1u,variant%3u) : tstr_new_len(data,length); check_not_null(transport); cleartty_font_source source = {tstr_to_v(transport),0u}; const cleartty_font_axes axes = {0};
        if (route) { int n = fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/decimal-bdf-{}-{}.bin",GetCurrentProcessId(),GetTickCount64()); check_true(n > 0 && (size_t)n < sizeof(path)); fs_buf_t file = fs_buf_init(transport,tstr_len(transport)); check_equal(fs_write_file(path,&file),0); file_created = true; check_equal(route == 1u ? cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,400u,16u,&asset) : cleartty_font_asset_file(cleartty_heap_allocator(), path,400u,&asset),CLEARTTY_OK); check_equal(asset.bytes.data,data,length); check_equal(asset.bytes.len,(size_t)length); source.bytes = asset.bytes; }
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),CLEARTTY_OK); if (route) check_equal(asset.bytes.data,data,length); else if (!envelope) check_equal(transport,data,length); hb_blob_destroy(blob); blob = NULL; tstr_free(transport); transport = NULL; cleartty_font_asset_destroy(&asset);
        cleartty_font_metrics actual,reference; check_equal(cleartty_font_get_metrics(font,&actual),CLEARTTY_OK); check_equal(cleartty_font_get_metrics(candidate,&reference),CLEARTTY_OK); check_equal(actual.cell_width,8u); check_equal(actual.cell_height,16u); check_equal(actual.cell_width,reference.cell_width); check_equal(actual.baseline,reference.baseline);
        for (unsigned stage = 0u; stage < 3u; ++stage) { cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0x8040c080) : UINT32_C(0xffff00ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,0x301u),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,0x4e00u),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,0x1f600u),CLEARTTY_OK);
            size_t copied,first_count,second_count; cleartty_cell_text first[8],second[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,first,8u,&first_count),CLEARTTY_OK); check_equal(cleartty_font_build_row(candidate,&state,0u,second,8u,&second_count),CLEARTTY_OK); check_equal(first_count,second_count); check_equal(first_count,(size_t)4u);
            for (size_t i = 0u; i < first_count; ++i) { check_equal(first[i].grid_x,second[i].grid_x); check_equal(first[i].bearing_x,second[i].bearing_x); check_equal(first[i].bearing_y,second[i].bearing_y); check_equal(first[i].glyph_w,second[i].glyph_w); check_equal(first[i].glyph_h,second[i].glyph_h); check_equal(first[i].flags,second[i].flags); }
            cleartty_font_atlas first_atlas,second_atlas; check_equal(cleartty_font_get_atlas(font,&first_atlas),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(candidate,&second_atlas),CLEARTTY_OK); check_equal(first_atlas.format,CLEARTTY_ATLAS_R8); check_equal(first_atlas.length,second_atlas.length); check_equal(first_atlas.pixels,second_atlas.pixels,first_atlas.length);
        }
    }
    }
    for (unsigned nonzero = 0u; nonzero < 2u; ++nonzero) {
    it("keeps exact half and forbidden-zero semantics beyond floating-point decimal precision nonzero=%u",nonzero) {
        transport = tstr_dup(nonzero ? "SWIDTH 500 0." : "SWIDTH 500.4"); check_not_null(transport);
        for (unsigned i = 0u; i < 128u; ++i) { check_true(test_bdf_text(&transport,nonzero ? "0000000000000000" : "9999999999999999")); }
        check_true(test_bdf_text(&transport,nonzero ? "1" : " 0")); blob = test_bdf_decimal_fault(transport,false,2u); tstr_free(transport); transport = NULL; check_not_null(blob);
        unsigned length; const char *data = hb_blob_get_data(blob,&length); const cleartty_font_options options = {16u,128u,128u,8u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&font),nonzero ? CLEARTTY_INVALID_DATA : CLEARTTY_OK);
        if (nonzero) check_null(font); else { cleartty_font_metrics metrics; check_equal(cleartty_font_get_metrics(font,&metrics),CLEARTTY_OK); check_equal(metrics.cell_width,8u); check_equal(metrics.cell_height,16u); }
    }
    }
    static const struct { const char *line; bool vertical,grammar; } bad_decimal_bdf[] = {
        {"SWIDTH 500.5 0",false,false},{"SWIDTH 499.4999999999999999999999999 0",false,false},
        {"SWIDTH -.000000000000001 0",false,true},{"SWIDTH 500 .000000000000001",false,true},
        {"SWIDTH 500 ..0",false,true},{"SWIDTH . 0",false,true},{"SWIDTH - 0",false,true},{"SWIDTH + 0",false,true},
        {"SWIDTH 5e2 0",false,true},{"SWIDTH 0x1f4 0",false,true},{"SWIDTH NaN 0",false,true},{"SWIDTH 500 inf",false,true},
        {"SWIDTH 2147483647.00001 0",false,true},{"SWIDTH 2147483648 0",false,true},{"SWIDTH 500 0 0",false,true},{"SWIDTH 500",false,true},
        {"SWIDTH1 0 -1000.5",true,false},{"SWIDTH1 0 -999.49999999999999999999999",true,false},
        {"SWIDTH1 0 -2147483648.00001",true,true},{"SWIDTH1 0 2147483647.00001",true,true},{"SWIDTH1 0 +2147483648",true,true},
        {"SWIDTH1 -. -1000",true,true},{"SWIDTH1 .5 -1000",true,false},{"SWIDTH1 0 -1000e0",true,true},{"SWIDTH1 0 -1000.0 0",true,true},{"SWIDTH1 0 -1000..0",true,true}
    };
    for (unsigned i = 0u; i < sizeof(bad_decimal_bdf)/sizeof(*bad_decimal_bdf); ++i) for (unsigned where = 0u; where < 4u; ++where) {
        if (!where && !bad_decimal_bdf[i].grammar) continue;
    it("rejects malformed exact decimal BDF metrics before font or source asset publication case=%u where=%u",i,where) {
        blob = test_bdf_decimal_fault(bad_decimal_bdf[i].line,bad_decimal_bdf[i].vertical,where); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length); transport = where&1u ? test_font_transport(vstr_from_buf(data,length),3u,0u) : tstr_new_len(data,length); check_not_null(transport); const cleartty_font_options options = {16u,128u,128u,8u,true}; cleartty_font *out = (cleartty_font *)(uintptr_t)0x1234u; check_equal(cleartty_font_create(cleartty_heap_allocator(), tstr_to_v(transport),&options,&out),CLEARTTY_INVALID_DATA); check_null(out);
        int n = fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/bad-decimal-bdf-{}-{}.bin",GetCurrentProcessId(),GetTickCount64()); check_true(n > 0 && (size_t)n < sizeof(path)); fs_buf_t file = fs_buf_init(transport,tstr_len(transport)); check_equal(fs_write_file(path,&file),0); file_created = true; check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,400u,16u,&asset),CLEARTTY_INVALID_DATA); check_null(asset.bytes.data); check_equal(cleartty_font_asset_file(cleartty_heap_allocator(), path,400u,&asset),CLEARTTY_INVALID_DATA); check_null(asset.bytes.data);
    }
    }
    for (unsigned depth = 0; depth < 4u; ++depth) for (unsigned version = 2u; version <= 3u; ++version) for (unsigned layout = 0; layout < 9u; ++layout) for (unsigned envelope = 0; envelope < 10u; ++envelope) for (unsigned route = 0; route < 3u; ++route) {
    it("uses explicit horizontal BDF metrics while validating dual-writing global and local vectors depth=%u version=%u layout=%u envelope=%u route=%u",depth,version,layout,envelope,route) {
        const cleartty_font_options options = {16u,128u,128u,8u,true}; blob = test_bdf_depth_font(1u<<depth,version,layout%4u,TEST_BDF_DEPTH_GOOD); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length); check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&candidate),CLEARTTY_OK); hb_blob_destroy(blob);
        blob = test_bdf_dual_font(1u<<depth,version,layout,TEST_BDF_DUAL_GOOD); check_not_null(blob); data = hb_blob_get_data(blob,&length); transport = envelope ? test_font_transport(vstr_from_buf(data,length),envelope-1u,layout%3u) : tstr_new_len(data,length); check_not_null(transport); cleartty_font_source source = {tstr_to_v(transport),0u}; const cleartty_font_axes axes = {0};
        if (route) { int n = fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/dual-bdf-{}-{}.bin",GetCurrentProcessId(),GetTickCount64()); check_true(n > 0 && (size_t)n < sizeof(path)); fs_buf_t file = fs_buf_init(transport,tstr_len(transport)); check_equal(fs_write_file(path,&file),0); file_created = true; check_equal(route == 1u ? cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,400u,16u,&asset) : cleartty_font_asset_file(cleartty_heap_allocator(), path,400u,&asset),CLEARTTY_OK); check_equal(asset.face_index,0u); check_equal(asset.weight,400u); check_equal(asset.bytes.data,data,length); check_equal(asset.bytes.len,(size_t)length); source.bytes = asset.bytes; }
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),CLEARTTY_OK); hb_blob_destroy(blob); blob = NULL; tstr_free(transport); transport = NULL; cleartty_font_asset_destroy(&asset);
        cleartty_font_metrics a,b; check_equal(cleartty_font_get_metrics(font,&a),CLEARTTY_OK); check_equal(cleartty_font_get_metrics(candidate,&b),CLEARTTY_OK); check_equal(a.cell_width,8u); check_equal(a.cell_height,16u); check_equal(a.baseline,12); check_equal(a.cell_width,b.cell_width); check_equal(a.cell_height,b.cell_height); check_equal(a.baseline,b.baseline);
        for (unsigned stage = 0u; stage < 3u; ++stage) { cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0x8040c080) : UINT32_C(0xffff00ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x00ffffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,0x301u),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,0x4e00u),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,0x1f600u),CLEARTTY_OK);
            size_t copied,ac,bc; cleartty_cell_text first[8],second[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,first,8u,&ac),CLEARTTY_OK); check_equal(cleartty_font_build_row(candidate,&state,0u,second,8u,&bc),CLEARTTY_OK); check_equal(ac,bc); check_equal(ac,(size_t)4u);
            for (size_t i = 0; i < ac; ++i) { check_equal(first[i].grid_x,second[i].grid_x); check_equal(first[i].bearing_x,second[i].bearing_x); check_equal(first[i].bearing_y,second[i].bearing_y); check_equal(first[i].glyph_w,second[i].glyph_w); check_equal(first[i].glyph_h,second[i].glyph_h); check_equal(first[i].color,second[i].color,sizeof(first[i].color)); }
            cleartty_font_atlas at,bt; check_equal(cleartty_font_get_atlas(font,&at),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(candidate,&bt),CLEARTTY_OK); check_equal(at.format,CLEARTTY_ATLAS_R8); check_equal(at.length,bt.length); check_equal(at.pixels,bt.pixels,at.length);
        }
    }
    }
    for (unsigned profile = TEST_BDF_DUAL_ANISOTROPIC; profile <= TEST_BDF_DUAL_ORIGIN_EDGE; ++profile) for (unsigned depth = 0u; depth < 4u; ++depth) for (unsigned version = 2u; version <= 3u; ++version) {
    it("preserves exact device placement for anisotropic resolutions signed metric rounding and origin bounds profile=%u depth=%u version=%u",profile,depth,version) {
        blob = test_bdf_dual_font(1u<<depth,version,8u,profile); check_not_null(blob); unsigned length; const char *bytes = hb_blob_get_data(blob,&length); const cleartty_font_options options = {16u,128u,128u,8u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK); hb_blob_destroy(blob); blob = NULL;
        cleartty_font_metrics metrics; check_equal(cleartty_font_get_metrics(font,&metrics),CLEARTTY_OK); check_equal(metrics.cell_width,8u); check_equal(metrics.cell_height,16u); check_equal(metrics.baseline,12); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(cells[0].glyph_w,5u); check_equal(cells[0].glyph_h,3u); check_equal(cells[0].bearing_x,(int16_t)1); check_equal(cells[0].bearing_y,(int16_t)5);
    }
    }
    for (unsigned version = 2u; version <= 3u; ++version) for (unsigned fault = TEST_BDF_DUAL_MISSING_SCALABLE; fault <= TEST_BDF_DUAL_BAD_VERSION; ++fault) for (unsigned envelope = 0u; envelope < 2u; ++envelope) {
    it("rejects incomplete malformed and undeclared BDF vertical metrics before publishing a font or file asset version=%u fault=%u envelope=%u",version,fault,envelope) {
        unsigned layout = fault == TEST_BDF_DUAL_PARTIAL_OVERRIDE ? 7u : fault == TEST_BDF_DUAL_BAD_GLOBAL ? 8u : 0u; blob = test_bdf_dual_font(4u,version,layout,fault); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length); transport = envelope ? test_font_transport(vstr_from_buf(data,length),3u,0u) : tstr_new_len(data,length); check_not_null(transport); const cleartty_font_options options = {16u,128u,128u,8u,true}; cleartty_font *sentinel = (cleartty_font *)(uintptr_t)0x1234u,*out = sentinel; check_equal(cleartty_font_create(cleartty_heap_allocator(), tstr_to_v(transport),&options,&out),CLEARTTY_INVALID_DATA); check_null(out);
        int n = fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/bad-dual-bdf-{}-{}.bin",GetCurrentProcessId(),GetTickCount64()); check_true(n > 0 && (size_t)n < sizeof(path)); fs_buf_t file = fs_buf_init(transport,tstr_len(transport)); check_equal(fs_write_file(path,&file),0); file_created = true; check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,400u,16u,&asset),CLEARTTY_INVALID_DATA); check_null(asset.bytes.data); check_equal(cleartty_font_asset_file(cleartty_heap_allocator(), path,400u,&asset),CLEARTTY_INVALID_DATA); check_null(asset.bytes.data);
    }
    }
    for (unsigned depth = 0; depth < 4u; ++depth) for (unsigned version = 1; version <= 3u; ++version) for (unsigned layout = 0; layout < (version == 1u ? 1u : 4u); ++layout) {
    it("bakes exact BDF grayscale samples and resolves global/local horizontal metrics depth=%u version=%u layout=%u",depth,version,layout) {
        blob = test_bdf_depth_font(1u<<depth,version,layout,TEST_BDF_DEPTH_GOOD); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,128u,128u,8u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&font),CLEARTTY_OK);
        cleartty_font_metrics metrics; check_equal(cleartty_font_get_metrics(font,&metrics),CLEARTTY_OK); check_equal(metrics.cell_width,8u); check_equal(metrics.cell_height,16u); check_equal(metrics.baseline,12);
        cleartty_font_atlas atlas; check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(atlas.format,CLEARTTY_ATLAS_R8); atlas_copy = tstr_new_len(atlas.pixels,atlas.length); check_not_null(atlas_copy);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,0x301u),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,0x4e00u),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,0x1f600u),CLEARTTY_OK);
        const uint8_t expected[4][15] = {{0,255,0,255,255,255,0,255,0,0,255,255,0,0,255},{0,85,170,255,85,255,170,85,0,170,85,0,255,170,255},{0,17,119,255,238,255,136,51,0,34,17,238,255,153,68},{0,1,127,255,254,255,128,3,0,2,1,254,255,129,4}};
        for (unsigned stage = 0; stage < 3u; ++stage) {
            if (stage) { cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = UINT32_C(0x8040c080); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x00ffffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,0x301u),CLEARTTY_OK); }
            size_t copied,count; cleartty_cell_text cells[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,cells,8,&count),CLEARTTY_OK); check_equal(count,(size_t)4);
            check_equal(cells[0].glyph_w,5u); check_equal(cells[0].glyph_h,3u); check_equal(cells[0].bearing_x,(int16_t)1); check_equal(cells[0].bearing_y,(int16_t)5);
            for (unsigned y = 0; y < 3u; ++y) { const uint8_t *p = atlas.pixels+(size_t)(cells[0].glyph_y+y)*atlas.width+cells[0].glyph_x; check_equal(p,expected[depth]+y*5u,5u); }
            check_equal(cells[1].grid_x,(uint16_t)0); check_equal(cells[1].glyph_w,2u); check_equal(cells[2].grid_x,(uint16_t)1); check_equal(cells[2].glyph_w,9u); check_equal(cells[3].grid_x,(uint16_t)3);
            check_equal(atlas.pixels,(const uint8_t *)atlas_copy,atlas.length);
        }
    }
    }
    for (unsigned depth = 0; depth < 4u; ++depth) for (unsigned fault = TEST_BDF_DEPTH_INVALID; fault <= TEST_BDF_DEPTH_GLOBAL_LARGE; ++fault) {
        if (depth == 3u && fault == TEST_BDF_DEPTH_PADDING) continue;
    it("rejects grayscale depth/rows/metadata/metrics without backend repair depth=%u fault=%u",depth,fault) {
        unsigned layout = fault == TEST_BDF_DEPTH_DUPLICATE_GLOBAL || fault == TEST_BDF_DEPTH_GLOBAL_WIDTH || fault >= TEST_BDF_DEPTH_GLOBAL_VECTOR ? 1u : 0u;
        blob = test_bdf_depth_font(1u<<depth,2u,layout,fault); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,128u,128u,8u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    it("accepts the full signed32-bit CONTENTVERSION metadata range") {
        blob = test_bdf_depth_font(8u,2u,1u,TEST_BDF_DEPTH_CONTENT_MIN); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length); const cleartty_font_options options = {16u,128u,128u,8u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&font),CLEARTTY_OK);
    }
    it("does not admit global metrics under a2.1 version declaration") {
        blob = test_bdf_depth_font(2u,1u,1u,TEST_BDF_DEPTH_GOOD); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length); const cleartty_font_options options = {16u,128u,128u,8u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    for (unsigned kind = TEST_BDF_REGULAR; kind <= TEST_BDF_BOLD; ++kind) {
    it("shapes an immutable Unicode BDF atlas with real narrow wide and supplementary glyphs kind=%u",kind) {
        blob = test_bdf_font(kind); check_not_null(blob);
        unsigned length; const char *data = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,128u,128u,8u,true}; const cleartty_font_axes axes = {0};
        const cleartty_font_source source = {vstr_from_buf(data,length),0u};
        unsigned weight = kind == TEST_BDF_REGULAR ? 400u : 700u;
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,weight,&font),CLEARTTY_OK);
        cleartty_font_metrics metrics; check_equal(cleartty_font_get_metrics(font,&metrics),CLEARTTY_OK);
        check_equal(metrics.cell_width,8u); check_equal(metrics.cell_height,16u); check_equal(metrics.baseline,12);
        cleartty_font_atlas atlas; check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(atlas.format,CLEARTTY_ATLAS_R8);
        atlas_copy = tstr_new_len((const char *)atlas.pixels,atlas.length); check_not_null(atlas_copy);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,0x4e00u),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen,0x1f600u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            if (stage != 0u) { cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = UINT32_C(0x8040c080);
                terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x00ffffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u;
                check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); }
            size_t copied,count; cleartty_cell_text cells[8];
            check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
            check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)3u);
            check_equal(cells[0].glyph_w,5u); check_equal(cells[0].glyph_h,5u);
            check_equal(cells[0].bearing_x,(int16_t)1); check_equal(cells[0].bearing_y,(int16_t)3);
            const uint8_t *a = atlas.pixels+(size_t)cells[0].glyph_y*atlas.width+cells[0].glyph_x;
            const uint8_t expected[] = {0,255,255,255,0,255,0,0,0,255,255,0,0,0,255,255,255,255,255,255,255,0,0,0,255};
            for (unsigned y = 0u; y < 5u; ++y) check_equal(a+(size_t)y*atlas.width,expected+y*5u,5u);
            check_equal(cells[1].grid_x,(uint16_t)1u); check_equal(cells[1].glyph_w,9u); check_equal(cells[2].grid_x,(uint16_t)3u);
            check_equal(atlas.pixels,(const uint8_t *)atlas_copy,atlas.length);
        }
        bool present; check_equal(cleartty_font_has_codepoint(font,'Z',&present),CLEARTTY_OK); check_false(present);
        check_equal(cleartty_screen_put(&terminal.screen,'Z'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8];
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK);
    }
    }
    it("positions BDF combining marks without consuming another terminal cell") {
        blob = test_bdf_font(TEST_BDF_REGULAR); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&font),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,0x301u),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8];
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)3u);
        check_equal(cells[0].grid_x,(uint16_t)0u); check_equal(cells[1].grid_x,(uint16_t)0u);
        check_equal(cells[1].glyph_w,2u); check_equal(cells[1].glyph_h,2u);
        check_equal(cells[2].grid_x,(uint16_t)1u); check_equal(cells[2].bearing_x,(int16_t)0);
    }
    for (unsigned kind = TEST_BDF_UNKNOWN_WEIGHT; kind <= TEST_BDF_EXTRA_ROW; ++kind) {
    it("rejects unsupported or repaired BDF data kind=%u",kind) {
        blob = test_bdf_font(kind); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data,length),&options,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    it("requires an exact BDF strike weight axes and sufficient atlas") {
        blob = test_bdf_font(TEST_BDF_REGULAR); check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length);
        cleartty_font_options options = {15u,128u,128u,8u,true}; const cleartty_font_source source = {vstr_from_buf(data,length),0u};
        cleartty_font_axes axes = {0};
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),CLEARTTY_INVALID_DATA); check_null(font);
        options.pixel_height = 16u;
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,700u,&font),CLEARTTY_INVALID_DATA); check_null(font);
        check_equal(cleartty_font_axes_parse(vstr_from_cstr("wght:400"),&axes),CLEARTTY_OK);
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),CLEARTTY_INVALID_DATA); check_null(font);
        axes = (cleartty_font_axes){0}; options.atlas_width = 4u;
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source,&options,1.f,&axes,400u,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    for (unsigned native_kind = 0u; native_kind < 14u; ++native_kind) {
    it("admits an explicit native bitmap font file and enforces its physical weight and atlas bound kind=%u",native_kind) {
        blob = native_kind >= 10u ? test_bdf_depth_font(1u<<(native_kind-10u),2u,native_kind-10u,TEST_BDF_DEPTH_GOOD) :
            native_kind == 0u ? test_bitmap_font(TEST_BITMAP_CBDT,false,false) : native_kind == 1u ? test_sbix_overlay_font(TEST_SBIX_OVERLAY) :
            native_kind < 4u ? test_bdf_font(native_kind == 2u ? TEST_BDF_REGULAR : TEST_BDF_BOLD) :
            native_kind < 6u ? test_pcf_font(38u,true,true,native_kind == 4u ? TEST_PCF_REGULAR : TEST_PCF_BOLD) :
            native_kind < 8u ? test_fnt_font(native_kind == 7u,native_kind == 7u ? TEST_FNT_BOLD : TEST_FNT_REGULAR) :
            test_fon_font(native_kind == 9u,TEST_FON_REGULAR); check_not_null(blob);
        unsigned length; const char *data = hb_blob_get_data(blob, &length);
        int n = fmt(path, sizeof(path), CLEARTTY_TEST_DUMP_DIR "/bitmap-{}-{}.ttf", GetCurrentProcessId(), GetTickCount64());
        check_true(n > 0 && (size_t)n < sizeof(path));
        fs_buf_t file_bytes = fs_buf_init((char *)data, length);
        check_equal(fs_write_file(path, &file_bytes), 0); file_created = true;
        uint32_t weight = native_kind == 3u || native_kind == 5u || native_kind == 7u || native_kind == 9u ? 700u : 400u,other = weight == 700u ? 400u : 700u;
        if (native_kind < 8u || native_kind >= 10u) { check_equal(cleartty_font_asset_file(cleartty_heap_allocator(), path,other,&asset),CLEARTTY_INVALID_DATA); check_null(asset.bytes.data); }
        check_equal(cleartty_font_asset_file(cleartty_heap_allocator(), path, weight, &asset), CLEARTTY_OK); check_equal(asset.weight, weight);
        check_equal(asset.bytes.len,(size_t)length); check_equal((const char *)asset.bytes.data,data,(size_t)length);
        const cleartty_font_axes axes = {0}; cleartty_font_options options = {16u, 128u, 128u, 8u, true};
        if (native_kind >= 6u) options.atlas_width = options.atlas_height = 256u;
        if (native_kind >= 8u) check_equal(asset.face_index,native_kind == 9u ? 1u : 0u);
        cleartty_font_source source = {asset.bytes, asset.face_index};
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source, &options, 1.f, &axes, weight, &font), CLEARTTY_OK);
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source, &options, 1.f, &axes, other, &candidate), CLEARTTY_INVALID_DATA);
        check_null(candidate); options.atlas_width = options.atlas_height = 4u;
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source, &options, 1.f, &axes, weight, &candidate), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(candidate);
        uint32_t selected_index = asset.face_index; cleartty_font_asset_destroy(&asset);
        check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,weight,15u,&asset),CLEARTTY_INVALID_DATA); check_null(asset.bytes.data);
        check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,weight,16u,&asset),CLEARTTY_OK); check_equal(asset.face_index,selected_index);
        check_equal(asset.weight,weight);
    }
    }
}
