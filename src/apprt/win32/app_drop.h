/* One synchronous GUI transaction; no pending queue, retained native handle,
 * Session borrow or shell inference. A refused action leaves the PTYs alive. */
_Static_assert((size_t)GTY_DROP_MAX_BYTES==(size_t)GTY_INPUT_MAX_TEXT_BYTES,"file drops share the input text bound");
static void gty_app_drop(gty_app *app,HDROP drop) {
    if (app->drop_active) { if (drop!=NULL) DragFinish(drop); return; }
    gty_status status=GTY_INVALID_STATE; gty_owned_bytes text={0}; bool handled=false;
    gty_drop_mode mode=GTY_DROP_NONE;
    if (gty_window_accept_work(&app->lifecycle) && app->process->control.failure==GTY_OK &&
        gty_app_quick_eligible(app) && gty_app_active_session(app)!=NULL) {
        status=gty_drop_mode_parse(app->config.window.drop_quoting,&mode);
        if (status==GTY_OK && mode==GTY_DROP_NONE) status=GTY_INVALID_STATE;
        if (status==GTY_OK) {
            app->drop_active=true;
            app->drop_target=gty_session_identity(gty_app_active_session(app));
            stl_allocator allocator={app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
            status=gty_win32_drop_text(allocator,drop,mode,&text);
            if (status==GTY_OK) status=gty_input_action(&app->input,GTY_ACTION_PASTE,text.bytes,&handled);
            if (status==GTY_OK && !handled) status=GTY_INVALID_STATE;
            app->drop_target=(gty_session_token){0}; app->drop_active=false;
        }
    }
    gty_owned_bytes_destroy(&text);
    if (drop!=NULL) DragFinish(drop);
    app->drop_status=status;
    if (status!=GTY_OK && app->window!=NULL && gty_window_accept_work(&app->lifecycle)) {
        char title[160];
        int length=fmt(title,sizeof(title),"ClearTTY | file drop failed: {}",gty_status_string(status));
        gty_status feedback=length>0 && (size_t)length<sizeof(title) && SetWindowTextA(app->window,title)?GTY_OK:GTY_DEPENDENCY_ERROR;
        if (feedback!=GTY_OK) gty_app_input_result(app,feedback);
    }
}
