/* GUI-only value geometry/native state. Resource preparation owns and retires
 * its font candidate before entering this native phase, so reentrant closure
 * cannot leave a second local font owner. No new worker or retained view. */
static gty_status gty_app_appearance_prepare(gty_app *app, const gty_config *settings, gty_app_frame_plan *plan) {
    gty_status status = gty_win32_backdrop_check(app->window,gty_app_backdrop_mode(&settings->window));
    return status == GTY_OK ? gty_app_frame_prepare(app,settings->window.decorations,plan) : status;
}
static gty_status gty_app_appearance_live(gty_app *app) {
    if (app->lifecycle.failure != GTY_OK) return app->lifecycle.failure;
    if (app->process->control.failure != GTY_OK) return app->process->control.failure;
    return gty_window_accept_work(&app->lifecycle) && app->window != NULL && app->render_thread != NULL ? GTY_OK : GTY_CLOSED;
}
static gty_status gty_app_appearance_present(gty_app *app, const gty_config *settings) {
    uint64_t frame;
    gty_status status = gty_render_thread_request_frame(app->render_thread,&frame);
    return status == GTY_OK ? gty_render_thread_wait_presented(app->render_thread,frame,(uint32_t)settings->surface.resize_wait_ms) : status;
}
static gty_status gty_app_appearance_flush_dpi(gty_app *app) {
    if (app->appearance_dpi == 0u) return GTY_OK;
    gty_status status = gty_app_appearance_live(app); if (status != GTY_OK) return status;
    UINT dpi = app->appearance_dpi; RECT rect = app->appearance_dpi_rect;
    app->appearance_dpi = 0u;
    status = gty_app_dpi_changed(app,dpi,&rect);
    if (status != GTY_OK) gty_app_surface_failed(app,status);
    return status;
}
static gty_status gty_app_appearance_commit(gty_app *app, const gty_config *settings,
    const gty_app_frame_plan *plan, bool reapply) {
    gty_win32_backdrop mode = gty_app_backdrop_mode(&settings->window);
    bool native = mode != app->native_backdrop || (reapply && mode != GTY_WIN32_BACKDROP_OPAQUE);
    if (reapply) app->backdrop_pending = false;
    if (!native && !plan->change) return GTY_OK;
    gty_status status = gty_app_appearance_live(app); if (status != GTY_OK) return status;
    app->applying_appearance = true;
    if (native) {
        status = gty_win32_backdrop_apply(app->window,app->native_backdrop,mode);
        if (status == GTY_OK) app->native_backdrop = mode;
    }
    if (status == GTY_OK) status = gty_app_appearance_live(app);
    if (status == GTY_OK) status = gty_app_frame_apply(app,plan);
    app->applying_appearance = false;
    if (status == GTY_OK) status = gty_app_appearance_live(app);
    if (status == GTY_OK && plan->change) {
        RECT client;
        if (!GetClientRect(app->window,&client)) status = GTY_DEPENDENCY_ERROR;
        else status = gty_app_resize(app,(uint32_t)client.right,(uint32_t)client.bottom,NULL,settings);
        if (status == GTY_OK) status = gty_app_scrollbar(app);
    }
    if (status == GTY_OK) status = gty_app_appearance_present(app,settings);
    if (status != GTY_OK) gty_app_surface_failed(app,status);
    return status;
}
static gty_status gty_app_backdrop_tick(gty_app *app) {
    if (!app->backdrop_pending || app->lifecycle.stopping || app->lifecycle.failure != GTY_OK || !gty_app_config_eligible(app)) return GTY_OK;
    /* Consume before admission/native calls; a reentrant notification is new. */
    app->backdrop_pending = false;
    gty_app_frame_plan plan;
    gty_status status = gty_app_appearance_prepare(app,&app->config,&plan);
    if (status == GTY_OK) status = gty_app_appearance_commit(app,&app->config,&plan,true);
    if (status == GTY_OK) status = gty_app_appearance_flush_dpi(app);
    if (status != GTY_OK) (void)gty_app_config_title(app,"window composition failed",0u);
    return status;
}
