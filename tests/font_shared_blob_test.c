#include "colr_font_fixture.h"
#include "allocation_fixture.h"
#include "ot_cache_font_fixture.h"
#include "glyf_storage_font_fixture.h"
#include "shaping_storage_font_fixture.h"
#include "unicode_font_fixture.h"
#include "set_font_fixture.h"
#include "lookup_owner_font_fixture.h"
#include "plan_storage_font_fixture.h"
#include "script_plan_font_fixture.h"
#include "aat_owner_font_fixture.h"
#include "arabic_owner_font_fixture.h"
#include "kern_owner_font_fixture.h"
#include "cff_dict_owner_font_fixture.h"
#include "cff_blend_owner_font_fixture.h"
#include "cmap_owner_font_fixture.h"
#include "gdef_owner_font_fixture.h"
#include "context_owner_font_fixture.h"
#include <cleartty/font.h>
#include <cleartty/terminal.h>
#include <tinytest.h>
#include <string.h>

/* Authored GPOS SinglePos shifts M (glyph3) by64 design units. At16px/1024upem
 * that is one pixel on top of the authored outline's zero bearing. It is first
 * referenced by shaping after atlas construction, and distinguishes real OT
 * positioning from an ambient fallback shaper that ignores GPOS. */
static hb_blob_t *font_with_lazy_gpos(void) {
    hb_blob_t *base=test_colr_font(TEST_COLR_SOLID),*result=NULL;
    if(base==NULL)return NULL;
    hb_face_t *source=hb_face_create(base,0u),*builder=hb_face_builder_create();
    hb_tag_t tags[64];unsigned count=64u;
    if(hb_face_get_table_tags(source,0u,&count,tags)>64u)goto cleanup;
    for(unsigned i=0u;i<count;++i) {
        hb_blob_t *table=hb_face_reference_table(source,tags[i]);
        bool added=hb_face_builder_add_table(builder,tags[i],table)!=0;hb_blob_destroy(table);
        if(!added)goto cleanup;
    }
    uint8_t gpos[70]={0};test_bitmap_u32(gpos,0x00010000u);
    test_bitmap_u16(gpos+4u,10u);test_bitmap_u16(gpos+6u,30u);test_bitmap_u16(gpos+8u,44u);
    test_bitmap_u16(gpos+10u,1u);test_bitmap_u32(gpos+12u,HB_TAG('D','F','L','T'));test_bitmap_u16(gpos+16u,8u);
    test_bitmap_u16(gpos+18u,4u);test_bitmap_u16(gpos+24u,0xffffu);test_bitmap_u16(gpos+26u,1u);
    test_bitmap_u16(gpos+30u,1u);test_bitmap_u32(gpos+32u,HB_TAG('m','a','r','k'));test_bitmap_u16(gpos+36u,8u);
    test_bitmap_u16(gpos+40u,1u);test_bitmap_u16(gpos+44u,1u);test_bitmap_u16(gpos+46u,4u);
    test_bitmap_u16(gpos+48u,1u);test_bitmap_u16(gpos+52u,1u);test_bitmap_u16(gpos+54u,8u);
    test_bitmap_u16(gpos+56u,1u);test_bitmap_u16(gpos+58u,8u);test_bitmap_u16(gpos+60u,1u);test_bitmap_u16(gpos+62u,64u);
    test_bitmap_u16(gpos+64u,1u);test_bitmap_u16(gpos+66u,1u);test_bitmap_u16(gpos+68u,3u);
    if(!test_bitmap_table(builder,HB_TAG('G','P','O','S'),gpos,sizeof(gpos)))goto cleanup;
    result=hb_face_reference_blob(builder);
    if(hb_blob_get_length(result)==0u){hb_blob_destroy(result);result=NULL;}
cleanup:
    hb_face_destroy(builder);hb_face_destroy(source);hb_blob_destroy(base);return result;
}

suite("selected retained Font blob lifetime and lazy errors") {
    static hb_blob_t *source;
    static cleartty_font *font,*clone;
    static allocation_probe memory,clones;
    static cleartty_terminal terminal;
    static cleartty_render_state state;
    static vstr bytes;
    static const cleartty_font_options options={16u,128u,128u,8u,true};
    before_each() {
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};clones=memory;
        source=font_with_lazy_gpos();check_not_null(source);unsigned length;
        const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(),&terminal,1u,8u),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&state,1u,8u),CLEARTTY_OK);
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)"M",1u),CLEARTTY_OK);size_t copied;
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
    }
    after_each() {
        cleartty_font_destroy(clone);clone=NULL;cleartty_font_destroy(font);font=NULL;
        cleartty_render_state_destroy(&state);cleartty_terminal_destroy(&terminal);hb_blob_destroy(source);source=NULL;
        check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
        check_equal(clones.used,(size_t)0u);check_equal(clones.live,(size_t)0u);
    }
    it("keeps the original blob allocator alive for lazy shaping after source handle and bytes retire") {
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);
        check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);
        hb_blob_destroy(source);source=NULL;cleartty_font_destroy(font);font=NULL;
        size_t calls=memory.calls,clone_calls=clones.calls;cleartty_cell_text cells[32];size_t count;
        check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_greater(count,(size_t)0u);
        check_equal(count,(size_t)1u);check_equal(cells[0].bearing_x,(int16_t)1);
        check_greater(memory.calls,calls);check_equal(clones.calls,clone_calls+2u);
        cleartty_font_destroy(clone);clone=NULL;check_equal(memory.used,(size_t)0u);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates each lazy blob refusal without interpreting it as missing coverage capacity=%u",capacity) {
        const cleartty_font_source sources[]={{bytes,0u},{bytes,0u}};const cleartty_font_axes axes={0};
        check_equal(cleartty_font_create_chain(allocation_probe_allocator(&memory),sources,2u,&options,1.f,&axes,0u,&font),CLEARTTY_OK);
        size_t start=memory.calls;cleartty_cell_text cells[32];size_t count;
        check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),CLEARTTY_OK);
        size_t points=memory.calls-start;check_greater(points,(size_t)0u);
        cleartty_font_destroy(font);font=NULL;
        for(size_t point=1u;point<=points;++point) {
            memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(cleartty_font_create_chain(allocation_probe_allocator(&memory),sources,2u,&options,1.f,&axes,0u,&font),CLEARTTY_OK);
            memory.fail_at=memory.calls+point;cleartty_status failure=capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY;
            memset(cells,0xa5,sizeof(cells));cleartty_cell_text untouched[32];memcpy(untouched,cells,sizeof(cells));count=23u;
            check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),failure);
            check_equal(count,(size_t)0u);check_equal(cells,untouched,sizeof(cells));check_equal(memory.calls,memory.fail_at);
            bool present=false;size_t slot=99u;const uint32_t cp=0x1f600u;
            check_equal(cleartty_font_has_codepoint(font,cp,&present),failure);check_false(present);
            const cleartty_grapheme_view text={&cp,1u};
            check_equal(cleartty_font_resolve_grapheme(font,text,&slot),failure);check_equal(slot,(size_t)99u);
            check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),failure);check_null(clone);
            check_equal(clones.calls,(size_t)0u);check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),failure);
            check_equal(memory.calls,memory.fail_at);
            cleartty_font_destroy(font);font=NULL;check_equal(memory.used,(size_t)0u);
        }
    }
    }
    for(unsigned capacity=0u;capacity<2u;++capacity) {
    it("keeps a shared refusal visible to existing clones after the source handle closes capacity=%u",capacity) {
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);
        check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);
        memory.fail_at=memory.calls+1u;memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        cleartty_status failure=capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY;
        cleartty_cell_text cells[32];size_t count=23u,clone_calls=clones.calls;
        check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),failure);
        cleartty_font_destroy(font);font=NULL;check_greater(memory.used,(size_t)0u);
        bool present=false;check_equal(cleartty_font_has_codepoint(clone,'M',&present),failure);check_false(present);
        check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),failure);check_equal(count,(size_t)0u);
        check_equal(clones.calls,clone_calls);check_equal(memory.calls,memory.fail_at);
        cleartty_font_atlas atlas;check_equal(cleartty_font_get_atlas(clone,&atlas),CLEARTTY_OK);check_greater(atlas.length,(size_t)0u);
        cleartty_font_destroy(clone);clone=NULL;check_equal(memory.used,(size_t)0u);check_equal(clones.used,(size_t)0u);
    }
    }
    for(unsigned short_limit=0u;short_limit<2u;++short_limit) {
    it("admits the actual lazy table peak and rejects one byte less short=%u",short_limit) {
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);
        size_t retained=memory.used;memory.peak=retained;cleartty_cell_text cells[32];size_t count;
        check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),CLEARTTY_OK);size_t peak=memory.peak;
        check_greater(peak,retained);cleartty_font_destroy(font);font=NULL;
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);
        memory.limit=peak-short_limit;
        check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),short_limit!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OK);
    }
    }
    it("retains actual variable metric caches after the original Font and source retire") {
        hb_blob_destroy(source);source=test_ot_cache_font(TEST_OT_STORE_ONE);check_not_null(source);
        unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const cleartty_font_axes axes={.count=1u,.values={{HB_TAG('w','g','h','t'),650.0f}}};
        const cleartty_font_source input={bytes,0u};
        check_equal(cleartty_font_create_configured(allocation_probe_allocator(&memory),input,&options,1.0f,&axes,0u,&font),CLEARTTY_OK);
        cleartty_font_metrics metrics;check_equal(cleartty_font_get_metrics(font,&metrics),CLEARTTY_OK);check_equal(metrics.cell_width,9u);
        check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);
        hb_blob_destroy(source);source=NULL;cleartty_font_destroy(font);font=NULL;
        size_t calls=memory.calls;cleartty_cell_text cells[32];size_t count=0u;
        check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(count,(size_t)1u);check_greater(memory.calls,calls);
        cleartty_font_destroy(clone);clone=NULL;check_equal(memory.used,(size_t)0u);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates every real variable row cache refusal without publishing a row capacity=%u",capacity) {
        hb_blob_destroy(source);source=test_ot_cache_font(TEST_OT_STORE_ONE);check_not_null(source);
        unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const cleartty_font_axes axes={.count=1u,.values={{HB_TAG('w','g','h','t'),650.0f}}};const cleartty_font_source input={bytes,0u};
        check_equal(cleartty_font_create_configured(allocation_probe_allocator(&memory),input,&options,1.0f,&axes,0u,&font),CLEARTTY_OK);
        size_t before=memory.calls;cleartty_cell_text cells[32];size_t count=0u;
        check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),CLEARTTY_OK);size_t requests=memory.calls-before;check_greater(requests,(size_t)0u);
        cleartty_font_destroy(font);font=NULL;
        for(size_t point=1u;point<=requests;++point){memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(cleartty_font_create_configured(allocation_probe_allocator(&memory),input,&options,1.0f,&axes,0u,&font),CLEARTTY_OK);
            memory.fail_at=memory.calls+point;memset(cells,0x4a,sizeof(cells));cleartty_cell_text untouched[32];memcpy(untouched,cells,sizeof(cells));count=99u;
            check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
            check_equal(count,(size_t)0u);check_equal(cells,untouched,sizeof(cells));check_equal(memory.calls,memory.fail_at);
            check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);check_equal(memory.calls,memory.fail_at);
            cleartty_font_destroy(font);font=NULL;check_equal(memory.used,(size_t)0u);
        }
    }
    }
    it("retains real sparse gvar storage and geometry after source and primary Font retirement") {
        hb_blob_destroy(source);source=test_glyf_storage_font(TEST_GLYF_PRIVATE);check_not_null(source);
        unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const cleartty_font_axes axes={.count=1u,.values={{HB_TAG('w','g','h','t'),650.0f}}};const cleartty_font_source input={bytes,0u};
        check_equal(cleartty_font_create_configured(allocation_probe_allocator(&memory),input,&options,1.0f,&axes,0u,&font),CLEARTTY_OK);
        cleartty_font_metrics metrics;check_equal(cleartty_font_get_metrics(font,&metrics),CLEARTTY_OK);check_equal(metrics.cell_width,9u);
        check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);hb_blob_destroy(source);source=NULL;cleartty_font_destroy(font);font=NULL;
        cleartty_cell_text cells[32];size_t count=0u;check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);
        check_equal(count,(size_t)1u);check_equal(cells[0].bearing_x,(int16_t)1);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates each real sparse gvar working-array refusal exactly capacity=%u",capacity) {
        hb_blob_destroy(source);source=test_glyf_storage_font(TEST_GLYF_SHARED);check_not_null(source);
        unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const cleartty_font_axes axes={.count=1u,.values={{HB_TAG('w','g','h','t'),650.0f}}};const cleartty_font_source input={bytes,0u};
        check_equal(cleartty_font_create_configured(allocation_probe_allocator(&memory),input,&options,1.0f,&axes,0u,&font),CLEARTTY_OK);
        size_t before=memory.calls;cleartty_cell_text cells[32];size_t count=0u;
        check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),CLEARTTY_OK);size_t requests=memory.calls-before;check_greater(requests,(size_t)0u);
        cleartty_font_destroy(font);font=NULL;
        for(size_t point=1u;point<=requests;++point){memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(cleartty_font_create_configured(allocation_probe_allocator(&memory),input,&options,1.0f,&axes,0u,&font),CLEARTTY_OK);
            memory.fail_at=memory.calls+point;memset(cells,0x4a,sizeof(cells));cleartty_cell_text untouched[32];memcpy(untouched,cells,sizeof(cells));count=99u;
            check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
            check_equal(count,(size_t)0u);check_equal(cells,untouched,sizeof(cells));check_equal(memory.calls,memory.fail_at);
            bool present=false;check_equal(cleartty_font_has_codepoint(font,'M',&present),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);check_false(present);
            cleartty_font_destroy(font);font=NULL;check_equal(memory.used,(size_t)0u);
        }
    }
    }
    for(unsigned profile=0u;profile<3u;++profile){for(unsigned mapped=0u;mapped<2u;++mapped){
    it("retains actual GDEF positioning and avar2 coordinates after source and primary retirement profile=%u mapped=%u",profile,mapped) {
        const unsigned regions[]={0u,1u,17u};hb_blob_destroy(source);source=test_shaping_storage_font(regions[profile],mapped!=0u);check_not_null(source);
        unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const cleartty_font_axes axes={.count=2u,.values={{HB_TAG('w','g','h','t'),650.f},{HB_TAG('w','d','t','h'),150.f}}};const cleartty_font_source input={bytes,0u};
        cleartty_font_options shaped_options=options;shaped_options.pixel_height=32u;
        check_equal(cleartty_font_create_configured(allocation_probe_allocator(&memory),input,&shaped_options,1.f,&axes,0u,&font),CLEARTTY_OK);
        cleartty_font_metrics metrics;check_equal(cleartty_font_get_metrics(font,&metrics),CLEARTTY_OK);check_equal(metrics.cell_width,16u);
        check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);hb_blob_destroy(source);source=NULL;cleartty_font_destroy(font);font=NULL;
        cleartty_cell_text cells[32];size_t count=0u;check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(count,(size_t)1u);
        /*128*.5*32/1024=2px; avar2 changes scalar to.75 =>3px. */
        check_equal(cells[0].bearing_x,(int16_t)(profile==0u?0:mapped!=0u?3:2));
    }
    }}
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("propagates every real GDEF row refusal after avar2 admission capacity=%u",capacity) {
        hb_blob_destroy(source);source=test_shaping_storage_font(1u,true);check_not_null(source);
        unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const cleartty_font_axes axes={.count=2u,.values={{HB_TAG('w','g','h','t'),650.f},{HB_TAG('w','d','t','h'),150.f}}};const cleartty_font_source input={bytes,0u};
        cleartty_font_options shaped_options=options;shaped_options.pixel_height=32u;
        check_equal(cleartty_font_create_configured(allocation_probe_allocator(&memory),input,&shaped_options,1.f,&axes,0u,&font),CLEARTTY_OK);
        size_t before=memory.calls;cleartty_cell_text cells[32];size_t count=0u;check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),CLEARTTY_OK);
        check_equal(count,(size_t)1u);check_equal(cells[0].bearing_x,(int16_t)3);size_t requests=memory.calls-before;check_greater(requests,(size_t)0u);
        cleartty_font_destroy(font);font=NULL;
        for(size_t point=1u;point<=requests;++point){memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(cleartty_font_create_configured(allocation_probe_allocator(&memory),input,&shaped_options,1.f,&axes,0u,&font),CLEARTTY_OK);
            memory.fail_at=memory.calls+point;memset(cells,0x4a,sizeof(cells));cleartty_cell_text untouched[32];memcpy(untouched,cells,sizeof(cells));count=99u;
            cleartty_status failure=capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY;check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),failure);
            check_equal(count,(size_t)0u);check_equal(cells,untouched,sizeof(cells));check_equal(memory.calls,memory.fail_at);
            check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),failure);check_null(clone);check_equal(clones.calls,(size_t)0u);
            cleartty_font_destroy(font);font=NULL;check_equal(memory.used,(size_t)0u);
        }
    }
    it("rejects every real avar2 admission refusal with the original status capacity=%u",capacity) {
        hb_blob_destroy(source);source=test_shaping_storage_font(1u,true);check_not_null(source);
        unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const cleartty_font_axes axes={.count=2u,.values={{HB_TAG('w','g','h','t'),650.f},{HB_TAG('w','d','t','h'),150.f}}};const cleartty_font_source input={bytes,0u};
        check_equal(cleartty_font_create_configured(allocation_probe_allocator(&memory),input,&options,1.f,&axes,0u,&font),CLEARTTY_OK);
        size_t requests=memory.calls;check_greater(requests,(size_t)0u);cleartty_font_destroy(font);font=NULL;
        for(size_t point=1u;point<=requests;++point){memory=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(cleartty_font_create_configured(allocation_probe_allocator(&memory),input,&options,1.f,&axes,0u,&font),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
            check_null(font);check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
        }
    }
    }
    it("uses clone-owned Unicode normalization after the source handle and primary buffer retire") {
        hb_blob_destroy(source);source=test_unicode_font(true);check_not_null(source);unsigned length=0u;
        const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);
        check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);
        hb_blob_destroy(source);source=NULL;cleartty_font_destroy(font);font=NULL;
        cleartty_cell_text expected[32],cells[32];size_t count=0u;check_equal(cleartty_font_build_row(clone,&state,0u,expected,32u,&count),CLEARTTY_OK);check_equal(count,(size_t)1u);
        const char input[]="\r\x1b[2Ke\xcc\x81";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)input,sizeof(input)-1u),CLEARTTY_OK);size_t copied=0u;
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(count,(size_t)1u);
        check_equal(cells[0].glyph_x,expected[0].glyph_x);check_equal(cells[0].glyph_y,expected[0].glyph_y);
        check_equal(cells[0].glyph_w,expected[0].glyph_w);check_equal(cells[0].glyph_h,expected[0].glyph_h);check_equal(cells[0].grid_x,(uint16_t)0u);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("keeps original rows usable after every independent clone buffer or Unicode refusal capacity=%u",capacity) {
        hb_blob_destroy(source);source=test_unicode_font(true);check_not_null(source);unsigned length=0u;
        const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);
        check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);size_t requests=clones.calls;check_greater(requests,(size_t)1u);
        cleartty_font_destroy(clone);clone=NULL;check_equal(clones.used,(size_t)0u);
        for(size_t point=1u;point<=requests;++point){clones=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);check_null(clone);
            check_equal(clones.calls,point);check_equal(clones.used,(size_t)0u);check_equal(clones.live,(size_t)0u);
            cleartty_cell_text cells[32];size_t count=0u;check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(count,(size_t)1u);
        }
    }
    }
    it("retains the actual raw GSUB-only raster selected by constructor glyph sets") {
        hb_blob_destroy(source);source=test_set_font();check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);
        hb_blob_destroy(source);source=NULL;cleartty_font_destroy(font);font=NULL;cleartty_cell_text cells[32];size_t count=0u;
        check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(count,(size_t)1u);check_equal(cells[0].glyph_w,8u);check_equal(cells[0].glyph_h,12u);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("rejects every actual glyph-set and lookup-output constructor refusal capacity=%u",capacity) {
        hb_blob_destroy(source);source=test_set_font();check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);size_t requests=memory.calls;check_greater(requests,(size_t)0u);cleartty_font_destroy(font);font=NULL;
        for(size_t point=1u;point<=requests;++point){memory=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);check_null(font);check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);}
    }
    }
    for(unsigned profile=0u;profile<TEST_LOOKUP_PROFILES;++profile){
    for(unsigned many=0u;many<2u;++many){
    it("retains actual typed lookup raster output after source and primary retirement profile=%u many=%u",profile,many) {
        hb_blob_destroy(source);source=many!=0u?test_plan_storage_font(profile,64u,false,true,NULL):test_lookup_owner_font(profile,true,true);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const char input[]="\r\x1b[2KAA";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)input,sizeof(input)-1u),CLEARTTY_OK);size_t copied=0u;
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);
        hb_blob_destroy(source);source=NULL;cleartty_font_destroy(font);font=NULL;cleartty_cell_text cells[32];size_t count=0u;
        check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(count,profile==TEST_LOOKUP_LIGATURE?(size_t)1u:(size_t)2u);
        check_equal(cells[0].glyph_w,8u);check_equal(cells[0].glyph_h,12u);check_equal(cells[0].grid_x,(uint16_t)0u);
        size_t calls=memory.calls;check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(memory.calls,calls);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("propagates every actual cold typed lookup refusal without publishing a partial row profile=%u many=%u capacity=%u",profile,many,capacity) {
        hb_blob_destroy(source);source=many!=0u?test_plan_storage_font(profile,64u,false,true,NULL):test_lookup_owner_font(profile,true,true);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const char input[]="\r\x1b[2KAA";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)input,sizeof(input)-1u),CLEARTTY_OK);size_t copied=0u;
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);size_t before=memory.calls;cleartty_cell_text cells[32];size_t count=0u;
        check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),CLEARTTY_OK);size_t requests=memory.calls-before;check_greater_equal(requests,(size_t)2u);cleartty_font_destroy(font);font=NULL;
        for(size_t point=1u;point<=requests;++point){memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);memory.fail_at=memory.calls+point;count=99u;
            check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);check_equal(count,(size_t)0u);check_equal(memory.calls,memory.fail_at);
            size_t calls=memory.calls;check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);check_equal(count,(size_t)0u);check_equal(memory.calls,calls);
            check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);check_null(clone);check_equal(clones.calls,(size_t)0u);
            cleartty_font_destroy(font);font=NULL;check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
        }
    }
    }
    }
    }
    for(unsigned profile=0u;profile<TEST_SCRIPT_PROFILES;++profile){
    it("keeps real script rows and owned plan data after source primary retirement profile=%u",profile) {
        hb_blob_destroy(source);source=test_script_plan_font(profile);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const char reset[]="\r\x1b[2K";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)reset,sizeof(reset)-1u),CLEARTTY_OK);
        const char *text=test_script_profiles[profile].utf8;check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,strlen(text)),CLEARTTY_OK);size_t copied=0u;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);
        hb_blob_destroy(source);source=NULL;cleartty_font_destroy(font);font=NULL;cleartty_cell_text cells[32];size_t count=0u;
        check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(count,(size_t)1u);check_equal(cells[0].glyph_w,8u);check_equal(cells[0].glyph_h,12u);check_equal(cells[0].grid_x,(uint16_t)0u);
        size_t calls=memory.calls;check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(memory.calls,calls);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("propagates every real script row refusal without partial publication profile=%u capacity=%u",profile,capacity) {
        hb_blob_destroy(source);source=test_script_plan_font(profile);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const char reset[]="\r\x1b[2K";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)reset,sizeof(reset)-1u),CLEARTTY_OK);
        const char *text=test_script_profiles[profile].utf8;check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,strlen(text)),CLEARTTY_OK);size_t copied=0u;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);size_t before=memory.calls;cleartty_cell_text cells[32];size_t count=0u;
        check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),CLEARTTY_OK);size_t requests=memory.calls-before;check_greater(requests,(size_t)8u);cleartty_font_destroy(font);font=NULL;
        for(size_t point=1u;point<=requests;++point){memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);memory.fail_at=memory.calls+point;count=99u;
            check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);check_equal(count,(size_t)0u);check_equal(memory.calls,memory.fail_at);
            size_t calls=memory.calls;check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);check_equal(count,(size_t)0u);check_equal(memory.calls,calls);
            check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);check_null(clone);check_equal(clones.calls,(size_t)0u);
            cleartty_font_destroy(font);font=NULL;check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
        }
    }
    }
    }
    for(unsigned kind=0u;kind<TEST_AAT_KERN;++kind){for(unsigned complex=0u;complex<2u;++complex){
    for(unsigned enabled=0u;enabled<2u;++enabled){
    it("keeps actual AAT mapping and configured feature selection after primary retirement kind=%u complex=%u enabled=%u",kind,complex,enabled) {
        hb_blob_destroy(source);source=test_aat_owner_font(kind,complex!=0u?3u:1u,complex!=0u?4u:1u);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        cleartty_font_options selected=options;selected.ligatures=enabled!=0u;check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&selected,&font),CLEARTTY_OK);
        const char reset[]="\r\x1b[2K";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)reset,sizeof(reset)-1u),CLEARTTY_OK);
        const char reference=enabled!=0u?'M':'A';check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)&reference,1u),CLEARTTY_OK);size_t copied=0u;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        cleartty_cell_text expected[32],cells[32];size_t count=0u;check_equal(cleartty_font_build_row(font,&state,0u,expected,32u,&count),CLEARTTY_OK);check_equal(count,(size_t)1u);
        check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);hb_blob_destroy(source);source=NULL;cleartty_font_destroy(font);font=NULL;
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)reset,sizeof(reset)-1u),CLEARTTY_OK);check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)"AAAA",4u),CLEARTTY_OK);check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(count,(size_t)4u);
        for(unsigned i=0u;i<4u;++i){check_equal(cells[i].glyph_x,expected[0].glyph_x);check_equal(cells[i].glyph_y,expected[0].glyph_y);check_equal(cells[i].glyph_w,8u);check_equal(cells[i].glyph_h,12u);check_equal(cells[i].grid_x,(uint16_t)i);}
    }
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("propagates every actual AAT map chain or scratch refusal with zero rows kind=%u complex=%u capacity=%u",kind,complex,capacity) {
        hb_blob_destroy(source);source=test_aat_owner_font(kind,complex!=0u?3u:1u,complex!=0u?4u:1u);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const char text[]="\r\x1b[2KAAAA";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,sizeof(text)-1u),CLEARTTY_OK);size_t copied=0u;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);size_t before=memory.calls;cleartty_cell_text cells[32];size_t count=0u;check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),CLEARTTY_OK);
        check_equal(count,(size_t)4u);size_t requests=memory.calls-before;check_greater(requests,(size_t)8u);cleartty_font_destroy(font);font=NULL;
        for(size_t point=1u;point<=requests;++point){memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);memory.fail_at=memory.calls+point;count=99u;info("actual AAT request %zu/%zu at %zu",point,requests,memory.fail_at);
            check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);check_equal(count,(size_t)0u);check_equal(memory.calls,memory.fail_at);
            size_t calls=memory.calls;check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);check_equal(count,(size_t)0u);check_equal(memory.calls,calls);
            check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);check_null(clone);check_equal(clones.calls,(size_t)0u);
            cleartty_font_destroy(font);font=NULL;check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
        }
    }
    }
    }}
    for(unsigned profile=TEST_ARABIC_SINGLE;profile<=TEST_ARABIC_LIGATURE;++profile){
    it("retains actual synthesized Arabic form and ligature raster after source primary retirement profile=%u",profile) {
        hb_blob_destroy(source);source=test_arabic_owner_font(profile);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);
        const char reference[]="\r\x1b[2KMB";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)reference,sizeof(reference)-1u),CLEARTTY_OK);size_t copied=0u;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        cleartty_cell_text expected[32],cells[32];size_t count=0u;check_equal(cleartty_font_build_row(font,&state,0u,expected,32u,&count),CLEARTTY_OK);check_equal(count,(size_t)2u);
        check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);hb_blob_destroy(source);source=NULL;cleartty_font_destroy(font);font=NULL;
        /* Terminal cells are a visual LTR run: ALEF+LAM becomes native LAM+ALEF. */
        const char *text=profile==TEST_ARABIC_SINGLE?"\r\x1b[2K\xd8\xa8\xd8\xa8":"\r\x1b[2K\xd8\xa7\xd9\x84";
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,strlen(text)),CLEARTTY_OK);check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(count,profile==TEST_ARABIC_SINGLE?(size_t)2u:(size_t)1u);
        for(unsigned i=0u;i<count;++i){unsigned ref=profile==TEST_ARABIC_SINGLE?1u-i:1u;check_equal(cells[i].glyph_x,expected[ref].glyph_x);check_equal(cells[i].glyph_y,expected[ref].glyph_y);check_equal(cells[i].glyph_w,8u);check_equal(cells[i].glyph_h,12u);check_equal(cells[i].grid_x,(uint16_t)i);}
        size_t calls=memory.calls;check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(memory.calls,calls);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("propagates every actual Arabic synthesis refusal without partial row publication profile=%u capacity=%u",profile,capacity) {
        hb_blob_destroy(source);source=test_arabic_owner_font(profile);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const char *text=profile==TEST_ARABIC_SINGLE?"\r\x1b[2K\xd8\xa8\xd8\xa8":"\r\x1b[2K\xd8\xa7\xd9\x84";
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,strlen(text)),CLEARTTY_OK);size_t copied=0u;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);size_t before=memory.calls;cleartty_cell_text cells[32];size_t count=0u;check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),CLEARTTY_OK);
        check_equal(count,profile==TEST_ARABIC_SINGLE?(size_t)2u:(size_t)1u);size_t requests=memory.calls-before;check_greater(requests,(size_t)8u);cleartty_font_destroy(font);font=NULL;
        for(size_t point=1u;point<=requests;++point){memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);memory.fail_at=memory.calls+point;count=99u;info("actual Arabic request %zu/%zu at %zu",point,requests,memory.fail_at);
            memset(cells,0xa5,sizeof(cells));cleartty_cell_text untouched[32];memcpy(untouched,cells,sizeof(cells));cleartty_status error=capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY;
            check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),error);check_equal(count,(size_t)0u);check_equal(cells,untouched,sizeof(cells));check_equal(memory.calls,memory.fail_at);
            size_t calls=memory.calls;check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),error);check_equal(count,(size_t)0u);check_equal(memory.calls,calls);
            check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),error);check_null(clone);check_equal(clones.calls,(size_t)0u);
            cleartty_font_destroy(font);font=NULL;check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
        }
    }
    }
    }
    for(unsigned profile=0u;profile<TEST_KERN_PROFILES;++profile){
    it("keeps the terminal grid with actual kern kerx metadata after source primary retirement profile=%u",profile) {
        hb_blob_destroy(source);source=test_kern_owner_font(profile,3u,true);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);
        hb_blob_destroy(source);source=NULL;cleartty_font_destroy(font);font=NULL;
        const char text[]="\r\x1b[2KAAAA";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,sizeof(text)-1u),CLEARTTY_OK);size_t copied=0u;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        cleartty_cell_text cells[32];size_t count=0u;check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(count,(size_t)4u);
        for(unsigned i=0u;i<4u;++i){check_equal(cells[i].glyph_w,8u);check_equal(cells[i].glyph_h,12u);check_equal(cells[i].grid_x,(uint16_t)i);}
        /* cleartty_font_build_row explicitly disables kern for terminal grid cells. */
        check_equal(cells[0].bearing_x,(int16_t)0);
        size_t calls=memory.calls;check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(memory.calls,calls);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("propagates all actual kern kerx record and glyph collection errors with zero rows profile=%u capacity=%u",profile,capacity) {
        hb_blob_destroy(source);source=test_kern_owner_font(profile,3u,true);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const char text[]="\r\x1b[2KAAAA";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,sizeof(text)-1u),CLEARTTY_OK);size_t copied=0u;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);size_t before=memory.calls;cleartty_cell_text cells[32];size_t count=0u;check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),CLEARTTY_OK);
        check_equal(count,(size_t)4u);size_t requests=memory.calls-before;check_greater(requests,(size_t)8u);cleartty_font_destroy(font);font=NULL;
        for(size_t point=1u;point<=requests;++point){memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);memory.fail_at=memory.calls+point;count=99u;info("actual kern request %zu/%zu at %zu",point,requests,memory.fail_at);
            memset(cells,0xa5,sizeof(cells));cleartty_cell_text untouched[32];memcpy(untouched,cells,sizeof(cells));cleartty_status error=capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY;
            check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),error);check_equal(count,(size_t)0u);check_equal(cells,untouched,sizeof(cells));check_equal(memory.calls,memory.fail_at);
            size_t calls=memory.calls;check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),error);check_equal(count,(size_t)0u);check_equal(memory.calls,calls);
            check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),error);check_null(clone);check_equal(clones.calls,(size_t)0u);
            cleartty_font_destroy(font);font=NULL;check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
        }
    }
    }
    }
    for(unsigned profile=0u;profile<TEST_CFF_PROFILES;++profile){
    it("retains actual CFF raster and native mark placement after source primary retirement profile=%u",profile) {
        hb_blob_destroy(source);source=test_cff_dict_owner_font(profile,profile==TEST_CFF_NAME?1u:9u,40u);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);
        hb_blob_destroy(source);source=NULL;cleartty_font_destroy(font);font=NULL;
        const char text[]="\r\x1b[2KA\xcc\x81";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,sizeof(text)-1u),CLEARTTY_OK);size_t copied=0u;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        cleartty_cell_text cells[32];size_t count=0u;check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(count,(size_t)2u);
        check_equal(cells[0].glyph_w,4u);check_equal(cells[0].glyph_h,8u);check_equal(cells[1].glyph_w,2u);check_equal(cells[1].glyph_h,2u);
        cleartty_font_metrics metrics;check_equal(cleartty_font_get_metrics(clone,&metrics),CLEARTTY_OK);
        check_equal(cells[0].bearing_x,(int16_t)1);check_equal(cells[1].bearing_x,(int16_t)3);
        check_equal(cells[0].bearing_y,(int16_t)(metrics.baseline-8));check_equal(cells[1].bearing_y,(int16_t)(metrics.baseline-11));
        check_equal(cells[0].grid_x,0u);check_equal(cells[1].grid_x,0u);size_t calls=memory.calls;check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(memory.calls,calls);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("propagates every actual CFF mark row refusal without publication profile=%u capacity=%u",profile,capacity) {
        hb_blob_destroy(source);source=test_cff_dict_owner_font(profile,profile==TEST_CFF_NAME?1u:9u,40u);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const char text[]="\r\x1b[2KA\xcc\x81";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,sizeof(text)-1u),CLEARTTY_OK);size_t copied=0u;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);size_t before=memory.calls;cleartty_cell_text cells[32];size_t count=0u;check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),CLEARTTY_OK);
        check_equal(count,(size_t)2u);size_t requests=memory.calls-before;check_greater(requests,(size_t)8u);cleartty_font_destroy(font);font=NULL;
        for(size_t point=1u;point<=requests;++point){memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);memory.fail_at=memory.calls+point;count=99u;info("actual CFF profile=%u request %zu/%zu",profile,point,requests);
            memset(cells,0xa5,sizeof(cells));cleartty_cell_text untouched[32];memcpy(untouched,cells,sizeof(cells));cleartty_status error=capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY;
            check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),error);check_equal(count,(size_t)0u);check_equal(cells,untouched,sizeof(cells));check_equal(memory.calls,memory.fail_at);
            size_t calls=memory.calls;check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),error);check_equal(count,(size_t)0u);check_equal(memory.calls,calls);
            check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),error);check_null(clone);check_equal(clones.calls,(size_t)0u);
            cleartty_font_destroy(font);font=NULL;check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
        }
    }
    }
    }
    const unsigned blend_regions[]={0u,1u,17u};
    for(unsigned ri=0u;ri<3u;++ri){for(unsigned full=0u;full<2u;++full){
    it("retains actual variable CFF2 raster and mark placement after primary retirement regions=%u full=%u",blend_regions[ri],full) {
        hb_blob_destroy(source);source=test_cff_blend_owner_font(blend_regions[ri]);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const cleartty_font_axes axes={.count=1u,.values={{HB_TAG('w','g','h','t'),full!=0u?900.f:650.f}}};const cleartty_font_source input={bytes,0u};
        check_equal(cleartty_font_create_configured(allocation_probe_allocator(&memory),input,&options,1.f,&axes,0u,&font),CLEARTTY_OK);check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);hb_blob_destroy(source);source=NULL;cleartty_font_destroy(font);font=NULL;
        const char text[]="\r\x1b[2KA\xcc\x81";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,sizeof(text)-1u),CLEARTTY_OK);size_t copied=0u;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        cleartty_cell_text cells[32];size_t count=0u;check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(count,(size_t)2u);unsigned delta=blend_regions[ri]!=0u?(full!=0u?2u:1u):0u;
        check_equal(cells[0].glyph_w,4u+delta);check_equal(cells[0].glyph_h,8u+delta);check_equal(cells[1].glyph_w,2u);check_equal(cells[1].glyph_h,2u);
        cleartty_font_metrics metrics;check_equal(cleartty_font_get_metrics(clone,&metrics),CLEARTTY_OK);check_equal(cells[0].bearing_x,(int16_t)1);check_equal(cells[1].bearing_x,(int16_t)3);
        check_equal(cells[0].bearing_y,(int16_t)(metrics.baseline-8-(int)delta));check_equal(cells[1].bearing_y,(int16_t)(metrics.baseline-11-(int)delta));size_t calls=memory.calls;
        check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(memory.calls,calls);
    }
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("propagates every actual CFF2 blend row refusal without publication regions=%u capacity=%u",blend_regions[ri],capacity) {
        hb_blob_destroy(source);source=test_cff_blend_owner_font(blend_regions[ri]);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const cleartty_font_axes axes={.count=1u,.values={{HB_TAG('w','g','h','t'),650.f}}};const cleartty_font_source input={bytes,0u};
        const char text[]="\r\x1b[2KA\xcc\x81";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,sizeof(text)-1u),CLEARTTY_OK);size_t copied=0u;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_create_configured(allocation_probe_allocator(&memory),input,&options,1.f,&axes,0u,&font),CLEARTTY_OK);size_t before=memory.calls;cleartty_cell_text cells[32];size_t count=0u;check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),CLEARTTY_OK);
        check_equal(count,(size_t)2u);size_t requests=memory.calls-before;check_greater(requests,(size_t)8u);cleartty_font_destroy(font);font=NULL;
        for(size_t point=1u;point<=requests;++point){memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(cleartty_font_create_configured(allocation_probe_allocator(&memory),input,&options,1.f,&axes,0u,&font),CLEARTTY_OK);memory.fail_at=memory.calls+point;count=99u;info("actual CFF2 blend regions=%u request %zu/%zu",blend_regions[ri],point,requests);
            memset(cells,0xa5,sizeof(cells));cleartty_cell_text untouched[32];memcpy(untouched,cells,sizeof(cells));cleartty_status error=capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY;
            check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),error);check_equal(count,(size_t)0u);check_equal(cells,untouched,sizeof(cells));check_equal(memory.calls,memory.fail_at);
            size_t calls=memory.calls;check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),error);check_equal(count,(size_t)0u);check_equal(memory.calls,calls);check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),error);check_null(clone);check_equal(clones.calls,(size_t)0u);
            cleartty_font_destroy(font);font=NULL;check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
        }
    }
    }
    }
    for(unsigned profile=TEST_CMAP_4;profile<=TEST_CMAP_6;++profile){
    it("retains actual format4 format12 and generic cmap cache after primary source retirement profile=%u",profile) {
        hb_blob_destroy(source);source=test_cmap_owner_font(profile);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);hb_blob_destroy(source);source=NULL;cleartty_font_destroy(font);font=NULL;
        const char text[]="\r\x1b[2KAM";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,sizeof(text)-1u),CLEARTTY_OK);size_t copied=0u;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        cleartty_cell_text cells[32];size_t count=0u;check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(count,(size_t)2u);for(unsigned i=0u;i<2u;++i){check_equal(cells[i].glyph_w,8u);check_equal(cells[i].glyph_h,12u);check_equal(cells[i].grid_x,(uint16_t)i);}
        size_t calls=memory.calls;check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(memory.calls,calls);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("propagates every actual cmap chain admission refusal before another source or partial publication profile=%u capacity=%u",profile,capacity) {
        hb_blob_destroy(source);source=test_cmap_owner_font(profile);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const cleartty_font_source sources[]={{bytes,0u},{bytes,0u}};const cleartty_font_axes axes={0};check_equal(cleartty_font_create_chain(allocation_probe_allocator(&memory),sources,2u,&options,1.f,&axes,0u,&font),CLEARTTY_OK);size_t requests=memory.calls;check_greater(requests,(size_t)0u);cleartty_font_destroy(font);font=NULL;
        for(size_t point=1u;point<=requests;++point){memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY,.fail_at=point};
            cleartty_status error=capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY;info("actual cmap profile=%u admission=%zu/%zu",profile,point,requests);
            check_equal(cleartty_font_create_chain(allocation_probe_allocator(&memory),sources,2u,&options,1.f,&axes,0u,&font),error);check_null(font);check_equal(memory.calls,point);check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
        }
    }
    }
    }
    for(unsigned profile=0u;profile<TEST_GDEF_PROFILES;++profile){
    it("retains actual mark-filtered ligature rows and digest owners after primary retirement profile=%u",profile) {
        hb_blob_destroy(source);source=test_gdef_owner_font(profile,65u);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);hb_blob_destroy(source);source=NULL;cleartty_font_destroy(font);font=NULL;
        const char text[]="\r\x1b[2KA\xcc\x81" "A";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,sizeof(text)-1u),CLEARTTY_OK);size_t copied=0u;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        cleartty_cell_text cells[32];size_t count=0u;check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(count,profile==TEST_GDEF_EXCLUDED?(size_t)2u:(size_t)3u);
        for(unsigned i=0u;i<count;++i){check_equal(cells[i].glyph_w,8u);check_equal(cells[i].glyph_h,12u);check_equal(cells[i].grid_x,(uint16_t)(i==2u?1u:0u));}
        size_t calls=memory.calls;check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(memory.calls,calls);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("propagates every actual GDEF digest or downstream row refusal without partial publication profile=%u capacity=%u",profile,capacity) {
        hb_blob_destroy(source);source=test_gdef_owner_font(profile,65u);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const char text[]="\r\x1b[2KA\xcc\x81" "A";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,sizeof(text)-1u),CLEARTTY_OK);size_t copied=0u;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);size_t before=memory.calls;cleartty_cell_text cells[32];size_t count=0u;check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(count,profile==TEST_GDEF_EXCLUDED?(size_t)2u:(size_t)3u);size_t requests=memory.calls-before;check_greater(requests,(size_t)8u);cleartty_font_destroy(font);font=NULL;
        for(size_t point=1u;point<=requests;++point){memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);memory.fail_at=memory.calls+point;count=99u;info("actual GDEF profile=%u point=%zu/%zu",profile,point,requests);
            memset(cells,0xa5,sizeof(cells));cleartty_cell_text untouched[32];memcpy(untouched,cells,sizeof(cells));cleartty_status error=capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY;
            check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),error);check_equal(count,(size_t)0u);check_equal(cells,untouched,sizeof(cells));check_equal(memory.calls,memory.fail_at);size_t calls=memory.calls;
            check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),error);check_equal(count,(size_t)0u);check_equal(memory.calls,calls);check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),error);check_null(clone);check_equal(clones.calls,(size_t)0u);cleartty_font_destroy(font);font=NULL;check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
        }
    }
    }
    }
    for(unsigned kind=0u;kind<4u;++kind){unsigned chain=kind%2u;bool position=kind>=2u;
    it("retains actual contextual rows after primary retirement chain=%u position=%u",chain,(unsigned)position) {
        hb_blob_destroy(source);source=position?test_context_position_font(chain!=0u,5u):test_context_owner_font(chain!=0u,5u,2u);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);hb_blob_destroy(source);source=NULL;cleartty_font_destroy(font);font=NULL;
        const char *text=chain!=0u?"\r\x1b[2KBAAAAAB":"\r\x1b[2KAAAAA";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,strlen(text)),CLEARTTY_OK);size_t copied=0u;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        cleartty_cell_text cells[32];size_t count=0u;check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(count,(size_t)(5u+(position?0u:1u)+2u*chain));
        for(unsigned i=0u;i<count;++i){check_equal(cells[i].glyph_w,8u);check_equal(cells[i].glyph_h,12u);}check_equal(cleartty_font_build_row(clone,&state,0u,cells,32u,&count),CLEARTTY_OK);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("propagates every actual contextual scratch row refusal without partial publication chain=%u position=%u capacity=%u",chain,(unsigned)position,capacity) {
        hb_blob_destroy(source);source=position?test_context_position_font(chain!=0u,5u):test_context_owner_font(chain!=0u,5u,2u);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const char *text=chain!=0u?"\r\x1b[2KBAAAAAB":"\r\x1b[2KAAAAA";check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,strlen(text)),CLEARTTY_OK);size_t copied=0u;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);size_t before=memory.calls;cleartty_cell_text cells[32];size_t count=0u;check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),CLEARTTY_OK);check_equal(count,(size_t)(5u+(position?0u:1u)+2u*chain));size_t requests=memory.calls-before;check_greater(requests,(size_t)2u);cleartty_font_destroy(font);font=NULL;
        for(size_t point=1u;point<=requests;++point){memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};check_equal(cleartty_font_create(allocation_probe_allocator(&memory),bytes,&options,&font),CLEARTTY_OK);memory.fail_at=memory.calls+point;count=99u;info("actual context chain=%u point=%zu/%zu",chain,point,requests);
            memset(cells,0xa5,sizeof(cells));cleartty_cell_text untouched[32];memcpy(untouched,cells,sizeof(cells));cleartty_status error=capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY;
            check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),error);check_equal(count,(size_t)0u);check_equal(cells,untouched,sizeof(cells));check_equal(memory.calls,memory.fail_at);size_t calls=memory.calls;
            check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),error);check_equal(count,(size_t)0u);check_equal(memory.calls,calls);cleartty_font_destroy(font);font=NULL;check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
        }
    }
    }
    }
    for(unsigned kind=TEST_GLYF_BAD_SIZE;kind<=TEST_GLYF_BAD_SHARED;++kind) {
    it("rejects malformed tuple data during admission or its first use kind=%u",kind) {
        hb_blob_destroy(source);source=test_glyf_storage_font(kind);check_not_null(source);
        unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        const cleartty_font_axes axes={.count=1u,.values={{HB_TAG('w','g','h','t'),650.0f}}};const cleartty_font_source input={bytes,0u};
        cleartty_status admitted=cleartty_font_create_configured(allocation_probe_allocator(&memory),input,&options,1.0f,&axes,0u,&font);
        if(admitted==CLEARTTY_OK){cleartty_cell_text cells[32];size_t count=99u;
            check_equal(cleartty_font_build_row(font,&state,0u,cells,32u,&count),CLEARTTY_INVALID_DATA);check_equal(count,(size_t)0u);
            size_t calls=memory.calls;check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_INVALID_DATA);
            check_null(clone);check_equal(clones.calls,(size_t)0u);check_equal(memory.calls,calls);
        } else {check_equal(admitted,CLEARTTY_INVALID_DATA);check_null(font);}
    }
    }
}
