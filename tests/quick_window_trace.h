/* Observe real fixture-owned callbacks without changing their native state. */
static struct { bool enabled,seen; UINT message; uint64_t window_id; cleartty_status status; DWORD error;
    HWND caret_before,focus_before,window; bool keyboard_failed,gui_ok; } quick_trace;
static LRESULT CALLBACK startup_quick_observe(HWND window,UINT message,WPARAM wparam,
    LPARAM lparam,UINT_PTR id,DWORD_PTR context) {
    (void)context;
    win32_app *app = (win32_app *)GetWindowLongPtrW(window,GWLP_USERDATA);
    GUITHREADINFO gui = {0}; gui.cbSize = sizeof(gui);
    BOOL gui_ok = message == WM_KILLFOCUS ? GetGUIThreadInfo(GetCurrentThreadId(),&gui) : FALSE;
    if (message == WM_NCDESTROY) (void)RemoveWindowSubclass(window,startup_quick_observe,id);
    LRESULT result = DefSubclassProc(window,message,wparam,lparam);
    if (app != NULL && !quick_trace.seen && app->lifecycle.failure != CLEARTTY_OK) {
        quick_trace.seen = true; quick_trace.message = message; quick_trace.window_id = app->registry_token.id;
        quick_trace.status = app->lifecycle.failure; quick_trace.error = GetLastError();
        quick_trace.caret_before = gui.hwndCaret; quick_trace.focus_before = gui.hwndFocus;
        quick_trace.window = window; quick_trace.keyboard_failed = app->keyboard.failed;
        quick_trace.gui_ok = gui_ok != 0;
    }
    return result;
}
