typedef struct startup_quick_probe { bool closed,guarded; } startup_quick_probe;
static startup_quick_probe quick_probe;
static LRESULT CALLBACK startup_quick_close(HWND window,UINT message,WPARAM wparam,
    LPARAM lparam,UINT_PTR id,DWORD_PTR context) {
    startup_quick_probe *p = (startup_quick_probe *)context;
    if (message == WM_NCDESTROY) (void)RemoveWindowSubclass(window,startup_quick_close,id);
    if (message == WM_SHOWWINDOW && wparam != 0u && !p->closed) {
        win32_app *app = (win32_app *)GetWindowLongPtrW(window,GWLP_USERDATA);
        p->closed = true; p->guarded = app->process->quick_executing;
        (void)SendMessageW(window,WM_CLOSE,0u,0);
    }
    return DefSubclassProc(window,message,wparam,lparam);
}
static cleartty_status startup_quick_dispatch(app_process *process,unsigned slot) {
    win32_hotkey key = process->quick_keys[slot];
    if (!PostMessageW(process->hotkeys.window,WM_HOTKEY,slot,MAKELPARAM(key.modifiers,key.key))) return CLEARTTY_DEPENDENCY_ERROR;
    return startup_keyboard_drain(process);
}
#define QUICK_ROOT "[font]\nfile=\"" CLEARTTY_PRIMARY_FONT_PATH "\"\nsize_pt=12\n" \
    "[surface]\nrows=12\ncols=80\nscrollback_lines=32\nresize_wait_ms=3000\n" \
    "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n" \
    "[quick_terminal]\ntoggle_key=Ctrl+Alt+Shift+F11\nshow_key=Ctrl+Alt+Shift+F10\nhide_key=Ctrl+Alt+Shift+F9\n"
