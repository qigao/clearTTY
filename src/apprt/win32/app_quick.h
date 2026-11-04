/* GUI-process ownership only. Delayed intent retains identities and values,
 * never an app/HWND borrow. Control retires native owners after callbacks end. */
static bool gty_app_quick_same(gty_window_token a,gty_window_token b) {
    return a.id == b.id && a.registry == b.registry && a.slot == b.slot;
}
static void gty_app_quick_forget(gty_app *closed) {
    gty_app_process *process = closed->process;
    if (process->quick_pending && gty_app_quick_same(process->quick_pending_target,closed->registry_token))
        process->quick_pending = false; /* Explicit close cancels that visibility intent. */
    if (!gty_app_quick_same(process->quick_target,closed->registry_token)) return;
    process->quick_target = (gty_window_token){0};
    for (size_t i = 0u; i < gty_app_surface_capacity(process); ++i) {
        gty_app *next = gty_app_surface_at(process,i);
        if (next != NULL && next != closed && next->window != NULL && gty_window_accept_work(&next->lifecycle)) {
            process->quick_target = next->registry_token; break;
        }
    }
}
static gty_status gty_app_quick_resolve(gty_app_process *process,gty_window_token token,gty_app **out) {
    gty_window_binding binding;
    gty_status status = gty_window_registry_lookup(process->windows,token,&binding);
    if (status != GTY_OK) return status;
    gty_app *app = binding.owner;
    if (app == NULL || app->window == NULL || !gty_window_accept_work(&app->lifecycle)) return GTY_CLOSED;
    *out = app; return GTY_OK;
}
static bool gty_app_quick_eligible(const gty_app *app) {
    const gty_app_process *process = app->process;
    return !app->drop_active && !process->quick_executing && !process->notification_activating && !process->notification_polling &&
        !process->migrating && !process->restoring && !process->checkpoint_gate.active &&
        !app->lifecycle.opening && !app->config_reloading && !app->applying_appearance && !app->applying_dpi &&
        !app->native_sizing && !app->native_menu_loop && !app->input.composing && !app->vi_transition &&
        !app->selection_capture && !app->mouse_capture && !app->divider_capture && app->tab_drag_id == 0u &&
        app->find_dialog == NULL && app->palette_dialog == NULL && app->rename_dialog == NULL &&
        app->profile_dialog == NULL && app->links_dialog == NULL && !app->hint_loading;
}
static gty_status gty_app_quick_live(const gty_app *app) {
    if (app->lifecycle.failure != GTY_OK) return app->lifecycle.failure;
    if (app->process->control.failure != GTY_OK) return app->process->control.failure;
    return app->window != NULL && gty_window_accept_work(&app->lifecycle) ? GTY_OK : GTY_CLOSED;
}
static gty_status gty_app_quick_tick(gty_app_process *process) {
    if (!process->quick_pending || process->quick_executing || gty_process_stopping(&process->control)) return GTY_OK;
    if (process->control.failure != GTY_OK) return process->control.failure;
    gty_app *app; gty_status status = gty_app_quick_resolve(process,process->quick_pending_target,&app);
    if (status != GTY_OK) return status;
    if (!gty_app_quick_eligible(app)) return GTY_OK;
    bool visible = process->quick_visible;
    process->quick_pending = false; process->quick_executing = true;
    /* ShowWindow reports the PREVIOUS visibility, not success/failure. */
    (void)ShowWindow(app->window,visible ? (IsIconic(app->window) ? SW_RESTORE : SW_SHOWNA) : SW_HIDE);
    status = gty_app_quick_live(app);
    if (status == GTY_OK && (IsWindowVisible(app->window) != 0) != visible) status = GTY_DEPENDENCY_ERROR;
    if (status == GTY_OK && visible) {
        BOOL activated = SetForegroundWindow(app->window);
        status = gty_app_quick_live(app);
        if (status == GTY_OK) {
            process->quick_result = activated ? GTY_APP_QUICK_ACTIVE : GTY_APP_QUICK_INACTIVE;
            if (activated) {
                (void)SetFocus(app->window);
                status = gty_app_quick_live(app);
                if (status == GTY_OK && GetFocus() != app->window) status = GTY_DEPENDENCY_ERROR;
            } else status = gty_app_config_title(app,"shown; activation denied",0u);
        }
    } else if (status == GTY_OK) process->quick_result = GTY_APP_QUICK_HIDDEN;
    process->quick_executing = false;
    return status;
}
static gty_status gty_app_quick_request(gty_app_process *process,unsigned slot) {
    if (slot >= GTY_QUICK_KEY_COUNT) return GTY_INVALID_ARGUMENT;
    if (process->control.failure != GTY_OK) return process->control.failure;
    if (gty_process_stopping(&process->control)) return GTY_CLOSED;
    if (process->quick_target.id == 0u)
        return gty_app_any_surface(process) ? GTY_INVALID_STATE : GTY_OK; /* Last close fences queued input before WM_QUIT. */
    gty_app *app; gty_status status = gty_app_quick_resolve(process,process->quick_target,&app);
    if (status != GTY_OK) return status;
    bool current = process->quick_pending && gty_app_quick_same(process->quick_pending_target,process->quick_target) ?
        process->quick_visible : IsWindowVisible(app->window) && !IsIconic(app->window) && GetForegroundWindow() == app->window;
    process->quick_visible = slot == GTY_QUICK_TOGGLE ? !current : slot == GTY_QUICK_SHOW;
    process->quick_pending_target = process->quick_target; process->quick_pending = true;
    return gty_app_quick_tick(process);
}
/* Native menu/size/common-dialog pumps dispatch without process_next. The same
 * receiver owns both paths; its process borrow ends at native destruction. */
static LRESULT CALLBACK gty_app_quick_receiver(HWND window,UINT message,WPARAM wparam,
    LPARAM lparam,UINT_PTR id,DWORD_PTR context) {
    gty_app_process *process = (gty_app_process *)context;
    if (message == WM_NCDESTROY) (void)RemoveWindowSubclass(window,gty_app_quick_receiver,id);
    if (message == WM_HOTKEY) {
        if (gty_process_stopping(&process->control) || process->control.failure != GTY_OK) return 0;
        unsigned slot;
        gty_status status = gty_win32_hotkeys_decode(&process->hotkeys,wparam,lparam,&slot);
        if (status == GTY_OK) status = gty_app_quick_request(process,slot);
        if (status != GTY_OK) {
            gty_process_record_error(&process->control,status);
            /* A sent callback may have interrupted a blocking GetMessage. */
            if (process->control.running && !PostThreadMessageW(GetCurrentThreadId(),WM_NULL,0u,0))
                gty_process_record_error(&process->control,GTY_DEPENDENCY_ERROR);
        }
        return 0;
    }
    return DefSubclassProc(window,message,wparam,lparam);
}
static gty_status gty_app_quick_start(gty_app_process *process) {
    gty_status status = gty_win32_hotkeys_open(&process->hotkeys,process->quick_keys);
    if (status == GTY_OK && process->hotkeys.window != NULL &&
        !SetWindowSubclass(process->hotkeys.window,gty_app_quick_receiver,1u,(DWORD_PTR)process)) status = GTY_DEPENDENCY_ERROR;
    process->quick_start_failed = status != GTY_OK;
    return status;
}
