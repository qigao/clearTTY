#include <cleartty/actions.h>
#include <tinytest.h>

typedef struct action_probe {
    int trace[16];
    size_t trace_count;
    size_t target_calls;
    bool fail_target;
} action_probe;

typedef struct action_stage { action_probe *probe; int id; } action_stage;

static cmeta_status action_target(void *context, const cleartty_action_request *request,
                                  cleartty_action_response *response) {
    action_probe *probe = (action_probe *)context;
    ++probe->target_calls;
    probe->trace[probe->trace_count++] = 9;
    if (probe->fail_target) return CMETA_CALLBACK_ERROR;
    response->handled = request->action != CLEARTTY_ACTION_NONE;
    return CMETA_OK;
}

static cmeta_status action_before(void *context, const cleartty_action_request *request,
                                  bool *proceed) {
    action_stage *stage = (action_stage *)context;
    (void)request;
    stage->probe->trace[stage->probe->trace_count++] = stage->id;
    *proceed = true;
    return CMETA_OK;
}

static void action_after(void *context, const cleartty_action_request *request,
                         const cleartty_action_response *response) {
    action_stage *stage = (action_stage *)context;
    (void)request;
    (void)response;
    stage->probe->trace[stage->probe->trace_count++] = stage->id + 10;
}

static void action_error(void *context, const cleartty_action_request *request,
                         cmeta_status status) {
    action_stage *stage = (action_stage *)context;
    (void)request;
    (void)status;
    stage->probe->trace[stage->probe->trace_count++] = stage->id + 20;
}

typedef struct reentry_probe { cleartty_action_chain *chain; cleartty_status nested_status; } reentry_probe;

static cmeta_status reentry_target(void *context, const cleartty_action_request *request,
                                   cleartty_action_response *response) {
    reentry_probe *probe = (reentry_probe *)context;
    cleartty_action_response nested = {false};
    probe->nested_status = cleartty_action_chain_dispatch(probe->chain, request, &nested);
    response->handled = true;
    return CMETA_OK;
}

suite("action interception and keybinds") {
    it("keeps action enum values reflected and parseable") {
        cleartty_action action = CLEARTTY_ACTION_NONE;
        check_true(cleartty_action_from_string("copy", &action));
        check_equal(action, CLEARTTY_ACTION_COPY);
        check_true(cleartty_action_from_string("reload_config", &action));
        check_equal(action, CLEARTTY_ACTION_RELOAD_CONFIG);
        check_equal(cleartty_action_to_string(CLEARTTY_ACTION_COMMAND_PALETTE), "command_palette");
        check_equal((int)CLEARTTY_ACTION_NEXT_TAB, 14);
        check_equal((int)CLEARTTY_ACTION_PREVIOUS_TAB, 15);
        check_true(cleartty_action_from_string("next_tab", &action));
        check_equal(action, CLEARTTY_ACTION_NEXT_TAB);
        check_equal(cleartty_action_to_string(CLEARTTY_ACTION_PREVIOUS_TAB), "previous_tab");
        check_equal((int)CLEARTTY_ACTION_CLOSE_PANE, 16);
        check_equal((int)CLEARTTY_ACTION_EQUALIZE_PANES, 23);
        check_equal((int)CLEARTTY_ACTION_LINKS, 24);
        check_equal((int)CLEARTTY_ACTION_TOGGLE_PANE_ZOOM, 25);
        check_equal((int)CLEARTTY_ACTION_MOVE_TAB_LEFT, 26);
        check_equal((int)CLEARTTY_ACTION_MOVE_TAB_RIGHT, 27);
        check_equal((int)CLEARTTY_ACTION_RENAME_TAB, 28);
        check_equal((int)CLEARTTY_ACTION_DETACH_TAB, 29); check_equal((int)CLEARTTY_ACTION_DETACH_PANE, 30);
        check_equal((int)CLEARTTY_ACTION_NEW_TAB_PROFILE, 31);
        check_equal((int)CLEARTTY_ACTION_SAVE_SESSION, 32); check_equal((int)CLEARTTY_ACTION_SAVE_SESSION_AS, 33);
        check_equal((int)CLEARTTY_ACTION_KEY_PREFIX, 34); check_equal((int)CLEARTTY_ACTION_FOCUS_PANE_DOWN, 39);
        check_equal((int)CLEARTTY_ACTION_PREVIOUS_PROMPT,40); check_equal((int)CLEARTTY_ACTION_SELECT_NEXT_OUTPUT,43);
        check_equal((int)CLEARTTY_ACTION_TOGGLE_VI,44);
        check_equal((int)CLEARTTY_ACTION_NEW_WINDOW,45);
        check_equal((int)CLEARTTY_ACTION_OPEN_SETTINGS,46);
        check_equal(cleartty_action_meta()->count, (size_t)47u);
        for (int i = 0; i < 47; ++i) {
            cleartty_action parsed = CLEARTTY_ACTION_NONE;
            check_true(cleartty_action_from_string(cleartty_action_to_string((cleartty_action)i), &parsed));
            check_equal((int)parsed, i);
        }
    }

    it("copies and sorts bounded keybinds for allocation-free lookup") {
        const cleartty_keybind entries[] = {
            {'V', CLEARTTY_MOD_CONTROL, CLEARTTY_ACTION_PASTE},
            {'C', CLEARTTY_MOD_CONTROL, CLEARTTY_ACTION_COPY},
            {'T', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT, CLEARTTY_ACTION_NEW_TAB}
        };
        cleartty_keybind_table table;
        cleartty_action action = CLEARTTY_ACTION_NONE;
        check_equal(cleartty_keybind_table_init(&table, entries, 3u), CLEARTTY_OK);
        check_true(cleartty_keybind_table_lookup(&table, 'C', CLEARTTY_MOD_CONTROL, &action));
        check_equal(action, CLEARTTY_ACTION_COPY);
        check_false(cleartty_keybind_table_lookup(&table, 'C', CLEARTTY_MOD_ALT, &action));
        check_equal(action, CLEARTTY_ACTION_COPY);
    }

    it("rejects duplicate keybinds without publishing a partial table") {
        const cleartty_keybind entries[] = {
            {'C', CLEARTTY_MOD_CONTROL, CLEARTTY_ACTION_COPY},
            {'C', CLEARTTY_MOD_CONTROL, CLEARTTY_ACTION_CLOSE_TAB}
        };
        cleartty_keybind_table table;
        check_equal(cleartty_keybind_table_init(&table, entries, 2u), CLEARTTY_INVALID_DATA);
        check_equal(table.count, (size_t)0u);
    }

    it("runs before hooks forward and after hooks backward") {
        action_probe probe = {0};
        action_stage first = {&probe, 1};
        action_stage second = {&probe, 2};
        cleartty_action_chain chain;
        const cleartty_action_interceptor_hook first_hook =
            {&first, action_before, action_after, action_error};
        const cleartty_action_interceptor_hook second_hook =
            {&second, action_before, action_after, action_error};
        cleartty_action_request request = {CLEARTTY_ACTION_COPY, 'C', CLEARTTY_MOD_CONTROL, {NULL, 0u}};
        cleartty_action_response response = {false};
        check_equal(cleartty_action_chain_init(&chain, &probe, action_target), CLEARTTY_OK);
        check_equal(cleartty_action_chain_add(&chain, first_hook), CLEARTTY_OK);
        check_equal(cleartty_action_chain_add(&chain, second_hook), CLEARTTY_OK);
        check_equal(cleartty_action_chain_dispatch(&chain, &request, &response), CLEARTTY_OK);
        check_true(response.handled);
        check_equal(probe.trace_count, (size_t)5u);
        check_equal(probe.trace[0], 1);
        check_equal(probe.trace[1], 2);
        check_equal(probe.trace[2], 9);
        check_equal(probe.trace[3], 12);
        check_equal(probe.trace[4], 11);
    }

    it("maps modal consumption to handled without invoking the target") {
        action_probe probe = {0};
        cleartty_action_modal_gate gate = {true, cleartty_action_mask(CLEARTTY_ACTION_COPY), 0u};
        cleartty_action_chain chain;
        const cleartty_action_interceptor_hook gate_hook =
            {&gate, cleartty_action_modal_before, NULL, NULL};
        cleartty_action_request request = {CLEARTTY_ACTION_PASTE, 'V', CLEARTTY_MOD_CONTROL, {NULL, 0u}};
        cleartty_action_response response = {false};
        check_equal(cleartty_action_chain_init(&chain, &probe, action_target), CLEARTTY_OK);
        check_equal(cleartty_action_chain_add(&chain, gate_hook), CLEARTTY_OK);
        check_equal(cleartty_action_chain_dispatch(&chain, &request, &response), CLEARTTY_OK);
        check_true(response.handled);
        check_equal(gate.consumed_count, (size_t)1u);
        check_equal(probe.target_calls, (size_t)0u);
    }

    it("unwinds target failures and preserves the caller response") {
        action_probe probe = {0};
        action_stage first = {&probe, 1};
        cleartty_action_chain chain;
        const cleartty_action_interceptor_hook first_hook =
            {&first, action_before, action_after, action_error};
        cleartty_action_request request = {CLEARTTY_ACTION_COPY, 'C', 0u, {NULL, 0u}};
        cleartty_action_response response = {true};
        probe.fail_target = true;
        check_equal(cleartty_action_chain_init(&chain, &probe, action_target), CLEARTTY_OK);
        check_equal(cleartty_action_chain_add(&chain, first_hook), CLEARTTY_OK);
        check_equal(cleartty_action_chain_dispatch(&chain, &request, &response), CLEARTTY_CALLBACK_ERROR);
        check_true(response.handled);
        check_equal(probe.trace[2], 21);
    }

    it("rejects recursive dispatch on the same mutable chain") {
        cleartty_action_chain chain;
        reentry_probe probe = {&chain, CLEARTTY_OK};
        cleartty_action_request request = {CLEARTTY_ACTION_COPY, 'C', 0u, {NULL, 0u}};
        cleartty_action_response response = {false};
        check_equal(cleartty_action_chain_init(&chain, &probe, reentry_target), CLEARTTY_OK);
        check_equal(cleartty_action_chain_dispatch(&chain, &request, &response), CLEARTTY_OK);
        check_equal(probe.nested_status, CLEARTTY_INVALID_STATE);
        check_true(response.handled);
    }
}
