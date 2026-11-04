#include "../src/font/legacy_internal.h"
#include "bdf_font_fixture.h"
#include "allocation_fixture.h"
#include <tinytest.h>

static hb_blob_t *bdf_owner_fixture(unsigned kind) {
    return kind==0u?test_bdf_font(TEST_BDF_REGULAR):kind==1u?test_bdf_depth_font(4u,3u,1u,TEST_BDF_DEPTH_GOOD):
        kind==2u?test_bdf_dual_font(2u,3u,8u,TEST_BDF_DUAL_GOOD):test_bdf_decimal_font(4u,5u,2u);
}
static vstr bdf_owner_input(hb_blob_t *blob) {
    unsigned length; const char *data=hb_blob_get_data(blob,&length); return vstr_from_buf(data,length);
}
/* Extend the authored font's thirteen properties without changing its glyphs. */
static tstr bdf_owner_properties(hb_blob_t *blob,unsigned count,bool duplicate) {
    vstr rest=bdf_owner_input(blob); tstr bytes=tstr_new();
    if (bytes==NULL) return NULL;
    while (rest.len!=0u) {
        vstr line=vstr_split_next(&rest,vstr_from_cstr("\n")); tstr next;
        if (vstr_starts_with(line,vstr_from_cstr("STARTPROPERTIES ")))
            next=tstr_append_format(bytes,"STARTPROPERTIES {}\n",count);
        else {
            if (vstr_eq(line,vstr_from_cstr("ENDPROPERTIES"))) {
                for (unsigned i=13u;i<count;++i) {
                    next=duplicate && i+1u==count?tstr_cat(bytes,"FONT_ASCENT 12\n"):
                        tstr_append_format(bytes,"TEST_PROPERTY_{} {}\n",i,i);
                    if (next==NULL) { tstr_free(bytes); return NULL; } bytes=next;
                }
            }
            next=tstr_append_format(bytes,"{}\n",line);
        }
        if (next==NULL) { tstr_free(bytes); return NULL; } bytes=next;
    }
    return bytes;
}

suite("selected BDF backend and property storage") {
    static allocation_probe memory;
    static hb_blob_t *blob;
    static tstr text;
    static gty_font_decoded backend,previous,moved;
    static FT_Library library;
    static FT_Face face;
    before_each() { memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}; }
    after_each() {
        if (face!=NULL) (void)FT_Done_Face(face); face=NULL;
        if (library!=NULL) (void)FT_Done_FreeType(library); library=NULL;
        gty_font_source_close(&backend); gty_font_source_close(&previous); gty_font_source_close(&moved);
        tstr_free(text); text=NULL; hb_blob_destroy(blob); blob=NULL;
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    for (unsigned kind=0u;kind<4u;++kind) {
    it("retains exact normalized bytes through input retirement and FreeType borrowing kind=%u",kind) {
        blob=bdf_owner_fixture(kind); check_not_null(blob);
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(gty_font_prepare_bdf(allocator,bdf_owner_input(blob),&backend),GTY_OK);
        allocator=(stl_allocator){0}; check_null(allocator.allocate);
        hb_blob_destroy(blob); blob=NULL;
        check_equal(memory.used,backend.bytes.len+1u); check_equal(memory.live,(size_t)1u);
        check_true(backend.allocator.context==&memory);
        check_true(backend.allocator.deallocate==allocation_probe_deallocate);
        check_equal(backend.bytes.data[backend.bytes.len],'\0');
        check_true(vstr_contains(backend.bytes,vstr_from_cstr("SWIDTH ")));
        check_false(vstr_contains(backend.bytes,vstr_from_cstr("METRICSSET")));
        check_false(vstr_contains(backend.bytes,vstr_from_cstr("DWIDTH1")));
        moved=backend; backend=(gty_font_decoded){0}; gty_font_source_close(&backend);
        check_equal(FT_Init_FreeType(&library),0);
        check_equal(FT_New_Memory_Face(library,(const FT_Byte *)moved.bytes.data,(FT_Long)moved.bytes.len,0,&face),0);
        check_equal(FT_Set_Pixel_Sizes(face,0u,16u),0);
        FT_UInt glyph=FT_Get_Char_Index(face,65u); check_true(glyph!=0u);
        check_equal(FT_Load_Glyph(face,glyph,FT_LOAD_SBITS_ONLY),0);
        check_true(face->glyph->bitmap.rows!=0u);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("preserves previous owner across every backend and property allocation refusal kind=%u capacity=%u",kind,capacity) {
        blob=bdf_owner_fixture(kind); check_not_null(blob); vstr input=bdf_owner_input(blob);
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(gty_font_prepare_bdf(gty_heap_allocator(),input,&previous),GTY_OK);
        check_equal(gty_font_prepare_bdf(allocator,input,&backend),GTY_OK);
        size_t calls=memory.calls; check_true(calls>2u); gty_font_source_close(&backend);
        for (size_t point=1u;point<=calls;++point) {
            memory=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            gty_font_decoded result=previous;
            check_equal(gty_font_prepare_bdf(allocator,input,&result),capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
            check_true(result.bytes.data==previous.bytes.data); check_equal(result.bytes.len,previous.bytes.len);
            check_true(result.allocator.context==previous.allocator.context);
            check_true(result.allocator.allocate==previous.allocator.allocate);
            check_true(result.allocator.deallocate==previous.allocator.deallocate);
            check_equal(memory.calls,point); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        }
    }
    }
    it("admits exact backend peak and rejects one byte less kind=%u",kind) {
        blob=bdf_owner_fixture(kind); check_not_null(blob); vstr input=bdf_owner_input(blob);
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(gty_font_prepare_bdf(allocator,input,&backend),GTY_OK);
        size_t peak=memory.peak; gty_font_source_close(&backend);
        memory=(allocation_probe){.limit=peak,.failure=STL_OUT_OF_MEMORY};
        check_equal(gty_font_prepare_bdf(allocator,input,&backend),GTY_OK); check_equal(memory.peak,peak);
        gty_font_source_close(&backend);
        memory=(allocation_probe){.limit=peak-1u,.failure=STL_OUT_OF_MEMORY};
        check_equal(gty_font_prepare_bdf(allocator,input,&backend),GTY_CAPACITY_EXCEEDED);
        check_null(backend.bytes.data); check_equal(memory.used,(size_t)0u);
    }
    }
    for (unsigned fault=0u;fault<3u;++fault) {
    it("bounds the complete property set and rejects duplicate keys fault=%u",fault) {
        blob=test_bdf_font(TEST_BDF_REGULAR); check_not_null(blob);
        text=bdf_owner_properties(blob,fault==1u?257u:256u,fault==2u); check_not_null(text);
        check_equal(gty_font_prepare_bdf(allocation_probe_allocator(&memory),tstr_to_v(text),&backend),fault==0u?GTY_OK:GTY_INVALID_DATA);
        if (fault!=0u) { check_null(backend.bytes.data); check_equal(memory.used,(size_t)0u); }
        else {
            check_equal(memory.used,backend.bytes.len+1u); check_equal(memory.live,(size_t)1u);
            check_true(vstr_contains(backend.bytes,vstr_from_cstr("TEST_PROPERTY_255 255\n")));
        }
    }
    }
    for (unsigned missing=0u;missing<3u;++missing) {
    it("requires an explicit complete allocator even for non-BDF input missing=%u",missing) {
        stl_allocator allocator=allocation_probe_allocator(&memory);
        if (missing!=1u) allocator.allocate=NULL;
        if (missing!=2u) allocator.deallocate=NULL;
        gty_font_decoded result={.bytes={(const char *)(uintptr_t)1u,91u}};
        check_equal(gty_font_prepare_bdf(allocator,vstr_from_cstr("opaque font"),&result),GTY_INVALID_ARGUMENT);
        check_true(result.bytes.data==(const char *)(uintptr_t)1u); check_equal(result.bytes.len,(size_t)91u);
        check_equal(memory.calls,(size_t)0u);
    }
    }
    it("rejects missing outputs invalid views and oversized input before allocation") {
        stl_allocator allocator=allocation_probe_allocator(&memory); vstr empty={0},invalid={NULL,1u};
        check_equal(gty_font_prepare_bdf(allocator,empty,NULL),GTY_INVALID_ARGUMENT);
        check_equal(gty_font_prepare_bdf(allocator,invalid,&backend),GTY_INVALID_ARGUMENT);
        vstr oversized=vstr_from_buf("STARTFONT",(size_t)GTY_FONT_SOURCE_BYTES+1u);
        check_equal(gty_font_prepare_bdf(allocator,oversized,&backend),GTY_CAPACITY_EXCEEDED);
        check_equal(memory.calls,(size_t)0u); check_null(backend.bytes.data);
    }
    it("commits empty non-BDF owners without retaining allocator or source bytes") {
        memory.limit=0u; stl_allocator allocator=allocation_probe_allocator(&memory); vstr empty={0};
        check_equal(gty_font_prepare_bdf(allocator,vstr_from_cstr("COMMENT text\nopaque font"),&backend),GTY_OK);
        check_null(backend.bytes.data); check_equal(backend.bytes.len,(size_t)0u); check_null(backend.allocator.allocate);
        check_equal(gty_font_prepare_bdf(allocator,empty,&backend),GTY_OK); check_equal(memory.calls,(size_t)0u);
    }
}
