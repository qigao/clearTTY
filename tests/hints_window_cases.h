/* Inside the existing native Component fixture; no duplicate startup owner. */
group("hint picker integration:") {
it("rejects a missing configured executable before constructing fonts windows or children") {
    check_equal(startup_hint_load(&f.app,"[hint.command]\nsource=hyperlink\naction=command\ntarget=0\nalphabet=ab\nmatches=64\n"
        "executable=C:/__cleartty_no_such__/editor.exe\n"),CLEARTTY_OK);
    f.failure=4u;
    check_equal(app_components_start(component_owner_allocator(&component_memory,app_retained_allocator(&f.process)),&host,&factories,&f.process.components),CLEARTTY_IO_ERROR);
    check_null(f.process.components);check_null(f.app.window);check_equal(f.fonts,0u);check_equal(f.ptys,0u);check_equal(f.renderers,0u);
}
it("routes native label and Enter to copied Chinese after closing UI without leaking Kitty bytes") {
    check_equal(startup_hint_load(&f.app,"[hint.copy]\nsource=regex\npattern=\"A(\xe4\xb8\xad)B\"\naction=copy\ntarget=1\n" HINT_TEST_LIMITS),CLEARTTY_OK);
    tstr command=tstr_format("\"{}\" --browse-keyboard",CLEARTTY_PTY_CHILD_PATH);check_not_null(command);
    cleartty_owned_bytes_destroy(&f.app.command);check_equal(app_fixture_option_take(app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),CLEARTTY_OK);f.failure=4u;
    check_equal(app_setup_input(&f.app,NULL),CLEARTTY_OK);
    check_equal(app_components_start(component_owner_allocator(&component_memory,app_retained_allocator(&f.process)),&host,&factories,&f.process.components),CLEARTTY_OK);
    check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),CLEARTTY_OK);
    check_equal(app_links(&f.app),CLEARTTY_OK);check_false(IsWindowEnabled(f.app.window)!=0);
    hint_probe.app=&f.app;hint_probe.release_source=true;f.app.hint_port=cleartty_hint_port_bind(&hint_probe,&startup_hints_vtable);
    startup_hint_choose(&f.app,1u);check_equal(f.app.hint_status,CLEARTTY_OK);
    HWND label=GetDlgItem(f.app.links_dialog,IDC_HINT_LABEL);
    check_true(IsWindowEnabled(label)!=0);check_true(GetNextDlgTabItem(f.app.links_dialog,GetDlgItem(f.app.links_dialog,IDC_HINT_RULE),FALSE)==label);
    (void)SetFocus(label);
    check_true(PostMessageW(label,WM_CHAR,'a',1)!=0);check_true(PostMessageW(label,WM_KEYDOWN,VK_RETURN,1)!=0);
    check_equal(startup_keyboard_drain(&f.process),CLEARTTY_OK);
    check_null(f.app.links_dialog);check_equal(hint_probe.copies,1u);check_true(hint_probe.closed);
    check_equal(hint_probe.text,"\xe4\xb8\xad");check_true(IsWindowEnabled(f.app.window)!=0);
    cleartty_session *session=app_active_session(&f.app);
    check_equal(cleartty_session_enqueue_input(session,vstr_from_cstr("z")),CLEARTTY_OK);
    check_equal(sync_output_wait_title(f.app.termio,"browse-keyboard-clean"),CLEARTTY_OK);
    check_equal(app_commit(&f.app,vstr_from_cstr("X")),CLEARTTY_OK);
    check_equal(sync_output_wait_title(f.app.termio,"browse-keyboard-done"),CLEARTTY_OK);
}
it("uses prefix-free labels for whole ZWJ targets and rejects partial or invalid selections") {
    check_equal(startup_hint_load(&f.app,"[hint.copy]\nsource=regex\npattern=\"(.)\"\naction=copy\ntarget=1\n" HINT_TEST_LIMITS),CLEARTTY_OK);
    tstr command=tstr_format("\"{}\" --browse-session",CLEARTTY_PTY_CHILD_PATH);check_not_null(command);
    cleartty_owned_bytes_destroy(&f.app.command);check_equal(app_fixture_option_take(app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),CLEARTTY_OK);f.failure=4u;
    check_equal(app_components_start(component_owner_allocator(&component_memory,app_retained_allocator(&f.process)),&host,&factories,&f.process.components),CLEARTTY_OK);
    check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),CLEARTTY_OK);
    check_equal(app_links(&f.app),CLEARTTY_OK);hint_probe.app=&f.app;f.app.hint_port=cleartty_hint_port_bind(&hint_probe,&startup_hints_vtable);
    startup_hint_choose(&f.app,1u);check_equal(f.app.hint_status,CLEARTTY_OK);
    size_t count=app_hint_count(&f.app),chosen=count;
    for(size_t i=0u;i<count;++i) {
        const cleartty_regex_target *target;check_equal(cleartty_regex_snapshot_at(f.app.hint_regex.snapshot,i,&target),CLEARTTY_OK);
        if(vstr_eq(target->text[1],vstr_from_cstr("\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb"))) { chosen=i;break; }
    }
    check_less(chosen,count);char key[CLEARTTY_HINT_MAX_LABEL+1];check_equal(cleartty_hint_label(f.app.hint_rule->config.alphabet,count,chosen,key),CLEARTTY_OK);
    check_greater(strlen(key),(size_t)1u);HWND edit=GetDlgItem(f.app.links_dialog,IDC_HINT_LABEL);
    (void)SendMessageW(edit,WM_CHAR,'x',1);check_equal(f.app.hint_status,CLEARTTY_INVALID_DATA);
    check_false(IsWindowEnabled(GetDlgItem(f.app.links_dialog,IDOK))!=0);
    (void)SendDlgItemMessageW(f.app.links_dialog,IDC_LINKS_LIST,LB_SETCURSEL,chosen,0);
    (void)SendMessageW(f.app.links_dialog,WM_COMMAND,MAKEWPARAM(IDC_LINKS_LIST,LBN_SELCHANGE),0);
    check_equal(f.app.hint_status,CLEARTTY_OK);check_true(IsWindowEnabled(GetDlgItem(f.app.links_dialog,IDOK))!=0);
    wchar_t actual[CLEARTTY_HINT_MAX_LABEL+1];check_equal(GetWindowTextW(edit,actual,CLEARTTY_HINT_MAX_LABEL+1),(int)strlen(key));
    for(size_t i=0u;i<strlen(key);++i) check_equal(actual[i],(wchar_t)key[i]);
    check_true(SetWindowTextW(edit,L"")!=0);
    (void)SendMessageW(edit,WM_CHAR,(WPARAM)(unsigned char)key[0],1);
    check_false(IsWindowEnabled(GetDlgItem(f.app.links_dialog,IDOK))!=0);
    (void)SendMessageW(f.app.links_dialog,WM_COMMAND,IDOK,0);check_equal(hint_probe.copies,0u);check_not_null(f.app.links_dialog);
    for(size_t i=1u;i<strlen(key);++i) (void)SendMessageW(edit,WM_CHAR,(WPARAM)(unsigned char)key[i],1);
    check_equal(SendDlgItemMessageW(f.app.links_dialog,IDC_LINKS_LIST,LB_GETCURSEL,0u,0),(LRESULT)chosen);
    (void)SendMessageW(f.app.links_dialog,WM_COMMAND,IDOK,0);check_equal(hint_probe.copies,1u);
    check_equal(hint_probe.text,"\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb");check_true(hint_probe.closed);
}
it("reports stale output and explicit capacity refusal without terminating the terminal") {
    check_equal(startup_hint_load(&f.app,"[hint.copy]\nsource=regex\npattern=word\naction=copy\ntarget=0\n" HINT_TEST_LIMITS),CLEARTTY_OK);
    tstr command=tstr_format("\"{}\" --browse-session",CLEARTTY_PTY_CHILD_PATH);check_not_null(command);
    cleartty_owned_bytes_destroy(&f.app.command);check_equal(app_fixture_option_take(app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),CLEARTTY_OK);f.failure=4u;
    check_equal(app_components_start(component_owner_allocator(&component_memory,app_retained_allocator(&f.process)),&host,&factories,&f.process.components),CLEARTTY_OK);
    check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),CLEARTTY_OK);
    check_equal(app_links(&f.app),CLEARTTY_OK);hint_probe.app=&f.app;f.app.hint_port=cleartty_hint_port_bind(&hint_probe,&startup_hints_vtable);
    startup_hint_choose(&f.app,1u);check_equal(f.app.hint_status,CLEARTTY_OK);
    check_equal(cleartty_session_enqueue_input(app_active_session(&f.app),vstr_from_cstr("o")),CLEARTTY_OK);
    check_equal(sync_output_wait_title(f.app.termio,"browse-overwritten"),CLEARTTY_OK);
    (void)SendMessageW(f.app.links_dialog,WM_COMMAND,IDOK,0);
    check_equal(f.app.hint_status,CLEARTTY_CLOSED);check_equal(hint_probe.copies,0u);check_not_null(f.app.links_dialog);
    check_equal(f.app.lifecycle.failure,CLEARTTY_OK);check_equal(f.process.control.failure,CLEARTTY_OK);
    check_equal(app_reload_config(&f.app),CLEARTTY_INVALID_STATE);
    (void)SendMessageW(f.app.links_dialog,WM_COMMAND,IDCANCEL,0);check_null(f.app.links_dialog);
    cleartty_config_source_destroy(f.app.config_source);f.app.config_source=NULL;
    check_equal(startup_hint_load(&f.app,"[hint.small]\nsource=regex\npattern=word\naction=copy\ntarget=0\nalphabet=ab\nmatches=64\nwork=1\ntext_bytes=64\nstorage_bytes=1048576\n"),CLEARTTY_OK);
    check_equal(app_links(&f.app),CLEARTTY_OK);startup_hint_choose(&f.app,1u);
    check_equal(f.app.hint_status,CLEARTTY_CAPACITY_EXCEEDED);check_equal(app_hint_count(&f.app),(size_t)0u);
    check_false(IsWindowEnabled(GetDlgItem(f.app.links_dialog,IDOK))!=0);
    check_equal(f.app.lifecycle.failure,CLEARTTY_OK);check_true(IsWindow(f.app.window)!=0);
}
it("expands configured commands using the original Session directory and reports executor errors after UI closes") {
    check_equal(startup_hint_load(&f.app,"[hint.command]\nsource=regex\npattern=\"A(\xe4\xb8\xad)B\"\naction=command\ntarget=1\n" HINT_TEST_LIMITS
        "executable=\"" CLEARTTY_PTY_CHILD_PATH "\"\narg1={1}\narg2={cwd}\n"),CLEARTTY_OK);
    tstr command=tstr_format("\"{}\" --browse-session",CLEARTTY_PTY_CHILD_PATH);check_not_null(command);
    cleartty_owned_bytes_destroy(&f.app.command);check_equal(app_fixture_option_take(app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),CLEARTTY_OK);f.failure=4u;
    check_equal(app_components_start(component_owner_allocator(&component_memory,app_retained_allocator(&f.process)),&host,&factories,&f.process.components),CLEARTTY_OK);
    check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),CLEARTTY_OK);
    check_equal(app_links(&f.app),CLEARTTY_OK);hint_probe.app=&f.app;hint_probe.release_source=true;hint_probe.status=CLEARTTY_IO_ERROR;
    f.app.hint_port=cleartty_hint_port_bind(&hint_probe,&startup_hints_vtable);
    startup_hint_choose(&f.app,1u);check_equal(f.app.hint_status,CLEARTTY_OK);
    check_equal(cleartty_session_enqueue_input(app_active_session(&f.app),vstr_from_cstr("d")),CLEARTTY_OK);
    check_equal(sync_output_wait_title(f.app.termio,"browse-directory"),CLEARTTY_OK);
    (void)SendMessageW(f.app.links_dialog,WM_COMMAND,IDOK,0);
    check_equal(hint_probe.commands,1u);check_true(hint_probe.closed);check_null(f.app.links_dialog);
    check_equal(hint_probe.argument_count,(size_t)2u);check_equal(hint_probe.arguments[0],"\xe4\xb8\xad");
    check_equal(hint_probe.directory,"C:/hint dir");check_equal(hint_probe.arguments[1],hint_probe.directory);check_equal(f.app.hint_status,CLEARTTY_IO_ERROR);
    check_equal(f.app.lifecycle.failure,CLEARTTY_OK);check_equal(f.process.control.failure,CLEARTTY_OK);check_true(IsWindow(f.app.window)!=0);
}
it("refuses a present remote directory without substituting the startup directory or closing the terminal") {
    check_equal(startup_hint_load(&f.app,"[hint.command]\nsource=regex\npattern=word\naction=command\ntarget=0\n" HINT_TEST_LIMITS
        "executable=\"" CLEARTTY_PTY_CHILD_PATH "\"\narg1={0}\n"),CLEARTTY_OK);
    tstr command=tstr_format("\"{}\" --browse-session",CLEARTTY_PTY_CHILD_PATH);check_not_null(command);
    cleartty_owned_bytes_destroy(&f.app.command);check_equal(app_fixture_option_take(app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),CLEARTTY_OK);f.failure=4u;
    check_equal(app_components_start(component_owner_allocator(&component_memory,app_retained_allocator(&f.process)),&host,&factories,&f.process.components),CLEARTTY_OK);
    check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),CLEARTTY_OK);
    check_equal(app_links(&f.app),CLEARTTY_OK);hint_probe.app=&f.app;f.app.hint_port=cleartty_hint_port_bind(&hint_probe,&startup_hints_vtable);
    startup_hint_choose(&f.app,1u);check_equal(f.app.hint_status,CLEARTTY_OK);
    check_equal(cleartty_session_enqueue_input(app_active_session(&f.app),vstr_from_cstr("u")),CLEARTTY_OK);
    check_equal(sync_output_wait_title(f.app.termio,"browse-remote"),CLEARTTY_OK);
    (void)SendMessageW(f.app.links_dialog,WM_COMMAND,IDOK,0);
    check_equal(f.app.hint_status,CLEARTTY_INVALID_DATA);check_equal(hint_probe.commands,0u);
    check_not_null(f.app.links_dialog);check_true(IsWindow(f.app.window)!=0);check_equal(f.app.lifecycle.failure,CLEARTTY_OK);
    (void)SendMessageW(f.app.links_dialog,WM_COMMAND,IDCANCEL,0);check_null(f.app.hint_regex.snapshot);
}
it("selects configured hyperlink open and copy policies while keeping the original HTTP picker available") {
    check_equal(startup_hint_load(&f.app,"[hint.open]\nsource=hyperlink\naction=open\ntarget=0\nalphabet=ab\nmatches=64\n"
        "[hint.copy]\nsource=hyperlink\naction=copy\ntarget=0\nalphabet=ab\nmatches=64\n"),CLEARTTY_OK);
    tstr command=tstr_format("\"{}\" --link-picker",CLEARTTY_PTY_CHILD_PATH);check_not_null(command);
    cleartty_owned_bytes_destroy(&f.app.command);check_equal(app_fixture_option_take(app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),CLEARTTY_OK);f.failure=4u;
    check_equal(app_components_start(component_owner_allocator(&component_memory,app_retained_allocator(&f.process)),&host,&factories,&f.process.components),CLEARTTY_OK);
    check_equal(sync_output_wait_title(f.app.termio,"links-ready"),CLEARTTY_OK);
    check_equal(app_links(&f.app),CLEARTTY_OK);check_equal(f.app.links.snapshot->count,(size_t)2u);
    hint_probe.app=&f.app;f.app.hint_port=cleartty_hint_port_bind(&hint_probe,&startup_hints_vtable);
    startup_hint_choose(&f.app,1u);check_equal(f.app.hint_status,CLEARTTY_OK);
    (void)SendMessageW(f.app.links_dialog,WM_COMMAND,IDOK,0);check_equal(hint_probe.opens,1u);check_true(hint_probe.closed);
    check_equal(hint_probe.text,"https://first.invalid/target");tstr_free(hint_probe.text);hint_probe.text=NULL;
    check_equal(app_links(&f.app),CLEARTTY_OK);startup_hint_choose(&f.app,2u);
    (void)SendMessageW(f.app.links_dialog,WM_COMMAND,IDOK,0);check_equal(hint_probe.copies,1u);
    check_equal(hint_probe.text,"https://first.invalid/target");
}
it("retires hint borrows on active Session changes resize and source-tab destruction") {
    check_equal(startup_hint_load(&f.app,"[hint.copy]\nsource=regex\npattern=word\naction=copy\ntarget=0\n" HINT_TEST_LIMITS),CLEARTTY_OK);
    f.app.config.surface.resize_wait_ms=1000; /* Explicit two-child layout workload. */
    tstr command=tstr_format("\"{}\" --browse-session",CLEARTTY_PTY_CHILD_PATH);check_not_null(command);
    cleartty_owned_bytes_destroy(&f.app.command);check_equal(app_fixture_option_take(app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),CLEARTTY_OK);f.failure=4u;
    check_equal(app_setup_input(&f.app,NULL),CLEARTTY_OK);
    check_equal(app_components_start(component_owner_allocator(&component_memory,app_retained_allocator(&f.process)),&host,&factories,&f.process.components),CLEARTTY_OK);
    check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),CLEARTTY_OK);
    check_equal(app_links(&f.app),CLEARTTY_OK);startup_hint_choose(&f.app,1u);check_not_null(f.app.hint_regex.snapshot);
    check_equal(app_new_tab(&f.app),CLEARTTY_OK);check_null(f.app.links_dialog);check_null(f.app.hint_rule);
    check_null(f.app.hint_regex.snapshot);check_null(f.app.hint_regex.source);check_false(f.app.links_gate.active);
    check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),CLEARTTY_OK);
    check_equal(app_links(&f.app),CLEARTTY_OK);startup_hint_choose(&f.app,1u);check_not_null(f.app.hint_regex.snapshot);
    RECT client;check_true(GetClientRect(f.app.window,&client)!=0);
    check_equal(app_resize(&f.app,(uint32_t)client.right,(uint32_t)client.bottom,NULL,&f.app.config),CLEARTTY_OK);
    check_null(f.app.links_dialog);check_null(f.app.hint_regex.snapshot);check_null(f.app.hint_rule);
    check_equal(app_links(&f.app),CLEARTTY_OK);startup_hint_choose(&f.app,1u);check_not_null(f.app.hint_regex.snapshot);
    check_equal(app_close_tab(&f.app),CLEARTTY_OK);check_equal(f.process.sessions.used,UINT64_C(1));
    check_null(f.app.links_dialog);check_null(f.app.hint_regex.snapshot);check_null(f.app.hint_regex.source);check_null(f.app.hint_rule);
    check_true(IsWindowEnabled(f.app.window)!=0);check_equal(cleartty_config_hint_count(f.app.config_source),(size_t)1u);
}
}
