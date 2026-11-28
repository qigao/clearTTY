#ifndef CLEARTTY_TEST_HINT_WINDOW_HELPERS_H
#define CLEARTTY_TEST_HINT_WINDOW_HELPERS_H
typedef struct startup_hint_probe {
    gty_app *app;
    unsigned copies,opens,commands;
    bool closed,release_source;
    gty_status status;
    tstr text,directory,arguments[GTY_HINT_MAX_ARGUMENTS];
    size_t argument_count;
} startup_hint_probe;
static void startup_hint_observe(startup_hint_probe *probe) {
    probe->closed=probe->app->links_dialog==NULL && probe->app->hint_rule==NULL &&
        probe->app->hint_regex.snapshot==NULL && probe->app->links.snapshot==NULL;
    if(probe->release_source) {
        /* Keep the fixture's explicit font view live while retiring the INI
         * owner. No borrowed hint/config strings may enter this callback. */
        probe->app->config.font.file=vstr_from_cstr(CLEARTTY_PRIMARY_FONT_PATH);
        gty_config_source_destroy(probe->app->config_source);probe->app->config_source=NULL;
    }
}
static gty_status startup_hint_copy(void *context,vstr text) {
    startup_hint_probe *probe=context;++probe->copies;startup_hint_observe(probe);
    probe->text=tstr_from_v(text);return probe->text==NULL ? GTY_OUT_OF_MEMORY:probe->status;
}
static gty_status startup_hint_open(void *context,vstr text) {
    startup_hint_probe *probe=context;++probe->opens;startup_hint_observe(probe);
    probe->text=tstr_from_v(text);return probe->text==NULL ? GTY_OUT_OF_MEMORY:probe->status;
}
static gty_status startup_hint_command(void *context,const gty_hint_plan *plan) {
    startup_hint_probe *probe=context;++probe->commands;startup_hint_observe(probe);
    probe->directory=tstr_from_v(plan->directory.bytes);probe->argument_count=plan->argument_count;
    if(probe->directory==NULL) return GTY_OUT_OF_MEMORY;
    for(size_t i=0u;i<plan->argument_count;++i) {
        probe->arguments[i]=tstr_from_v(plan->arguments[i].bytes);if(probe->arguments[i]==NULL) return GTY_OUT_OF_MEMORY;
    }
    return probe->status;
}
CMETA_LOCAL const gty_hint_port_vtable startup_hints_vtable = {
    .implementation = "startup_hints", .capabilities = 0u,
    .copy=startup_hint_copy,.open=startup_hint_open,.command=startup_hint_command};
static void startup_hint_reset(startup_hint_probe *probe) {
    tstr_free(probe->text);tstr_free(probe->directory);
    for(size_t i=0u;i<GTY_HINT_MAX_ARGUMENTS;++i) tstr_free(probe->arguments[i]);
    *probe=(startup_hint_probe){0};
}
static gty_status startup_hint_read(void *context,vstr parent,vstr name,size_t max_bytes,gty_config_file *out) {
    (void)name;if(parent.len!=0u) return GTY_INVALID_DATA;
    const char *text=context;size_t length=strlen(text);if(length>max_bytes) return GTY_CAPACITY_EXCEEDED;
    gty_config_file file={.path=vstr_from_cstr("C:/hints-test/root.ini"),.text=vstr_from_cstr(text),.device=1u,.object=1u};
    return gty_config_file_copy(gty_heap_allocator(),&file,out);
}
static gty_status startup_hint_load(gty_app *app,const char *body) {
    tstr text=tstr_format("[font]\nfile=\"{}\"\n{}",CLEARTTY_PRIMARY_FONT_PATH,body);
    if(text==NULL) return GTY_OUT_OF_MEMORY;
    gty_config parsed;gty_status status=gty_config_load(gty_heap_allocator(),gty_heap_allocator(),vstr_from_cstr("root.ini"),1,startup_hint_read,text,
        &parsed,&app->config_source,&app->config_error);
    if(status==GTY_OK) { parsed.limits=app->config.limits;parsed.surface=app->config.surface;app->config=parsed; }
    tstr_free(text);return status;
}
static void startup_hint_choose(gty_app *app,size_t choice) {
    (void)SendDlgItemMessageW(app->links_dialog,GTY_IDC_HINT_RULE,CB_SETCURSEL,choice,0);
    (void)SendMessageW(app->links_dialog,WM_COMMAND,MAKEWPARAM(GTY_IDC_HINT_RULE,CBN_SELCHANGE),
        (LPARAM)GetDlgItem(app->links_dialog,GTY_IDC_HINT_RULE));
}
#define HINT_TEST_LIMITS "alphabet=ab\nmatches=64\nwork=65536\ntext_bytes=65536\nstorage_bytes=1048576\n"
#endif
