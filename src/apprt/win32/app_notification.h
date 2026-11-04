/* Process GUI only. All delayed targets are Session identities, never borrows. */
static gty_status gty_app_notification_find(gty_app_process *process,gty_session_token token,
    gty_app **out_app,size_t *out_tab,gty_termio **out_io) {
    gty_session *session=NULL;
    gty_status status=gty_session_registry_lookup(process->session_registry,token,&session);
    if (status!=GTY_OK) return status==GTY_INVALID_STATE?GTY_CLOSED:status;
    for (size_t w=0u;w<gty_app_surface_capacity(process);++w) {
        gty_app *app=gty_app_surface_at(process,w);
        if (app==NULL || app->window==NULL || !gty_window_accept_work(&app->lifecycle)) continue;
        for (size_t t=0u;t<app->tab_set.model.count;++t) for (size_t p=0u;p<GTY_SPLIT_MAX_PANES;++p)
            if (app->tab_set.items[t].owners[p]==session) {
                *out_app=app; *out_tab=t; *out_io=gty_session_io(session); return GTY_OK;
            }
    }
    return GTY_CLOSED;
}
static gty_status gty_app_notification_still(gty_app_process *process,gty_session_token token,
    gty_app *expected,bool focused) {
    if (process->control.failure!=GTY_OK) return process->control.failure;
    gty_app *app=NULL; size_t tab; gty_termio *io=NULL;
    gty_status status=gty_app_notification_find(process,token,&app,&tab,&io);
    if (status!=GTY_OK) return status;
    if (app!=expected || tab!=gty_app_active_tab(app) ||
        (focused && gty_session_identity(gty_app_active_session(app)).id!=token.id)) return GTY_CLOSED;
    return GTY_OK;
}
static gty_status gty_app_notification_activate(gty_app_process *process) {
    gty_session_token token=process->notification_activation;
    gty_app *app=NULL; size_t tab; gty_termio *io=NULL;
    gty_status status=gty_app_notification_find(process,token,&app,&tab,&io);
    if (status==GTY_CLOSED) {
        process->notification_activation=(gty_session_token){0}; process->notification_result=GTY_APP_NOTIFICATION_CANCELED; return GTY_OK;
    }
    if (status!=GTY_OK) return status;
    /* polling is our own outer guard; all other GUI/native gates still apply. */
    process->notification_polling=false;
    bool eligible=gty_app_quick_eligible(app);
    process->notification_polling=true;
    if (!eligible) return GTY_OK;
    process->notification_activation=(gty_session_token){0}; process->notification_activating=true;
    status=gty_app_select_tab(app,tab);
    if (status==GTY_OK) status=gty_app_notification_still(process,token,app,false);
    if (status==GTY_OK) {
        /* Re-resolve the Session borrow after tab-selection native callbacks. */
        gty_app *current=NULL;
        status=gty_app_notification_find(process,token,&current,&tab,&io);
        if (status==GTY_OK && current!=app) status=GTY_CLOSED;
        if (status==GTY_OK) status=gty_app_focus_pane(app,io);
    }
    if (status==GTY_OK) status=gty_app_notification_still(process,token,app,true);
    if (status==GTY_OK) {
        (void)ShowWindow(app->window,IsIconic(app->window)?SW_RESTORE:SW_SHOWNA);
        status=gty_app_notification_still(process,token,app,true);
    }
    if (status==GTY_OK) {
        BOOL activated=SetForegroundWindow(app->window);
        status=gty_app_notification_still(process,token,app,true);
        if (status==GTY_OK) {
            process->notification_result=activated?GTY_APP_NOTIFICATION_ACTIVE:GTY_APP_NOTIFICATION_INACTIVE;
            if (activated) {
                (void)SetFocus(app->window);
                status=gty_app_notification_still(process,token,app,true);
                if (status==GTY_OK && GetFocus()!=app->window) status=GTY_DEPENDENCY_ERROR;
            } else status=gty_app_config_title(app,"notification shown; activation denied",0u);
        }
    }
    process->notification_activating=false;
    if (status==GTY_CLOSED) { process->notification_result=GTY_APP_NOTIFICATION_CANCELED; return GTY_OK; }
    return status;
}
static LRESULT CALLBACK gty_app_notification_receiver(HWND window,UINT message,WPARAM wparam,
    LPARAM lparam,UINT_PTR id,DWORD_PTR context) {
    gty_app_process *process=(gty_app_process *)context;
    if (message==WM_NCDESTROY) (void)RemoveWindowSubclass(window,gty_app_notification_receiver,id);
    if (gty_process_stopping(&process->control) || process->control.failure!=GTY_OK)
        return DefSubclassProc(window,message,wparam,lparam);
    if (message==WM_CLOSE) return 0; /* Only process teardown owns this hidden receiver. */
    if (message==process->notification.restart_message && message!=0u) {
        gty_status status=gty_win32_notification_restart(&process->notification);
        process->notification_source=(gty_session_token){0}; process->notification_click=process->notification_end=false;
        if (status!=GTY_OK) gty_process_record_error(&process->control,status);
        return 0;
    }
    if (message==GTY_WIN32_NOTIFICATION_MESSAGE) {
        if (process->notification.registered && wparam==process->notification.uid) {
            if ((UINT)lparam==NIN_BALLOONUSERCLICK) {
                if (GetTickCount64()<process->notification.deadline_ms) process->notification_click=true;
                else process->notification_end=true;
            } else if ((UINT)lparam==NIN_BALLOONTIMEOUT || (UINT)lparam==NIN_BALLOONHIDE) process->notification_end=true;
        }
        return 0;
    }
    return DefSubclassProc(window,message,wparam,lparam);
}
static gty_status gty_app_notification_service(gty_app_process *process) {
    if (process->notification.registered) {
        gty_app *source_app=NULL; size_t source_tab; gty_termio *source_io=NULL;
        gty_status lookup=gty_app_notification_find(process,process->notification_source,&source_app,&source_tab,&source_io);
        if (lookup!=GTY_OK && lookup!=GTY_CLOSED) return lookup;
        bool stale=lookup==GTY_CLOSED;
        bool expired=GetTickCount64()>=process->notification.deadline_ms;
        if (process->notification_click || process->notification_end || stale || expired) {
            gty_session_token token=process->notification_source;
            bool clicked=process->notification_click && !stale;
            gty_status status=gty_win32_notification_clear(&process->notification);
            if (status!=GTY_OK) return status;
            process->notification_source=(gty_session_token){0}; process->notification_click=process->notification_end=false;
            if (clicked) process->notification_activation=token;
            else if (stale) process->notification_result=GTY_APP_NOTIFICATION_CANCELED;
        }
    }
    if (process->notification_activation.id!=0u) return gty_app_notification_activate(process);
    if (process->notification.registered) return GTY_OK;
    /* Locate the next identity without a second container/index or ID recycling. */
    gty_session *first=NULL,*next=NULL; gty_app *first_app=NULL,*next_app=NULL;
    uint64_t first_id=0u,next_id=0u;
    for (size_t w=0u;w<gty_app_surface_capacity(process);++w) {
        gty_app *app=gty_app_surface_at(process,w);
        if (app==NULL || app->window==NULL || app->lifecycle.opening || !gty_window_accept_work(&app->lifecycle)) continue;
        for (size_t t=0u;t<app->tab_set.model.count;++t) for (size_t p=0u;p<GTY_SPLIT_MAX_PANES;++p) {
            gty_session *session=app->tab_set.items[t].owners[p]; if (session==NULL) continue;
            uint64_t identity=gty_session_identity(session).id;
            if (first==NULL || identity<first_id) { first=session;first_id=identity;first_app=app; }
            if (identity>process->notification_cursor && (next==NULL || identity<next_id)) { next=session;next_id=identity;next_app=app; }
        }
    }
    if (next==NULL) { next=first;next_id=first_id;next_app=first_app; }
    if (next==NULL) return GTY_OK;
    process->notification_cursor=next_id;
    gty_notification value;
    gty_status status=gty_session_notification(next,&value);
    if (status==GTY_TIMEOUT) return GTY_OK;
    if (status!=GTY_OK) return status;
    gty_session_token token=gty_session_identity(next);
    if (value.unfocused_only && GetForegroundWindow()==next_app->window &&
        gty_session_identity(gty_app_active_session(next_app)).id==token.id) return GTY_OK;
    if (process->notification.window==NULL) {
        status=gty_win32_notification_open(&process->notification);
        if (status==GTY_OK && !SetWindowSubclass(process->notification.window,gty_app_notification_receiver,1u,(DWORD_PTR)process)) status=GTY_DEPENDENCY_ERROR;
        if (status!=GTY_OK) return status;
    }
    process->notification_source=token;
    status=gty_win32_notification_show(&process->notification,&value,GetTickCount64());
    if (status==GTY_CLOSED) { process->notification_source=(gty_session_token){0}; return GTY_OK; }
    if (status==GTY_OK) process->notification_source=token;
    return status;
}
static gty_status gty_app_notification_tick(gty_app_process *process) {
    if (process->notification_polling || process->notification_activating || process->migrating || process->restoring ||
        gty_process_stopping(&process->control)) return GTY_OK;
    if (process->control.failure!=GTY_OK) return process->control.failure;
    process->notification_polling=true;
    gty_status status=gty_app_notification_service(process);
    process->notification_polling=false; return status;
}
