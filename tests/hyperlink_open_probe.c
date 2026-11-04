#include "../src/apprt/win32/hyperlink_open.h"
#include <windows.h>
#include <commctrl.h>
#include "hyperlink_fixture.h"

static LRESULT CALLBACK probe_surface(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
                                      UINT_PTR id, DWORD_PTR context) {
    (void)context;
    /* This fixture supplies a virtual pointer. Ignore unsolicited OS motion at
     * the user's real pointer, which capture otherwise posts between test sends.
     * Deliberately sent motion still exercises production cancellation routing. */
    if (message == WM_MOUSEMOVE && (InSendMessageEx(NULL) & ISMEX_SEND) == 0u) return 0;
    if (message == WM_NCDESTROY) {
        (void)RemovePropW(window, GTY_TEST_LINK_OPEN_COUNT);
        (void)RemoveWindowSubclass(window, probe_surface, id);
    }
    return DefSubclassProc(window, message, wparam, lparam);
}

/* Deterministic pointer at the first cell for modifier-only hover tests. */
gty_status gty_win32_link_pointer(void *context, int *out_x, int *out_y, bool *out_inside) {
    if (context == NULL || out_x == NULL || out_y == NULL || out_inside == NULL) return GTY_INVALID_ARGUMENT;
    /* The same callback/ID updates its reference data; it does not install a
     * second callback. No query import is needed before this GUI-thread call. */
    if (!SetWindowSubclass((HWND)context, probe_surface, 1u, 0u)) return GTY_DEPENDENCY_ERROR;
    *out_x = *out_y = 1; *out_inside = true; return GTY_OK;
}

/* Fixture implementation of the native opener boundary. The application and
 * window routing are the production sources; no browser or registry is touched.
 * Publish the complete admitted URI through this job-owned window for observation. */
gty_status gty_win32_open_uri(void *context, vstr uri) {
    wchar_t wide[GTY_LINK_MAX_BYTES + 1];
    UINT_PTR count = (UINT_PTR)GetPropW((HWND)context, GTY_TEST_LINK_OPEN_COUNT);
    int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, uri.data, (int)uri.len,
        wide, GTY_LINK_MAX_BYTES);
    if (units <= 0) return GTY_INVALID_DATA;
    if (count == UINTPTR_MAX) return GTY_CAPACITY_EXCEEDED;
    if (!SetPropW((HWND)context, GTY_TEST_LINK_OPEN_COUNT, (HANDLE)(count + 1u))) return GTY_DEPENDENCY_ERROR;
    wide[units] = L'\0';
    return SetWindowTextW((HWND)context, wide) ? GTY_OK : GTY_DEPENDENCY_ERROR;
}
