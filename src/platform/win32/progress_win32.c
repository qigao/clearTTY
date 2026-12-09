#include "progress_win32.h"
#include <objbase.h>
#include <shobjidl.h>

cleartty_status win32_progress_prepare(win32_progress *owner) {
    if (owner == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (owner->thread != 0u || owner->busy) return CLEARTTY_INVALID_STATE;
    UINT message = RegisterWindowMessageW(L"TaskbarButtonCreated");
    if (message == 0u) return CLEARTTY_DEPENDENCY_ERROR;
    *owner = (win32_progress){.message=message,.thread=GetCurrentThreadId()};
    return CLEARTTY_OK;
}
cleartty_status win32_progress_ready(win32_progress *owner, HWND window) {
    if (owner == NULL || window == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (owner->thread == 0u || owner->thread != GetCurrentThreadId() ||
        GetWindowThreadProcessId(window,NULL) != owner->thread ||
        (owner->window != NULL && owner->window != window)) return CLEARTTY_INVALID_STATE;
    if (owner->generation == UINT64_MAX) return CLEARTTY_CAPACITY_EXCEEDED;
    owner->window = window; ++owner->generation; owner->published = false;
    return CLEARTTY_OK;
}
cleartty_status win32_progress_close(win32_progress *owner) {
    if (owner == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (owner->thread != 0u && owner->thread != GetCurrentThreadId()) return CLEARTTY_INVALID_STATE;
    /* Scoped COM borrows belong to the enclosing publish, not WM_DESTROY. */
    owner->window = NULL; owner->thread = 0u; owner->message = 0u; owner->published = false;
    return CLEARTTY_OK;
}
static cleartty_status win32_progress_live(const win32_progress *owner, HWND window, uint64_t generation) {
    if (owner->thread == 0u || owner->window != window) return CLEARTTY_CLOSED;
    return owner->generation == generation ? CLEARTTY_OK : CLEARTTY_TIMEOUT;
}
static cleartty_status win32_progress_result(const win32_progress *owner, HWND window,
    uint64_t generation, HRESULT result) {
    cleartty_status live=win32_progress_live(owner,window,generation);
    /* Destruction/shell replacement cancels this presentation. Its obsolete
     * HWND/generation cannot turn a normal close into a process-wide failure. */
    return live != CLEARTTY_OK ? live : FAILED(result) ? CLEARTTY_DEPENDENCY_ERROR : CLEARTTY_OK;
}
/* Same native write path for scoped COM publication and adapter contract tests. */
static cleartty_status win32_progress_write(win32_progress *owner, ITaskbarList3 *taskbar,
    HWND window, uint64_t generation, cleartty_progress desired) {
    cleartty_status status = win32_progress_live(owner,window,generation);
    if (status == CLEARTTY_OK) {
        HRESULT result=taskbar->lpVtbl->HrInit(taskbar);
        status=win32_progress_result(owner,window,generation,result);
    }
    if (status == CLEARTTY_OK && desired.state != CLEARTTY_PROGRESS_HIDDEN && desired.state != CLEARTTY_PROGRESS_INDETERMINATE) {
        HRESULT result=taskbar->lpVtbl->SetProgressValue(taskbar,window,desired.percent,100u);
        status=win32_progress_result(owner,window,generation,result);
    }
    if (status == CLEARTTY_OK) {
        static const TBPFLAG flags[] = {TBPF_NOPROGRESS,TBPF_NORMAL,TBPF_ERROR,TBPF_INDETERMINATE,TBPF_PAUSED};
        HRESULT result=taskbar->lpVtbl->SetProgressState(taskbar,window,flags[desired.state]);
        status=win32_progress_result(owner,window,generation,result);
    }
    return status;
}
cleartty_status win32_progress_publish(win32_progress *owner, cleartty_progress desired) {
    if (owner == NULL || !cleartty_progress_valid(&desired)) return CLEARTTY_INVALID_ARGUMENT;
    if (owner->thread == 0u || owner->thread != GetCurrentThreadId()) return CLEARTTY_INVALID_STATE;
    if (owner->busy || owner->window == NULL) return CLEARTTY_OK;
    if (owner->published && owner->presented.state == desired.state && owner->presented.percent == desired.percent) return CLEARTTY_OK;
    if (!owner->published && desired.state == CLEARTTY_PROGRESS_HIDDEN) return CLEARTTY_OK;
    HWND window = owner->window;
    uint64_t generation = owner->generation;
    owner->busy = true;
    HRESULT initialized = CoInitializeEx(NULL,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);
    ITaskbarList3 *taskbar = NULL;
    cleartty_status status = FAILED(initialized) ? CLEARTTY_DEPENDENCY_ERROR : CLEARTTY_OK;
    if (status == CLEARTTY_OK) {
        HRESULT created = CoCreateInstance(&CLSID_TaskbarList,NULL,CLSCTX_INPROC_SERVER,&IID_ITaskbarList3,(void **)&taskbar);
        status = win32_progress_result(owner,window,generation,created);
    }
    if (status == CLEARTTY_OK) status = win32_progress_write(owner,taskbar,window,generation,desired);
    if (taskbar != NULL) taskbar->lpVtbl->Release(taskbar);
    if (SUCCEEDED(initialized)) CoUninitialize();
    /* Release/CoUninitialize may themselves dispatch native callbacks. */
    cleartty_status live = win32_progress_live(owner,window,generation);
    if (live != CLEARTTY_OK) status=live;
    if (status == CLEARTTY_OK) { owner->presented = desired; owner->published = true; }
    owner->busy = false;
    return status == CLEARTTY_TIMEOUT ? CLEARTTY_OK : status;
}
