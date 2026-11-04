#include "progress_win32.h"
#include <objbase.h>
#include <shobjidl.h>

gty_status gty_win32_progress_prepare(gty_win32_progress *owner) {
    if (owner == NULL) return GTY_INVALID_ARGUMENT;
    if (owner->thread != 0u || owner->busy) return GTY_INVALID_STATE;
    UINT message = RegisterWindowMessageW(L"TaskbarButtonCreated");
    if (message == 0u) return GTY_DEPENDENCY_ERROR;
    *owner = (gty_win32_progress){.message=message,.thread=GetCurrentThreadId()};
    return GTY_OK;
}
gty_status gty_win32_progress_ready(gty_win32_progress *owner, HWND window) {
    if (owner == NULL || window == NULL) return GTY_INVALID_ARGUMENT;
    if (owner->thread == 0u || owner->thread != GetCurrentThreadId() ||
        GetWindowThreadProcessId(window,NULL) != owner->thread ||
        (owner->window != NULL && owner->window != window)) return GTY_INVALID_STATE;
    if (owner->generation == UINT64_MAX) return GTY_CAPACITY_EXCEEDED;
    owner->window = window; ++owner->generation; owner->published = false;
    return GTY_OK;
}
gty_status gty_win32_progress_close(gty_win32_progress *owner) {
    if (owner == NULL) return GTY_INVALID_ARGUMENT;
    if (owner->thread != 0u && owner->thread != GetCurrentThreadId()) return GTY_INVALID_STATE;
    /* Scoped COM borrows belong to the enclosing publish, not WM_DESTROY. */
    owner->window = NULL; owner->thread = 0u; owner->message = 0u; owner->published = false;
    return GTY_OK;
}
static gty_status gty_win32_progress_live(const gty_win32_progress *owner, HWND window, uint64_t generation) {
    if (owner->thread == 0u || owner->window != window) return GTY_CLOSED;
    return owner->generation == generation ? GTY_OK : GTY_TIMEOUT;
}
static gty_status gty_win32_progress_result(const gty_win32_progress *owner, HWND window,
    uint64_t generation, HRESULT result) {
    gty_status live=gty_win32_progress_live(owner,window,generation);
    /* Destruction/shell replacement cancels this presentation. Its obsolete
     * HWND/generation cannot turn a normal close into a process-wide failure. */
    return live != GTY_OK ? live : FAILED(result) ? GTY_DEPENDENCY_ERROR : GTY_OK;
}
/* Same native write path for scoped COM publication and adapter contract tests. */
static gty_status gty_win32_progress_write(gty_win32_progress *owner, ITaskbarList3 *taskbar,
    HWND window, uint64_t generation, gty_progress desired) {
    gty_status status = gty_win32_progress_live(owner,window,generation);
    if (status == GTY_OK) {
        HRESULT result=taskbar->lpVtbl->HrInit(taskbar);
        status=gty_win32_progress_result(owner,window,generation,result);
    }
    if (status == GTY_OK && desired.state != GTY_PROGRESS_HIDDEN && desired.state != GTY_PROGRESS_INDETERMINATE) {
        HRESULT result=taskbar->lpVtbl->SetProgressValue(taskbar,window,desired.percent,100u);
        status=gty_win32_progress_result(owner,window,generation,result);
    }
    if (status == GTY_OK) {
        static const TBPFLAG flags[] = {TBPF_NOPROGRESS,TBPF_NORMAL,TBPF_ERROR,TBPF_INDETERMINATE,TBPF_PAUSED};
        HRESULT result=taskbar->lpVtbl->SetProgressState(taskbar,window,flags[desired.state]);
        status=gty_win32_progress_result(owner,window,generation,result);
    }
    return status;
}
gty_status gty_win32_progress_publish(gty_win32_progress *owner, gty_progress desired) {
    if (owner == NULL || !gty_progress_valid(&desired)) return GTY_INVALID_ARGUMENT;
    if (owner->thread == 0u || owner->thread != GetCurrentThreadId()) return GTY_INVALID_STATE;
    if (owner->busy || owner->window == NULL) return GTY_OK;
    if (owner->published && owner->presented.state == desired.state && owner->presented.percent == desired.percent) return GTY_OK;
    if (!owner->published && desired.state == GTY_PROGRESS_HIDDEN) return GTY_OK;
    HWND window = owner->window;
    uint64_t generation = owner->generation;
    owner->busy = true;
    HRESULT initialized = CoInitializeEx(NULL,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);
    ITaskbarList3 *taskbar = NULL;
    gty_status status = FAILED(initialized) ? GTY_DEPENDENCY_ERROR : GTY_OK;
    if (status == GTY_OK) {
        HRESULT created = CoCreateInstance(&CLSID_TaskbarList,NULL,CLSCTX_INPROC_SERVER,&IID_ITaskbarList3,(void **)&taskbar);
        status = gty_win32_progress_result(owner,window,generation,created);
    }
    if (status == GTY_OK) status = gty_win32_progress_write(owner,taskbar,window,generation,desired);
    if (taskbar != NULL) taskbar->lpVtbl->Release(taskbar);
    if (SUCCEEDED(initialized)) CoUninitialize();
    /* Release/CoUninitialize may themselves dispatch native callbacks. */
    gty_status live = gty_win32_progress_live(owner,window,generation);
    if (live != GTY_OK) status=live;
    if (status == GTY_OK) { owner->presented = desired; owner->published = true; }
    owner->busy = false;
    return status == GTY_TIMEOUT ? GTY_OK : status;
}
