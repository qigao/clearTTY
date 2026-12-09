#include "notification_win32.h"
#include <shellapi.h>
#include <string.h>
#include <limits.h>

cleartty_status win32_notification_open(win32_notification *owner) {
    if (owner==NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (owner->window!=NULL || owner->thread!=0u || owner->busy) return CLEARTTY_INVALID_STATE;
    UINT message=RegisterWindowMessageW(L"TaskbarCreated");
    HICON icon=LoadIconW(NULL,(LPCWSTR)IDI_INFORMATION);
    if (message==0u || icon==NULL) return CLEARTTY_DEPENDENCY_ERROR;
    HWND window=CreateWindowExW(WS_EX_TOOLWINDOW,L"STATIC",L"ClearTTY notifications",WS_POPUP,
        0,0,0,0,NULL,NULL,GetModuleHandleW(NULL),NULL);
    if (window==NULL) return CLEARTTY_DEPENDENCY_ERROR;
    *owner=(win32_notification){.window=window,.icon=icon,.thread=GetCurrentThreadId(),.restart_message=message};
    return CLEARTTY_OK;
}
static bool notification_owner(const win32_notification *owner) {
    return owner!=NULL && owner->window!=NULL && owner->thread==GetCurrentThreadId();
}
cleartty_status win32_notification_restart(win32_notification *owner) {
    if (owner==NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!notification_owner(owner)) return CLEARTTY_INVALID_STATE;
    if (owner->generation==UINT64_MAX) return CLEARTTY_CAPACITY_EXCEEDED;
    ++owner->generation; owner->registered=false; owner->uid=0u; owner->deadline_ms=0u; owner->delete_failed=false;
    return CLEARTTY_OK;
}
cleartty_status win32_notification_clear(win32_notification *owner) {
    if (owner==NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!notification_owner(owner) || owner->busy) return CLEARTTY_INVALID_STATE;
    if (owner->delete_failed) return CLEARTTY_DEPENDENCY_ERROR;
    if (!owner->registered) return CLEARTTY_OK;
    NOTIFYICONDATAW data={0}; data.cbSize=sizeof(data); data.hWnd=owner->window; data.uID=owner->uid;
    uint64_t generation=owner->generation;
    owner->busy=true; BOOL removed=Shell_NotifyIconW(NIM_DELETE,&data); owner->busy=false;
    if (owner->generation!=generation) return CLEARTTY_OK; /* Shell already invalidated it. */
    if (!removed) { owner->delete_failed=true; return CLEARTTY_DEPENDENCY_ERROR; }
    owner->registered=false; owner->uid=0u; owner->deadline_ms=0u; return CLEARTTY_OK;
}
cleartty_status win32_notification_show(win32_notification *owner,const cleartty_notification *value,uint64_t now_ms) {
    if (owner==NULL || !cleartty_notification_valid(value)) return CLEARTTY_INVALID_ARGUMENT;
    if (!notification_owner(owner) || owner->registered || owner->busy || owner->delete_failed) return CLEARTTY_INVALID_STATE;
    if (owner->issued==UINT_MAX || now_ms>UINT64_MAX-WIN32_NOTIFICATION_LEASE_MS) return CLEARTTY_CAPACITY_EXCEEDED;
    NOTIFYICONDATAW data={0}; data.cbSize=sizeof(data); data.hWnd=owner->window; data.uID=++owner->issued;
    data.uCallbackMessage=WIN32_NOTIFICATION_MESSAGE; data.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP;
    data.hIcon=owner->icon;
    static const wchar_t tip[]=L"ClearTTY"; memcpy(data.szTip,tip,sizeof(tip));
    int title=value->title_length==0u?0:MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value->title,value->title_length,data.szInfoTitle,CLEARTTY_NOTIFICATION_TITLE_UNITS);
    int body=value->body_length==0u?0:MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value->body,value->body_length,data.szInfo,CLEARTTY_NOTIFICATION_BODY_UNITS);
    if ((value->title_length!=0u && title<=0) || (value->body_length!=0u && body<=0)) return CLEARTTY_DEPENDENCY_ERROR;
    uint64_t generation=owner->generation;
    owner->busy=true;
    BOOL added=Shell_NotifyIconW(NIM_ADD,&data);
    /* Successful ADD transfers ownership, even when a sent callback invalidated
     * an earlier shell generation. Never lose an acquired icon at construction. */
    cleartty_status status=added?CLEARTTY_OK:owner->generation!=generation?CLEARTTY_CLOSED:CLEARTTY_DEPENDENCY_ERROR;
    if (status==CLEARTTY_OK) {
        owner->registered=true; owner->uid=data.uID; owner->deadline_ms=now_ms+WIN32_NOTIFICATION_LEASE_MS;
        data.uVersion=NOTIFYICON_VERSION;
        generation=owner->generation;
        BOOL versioned=Shell_NotifyIconW(NIM_SETVERSION,&data);
        status=versioned?CLEARTTY_OK:owner->generation!=generation?CLEARTTY_CLOSED:CLEARTTY_DEPENDENCY_ERROR;
    }
    if (status==CLEARTTY_OK) {
        owner->registered=true; owner->uid=data.uID; owner->deadline_ms=now_ms+WIN32_NOTIFICATION_LEASE_MS;
        data.uFlags=NIF_INFO; data.dwInfoFlags=NIIF_INFO|NIIF_RESPECT_QUIET_TIME;
        generation=owner->generation;
        BOOL shown=Shell_NotifyIconW(NIM_MODIFY,&data);
        status=shown?CLEARTTY_OK:owner->generation!=generation?CLEARTTY_CLOSED:CLEARTTY_DEPENDENCY_ERROR;
        if (status==CLEARTTY_OK) {
            owner->registered=true; owner->uid=data.uID; owner->deadline_ms=now_ms+WIN32_NOTIFICATION_LEASE_MS;
        }
    }
    owner->busy=false; return status;
}
cleartty_status win32_notification_close(win32_notification *owner) {
    if (owner==NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (owner->window==NULL) return owner->busy?CLEARTTY_INVALID_STATE:CLEARTTY_OK;
    if (!notification_owner(owner) || owner->busy) return CLEARTTY_INVALID_STATE;
    cleartty_status status=win32_notification_clear(owner); if (status!=CLEARTTY_OK) return status;
    if (!DestroyWindow(owner->window)) return CLEARTTY_DEPENDENCY_ERROR;
    owner->window=NULL; owner->thread=0u; owner->restart_message=0u; return CLEARTTY_OK;
}
