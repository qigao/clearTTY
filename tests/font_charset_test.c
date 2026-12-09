#include "../src/font/charset_internal.h"
#include "font_charset_fixture.h"
#include "fnt_charset_fixture.h"
#include <tinytest.h>
#include <stdint.h>
#include "allocation_fixture.h"
suite("strict explicit bitmap font charsets") {
    static font_charset charset;
    after_each() { font_charset_close(&charset); }
    for (unsigned i = 0; i < TEST_FNT_CHARSET_COUNT; ++i) {
    it("builds complete explicit FNT byte maps and distinguishes holes from conversion failure charset=%u",i) {
        const test_fnt_charset_case *sample = &test_fnt_charsets[i]; check_equal(font_charset_open_fnt(cleartty_heap_allocator(),sample->id,&charset),CLEARTTY_OK); check_true(charset.byte_map); check_null(charset.decoder); unsigned count = 0u;
        for (unsigned code = 0; code < 256u; ++code) { uint32_t scalar = UINT32_MAX; bool present = false; check_equal(font_charset_lookup(&charset,code,&scalar,&present),CLEARTTY_OK); if (present) { ++count; check_less_equal(scalar,0x10ffffu); check_false(scalar >= 0xd800u && scalar <= 0xdfffu); } else { check_equal(scalar,UINT32_MAX); check_equal(font_charset_scalar(&charset,code,&scalar),CLEARTTY_INVALID_DATA); check_equal(scalar,UINT32_MAX); } }
        check_equal(count,sample->defined); uint32_t scalar = UINT32_MAX; check_equal(font_charset_scalar(&charset,sample->probe,&scalar),CLEARTTY_OK); check_equal(scalar,sample->scalar); check_equal(font_charset_scalar(&charset,0u,&scalar),CLEARTTY_OK); check_equal(scalar,0u);
        bool present = true; check_equal(font_charset_lookup(&charset,256u,&scalar,&present),CLEARTTY_INVALID_DATA); check_equal(scalar,0u); check_true(present);
        if (sample->hole < 256u) { scalar = UINT32_MAX; check_equal(font_charset_lookup(&charset,sample->hole,&scalar,&present),CLEARTTY_OK); check_false(present); check_equal(scalar,UINT32_MAX); }
    }
    }
    static const unsigned unsupported_fnt[] = {1u,2u,3u,128u,129u,130u,134u,136u,255u,256u,UINT32_MAX};
    for (unsigned i = 0; i < sizeof(unsupported_fnt)/sizeof(unsupported_fnt[0]); ++i) {
    it("rejects unsupported or locale-dependent FNT tags without publishing a guessed byte map id=%u",unsupported_fnt[i]) {
        charset.id = 91u; check_equal(font_charset_open_fnt(cleartty_heap_allocator(),unsupported_fnt[i],&charset),CLEARTTY_INVALID_DATA); check_equal(charset.id,91u); check_null(charset.decoder); check_false(charset.byte_map);
    }
    }
    for (unsigned i = 0; i < TEST_CHARSET_COUNT; ++i) {
    it("maps explicit registry and encoding units to authored Unicode scalars case=%u",i) {
        const test_charset_case *sample = &test_charsets[i]; check_equal(font_charset_open(cleartty_heap_allocator(),vstr_from_cstr(sample->registry),vstr_from_cstr(sample->encoding),&charset),CLEARTTY_OK);
        check_true(font_charset_matches(&charset,vstr_from_cstr(sample->registry),vstr_from_cstr(sample->encoding)));
        for (unsigned repeat = 0; repeat < 3u; ++repeat) { uint32_t scalar = UINT32_MAX; check_equal(font_charset_scalar(&charset,sample->raw,&scalar),CLEARTTY_OK); check_equal(scalar,sample->scalar); if (sample->ascii) { check_equal(font_charset_scalar(&charset,'M',&scalar),CLEARTTY_OK); check_equal(scalar,(uint32_t)'M'); } }
    }
    }
    static const test_charset_case invalid[] = {
        {"ISO10646","1",0xd800u,0,false},{"ISO10646","1",0x110000u,0,false},
        {"ISO646.1991","IRV",0x80u,0,false},{"ISO8859","1",0x100u,0,false},
        {"ISO8859","3",0xa5u,0,false},{"ISO8859","6",0xa1u,0,false},
        {"ISO8859","8",0xffu,0,false},{"MICROSOFT","CP1252",0x81u,0,false},
        {"BIG5","0",0x80u,0,false},{"BIG5","0",0xa47fu,0,false},
        {"MICROSOFT","CP932",0x81u,0,false},{"MICROSOFT","CP932",0x8100u,0,false},
        {"GBK","0",0x10000u,0,false},{"JISX0208.1983","0",0x2021u,0,false},
        {"GB2312.1980","0",0x217fu,0,false},{"JISX0201.1976","0",0xffu,0,false}
    };
    for (unsigned i = 0; i < sizeof(invalid)/sizeof(invalid[0]); ++i) {
    it("rejects unassigned incomplete overlong and out-of-domain units without output or decoder fallback case=%u",i) {
        const test_charset_case *sample = &invalid[i]; check_equal(font_charset_open(cleartty_heap_allocator(),vstr_from_cstr(sample->registry),vstr_from_cstr(sample->encoding),&charset),CLEARTTY_OK); uint32_t scalar = UINT32_MAX;
        check_equal(font_charset_scalar(&charset,sample->raw,&scalar),CLEARTTY_INVALID_DATA); check_equal(scalar,UINT32_MAX);
        bool gl = vstr_eq(vstr_from_cstr(sample->registry),vstr_from_cstr("JISX0208.1983")) || vstr_eq(vstr_from_cstr(sample->registry),vstr_from_cstr("GB2312.1980"));
        check_equal(font_charset_scalar(&charset,gl ? 0x2121u : 'A',&scalar),CLEARTTY_OK);
    }
    }
    static const char *const unknown[][2] = {{"","1"},{"ISO8859",""},{"Unknown","1"},{"ISO8859","12"},{"ISO10646","2"},{"KOI8","Unknown"},{"ISO8859","1//IGNORE"},{"BIG5//TRANSLIT","0"},{"MICROSOFT","ACP"},{"",""}};
    for (unsigned i = 0; i < sizeof(unknown)/sizeof(unknown[0]); ++i) {
    it("rejects unknown absent locale and option labels atomically case=%u",i) {
        charset.id = 91u; check_equal(font_charset_open(cleartty_heap_allocator(),vstr_from_cstr(unknown[i][0]),vstr_from_cstr(unknown[i][1]),&charset),CLEARTTY_INVALID_DATA); check_equal(charset.id,91u); check_null(charset.decoder);
    }
    }
    it("matches explicit names case-insensitively and releases the complete local owner") {
        check_equal(font_charset_open(cleartty_heap_allocator(),vstr_from_cstr("koi8"),vstr_from_cstr("r"),&charset),CLEARTTY_OK); check_true(font_charset_matches(&charset,vstr_from_cstr("KOI8"),vstr_from_cstr("R"))); font_charset_close(&charset); check_null(charset.decoder); check_equal(charset.id,0u);
    }
}

suite("selected legacy charset decoder storage") {
    static allocation_probe memory;
    static font_charset charset;
    before_each() { memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}; }
    after_each() {
        font_charset_close(&charset);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    for (unsigned i=0u;i<TEST_CHARSET_COUNT;++i) {
    it("owns a bounded selected converter for explicit charset case=%u",i) {
        const test_charset_case *sample=&test_charsets[i];
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(font_charset_open(allocator,vstr_from_cstr(sample->registry),vstr_from_cstr(sample->encoding),&charset),CLEARTTY_OK);
        allocator=(stl_allocator){0}; check_null(allocator.allocate);
        bool unicode=strcmp(sample->registry,"ISO10646")==0;
        check_equal(memory.calls,unicode?(size_t)0u:(size_t)1u);
        check_equal(memory.live,unicode?(size_t)0u:(size_t)1u);
        check_true(memory.used<=1024u);
        uint32_t scalar=UINT32_MAX;
        check_equal(font_charset_scalar(&charset,sample->raw,&scalar),CLEARTTY_OK); check_equal(scalar,sample->scalar);
        size_t calls=memory.calls; font_charset_close(&charset);
        check_null(charset.decoder); check_null(charset.allocator.allocate); check_equal(charset.id,0u);
        check_equal(memory.calls,calls); check_equal(memory.used,(size_t)0u);
    }
    }
    for (unsigned i=0u;i<TEST_FNT_CHARSET_COUNT;++i) {
    it("retires the temporary decoder before publishing FNT byte table case=%u",i) {
        const test_fnt_charset_case *sample=&test_fnt_charsets[i];
        check_equal(font_charset_open_fnt(allocation_probe_allocator(&memory),sample->id,&charset),CLEARTTY_OK);
        check_equal(memory.calls,(size_t)1u); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        check_true(memory.peak>0u && memory.peak<=1024u); check_null(charset.decoder); check_null(charset.allocator.allocate);
        memory=(allocation_probe){.limit=0u,.failure=STL_CAPACITY_EXCEEDED};
        uint32_t scalar=UINT32_MAX;
        check_equal(font_charset_scalar(&charset,sample->probe,&scalar),CLEARTTY_OK); check_equal(scalar,sample->scalar);
        check_equal(memory.calls,(size_t)0u);
    }
    }
    for (unsigned fnt=0u;fnt<2u;++fnt) {
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("preserves outputs on decoder refusal fnt=%u capacity=%u",fnt,capacity) {
        memory.fail_at=1u; memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        charset.id=91u; charset.bytes[2]=UINT32_MAX;
        stl_allocator allocator=allocation_probe_allocator(&memory);
        cleartty_status status=fnt!=0u?font_charset_open_fnt(allocator,0u,&charset):
            font_charset_open(allocator,vstr_from_cstr("GBK"),vstr_from_cstr("0"),&charset);
        check_equal(status,capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_equal(charset.id,91u); check_equal(charset.bytes[2],UINT32_MAX); check_null(charset.decoder);
        check_equal(memory.calls,(size_t)1u); check_equal(memory.used,(size_t)0u);
    }
    }
    it("admits exact descriptor storage and refuses one byte less fnt=%u",fnt) {
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(fnt!=0u?font_charset_open_fnt(allocator,0u,&charset):
            font_charset_open(allocator,vstr_from_cstr("GBK"),vstr_from_cstr("0"),&charset),CLEARTTY_OK);
        size_t extent=memory.peak; font_charset_close(&charset); check_equal(memory.used,(size_t)0u);
        memory=(allocation_probe){.limit=extent,.failure=STL_OUT_OF_MEMORY};
        check_equal(fnt!=0u?font_charset_open_fnt(allocator,0u,&charset):
            font_charset_open(allocator,vstr_from_cstr("GBK"),vstr_from_cstr("0"),&charset),CLEARTTY_OK);
        check_equal(memory.peak,extent); font_charset_close(&charset); check_equal(memory.used,(size_t)0u);
        memory=(allocation_probe){.limit=extent-1u,.failure=STL_OUT_OF_MEMORY};
        charset.id=91u;
        check_equal(fnt!=0u?font_charset_open_fnt(allocator,0u,&charset):
            font_charset_open(allocator,vstr_from_cstr("GBK"),vstr_from_cstr("0"),&charset),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(charset.id,91u); check_null(charset.decoder); check_equal(memory.used,(size_t)0u);
    }
    }
    it("requires an explicit complete allocator before Unicode or byte-map admission") {
        stl_allocator absent={0},allocator=allocation_probe_allocator(&memory);
        charset.id=91u;
        check_equal(font_charset_open(absent,vstr_from_cstr("ISO10646"),vstr_from_cstr("1"),&charset),CLEARTTY_INVALID_ARGUMENT);
        check_equal(font_charset_open_fnt(absent,0u,&charset),CLEARTTY_INVALID_ARGUMENT);
        check_equal(font_charset_open(allocator,vstr_from_cstr("GBK"),vstr_from_cstr("0"),NULL),CLEARTTY_INVALID_ARGUMENT);
        check_equal(font_charset_open_fnt(allocator,0u,NULL),CLEARTTY_INVALID_ARGUMENT);
        allocator.deallocate=NULL;
        check_equal(font_charset_open(allocator,vstr_from_cstr("GBK"),vstr_from_cstr("0"),&charset),CLEARTTY_INVALID_ARGUMENT);
        check_equal(charset.id,91u); check_equal(memory.calls,(size_t)0u);
    }
}
