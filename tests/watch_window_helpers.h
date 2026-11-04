static gty_status startup_watch_generation(gty_app *app, int generation) {
    ULONGLONG deadline = GetTickCount64()+4000u;
    do {
        (void)SendMessageW(app->window,WM_TIMER,1u,0);
        if (app->lifecycle.failure != GTY_OK) return app->lifecycle.failure;
        if (app->config.generation == generation) return GTY_OK;
        Sleep(10u);
    } while (GetTickCount64() < deadline);
    return GTY_TIMEOUT;
}
static gty_status startup_watch_quiet(gty_app *app, int generation) {
    for (unsigned i = 0u; i < 20u; ++i) {
        (void)SendMessageW(app->window,WM_TIMER,1u,0);
        if (app->lifecycle.failure != GTY_OK) return app->lifecycle.failure;
        if (app->config.generation != generation) return GTY_INVALID_STATE;
        Sleep(10u);
    }
    return GTY_OK;
}
