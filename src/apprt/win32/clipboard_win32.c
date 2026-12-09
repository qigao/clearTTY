#include "clipboard_win32.h"
#include "../../common/owned_bytes_internal.h"
#include <string.h>

win32_clipboard_api win32_clipboard_native(void) {
    return (win32_clipboard_api){GlobalAlloc,GlobalFree,GlobalLock,GlobalUnlock,GlobalSize,
        OpenClipboard,CloseClipboard,EmptyClipboard,GetClipboardData,SetClipboardData,IsClipboardFormatAvailable};
}
static bool clipboard_api_valid(const win32_clipboard_api *api) {
    return api!=NULL && api->allocate!=NULL && api->free!=NULL && api->lock!=NULL && api->unlock!=NULL &&
        api->size!=NULL && api->open!=NULL && api->close!=NULL && api->empty!=NULL && api->get!=NULL &&
        api->set!=NULL && api->available!=NULL;
}
bool win32_clipboard_idle(const win32_clipboard *state) {
    return state!=NULL && state->owned==NULL && state->locked==NULL && state->bytes==0u &&
        state->budget.context==NULL && state->budget.acquire==NULL && state->budget.release==NULL &&
        !state->opened && !state->busy && !state->failed;
}
static void clipboard_release_charge(win32_clipboard *state) {
    state->budget.release(state->budget.context,state->bytes);
    state->bytes=0u; state->budget=(win32_clipboard_budget){0};
}
static void clipboard_cleanup_error(win32_clipboard *state,cleartty_status *status) {
    if (!state->failed) state->cleanup_error=GetLastError();
    state->failed=true;
    if (*status==CLEARTTY_OK) *status=CLEARTTY_DEPENDENCY_ERROR;
}
static cleartty_status clipboard_unlock(win32_clipboard *state,const win32_clipboard_api *api,cleartty_status status) {
    if (state->locked!=NULL) {
        SetLastError(NO_ERROR);
        if (api->unlock(state->locked) || GetLastError()==NO_ERROR) state->locked=NULL;
        else clipboard_cleanup_error(state,&status);
    }
    return status;
}
/* Each independent safe obligation is attempted once. A failed lock obligation
 * forbids close/free, leaving the owner alive for normal nonzero process exit. */
static cleartty_status clipboard_finish(win32_clipboard *state,const win32_clipboard_api *api,cleartty_status status) {
    status=clipboard_unlock(state,api,status);
    if (state->opened && state->locked==NULL) {
        if (api->close()) state->opened=false;
        else clipboard_cleanup_error(state,&status);
    }
    if (state->owned!=NULL && state->locked==NULL) {
        if (api->free(state->owned)==NULL) { state->owned=NULL; clipboard_release_charge(state); }
        else clipboard_cleanup_error(state,&status);
    }
    state->busy=false; return status;
}
cleartty_status win32_clipboard_write(win32_clipboard *state,const win32_clipboard_api *api,
    win32_clipboard_budget budget,HWND window,vstr text) {
    if (state==NULL || !clipboard_api_valid(api) || budget.acquire==NULL || budget.release==NULL || !vstr_is_valid(text))
        return CLEARTTY_INVALID_ARGUMENT;
    if (!win32_clipboard_idle(state)) return CLEARTTY_INVALID_STATE;
    if (text.len>CLEARTTY_INPUT_MAX_TEXT_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (text.len!=0u && (memchr(text.data,0,text.len)!=NULL || !vstr_utf8_valid(text))) return CLEARTTY_INVALID_DATA;
    int units=text.len==0u?0:MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data,(int)text.len,NULL,0);
    if (text.len!=0u && units<=0) return CLEARTTY_INVALID_DATA;
    size_t bytes=((size_t)units+1u)*sizeof(wchar_t);
    state->busy=true;
    cleartty_status status=budget.acquire(budget.context,bytes);
    if (status!=CLEARTTY_OK) { state->busy=false; return status; }
    state->bytes=bytes; state->budget=budget;
    state->owned=api->allocate(GMEM_MOVEABLE,bytes);
    if (state->owned==NULL) { clipboard_release_charge(state); state->busy=false; return CLEARTTY_OUT_OF_MEMORY; }
    wchar_t *wide=api->lock(state->owned);
    if (wide==NULL) return clipboard_finish(state,api,CLEARTTY_DEPENDENCY_ERROR);
    state->locked=state->owned;
    if (units!=0 && MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data,(int)text.len,wide,units)!=units)
        return clipboard_finish(state,api,CLEARTTY_INVALID_DATA);
    wide[units]=L'\0';
    status=clipboard_unlock(state,api,CLEARTTY_OK);
    /* An explicit unlock failure has already consumed its one cleanup attempt. */
    if (status!=CLEARTTY_OK) { state->busy=false; return status; }
    if (!api->open(window)) return clipboard_finish(state,api,CLEARTTY_TIMEOUT);
    state->opened=true;
    if (!api->empty() || api->set(CF_UNICODETEXT,state->owned)==NULL) status=CLEARTTY_DEPENDENCY_ERROR;
    else { state->owned=NULL; clipboard_release_charge(state); }
    return clipboard_finish(state,api,status);
}
cleartty_status win32_clipboard_read(win32_clipboard *state,const win32_clipboard_api *api,
    stl_allocator allocator,HWND window,size_t maximum,bool paste,cleartty_owned_bytes *out) {
    if (state==NULL || !clipboard_api_valid(api) || !allocator_valid(allocator) || out==NULL || maximum>CLEARTTY_INPUT_MAX_TEXT_BYTES)
        return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out) || !win32_clipboard_idle(state)) return CLEARTTY_INVALID_STATE;
    state->busy=true;
    if (!api->open(window)) { state->busy=false; return CLEARTTY_TIMEOUT; }
    state->opened=true;
    cleartty_owned_bytes text={0}; cleartty_status status=CLEARTTY_INVALID_DATA;
    if (!api->available(CF_UNICODETEXT)) { status=cleartty_owned_bytes_copy(allocator,vstr_from_buf(NULL,0u),maximum,&text); goto done; }
    HGLOBAL memory=api->get(CF_UNICODETEXT);
    if (memory==NULL) goto done;
    SIZE_T size=api->size(memory);
    if (size<sizeof(wchar_t) || size%sizeof(wchar_t)!=0u) goto done;
    /* GlobalSize is allocation capacity, possibly rounded above requested
     * text length. Admit the terminated prefix, bounded by the input domain;
     * caller maximum applies to normalized UTF8 bytes, not native padding. */
    size_t capacity=size/sizeof(wchar_t);
    size_t scan=capacity>(size_t)CLEARTTY_INPUT_MAX_TEXT_BYTES+1u?(size_t)CLEARTTY_INPUT_MAX_TEXT_BYTES+1u:capacity;
    const wchar_t *wide=api->lock(memory);
    if (wide==NULL) { status=CLEARTTY_DEPENDENCY_ERROR; goto done; }
    state->locked=memory;
    size_t units=0u;
    while (units<scan && wide[units]!=L'\0') ++units;
    if (units==scan) {
        if (capacity>CLEARTTY_INPUT_MAX_TEXT_BYTES) status=CLEARTTY_CAPACITY_EXCEEDED;
        goto done;
    }
    status=cleartty_input_text16(allocator,(const uint16_t *)wide,units,paste,&text);
    if (status==CLEARTTY_OK && text.bytes.len>maximum) status=CLEARTTY_CAPACITY_EXCEEDED;
done:
    status=clipboard_finish(state,api,status);
    if (status==CLEARTTY_OK) *out=text;
    else cleartty_owned_bytes_destroy(&text);
    return status;
}
