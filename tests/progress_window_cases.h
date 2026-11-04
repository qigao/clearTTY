group("taskbar progress integration:") {
    for (unsigned scenario=0u;scenario<2u;++scenario) {
    it("publishes originating Session state and cleans native ownership scenario=%u",scenario) {
        int n=fmt(include_directory,sizeof(include_directory),CLEARTTY_TEST_DUMP_DIR "/progress-{}-{}-{}",GetCurrentProcessId(),GetTickCount64(),scenario);
        check_true(n>0 && (size_t)n<sizeof(include_directory));
        check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,include_directory,-1,include_root,1024)>0);
        check_true(CreateDirectoryW(include_root,NULL)!=0); include_root_created=true;
        check_true(startup_path(include_directory,"root.ini",include_files[0]));
        check_true(startup_text(include_files[0],GTY_PROGRESS_ROOT)); include_created[0]=true;
        tstr option_text_15=tstr_format("{}/root.ini",include_directory);
        check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),option_text_15,GTY_CONFIG_MAX_PATH_BYTES,&f.app.config_path),GTY_OK); check_not_null(f.app.config_path.bytes.data);
        stl_allocator reader=gty_heap_allocator();
        check_equal(gty_config_load(gty_heap_allocator(),gty_heap_allocator(),f.app.config_path.bytes,1,gty_app_config_reader,&reader,
            &f.app.config,&f.app.config_source,&f.app.config_error),GTY_OK);
        check_equal(startup_tab_command(&f),GTY_OK);
        gty_owned_bytes_destroy(&f.app.command);
        tstr option_text_16=tstr_format("\"{}\" --progress-session",CLEARTTY_PTY_CHILD_PATH);
        check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),option_text_16,INT_MAX,&f.app.command),GTY_OK); check_not_null(f.app.command.bytes.data);
        check_equal(gty_app_setup_input(&f.app,NULL),GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_equal(startup_wait_title(f.app.termio,"progress-normal"),GTY_OK);
        check_equal(startup_progress_ready(&f.app),GTY_OK);
        check_equal(gty_app_progress_tick(&f.app),GTY_OK);
        check_true(f.app.taskbar_progress.published); check_equal(f.app.taskbar_progress.presented.percent,37u);
        if (scenario==0u) {
            const char *titles[]={"progress-error","progress-indeterminate","progress-paused","progress-hidden"};
            const unsigned states[]={2u,3u,4u,0u},values[]={63u,0u,88u,0u};
            for (size_t i=0u;i<4u;++i) {
                check_equal(gty_session_enqueue_input(gty_app_active_session(&f.app),vstr_from_cstr("n")),GTY_OK);
                check_equal(startup_wait_title(f.app.termio,titles[i]),GTY_OK);
                check_equal(gty_app_progress_tick(&f.app),GTY_OK);
                check_equal((unsigned)f.app.taskbar_progress.presented.state,states[i]); check_equal(f.app.taskbar_progress.presented.percent,values[i]);
            }
            gty_app_close_surface(&f.app); check_null(f.app.window); check_null(f.app.taskbar_progress.window);
            check_equal(f.app.taskbar_progress.thread,(DWORD)0u); check_false(f.app.taskbar_progress.busy);
        } else {
            gty_session_token original=gty_session_identity(gty_app_active_session(&f.app));
            check_equal(gty_session_enqueue_input(gty_app_active_session(&f.app),vstr_from_cstr("n")),GTY_OK);
            check_equal(startup_wait_title(f.app.termio,"progress-error"),GTY_OK);
            check_equal(gty_app_new_tab(&f.app),GTY_OK);
            check_equal(startup_wait_title(f.app.termio,"progress-normal"),GTY_OK);
            check_equal(gty_app_progress_tick(&f.app),GTY_OK); check_equal(f.app.taskbar_progress.presented.percent,37u);
            check_equal(gty_app_select_tab(&f.app,0u),GTY_OK);
            check_equal(gty_app_progress_tick(&f.app),GTY_OK); check_equal(f.app.taskbar_progress.presented.state,GTY_PROGRESS_ERROR);
            check_equal(f.app.taskbar_progress.presented.percent,63u);
            f.app.config.window.taskbar_progress=false;
            check_equal(gty_app_progress_tick(&f.app),GTY_OK); check_equal(f.app.taskbar_progress.presented.state,GTY_PROGRESS_HIDDEN);
            gty_session *session=NULL; gty_progress value;
            check_equal(gty_session_registry_lookup(f.process.session_registry,original,&session),GTY_OK);
            check_equal(gty_session_progress(session,&value),GTY_OK); check_equal(value.percent,63u);
            f.app.config.window.taskbar_progress=true;
            check_equal(gty_app_progress_tick(&f.app),GTY_OK); check_equal(f.app.taskbar_progress.presented.percent,63u);
            check_equal(gty_app_split(&f.app,true),GTY_OK);
            check_equal(startup_wait_title(f.app.termio,"progress-normal"),GTY_OK);
            gty_session_token detached=gty_session_identity(gty_app_active_session(&f.app));
            check_equal(gty_app_progress_tick(&f.app),GTY_OK); check_equal(f.app.taskbar_progress.presented.percent,37u);
            check_equal(gty_app_detach(&f.app,true),GTY_OK);
            gty_app *child=gty_app_surface_at(&f.process,1u); check_not_null(child);
            check_equal(gty_session_identity(gty_app_active_session(child)).id,detached.id);
            check_equal(startup_progress_ready(child),GTY_OK);
            check_equal(gty_app_progress_tick(child),GTY_OK); check_equal(child->taskbar_progress.presented.percent,37u);
            check_equal(gty_app_progress_tick(&f.app),GTY_OK); check_equal(f.app.taskbar_progress.presented.percent,63u);
            gty_app_close_surface(child); check_null(child->taskbar_progress.window);
            session=NULL; check_not_equal(gty_session_registry_lookup(f.process.session_registry,detached,&session),GTY_OK);
            check_equal(gty_app_progress_tick(&f.app),GTY_OK); check_equal(f.app.taskbar_progress.presented.percent,63u);
        }
    }
    }
}
