#include "backdrop_win32.h"
#include <dwmapi.h>
#include <stdbool.h>

static bool win32_backdrop_valid(win32_backdrop mode) {
    return mode == WIN32_BACKDROP_OPAQUE || mode == WIN32_BACKDROP_TRANSPARENT ||
        mode == WIN32_BACKDROP_ACRYLIC;
}
cleartty_status win32_backdrop_check(HWND window, win32_backdrop mode) {
    if (!win32_backdrop_valid(mode) || !IsWindow(window) || GetAncestor(window,GA_ROOT) != window)
        return CLEARTTY_INVALID_ARGUMENT;
    if (GetWindowThreadProcessId(window,NULL) != GetCurrentThreadId() ||
        (GetWindowLongPtrW(window,GWL_EXSTYLE) & WS_EX_LAYERED) != 0) return CLEARTTY_INVALID_STATE;
    if (mode == WIN32_BACKDROP_OPAQUE) return CLEARTTY_OK;
    BOOL composition;
    if (FAILED(DwmIsCompositionEnabled(&composition)) || !composition) return CLEARTTY_DEPENDENCY_ERROR;
    if (mode == WIN32_BACKDROP_ACRYLIC) {
        DWORD backdrop;
        if (FAILED(DwmGetWindowAttribute(window,DWMWA_SYSTEMBACKDROP_TYPE,&backdrop,sizeof(backdrop))))
            return CLEARTTY_DEPENDENCY_ERROR;
    }
    return CLEARTTY_OK;
}
cleartty_status win32_backdrop_apply(HWND window, win32_backdrop before, win32_backdrop after) {
    cleartty_status status = win32_backdrop_check(window,before);
    if (status == CLEARTTY_OK) status = win32_backdrop_check(window,after);
    if (status != CLEARTTY_OK || (before == WIN32_BACKDROP_OPAQUE && after == WIN32_BACKDROP_OPAQUE)) return status;
    HRGN region = NULL;
    if (after == WIN32_BACKDROP_TRANSPARENT) {
        /* Keep the native blur region empty; enable framebuffer
         * alpha without promising the legacy blur effect removed in Windows8. */
        region = CreateRectRgn(0,0,0,0);
        if (region == NULL) return CLEARTTY_DEPENDENCY_ERROR;
    }
    if (before == WIN32_BACKDROP_ACRYLIC) {
        DWORD backdrop = DWMSBT_NONE;
        if (FAILED(DwmSetWindowAttribute(window,DWMWA_SYSTEMBACKDROP_TYPE,&backdrop,sizeof(backdrop))))
            status = CLEARTTY_DEPENDENCY_ERROR;
        if (status == CLEARTTY_OK) {
            const MARGINS margins = {0,0,0,0};
            if (FAILED(DwmExtendFrameIntoClientArea(window,&margins))) status = CLEARTTY_DEPENDENCY_ERROR;
        }
    }
    if (status == CLEARTTY_OK) {
        DWM_BLURBEHIND alpha = {0};
        alpha.dwFlags = DWM_BB_ENABLE;
        alpha.fEnable = after == WIN32_BACKDROP_TRANSPARENT;
        if (region != NULL) { alpha.dwFlags |= DWM_BB_BLURREGION; alpha.hRgnBlur = region; }
        if (FAILED(DwmEnableBlurBehindWindow(window,&alpha))) status = CLEARTTY_DEPENDENCY_ERROR;
    }
    if (region != NULL && !DeleteObject(region) && status == CLEARTTY_OK) status = CLEARTTY_DEPENDENCY_ERROR;
    if (status == CLEARTTY_OK && after == WIN32_BACKDROP_ACRYLIC) {
        const MARGINS margins = {-1,-1,-1,-1};
        if (FAILED(DwmExtendFrameIntoClientArea(window,&margins))) return CLEARTTY_DEPENDENCY_ERROR;
        DWORD backdrop = DWMSBT_TRANSIENTWINDOW;
        if (FAILED(DwmSetWindowAttribute(window,DWMWA_SYSTEMBACKDROP_TYPE,&backdrop,sizeof(backdrop))))
            return CLEARTTY_DEPENDENCY_ERROR;
    }
    return status;
}
