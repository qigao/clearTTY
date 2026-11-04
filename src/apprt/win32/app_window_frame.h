/* Private GUI-owned frame geometry. Plans contain values only and borrow no
 * source/dialog/monitor storage. Native writes are committed after resource ACK. */
typedef struct gty_app_frame_plan {
    bool change, decorations;
    DWORD style;
    RECT outer;
} gty_app_frame_plan;
static DWORD gty_app_frame_style(bool decorations) {
    return (decorations ? WS_OVERLAPPEDWINDOW :
        WS_POPUP|WS_SYSMENU|WS_THICKFRAME|WS_MINIMIZEBOX|WS_MAXIMIZEBOX) | WS_VSCROLL | WS_CLIPCHILDREN;
}
static bool gty_app_frame_menu_key(const gty_app *app, UINT message, WPARAM key, LPARAM detail) {
    return !app->native_decorations && message == WM_SYSKEYDOWN && key == VK_SPACE &&
        ((uintptr_t)detail & (UINT32_C(1)<<29u)) != 0u &&
        (GetKeyState(VK_CONTROL)&0x8000) == 0 && (GetKeyState(VK_SHIFT)&0x8000) == 0;
}
static gty_win32_backdrop gty_app_backdrop_mode(const gty_window_config *settings) {
    return settings->blur ? GTY_WIN32_BACKDROP_ACRYLIC : settings->opacity < 1.f ?
        GTY_WIN32_BACKDROP_TRANSPARENT : GTY_WIN32_BACKDROP_OPAQUE;
}
static gty_status gty_app_frame_box(int64_t left, int64_t top, int64_t right, int64_t bottom, RECT *out) {
    if (left < LONG_MIN || left > LONG_MAX || top < LONG_MIN || top > LONG_MAX ||
        right < LONG_MIN || right > LONG_MAX || bottom < LONG_MIN || bottom > LONG_MAX ||
        right <= left || bottom <= top || right-left > INT_MAX || bottom-top > INT_MAX) return GTY_CAPACITY_EXCEEDED;
    *out = (RECT){(LONG)left,(LONG)top,(LONG)right,(LONG)bottom}; return GTY_OK;
}
static gty_status gty_app_frame_edges(HWND window, int *horizontal, int *vertical) {
    UINT dpi = GetDpiForWindow(window); if (dpi == 0u) return GTY_DEPENDENCY_ERROR;
    int x = GetSystemMetricsForDpi(SM_CXSIZEFRAME,dpi), y = GetSystemMetricsForDpi(SM_CYSIZEFRAME,dpi);
    int pad = GetSystemMetricsForDpi(SM_CXPADDEDBORDER,dpi);
    if (x <= 0 || y <= 0 || pad < 0) return GTY_DEPENDENCY_ERROR;
    if (x > INT_MAX-pad || y > INT_MAX-pad) return GTY_CAPACITY_EXCEEDED;
    *horizontal = x+pad; *vertical = y+pad; return GTY_OK;
}
static gty_status gty_app_frame_work(HWND window, RECT *out) {
    HMONITOR monitor = MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST);
    MONITORINFO info = {0}; info.cbSize = sizeof(info);
    if (monitor == NULL || !GetMonitorInfoW(monitor,&info)) return GTY_DEPENDENCY_ERROR;
    return gty_app_frame_box(info.rcWork.left,info.rcWork.top,info.rcWork.right,info.rcWork.bottom,out);
}
/* Offsets around the client area, including the stable native scrollbar gutter.
 * Frameless NCCALCSIZE removes the thick frame while retaining native resizing. */
static gty_status gty_app_frame_extents(bool decorations, LONG width, LONG height, UINT dpi, RECT *out) {
    if (width <= 0 || height <= 0 || dpi == 0u) return GTY_INVALID_ARGUMENT;
    RECT frame = {0,0,width,height};
    if (decorations && !AdjustWindowRectExForDpi(&frame,gty_app_frame_style(true),FALSE,0u,dpi)) return GTY_DEPENDENCY_ERROR;
    int gutter = GetSystemMetricsForDpi(SM_CXVSCROLL,dpi);
    if (gutter <= 0) return GTY_DEPENDENCY_ERROR;
    return gty_app_frame_box(frame.left,frame.top,(int64_t)frame.right+gutter,frame.bottom,out);
}
static gty_status gty_app_frame_nccalc(gty_app *app, WPARAM extended, LPARAM data) {
    if (data == 0) return GTY_INVALID_ARGUMENT;
    RECT candidate = extended != 0u ? ((NCCALCSIZE_PARAMS *)data)->rgrc[0] : *(RECT *)data;
    if (IsZoomed(app->window)) {
        gty_status status = gty_app_frame_work(app->window,&candidate); if (status != GTY_OK) return status;
    }
    UINT dpi = GetDpiForWindow(app->window); if (dpi == 0u) return GTY_DEPENDENCY_ERROR;
    int gutter = GetSystemMetricsForDpi(SM_CXVSCROLL,dpi); if (gutter <= 0) return GTY_DEPENDENCY_ERROR;
    int64_t width = (int64_t)candidate.right-candidate.left;
    if (width < 0 || candidate.bottom < candidate.top) return GTY_INVALID_DATA;
    /* Native minimize/narrow transitions may have zero client width. Reserve
     * only the available gutter; this is geometry clipping, not error recovery. */
    int64_t reserved = width < gutter ? width : gutter;
    candidate.right = (LONG)((int64_t)candidate.right-reserved);
    if (extended != 0u) ((NCCALCSIZE_PARAMS *)data)->rgrc[0] = candidate;
    else *(RECT *)data = candidate;
    return GTY_OK;
}
/* HTNOWHERE delegates to native client/scrollbar/system-menu handling. */
static gty_status gty_app_frame_hit(gty_app *app, LPARAM point, LRESULT *out) {
    if (IsZoomed(app->window)) { *out = HTNOWHERE; return GTY_OK; }
    RECT rect; int edge_x,edge_y;
    if (!GetWindowRect(app->window,&rect)) return GTY_DEPENDENCY_ERROR;
    gty_status status = gty_app_frame_edges(app->window,&edge_x,&edge_y); if (status != GTY_OK) return status;
    int64_t x = GET_X_LPARAM(point), y = GET_Y_LPARAM(point);
    LRESULT hit = HTNOWHERE;
    if (x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom) {
        bool left = x < (int64_t)rect.left+edge_x, right = x >= (int64_t)rect.right-edge_x;
        bool top = y < (int64_t)rect.top+edge_y, bottom = y >= (int64_t)rect.bottom-edge_y;
        hit = top ? (left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP) :
            bottom ? (left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM) :
            left ? HTLEFT : right ? HTRIGHT : HTNOWHERE;
    }
    *out = hit; return GTY_OK;
}
static gty_status gty_app_frame_maximum(gty_app *app, MINMAXINFO *limits) {
    if (limits == NULL) return GTY_INVALID_ARGUMENT;
    HMONITOR monitor = MonitorFromWindow(app->window,MONITOR_DEFAULTTONEAREST);
    MONITORINFO info = {0}; info.cbSize = sizeof(info);
    if (monitor == NULL || !GetMonitorInfoW(monitor,&info)) return GTY_DEPENDENCY_ERROR;
    int64_t x = (int64_t)info.rcWork.left-info.rcMonitor.left, y = (int64_t)info.rcWork.top-info.rcMonitor.top;
    int64_t width = (int64_t)info.rcWork.right-info.rcWork.left, height = (int64_t)info.rcWork.bottom-info.rcWork.top;
    if (x < LONG_MIN || x > LONG_MAX || y < LONG_MIN || y > LONG_MAX ||
        width <= 0 || width > LONG_MAX || height <= 0 || height > LONG_MAX) return GTY_CAPACITY_EXCEEDED;
    limits->ptMaxPosition = (POINT){(LONG)x,(LONG)y}; limits->ptMaxSize = (POINT){(LONG)width,(LONG)height}; return GTY_OK;
}
static gty_status gty_app_frame_prepare(gty_app *app, bool decorations, gty_app_frame_plan *out) {
    gty_app_frame_plan plan = {.change = decorations != app->native_decorations,.decorations = decorations};
    if (!plan.change) { *out = plan; return GTY_OK; }
    SetLastError(ERROR_SUCCESS); LONG_PTR old = GetWindowLongPtrW(app->window,GWL_STYLE);
    if (old == 0 && GetLastError() != ERROR_SUCCESS) return GTY_DEPENDENCY_ERROR;
    plan.style = ((DWORD)(ULONG_PTR)old & ~(DWORD)(WS_OVERLAPPEDWINDOW|WS_POPUP)) | gty_app_frame_style(decorations);
    if (IsZoomed(app->window)) {
        gty_status status = gty_app_frame_work(app->window,&plan.outer); if (status != GTY_OK) return status;
        if (decorations) {
            int x,y; status = gty_app_frame_edges(app->window,&x,&y); if (status != GTY_OK) return status;
            status = gty_app_frame_box((int64_t)plan.outer.left-x,(int64_t)plan.outer.top-y,
                (int64_t)plan.outer.right+x,(int64_t)plan.outer.bottom+y,&plan.outer);
            if (status != GTY_OK) return status;
        }
    } else {
        RECT client,frame; POINT origin = {0,0};
        if (!GetClientRect(app->window,&client) || !ClientToScreen(app->window,&origin)) return GTY_DEPENDENCY_ERROR;
        gty_status status = gty_app_frame_extents(decorations,client.right,client.bottom,GetDpiForWindow(app->window),&frame);
        if (status != GTY_OK) return status;
        status = gty_app_frame_box((int64_t)origin.x+frame.left,(int64_t)origin.y+frame.top,
            (int64_t)origin.x+frame.right,(int64_t)origin.y+frame.bottom,&plan.outer);
        if (status != GTY_OK) return status;
    }
    *out = plan; return GTY_OK;
}
/* Caller fences synchronous size/DPI reentry and stops the surface on failure. */
static gty_status gty_app_frame_apply(gty_app *app, const gty_app_frame_plan *plan) {
    if (!plan->change) return GTY_OK;
    app->native_decorations = plan->decorations;
    SetLastError(ERROR_SUCCESS);
    LONG_PTR previous = SetWindowLongPtrW(app->window,GWL_STYLE,(LONG_PTR)plan->style);
    if (previous == 0 && GetLastError() != ERROR_SUCCESS) return GTY_DEPENDENCY_ERROR;
    if (!gty_window_accept_work(&app->lifecycle) || app->window == NULL) return GTY_CLOSED;
    if (!SetWindowPos(app->window,NULL,plan->outer.left,plan->outer.top,
        plan->outer.right-plan->outer.left,plan->outer.bottom-plan->outer.top,
        SWP_FRAMECHANGED|SWP_NOACTIVATE|SWP_NOZORDER)) return GTY_DEPENDENCY_ERROR;
    return GTY_OK;
}
