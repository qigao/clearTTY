/* Detach clones the real immutable config owner; a synthetic config value
 * without source ownership is deliberately inadmissible. */
#define PROGRESS_ROOT "[font]\nfile=\"" CLEARTTY_PRIMARY_FONT_PATH "\"\nsize_pt=12\n" \
    "[surface]\nrows=12\ncols=80\nscrollback_lines=32\nresize_wait_ms=3000\n" \
    "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n"
/* Native shell acknowledgement is required, never fabricated by these cases. */
static cleartty_status startup_progress_ready(win32_app *app) {
    (void)ShowWindow(app->window,SW_SHOWNOACTIVATE);
    ULONGLONG until=GetTickCount64()+5000u;
    do {
        cleartty_status status=startup_keyboard_drain(app->process);
        if (status!=CLEARTTY_OK) return status;
        if (app->taskbar_progress.window==app->window) return CLEARTTY_OK;
        Sleep(10u);
    } while (GetTickCount64()<until);
    return CLEARTTY_TIMEOUT;
}
