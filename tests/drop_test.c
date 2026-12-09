#include <cleartty/drop.h>
#include <tinytest.h>
#include <string.h>
#include "allocation_fixture.h"

suite("explicit file-drop formatting") {
    static cleartty_owned_bytes text;
    static allocation_probe memory;
    before_each() { memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}; }
    after_each() { cleartty_owned_bytes_destroy(&text); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u); }
    it("parses only explicit styles and preserves failed output") {
        cleartty_drop_mode mode=CLEARTTY_DROP_RAW;
        check_equal(cleartty_drop_mode_parse(vstr_from_cstr("auto"),&mode),CLEARTTY_INVALID_DATA);
        check_equal(mode,CLEARTTY_DROP_RAW);
        check_equal(cleartty_drop_mode_parse(vstr_from_cstr("PowerShell"),&mode),CLEARTTY_OK);
        check_equal(mode,CLEARTTY_DROP_POWERSHELL);
        vstr empty={0}; check_equal(cleartty_drop_mode_parse(empty,&mode),CLEARTTY_OK); check_equal(mode,CLEARTTY_DROP_NONE);
    }
    it("quotes multiple Unicode paths without newline or execution") {
        const vstr paths[]={vstr_from_cstr("C:\\a b\\\xe4\xb8\xad\xf0\x9f\x98\x80.png"),vstr_from_cstr("\\\\server\\share\\x&y.txt")};
        check_equal(cleartty_drop_format(allocation_probe_allocator(&memory),CLEARTTY_DROP_CMD,paths,2u,&text),CLEARTTY_OK);
        check_equal(text.bytes.data,"\"C:\\a b\\\xe4\xb8\xad\xf0\x9f\x98\x80.png\" \"\\\\server\\share\\x&y.txt\"");
    }
    it("preserves PowerShell apostrophes smart quotes and variable syntax literally") {
        const vstr path=vstr_from_cstr("C:\\a'b\xe2\x80\x99$()!%.txt");
        check_equal(cleartty_drop_format(allocation_probe_allocator(&memory),CLEARTTY_DROP_POWERSHELL,&path,1u,&text),CLEARTTY_OK);
        check_equal(text.bytes.data,"'C:\\a''b\xe2\x80\x99\xe2\x80\x99$()!%.txt'");
    }
    it("uses POSIX single-quote escapes without rewriting Windows paths") {
        const vstr path=vstr_from_cstr("C:\\a'b.txt");
        check_equal(cleartty_drop_format(allocation_probe_allocator(&memory),CLEARTTY_DROP_POSIX,&path,1u,&text),CLEARTTY_OK);
        check_equal(text.bytes.data,"'C:\\a'\\''b.txt'");
    }
    it("raw mode explicitly leaves application path input unquoted") {
        const vstr path=vstr_from_cstr("C:\\a b.txt");
        check_equal(cleartty_drop_format(allocation_probe_allocator(&memory),CLEARTTY_DROP_RAW,&path,1u,&text),CLEARTTY_OK); check_equal(text.bytes.data,"C:\\a b.txt");
    }
    it("rejects the entire batch for expansion controls relative or malformed input") {
        const char *bad[]={"C:\\%PATH%.txt","C:\\a!b.txt","C:\\a\nwhoami","C:\\a\x1b[201~", "relative.txt", "C:\\a\"b", "C:\\\xc2\x85", "C:\\\xff"};
        for (size_t i=0u;i<sizeof(bad)/sizeof(*bad);++i) {
            const vstr paths[]={vstr_from_cstr("C:\\valid.txt"),vstr_from_cstr(bad[i])};
            check_equal(cleartty_drop_format(allocation_probe_allocator(&memory),CLEARTTY_DROP_CMD,paths,2u,&text),CLEARTTY_INVALID_DATA); check_null(text.bytes.data);
        }
        const char nul[]="C:\\bad\0tail"; const vstr path=vstr_from_buf(nul,sizeof(nul)-1u);
        check_equal(cleartty_drop_format(allocation_probe_allocator(&memory),CLEARTTY_DROP_RAW,&path,1u,&text),CLEARTTY_INVALID_DATA); check_null(text.bytes.data);
    }
    it("admits exact count and byte bounds and rejects quoting expansion atomically") {
        vstr paths[CLEARTTY_DROP_MAX_FILES+1u];
        for (size_t i=0u;i<CLEARTTY_DROP_MAX_FILES+1u;++i) paths[i]=vstr_from_cstr("C:\\x");
        check_equal(cleartty_drop_format(allocation_probe_allocator(&memory),CLEARTTY_DROP_RAW,paths,CLEARTTY_DROP_MAX_FILES,&text),CLEARTTY_OK);
        cleartty_owned_bytes_destroy(&text);
        check_equal(cleartty_drop_format(allocation_probe_allocator(&memory),CLEARTTY_DROP_RAW,paths,CLEARTTY_DROP_MAX_FILES+1u,&text),CLEARTTY_CAPACITY_EXCEEDED); check_null(text.bytes.data);
        static char source[CLEARTTY_DROP_MAX_BYTES+1u];
        memset(source,'x',sizeof(source)); memcpy(source,"C:\\",3u);
        vstr large=vstr_from_buf(source,CLEARTTY_DROP_MAX_BYTES);
        check_equal(cleartty_drop_format(allocation_probe_allocator(&memory),CLEARTTY_DROP_RAW,&large,1u,&text),CLEARTTY_OK); check_equal(text.bytes.len,(size_t)CLEARTTY_DROP_MAX_BYTES);
        cleartty_owned_bytes_destroy(&text);
        check_equal(cleartty_drop_format(allocation_probe_allocator(&memory),CLEARTTY_DROP_CMD,&large,1u,&text),CLEARTTY_CAPACITY_EXCEEDED); check_null(text.bytes.data);
        large.len++; check_equal(cleartty_drop_format(allocation_probe_allocator(&memory),CLEARTTY_DROP_RAW,&large,1u,&text),CLEARTTY_CAPACITY_EXCEEDED); check_null(text.bytes.data);
    }
    for (unsigned mode=CLEARTTY_DROP_CMD;mode<=CLEARTTY_DROP_RAW;++mode) {
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("rejects the sole complete batch allocation without publishing a prefix mode=%u capacity=%u",mode,capacity) {
        const vstr path=vstr_from_cstr("C:/a'b 中.txt");
        memory.fail_at=1u; memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(cleartty_drop_format(allocation_probe_allocator(&memory),(cleartty_drop_mode)mode,&path,1u,&text),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_null(text.bytes.data); check_equal(memory.calls,(size_t)1u); check_equal(memory.used,(size_t)0u);
    }
    }
    for (unsigned short_limit=0u;short_limit<2u;++short_limit) {
    it("admits exact immutable quoted storage including NUL mode=%u short=%u",mode,short_limit) {
        char source[]="C:/a'b 中.txt"; const vstr path=vstr_from_cstr(source);
        check_equal(cleartty_drop_format(allocation_probe_allocator(&memory),(cleartty_drop_mode)mode,&path,1u,&text),CLEARTTY_OK);
        size_t extent=text.bytes.len+1u; check_equal(memory.calls,(size_t)1u); check_equal(memory.used,extent);
        cleartty_owned_bytes_destroy(&text); memory.limit=extent-short_limit; memory.calls=memory.peak=0u;
        check_equal(cleartty_drop_format(allocation_probe_allocator(&memory),(cleartty_drop_mode)mode,&path,1u,&text),short_limit!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OK);
        if (short_limit==0u) {
            check_equal(memory.peak,extent); check_equal(memory.used,extent); check_true(text.allocator.context==&memory);
            source[3]='x'; check_true(text.bytes.data[0]!='\0'); check_true(strstr(text.bytes.data,"a")!=NULL);
        } else check_null(text.bytes.data);
    }
    }
    }
    it("formats an empty argv value without conflating it with an absent argument") {
        const vstr values[]={vstr_from_cstr("A"),vstr_from_buf(NULL,0u),vstr_from_cstr("B")};
        check_equal(cleartty_windows_arguments_format(allocation_probe_allocator(&memory),values,3u,10u,&text),CLEARTTY_OK);
        check_equal(text.bytes.data,"\"A\" \"\" \"B\""); check_equal(text.bytes.len,(size_t)10u);
        check_equal(memory.used,(size_t)11u); check_equal(memory.calls,(size_t)1u);
    }
    it("rejects missing allocator occupied output and bad final argv without allocation") {
        stl_allocator absent={0}; const vstr values[]={vstr_from_cstr("A"),vstr_from_cstr("\xff")};
        check_equal(cleartty_windows_arguments_format(absent,values,1u,20u,&text),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_windows_arguments_format(allocation_probe_allocator(&memory),values,2u,20u,&text),CLEARTTY_INVALID_DATA);
        check_equal(memory.calls,(size_t)0u);
        check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&memory),vstr_from_cstr("kept"),4u,&text),CLEARTTY_OK);
        const char *identity=text.bytes.data;
        check_equal(cleartty_windows_arguments_format(allocation_probe_allocator(&memory),values,1u,20u,&text),CLEARTTY_INVALID_STATE);
        check_true(text.bytes.data==identity); check_equal(memory.calls,(size_t)1u);
    }
    it("quotes trailing backslashes and embedded double quotes for direct argv") {
        vstr value=vstr_from_cstr("C:\\a\\");
        
        check_equal(cleartty_windows_arguments_format(allocation_probe_allocator(&memory),&value,1u,100u,&text),CLEARTTY_OK);
        check_equal(text.bytes.data,"\"C:\\a\\\\\"");
        cleartty_owned_bytes_destroy(&text); value=vstr_from_cstr("a\\\"b");
        check_equal(cleartty_windows_arguments_format(allocation_probe_allocator(&memory),&value,1u,100u,&text),CLEARTTY_OK);
        check_equal(text.bytes.data,"\"a\\\\\\\"b\"");
    }
}
