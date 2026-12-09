#include <cleartty/owned_bytes.h>
#include <tinytest.h>
#include "allocation_fixture.h"

enum { TEST_BYTES_MAX=16 };
suite("immutable owned byte allocation") {
    static allocation_probe memory;
    static cleartty_owned_bytes data;
    before_each() { memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}; }
    after_each() {
        cleartty_owned_bytes_destroy(&data); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    it("copies arbitrary bytes and allocator provenance with one exact terminated extent") {
        char input[]={'a',0,'b'}; const char expected[]={'a',0,'b',0};
        stl_allocator selected=allocation_probe_allocator(&memory);
        check_equal(cleartty_owned_bytes_copy(selected,vstr_from_buf(input,sizeof(input)),TEST_BYTES_MAX,&data),CLEARTTY_OK);
        check_equal(memory.calls,(size_t)1u); check_equal(memory.used,sizeof(expected)); check_equal(data.bytes.len,sizeof(input));
        input[0]='x'; selected=(stl_allocator){0}; check_null(selected.allocate);
        check_equal(data.bytes.data,expected,sizeof(expected)); check_true(data.allocator.context==&memory);
        cleartty_owned_bytes_destroy(&data); check_null(data.bytes.data); check_equal(data.bytes.len,(size_t)0u);
        check_null(data.allocator.context); check_null(data.allocator.allocate); check_null(data.allocator.deallocate);
        cleartty_owned_bytes_destroy(&data); cleartty_owned_bytes_destroy(NULL);
    }
    it("owns even an empty sequence and enforces an exact selected byte allowance") {
        stl_allocator selected=allocation_probe_allocator(&memory); vstr empty={0};
        memory.limit=0u;
        check_equal(cleartty_owned_bytes_copy(selected,empty,0u,&data),CLEARTTY_CAPACITY_EXCEEDED); check_null(data.bytes.data);
        memory.limit=1u;
        check_equal(cleartty_owned_bytes_copy(selected,empty,0u,&data),CLEARTTY_OK);
        check_equal(memory.used,(size_t)1u); check_equal(data.bytes.data[0],'\0'); check_equal(data.bytes.len,(size_t)0u);
        cleartty_owned_bytes_destroy(&data); memory.limit=3u;
        check_equal(cleartty_owned_bytes_copy(selected,vstr_from_cstr("abc"),TEST_BYTES_MAX,&data),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memory.used,(size_t)0u); memory.limit=4u;
        check_equal(cleartty_owned_bytes_copy(selected,vstr_from_cstr("abc"),TEST_BYTES_MAX,&data),CLEARTTY_OK); check_equal(memory.used,(size_t)4u);
    }
    it("propagates both selected construction refusals without publishing or trying another store") {
        const stl_status failures[]={STL_OUT_OF_MEMORY,STL_CAPACITY_EXCEEDED};
        const cleartty_status expected[]={CLEARTTY_OUT_OF_MEMORY,CLEARTTY_CAPACITY_EXCEEDED};
        for (size_t i=0u;i<2u;++i) {
            size_t calls=memory.calls; memory.fail_at=calls+1u; memory.failure=failures[i];
            check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&memory),vstr_from_cstr("abc"),TEST_BYTES_MAX,&data),expected[i]);
            check_equal(memory.calls,calls+1u); check_null(data.bytes.data); check_null(data.allocator.allocate);
            check_equal(memory.used,(size_t)0u);
        }
    }
    it("rejects missing allocators invalid views and impossible extents before reading or allocating") {
        stl_allocator selected=allocation_probe_allocator(&memory),missing={0}; vstr invalid={.len=1u},empty={0};
        check_equal(cleartty_owned_bytes_copy(missing,empty,TEST_BYTES_MAX,&data),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_owned_bytes_copy(selected,invalid,TEST_BYTES_MAX,&data),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_owned_bytes_copy(selected,empty,TEST_BYTES_MAX,NULL),CLEARTTY_INVALID_ARGUMENT);
        vstr oversized=vstr_from_buf("x",TEST_BYTES_MAX+1u),overflow=vstr_from_buf("x",SIZE_MAX);
        check_equal(cleartty_owned_bytes_copy(selected,oversized,TEST_BYTES_MAX,&data),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_owned_bytes_copy(selected,overflow,SIZE_MAX,&data),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memory.calls,(size_t)0u); check_null(data.bytes.data);
    }
    it("preserves live owners and rejects dirty output descriptors before allocation") {
        stl_allocator selected=allocation_probe_allocator(&memory); vstr value=vstr_from_cstr("original");
        data.allocator.context=&memory;
        check_equal(cleartty_owned_bytes_copy(selected,value,TEST_BYTES_MAX,&data),CLEARTTY_INVALID_STATE); data=(cleartty_owned_bytes){0};
        data.bytes.len=1u;
        check_equal(cleartty_owned_bytes_copy(selected,value,TEST_BYTES_MAX,&data),CLEARTTY_INVALID_STATE); data=(cleartty_owned_bytes){0};
        check_equal(memory.calls,(size_t)0u);
        check_equal(cleartty_owned_bytes_copy(selected,value,TEST_BYTES_MAX,&data),CLEARTTY_OK); const char *original=data.bytes.data;
        check_equal(cleartty_owned_bytes_copy(selected,vstr_from_cstr("replacement"),TEST_BYTES_MAX,&data),CLEARTTY_INVALID_STATE);
        check_true(data.bytes.data==original); check_equal(data.bytes.data,"original"); check_equal(memory.calls,(size_t)1u);
    }
}

