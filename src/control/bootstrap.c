#include <cleartty/bootstrap.h>

gty_status gty_bootstrap_execute(gty_bootstrap *bootstrap, gty_process_state *process,
    gty_bootstrap_backend backend, int *out_exit) {
    if (bootstrap == NULL || process == NULL || out_exit == NULL ||
        !gty_bootstrap_backend_valid(&backend)) return GTY_INVALID_ARGUMENT;
    if (bootstrap->started || process->phase != GTY_PROCESS_NEW || process->failure != GTY_OK ||
        process->in_backend || process->running) return GTY_INVALID_STATE;
    bootstrap->started = true;
    gty_process_record_error(process, gty_bootstrap_backend_prepare(&backend));
    if (process->failure == GTY_OK)
        gty_process_record_error(process, gty_bootstrap_backend_start(&backend));
    gty_bootstrap_backend_release_startup(&backend);
    const bool ran = process->failure == GTY_OK;
    int loop_exit = process->exit_code;
    if (!ran)
        gty_process_record_error(process, gty_bootstrap_backend_report_error(&backend, process->failure));
    else loop_exit = gty_bootstrap_backend_run(&backend);
    gty_bootstrap_backend_stop(&backend);
    gty_bootstrap_backend_release(&backend);
    /* Native last-window cleanup may publish its teardown code. The completed
     * loop result wins over those scalar notes; cleanup errors still win overall. */
    if (ran) gty_process_note_exit(process, loop_exit);
    *out_exit = gty_process_exit_status(process);
    return process->failure;
}
