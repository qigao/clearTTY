static gty_status startup_notification_wait(gty_app_process *process,uint64_t source) {
    ULONGLONG until=GetTickCount64()+3000u;
    do {
        gty_status status=gty_app_notification_tick(process);
        if (status!=GTY_OK) return status;
        if (process->notification.registered && process->notification_source.id==source) return GTY_OK;
        status=startup_keyboard_drain(process); if (status!=GTY_OK) return status;
        Sleep(10u);
    } while (GetTickCount64()<until);
    return GTY_TIMEOUT;
}
static gty_status startup_notification_click(gty_app_process *process,UINT uid) {
    if (!PostMessageW(process->notification.window,GTY_WIN32_NOTIFICATION_MESSAGE,uid,NIN_BALLOONUSERCLICK)) return GTY_DEPENDENCY_ERROR;
    gty_status status=startup_keyboard_drain(process);
    return status==GTY_OK?gty_app_notification_tick(process):status;
}
