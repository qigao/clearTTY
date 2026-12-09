#ifndef CLEARTTY_BOOTSTRAP_H
#define CLEARTTY_BOOTSTRAP_H

#include <cleartty/process.h>

#define CLEARTTY_BOOTSTRAP_METHODS(X, I) \
    X(I, R0, cleartty_status, prepare, _) \
    X(I, R0, cleartty_status, start, _) \
    X(I, V0, void, release_startup, _) \
    X(I, R1, cleartty_status, report_error, cleartty_status, status) \
    X(I, R0, int, run, _) \
    X(I, V0, void, stop, _) \
    X(I, V0, void, release, _)
CMETA_INTERFACE(cleartty_bootstrap_backend, CLEARTTY_BOOTSTRAP_METHODS);

/* Single-use GUI-owner guard, initially {0}; no live copy or restart. This owns
 * no graph/configuration/process resource and mirrors no lifecycle/error state.
 * The original provider/self/table and Process/root storage outlive the entire
 * drive, including release. Callbacks cannot reenter this drive or free those
 * roots. prepare/start may leave partial native outputs; their owners remain
 * authoritative. release_startup ends only temporary launch/restore borrows
 * AFTER start/rollback returns, even if prepare failed. report_error may return
 * a diagnostic error; the original Process failure keeps priority. run returns
 * the loop/child exit code; runtime errors use the original Process boundary.
 * stop ends all graph/window/Session/worker borrows or terminates; release frees
 * substorage only after stop. Both may record errors in Process. No hidden
 * retry, rollback, independent destruction or service ownership is provided. */
typedef struct cleartty_bootstrap { bool started; } cleartty_bootstrap;

/* Admits every method, a fresh Process (NEW, no failure/callback/run), non-NULL
 * owners/output and an unused guard before any effect. Rejection leaves all
 * untouched. Once admitted: prepare; start only while healthy; release_startup
 * once; report startup failure OR run; stop; release; publish final exit.
 * Process first error wins over later operation/report/cleanup errors and any
 * scalar loop code. The completed loop code commits AFTER stop/release, so
 * teardown-only exit notes cannot overwrite it. Returns that first status;
 * a normal nonzero child exit still returns OK. After an admitted call, out_exit is defined even on error
 * and is read from Process AFTER cleanup. Stop/release cannot be deferred.
 * Example: execute(&boot,&process,native_port,&exit_code); return exit_code. */
cleartty_status cleartty_bootstrap_execute(cleartty_bootstrap *bootstrap, cleartty_process_state *process,
    cleartty_bootstrap_backend backend, int *out_exit);

#endif
