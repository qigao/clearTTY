#include "hyperlink_open.h"
#include <windows.h>
#include <shellapi.h>
#include <objbase.h>

gty_status gty_win32_link_pointer(void *context, int *out_x, int *out_y, bool *out_inside) {
    POINT point;
    if (context == NULL || out_x == NULL || out_y == NULL || out_inside == NULL) return GTY_INVALID_ARGUMENT;
    if (!GetCursorPos(&point)) return GTY_DEPENDENCY_ERROR;
    if (WindowFromPoint(point) != (HWND)context) {
        *out_x = *out_y = 0; *out_inside = false; return GTY_OK;
    }
    if (!ScreenToClient((HWND)context, &point)) return GTY_DEPENDENCY_ERROR;
    *out_x = point.x; *out_y = point.y; *out_inside = true;
    return GTY_OK;
}

gty_status gty_win32_open_uri(void *context, vstr uri) {
    wchar_t wide[GTY_LINK_MAX_BYTES + 1];
    SHELLEXECUTEINFOW execute = {0};
    HRESULT initialized;
    BOOL opened;
    int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, uri.data, (int)uri.len,
        wide, GTY_LINK_MAX_BYTES);
    if (units <= 0) return GTY_INVALID_DATA;
    initialized = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(initialized)) return GTY_DEPENDENCY_ERROR;
    wide[units] = L'\0';
    execute.cbSize = sizeof(execute);
    execute.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
    execute.hwnd = (HWND)context;
    execute.lpVerb = L"open"; execute.lpFile = wide; execute.nShow = SW_SHOWNORMAL;
    opened = ShellExecuteExW(&execute);
    CoUninitialize();
    return opened ? GTY_OK : GTY_DEPENDENCY_ERROR;
}
