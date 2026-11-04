#include <cleartty/actions.h>
#include <tinytest.h>

typedef struct action_probe {
    int trace[16];
    size_t trace_count;
    size_t target_calls;
    bool fail_target;
} action_probe;

typedef struct action_stage { action_probe *probe; int id; } action_stage;

static cmeta_status action_target(void *context, const gty_action_request *request,
                                  gty_action_response *response) {
    action_probe *probe = (action_probe *)context;
    ++probe->target_calls;
    probe->trace[probe->trace_count++] = 9;
    if (probe->fail_target) return CMETA_CALLBACK_ERROR;
    response->handled = request->action != GTY_ACTION_NONE;
    return CMETA_OK;
}

static cmeta_status action_before(void *context, const gty_action_request *request,
                                  bool *proceed) {
    action_stage *stage = (action_stage *)context;
    (void)request;
    stage->probe->trace[stage->probe->trace_count++] = stage->id;
    *proceed = true;
    return CMETA_OK;
}

static void action_after(void *context, const gty_action_request *request,
                         const gty_action_response *response) {
    action_stage *stage = (action_stage *)context;
    (void)request;
    (void)response;
    stage->probe->trace[stage->probe->trace_count++] = stage->id + 10;
}

static void action_error(void *context, const gty_action_request *request,
                         cmeta_status status) {
    action_stage *stage = (action_stage *)context;
    (void)request;
    (void)status;
    stage->probe->trace[stage->probe->trace_count++] = stage->id + 20;
}

typedef struct reentry_probe { gty_action_chain *chain; gty_status nested_status; } reentry_probe;

static cmeta_status reentry_target(void *context, const gty_action_request *request,
                                   gty_action_response *response) {
    reentry_probe *probe = (reentry_probe *)context;
    gty_action_response nested = {false};
    probe->nested_status = gty_action_chain_dispatch(probe->chain, request, &nested);
    response->handled = true;
    return CMETA_OK;
}

suite("action interception and keybinds") {
    it("keeps action enum values reflected and parseable") {
        gty_action action = GTY_ACTION_NONE;
        check_true(gty_action_from_string("copy", &action));
        check_equal(action, GTY_ACTION_COPY);
        check_true(gty_action_from_string("reload_config", &action));
        check_equal(action, GTY_ACTION_RELOAD_CONFIG);
        check_equal(gty_action_to_string(GTY_ACTION_COMMAND_PALETTE), "command_palette");
        check_equal((int)GTY_ACTION_NEXT_TAB, 14);
        check_equal((int)GTY_ACTION_PREVIOUS_TAB, 15);
        check_true(gty_action_from_string("next_tab", &action));
        check_equal(action, GTY_ACTION_NEXT_TAB);
        check_equal(gty_action_to_string(GTY_ACTION_PREVIOUS_TAB), "previous_tab");
        check_equal((int)GTY_ACTION_CLOSE_PANE, 16);
        check_equal((int)GTY_ACTION_EQUALIZE_PANES, 23);
        check_equal((int)GTY_ACTION_LINKS, 24);
        check_equal((int)GTY_ACTION_TOGGLE_PANE_ZOOM, 25);
        check_equal((int)GTY_ACTION_MOVE_TAB_LEFT, 26);
        check_equal((int)GTY_ACTION_MOVE_TAB_RIGHT, 27);
        check_equal((int)GTY_ACTION_RENAME_TAB, 28);
        check_equal((int)GTY_ACTION_DETACH_TAB, 29); check_equal((int)GTY_ACTION_DETACH_PANE, 30);
        check_equal((int)GTY_ACTION_NEW_TAB_PROFILE, 31);
        check_equal((int)GTY_ACTION_SAVE_SESSION, 32); check_equal((int)GTY_ACTION_SAVE_SESSION_AS, 33);
        check_equal((int)GTY_ACTION_KEY_PREFIX, 34); check_equal((int)GTY_ACTION_FOCUS_PANE_DOWN, 39);
        check_equal((int)GTY_ACTION_PREVIOUS_PROMPT,40); check_equal((int)GTY_ACTION_SELECT_NEXT_OUTPUT,43);
        check_equal((int)GTY_ACTION_TOGGLE_VI,44);
        check_equal(gty_action_meta()->count, (size_t)45u);
        for (int i = 0; i < 45; ++i) {
            gty_action parsed = GTY_ACTION_NONE;
            check_true(gty_action_from_string(gty_action_to_string((gty_action)i), &parsed));
            check_equal((int)parsed, i);
        }
    }

    it("copies and sorts bounded keybinds for allocation-free lookup") {
        const gty_keybind entries[] = {
            {'V', GTY_MOD_CONTROL, GTY_ACTION_PASTE},
            {'C', GTY_MOD_CONTROL, GTY_ACTION_COPY},
            {'T', GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_NEW_TAB}
        };
        gty_keybind_table table;
        gty_action action = GTY_ACTION_NONE;
        check_equal(gty_keybind_table_init(&table, entries, 3u), GTY_OK);
        check_true(gty_keybind_table_lookup(&table, 'C', GTY_MOD_CONTROL, &action));
        check_equal(action, GTY_ACTION_COPY);
        check_false(gty_keybind_table_lookup(&table, 'C', GTY_MOD_ALT, &action));
        check_equal(action, GTY_ACTION_COPY);
    }

    it("rejects duplicate keybinds without publishing a partial table") {
        const gty_keybind entries[] = {
            {'C', GTY_MOD_CONTROL, GTY_ACTION_COPY},
            {'C', GTY_MOD_CONTROL, GTY_ACTION_CLOSE_TAB}
        };
        gty_keybind_table table;
        check_equal(gty_keybind_table_init(&table, entries, 2u), GTY_INVALID_DATA);
        check_equal(table.count, (size_t)0u);
    }

    it("runs before hooks forward and after hooks backward") {
        action_probe probe = {0};
        action_stage first = {&probe, 1};
        action_stage second = {&probe, 2};
        gty_action_chain chain;
        const gty_action_interceptor_hook first_hook =
            {&first, action_before, action_after, action_error};
        const gty_action_interceptor_hook second_hook =
            {&second, action_before, action_after, action_error};
        gty_action_request request = {GTY_ACTION_COPY, 'C', GTY_MOD_CONTROL, {NULL, 0u}};
        gty_action_response response = {false};
        check_equal(gty_action_chain_init(&chain, &probe, action_target), GTY_OK);
        check_equal(gty_action_chain_add(&chain, first_hook), GTY_OK);
        check_equal(gty_action_chain_add(&chain, second_hook), GTY_OK);
        check_equal(gty_action_chain_dispatch(&chain, &request, &response), GTY_OK);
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
        gty_action_modal_gate gate = {true, gty_action_mask(GTY_ACTION_COPY), 0u};
        gty_action_chain chain;
        const gty_action_interceptor_hook gate_hook =
            {&gate, gty_action_modal_before, NULL, NULL};
        gty_action_request request = {GTY_ACTION_PASTE, 'V', GTY_MOD_CONTROL, {NULL, 0u}};
        gty_action_response response = {false};
        check_equal(gty_action_chain_init(&chain, &probe, action_target), GTY_OK);
        check_equal(gty_action_chain_add(&chain, gate_hook), GTY_OK);
        check_equal(gty_action_chain_dispatch(&chain, &request, &response), GTY_OK);
        check_true(response.handled);
        check_equal(gate.consumed_count, (size_t)1u);
        check_equal(probe.target_calls, (size_t)0u);
    }

    it("unwinds target failures and preserves the caller response") {
        action_probe probe = {0};
        action_stage first = {&probe, 1};
        gty_action_chain chain;
        const gty_action_interceptor_hook first_hook =
            {&first, action_before, action_after, action_error};
        gty_action_request request = {GTY_ACTION_COPY, 'C', 0u, {NULL, 0u}};
        gty_action_response response = {true};
        probe.fail_target = true;
        check_equal(gty_action_chain_init(&chain, &probe, action_target), GTY_OK);
        check_equal(gty_action_chain_add(&chain, first_hook), GTY_OK);
        check_equal(gty_action_chain_dispatch(&chain, &request, &response), GTY_CALLBACK_ERROR);
        check_true(response.handled);
        check_equal(probe.trace[2], 21);
    }

    it("rejects recursive dispatch on the same mutable chain") {
        gty_action_chain chain;
        reentry_probe probe = {&chain, GTY_OK};
        gty_action_request request = {GTY_ACTION_COPY, 'C', 0u, {NULL, 0u}};
        gty_action_response response = {false};
        check_equal(gty_action_chain_init(&chain, &probe, reentry_target), GTY_OK);
        check_equal(gty_action_chain_dispatch(&chain, &request, &response), GTY_OK);
        check_equal(probe.nested_status, GTY_INVALID_STATE);
        check_true(response.handled);
    }
}
