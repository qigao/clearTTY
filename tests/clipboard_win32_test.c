#include "../src/apprt/win32/clipboard_win32.h"
#include "../src/common/owned_bytes_internal.h"
#include "allocation_fixture.h"
#include <tinytest.h>
#include <wchar.h>

enum { FAIL_ALLOC=1u,FAIL_LOCK=2u,FAIL_UNLOCK=4u,FAIL_OPEN=8u,FAIL_CLOSE=16u,
    FAIL_EMPTY=32u,FAIL_GET=64u,FAIL_SET=128u,FAIL_FREE=256u };
typedef struct clipboard_fixture {
    win32_clipboard owner;
    cleartty_owned_bytes text;
    allocation_probe memory;
    HGLOBAL source,published,locked;
    unsigned faults,allocations,frees,locks,unlocks,opens,closes,empties,gets,sets,claims,releases;
    size_t used,peak,limit,source_bytes,reported_size;
    cleartty_status claim_status,reentered;
    const wchar_t *expected;
    bool opened,available,valid,reenter,unlock_nonzero;
} clipboard_fixture;
static clipboard_fixture f;
static const win32_clipboard_api *clipboard_fixture_api(void);
static cleartty_status clipboard_claim(void *context,size_t bytes) {
    clipboard_fixture *item=context; ++item->claims;
    item->valid=item->valid && item==&f && item->owner.busy;
    if (item->claim_status!=CLEARTTY_OK) return item->claim_status;
    if (bytes>item->limit-item->used) return CLEARTTY_CAPACITY_EXCEEDED;
    item->used+=bytes; if (item->used>item->peak) item->peak=item->used; return CLEARTTY_OK;
}
static void clipboard_uncharge(void *context,size_t bytes) {
    clipboard_fixture *item=context; ++item->releases;
    item->valid=item->valid && item==&f && bytes==item->used && item->owner.owned==NULL;
    item->used-=bytes;
}
static win32_clipboard_budget clipboard_budget(void) {
    return (win32_clipboard_budget){&f,clipboard_claim,clipboard_uncharge};
}
static HGLOBAL WINAPI clipboard_allocate(UINT flags,SIZE_T bytes) {
    ++f.allocations; f.valid=f.valid && flags==GMEM_MOVEABLE && bytes==f.used && f.owner.busy;
    if (f.reenter) f.reentered=win32_clipboard_write(&f.owner,clipboard_fixture_api(),clipboard_budget(),NULL,vstr_from_cstr("x"));
    if ((f.faults&FAIL_ALLOC)!=0u) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    return GlobalAlloc(flags,bytes);
}
static HGLOBAL WINAPI clipboard_free(HGLOBAL memory) {
    ++f.frees; f.valid=f.valid && memory!=f.source && memory!=f.published && f.locked==NULL && f.used!=0u;
    if ((f.faults&FAIL_FREE)!=0u) { SetLastError(ERROR_ACCESS_DENIED); return memory; }
    return GlobalFree(memory);
}
static LPVOID WINAPI clipboard_lock(HGLOBAL memory) {
    ++f.locks; f.valid=f.valid && f.locked==NULL;
    if ((f.faults&FAIL_LOCK)!=0u) { SetLastError(ERROR_LOCK_FAILED); return NULL; }
    void *data=GlobalLock(memory); if (data!=NULL) f.locked=memory; return data;
}
static BOOL WINAPI clipboard_unlock(HGLOBAL memory) {
    ++f.unlocks; f.valid=f.valid && memory==f.locked && GetLastError()==NO_ERROR;
    if ((f.faults&FAIL_UNLOCK)!=0u) { SetLastError(ERROR_LOCK_FAILED); return FALSE; }
    BOOL result=GlobalUnlock(memory); f.locked=NULL;
    return f.unlock_nonzero?TRUE:result;
}
static SIZE_T WINAPI clipboard_size(HGLOBAL memory) { f.valid=f.valid && memory==f.source; return f.reported_size; }
static BOOL WINAPI clipboard_open(HWND window) {
    (void)window; ++f.opens; f.valid=f.valid && !f.opened && f.owner.busy;
    if ((f.faults&FAIL_OPEN)!=0u) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
    f.opened=true; return TRUE;
}
static BOOL WINAPI clipboard_close(void) {
    ++f.closes; f.valid=f.valid && f.opened && f.locked==NULL && f.text.bytes.data==NULL;
    if ((f.faults&FAIL_CLOSE)!=0u) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
    f.opened=false; return TRUE;
}
static BOOL WINAPI clipboard_empty(void) {
    ++f.empties; f.valid=f.valid && f.opened;
    if ((f.faults&FAIL_EMPTY)!=0u) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
    if (f.published!=NULL) { (void)GlobalFree(f.published); f.published=NULL; }
    return TRUE;
}
static HANDLE WINAPI clipboard_get(UINT format) {
    ++f.gets; f.valid=f.valid && format==CF_UNICODETEXT && f.opened;
    if ((f.faults&FAIL_GET)!=0u) { SetLastError(ERROR_ACCESS_DENIED); return NULL; }
    return f.source;
}
static HANDLE WINAPI clipboard_set(UINT format,HANDLE memory) {
    ++f.sets; f.valid=f.valid && format==CF_UNICODETEXT && f.opened && memory==f.owner.owned && f.locked==NULL && f.used!=0u;
    if ((f.faults&FAIL_SET)!=0u) { SetLastError(ERROR_ACCESS_DENIED); return NULL; }
    const wchar_t *wide=GlobalLock(memory); f.valid=f.valid && wide!=NULL && wcscmp(wide,f.expected)==0;
    if (wide!=NULL) (void)GlobalUnlock(memory);
    f.published=memory; return memory;
}
static BOOL WINAPI clipboard_available(UINT format) { f.valid=f.valid && format==CF_UNICODETEXT && f.opened; return f.available?TRUE:FALSE; }
static const win32_clipboard_api fixture_api={clipboard_allocate,clipboard_free,clipboard_lock,clipboard_unlock,clipboard_size,
    clipboard_open,clipboard_close,clipboard_empty,clipboard_get,clipboard_set,clipboard_available};
static const win32_clipboard_api *clipboard_fixture_api(void) { return &fixture_api; }
static vstr clipboard_value(void) { return vstr_from_cstr("\xe4\xb8\xad\xf0\x9f\x98\x80Z"); }
static cleartty_status clipboard_read(size_t maximum) {
    return win32_clipboard_read(&f.owner,&fixture_api,allocation_probe_allocator(&f.memory),NULL,maximum,false,&f.text);
}

suite("native clipboard transaction ownership") {
    before_each() {
        f=(clipboard_fixture){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY},.limit=SIZE_MAX,
            .available=true,.valid=true,.expected=L"\x4e2d\xd83d\xde00Z"};
        f.source=GlobalAlloc(GMEM_MOVEABLE,64u); check_not_null(f.source);
        wchar_t *wide=GlobalLock(f.source); check_not_null(wide);
        memcpy(wide,f.expected,10u); f.source_bytes=f.reported_size=10u;
        SetLastError(NO_ERROR); check_false(GlobalUnlock(f.source)!=0); check_equal(GetLastError(),(DWORD)NO_ERROR);
    }
    after_each() {
        cleartty_owned_bytes_destroy(&f.text); check_equal(f.memory.used,(size_t)0u); check_equal(f.memory.live,(size_t)0u);
        check_true(f.valid);
        /* Test lifetime teardown reclaims real fixture handles after asserting
         * retained failures. This is not a product retry or clearing its owner. */
        if (f.locked!=NULL) { SetLastError(NO_ERROR); (void)GlobalUnlock(f.locked); }
        if (f.owner.owned!=NULL) check_null(GlobalFree(f.owner.owned));
        if (f.published!=NULL) check_null(GlobalFree(f.published));
        if (f.source!=NULL) check_null(GlobalFree(f.source));
    }
    for (unsigned nonzero=0u;nonzero<2u;++nonzero) {
    it("charges the real native extent until system transfer and honors both unlock successes nonzero=%u",nonzero) {
        f.unlock_nonzero=nonzero!=0u; SetLastError(ERROR_ACCESS_DENIED);
        check_equal(win32_clipboard_write(&f.owner,&fixture_api,clipboard_budget(),NULL,clipboard_value()),CLEARTTY_OK);
        check_true(win32_clipboard_idle(&f.owner)); check_not_null(f.published);
        check_equal(f.peak,(size_t)10u); check_equal(f.used,(size_t)0u); check_equal(f.claims,1u); check_equal(f.releases,1u);
        check_equal(f.allocations,1u); check_equal(f.frees,0u); check_equal(f.unlocks,1u); check_equal(f.closes,1u);
        check_equal(f.memory.calls,(size_t)0u);
    }
    }
    it("transfers an explicit empty UTF16 value with its terminating native extent") {
        f.expected=L"";
        check_equal(win32_clipboard_write(&f.owner,&fixture_api,clipboard_budget(),NULL,vstr_from_cstr("")),CLEARTTY_OK);
        check_equal(f.peak,(size_t)2u); check_true(win32_clipboard_idle(&f.owner));
    }
    it("rejects reentry from the real native allocation callback before another reservation") {
        f.reenter=true;
        check_equal(win32_clipboard_write(&f.owner,&fixture_api,clipboard_budget(),NULL,clipboard_value()),CLEARTTY_OK);
        check_equal(f.reentered,CLEARTTY_INVALID_STATE); check_equal(f.claims,1u); check_equal(f.allocations,1u);
    }
    for (unsigned fault=0u;fault<5u;++fault) {
    it("propagates native write failures and releases every successfully acquired obligation phase=%u",fault) {
        const unsigned failures[]={FAIL_ALLOC,FAIL_LOCK,FAIL_OPEN,FAIL_EMPTY,FAIL_SET}; f.faults=failures[fault];
        cleartty_status expected=fault==0u?CLEARTTY_OUT_OF_MEMORY:fault==2u?CLEARTTY_TIMEOUT:CLEARTTY_DEPENDENCY_ERROR;
        check_equal(win32_clipboard_write(&f.owner,&fixture_api,clipboard_budget(),NULL,clipboard_value()),expected);
        check_true(win32_clipboard_idle(&f.owner)); check_equal(f.used,(size_t)0u); check_equal(f.releases,1u);
        check_equal(f.frees,fault==0u?0u:1u); check_equal(f.closes,fault>=3u?1u:0u); check_null(f.published);
    }
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("stops before native allocation when the requested extent is refused capacity=%u",capacity) {
        f.claim_status=capacity?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY;
        check_equal(win32_clipboard_write(&f.owner,&fixture_api,clipboard_budget(),NULL,clipboard_value()),f.claim_status);
        check_true(win32_clipboard_idle(&f.owner)); check_equal(f.allocations,0u); check_equal(f.used,(size_t)0u);
    }
    }
    for (unsigned fits=0u;fits<2u;++fits) {
    it("admits exactly the requested UTF16 plus terminator budget fits=%u",fits) {
        f.limit=fits?10u:9u;
        check_equal(win32_clipboard_write(&f.owner,&fixture_api,clipboard_budget(),NULL,clipboard_value()),fits?CLEARTTY_OK:CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(f.allocations,fits?1u:0u); check_equal(f.used,(size_t)0u);
    }
    }
    for (unsigned phase=0u;phase<3u;++phase) {
    it("retains failed native cleanup and forbids another operation without retry phase=%u",phase) {
        f.faults=phase==0u?FAIL_UNLOCK:phase==1u?FAIL_CLOSE:FAIL_OPEN|FAIL_FREE;
        check_equal(win32_clipboard_write(&f.owner,&fixture_api,clipboard_budget(),NULL,clipboard_value()),phase==2u?CLEARTTY_TIMEOUT:CLEARTTY_DEPENDENCY_ERROR);
        check_false(win32_clipboard_idle(&f.owner)); check_true(f.owner.failed); check_false(f.owner.busy);
        check_equal(f.used,phase==1u?(size_t)0u:(size_t)10u); check_equal(f.owner.bytes,f.used);
        check_equal(f.owner.cleanup_error,(DWORD)(phase==0u?ERROR_LOCK_FAILED:ERROR_ACCESS_DENIED));
        if (phase==0u) { check_not_null(f.owner.locked); check_equal(f.frees,0u); check_equal(f.opens,0u); }
        if (phase==1u) { check_null(f.owner.owned); check_true(f.owner.opened); check_not_null(f.published); check_equal(f.frees,0u); }
        if (phase==2u) { check_not_null(f.owner.owned); check_null(f.owner.locked); check_equal(f.frees,1u); }
        unsigned calls=f.allocations+f.unlocks+f.closes+f.frees+f.opens;
        check_equal(win32_clipboard_write(&f.owner,&fixture_api,clipboard_budget(),NULL,clipboard_value()),CLEARTTY_INVALID_STATE);
        check_equal(clipboard_read(100u),CLEARTTY_INVALID_STATE);
        check_equal(f.allocations+f.unlocks+f.closes+f.frees+f.opens,calls);
    }
    }
    it("retains independent failed close and free obligations while preserving the primary error") {
        f.faults=FAIL_EMPTY|FAIL_CLOSE|FAIL_FREE;
        check_equal(win32_clipboard_write(&f.owner,&fixture_api,clipboard_budget(),NULL,clipboard_value()),CLEARTTY_DEPENDENCY_ERROR);
        check_true(f.owner.opened); check_not_null(f.owner.owned); check_equal(f.used,(size_t)10u);
        check_equal(f.closes,1u); check_equal(f.frees,1u); check_equal(f.unlocks,1u);
    }
    it("returns independent selected Unicode text only after native borrow release") {
        stl_allocator allocator=allocation_probe_allocator(&f.memory);
        check_equal(win32_clipboard_read(&f.owner,&fixture_api,allocator,NULL,100u,false,&f.text),CLEARTTY_OK);
        allocator=(stl_allocator){0}; check_null(allocator.allocate);
        check_true(win32_clipboard_idle(&f.owner)); check_equal(f.text.bytes.data,clipboard_value().data);
        check_equal(f.memory.used,(size_t)9u); check_true(f.text.allocator.context==&f.memory);
        check_equal(f.frees,0u); check_equal(f.unlocks,1u); check_equal(f.closes,1u);
    }
    for (unsigned fits=0u;fits<2u;++fits) {
    it("bounds normalized text rather than rounded global allocation capacity fits=%u",fits) {
        f.reported_size=64u;
        check_equal(clipboard_read(fits?8u:7u),fits?CLEARTTY_OK:CLEARTTY_CAPACITY_EXCEEDED);
        check_true(win32_clipboard_idle(&f.owner)); check_equal(f.unlocks,1u); check_equal(f.closes,1u);
        if (fits) { check_equal(f.text.bytes.data,clipboard_value().data); check_equal(f.text.bytes.len,(size_t)8u); }
        else { check_true(owned_bytes_empty(&f.text)); check_equal(f.memory.used,(size_t)0u); }
    }
    }
    it("accepts a terminated empty Unicode value in a rounded allocation at zero text limit") {
        wchar_t *wide=GlobalLock(f.source); check_not_null(wide); wide[0]=L'\0'; (void)GlobalUnlock(f.source);
        f.reported_size=64u; check_equal(clipboard_read(0u),CLEARTTY_OK);
        check_not_null(f.text.bytes.data); check_equal(f.text.bytes.len,(size_t)0u); check_equal(f.memory.used,(size_t)1u);
        check_true(win32_clipboard_idle(&f.owner));
    }
    it("refuses an unterminated oversized native prefix before UTF8 allocation") {
        const size_t bytes=((size_t)CLEARTTY_INPUT_MAX_TEXT_BYTES+2u)*sizeof(wchar_t);
        HGLOBAL grown=GlobalReAlloc(f.source,bytes,GMEM_MOVEABLE); check_not_null(grown); f.source=grown;
        wchar_t *wide=GlobalLock(f.source); check_not_null(wide);
        for (size_t i=0u;i<bytes/sizeof(wchar_t);++i) wide[i]=L'x';
        (void)GlobalUnlock(f.source); f.reported_size=bytes;
        check_equal(clipboard_read(CLEARTTY_INPUT_MAX_TEXT_BYTES),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(f.memory.calls,(size_t)0u); check_true(owned_bytes_empty(&f.text));
        check_true(win32_clipboard_idle(&f.owner)); check_equal(f.unlocks,1u); check_equal(f.closes,1u);
    }
    it("returns an allocated empty view for an absent Unicode format without locking") {
        f.available=false; check_equal(clipboard_read(0u),CLEARTTY_OK);
        check_not_null(f.text.bytes.data); check_equal(f.text.bytes.len,(size_t)0u); check_equal(f.memory.used,(size_t)1u);
        check_equal(f.locks,0u); check_equal(f.gets,0u); check_true(win32_clipboard_idle(&f.owner));
    }
    for (unsigned phase=0u;phase<6u;++phase) {
    it("rejects failed or malformed native reads and releases the clipboard phase=%u",phase) {
        f.faults=phase==0u?FAIL_OPEN:phase==1u?FAIL_GET:phase==4u?FAIL_LOCK:0u;
        if (phase==2u) f.reported_size=0u;
        if (phase==3u) f.reported_size=3u;
        if (phase==5u) f.reported_size=64u;
        check_equal(clipboard_read(phase==5u?3u:99u),phase==0u?CLEARTTY_TIMEOUT:phase==4u?CLEARTTY_DEPENDENCY_ERROR:phase==5u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_INVALID_DATA);
        check_true(owned_bytes_empty(&f.text)); check_true(win32_clipboard_idle(&f.owner));
        check_equal(f.closes,phase==0u?0u:1u); check_equal(f.frees,0u);
    }
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("retires native read borrow after selected UTF8 allocation refusal capacity=%u",capacity) {
        f.memory.fail_at=1u; f.memory.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(clipboard_read(100u),capacity?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_true(owned_bytes_empty(&f.text)); check_equal(f.unlocks,1u); check_equal(f.closes,1u);
        check_true(win32_clipboard_idle(&f.owner));
    }
    }
    for (unsigned close=0u;close<2u;++close) {
    it("discards unpublished UTF8 and retains failed native read cleanup close=%u",close) {
        f.faults=close?FAIL_CLOSE:FAIL_UNLOCK;
        check_equal(clipboard_read(100u),CLEARTTY_DEPENDENCY_ERROR); check_true(owned_bytes_empty(&f.text));
        check_equal(f.memory.used,(size_t)0u); check_true(f.owner.failed); check_true(f.owner.opened);
        check_equal(f.unlocks,1u); check_equal(f.closes,close?1u:0u); check_equal(f.frees,0u);
        if (close) check_null(f.owner.locked); else check_true(f.owner.locked==f.source);
    }
    }
    for (unsigned unterminated=0u;unterminated<2u;++unterminated) {
    it("rejects malformed native UTF16 content before publishing unterminated=%u",unterminated) {
        wchar_t *wide=GlobalLock(f.source); check_not_null(wide);
        if (unterminated) { for (size_t i=0u;i<5u;++i) wide[i]=L'x'; }
        else { wide[0]=(wchar_t)0xd800u; wide[1]=L'\0'; }
        (void)GlobalUnlock(f.source);
        check_equal(clipboard_read(100u),CLEARTTY_INVALID_DATA); check_true(owned_bytes_empty(&f.text));
        check_equal(f.unlocks,1u); check_equal(f.closes,1u); check_true(win32_clipboard_idle(&f.owner));
    }
    }
    it("preserves primary read allocation error when native unlock also fails") {
        f.memory.fail_at=1u; f.memory.failure=STL_OUT_OF_MEMORY; f.faults=FAIL_UNLOCK;
        check_equal(clipboard_read(100u),CLEARTTY_OUT_OF_MEMORY); check_true(f.owner.failed); check_true(owned_bytes_empty(&f.text));
        check_equal(f.closes,0u); check_equal(f.unlocks,1u);
    }
    it("validates external write views and required providers before native work") {
        win32_clipboard_budget absent={0}; vstr bad={.data=NULL,.len=1u};
        check_equal(win32_clipboard_write(&f.owner,&fixture_api,absent,NULL,clipboard_value()),CLEARTTY_INVALID_ARGUMENT);
        check_equal(win32_clipboard_write(&f.owner,NULL,clipboard_budget(),NULL,clipboard_value()),CLEARTTY_INVALID_ARGUMENT);
        check_equal(win32_clipboard_write(&f.owner,&fixture_api,clipboard_budget(),NULL,bad),CLEARTTY_INVALID_ARGUMENT);
        bad=(vstr){.data="x",.len=CLEARTTY_INPUT_MAX_TEXT_BYTES+1u};
        check_equal(win32_clipboard_write(&f.owner,&fixture_api,clipboard_budget(),NULL,bad),CLEARTTY_CAPACITY_EXCEEDED);
        const char nul[]={'a','\0','b'}; bad=vstr_from_buf(nul,sizeof(nul));
        check_equal(win32_clipboard_write(&f.owner,&fixture_api,clipboard_budget(),NULL,bad),CLEARTTY_INVALID_DATA);
        bad=vstr_from_cstr("\xff"); check_equal(win32_clipboard_write(&f.owner,&fixture_api,clipboard_budget(),NULL,bad),CLEARTTY_INVALID_DATA);
        check_equal(f.claims,0u); check_equal(f.allocations,0u);
    }
    it("preserves an occupied read output and requires an explicit complete allocator") {
        stl_allocator absent={0};
        check_equal(win32_clipboard_read(&f.owner,&fixture_api,absent,NULL,100u,false,&f.text),CLEARTTY_INVALID_ARGUMENT);
        check_equal(clipboard_read(CLEARTTY_INPUT_MAX_TEXT_BYTES+1u),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&f.memory),vstr_from_cstr("kept"),4u,&f.text),CLEARTTY_OK);
        const char *before=f.text.bytes.data;
        check_equal(clipboard_read(100u),CLEARTTY_INVALID_STATE); check_true(f.text.bytes.data==before); check_equal(f.opens,0u);
    }
}
