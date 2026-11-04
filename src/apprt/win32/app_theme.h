/* Private GUI color selection/publication. Only value colors cross to the
 * existing resource transaction; committed source recipes never mutate. */
static bool gty_app_config_eligible(const gty_app *app) {
    return !app->config_reloading && !app->applying_appearance && !app->native_sizing && !app->native_menu_loop && !app->lifecycle.opening && !IsIconic(app->window) &&
        app->profile_dialog == NULL && app->links_dialog == NULL && !app->input.composing;
}
static gty_status gty_app_resolve_theme(gty_config *settings, const gty_config_source *source, bool *out_dark) {
    if (settings->app.theme_light.len == 0u) { *out_dark = false; return GTY_OK; }
    bool dark;
    gty_status status = gty_system_theme_query(&dark);
    if (status == GTY_OK) status = gty_config_source_theme(source,dark,&settings->colors,&settings->palette);
    if (status == GTY_OK) *out_dark = dark;
    return status;
}
/* Prepare font/scene/backend candidates, then rebase every retained Session and
 * wait for its first complete frame. Callers publish config only on success.
 * Execution failure can already have adopted resources and follows the existing
 * render fence/quiescence contract, not a rollback guarantee. */
static gty_status gty_app_apply_config_resources(gty_app *app, const gty_config *settings,
    const gty_config_source *source, bool use_active_font) {
    gty_font *font = NULL;
    stl_allocator allocator = {app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
    /* An OS appearance event changes colors only. Clone retained assets rather
     * than admitting a newly edited/deleted font file as part of that event. */
    gty_status status = use_active_font ? gty_font_clone(allocator,app->font,&font) :
        gty_app_load_font(app,settings,source,GetDpiForWindow(app->window),&font);
    gty_termio **sources = NULL; size_t count = 0u, bytes = 0u;
    if (status == GTY_OK) status = gty_app_theme_sources(app,allocator,&sources,&count,&bytes);
    if (status == GTY_OK) {
        RECT client;
        const gty_render_theme theme = {.colors = gty_app_colors(settings),.sources = sources,.count = count};
        if (!GetClientRect(app->window,&client)) status = GTY_DEPENDENCY_ERROR;
        else status = gty_app_resize_theme(app,(uint32_t)client.right,(uint32_t)client.bottom,font,settings,&theme);
    }
    if (sources != NULL) allocator.deallocate(allocator.context,sources,bytes);
    if (app->font != font) gty_font_destroy(font);
    return status;
}
/* Native preference is supplied by the platform query. This operation never
 * reads disk, changes watcher/key ownership or adopts a different source. */
static gty_status gty_app_apply_system_theme(gty_app *app, bool dark) {
    if (app->config.app.theme_light.len == 0u || !gty_app_config_eligible(app)) return GTY_INVALID_STATE;
    if (dark == app->system_dark) return GTY_OK;
    if (app->config.generation == INT_MAX) return GTY_CAPACITY_EXCEEDED;
    gty_config candidate = app->config;
    gty_status status = gty_config_source_theme(app->config_source,dark,&candidate.colors,&candidate.palette);
    if (status != GTY_OK) return status;
    ++candidate.generation;
    app->config_reloading = true;
    status = gty_app_apply_config_resources(app,&candidate,app->config_source,true);
    if (status == GTY_OK) { app->config = candidate; app->system_dark = dark; }
    app->config_reloading = false; return status;
}
static gty_status gty_app_system_theme_tick(gty_app *app) {
    if (!app->system_theme_pending || app->lifecycle.stopping || app->lifecycle.failure != GTY_OK ||
        app->config.app.theme_light.len == 0u || !gty_app_config_eligible(app)) return GTY_OK;
    /* Consume before querying/applying: sent messages during the synchronous
     * resource barrier may set a NEW pending notification, which must survive. */
    app->system_theme_pending = false;
    bool dark;
    gty_status status = gty_system_theme_query(&dark);
    if (status == GTY_OK) status = gty_app_apply_system_theme(app,dark);
    if (status != GTY_OK) (void)gty_app_config_title(app,"system theme failed",0u);
    return status;
}
