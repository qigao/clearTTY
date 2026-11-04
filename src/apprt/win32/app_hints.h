#ifndef CLEARTTY_APP_HINTS_H
#define CLEARTTY_APP_HINTS_H
/* Private GUI owner; included after app/allocator/clipboard/lifecycle helpers. */
static gty_status gty_native_hint_copy(void *context,vstr text) { return gty_app_clipboard_write(context,text); }
static gty_status gty_native_hint_open(void *context,vstr uri) {
    gty_app *app=context;return gty_hyperlink_open(uri,app->window,gty_win32_open_uri);
}
static gty_status gty_native_hint_command(void *context,const gty_hint_plan *plan) {
    gty_app *app=context;stl_allocator allocator={app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
    return gty_hint_command_launch(allocator,plan);
}
CMETA_IMPLEMENTS(gty_hint_port,gty_native_hints,0u,
    .copy=gty_native_hint_copy,.open=gty_native_hint_open,.command=gty_native_hint_command);

static gty_status gty_app_hint_wide(gty_app *app,vstr text,wchar_t **out,size_t *bytes) {
    if(text.len>GTY_REGEX_SNAPSHOT_MAX_TEXT+GTY_HINT_MAX_LABEL+8u || !vstr_utf8_valid(text)) return GTY_CAPACITY_EXCEEDED;
    int units=text.len==0u ? 0:MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data,(int)text.len,NULL,0);
    if(units==0 && text.len!=0u) return GTY_INVALID_DATA;
    size_t size=((size_t)units+1u)*sizeof(wchar_t);void *storage=NULL;
    stl_status allocated=gty_app_cpu_allocate(app->process,size,&storage);
    if(allocated!=STL_OK) return allocated==STL_OUT_OF_MEMORY ? GTY_OUT_OF_MEMORY:
        allocated==STL_CAPACITY_EXCEEDED ? GTY_CAPACITY_EXCEEDED:GTY_DEPENDENCY_ERROR;
    wchar_t *wide=storage;
    if(units!=0 && MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data,(int)text.len,wide,units)!=units) {
        gty_app_cpu_deallocate(app->process,storage,size);return GTY_INVALID_DATA;
    }
    wide[units]=L'\0';*out=wide;*bytes=size;return GTY_OK;
}
static gty_status gty_app_hint_text(gty_app *app,int control,vstr value) {
    wchar_t *wide;size_t bytes;gty_status status=gty_app_hint_wide(app,value,&wide,&bytes);
    if(status!=GTY_OK) return status;
    bool set=SetDlgItemTextW(app->links_dialog,control,wide)!=0;
    gty_app_cpu_deallocate(app->process,wide,bytes);return set ? GTY_OK:GTY_DEPENDENCY_ERROR;
}
static size_t gty_app_hint_count(gty_app *app) {
    if(app->hint_rule!=NULL && app->hint_rule->source==GTY_HINT_REGEX) return gty_regex_snapshot_count(app->hint_regex.snapshot);
    return app->links.snapshot==NULL ? 0u:app->links.snapshot->count;
}
static gty_status gty_app_hint_target(gty_app *app,size_t index,vstr *out) {
    if(index>=gty_app_hint_count(app)) return GTY_INVALID_ARGUMENT;
    if(app->hint_rule!=NULL && app->hint_rule->source==GTY_HINT_REGEX) {
        const gty_regex_target *target;gty_status status=gty_regex_snapshot_at(app->hint_regex.snapshot,index,&target);
        if(status!=GTY_OK) return status;
        vstr value=target->text[app->hint_rule->target];if(value.len==0u) return GTY_INVALID_DATA;*out=value;
    } else *out=app->links.snapshot->targets[index].uri;
    return GTY_OK;
}
static gty_status gty_app_hint_preview(gty_app *app) {
    vstr value={0};
    if(gty_app_hint_count(app)!=0u) {
        LRESULT index=SendDlgItemMessageW(app->links_dialog,GTY_IDC_LINKS_LIST,LB_GETCURSEL,0u,0);
        if(index<0) return GTY_INVALID_STATE;
        gty_status status=gty_app_hint_target(app,(size_t)index,&value);if(status!=GTY_OK) return status;
    }
    return gty_app_hint_text(app,GTY_IDC_LINKS_TARGET,value);
}
static gty_status gty_app_hint_report(gty_app *app,gty_status status) {
    app->hint_status=status;
    const char *message=status==GTY_OK ?
        (gty_app_hint_count(app)==0u ? "No targets in the viewport.":"Type a label or select a target; Enter executes; Esc closes."):
        status==GTY_CLOSED ? "Target expired. Select a rule again.":gty_status_string(status);
    /* Reporting a refused resource must not request that same resource again.
     * These authored ASCII diagnostics have a fixed independent native bound. */
    wchar_t wide[128];int units=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,message,-1,wide,128);
    if(units<=0) return GTY_INVALID_DATA;
    return SetDlgItemTextW(app->links_dialog,GTY_IDC_LINKS_STATUS,wide) ? GTY_OK:GTY_DEPENDENCY_ERROR;
}
static gty_status gty_app_hint_catalog(gty_app *app) {
    HWND combo=GetDlgItem(app->links_dialog,GTY_IDC_HINT_RULE);
    if(SendMessageW(combo,CB_ADDSTRING,0u,(LPARAM)L"Links (HTTP/S)")<0) return GTY_OUT_OF_MEMORY;
    for(size_t i=0u;i<gty_config_hint_count(app->config_source);++i) {
        const gty_hint_rule *rule;gty_status status=gty_config_hint_at(app->config_source,i,&rule);
        if(status!=GTY_OK) return status;
        wchar_t *wide;size_t bytes;status=gty_app_hint_wide(app,rule->config.id,&wide,&bytes);
        if(status!=GTY_OK) return status;
        LRESULT added=SendMessageW(combo,CB_ADDSTRING,0u,(LPARAM)wide);
        gty_app_cpu_deallocate(app->process,wide,bytes);if(added<0) return GTY_OUT_OF_MEMORY;
    }
    if(SendMessageW(combo,CB_SETCURSEL,0u,0)==CB_ERR) return GTY_DEPENDENCY_ERROR;
    (void)SendDlgItemMessageW(app->links_dialog,GTY_IDC_HINT_LABEL,EM_SETLIMITTEXT,GTY_HINT_MAX_LABEL,0);
    (void)EnableWindow(GetDlgItem(app->links_dialog,GTY_IDC_HINT_LABEL),FALSE);return GTY_OK;
}
static gty_status gty_app_hint_choose(gty_app *app) {
    LRESULT selected=SendDlgItemMessageW(app->links_dialog,GTY_IDC_HINT_RULE,CB_GETCURSEL,0u,0);
    if(selected<0) return GTY_INVALID_STATE;
    const gty_hint_rule *rule=NULL;
    gty_status status=selected==0 ? GTY_OK:gty_config_hint_at(app->config_source,(size_t)selected-1u,&rule);
    if(status!=GTY_OK) return status;
    app->hint_loading=true;app->hint_rule=rule;
    gty_session_links_reset(&app->links);gty_session_regex_reset(&app->hint_regex);
    (void)SendDlgItemMessageW(app->links_dialog,GTY_IDC_LINKS_LIST,LB_RESETCONTENT,0u,0);
    if(!SetDlgItemTextW(app->links_dialog,GTY_IDC_HINT_LABEL,L"")) status=GTY_DEPENDENCY_ERROR;
    (void)EnableWindow(GetDlgItem(app->links_dialog,GTY_IDC_HINT_LABEL),rule!=NULL);
    if(status==GTY_OK) {
        if(rule!=NULL && rule->source==GTY_HINT_REGEX)
            status=gty_session_regex_capture(gty_app_active_session(app),rule->pattern,rule->pattern_length,rule->limits,&app->hint_regex);
        else {
            status=gty_session_links_capture(gty_app_active_session(app),&app->links);
            if(status==GTY_OK && rule!=NULL && app->links.snapshot->count>rule->limits.matches) status=GTY_CAPACITY_EXCEEDED;
        }
    }
    size_t count=gty_app_hint_count(app);
    for(size_t i=0u;status==GTY_OK && i<count;++i) {
        vstr value;status=gty_app_hint_target(app,i,&value);if(status!=GTY_OK) break;
        gty_owned_bytes labelled={0};
        if(rule!=NULL) {
            char label[GTY_HINT_MAX_LABEL+1];status=gty_hint_label(rule->config.alphabet,count,i,label);
            if(status!=GTY_OK) break;
            const vstr fields[]={vstr_from_cstr(label),value};
            stl_allocator allocator={app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
            status=gty_win32_text_allocate(allocator,2u,fields,2u,GTY_REGEX_SNAPSHOT_MAX_TEXT+GTY_HINT_MAX_LABEL+2u,&labelled);
            if(status==GTY_OK) status=gty_win32_text_complete(&labelled,
                fmt((char *)labelled.bytes.data,labelled.bytes.len+1u,"{}  {}",fields[0],fields[1]));
            if(status!=GTY_OK) break;
            value=labelled.bytes;
        }
        wchar_t *wide;size_t bytes;status=gty_app_hint_wide(app,value,&wide,&bytes);gty_owned_bytes_destroy(&labelled);
        if(status!=GTY_OK) break;
        LRESULT added=SendDlgItemMessageW(app->links_dialog,GTY_IDC_LINKS_LIST,LB_ADDSTRING,0u,(LPARAM)wide);
        gty_app_cpu_deallocate(app->process,wide,bytes);if(added<0) status=GTY_OUT_OF_MEMORY;
    }
    if(status!=GTY_OK) {
        gty_session_links_reset(&app->links);gty_session_regex_reset(&app->hint_regex);
        (void)SendDlgItemMessageW(app->links_dialog,GTY_IDC_LINKS_LIST,LB_RESETCONTENT,0u,0);count=0u;
    } else if(count!=0u && SendDlgItemMessageW(app->links_dialog,GTY_IDC_LINKS_LIST,LB_SETCURSEL,0u,0)==LB_ERR) status=GTY_DEPENDENCY_ERROR;
    (void)EnableWindow(GetDlgItem(app->links_dialog,IDOK),status==GTY_OK && count!=0u);
    if(status==GTY_OK) status=gty_app_hint_preview(app);
    else (void)SetDlgItemTextW(app->links_dialog,GTY_IDC_LINKS_TARGET,L"");
    app->hint_loading=false;gty_status report=gty_app_hint_report(app,status);
    return report==GTY_OK ? status:report;
}
static gty_status gty_app_hint_label_input(gty_app *app) {
    if(app->hint_loading || app->hint_rule==NULL || gty_app_hint_count(app)==0u) return GTY_OK;
    (void)EnableWindow(GetDlgItem(app->links_dialog,IDOK),FALSE);
    wchar_t wide[GTY_HINT_MAX_LABEL+2];
    UINT length=GetDlgItemTextW(app->links_dialog,GTY_IDC_HINT_LABEL,wide,GTY_HINT_MAX_LABEL+2);
    if(length>GTY_HINT_MAX_LABEL) return GTY_INVALID_DATA;
    char label[GTY_HINT_MAX_LABEL+1];
    for(UINT i=0u;i<length;++i) { if(wide[i]>127u) return GTY_INVALID_DATA;label[i]=(char)wide[i]; }
    gty_hint_label_state state;gty_status status=gty_hint_label_resolve(app->hint_rule->config.alphabet,
        gty_app_hint_count(app),vstr_from_buf(label,(size_t)length),&state);
    if(status!=GTY_OK) { (void)EnableWindow(GetDlgItem(app->links_dialog,IDOK),FALSE);return status; }
    bool selected=state.possible && (state.complete || length==0);
    (void)EnableWindow(GetDlgItem(app->links_dialog,IDOK),selected);
    if(selected && SendDlgItemMessageW(app->links_dialog,GTY_IDC_LINKS_LIST,LB_SETCURSEL,length==0 ? 0u:state.index,0)==LB_ERR) return GTY_DEPENDENCY_ERROR;
    if(selected) status=gty_app_hint_preview(app);
    if(status==GTY_OK) status=gty_app_hint_report(app,GTY_OK);return status;
}
static gty_status gty_app_hint_select(gty_app *app) {
    LRESULT index=SendDlgItemMessageW(app->links_dialog,GTY_IDC_LINKS_LIST,LB_GETCURSEL,0u,0);
    if(index<0 || (size_t)index>=gty_app_hint_count(app)) return GTY_INVALID_STATE;
    char label[GTY_HINT_MAX_LABEL+1];
    gty_status status=gty_hint_label(app->hint_rule->config.alphabet,gty_app_hint_count(app),(size_t)index,label);
    if(status!=GTY_OK) return status;
    app->hint_loading=true;status=gty_app_hint_text(app,GTY_IDC_HINT_LABEL,vstr_from_cstr(label));app->hint_loading=false;
    if(status==GTY_OK) status=gty_app_hint_preview(app);
    (void)EnableWindow(GetDlgItem(app->links_dialog,IDOK),status==GTY_OK);
    if(status==GTY_OK) status=gty_app_hint_report(app,GTY_OK);return status;
}
static gty_status gty_app_hint_directory(stl_allocator allocator,gty_session *session,gty_owned_bytes *out) {
    if (!gty_allocator_valid(allocator) || out==NULL) return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(out)) return GTY_INVALID_STATE;
    gty_shell_directory directory;gty_status status=gty_session_directory(session,&directory);
    if(status!=GTY_OK) return status;
    vstr selected;
    if(directory.path_length==0u) {
        status=gty_session_launch_directory(session,&selected);if(status!=GTY_OK) return status;
    } else {
        vstr host=vstr_from_buf(directory.host,directory.host_length);
        bool local=host.len==0u || vstr_ieq(host,vstr_from_cstr("localhost"));
        if(!local) {
            wchar_t reported[GTY_SHELL_HOST_MAX_BYTES+1],machine[256];
            int units=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,host.data,(int)host.len,reported,GTY_SHELL_HOST_MAX_BYTES);
            if(units<=0) return GTY_INVALID_DATA;
            DWORD count=256u;if(!GetComputerNameW(machine,&count)) return GTY_DEPENDENCY_ERROR;
            int same=CompareStringOrdinal(reported,units,machine,(int)count,TRUE);if(same==0) return GTY_DEPENDENCY_ERROR;
            local=same==CSTR_EQUAL;count=256u;
            if(!GetComputerNameExW(ComputerNameDnsFullyQualified,machine,&count)) return GTY_DEPENDENCY_ERROR;
            same=CompareStringOrdinal(reported,units,machine,(int)count,TRUE);if(same==0) return GTY_DEPENDENCY_ERROR;
            local=local || same==CSTR_EQUAL;
        }
        vstr path=vstr_from_buf(directory.path,directory.path_length);
        bool native=path.len>=4u && path.data[0]=='/' && path.data[2]==':' && path.data[3]=='/' &&
            ((path.data[1]>='A' && path.data[1]<='Z') || (path.data[1]>='a' && path.data[1]<='z'));
        if(!local || !native) return GTY_INVALID_DATA;selected=vstr_sub(path,1u,path.len-1u);
    }
    if(selected.len==0u) return GTY_INVALID_STATE;
    return gty_owned_bytes_copy(allocator,selected,GTY_SHELL_PATH_MAX_BYTES,out);
}
static gty_status gty_app_hint_open(gty_app *app) {
    if(app->hint_rule==NULL || !IsWindowEnabled(GetDlgItem(app->links_dialog,IDOK))) return GTY_INVALID_STATE;
    const gty_hint_rule *rule=app->hint_rule;gty_session *session=gty_app_active_session(app);
    LRESULT selected=SendDlgItemMessageW(app->links_dialog,GTY_IDC_LINKS_LIST,LB_GETCURSEL,0u,0);
    if(selected<0 || (size_t)selected>=gty_app_hint_count(app)) return GTY_INVALID_STATE;
    if(session!=(rule->source==GTY_HINT_REGEX ? app->hint_regex.source:app->links.source)) return GTY_INVALID_STATE;
    vstr groups[GTY_REGEX_MAX_CAPTURES+1]={0};const gty_regex_target *target;
    gty_status status=GTY_OK;
    if(rule->source==GTY_HINT_REGEX) {
        status=gty_regex_snapshot_at(app->hint_regex.snapshot,(size_t)selected,&target);
        if(status==GTY_OK) memcpy(groups,target->text,sizeof(groups));
    } else groups[0]=app->links.snapshot->targets[selected].uri;
    gty_owned_bytes directory={0};
    if(status==GTY_OK && rule->action==GTY_HINT_COMMAND) status=gty_app_hint_directory(gty_app_retained_allocator(app->process),session,&directory);
    gty_hint_plan plan={0};gty_regex_opening opening={0};gty_link_uri uri={0};
    if(status==GTY_OK) status=gty_hint_plan_create(gty_app_retained_allocator(app->process),rule,groups,directory.bytes,&plan);
    gty_owned_bytes_destroy(&directory);
    if(status==GTY_OK) {
        if(rule->source==GTY_HINT_REGEX) {
            status=gty_session_regex_take(&app->hint_regex,session,(size_t)selected,&opening);
            if(status==GTY_OK && opening.snapshot==NULL) status=GTY_CLOSED;
        } else {
            status=gty_session_links_prepare_open(gty_app_retained_allocator(app->process),&app->links,session,(size_t)selected,&uri);
            if(status==GTY_OK && uri.uri.data==NULL) status=GTY_CLOSED;
        }
    }
    gty_regex_opening_reset(&opening);gty_link_uri_destroy(&uri);
    if(status==GTY_OK) {
        /* Native callbacks can pump messages. No config/Session/Screen text
         * borrow is used after closing this transient UI. */
        gty_hint_port port=app->hint_port;
        if(!DestroyWindow(app->links_dialog)) status=GTY_DEPENDENCY_ERROR;
        else status=gty_hint_plan_execute(&plan,port);
    }
    gty_hint_plan_reset(&plan);return status;
}
#endif
