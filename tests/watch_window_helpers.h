static cleartty_status startup_watch_generation(win32_app *app, int generation) {
    ULONGLONG deadline = GetTickCount64()+4000u;
    do {
        (void)SendMessageW(app->window,WM_TIMER,1u,0);
        if (app->lifecycle.failure != CLEARTTY_OK) return app->lifecycle.failure;
        if (app->config.generation == generation) return CLEARTTY_OK;
        Sleep(10u);
    } while (GetTickCount64() < deadline);
    return CLEARTTY_TIMEOUT;
}
static cleartty_status startup_watch_quiet(win32_app *app, int generation) {
    for (unsigned i = 0u; i < 20u; ++i) {
        (void)SendMessageW(app->window,WM_TIMER,1u,0);
        if (app->lifecycle.failure != CLEARTTY_OK) return app->lifecycle.failure;
        if (app->config.generation != generation) return CLEARTTY_INVALID_STATE;
        Sleep(10u);
    }
    return CLEARTTY_OK;
}
