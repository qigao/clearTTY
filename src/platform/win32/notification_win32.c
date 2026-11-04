#include "notification_win32.h"
#include <shellapi.h>
#include <string.h>
#include <limits.h>

gty_status gty_win32_notification_open(gty_win32_notification *owner) {
    if (owner==NULL) return GTY_INVALID_ARGUMENT;
    if (owner->window!=NULL || owner->thread!=0u || owner->busy) return GTY_INVALID_STATE;
    UINT message=RegisterWindowMessageW(L"TaskbarCreated");
    HICON icon=LoadIconW(NULL,(LPCWSTR)IDI_INFORMATION);
    if (message==0u || icon==NULL) return GTY_DEPENDENCY_ERROR;
    HWND window=CreateWindowExW(WS_EX_TOOLWINDOW,L"STATIC",L"ClearTTY notifications",WS_POPUP,
        0,0,0,0,NULL,NULL,GetModuleHandleW(NULL),NULL);
    if (window==NULL) return GTY_DEPENDENCY_ERROR;
    *owner=(gty_win32_notification){.window=window,.icon=icon,.thread=GetCurrentThreadId(),.restart_message=message};
    return GTY_OK;
}
static bool notification_owner(const gty_win32_notification *owner) {
    return owner!=NULL && owner->window!=NULL && owner->thread==GetCurrentThreadId();
}
gty_status gty_win32_notification_restart(gty_win32_notification *owner) {
    if (owner==NULL) return GTY_INVALID_ARGUMENT;
    if (!notification_owner(owner)) return GTY_INVALID_STATE;
    if (owner->generation==UINT64_MAX) return GTY_CAPACITY_EXCEEDED;
    ++owner->generation; owner->registered=false; owner->uid=0u; owner->deadline_ms=0u; owner->delete_failed=false;
    return GTY_OK;
}
gty_status gty_win32_notification_clear(gty_win32_notification *owner) {
    if (owner==NULL) return GTY_INVALID_ARGUMENT;
    if (!notification_owner(owner) || owner->busy) return GTY_INVALID_STATE;
    if (owner->delete_failed) return GTY_DEPENDENCY_ERROR;
    if (!owner->registered) return GTY_OK;
    NOTIFYICONDATAW data={0}; data.cbSize=sizeof(data); data.hWnd=owner->window; data.uID=owner->uid;
    uint64_t generation=owner->generation;
    owner->busy=true; BOOL removed=Shell_NotifyIconW(NIM_DELETE,&data); owner->busy=false;
    if (owner->generation!=generation) return GTY_OK; /* Shell already invalidated it. */
    if (!removed) { owner->delete_failed=true; return GTY_DEPENDENCY_ERROR; }
    owner->registered=false; owner->uid=0u; owner->deadline_ms=0u; return GTY_OK;
}
gty_status gty_win32_notification_show(gty_win32_notification *owner,const gty_notification *value,uint64_t now_ms) {
    if (owner==NULL || !gty_notification_valid(value)) return GTY_INVALID_ARGUMENT;
    if (!notification_owner(owner) || owner->registered || owner->busy || owner->delete_failed) return GTY_INVALID_STATE;
    if (owner->issued==UINT_MAX || now_ms>UINT64_MAX-GTY_WIN32_NOTIFICATION_LEASE_MS) return GTY_CAPACITY_EXCEEDED;
    NOTIFYICONDATAW data={0}; data.cbSize=sizeof(data); data.hWnd=owner->window; data.uID=++owner->issued;
    data.uCallbackMessage=GTY_WIN32_NOTIFICATION_MESSAGE; data.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP;
    data.hIcon=owner->icon;
    static const wchar_t tip[]=L"ClearTTY"; memcpy(data.szTip,tip,sizeof(tip));
    int title=value->title_length==0u?0:MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value->title,value->title_length,data.szInfoTitle,GTY_NOTIFICATION_TITLE_UNITS);
    int body=value->body_length==0u?0:MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value->body,value->body_length,data.szInfo,GTY_NOTIFICATION_BODY_UNITS);
    if ((value->title_length!=0u && title<=0) || (value->body_length!=0u && body<=0)) return GTY_DEPENDENCY_ERROR;
    uint64_t generation=owner->generation;
    owner->busy=true;
    BOOL added=Shell_NotifyIconW(NIM_ADD,&data);
    /* Successful ADD transfers ownership, even when a sent callback invalidated
     * an earlier shell generation. Never lose an acquired icon at construction. */
    gty_status status=added?GTY_OK:owner->generation!=generation?GTY_CLOSED:GTY_DEPENDENCY_ERROR;
    if (status==GTY_OK) {
        owner->registered=true; owner->uid=data.uID; owner->deadline_ms=now_ms+GTY_WIN32_NOTIFICATION_LEASE_MS;
        data.uVersion=NOTIFYICON_VERSION;
        generation=owner->generation;
        BOOL versioned=Shell_NotifyIconW(NIM_SETVERSION,&data);
        status=versioned?GTY_OK:owner->generation!=generation?GTY_CLOSED:GTY_DEPENDENCY_ERROR;
    }
    if (status==GTY_OK) {
        owner->registered=true; owner->uid=data.uID; owner->deadline_ms=now_ms+GTY_WIN32_NOTIFICATION_LEASE_MS;
        data.uFlags=NIF_INFO; data.dwInfoFlags=NIIF_INFO|NIIF_RESPECT_QUIET_TIME;
        generation=owner->generation;
        BOOL shown=Shell_NotifyIconW(NIM_MODIFY,&data);
        status=shown?GTY_OK:owner->generation!=generation?GTY_CLOSED:GTY_DEPENDENCY_ERROR;
        if (status==GTY_OK) {
            owner->registered=true; owner->uid=data.uID; owner->deadline_ms=now_ms+GTY_WIN32_NOTIFICATION_LEASE_MS;
        }
    }
    owner->busy=false; return status;
}
gty_status gty_win32_notification_close(gty_win32_notification *owner) {
    if (owner==NULL) return GTY_INVALID_ARGUMENT;
    if (owner->window==NULL) return owner->busy?GTY_INVALID_STATE:GTY_OK;
    if (!notification_owner(owner) || owner->busy) return GTY_INVALID_STATE;
    gty_status status=gty_win32_notification_clear(owner); if (status!=GTY_OK) return status;
    if (!DestroyWindow(owner->window)) return GTY_DEPENDENCY_ERROR;
    owner->window=NULL; owner->thread=0u; owner->restart_message=0u; return GTY_OK;
}
