group("file drop window integration:") {
    for (unsigned scenario=0u;scenario<2u;++scenario) {
    it("pastes native paths atomically into the original child scenario=%u",scenario) {
        check_equal(startup_tab_command(&f),CLEARTTY_OK);
        cleartty_owned_bytes_destroy(&f.app.command); tstr option_text_12=tstr_format("\"{}\" --drop-session",CLEARTTY_PTY_CHILD_PATH);
        check_equal(app_fixture_option_take(app_retained_allocator(f.app.process),option_text_12,INT_MAX,&f.app.command),CLEARTTY_OK); check_not_null(f.app.command.bytes.data);
        f.app.config.window.drop_quoting=vstr_from_cstr("powershell");
        check_equal(app_setup_input(&f.app,NULL),CLEARTTY_OK);
        check_equal(app_components_start(component_owner_allocator(&component_memory,app_retained_allocator(&f.process)),&host,&factories,&f.process.components),CLEARTTY_OK);
        check_equal(startup_wait_title(f.app.termio,"drop-ready"),CLEARTTY_OK);
        check_true((GetWindowLongPtrW(f.app.window,GWL_EXSTYLE)&WS_EX_ACCEPTFILES)!=0);
        cleartty_session_token original=cleartty_session_identity(app_active_session(&f.app));
        const wchar_t *paths[]={L"C:\\a b\\\x4e2d\xd83d\xde00.png",L"C:\\it's.txt"};
        startup_drop_switch switcher={.app=&f.app};
        if (scenario==1u) {
            check_equal(app_new_tab(&f.app),CLEARTTY_OK);
            check_equal(startup_wait_title(f.app.termio,"drop-ready"),CLEARTTY_OK);
            check_equal(app_select_tab(&f.app,0u),CLEARTTY_OK);
            cleartty_action_interceptor_hook hook={&switcher,startup_drop_before,NULL,NULL};
            check_equal(cleartty_action_chain_add(&f.app.input.actions,hook),CLEARTTY_OK);
            check_equal(startup_drop_send(&f.app,paths,2u),CLEARTTY_INVALID_STATE);
            check_true(switcher.switched); check_equal(switcher.status,CLEARTTY_OK);
            check_not_equal(cleartty_session_identity(app_active_session(&f.app)).id,original.id);
            check_equal(app_select_tab(&f.app,0u),CLEARTTY_OK);
        } else {
            f.app.input.composing=true;
            check_equal(startup_drop_send(&f.app,paths,2u),CLEARTTY_INVALID_STATE);
            f.app.input.composing=false;
            static wchar_t large[21841];
            for (size_t i=0u;i<21840u;++i) large[i]=L'x';
            large[0]=L'C'; large[1]=L':'; large[2]=L'\\'; large[21840]=L'\0';
            const wchar_t *oversized[]={large,large,large};
            check_equal(startup_drop_send(&f.app,oversized,3u),CLEARTTY_CAPACITY_EXCEEDED);
            const wchar_t *bad[]={L"C:\\valid.txt",L"C:\\bad\ncommand.txt"};
            check_equal(startup_drop_send(&f.app,bad,2u),CLEARTTY_INVALID_DATA);
            check_equal(f.app.lifecycle.failure,CLEARTTY_OK); check_equal(f.process.control.failure,CLEARTTY_OK);
        }
        check_equal(startup_drop_send(&f.app,paths,2u),CLEARTTY_OK);
        cleartty_status received=startup_wait_title(f.app.termio,"drop-plain");
        if (received!=CLEARTTY_OK) {
            char observed[2048]={0}; size_t length=0u; uint32_t exit_code=0u;
            cleartty_status copied=cleartty_termio_copy_text(f.app.termio,observed,sizeof(observed),&length);
            cleartty_status exited=cleartty_termio_poll_exit(f.app.termio,&exit_code);
            capture(observed,"%s"); capture(copied,"%d"); capture(exited,"%d"); capture(exit_code,"%u");
        }
        check_equal(received,CLEARTTY_OK);
        check_equal(startup_drop_send(&f.app,paths,2u),CLEARTTY_OK);
        check_equal(startup_wait_title(f.app.termio,"drop-complete"),CLEARTTY_OK);
        check_equal(cleartty_session_identity(app_active_session(&f.app)).id,original.id);
        check_false(f.app.drop_active); check_equal(f.app.drop_target.id,UINT64_C(0));
        check_equal(f.app.lifecycle.failure,CLEARTTY_OK); check_equal(f.process.control.failure,CLEARTTY_OK);
    }
    }
}
