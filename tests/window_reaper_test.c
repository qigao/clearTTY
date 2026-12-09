#include <cleartty/window_reaper.h>
#include <tinytest.h>
#include <string.h>

enum { REAP_TABS = 12, REAP_SLOTS = 5 };
typedef struct reap_slot { cleartty_window_session_observation observation; unsigned id; } reap_slot;
typedef struct reap_fixture {
    cleartty_window_reaper state;
    cleartty_window_reap_backend backend;
    reap_slot tabs[REAP_TABS][REAP_SLOTS];
    size_t tab_count, inspections, polls, removes, closes;
    unsigned removed[REAP_TABS * REAP_SLOTS];
    uint32_t close_code;
    cleartty_status inspect_error, poll_error, remove_error, close_error, nested_status;
    size_t inspect_fail_at;
    bool override_view, closed, reenter, commit_error;
    unsigned remove_mode;
    cleartty_window_session_inventory view;
} reap_fixture;

static cleartty_status reap_inspect(void *self, cleartty_window_session_inventory *out) {
    reap_fixture *f = self; check_true(f->state.active); check_false(f->closed);
    ++f->inspections;
    *out = (cleartty_window_session_inventory){SIZE_MAX, SIZE_MAX, SIZE_MAX};
    if (f->inspect_error != CLEARTTY_OK && (f->inspect_fail_at == 0u || f->inspections == f->inspect_fail_at))
        return f->inspect_error;
    if (f->override_view) { *out = f->view; return CLEARTTY_OK; }
    size_t sessions = 0u;
    for (size_t tab = 0u; tab < f->tab_count; ++tab)
        for (size_t slot = 0u; slot < REAP_SLOTS; ++slot)
            if (f->tabs[tab][slot].observation.phase != CLEARTTY_WINDOW_SESSION_EMPTY) ++sessions;
    *out = (cleartty_window_session_inventory){f->tab_count, REAP_SLOTS, sessions};
    return CLEARTTY_OK;
}
static cleartty_status reap_poll(void *self, size_t tab, size_t slot, cleartty_window_session_observation *out) {
    reap_fixture *f = self; check_true(f->state.active); check_false(f->closed);
    check_less(tab, f->tab_count); check_less(slot, (size_t)REAP_SLOTS); ++f->polls;
    *out = (cleartty_window_session_observation){CLEARTTY_WINDOW_SESSION_EXITED, 99u};
    if (f->poll_error != CLEARTTY_OK) return f->poll_error;
    *out = f->tabs[tab][slot].observation; return CLEARTTY_OK;
}
static cleartty_status reap_remove(void *self, size_t tab, size_t slot) {
    reap_fixture *f = self; check_true(f->state.active); check_false(f->closed);
    check_less(tab, f->tab_count); check_less(slot, (size_t)REAP_SLOTS);
    check_equal(f->tabs[tab][slot].observation.phase, CLEARTTY_WINDOW_SESSION_EXITED);
    f->removed[f->removes++] = f->tabs[tab][slot].id;
    if (f->reenter) f->nested_status = cleartty_window_reap_exits(&f->state, f->backend);
    if (f->remove_error != CLEARTTY_OK && !f->commit_error) return f->remove_error;
    if (f->remove_mode == 1u) return CLEARTTY_OK; /* Invalid provider: no progress. */
    f->tabs[tab][slot] = (reap_slot){0};
    if (f->remove_mode == 2u) {
        f->tabs[tab][0] = (reap_slot){{CLEARTTY_WINDOW_SESSION_RUNNING, 0u}, 81u};
        f->tabs[tab][1] = (reap_slot){{CLEARTTY_WINDOW_SESSION_RUNNING, 0u}, 82u};
    }
    bool empty = true;
    for (size_t pane = 0u; pane < REAP_SLOTS; ++pane)
        if (f->tabs[tab][pane].observation.phase != CLEARTTY_WINDOW_SESSION_EMPTY) empty = false;
    if (empty) {
        memmove(f->tabs + tab, f->tabs + tab + 1u, (f->tab_count - tab - 1u) * sizeof(f->tabs[0]));
        --f->tab_count; memset(f->tabs + f->tab_count, 0, sizeof(f->tabs[0]));
    }
    return f->remove_error;
}
static cleartty_status reap_close(void *self, uint32_t code) {
    reap_fixture *f = self; check_true(f->state.active); check_false(f->closed);
    ++f->closes; f->close_code = code; f->closed = true;
    return f->close_error;
}
CMETA_IMPLEMENTS(cleartty_window_reap_backend, reap_native, 0u,
    .inspect = reap_inspect, .poll = reap_poll, .remove = reap_remove, .close = reap_close);

suite("window Session-exit supervision") {
    static reap_fixture f;
    before_each() {
        f = (reap_fixture){0};
        f.backend = reap_native_as_cleartty_window_reap_backend(&f);
    }
    after_each() { check_false(f.state.active); }
    it("admits every method and rejects recursive drive before inventory callbacks") {
        for (unsigned missing = 0u; missing < 6u; ++missing) {
            cleartty_window_reap_backend_vtable table = reap_native_vtable;
            cleartty_window_reap_backend bad = cleartty_window_reap_backend_bind(&f, &table);
            switch (missing) {
            case 0u: bad.self = NULL; break;
            case 1u: bad.vtable = NULL; break;
            case 2u: table.inspect = NULL; break;
            case 3u: table.poll = NULL; break;
            case 4u: table.remove = NULL; break;
            default: table.close = NULL; break;
            }
            check_equal(cleartty_window_reap_exits(&f.state, bad), CLEARTTY_INVALID_ARGUMENT);
        }
        check_equal(cleartty_window_reap_exits(NULL, f.backend), CLEARTTY_INVALID_ARGUMENT);
        f.state.active = true;
        check_equal(cleartty_window_reap_exits(&f.state, f.backend), CLEARTTY_INVALID_STATE);
        check_true(f.state.active); f.state.active = false;
        check_equal(f.inspections + f.polls + f.removes + f.closes, (size_t)0u);
    }
    it("leaves an already empty inventory alone") {
        check_equal(cleartty_window_reap_exits(&f.state, f.backend), CLEARTTY_OK);
        check_equal(f.inspections, (size_t)1u); check_equal(f.polls + f.removes + f.closes, (size_t)0u);
    }
    it("accepts sparse owner-defined capacities above native product limits") {
        f.tab_count = REAP_TABS;
        for (size_t tab = 0u; tab < REAP_TABS; ++tab)
            f.tabs[tab][REAP_SLOTS - 1u] = (reap_slot){{CLEARTTY_WINDOW_SESSION_RUNNING, 0u}, (unsigned)tab + 1u};
        check_equal(cleartty_window_reap_exits(&f.state, f.backend), CLEARTTY_OK);
        check_equal(f.polls, (size_t)REAP_TABS * REAP_SLOTS);
        check_equal(f.removes + f.closes, (size_t)0u);
    }
    it("restarts after each compacted tab and keeps the surviving running Session") {
        f.tab_count = 3u;
        f.tabs[0][0] = (reap_slot){{CLEARTTY_WINDOW_SESSION_EXITED, 11u}, 1u};
        f.tabs[1][0] = (reap_slot){{CLEARTTY_WINDOW_SESSION_EXITED, 22u}, 2u};
        f.tabs[2][0] = (reap_slot){{CLEARTTY_WINDOW_SESSION_RUNNING, 0u}, 3u};
        check_equal(cleartty_window_reap_exits(&f.state, f.backend), CLEARTTY_OK);
        check_equal(f.removes, (size_t)2u); check_equal(f.inspections, (size_t)3u);
        check_equal(f.removed[0], 1u); check_equal(f.removed[1], 2u);
        check_equal(f.tab_count, (size_t)1u); check_equal(f.tabs[0][0].id, 3u);
        check_equal(f.closes, (size_t)0u);
    }
    it("removes sparse exited panes in scan order without closing running neighbors") {
        f.tab_count = 2u;
        f.tabs[0][1] = (reap_slot){{CLEARTTY_WINDOW_SESSION_RUNNING, 0u}, 1u};
        f.tabs[0][4] = (reap_slot){{CLEARTTY_WINDOW_SESSION_EXITED, 10u}, 2u};
        f.tabs[1][2] = (reap_slot){{CLEARTTY_WINDOW_SESSION_EXITED, 20u}, 3u};
        f.tabs[1][4] = (reap_slot){{CLEARTTY_WINDOW_SESSION_RUNNING, 0u}, 4u};
        check_equal(cleartty_window_reap_exits(&f.state, f.backend), CLEARTTY_OK);
        check_equal(f.removes, (size_t)2u); check_equal(f.removed[0], 2u); check_equal(f.removed[1], 3u);
        check_equal(f.tabs[0][1].id, 1u); check_equal(f.tabs[1][4].id, 4u);
        check_equal(f.closes, (size_t)0u);
    }
    it("passes the last Session's full exit code and never reads inventory after close") {
        f.tab_count = 2u;
        f.tabs[0][0] = (reap_slot){{CLEARTTY_WINDOW_SESSION_EXITED, 5u}, 1u};
        f.tabs[1][3] = (reap_slot){{CLEARTTY_WINDOW_SESSION_EXITED, UINT32_C(0xf1234567)}, 2u};
        check_equal(cleartty_window_reap_exits(&f.state, f.backend), CLEARTTY_OK);
        check_equal(f.removes, (size_t)1u); check_equal(f.closes, (size_t)1u);
        check_equal(f.close_code, UINT32_C(0xf1234567)); check_equal(f.inspections, (size_t)2u);
        check_equal(f.tabs[0][3].id, 2u); /* WM_CLOSE-style request still owns the last Session. */
    }
    it("rejects nested reaping from a removal callback without changing the outer scan") {
        f.tab_count = 2u; f.reenter = true;
        f.tabs[0][0] = (reap_slot){{CLEARTTY_WINDOW_SESSION_EXITED, 0u}, 1u};
        f.tabs[1][0] = (reap_slot){{CLEARTTY_WINDOW_SESSION_RUNNING, 0u}, 2u};
        check_equal(cleartty_window_reap_exits(&f.state, f.backend), CLEARTTY_OK);
        check_equal(f.nested_status, CLEARTTY_INVALID_STATE); check_equal(f.inspections, (size_t)2u);
        check_equal(f.removes, (size_t)1u); check_equal(f.tabs[0][0].id, 2u);
    }
    for (unsigned invalid = 0u; invalid < 5u; ++invalid) {
    it("rejects malformed or overflowing inventory before polling, invalid=%u", invalid) {
        f.override_view = true; f.view = (cleartty_window_session_inventory){1u, 1u, 1u};
        switch (invalid) {
        case 0u: f.view.slots = 0u; break;
        case 1u: f.view.sessions = 2u; break;
        case 2u: f.view.tabs = 0u; break;
        case 3u: f.view.sessions = 0u; break;
        default: f.view.tabs = SIZE_MAX; f.view.slots = 2u; break;
        }
        check_equal(cleartty_window_reap_exits(&f.state, f.backend),
            invalid == 4u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA);
        check_equal(f.polls + f.removes + f.closes, (size_t)0u);
    }
    }
    for (unsigned excess = 0u; excess < 2u; ++excess) {
    it("fails contradictory complete scans without guessing a new owner count, excess=%u", excess) {
        f.override_view = true; f.tab_count = 1u;
        f.view = (cleartty_window_session_inventory){1u, REAP_SLOTS, excess != 0u ? 1u : 2u};
        f.tabs[0][0] = (reap_slot){{CLEARTTY_WINDOW_SESSION_RUNNING, 0u}, 1u};
        if (excess != 0u) f.tabs[0][1] = (reap_slot){{CLEARTTY_WINDOW_SESSION_RUNNING, 0u}, 2u};
        check_equal(cleartty_window_reap_exits(&f.state, f.backend), CLEARTTY_INVALID_DATA);
        check_equal(f.removes + f.closes, (size_t)0u);
    }
    }
    it("rejects an unknown observation before requesting closure") {
        f.tab_count = 1u;
        f.tabs[0][0] = (reap_slot){{(cleartty_window_session_phase)99, 13u}, 1u};
        check_equal(cleartty_window_reap_exits(&f.state, f.backend), CLEARTTY_INVALID_DATA);
        check_equal(f.removes + f.closes, (size_t)0u);
    }
    for (unsigned mode = 1u; mode <= 2u; ++mode) {
    it("stops after one successful removal with no decreasing ownership, mode=%u", mode) {
        f.tab_count = 2u; f.remove_mode = mode;
        f.tabs[0][0] = (reap_slot){{CLEARTTY_WINDOW_SESSION_EXITED, 0u}, 1u};
        f.tabs[1][0] = (reap_slot){{CLEARTTY_WINDOW_SESSION_RUNNING, 0u}, 2u};
        check_equal(cleartty_window_reap_exits(&f.state, f.backend), CLEARTTY_INVALID_DATA);
        check_equal(f.removes, (size_t)1u); check_equal(f.inspections, (size_t)2u); check_equal(f.polls, (size_t)1u);
        check_equal(f.closes, (size_t)0u);
    }
    }
    it("ignores partial inspect output on error and does not poll") {
        f.inspect_error = CLEARTTY_IO_ERROR;
        check_equal(cleartty_window_reap_exits(&f.state, f.backend), CLEARTTY_IO_ERROR);
        check_equal(f.inspections, (size_t)1u); check_equal(f.polls, (size_t)0u);
    }
    for (unsigned timeout = 0u; timeout < 2u; ++timeout) {
    it("propagates poll failure including TIMEOUT without turning partial output into an exit, timeout=%u", timeout) {
        f.tab_count = 1u; f.poll_error = timeout != 0u ? CLEARTTY_TIMEOUT : CLEARTTY_OUT_OF_MEMORY;
        f.tabs[0][0] = (reap_slot){{CLEARTTY_WINDOW_SESSION_RUNNING, 0u}, 1u};
        check_equal(cleartty_window_reap_exits(&f.state, f.backend), f.poll_error);
        check_equal(f.polls, (size_t)1u); check_equal(f.removes + f.closes, (size_t)0u);
    }
    }
    for (unsigned commit = 0u; commit < 2u; ++commit) {
    it("returns removal failure without rescanning or retrying a possible committed change, commit=%u", commit) {
        f.tab_count = 2u; f.remove_error = CLEARTTY_IO_ERROR; f.commit_error = commit != 0u;
        f.tabs[0][0] = (reap_slot){{CLEARTTY_WINDOW_SESSION_EXITED, 0u}, 1u};
        f.tabs[1][0] = (reap_slot){{CLEARTTY_WINDOW_SESSION_RUNNING, 0u}, 2u};
        check_equal(cleartty_window_reap_exits(&f.state, f.backend), CLEARTTY_IO_ERROR);
        check_equal(f.removes, (size_t)1u); check_equal(f.inspections, (size_t)1u); check_equal(f.polls, (size_t)1u);
        check_equal(f.tab_count, commit != 0u ? (size_t)1u : (size_t)2u); check_equal(f.closes, (size_t)0u);
    }
    }
    it("propagates post-compaction inspect failure before another poll") {
        f.tab_count = 2u; f.inspect_error = CLEARTTY_TIMEOUT; f.inspect_fail_at = 2u;
        f.tabs[0][0] = (reap_slot){{CLEARTTY_WINDOW_SESSION_EXITED, 0u}, 1u};
        f.tabs[1][0] = (reap_slot){{CLEARTTY_WINDOW_SESSION_RUNNING, 0u}, 2u};
        check_equal(cleartty_window_reap_exits(&f.state, f.backend), CLEARTTY_TIMEOUT);
        check_equal(f.inspections, (size_t)2u); check_equal(f.removes, (size_t)1u); check_equal(f.polls, (size_t)1u);
    }
    it("returns a close-request error without any subsequent inventory access or retry") {
        f.tab_count = 1u; f.close_error = CLEARTTY_DEPENDENCY_ERROR;
        f.tabs[0][2] = (reap_slot){{CLEARTTY_WINDOW_SESSION_EXITED, 42u}, 1u};
        check_equal(cleartty_window_reap_exits(&f.state, f.backend), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(f.closes, (size_t)1u); check_equal(f.close_code, 42u);
        check_equal(f.inspections, (size_t)1u); check_equal(f.removes, (size_t)0u);
    }
}
