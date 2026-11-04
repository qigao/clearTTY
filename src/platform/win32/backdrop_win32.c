#include "backdrop_win32.h"
#include <dwmapi.h>
#include <stdbool.h>

static bool gty_win32_backdrop_valid(gty_win32_backdrop mode) {
    return mode == GTY_WIN32_BACKDROP_OPAQUE || mode == GTY_WIN32_BACKDROP_TRANSPARENT ||
        mode == GTY_WIN32_BACKDROP_ACRYLIC;
}
gty_status gty_win32_backdrop_check(HWND window, gty_win32_backdrop mode) {
    if (!gty_win32_backdrop_valid(mode) || !IsWindow(window) || GetAncestor(window,GA_ROOT) != window)
        return GTY_INVALID_ARGUMENT;
    if (GetWindowThreadProcessId(window,NULL) != GetCurrentThreadId() ||
        (GetWindowLongPtrW(window,GWL_EXSTYLE) & WS_EX_LAYERED) != 0) return GTY_INVALID_STATE;
    if (mode == GTY_WIN32_BACKDROP_OPAQUE) return GTY_OK;
    BOOL composition;
    if (FAILED(DwmIsCompositionEnabled(&composition)) || !composition) return GTY_DEPENDENCY_ERROR;
    if (mode == GTY_WIN32_BACKDROP_ACRYLIC) {
        DWORD backdrop;
        if (FAILED(DwmGetWindowAttribute(window,DWMWA_SYSTEMBACKDROP_TYPE,&backdrop,sizeof(backdrop))))
            return GTY_DEPENDENCY_ERROR;
    }
    return GTY_OK;
}
gty_status gty_win32_backdrop_apply(HWND window, gty_win32_backdrop before, gty_win32_backdrop after) {
    gty_status status = gty_win32_backdrop_check(window,before);
    if (status == GTY_OK) status = gty_win32_backdrop_check(window,after);
    if (status != GTY_OK || (before == GTY_WIN32_BACKDROP_OPAQUE && after == GTY_WIN32_BACKDROP_OPAQUE)) return status;
    HRGN region = NULL;
    if (after == GTY_WIN32_BACKDROP_TRANSPARENT) {
        /* Keep the native blur region empty; enable framebuffer
         * alpha without promising the legacy blur effect removed in Windows8. */
        region = CreateRectRgn(0,0,0,0);
        if (region == NULL) return GTY_DEPENDENCY_ERROR;
    }
    if (before == GTY_WIN32_BACKDROP_ACRYLIC) {
        DWORD backdrop = DWMSBT_NONE;
        if (FAILED(DwmSetWindowAttribute(window,DWMWA_SYSTEMBACKDROP_TYPE,&backdrop,sizeof(backdrop))))
            status = GTY_DEPENDENCY_ERROR;
        if (status == GTY_OK) {
            const MARGINS margins = {0,0,0,0};
            if (FAILED(DwmExtendFrameIntoClientArea(window,&margins))) status = GTY_DEPENDENCY_ERROR;
        }
    }
    if (status == GTY_OK) {
        DWM_BLURBEHIND alpha = {0};
        alpha.dwFlags = DWM_BB_ENABLE;
        alpha.fEnable = after == GTY_WIN32_BACKDROP_TRANSPARENT;
        if (region != NULL) { alpha.dwFlags |= DWM_BB_BLURREGION; alpha.hRgnBlur = region; }
        if (FAILED(DwmEnableBlurBehindWindow(window,&alpha))) status = GTY_DEPENDENCY_ERROR;
    }
    if (region != NULL && !DeleteObject(region) && status == GTY_OK) status = GTY_DEPENDENCY_ERROR;
    if (status == GTY_OK && after == GTY_WIN32_BACKDROP_ACRYLIC) {
        const MARGINS margins = {-1,-1,-1,-1};
        if (FAILED(DwmExtendFrameIntoClientArea(window,&margins))) return GTY_DEPENDENCY_ERROR;
        DWORD backdrop = DWMSBT_TRANSIENTWINDOW;
        if (FAILED(DwmSetWindowAttribute(window,DWMWA_SYSTEMBACKDROP_TYPE,&backdrop,sizeof(backdrop))))
            return GTY_DEPENDENCY_ERROR;
    }
    return status;
}
