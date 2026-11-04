#include <cleartty/render_request.h>
#include <tinytest.h>

enum request_event { REQUEST_PUBLISH = 1, REQUEST_WAKE, REQUEST_CANCEL, REQUEST_WAIT, REQUEST_JOIN };
enum { REQUEST_TRACE_CAPACITY = 12 };
typedef struct request_fixture {
    gty_render_requests state;
    gty_render_request_backend port;
    gty_render_thread_backend active;
    gty_render_change change, copied;
    gty_render_ack ack;
    unsigned trace[REQUEST_TRACE_CAPACITY];
    size_t count;
    gty_status publish_error, wake_error, wait_error, nested_status;
    bool cancellable, borrowed, joined, nested, omit_ack;
    unsigned char old_source, new_source, third_source;
    uint64_t output;
} request_fixture;

static void request_trace(request_fixture *f, unsigned event) {
    check_true(f->state.active);
    check_less(f->count, (size_t)REQUEST_TRACE_CAPACITY);
    f->trace[f->count++] = event;
    check_equal(f->output, UINT64_C(999));
    check_equal((void *)f->state.source, (void *)&f->old_source);
}
static gty_status request_publish(void *self, const gty_render_change *change) {
    request_fixture *f = self; request_trace(f, REQUEST_PUBLISH);
    check_not_equal((const void *)change, (const void *)&f->change);
    if (f->nested) f->nested_status = gty_render_request_execute(&f->state,
        f->port, &f->active, &f->change, &f->output);
    if (f->publish_error != GTY_OK) return f->publish_error;
    f->copied = *change; f->borrowed = true; return GTY_OK;
}
static gty_status request_wake(void *self) {
    request_fixture *f = self; request_trace(f, REQUEST_WAKE);
    check_true(f->borrowed); return f->wake_error;
}
static bool request_cancel(void *self) {
    request_fixture *f = self; request_trace(f, REQUEST_CANCEL);
    check_true(f->borrowed);
    if (f->cancellable) f->borrowed = false;
    return f->cancellable;
}
static gty_status request_wait(void *self, gty_render_ack *out) {
    request_fixture *f = self; request_trace(f, REQUEST_WAIT); check_true(f->borrowed);
    if (!f->omit_ack) *out = f->ack;
    /* A transport failure may leave a partially written output. */
    if (f->wait_error != GTY_OK) return f->wait_error;
    f->borrowed = false; return GTY_OK;
}
static void request_join(void *self, const gty_render_change *change) {
    request_fixture *f = self; request_trace(f, REQUEST_JOIN);
    check_equal(change->kind, f->copied.kind);
    check_equal((void *)change->source, (void *)f->copied.source);
    check_equal(change->cols, f->copied.cols); check_equal(change->rows, f->copied.rows);
    f->borrowed = false; f->joined = true;
}
CMETA_IMPLEMENTS(gty_render_request_backend, request_native, 0u,
    .publish = request_publish, .wake = request_wake, .cancel = request_cancel,
    .wait = request_wait, .quiesce = request_join);
static bool frame_begin(void *self) { (void)self; return true; }
static void frame_submit(void *self, const gty_pass *pass) { (void)self; (void)pass; }
static void frame_present(void *self) { (void)self; }
static gty_status frame_resize(void *self, uint32_t cols, uint32_t rows) {
    (void)self; (void)cols; (void)rows; return GTY_OK;
}
static gty_status frame_update(void *self, void *candidate, uint32_t cols, uint32_t rows) {
    (void)self; (void)candidate; (void)cols; (void)rows; return GTY_OK;
}
static gty_status request_execute(request_fixture *f) {
    return gty_render_request_execute(&f->state, f->port, &f->active, &f->change, &f->output);
}
static void request_failed_unchanged(request_fixture *f) {
    check_equal(f->output, UINT64_C(999)); check_false(f->state.active);
    check_equal((void *)f->state.source, (void *)&f->old_source);
    check_false(f->state.layout); check_false(f->borrowed);
}

suite("render request controller and ACK lifetime") {
    static request_fixture f;
    before_each() {
        f = (request_fixture){.ack = {GTY_OK, UINT64_C(73)}, .output = UINT64_C(999)};
        f.state.source = (gty_termio *)&f.old_source;
        f.port = gty_render_request_backend_bind(&f, &request_native_vtable);
        f.active = (gty_render_thread_backend){
            .frame = {&f, frame_begin, frame_submit, frame_present},
            .resize = frame_resize, .update = frame_update};
        f.change = (gty_render_change){.kind = GTY_RENDER_CHANGE_SOURCE,
            .cols = 80u, .rows = 24u, .source = (gty_termio *)&f.new_source};
    }
    it("admits the complete native port before any callback or borrow") {
        for (unsigned missing = 0u; missing < 7u; ++missing) {
            gty_render_request_backend_vtable table = request_native_vtable;
            f.port = gty_render_request_backend_bind(&f, &table);
            switch (missing) {
            case 0u: f.port.self = NULL; break;
            case 1u: f.port.vtable = NULL; break;
            case 2u: table.publish = NULL; break;
            case 3u: table.wake = NULL; break;
            case 4u: table.cancel = NULL; break;
            case 5u: table.wait = NULL; break;
            default: table.quiesce = NULL; break;
            }
            check_equal(request_execute(&f), GTY_INVALID_ARGUMENT);
            request_failed_unchanged(&f); check_equal(f.count, (size_t)0u);
        }
    }
    it("rejects missing values and invalid changes without publishing") {
        check_equal(gty_render_request_execute(NULL, f.port, &f.active, &f.change, &f.output), GTY_INVALID_ARGUMENT);
        check_equal(gty_render_request_execute(&f.state, f.port, NULL, &f.change, &f.output), GTY_INVALID_ARGUMENT);
        check_equal(gty_render_request_execute(&f.state, f.port, &f.active, NULL, &f.output), GTY_INVALID_ARGUMENT);
        check_equal(gty_render_request_execute(&f.state, f.port, &f.active, &f.change, NULL), GTY_INVALID_ARGUMENT);
        f.change.cols = 0u; check_equal(request_execute(&f), GTY_INVALID_ARGUMENT);
        f.change.cols = 4097u; check_equal(request_execute(&f), GTY_INVALID_ARGUMENT);
        f.change.cols = 80u; f.change.source = f.state.source;
        check_equal(request_execute(&f), GTY_INVALID_ARGUMENT);
        f.change.source = NULL; check_equal(request_execute(&f), GTY_INVALID_ARGUMENT);
        f.change.kind = (gty_render_change_kind)99; check_equal(request_execute(&f), GTY_INVALID_ARGUMENT);
        request_failed_unchanged(&f); check_equal(f.count, (size_t)0u);
    }
    it("rejects unsupported retained-backend hooks before callbacks") {
        f.active.resize = NULL; check_equal(request_execute(&f), GTY_INVALID_STATE);
        request_failed_unchanged(&f); check_equal(f.count, (size_t)0u);
    }
    it("copies and commits a source change only after successful ACK") {
        const unsigned expected[] = {REQUEST_PUBLISH, REQUEST_WAKE, REQUEST_WAIT};
        check_equal(request_execute(&f), GTY_OK);
        check_equal(f.count, (size_t)3u); check_equal(f.trace, expected, sizeof(expected));
        check_equal((void *)f.state.source, (void *)f.change.source); check_false(f.state.layout);
        check_equal(f.output, UINT64_C(73)); check_false(f.state.active);
        check_false(f.borrowed); check_false(f.joined);
    }
    it("rejects nested drives without disturbing the outer request") {
        f.nested = true; check_equal(request_execute(&f), GTY_OK);
        check_equal(f.nested_status, GTY_INVALID_STATE); check_equal(f.count, (size_t)3u);
        check_equal(f.output, UINT64_C(73)); check_false(f.state.active);
    }
    it("rejects an already active controller before callbacks") {
        f.state.active = true; check_equal(request_execute(&f), GTY_INVALID_STATE);
        check_true(f.state.active); check_equal(f.count, (size_t)0u);
        check_equal(f.output, UINT64_C(999));
    }
    it("propagates publication failure without wake, cancellation or join") {
        f.publish_error = GTY_IO_ERROR; check_equal(request_execute(&f), GTY_IO_ERROR);
        check_equal(f.count, (size_t)1u); check_equal(f.trace[0], (unsigned)REQUEST_PUBLISH);
        request_failed_unchanged(&f); check_false(f.joined);
    }
    it("ends an untaken borrow by cancellation and preserves the wake error") {
        const unsigned expected[] = {REQUEST_PUBLISH, REQUEST_WAKE, REQUEST_CANCEL};
        f.wake_error = GTY_IO_ERROR; f.cancellable = true;
        check_equal(request_execute(&f), GTY_IO_ERROR);
        check_equal(f.count, (size_t)3u); check_equal(f.trace, expected, sizeof(expected));
        request_failed_unchanged(&f); check_false(f.joined);
    }
    it("joins an uncancellable request before returning the original wake error") {
        const unsigned expected[] = {REQUEST_PUBLISH, REQUEST_WAKE, REQUEST_CANCEL, REQUEST_JOIN};
        f.wake_error = GTY_IO_ERROR; f.wait_error = GTY_TIMEOUT;
        check_equal(request_execute(&f), GTY_IO_ERROR);
        check_equal(f.count, (size_t)4u); check_equal(f.trace, expected, sizeof(expected));
        request_failed_unchanged(&f); check_true(f.joined);
    }
    for (unsigned scenario = 0u; scenario < 3u; ++scenario) {
    it("joins after failed completion without trusting partial outputs, scenario=%u", scenario) {
        const unsigned expected[] = {REQUEST_PUBLISH, REQUEST_WAKE, REQUEST_WAIT, REQUEST_JOIN};
        f.ack = (gty_render_ack){GTY_IO_ERROR, UINT64_MAX};
        f.wait_error = scenario == 0u ? GTY_DEPENDENCY_ERROR : scenario == 1u ? GTY_TIMEOUT : GTY_OK;
        check_equal(request_execute(&f), scenario == 2u ? GTY_IO_ERROR : f.wait_error);
        check_equal(f.count, (size_t)4u); check_equal(f.trace, expected, sizeof(expected));
        request_failed_unchanged(&f); check_true(f.joined);
    }
    }
    it("rejects an omitted ACK instead of manufacturing success") {
        f.omit_ack = true; check_equal(request_execute(&f), GTY_INVALID_STATE);
        request_failed_unchanged(&f); check_true(f.joined);
    }
    for (unsigned resources = 0u; resources < 2u; ++resources) {
    it("commits copied layout focus after its ACK, resources=%u", resources) {
        f.change.kind = resources ? GTY_RENDER_CHANGE_LAYOUT_RESOURCES : GTY_RENDER_CHANGE_LAYOUT;
        f.change.cols = 161u; f.change.layout = (gty_render_layout){.cols = 161u, .rows = 24u, .count = 2u, .focused = 1u};
        f.change.layout.panes[0] = (gty_render_pane){(gty_termio *)&f.new_source, 0u, 0u, 80u, 24u};
        f.change.layout.panes[1] = (gty_render_pane){(gty_termio *)&f.third_source, 81u, 0u, 80u, 24u};
        f.change.backend = f.active; f.change.backend.frame.context = &f.new_source;
        check_equal(request_execute(&f), GTY_OK);
        check_true(f.state.layout); check_equal((void *)f.state.source, (void *)&f.third_source);
        check_equal(f.copied.layout.focused, UINT32_C(1)); check_equal(f.output, UINT64_C(73));
        check_false(f.state.active); check_false(f.borrowed);
    }
    }
    it("leaves layout mode when explicitly selecting its focused source") {
        f.state.layout = true; f.change.source = f.state.source;
        check_equal(request_execute(&f), GTY_OK); check_false(f.state.layout);
        check_equal((void *)f.state.source, (void *)f.change.source); check_false(f.state.active);
    }
    it("preserves a layout fact when change admission rejects a scalar resize") {
        f.state.layout = true; f.change.kind = GTY_RENDER_CHANGE_SIZE;
        check_equal(request_execute(&f), GTY_INVALID_STATE);
        check_true(f.state.layout); check_equal(f.count, (size_t)0u); check_false(f.state.active);
    }
    for (unsigned kind = 0u; kind < 3u; ++kind) {
    it("retains the committed source for backend, size or resources, kind=%u", kind) {
        f.change.kind = (gty_render_change_kind)kind;
        f.change.backend = f.active; f.change.backend.frame.context = &f.new_source;
        f.ack.after_frame = UINT64_MAX;
        check_equal(request_execute(&f), GTY_OK);
        check_equal((void *)f.state.source, (void *)&f.old_source); check_false(f.state.layout);
        check_equal(f.output, UINT64_MAX); check_false(f.state.active); check_false(f.borrowed);
    }
    }
}
