#include <cleartty/bootstrap.h>

cleartty_status cleartty_bootstrap_execute(cleartty_bootstrap *bootstrap, cleartty_process_state *process,
    cleartty_bootstrap_backend backend, int *out_exit) {
    if (bootstrap == NULL || process == NULL || out_exit == NULL ||
        !cleartty_bootstrap_backend_valid(&backend)) return CLEARTTY_INVALID_ARGUMENT;
    if (bootstrap->started || process->phase != CLEARTTY_PROCESS_NEW || process->failure != CLEARTTY_OK ||
        process->in_backend || process->running) return CLEARTTY_INVALID_STATE;
    bootstrap->started = true;
    cleartty_process_record_error(process, cleartty_bootstrap_backend_prepare(&backend));
    if (process->failure == CLEARTTY_OK)
        cleartty_process_record_error(process, cleartty_bootstrap_backend_start(&backend));
    cleartty_bootstrap_backend_release_startup(&backend);
    const bool ran = process->failure == CLEARTTY_OK;
    int loop_exit = process->exit_code;
    if (!ran)
        cleartty_process_record_error(process, cleartty_bootstrap_backend_report_error(&backend, process->failure));
    else loop_exit = cleartty_bootstrap_backend_run(&backend);
    cleartty_bootstrap_backend_stop(&backend);
    cleartty_bootstrap_backend_release(&backend);
    /* Native last-window cleanup may publish its teardown code. The completed
     * loop result wins over those scalar notes; cleanup errors still win overall. */
    if (ran) cleartty_process_note_exit(process, loop_exit);
    *out_exit = cleartty_process_exit_status(process);
    return process->failure;
}
