static cleartty_status startup_notification_wait(app_process *process,uint64_t source) {
    ULONGLONG until=GetTickCount64()+3000u;
    do {
        cleartty_status status=app_notification_tick(process);
        if (status!=CLEARTTY_OK) return status;
        if (process->notification.registered && process->notification_source.id==source) return CLEARTTY_OK;
        status=startup_keyboard_drain(process); if (status!=CLEARTTY_OK) return status;
        Sleep(10u);
    } while (GetTickCount64()<until);
    return CLEARTTY_TIMEOUT;
}
static cleartty_status startup_notification_click(app_process *process,UINT uid) {
    if (!PostMessageW(process->notification.window,WIN32_NOTIFICATION_MESSAGE,uid,NIN_BALLOONUSERCLICK)) return CLEARTTY_DEPENDENCY_ERROR;
    cleartty_status status=startup_keyboard_drain(process);
    return status==CLEARTTY_OK?app_notification_tick(process):status;
}
