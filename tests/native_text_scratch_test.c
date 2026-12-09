#include "../src/apprt/win32/text_scratch_win32.h"
#include "allocation_fixture.h"
#include <tinytest.h>
#include <wchar.h>
#include <core/fmt.h>

typedef struct native_text_fixture {
    allocation_probe memory;
    wchar_t input[WIN32_IME_RESULT_MAX_BYTES/sizeof(wchar_t)];
    LONG queried, copied;
    unsigned acquired, reads, released, shown;
    bool context, release_ok, callback_valid;
    int show_result;
    size_t read_charge, show_charge, expected_release_bytes;
    const wchar_t *expected;
} native_text_fixture;
static native_text_fixture fixture;
static HIMC native_text_context(void) { return (HIMC)(void *)&fixture; }
static HWND native_text_window(void) { return (HWND)(void *)&fixture.input; }
static HIMC WINAPI native_text_acquire(HWND window) {
    ++fixture.acquired;
    fixture.callback_valid=fixture.callback_valid && window==native_text_window();
    return fixture.context?native_text_context():NULL;
}
static LONG WINAPI native_text_read(HIMC context,DWORD kind,LPVOID data,DWORD bytes) {
    ++fixture.reads;
    fixture.callback_valid=fixture.callback_valid && context==native_text_context() && kind==GCS_RESULTSTR;
    if (data==NULL) { fixture.callback_valid=fixture.callback_valid && bytes==0u; return fixture.queried; }
    fixture.read_charge=fixture.memory.used;
    fixture.callback_valid=fixture.callback_valid && bytes==(DWORD)fixture.queried && bytes<=sizeof(fixture.input);
    if (fixture.copied==fixture.queried) memcpy(data,fixture.input,bytes);
    return fixture.copied;
}
static BOOL WINAPI native_text_release(HWND window,HIMC context) {
    ++fixture.released;
    fixture.callback_valid=fixture.callback_valid && window==native_text_window() &&
        context==native_text_context() && fixture.memory.used==fixture.expected_release_bytes &&
        fixture.memory.live==(fixture.expected_release_bytes!=0u?1u:0u);
    return fixture.release_ok?TRUE:FALSE;
}
static int WINAPI native_text_show(HWND window,LPCWSTR text,LPCWSTR title,UINT flags) {
    ++fixture.shown; fixture.show_charge=fixture.memory.used;
    fixture.callback_valid=fixture.callback_valid && window==native_text_window() &&
        wcscmp(text,fixture.expected)==0 && wcscmp(title,L"diagnostic")==0 && flags==(MB_OK|MB_ICONERROR);
    return fixture.show_result;
}
static const win32_ime_result_api native_text_api={native_text_acquire,native_text_read,native_text_release};

suite("native IME and diagnostic scratch") {
    static cleartty_owned_bytes text;
    before_each() {
        fixture=(native_text_fixture){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY},
            .input={0x4e2du,0xd83du,0xde00u,'Z'},.queried=8,.copied=8,
            .context=true,.release_ok=true,.callback_valid=true,.show_result=IDOK,
            .expected=L"\x4e2d\xd83d\xde00Z"};
    }
    after_each() {
        cleartty_owned_bytes_destroy(&text);
        check_true(fixture.callback_valid); check_equal(fixture.memory.live,(size_t)0u);
        check_equal(fixture.memory.used,(size_t)0u);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates selected native argv conversion refusal capacity=%u",capacity) {
        fixture.memory.fail_at=1u; fixture.memory.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(win32_text_utf8(allocation_probe_allocator(&fixture.memory),L"\x4e2d\xd83d\xde00",7u,&text),capacity?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_true(owned_bytes_empty(&text)); check_equal(fixture.memory.calls,(size_t)1u);
    }
    }
    for (unsigned fits=0u;fits<2u;++fits) {
    it("charges native argv UTF8 including its terminator at the exact bound fits=%u",fits) {
        fixture.memory.limit=fits?8u:7u; stl_allocator allocator=allocation_probe_allocator(&fixture.memory);
        wchar_t argument[]={0x4e2du,0xd83du,0xde00u,0u};
        check_equal(win32_text_utf8(allocator,argument,7u,&text),fits?CLEARTTY_OK:CLEARTTY_CAPACITY_EXCEEDED);
        if (fits) {
            allocator=(stl_allocator){0}; argument[0]=L'x'; check_null(allocator.allocate);
            check_equal(text.bytes.data,"\xe4\xb8\xad\xf0\x9f\x98\x80"); check_equal(text.bytes.len,(size_t)7u);
            check_equal(fixture.memory.used,(size_t)8u); check_true(text.allocator.context==&fixture.memory);
            check_true(text.allocator.allocate==allocation_probe_allocate);
        } else check_true(owned_bytes_empty(&text));
    }
    }
    it("admits an explicit empty native string with a single selected terminator") {
        check_equal(win32_text_utf8(allocation_probe_allocator(&fixture.memory),L"",0u,&text),CLEARTTY_OK);
        check_equal(text.bytes.len,(size_t)0u); check_equal(text.bytes.data[0],'\0'); check_equal(fixture.memory.used,(size_t)1u);
    }
    it("rejects malformed oversized and occupied native conversions before allocation") {
        stl_allocator absent={0},allocator=allocation_probe_allocator(&fixture.memory);
        check_equal(win32_text_utf8(absent,L"x",1u,&text),CLEARTTY_INVALID_ARGUMENT);
        check_equal(win32_text_utf8(allocator,NULL,1u,&text),CLEARTTY_INVALID_ARGUMENT);
        check_equal(win32_text_utf8(allocator,L"x",1u,NULL),CLEARTTY_INVALID_ARGUMENT);
        check_equal(win32_text_utf8(allocator,L"\xd800",3u,&text),CLEARTTY_INVALID_DATA);
        check_equal(win32_text_utf8(allocator,L"\x4e2d",2u,&text),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(fixture.memory.calls,(size_t)0u);
        check_equal(win32_text_utf8(allocator,L"kept",4u,&text),CLEARTTY_OK);
        const char *identity=text.bytes.data;
        check_equal(win32_text_utf8(allocator,L"new",3u,&text),CLEARTTY_INVALID_STATE);
        check_true(text.bytes.data==identity); check_equal(fixture.memory.calls,(size_t)1u);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates fixed formatted storage refusal capacity=%u",capacity) {
        const vstr fields[]={vstr_from_cstr("中"),vstr_from_cstr("label")};
        fixture.memory.fail_at=1u; fixture.memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(win32_text_allocate(allocation_probe_allocator(&fixture.memory),3u,fields,2u,100u,&text),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_null(text.bytes.data); check_equal(fixture.memory.calls,(size_t)1u);
    }
    }
    for (unsigned short_limit=0u;short_limit<2u;++short_limit) {
    it("admits exact fmt field literal and terminator bytes short=%u",short_limit) {
        const vstr fields[]={vstr_from_cstr("中"),vstr_from_cstr("label")}; fixture.memory.limit=12u-short_limit;
        check_equal(win32_text_allocate(allocation_probe_allocator(&fixture.memory),3u,fields,2u,100u,&text),short_limit!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OK);
        if (short_limit==0u) {
            int written=fmt((char *)text.bytes.data,text.bytes.len+1u,"{} ({})",fields[0],fields[1]);
            check_equal(win32_text_complete(&text,written),CLEARTTY_OK); check_equal(text.bytes.data,"中 (label)");
            check_equal(fixture.memory.used,(size_t)12u); check_equal(fixture.memory.calls,(size_t)1u);
        } else check_null(text.bytes.data);
    }
    }
    it("checks invalid views arithmetic return-domain and occupied output before allocation") {
        stl_allocator absent={0}; vstr field={.data=NULL,.len=1u};
        check_equal(win32_text_allocate(absent,0u,&field,1u,100u,&text),CLEARTTY_INVALID_ARGUMENT);
        check_equal(win32_text_allocate(allocation_probe_allocator(&fixture.memory),0u,&field,1u,100u,&text),CLEARTTY_INVALID_ARGUMENT);
        field=vstr_from_cstr("xx");
        check_equal(win32_text_allocate(allocation_probe_allocator(&fixture.memory),SIZE_MAX,&field,1u,SIZE_MAX,&text),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(win32_text_allocate(allocation_probe_allocator(&fixture.memory),(size_t)INT_MAX-1u,&field,1u,SIZE_MAX,&text),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(fixture.memory.calls,(size_t)0u);
        check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&fixture.memory),vstr_from_cstr("kept"),4u,&text),CLEARTTY_OK);
        const char *identity=text.bytes.data;
        check_equal(win32_text_allocate(allocation_probe_allocator(&fixture.memory),0u,&field,1u,100u,&text),CLEARTTY_INVALID_STATE);
        check_true(text.bytes.data==identity); check_equal(fixture.memory.calls,(size_t)1u);
    }
    for (unsigned negative=0u;negative<2u;++negative) {
    it("discards unpublished text when formatter length violates its fixed schema negative=%u",negative) {
        const vstr field=vstr_from_cstr("AB");
        check_equal(win32_text_allocate(allocation_probe_allocator(&fixture.memory),0u,&field,1u,2u,&text),CLEARTTY_OK);
        check_equal(win32_text_complete(&text,negative!=0u?-1:1),CLEARTTY_INVALID_STATE);
        check_null(text.bytes.data); check_equal(fixture.memory.used,(size_t)0u);
    }
    }
    it("preserves the existing formatter's distinct null-view representation") {
        const vstr field={0};
        check_equal(win32_text_allocate(allocation_probe_allocator(&fixture.memory),0u,&field,1u,6u,&text),CLEARTTY_OK);
        int written=fmt((char *)text.bytes.data,text.bytes.len+1u,"{}",field);
        check_equal(win32_text_complete(&text,written),CLEARTTY_OK); check_equal(text.bytes.data,"(null)");
        check_equal(fixture.memory.used,(size_t)7u);
    }
    it("owns an empty fixed text while preserving its single terminating byte") {
        const vstr field=vstr_from_cstr("");
        check_equal(win32_text_allocate(allocation_probe_allocator(&fixture.memory),0u,&field,1u,0u,&text),CLEARTTY_OK);
        check_equal(win32_text_complete(&text,0),CLEARTTY_OK); check_not_null(text.bytes.data);
        check_equal(text.bytes.len,(size_t)0u); check_equal(text.bytes.data[0],'\0'); check_equal(fixture.memory.used,(size_t)1u);
    }
    it("charges formatted UTF8 and native UTF16 together through the display callback") {
        const vstr fields[]={vstr_from_cstr("\xe4\xb8\xad\xf0\x9f\x98\x80"),vstr_from_cstr("Z")};
        check_equal(win32_text_allocate(allocation_probe_allocator(&fixture.memory),0u,fields,2u,8u,&text),CLEARTTY_OK);
        int written=fmt((char *)text.bytes.data,text.bytes.len+1u,"{}{}",fields[0],fields[1]);
        check_equal(win32_text_complete(&text,written),CLEARTTY_OK);
        check_equal(win32_message_text(allocation_probe_allocator(&fixture.memory),native_text_window(),text.bytes,
            L"diagnostic",MB_OK|MB_ICONERROR,native_text_show),CLEARTTY_OK);
        check_equal(fixture.show_charge,(size_t)19u); check_equal(fixture.memory.peak,(size_t)19u);
        check_equal(fixture.memory.used,(size_t)9u);
    }
    it("charges exact IMM bytes and retires the native borrow before publishing independent UTF8") {
        fixture.expected_release_bytes=9u;
        check_equal(win32_ime_result_read(allocation_probe_allocator(&fixture.memory),&native_text_api,native_text_window(),&text),CLEARTTY_OK);
        check_equal(text.bytes.data,"\xe4\xb8\xad\xf0\x9f\x98\x80Z");
        check_equal(fixture.memory.calls,(size_t)2u); check_equal(fixture.memory.peak,(size_t)17u);
        check_equal(fixture.read_charge,(size_t)8u); check_equal(fixture.acquired,1u);
        check_equal(fixture.reads,2u); check_equal(fixture.released,1u);
        fixture.input[0]=L'x'; check_equal(text.bytes.len,(size_t)8u); check_true((unsigned char)text.bytes.data[0]==0xe4u);
    }
    it("releases an empty result without allocating or manufacturing a text packet") {
        fixture.queried=0;
        check_equal(win32_ime_result_read(allocation_probe_allocator(&fixture.memory),&native_text_api,native_text_window(),&text),CLEARTTY_OK);
        check_null(text.bytes.data); check_equal(fixture.memory.calls,(size_t)0u);
        check_equal(fixture.reads,1u); check_equal(fixture.released,1u);
    }
    it("rejects missing allocator provider callbacks and output before acquiring an IME context") {
        stl_allocator allocator=allocation_probe_allocator(&fixture.memory),absent={0};
        check_equal(win32_ime_result_read(absent,&native_text_api,native_text_window(),&text),CLEARTTY_INVALID_ARGUMENT);
        check_equal(win32_ime_result_read(allocator,NULL,native_text_window(),&text),CLEARTTY_INVALID_ARGUMENT);
        check_equal(win32_ime_result_read(allocator,&native_text_api,native_text_window(),NULL),CLEARTTY_INVALID_ARGUMENT);
        win32_ime_result_api incomplete=native_text_api; incomplete.acquire=NULL;
        check_equal(win32_ime_result_read(allocator,&incomplete,native_text_window(),&text),CLEARTTY_INVALID_ARGUMENT);
        incomplete=native_text_api; incomplete.read=NULL;
        check_equal(win32_ime_result_read(allocator,&incomplete,native_text_window(),&text),CLEARTTY_INVALID_ARGUMENT);
        incomplete=native_text_api; incomplete.release=NULL;
        check_equal(win32_ime_result_read(allocator,&incomplete,native_text_window(),&text),CLEARTTY_INVALID_ARGUMENT);
        check_equal(fixture.acquired,0u); check_equal(fixture.memory.calls,(size_t)0u);
    }
    it("rejects an occupied selected output before acquiring native context") {
        check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&fixture.memory),vstr_from_cstr("previous"),8u,&text),CLEARTTY_OK);
        const char *previous=text.bytes.data;
        check_equal(win32_ime_result_read(allocation_probe_allocator(&fixture.memory),&native_text_api,native_text_window(),&text),CLEARTTY_INVALID_STATE);
        check_true(text.bytes.data==previous); check_equal(text.bytes.data,"previous"); check_equal(fixture.acquired,0u);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("releases native scratch when decoded UTF8 admission refuses capacity=%u",capacity) {
        fixture.memory.fail_at=2u; fixture.memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        fixture.release_ok=false;
        check_equal(win32_ime_result_read(allocation_probe_allocator(&fixture.memory),&native_text_api,native_text_window(),&text),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_equal(fixture.memory.calls,(size_t)2u); check_equal(fixture.memory.used,(size_t)0u);
        check_equal(fixture.released,1u); check_null(text.bytes.data);
    }
    }
    it("returns missing context without attempting a read or a release") {
        fixture.context=false;
        check_equal(win32_ime_result_read(allocation_probe_allocator(&fixture.memory),&native_text_api,native_text_window(),&text),CLEARTTY_DEPENDENCY_ERROR);
        check_null(text.bytes.data); check_equal(fixture.reads,0u); check_equal(fixture.released,0u);
    }
    const LONG bad_lengths[]={-1,3,WIN32_IME_RESULT_MAX_BYTES+2};
    for (size_t i=0u;i<3u;++i) {
    it("rejects native result extent %ld before storage admission",(long)bad_lengths[i]) {
        fixture.queried=bad_lengths[i];
        check_equal(win32_ime_result_read(allocation_probe_allocator(&fixture.memory),&native_text_api,native_text_window(),&text),
            i==2u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_DEPENDENCY_ERROR);
        check_equal(fixture.memory.calls,(size_t)0u); check_equal(fixture.released,1u); check_null(text.bytes.data);
    }
    }
    for (unsigned failed_read=0u;failed_read<2u;++failed_read) {
    it("rejects changed or failed IMM copy=%u and releases exact scratch",failed_read) {
        fixture.copied=failed_read!=0u?-1:6;
        check_equal(win32_ime_result_read(allocation_probe_allocator(&fixture.memory),&native_text_api,native_text_window(),&text),CLEARTTY_DEPENDENCY_ERROR);
        check_null(text.bytes.data); check_equal(fixture.read_charge,(size_t)8u); check_equal(fixture.released,1u);
    }
    }
    it("preserves malformed UTF16 failure even if context release also fails") {
        fixture.input[2]='x'; fixture.release_ok=false;
        
        check_equal(win32_ime_result_read(allocation_probe_allocator(&fixture.memory),&native_text_api,native_text_window(),&text),CLEARTTY_INVALID_DATA);
        check_null(text.bytes.data); check_equal(fixture.released,1u);
    }
    it("does not publish a decoded packet when context release fails") {
        fixture.release_ok=false; fixture.expected_release_bytes=9u;
        check_equal(win32_ime_result_read(allocation_probe_allocator(&fixture.memory),&native_text_api,native_text_window(),&text),CLEARTTY_DEPENDENCY_ERROR);
        check_null(text.bytes.data); check_equal(fixture.released,1u);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("preserves IME allocation refusal=%u over a subsequent release failure",capacity) {
        fixture.memory.fail_at=1u; fixture.memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        fixture.release_ok=false; 
        check_equal(win32_ime_result_read(allocation_probe_allocator(&fixture.memory),&native_text_api,native_text_window(),&text),
            capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_null(text.bytes.data); check_equal(fixture.memory.calls,(size_t)1u);
        check_equal(fixture.reads,1u); check_equal(fixture.released,1u);
    }
    }
    for (unsigned short_limit=0u;short_limit<2u;++short_limit) {
    it("admits the full32768-byte IME boundary only with its exact available storage short=%u",short_limit) {
        fixture.queried=WIN32_IME_RESULT_MAX_BYTES; fixture.copied=fixture.queried;
        for (size_t i=0u;i<sizeof(fixture.input)/sizeof(fixture.input[0]);++i) fixture.input[i]='a';
        fixture.memory.limit=(size_t)fixture.queried+sizeof(fixture.input)/sizeof(wchar_t)+1u-short_limit;
        fixture.expected_release_bytes=short_limit==0u?sizeof(fixture.input)/sizeof(wchar_t)+1u:0u;
        check_equal(win32_ime_result_read(allocation_probe_allocator(&fixture.memory),&native_text_api,native_text_window(),&text),
            short_limit!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OK);
        if (short_limit==0u) { check_equal(text.bytes.len,sizeof(fixture.input)/sizeof(wchar_t)); check_equal(fixture.memory.peak,(size_t)fixture.queried+sizeof(fixture.input)/sizeof(wchar_t)+1u); }
        else { check_null(text.bytes.data); check_equal(fixture.reads,2u); }
        check_equal(fixture.released,1u);
    }
    }
    it("charges terminated UTF16 through the complete diagnostic callback borrow") {
        fixture.memory.limit=10u;
        check_equal(win32_message_text(allocation_probe_allocator(&fixture.memory),native_text_window(),
            vstr_from_cstr("\xe4\xb8\xad\xf0\x9f\x98\x80Z"),L"diagnostic",MB_OK|MB_ICONERROR,native_text_show),CLEARTTY_OK);
        check_equal(fixture.shown,1u); check_equal(fixture.show_charge,(size_t)10u); check_equal(fixture.memory.peak,(size_t)10u);
    }
    it("passes empty diagnostic text as an allocated terminator") {
        fixture.expected=L""; vstr empty={0};
        check_equal(win32_message_text(allocation_probe_allocator(&fixture.memory),native_text_window(),empty,
            L"diagnostic",MB_OK|MB_ICONERROR,native_text_show),CLEARTTY_OK);
        check_equal(fixture.show_charge,sizeof(wchar_t)); check_equal(fixture.shown,1u);
    }
    it("rejects invalid diagnostic input and absent dependencies before allocating or displaying") {
        stl_allocator allocator=allocation_probe_allocator(&fixture.memory),absent={0}; vstr valid=vstr_from_cstr("x");
        check_equal(win32_message_text(absent,native_text_window(),valid,L"diagnostic",0u,native_text_show),CLEARTTY_INVALID_ARGUMENT);
        check_equal(win32_message_text(allocator,native_text_window(),valid,NULL,0u,native_text_show),CLEARTTY_INVALID_ARGUMENT);
        check_equal(win32_message_text(allocator,native_text_window(),valid,L"diagnostic",0u,NULL),CLEARTTY_INVALID_ARGUMENT);
        vstr invalid={NULL,1u};
        check_equal(win32_message_text(allocator,native_text_window(),invalid,L"diagnostic",0u,native_text_show),CLEARTTY_INVALID_ARGUMENT);
        invalid=vstr_from_cstr("\xff");
        check_equal(win32_message_text(allocator,native_text_window(),invalid,L"diagnostic",0u,native_text_show),CLEARTTY_INVALID_DATA);
        invalid=vstr_from_buf("x\0y",3u);
        check_equal(win32_message_text(allocator,native_text_window(),invalid,L"diagnostic",0u,native_text_show),CLEARTTY_INVALID_DATA);
        invalid=(vstr){"x",(size_t)INT_MAX+1u};
        check_equal(win32_message_text(allocator,native_text_window(),invalid,L"diagnostic",0u,native_text_show),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(fixture.memory.calls,(size_t)0u); check_equal(fixture.shown,0u);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("returns diagnostic storage refusal=%u without a native callback",capacity) {
        fixture.memory.fail_at=1u; fixture.memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(win32_message_text(allocation_probe_allocator(&fixture.memory),native_text_window(),vstr_from_cstr("x"),
            L"diagnostic",MB_OK|MB_ICONERROR,native_text_show),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_equal(fixture.memory.calls,(size_t)1u); check_equal(fixture.shown,0u);
    }
    }
    it("rejects a diagnostic extent one byte short including the terminator") {
        fixture.memory.limit=9u;
        check_equal(win32_message_text(allocation_probe_allocator(&fixture.memory),native_text_window(),
            vstr_from_cstr("\xe4\xb8\xad\xf0\x9f\x98\x80Z"),L"diagnostic",MB_OK|MB_ICONERROR,native_text_show),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(fixture.shown,0u);
    }
    it("propagates native display refusal and releases the borrowed text") {
        fixture.show_result=0;
        check_equal(win32_message_text(allocation_probe_allocator(&fixture.memory),native_text_window(),
            vstr_from_cstr("\xe4\xb8\xad\xf0\x9f\x98\x80Z"),L"diagnostic",MB_OK|MB_ICONERROR,native_text_show),CLEARTTY_DEPENDENCY_ERROR);
        check_equal(fixture.shown,1u); check_equal(fixture.show_charge,(size_t)10u);
    }
}
