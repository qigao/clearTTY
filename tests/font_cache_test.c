#include "../src/font/cache_internal.h"
#include "allocation_fixture.h"
#include <tinytest.h>

suite("frozen font cache records") {
    static vec_alloc_t *nominal,*symbols;
    static gty_nominal_index nominal_index;
    static gty_symbol_index symbol_index;
    static allocation_probe memory;
    before_each() { nominal_index=(gty_nominal_index){0}; symbol_index=(gty_symbol_index){0}; memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}; }
    after_each() {
        vec_alloc_destroy(nominal); nominal=NULL; vec_alloc_destroy(symbols); symbols=NULL;
        check_equal(memory.live,(size_t)0u); check_equal(memory.used,(size_t)0u);
    }
    it("admits empty owners and absent optional symbol caches without a lookup result") {
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(vec_alloc_new_bytes(sizeof(gty_nominal_entry),_Alignof(gty_nominal_entry),GTY_FONT_CACHE_LIMIT,&allocator,&nominal),STL_OK);
        check_equal(vec_alloc_new_bytes(sizeof(gty_symbol_entry),_Alignof(gty_symbol_entry),GTY_FONT_CACHE_LIMIT,&allocator,&symbols),STL_OK);
        check_equal(gty_nominal_cache_finish(nominal,&nominal_index),GTY_OK); check_equal(gty_symbol_cache_finish(symbols,&symbol_index),GTY_OK);
        check_null(gty_nominal_cache_find(nominal_index,0u)); check_null(gty_symbol_cache_find(symbol_index,0xf002u));
        gty_nominal_index absent_nominal={0}; gty_symbol_index absent_symbols={0};
        check_null(gty_nominal_cache_find(absent_nominal,0u)); check_null(gty_symbol_cache_find(absent_symbols,0u));
    }
    it("sorts nominal scalars and merges aliases only when they identify the same glyph") {
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(vec_alloc_new_bytes(sizeof(gty_nominal_entry),_Alignof(gty_nominal_entry),GTY_FONT_CACHE_LIMIT,&allocator,&nominal),STL_OK);
        const gty_nominal_entry entries[]={{0x10ffffu,4u},{0x4e2du,2u},{0x20u,1u},{0x4e2du,2u},{0x1f600u,3u}};
        for (size_t i=0u;i<5u;++i) check_equal(vec_alloc_push(nominal,&entries[i]),STL_OK);
        check_equal(gty_nominal_cache_finish(nominal,&nominal_index),GTY_OK); check_equal(vec_size(vec_alloc_view(nominal)),(size_t)4u);
        for (size_t i=0u;i<5u;++i) {
            const gty_nominal_entry *found=gty_nominal_cache_find(nominal_index,entries[i].scalar); check_not_null(found);
            check_equal(found->glyph,entries[i].glyph);
        }
        check_null(gty_nominal_cache_find(nominal_index,0u)); check_null(gty_nominal_cache_find(nominal_index,0x4e2eu));
        check_null(gty_nominal_cache_find(nominal_index,0x110000u));
    }
    it("rejects conflicting Unicode aliases before publishing a font") {
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(vec_alloc_new_bytes(sizeof(gty_nominal_entry),_Alignof(gty_nominal_entry),GTY_FONT_CACHE_LIMIT,&allocator,&nominal),STL_OK);
        const gty_nominal_entry entries[]={{0x4e2du,1u},{0x20u,3u},{0x4e2du,2u}};
        for (size_t i=0u;i<3u;++i) check_equal(vec_alloc_push(nominal,&entries[i]),STL_OK);
        check_equal(gty_nominal_cache_finish(nominal,&nominal_index),GTY_INVALID_DATA);
        check_null(nominal_index.entries); check_equal(nominal_index.count,(size_t)0u);
    }
    it("retains both symbol spans from the last original insertion after sorting") {
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(vec_alloc_new_bytes(sizeof(gty_symbol_entry),_Alignof(gty_symbol_entry),GTY_FONT_CACHE_LIMIT,&allocator,&symbols),STL_OK);
        const uint32_t scalars[]={0xf002u,0xe001u,0xf002u,0x10ffffu,0xf002u};
        for (size_t i=0u;i<5u;++i) {
            gty_symbol_entry entry={0}; entry.scalar=scalars[i]; entry.sequence=(uint32_t)i;
            entry.glyphs.width[0].advance=(int32_t)(100u+i); entry.glyphs.width[1].advance=(int32_t)(200u+i);
            entry.glyphs.width[0].colored=i==4u; entry.glyphs.width[1].left=(int16_t)i;
            check_equal(vec_alloc_push(symbols,&entry),STL_OK);
        }
        check_equal(gty_symbol_cache_finish(symbols,&symbol_index),GTY_OK); check_equal(vec_size(vec_alloc_view(symbols)),(size_t)3u);
        const gty_symbol_glyphs *glyphs=gty_symbol_cache_find(symbol_index,0xf002u); check_not_null(glyphs);
        check_equal(glyphs->width[0].advance,(int32_t)104); check_equal(glyphs->width[1].advance,(int32_t)204);
        check_true(glyphs->width[0].colored); check_equal(glyphs->width[1].left,(int16_t)4);
        glyphs=gty_symbol_cache_find(symbol_index,0xe001u); check_not_null(glyphs); check_equal(glyphs->width[0].advance,(int32_t)101);
        glyphs=gty_symbol_cache_find(symbol_index,0x10ffffu); check_not_null(glyphs); check_equal(glyphs->width[1].advance,(int32_t)203);
        check_null(gty_symbol_cache_find(symbol_index,0xf003u));
    }
    it("retains the exact65536-entry boundary and refuses a further source record") {
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(vec_alloc_new_bytes(sizeof(gty_nominal_entry),_Alignof(gty_nominal_entry),GTY_FONT_CACHE_LIMIT,&allocator,&nominal),STL_OK);
        for (uint32_t i=0u;i<GTY_FONT_CACHE_LIMIT;++i) {
            const gty_nominal_entry entry={0x10000u+GTY_FONT_CACHE_LIMIT-1u-i,i%65535u+1u};
            check_equal(vec_alloc_push(nominal,&entry),STL_OK);
        }
        size_t used=memory.used; uint64_t generation=vec_alloc_view(nominal)->generation;
        const gty_nominal_entry extra={0x20000u,1u};
        check_equal(vec_alloc_push(nominal,&extra),STL_CAPACITY_EXCEEDED);
        check_equal(vec_size(vec_alloc_view(nominal)),(size_t)GTY_FONT_CACHE_LIMIT);
        check_equal(vec_alloc_view(nominal)->generation,generation); check_equal(memory.used,used);
        check_equal(gty_nominal_cache_finish(nominal,&nominal_index),GTY_OK);
        const gty_nominal_entry *first=gty_nominal_cache_find(nominal_index,0x10000u),*last=gty_nominal_cache_find(nominal_index,0x1ffffu);
        check_not_null(first); check_not_null(last); check_equal(first->glyph,(uint32_t)1u); check_equal(last->glyph,(uint32_t)1u);
        const gty_nominal_entry *middle=gty_nominal_cache_find(nominal_index,0x18000u); check_not_null(middle);
        check_equal(middle->glyph,(uint32_t)32768u); check_null(gty_nominal_cache_find(nominal_index,0xffffu));
        check_null(gty_nominal_cache_find(nominal_index,0x20000u));
    }
}
