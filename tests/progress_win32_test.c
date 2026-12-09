/* Observe the production native write path using the SDK's real C COM ABI. */
#include "../src/platform/win32/progress_win32.c"
#include <tinytest.h>

typedef struct taskbar_probe {
    ITaskbarList3 interface_value;
    win32_progress *owner;
    unsigned calls, fail_at, close_at, replace_at;
    unsigned order[3];
    HWND window;
    ULONGLONG completed,total;
    TBPFLAG flag;
} taskbar_probe;
static HRESULT taskbar_step(taskbar_probe *p) {
    ++p->calls;
    if (p->close_at == p->calls) check_equal(win32_progress_close(p->owner),CLEARTTY_OK);
    if (p->replace_at == p->calls) { ++p->owner->generation; p->owner->published=false; }
    return p->calls == p->fail_at ? E_FAIL : S_OK;
}
static HRESULT STDMETHODCALLTYPE taskbar_init(ITaskbarList3 *self) {
    taskbar_probe *p=(taskbar_probe *)self; p->order[p->calls]=0u; return taskbar_step(p);
}
static HRESULT STDMETHODCALLTYPE taskbar_value(ITaskbarList3 *self,HWND window,ULONGLONG completed,ULONGLONG total) {
    taskbar_probe *p=(taskbar_probe *)self; p->order[p->calls]=1u; p->window=window; p->completed=completed; p->total=total; return taskbar_step(p);
}
static HRESULT STDMETHODCALLTYPE taskbar_state(ITaskbarList3 *self,HWND window,TBPFLAG flags) {
    taskbar_probe *p=(taskbar_probe *)self; p->order[p->calls]=2u; p->window=window; p->flag=flags; return taskbar_step(p);
}
static ITaskbarList3Vtbl taskbar_vtable = {.HrInit=taskbar_init,.SetProgressValue=taskbar_value,.SetProgressState=taskbar_state};
suite("native taskbar progress contract") {
    static win32_progress owner;
    static taskbar_probe probe;
    static HWND window;
    static cleartty_progress requested;
    static bool com_initialized;
    before_each() {
        owner=(win32_progress){0};
        requested=(cleartty_progress){.state=CLEARTTY_PROGRESS_NORMAL,.percent=17u};
        check_equal(win32_progress_prepare(&owner),CLEARTTY_OK);
        window=CreateWindowExW(0,L"STATIC",L"ClearTTY progress contract",WS_OVERLAPPEDWINDOW,0,0,100,100,NULL,NULL,GetModuleHandleW(NULL),NULL);
        check_not_null(window);
        probe=(taskbar_probe){.interface_value={.lpVtbl=&taskbar_vtable},.owner=&owner};
    }
    after_each() {
        if (com_initialized) { CoUninitialize(); com_initialized=false; }
        check_equal(win32_progress_close(&owner),CLEARTTY_OK);
        if (window != NULL) { check_true(DestroyWindow(window) != 0); window=NULL; }
    }
    it("waits for the shell notification and does not initialize COM for hidden or deferred state") {
        check_equal(win32_progress_publish(&owner,requested),CLEARTTY_OK);
        check_false(owner.published); check_null(owner.window);
        check_equal(win32_progress_ready(&owner,window),CLEARTTY_OK);
        cleartty_progress hidden={0};
        check_equal(win32_progress_publish(&owner,hidden),CLEARTTY_OK); check_false(owner.published);
        owner.busy=true;
        check_equal(win32_progress_publish(&owner,requested),CLEARTTY_OK);
        check_false(owner.published); owner.busy=false;
        requested.percent=101u;
        check_equal(win32_progress_publish(&owner,requested),CLEARTTY_INVALID_ARGUMENT);
        check_equal(win32_progress_prepare(&owner),CLEARTTY_INVALID_STATE);
    }
    it("maps all five states and orders value before state to preserve indeterminate and error semantics") {
        check_equal(win32_progress_ready(&owner,window),CLEARTTY_OK);
        const TBPFLAG expected[]={TBPF_NOPROGRESS,TBPF_NORMAL,TBPF_ERROR,TBPF_INDETERMINATE,TBPF_PAUSED};
        for (unsigned i=0u;i<5u;++i) {
            probe.calls=0u;
            bool determinate=i==1u||i==2u||i==4u;
            cleartty_progress value={(cleartty_progress_state)i,determinate?43u:0u};
            check_equal(win32_progress_write(&owner,&probe.interface_value,window,owner.generation,value),CLEARTTY_OK);
            check_equal(probe.calls,determinate?3u:2u); check_equal(probe.flag,expected[i]); check_true(probe.window==window);
            check_equal(probe.order[0],0u); check_equal(probe.order[determinate?2u:1u],2u);
            if (determinate) check_equal(probe.order[1],1u);
            if (determinate) { check_equal(probe.completed,(ULONGLONG)43u); check_equal(probe.total,(ULONGLONG)100u); }
        }
    }
    it("propagates an incompatible COM apartment without a write or presentation commit") {
        HRESULT result=CoInitializeEx(NULL,COINIT_MULTITHREADED);
        com_initialized=SUCCEEDED(result); check_true(com_initialized);
        check_equal(win32_progress_ready(&owner,window),CLEARTTY_OK);
        check_equal(win32_progress_publish(&owner,requested),CLEARTTY_DEPENDENCY_ERROR);
        check_false(owner.published); check_false(owner.busy); check_equal(probe.calls,0u);
    }
    for (unsigned step=1u;step<=3u;++step) {
    it("stops native writes immediately at failed call step=%u",step) {
        check_equal(win32_progress_ready(&owner,window),CLEARTTY_OK); probe.fail_at=step;
        requested.state=CLEARTTY_PROGRESS_ERROR; requested.percent=82u;
        check_equal(win32_progress_write(&owner,&probe.interface_value,window,owner.generation,requested),CLEARTTY_DEPENDENCY_ERROR);
        check_equal(probe.calls,step); check_false(owner.published);
    }
    it("does not write through reentrant window destruction step=%u",step) {
        check_equal(win32_progress_ready(&owner,window),CLEARTTY_OK); probe.close_at=step;
        check_equal(win32_progress_write(&owner,&probe.interface_value,window,owner.generation,requested),CLEARTTY_CLOSED);
        check_equal(probe.calls,step); check_null(owner.window); check_false(owner.published);
    }
    it("does not poison live sibling windows when a canceled native call also fails step=%u",step) {
        check_equal(win32_progress_ready(&owner,window),CLEARTTY_OK); probe.close_at=probe.fail_at=step;
        check_equal(win32_progress_write(&owner,&probe.interface_value,window,owner.generation,requested),CLEARTTY_CLOSED);
        check_equal(probe.calls,step); check_false(owner.published);
    }
    }
    it("invalidates the presentation cache when the shell recreates the taskbar button") {
        check_equal(win32_progress_ready(&owner,window),CLEARTTY_OK);
        owner.published=true; owner.presented=(cleartty_progress){CLEARTTY_PROGRESS_PAUSED,54u};
        uint64_t generation=owner.generation;
        check_equal(win32_progress_ready(&owner,window),CLEARTTY_OK);
        check_false(owner.published); check_equal(owner.generation,generation+1u);
        probe.replace_at=2u;
        check_equal(win32_progress_write(&owner,&probe.interface_value,window,owner.generation,requested),CLEARTTY_TIMEOUT);
        check_equal(probe.calls,2u);
        probe.calls=0u; probe.fail_at=2u;
        check_equal(win32_progress_write(&owner,&probe.interface_value,window,owner.generation,requested),CLEARTTY_TIMEOUT);
        check_equal(probe.calls,2u); check_false(owner.published);
        owner.generation=UINT64_MAX;
        check_equal(win32_progress_ready(&owner,window),CLEARTTY_CAPACITY_EXCEEDED);
    }
}
