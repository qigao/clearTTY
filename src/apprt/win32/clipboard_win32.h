#ifndef CLEARTTY_APP_CLIPBOARD_WIN32_H
#define CLEARTTY_APP_CLIPBOARD_WIN32_H
#include <cleartty/input.h>
#include <windows.h>

/* GUI-thread synchronous transaction; native callbacks may reenter, admission
 * rejects that reentry. Provider is borrowed through each operation only. */
typedef struct gty_win32_clipboard_api {
    HGLOBAL (WINAPI *allocate)(UINT,SIZE_T);
    HGLOBAL (WINAPI *free)(HGLOBAL);
    LPVOID (WINAPI *lock)(HGLOBAL);
    BOOL (WINAPI *unlock)(HGLOBAL);
    SIZE_T (WINAPI *size)(HGLOBAL);
    BOOL (WINAPI *open)(HWND);
    BOOL (WINAPI *close)(void);
    BOOL (WINAPI *empty)(void);
    HANDLE (WINAPI *get)(UINT);
    HANDLE (WINAPI *set)(UINT,HANDLE);
    BOOL (WINAPI *available)(UINT);
} gty_win32_clipboard_api;
/* Runtime table: MSVC dllimport addresses are not C static initializers. */
gty_win32_clipboard_api gty_win32_clipboard_native(void);
/* Reserve the real requested native extent, not a substitute heap allocation.
 * Context/code survive system transfer/free or terminal process exit. */
typedef struct gty_win32_clipboard_budget {
    void *context;
    gty_status (*acquire)(void *,size_t);
    void (*release)(void *,size_t);
} gty_win32_clipboard_budget;
/* Zero initialize; no live copies/reset. owned is app-owned until transfer;
 * locked is one outstanding lock obligation, possibly on borrowed system data.
 * A failed cleanup keeps its exact obligations, charge and native error here;
 * no more operations or retry. Retire at process exit if native cleanup failed.
 * UTF8 result publishes only after native obligations are successfully retired. */
typedef struct gty_win32_clipboard {
    HGLOBAL owned,locked;
    size_t bytes;
    gty_win32_clipboard_budget budget;
    bool opened,busy,failed;
    DWORD cleanup_error;
} gty_win32_clipboard;
bool gty_win32_clipboard_idle(const gty_win32_clipboard *state);
/* text<=64KiB UTF8, no embedded NUL. Native requested bytes include UTF16 NUL.
 * Requires idle owner and complete native/budget provider. Error propagates
 * primary before cleanup, never frees a successfully transferred object. */
gty_status gty_win32_clipboard_write(gty_win32_clipboard *state,const gty_win32_clipboard_api *api,
    gty_win32_clipboard_budget budget,HWND window,vstr text);
/* Explicit allocator owns independent UTF8 output; maximum<=64KiB, zero output.
 * Source HGLOBAL remains system-owned. paste uses existing input normalization.
 * On error out unchanged, selected partial output retired, state keeps any
 * unresolved native cleanup. Absent Unicode format yields allocated empty text. */
gty_status gty_win32_clipboard_read(gty_win32_clipboard *state,const gty_win32_clipboard_api *api,
    stl_allocator allocator,HWND window,size_t maximum,bool paste,gty_owned_bytes *out);
#endif
