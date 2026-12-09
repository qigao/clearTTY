group("taskbar progress integration:") {
    for (unsigned scenario=0u;scenario<2u;++scenario) {
    it("publishes originating Session state and cleans native ownership scenario=%u",scenario) {
        int n=fmt(include_directory,sizeof(include_directory),CLEARTTY_TEST_DUMP_DIR "/progress-{}-{}-{}",GetCurrentProcessId(),GetTickCount64(),scenario);
        check_true(n>0 && (size_t)n<sizeof(include_directory));
        check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,include_directory,-1,include_root,1024)>0);
        check_true(CreateDirectoryW(include_root,NULL)!=0); include_root_created=true;
        check_true(startup_path(include_directory,"root.ini",include_files[0]));
        check_true(startup_text(include_files[0],PROGRESS_ROOT)); include_created[0]=true;
        tstr option_text_15=tstr_format("{}/root.ini",include_directory);
        check_equal(app_fixture_option_take(app_retained_allocator(f.app.process),option_text_15,CLEARTTY_CONFIG_MAX_PATH_BYTES,&f.app.config_path),CLEARTTY_OK); check_not_null(f.app.config_path.bytes.data);
        stl_allocator reader=cleartty_heap_allocator();
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),f.app.config_path.bytes,1,app_config_reader,&reader,
            &f.app.config,&f.app.config_source,&f.app.config_error),CLEARTTY_OK);
        check_equal(startup_tab_command(&f),CLEARTTY_OK);
        cleartty_owned_bytes_destroy(&f.app.command);
        tstr option_text_16=tstr_format("\"{}\" --progress-session",CLEARTTY_PTY_CHILD_PATH);
        check_equal(app_fixture_option_take(app_retained_allocator(f.app.process),option_text_16,INT_MAX,&f.app.command),CLEARTTY_OK); check_not_null(f.app.command.bytes.data);
        check_equal(app_setup_input(&f.app,NULL),CLEARTTY_OK);
        check_equal(app_components_start(component_owner_allocator(&component_memory,app_retained_allocator(&f.process)),&host,&factories,&f.process.components),CLEARTTY_OK);
        check_equal(startup_wait_title(f.app.termio,"progress-normal"),CLEARTTY_OK);
        check_equal(startup_progress_ready(&f.app),CLEARTTY_OK);
        check_equal(app_progress_tick(&f.app),CLEARTTY_OK);
        check_true(f.app.taskbar_progress.published); check_equal(f.app.taskbar_progress.presented.percent,37u);
        if (scenario==0u) {
            const char *titles[]={"progress-error","progress-indeterminate","progress-paused","progress-hidden"};
            const unsigned states[]={2u,3u,4u,0u},values[]={63u,0u,88u,0u};
            for (size_t i=0u;i<4u;++i) {
                check_equal(cleartty_session_enqueue_input(app_active_session(&f.app),vstr_from_cstr("n")),CLEARTTY_OK);
                check_equal(startup_wait_title(f.app.termio,titles[i]),CLEARTTY_OK);
                check_equal(app_progress_tick(&f.app),CLEARTTY_OK);
                check_equal((unsigned)f.app.taskbar_progress.presented.state,states[i]); check_equal(f.app.taskbar_progress.presented.percent,values[i]);
            }
            app_close_surface(&f.app); check_null(f.app.window); check_null(f.app.taskbar_progress.window);
            check_equal(f.app.taskbar_progress.thread,(DWORD)0u); check_false(f.app.taskbar_progress.busy);
        } else {
            cleartty_session_token original=cleartty_session_identity(app_active_session(&f.app));
            check_equal(cleartty_session_enqueue_input(app_active_session(&f.app),vstr_from_cstr("n")),CLEARTTY_OK);
            check_equal(startup_wait_title(f.app.termio,"progress-error"),CLEARTTY_OK);
            check_equal(app_new_tab(&f.app),CLEARTTY_OK);
            check_equal(startup_wait_title(f.app.termio,"progress-normal"),CLEARTTY_OK);
            check_equal(app_progress_tick(&f.app),CLEARTTY_OK); check_equal(f.app.taskbar_progress.presented.percent,37u);
            check_equal(app_select_tab(&f.app,0u),CLEARTTY_OK);
            check_equal(app_progress_tick(&f.app),CLEARTTY_OK); check_equal(f.app.taskbar_progress.presented.state,CLEARTTY_PROGRESS_ERROR);
            check_equal(f.app.taskbar_progress.presented.percent,63u);
            f.app.config.window.taskbar_progress=false;
            check_equal(app_progress_tick(&f.app),CLEARTTY_OK); check_equal(f.app.taskbar_progress.presented.state,CLEARTTY_PROGRESS_HIDDEN);
            cleartty_session *session=NULL; cleartty_progress value;
            check_equal(cleartty_session_registry_lookup(f.process.session_registry,original,&session),CLEARTTY_OK);
            check_equal(cleartty_session_progress(session,&value),CLEARTTY_OK); check_equal(value.percent,63u);
            f.app.config.window.taskbar_progress=true;
            check_equal(app_progress_tick(&f.app),CLEARTTY_OK); check_equal(f.app.taskbar_progress.presented.percent,63u);
            check_equal(app_split(&f.app,true),CLEARTTY_OK);
            check_equal(startup_wait_title(f.app.termio,"progress-normal"),CLEARTTY_OK);
            cleartty_session_token detached=cleartty_session_identity(app_active_session(&f.app));
            check_equal(app_progress_tick(&f.app),CLEARTTY_OK); check_equal(f.app.taskbar_progress.presented.percent,37u);
            check_equal(app_detach(&f.app,true),CLEARTTY_OK);
            win32_app *child=app_surface_at(&f.process,1u); check_not_null(child);
            check_equal(cleartty_session_identity(app_active_session(child)).id,detached.id);
            check_equal(startup_progress_ready(child),CLEARTTY_OK);
            check_equal(app_progress_tick(child),CLEARTTY_OK); check_equal(child->taskbar_progress.presented.percent,37u);
            check_equal(app_progress_tick(&f.app),CLEARTTY_OK); check_equal(f.app.taskbar_progress.presented.percent,63u);
            app_close_surface(child); check_null(child->taskbar_progress.window);
            session=NULL; check_not_equal(cleartty_session_registry_lookup(f.process.session_registry,detached,&session),CLEARTTY_OK);
            check_equal(app_progress_tick(&f.app),CLEARTTY_OK); check_equal(f.app.taskbar_progress.presented.percent,63u);
        }
    }
    }
}
