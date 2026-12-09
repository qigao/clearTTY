#include <cleartty/bootstrap.h>
#include <tinytest.h>

enum bootstrap_event { BOOT_PREPARE = 1, BOOT_START, BOOT_INPUTS, BOOT_REPORT, BOOT_RUN, BOOT_STOP, BOOT_RELEASE };
enum { BOOT_TRACE_CAPACITY = 16 };
typedef struct bootstrap_fixture {
    cleartty_bootstrap guard;
    cleartty_process_state process;
    cleartty_bootstrap_backend port;
    unsigned events[BOOT_TRACE_CAPACITY];
    size_t count, starts, reports, runs, stops, releases, input_releases, rollbacks;
    bool config_live, inputs_live, graph_live, nested, cleanup_exit;
    int output, run_exit;
    cleartty_status prepare_error, start_error, report_error, prepare_record, start_record,
        inputs_record, run_record, stop_record, release_record, reported, nested_status;
} bootstrap_fixture;

static void boot_trace(bootstrap_fixture *f, unsigned event) {
    check_true(f->guard.started); check_equal(f->output, 777);
    check_less(f->count, (size_t)BOOT_TRACE_CAPACITY); f->events[f->count++] = event;
}
static cleartty_status boot_prepare(void *self) {
    bootstrap_fixture *f = self; boot_trace(f, BOOT_PREPARE);
    f->config_live = true; f->inputs_live = true;
    if (f->nested) f->nested_status = cleartty_bootstrap_execute(&f->guard, &f->process, f->port, &f->output);
    cleartty_process_record_error(&f->process, f->prepare_record); return f->prepare_error;
}
static cleartty_status boot_start(void *self) {
    bootstrap_fixture *f = self; boot_trace(f, BOOT_START); ++f->starts;
    check_true(f->config_live); check_true(f->inputs_live);
    f->graph_live = f->start_error == CLEARTTY_OK;
    if (f->graph_live) f->process.phase = CLEARTTY_PROCESS_ACTIVE;
    else ++f->rollbacks; /* Existing Component owner unwinds before returning. */
    cleartty_process_record_error(&f->process, f->start_record); return f->start_error;
}
static void boot_inputs(void *self) {
    bootstrap_fixture *f = self; boot_trace(f, BOOT_INPUTS); ++f->input_releases;
    check_true(f->config_live); check_true(f->inputs_live); f->inputs_live = false;
    cleartty_process_record_error(&f->process, f->inputs_record);
}
static cleartty_status boot_report(void *self, cleartty_status status) {
    bootstrap_fixture *f = self; boot_trace(f, BOOT_REPORT); ++f->reports;
    check_true(f->config_live); check_false(f->inputs_live);
    check_equal(f->process.failure, status); f->reported = status; return f->report_error;
}
static int boot_run(void *self) {
    bootstrap_fixture *f = self; boot_trace(f, BOOT_RUN); ++f->runs;
    check_true(f->config_live); check_true(f->graph_live); check_false(f->inputs_live);
    cleartty_process_record_error(&f->process, f->run_record); return f->run_exit;
}
static void boot_stop(void *self) {
    bootstrap_fixture *f = self; boot_trace(f, BOOT_STOP); ++f->stops;
    check_true(f->config_live); check_false(f->inputs_live);
    f->graph_live = false; f->process.phase = CLEARTTY_PROCESS_CLOSED;
    if (f->cleanup_exit) cleartty_process_note_exit(&f->process, 909);
    cleartty_process_record_error(&f->process, f->stop_record);
}
static void boot_release(void *self) {
    bootstrap_fixture *f = self; boot_trace(f, BOOT_RELEASE); ++f->releases;
    check_true(f->config_live); check_false(f->graph_live); check_false(f->inputs_live);
    f->config_live = false;
    if (f->cleanup_exit) cleartty_process_note_exit(&f->process, 808);
    cleartty_process_record_error(&f->process, f->release_record);
}
CMETA_IMPLEMENTS(cleartty_bootstrap_backend, boot_native, 0u,
    .prepare = boot_prepare, .start = boot_start, .release_startup = boot_inputs,
    .report_error = boot_report, .run = boot_run, .stop = boot_stop, .release = boot_release);
static cleartty_status boot_execute(bootstrap_fixture *f) {
    return cleartty_bootstrap_execute(&f->guard, &f->process, f->port, &f->output);
}
static void boot_finished(bootstrap_fixture *f) {
    check_true(f->guard.started); check_false(f->config_live); check_false(f->inputs_live); check_false(f->graph_live);
    check_equal(f->stops, (size_t)1u); check_equal(f->releases, (size_t)1u); check_equal(f->input_releases, (size_t)1u);
    check_equal(f->process.phase, CLEARTTY_PROCESS_CLOSED);
    check_equal(f->events[f->count - 1u], (unsigned)BOOT_RELEASE);
}

suite("application bootstrap with existing Process ownership") {
    static bootstrap_fixture f;
    before_each() {
        f = (bootstrap_fixture){.output = 777, .run_exit = 37};
        f.port = boot_native_as_cleartty_bootstrap_backend(&f);
    }
    it("requires all seven methods and provider identity before effects") {
        for (unsigned missing = 0u; missing < 9u; ++missing) {
            cleartty_bootstrap_backend_vtable table = boot_native_vtable;
            f.port = cleartty_bootstrap_backend_bind(&f, &table);
            switch (missing) {
            case 0u: f.port.self = NULL; break;
            case 1u: f.port.vtable = NULL; break;
            case 2u: table.prepare = NULL; break;
            case 3u: table.start = NULL; break;
            case 4u: table.release_startup = NULL; break;
            case 5u: table.report_error = NULL; break;
            case 6u: table.run = NULL; break;
            case 7u: table.stop = NULL; break;
            default: table.release = NULL; break;
            }
            check_equal(boot_execute(&f), CLEARTTY_INVALID_ARGUMENT);
            check_false(f.guard.started); check_equal(f.count, (size_t)0u); check_equal(f.output, 777);
            check_equal(f.process.failure, CLEARTTY_OK); check_equal(f.process.phase, CLEARTTY_PROCESS_NEW);
        }
    }
    it("rejects missing owners or output without consuming startup") {
        check_equal(cleartty_bootstrap_execute(NULL, &f.process, f.port, &f.output), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_bootstrap_execute(&f.guard, NULL, f.port, &f.output), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_bootstrap_execute(&f.guard, &f.process, f.port, NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(f.count, (size_t)0u); check_false(f.guard.started); check_equal(f.output, 777);
    }
    it("rejects used or already running callback-owned Process values unchanged") {
        f.process.phase = CLEARTTY_PROCESS_ACTIVE; check_equal(boot_execute(&f), CLEARTTY_INVALID_STATE);
        f.process.phase = CLEARTTY_PROCESS_CLOSED; check_equal(boot_execute(&f), CLEARTTY_INVALID_STATE);
        f.process.phase = CLEARTTY_PROCESS_NEW; f.process.failure = CLEARTTY_IO_ERROR;
        check_equal(boot_execute(&f), CLEARTTY_INVALID_STATE); check_equal(f.process.failure, CLEARTTY_IO_ERROR);
        f.process.failure = CLEARTTY_OK; f.process.running = true; check_equal(boot_execute(&f), CLEARTTY_INVALID_STATE);
        f.process.running = false; f.process.in_backend = true; check_equal(boot_execute(&f), CLEARTTY_INVALID_STATE);
        check_equal(f.count, (size_t)0u); check_false(f.guard.started); check_equal(f.output, 777);
    }
    it("releases startup inputs before run and preserves a nonzero child exit") {
        const unsigned expected[] = {BOOT_PREPARE, BOOT_START, BOOT_INPUTS, BOOT_RUN, BOOT_STOP, BOOT_RELEASE};
        check_equal(boot_execute(&f), CLEARTTY_OK); boot_finished(&f);
        check_equal(f.output, 37); check_equal(f.reports, (size_t)0u); check_equal(f.runs, (size_t)1u);
        check_equal(f.count, (size_t)6u); check_equal(f.events, expected, sizeof(expected));
    }
    it("commits the completed loop code after cleanup-only exit notes") {
        f.cleanup_exit = true;
        check_equal(boot_execute(&f), CLEARTTY_OK); boot_finished(&f);
        check_equal(f.output, 37); check_equal(f.process.exit_code, 37); check_equal(f.process.failure, CLEARTTY_OK);
    }
    it("keeps cleanup errors above both the loop code and teardown exit notes") {
        f.cleanup_exit = true; f.release_record = CLEARTTY_IO_ERROR;
        check_equal(boot_execute(&f), CLEARTTY_IO_ERROR); boot_finished(&f);
        check_equal(f.output, 1); check_equal(f.process.exit_code, 37); check_equal(f.process.failure, CLEARTTY_IO_ERROR);
    }
    it("preserves a normal zero exit without manufacturing a failure") {
        f.run_exit = 0; check_equal(boot_execute(&f), CLEARTTY_OK); boot_finished(&f);
        check_equal(f.output, 0); check_equal(f.process.failure, CLEARTTY_OK); check_equal(f.reports, (size_t)0u);
    }
    it("cleans partial preparation once and reports while diagnostics remain owned") {
        const unsigned expected[] = {BOOT_PREPARE, BOOT_INPUTS, BOOT_REPORT, BOOT_STOP, BOOT_RELEASE};
        f.prepare_error = CLEARTTY_IO_ERROR;
        check_equal(boot_execute(&f), CLEARTTY_IO_ERROR); boot_finished(&f);
        check_equal(f.starts, (size_t)0u); check_equal(f.runs, (size_t)0u); check_equal(f.reports, (size_t)1u);
        check_equal(f.output, 1); check_equal(f.count, (size_t)5u); check_equal(f.events, expected, sizeof(expected));
    }
    it("releases restore inputs after Component activation rollback and skips run") {
        const unsigned expected[] = {BOOT_PREPARE, BOOT_START, BOOT_INPUTS, BOOT_REPORT, BOOT_STOP, BOOT_RELEASE};
        f.start_error = CLEARTTY_IO_ERROR;
        check_equal(boot_execute(&f), CLEARTTY_IO_ERROR); boot_finished(&f);
        check_equal(f.rollbacks, (size_t)1u); check_equal(f.runs, (size_t)0u); check_equal(f.output, 1);
        check_equal(f.count, (size_t)6u); check_equal(f.events, expected, sizeof(expected));
    }
    it("keeps an earlier callback-recorded preparation error over its return status") {
        f.prepare_record = CLEARTTY_IO_ERROR; f.prepare_error = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(boot_execute(&f), CLEARTTY_IO_ERROR); boot_finished(&f);
        check_equal(f.reported, CLEARTTY_IO_ERROR); check_equal(f.starts, (size_t)0u); check_equal(f.output, 1);
    }
    it("does not activate after preparation returns OK with a recorded error") {
        f.prepare_record = CLEARTTY_IO_ERROR;
        check_equal(boot_execute(&f), CLEARTTY_IO_ERROR); boot_finished(&f);
        check_equal(f.starts, (size_t)0u); check_equal(f.runs, (size_t)0u); check_equal(f.output, 1);
    }
    it("does not enter run after a recorded activation error despite successful return") {
        f.start_record = CLEARTTY_IO_ERROR;
        check_equal(boot_execute(&f), CLEARTTY_IO_ERROR); boot_finished(&f);
        check_equal(f.starts, (size_t)1u); check_equal(f.runs, (size_t)0u); check_equal(f.reports, (size_t)1u);
    }
    it("observes an error recorded while releasing startup-only inputs") {
        f.inputs_record = CLEARTTY_IO_ERROR;
        check_equal(boot_execute(&f), CLEARTTY_IO_ERROR); boot_finished(&f);
        check_equal(f.runs, (size_t)0u); check_equal(f.reported, CLEARTTY_IO_ERROR); check_equal(f.output, 1);
    }
    it("preserves startup error over diagnostic failure without a second report") {
        f.start_error = CLEARTTY_IO_ERROR; f.report_error = CLEARTTY_OUT_OF_MEMORY;
        check_equal(boot_execute(&f), CLEARTTY_IO_ERROR); boot_finished(&f);
        check_equal(f.reported, CLEARTTY_IO_ERROR); check_equal(f.reports, (size_t)1u); check_equal(f.output, 1);
    }
    it("lets runtime Process failure override loop exit without startup reporting") {
        f.run_record = CLEARTTY_IO_ERROR;
        check_equal(boot_execute(&f), CLEARTTY_IO_ERROR); boot_finished(&f);
        check_equal(f.runs, (size_t)1u); check_equal(f.reports, (size_t)0u); check_equal(f.output, 1);
    }
    it("reads final exit after Component stop records an error") {
        f.stop_record = CLEARTTY_IO_ERROR;
        check_equal(boot_execute(&f), CLEARTTY_IO_ERROR); boot_finished(&f);
        check_equal(f.output, 1); check_equal(f.reports, (size_t)0u);
    }
    it("reads final exit after storage release records an error") {
        f.release_record = CLEARTTY_IO_ERROR;
        check_equal(boot_execute(&f), CLEARTTY_IO_ERROR); boot_finished(&f);
        check_equal(f.output, 1); check_equal(f.process.failure, CLEARTTY_IO_ERROR);
    }
    it("retains one first error across reporting and all later cleanup errors") {
        f.start_error = CLEARTTY_IO_ERROR; f.report_error = CLEARTTY_CAPACITY_EXCEEDED;
        f.stop_record = CLEARTTY_DEPENDENCY_ERROR; f.release_record = CLEARTTY_OUT_OF_MEMORY;
        check_equal(boot_execute(&f), CLEARTTY_IO_ERROR); boot_finished(&f);
        check_equal(f.process.failure, CLEARTTY_IO_ERROR); check_equal(f.output, 1); check_equal(f.reports, (size_t)1u);
    }
    it("rejects reentry while Process is still NEW and rejects restart after release") {
        f.nested = true; check_equal(boot_execute(&f), CLEARTTY_OK); boot_finished(&f);
        check_equal(f.nested_status, CLEARTTY_INVALID_STATE);
        size_t calls = f.count; f.output = 888;
        check_equal(boot_execute(&f), CLEARTTY_INVALID_STATE); check_equal(f.count, calls); check_equal(f.output, 888);
    }
}
