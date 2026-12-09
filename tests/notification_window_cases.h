group("desktop notification integration:") {
    for (unsigned scenario=0u;scenario<3u;++scenario) {
    it("retains originating Session through notification click and lifecycle scenario=%u",scenario) {
        int n=fmt(include_directory,sizeof(include_directory),CLEARTTY_TEST_DUMP_DIR "/notice-{}-{}-{}",GetCurrentProcessId(),GetTickCount64(),scenario);
        check_true(n>0 && (size_t)n<sizeof(include_directory));
        check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,include_directory,-1,include_root,1024)>0);
        check_true(CreateDirectoryW(include_root,NULL)!=0); include_root_created=true;
        check_true(startup_path(include_directory,"root.ini",include_files[0]));
        check_true(startup_text(include_files[0],PROGRESS_ROOT "[notifications]\ndesktop=true\ncommand_finished=always\ncommand_min_duration_ms=0\n")); include_created[0]=true;
        tstr option_text_13=tstr_format("{}/root.ini",include_directory);
        check_equal(app_fixture_option_take(app_retained_allocator(f.app.process),option_text_13,CLEARTTY_CONFIG_MAX_PATH_BYTES,&f.app.config_path),CLEARTTY_OK); check_not_null(f.app.config_path.bytes.data);
        stl_allocator reader=cleartty_heap_allocator();
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),f.app.config_path.bytes,1,app_config_reader,&reader,
            &f.app.config,&f.app.config_source,&f.app.config_error),CLEARTTY_OK);
        check_equal(startup_tab_command(&f),CLEARTTY_OK); cleartty_owned_bytes_destroy(&f.app.command);
        tstr option_text_14=tstr_format("\"{}\" --notification-session",CLEARTTY_PTY_CHILD_PATH);
        check_equal(app_fixture_option_take(app_retained_allocator(f.app.process),option_text_14,INT_MAX,&f.app.command),CLEARTTY_OK); check_not_null(f.app.command.bytes.data);
        check_equal(app_setup_input(&f.app,NULL),CLEARTTY_OK);
        check_equal(app_components_start(component_owner_allocator(&component_memory,app_retained_allocator(&f.process)),&host,&factories,&f.process.components),CLEARTTY_OK);
        check_equal(startup_wait_title(f.app.termio,"notification-first"),CLEARTTY_OK);
        cleartty_session_token original=cleartty_session_identity(app_active_session(&f.app));
        check_equal(startup_notification_wait(&f.process,original.id),CLEARTTY_OK);
        HWND receiver=f.process.notification.window; UINT first=f.process.notification.uid;
        check_not_equal(first,0u); check_not_null(receiver);
        if (scenario==0u) {
            check_equal(cleartty_session_enqueue_input(app_active_session(&f.app),vstr_from_cstr("n")),CLEARTTY_OK);
            check_equal(startup_wait_title(f.app.termio,"notification-second"),CLEARTTY_OK);
            check_equal(app_notification_tick(&f.process),CLEARTTY_OK); check_equal(f.process.notification.uid,first);
            check_equal(startup_notification_click(&f.process,first),CLEARTTY_OK);
            check_true(f.process.notification_result==APP_NOTIFICATION_ACTIVE || f.process.notification_result==APP_NOTIFICATION_INACTIVE);
            check_equal(cleartty_session_identity(app_active_session(&f.app)).id,original.id);
            check_equal(startup_notification_wait(&f.process,original.id),CLEARTTY_OK);
            UINT second=f.process.notification.uid; check_greater(second,first);
            check_equal(startup_notification_click(&f.process,first),CLEARTTY_OK); check_equal(f.process.notification.uid,second);
            f.process.notification.deadline_ms=0u;
            check_equal(app_notification_tick(&f.process),CLEARTTY_OK); check_false(f.process.notification.registered);
            check_equal(f.process.notification_activation.id,UINT64_C(0));
        } else {
            check_equal(app_new_tab(&f.app),CLEARTTY_OK);
            check_equal(startup_wait_title(f.app.termio,"notification-first"),CLEARTTY_OK);
            cleartty_session_token other=cleartty_session_identity(app_active_session(&f.app));
            check_not_equal(other.id,original.id);
            if (scenario==1u) {
                check_equal(app_select_tab(&f.app,0u),CLEARTTY_OK);
                check_equal(app_detach(&f.app,false),CLEARTTY_OK);
                win32_app *child=app_surface_at(&f.process,1u); check_not_null(child);
                check_equal(cleartty_session_identity(app_active_session(child)).id,original.id);
                (void)SendMessageW(child->window,WM_ENTERMENULOOP,0u,0);
                check_equal(startup_notification_click(&f.process,first),CLEARTTY_OK);
                check_equal(f.process.notification_activation.id,original.id); check_false(f.process.notification.registered);
                (void)SendMessageW(child->window,WM_EXITMENULOOP,0u,0);
                check_equal(app_notification_tick(&f.process),CLEARTTY_OK);
                check_equal(f.process.notification_activation.id,UINT64_C(0));
                check_equal(cleartty_session_identity(app_active_session(child)).id,original.id);
                check_equal(cleartty_session_identity(app_active_session(&f.app)).id,other.id);
                check_true(IsWindowVisible(child->window)!=0); check_true(f.process.notification.window==receiver);
            } else {
                check_equal(app_select_tab(&f.app,0u),CLEARTTY_OK); check_equal(app_close_tab(&f.app),CLEARTTY_OK);
                check_equal(cleartty_session_identity(app_active_session(&f.app)).id,other.id);
                check_equal(startup_notification_click(&f.process,first),CLEARTTY_OK);
                check_equal(f.process.notification_result,APP_NOTIFICATION_CANCELED);
                check_equal(f.process.notification_activation.id,UINT64_C(0));
                check_equal(cleartty_session_identity(app_active_session(&f.app)).id,other.id);
                check_true(!f.process.notification.registered || f.process.notification.uid!=first);
            }
        }
    }
    }
}
