/* Private GUI reload ownership. Included after config/key path helpers; no
 * dependency view survives a build/parse call. Active/candidate watches are
 * separate app-owned resources, retired by reload or window quiescence. */
static gty_status gty_app_build_watch(gty_app *app, const gty_config *settings,
    const gty_config_source *source, const char *key_path, bool archived,
    gty_file_watch **out, bool *out_changed) {
    if (!settings->app.watch_config) { *out_changed = false; return GTY_OK; }
    size_t count = gty_config_source_file_count(source);
    if (count == 0u || count > GTY_CONFIG_MAX_FILES || *out != NULL) return GTY_INVALID_STATE;
    gty_file_watch_input inputs[GTY_CONFIG_MAX_FILES+1u];
    for (size_t i = 0u; i < count; ++i) {
        const gty_config_file *file;
        gty_status status = gty_config_source_file_at(source,i,&file);
        if (status != GTY_OK) return status;
        inputs[i] = (gty_file_watch_input){file->path,GTY_CONFIG_MAX_SOURCE_BYTES};
    }
    if (key_path != NULL) inputs[count] = (gty_file_watch_input){vstr_from_cstr(key_path),GTY_INPUT_MAX_KEY_SOURCE_BYTES};
    stl_allocator allocator = {app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
    gty_status status = gty_file_watch_create(allocator,inputs,count+(key_path != NULL ? 1u : 0u),
        (size_t)settings->app.watch_directories_max,GTY_CONFIG_MAX_SOURCE_BYTES+GTY_INPUT_MAX_KEY_SOURCE_BYTES,out);
    if (status != GTY_OK) return status;
    bool changed = false;
    if (!archived) for (size_t i = 0u; i < count; ++i) {
        const gty_config_file *expected; gty_file_watch_snapshot actual;
        status = gty_config_source_file_at(source,i,&expected);
        if (status != GTY_OK) return status;
        status = gty_file_watch_snapshot_at(*out,i,&actual);
        if (status != GTY_OK) return status;
        if (expected->device != actual.device || expected->object != actual.object || expected->object_high != actual.object_high ||
            !vstr_eq(expected->text,actual.text)) changed = true;
    }
    *out_changed = changed; return GTY_OK;
}
static gty_status gty_app_watch_keys(gty_file_watch *watch, const gty_config_source *source, gty_keybind_table *out) {
    gty_file_watch_snapshot file;
    gty_status status = gty_file_watch_snapshot_at(watch,gty_config_source_file_count(source),&file);
    return status == GTY_OK ? gty_input_parse_keys(file.text,out) : status;
}
static gty_status gty_app_activate_watch(gty_app *app) {
    gty_status status = gty_app_build_watch(app,&app->config,app->config_source,app->keybind_path.bytes.data,
        app->config_from_snapshot,&app->config_watch,&app->watch_initial_change);
    if (status == GTY_OK) app->watch_state = (gty_config_watch_state){0};
    if (status != GTY_OK || !app->config.app.watch_config || app->keybind_path.bytes.data == NULL || app->config_from_snapshot) return status;
    gty_keybind_table keys;
    status = gty_keybind_table_init(&keys,gty_app_default_bindings,sizeof(gty_app_default_bindings)/sizeof(*gty_app_default_bindings));
    if (status == GTY_OK) status = gty_app_watch_keys(app->config_watch,app->config_source,&keys);
    if (status == GTY_OK) { app->input.keys = keys; app->input.prefix_pending = false; }
    return status;
}
