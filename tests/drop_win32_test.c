#include "../src/platform/win32/drop_win32.h"
#include "drop_native_fixture.h"
#include "allocation_fixture.h"
#include <tinytest.h>
#include <limits.h>

suite("native Unicode file-drop ownership") {
    static HDROP drop;
    static cleartty_owned_bytes text;
    static allocation_probe memory;
    before_each() { memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}; }
    after_each() {
        cleartty_owned_bytes_destroy(&text);
        if (drop!=NULL) DragFinish(drop); drop=NULL;
        check_equal(memory.live,(size_t)0u); check_equal(memory.used,(size_t)0u);
    }
    it("copies native Unicode paths while leaving HDROP owned by the caller") {
        const wchar_t *paths[]={L"C:\\a b\\\x4e2d\xd83d\xde00.png",L"\\\\server\\share\\x.txt"};
        drop=drop_fixture_make(paths,2u); check_not_null(drop);
        check_equal(win32_drop_text(allocation_probe_allocator(&memory),drop,CLEARTTY_DROP_POWERSHELL,&text),CLEARTTY_OK);
        check_equal(text.bytes.data,"'C:\\a b\\\xe4\xb8\xad\xf0\x9f\x98\x80.png' '\\\\server\\share\\x.txt'");
        check_equal(DragQueryFileW(drop,UINT_MAX,NULL,0u),2u);
        check_equal(memory.calls,(size_t)5u);
    }
    it("rejects malformed UTF16 without publishing a valid prefix") {
        const wchar_t *paths[]={L"C:\\good.txt",L"C:\\bad\xd800.txt"};
        drop=drop_fixture_make(paths,2u); check_not_null(drop);
        check_equal(win32_drop_text(allocation_probe_allocator(&memory),drop,CLEARTTY_DROP_RAW,&text),CLEARTTY_INVALID_DATA); check_null(text.bytes.data);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    for (size_t fail=1u;fail<=5u;++fail) {
    it("cleans every native/path/result allocation refusal point=%zu capacity=%u",fail,capacity) {
        const wchar_t *paths[]={L"C:\\one.txt",L"C:\\two.txt"};
        drop=drop_fixture_make(paths,2u); check_not_null(drop); memory.fail_at=fail; memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(win32_drop_text(allocation_probe_allocator(&memory),drop,CLEARTTY_DROP_RAW,&text),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY); check_null(text.bytes.data);
        check_equal(memory.calls,fail);
    }
    }
    }
    for (unsigned short_limit=0u;short_limit<2u;++short_limit) {
    it("admits the exact native scratch path and final quoted overlap peak short=%u",short_limit) {
        const wchar_t *paths[]={L"C:\\one.txt",L"C:\\中 two.txt"};
        drop=drop_fixture_make(paths,2u); check_not_null(drop);
        check_equal(win32_drop_text(allocation_probe_allocator(&memory),drop,CLEARTTY_DROP_POWERSHELL,&text),CLEARTTY_OK);
        size_t peak=memory.peak,extent=text.bytes.len+1u;
        check_equal(memory.calls,(size_t)5u); check_equal(memory.used,extent); check_greater(peak,extent);
        cleartty_owned_bytes_destroy(&text); memory.calls=memory.peak=0u; memory.limit=peak-short_limit;
        check_equal(win32_drop_text(allocation_probe_allocator(&memory),drop,CLEARTTY_DROP_POWERSHELL,&text),short_limit!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OK);
        if (short_limit==0u) { check_equal(memory.peak,peak); check_equal(memory.used,extent); }
        else check_null(text.bytes.data);
        check_equal(DragQueryFileW(drop,UINT_MAX,NULL,0u),2u);
    }
    }
    it("keeps selected UTF8 independent after the message owner finishes HDROP") {
        const wchar_t *paths[]={L"C:\\中.txt"}; drop=drop_fixture_make(paths,1u); check_not_null(drop);
        check_equal(win32_drop_text(allocation_probe_allocator(&memory),drop,CLEARTTY_DROP_RAW,&text),CLEARTTY_OK);
        DragFinish(drop); drop=NULL;
        check_equal(text.bytes.data,"C:\\中.txt"); check_equal(memory.used,text.bytes.len+1u);
    }
    it("rejects occupied output before reading the native handle") {
        check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&memory),vstr_from_cstr("kept"),4u,&text),CLEARTTY_OK);
        const char *identity=text.bytes.data;
        check_equal(win32_drop_text(allocation_probe_allocator(&memory),(HDROP)(ULONG_PTR)1u,CLEARTTY_DROP_RAW,&text),CLEARTTY_INVALID_STATE);
        check_true(text.bytes.data==identity); check_equal(memory.calls,(size_t)1u);
    }
    it("rejects native count overflow before any allocation") {
        const wchar_t *paths[CLEARTTY_DROP_MAX_FILES+1u];
        for (size_t i=0u;i<CLEARTTY_DROP_MAX_FILES+1u;++i) paths[i]=L"C:\\x";
        drop=drop_fixture_make(paths,CLEARTTY_DROP_MAX_FILES+1u); check_not_null(drop);
        check_equal(win32_drop_text(allocation_probe_allocator(&memory),drop,CLEARTTY_DROP_RAW,&text),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(text.bytes.data); check_equal(memory.calls,(size_t)0u);
    }
    it("rejects non-Unicode and out-of-bounds native headers") {
        const wchar_t *paths[]={L"C:\\x"}; drop=drop_fixture_make(paths,1u); check_not_null(drop);
        DROPFILES *files=GlobalLock((HGLOBAL)drop); check_not_null(files); files->fWide=FALSE; (void)GlobalUnlock((HGLOBAL)drop);
        check_equal(win32_drop_text(allocation_probe_allocator(&memory),drop,CLEARTTY_DROP_RAW,&text),CLEARTTY_INVALID_DATA);
        files=GlobalLock((HGLOBAL)drop); check_not_null(files); files->fWide=TRUE; files->pFiles=UINT_MAX; (void)GlobalUnlock((HGLOBAL)drop);
        check_equal(win32_drop_text(allocation_probe_allocator(&memory),drop,CLEARTTY_DROP_RAW,&text),CLEARTTY_INVALID_DATA); check_null(text.bytes.data);
    }
    it("roundtrips empty Unicode embedded quotes and trailing slashes through the Windows argv parser") {
        const vstr values[]={vstr_from_cstr("program"),vstr_from_buf(NULL,0u),vstr_from_cstr("a\"b\\"),
            vstr_from_cstr("\xe4\xb8\xad\xf0\x9f\x98\x80"),vstr_from_cstr("C:\\")};
        check_equal(cleartty_windows_arguments_format(allocation_probe_allocator(&memory),values,5u,CLEARTTY_DROP_MAX_BYTES,&text),CLEARTTY_OK);
        wchar_t command[256];
        check_greater(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.bytes.data,-1,command,256),0);
        int count=0; wchar_t **argv=CommandLineToArgvW(command,&count); check_not_null(argv);
        bool matches=count==5 && wcscmp(argv[0],L"program")==0 && wcscmp(argv[1],L"")==0 &&
            wcscmp(argv[2],L"a\"b\\")==0 && wcscmp(argv[3],L"\x4e2d\xd83d\xde00")==0 && wcscmp(argv[4],L"C:\\")==0;
        check_true(LocalFree(argv)==NULL); check_true(matches); check_equal(memory.calls,(size_t)1u);
    }
    it("roundtrips Windows argv including a root and a trailing directory separator") {
        const vstr paths[]={vstr_from_cstr("C:\\"),vstr_from_cstr("C:\\a b\\")};
        check_equal(cleartty_drop_format(allocation_probe_allocator(&memory),CLEARTTY_DROP_CMD,paths,2u,&text),CLEARTTY_OK);
        wchar_t arguments[128]; int converted=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.bytes.data,-1,arguments,128);
        check_true(converted>0);
        wchar_t command[160]=L"program "; memcpy(command+8u,arguments,(size_t)converted*sizeof(wchar_t));
        int count=0; wchar_t **argv=CommandLineToArgvW(command,&count); check_not_null(argv);
        bool matches=count==3 && wcscmp(argv[1],L"C:\\")==0 && wcscmp(argv[2],L"C:\\a b\\")==0;
        check_true(LocalFree(argv)==NULL); check_true(matches);
    }
}
