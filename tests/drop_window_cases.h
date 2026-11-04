group("file drop window integration:") {
    for (unsigned scenario=0u;scenario<2u;++scenario) {
    it("pastes native paths atomically into the original child scenario=%u",scenario) {
        check_equal(startup_tab_command(&f),GTY_OK);
        gty_owned_bytes_destroy(&f.app.command); tstr option_text_12=tstr_format("\"{}\" --drop-session",CLEARTTY_PTY_CHILD_PATH);
        check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),option_text_12,INT_MAX,&f.app.command),GTY_OK); check_not_null(f.app.command.bytes.data);
        f.app.config.window.drop_quoting=vstr_from_cstr("powershell");
        check_equal(gty_app_setup_input(&f.app,NULL),GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_equal(startup_wait_title(f.app.termio,"drop-ready"),GTY_OK);
        check_true((GetWindowLongPtrW(f.app.window,GWL_EXSTYLE)&WS_EX_ACCEPTFILES)!=0);
        gty_session_token original=gty_session_identity(gty_app_active_session(&f.app));
        const wchar_t *paths[]={L"C:\\a b\\\x4e2d\xd83d\xde00.png",L"C:\\it's.txt"};
        startup_drop_switch switcher={.app=&f.app};
        if (scenario==1u) {
            check_equal(gty_app_new_tab(&f.app),GTY_OK);
            check_equal(startup_wait_title(f.app.termio,"drop-ready"),GTY_OK);
            check_equal(gty_app_select_tab(&f.app,0u),GTY_OK);
            gty_action_interceptor_hook hook={&switcher,startup_drop_before,NULL,NULL};
            check_equal(gty_action_chain_add(&f.app.input.actions,hook),GTY_OK);
            check_equal(startup_drop_send(&f.app,paths,2u),GTY_INVALID_STATE);
            check_true(switcher.switched); check_equal(switcher.status,GTY_OK);
            check_not_equal(gty_session_identity(gty_app_active_session(&f.app)).id,original.id);
            check_equal(gty_app_select_tab(&f.app,0u),GTY_OK);
        } else {
            f.app.input.composing=true;
            check_equal(startup_drop_send(&f.app,paths,2u),GTY_INVALID_STATE);
            f.app.input.composing=false;
            static wchar_t large[21841];
            for (size_t i=0u;i<21840u;++i) large[i]=L'x';
            large[0]=L'C'; large[1]=L':'; large[2]=L'\\'; large[21840]=L'\0';
            const wchar_t *oversized[]={large,large,large};
            check_equal(startup_drop_send(&f.app,oversized,3u),GTY_CAPACITY_EXCEEDED);
            const wchar_t *bad[]={L"C:\\valid.txt",L"C:\\bad\ncommand.txt"};
            check_equal(startup_drop_send(&f.app,bad,2u),GTY_INVALID_DATA);
            check_equal(f.app.lifecycle.failure,GTY_OK); check_equal(f.process.control.failure,GTY_OK);
        }
        check_equal(startup_drop_send(&f.app,paths,2u),GTY_OK);
        gty_status received=startup_wait_title(f.app.termio,"drop-plain");
        if (received!=GTY_OK) {
            char observed[2048]={0}; size_t length=0u; uint32_t exit_code=0u;
            gty_status copied=gty_termio_copy_text(f.app.termio,observed,sizeof(observed),&length);
            gty_status exited=gty_termio_poll_exit(f.app.termio,&exit_code);
            capture(observed,"%s"); capture(copied,"%d"); capture(exited,"%d"); capture(exit_code,"%u");
        }
        check_equal(received,GTY_OK);
        check_equal(startup_drop_send(&f.app,paths,2u),GTY_OK);
        check_equal(startup_wait_title(f.app.termio,"drop-complete"),GTY_OK);
        check_equal(gty_session_identity(gty_app_active_session(&f.app)).id,original.id);
        check_false(f.app.drop_active); check_equal(f.app.drop_target.id,UINT64_C(0));
        check_equal(f.app.lifecycle.failure,GTY_OK); check_equal(f.process.control.failure,GTY_OK);
    }
    }
}
