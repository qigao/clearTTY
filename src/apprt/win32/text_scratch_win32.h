#ifndef CLEARTTY_NATIVE_TEXT_SCRATCH_WIN32_H
#define CLEARTTY_NATIVE_TEXT_SCRATCH_WIN32_H
#include "../../common/owned_bytes_internal.h"
#include <cleartty/input.h>
#include <windows.h>
#include <imm.h>
#include <limits.h>

enum { WIN32_IME_RESULT_MAX_BYTES = 32768 };
_Static_assert(sizeof(wchar_t)==sizeof(uint16_t), "Win32 UTF16 units");

/* Synchronous native argv/path conversion. wide is terminated and borrowed
 * through return; output is an independent exact terminated owner, even for an
 * explicitly empty input. Caller applies its own nonempty argument policy.
 * The allocator context survives owner destruction; no alternate encoding. */
static inline cleartty_status win32_text_utf8(stl_allocator allocator,const wchar_t *wide,size_t maximum,cleartty_owned_bytes *out) {
    if (!allocator_valid(allocator) || wide==NULL || out==NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out)) return CLEARTTY_INVALID_STATE;
    int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1,
                                      NULL, 0, NULL, NULL);
    if (length <= 0) return CLEARTTY_INVALID_DATA;
    cleartty_owned_bytes result={0};
    cleartty_status status=owned_bytes_allocate(allocator,(size_t)length-1u,maximum,&result);
    if (status!=CLEARTTY_OK) return status;
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1,
                             (char *)result.bytes.data, length, NULL, NULL) != length) {
        cleartty_owned_bytes_destroy(&result); return CLEARTTY_INVALID_DATA;
    }
    *out=result; return CLEARTTY_OK;
}

/* Storage bridge for fixed native text, not a formatter: callers provide the
 * known literal byte count and substitution views, then use Salts fmt. Views
 * remain immutable through completion. No printf/format grammar is parsed here. */
static inline cleartty_status win32_text_allocate(stl_allocator allocator,size_t literal_bytes,
    const vstr *fields,size_t count,size_t maximum,cleartty_owned_bytes *out) {
    if (!allocator_valid(allocator) || out==NULL || (count!=0u && fields==NULL)) return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out)) return CLEARTTY_INVALID_STATE;
    if (literal_bytes>maximum || literal_bytes>INT_MAX) return CLEARTTY_CAPACITY_EXCEEDED;
    size_t length=literal_bytes;
    for (size_t i=0u;i<count;++i) {
        if (!vstr_is_valid(fields[i])) return CLEARTTY_INVALID_ARGUMENT;
        /* Existing Salts fmt distinguishes a null view from an explicit empty
         * string: the former renders these six bytes. Allocation must agree. */
        size_t bytes=fields[i].data==NULL?sizeof("(null)")-1u:fields[i].len;
        if (bytes>maximum-length || bytes>(size_t)INT_MAX-length) return CLEARTTY_CAPACITY_EXCEEDED;
        length+=bytes;
    }
    return owned_bytes_allocate(allocator,length,maximum,out);
}
static inline cleartty_status win32_text_complete(cleartty_owned_bytes *text,int written) {
    if (text==NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (text->bytes.data==NULL) return CLEARTTY_INVALID_STATE;
    if (written<0 || (size_t)written!=text->bytes.len) {
        cleartty_owned_bytes_destroy(text); return CLEARTTY_INVALID_STATE;
    }
    return CLEARTTY_OK;
}

/* Exact synchronous native ABI. Provider and allocator context are borrowed
 * through return; callbacks must not reenter this read. Each acquired context
 * is released once. Output publishes after release, unchanged on failure.
 * The selected UTF16 extent retires before publication; returned selected bytes remain
 * independently owned. Empty native result publishes an absent owner, without allocation. */
typedef struct win32_ime_result_api {
    HIMC (WINAPI *acquire)(HWND);
    LONG (WINAPI *read)(HIMC,DWORD,LPVOID,DWORD);
    BOOL (WINAPI *release)(HWND,HIMC);
} win32_ime_result_api;

static inline cleartty_status win32_ime_result_read(stl_allocator allocator,
    const win32_ime_result_api *api,HWND window,cleartty_owned_bytes *out) {
    if (!allocator_valid(allocator) || api==NULL || api->acquire==NULL ||
        api->read==NULL || api->release==NULL || out==NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out)) return CLEARTTY_INVALID_STATE;
    HIMC ime=api->acquire(window);
    if (ime==NULL) return CLEARTTY_DEPENDENCY_ERROR;
    cleartty_owned_bytes text={0}; void *storage=NULL; size_t bytes=0u;
    cleartty_status status=CLEARTTY_DEPENDENCY_ERROR;
    LONG length=api->read(ime,GCS_RESULTSTR,NULL,0u);
    if (length<0 || length%(LONG)sizeof(wchar_t)!=0) goto done;
    if (length>WIN32_IME_RESULT_MAX_BYTES) { status=CLEARTTY_CAPACITY_EXCEEDED; goto done; }
    if (length==0) { status=CLEARTTY_OK; goto done; }
    status=array_allocate(allocator,(size_t)length/sizeof(wchar_t),sizeof(wchar_t),&storage,&bytes);
    if (status!=CLEARTTY_OK) goto done;
    if (api->read(ime,GCS_RESULTSTR,storage,(DWORD)length)!=length) { status=CLEARTTY_DEPENDENCY_ERROR; goto done; }
    status=cleartty_input_text16(allocator,storage,(size_t)length/sizeof(wchar_t),false,&text);
done:
    if (storage!=NULL) allocator.deallocate(allocator.context,storage,bytes);
    if (!api->release(window,ime) && status==CLEARTTY_OK) status=CLEARTTY_DEPENDENCY_ERROR;
    if (status==CLEARTTY_OK) *out=text;
    else cleartty_owned_bytes_destroy(&text);
    return status;
}

/* GUI-only diagnostic. The native callback borrows the terminated UTF16 text
 * through return (including its modal message pump). Caller keeps allocator
 * context alive until this call unwinds. No retained pointer or retry. */
static inline cleartty_status win32_message_text(stl_allocator allocator,HWND window,
    vstr text,LPCWSTR title,UINT flags,int (WINAPI *show)(HWND,LPCWSTR,LPCWSTR,UINT)) {
    if (!allocator_valid(allocator) || !vstr_is_valid(text) || title==NULL || show==NULL)
        return CLEARTTY_INVALID_ARGUMENT;
    if (text.len>INT_MAX) return CLEARTTY_CAPACITY_EXCEEDED;
    if (text.len!=0u && memchr(text.data,0,text.len)!=NULL) return CLEARTTY_INVALID_DATA;
    int units=text.len!=0u?MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data,(int)text.len,NULL,0):0;
    if (text.len!=0u && units<=0) return CLEARTTY_INVALID_DATA;
    void *storage=NULL; size_t bytes=0u;
    cleartty_status status=array_allocate(allocator,(size_t)units+1u,sizeof(wchar_t),&storage,&bytes);
    if (status!=CLEARTTY_OK) return status;
    wchar_t *wide=storage;
    if (units!=0 && MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data,(int)text.len,wide,units)!=units)
        status=CLEARTTY_INVALID_DATA;
    else { wide[units]=L'\0'; if (show(window,wide,title,flags)==0) status=CLEARTTY_DEPENDENCY_ERROR; }
    allocator.deallocate(allocator.context,storage,bytes);
    return status;
}
#endif
