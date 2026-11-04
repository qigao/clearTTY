#include <cleartty/palette.h>
#include <tinytest.h>
#include <string.h>

suite("bounded command palette catalogue") {
    it("offers Vi browsing by its reflected action and human label") {
        gty_palette_result result;
        check_equal(gty_palette_filter(vstr_from_cstr("Vi history"),gty_palette_actions(),&result),GTY_OK);
        check_equal(result.count,(size_t)1u); check_equal(result.commands[0]->action,GTY_ACTION_TOGGLE_VI);
        check_equal(gty_palette_filter(vstr_from_cstr("toggle_vi"),0u,&result),GTY_OK); check_equal(result.count,(size_t)0u);
    }
    it("filters both session save commands by availability and reflected name") {
        gty_palette_result result;
        const uint64_t mask = gty_action_mask(GTY_ACTION_SAVE_SESSION) | gty_action_mask(GTY_ACTION_SAVE_SESSION_AS);
        check_equal(gty_palette_filter(vstr_from_cstr("save workspace"), mask, &result), GTY_OK);
        check_equal(result.count, (size_t)2u); check_equal(result.commands[0]->action, GTY_ACTION_SAVE_SESSION);
        check_equal(result.commands[1]->action, GTY_ACTION_SAVE_SESSION_AS);
        check_equal(gty_palette_filter(vstr_from_cstr("save_session_as"), mask, &result), GTY_OK);
        check_equal(result.count, (size_t)1u); check_equal(result.commands[0]->action, GTY_ACTION_SAVE_SESSION_AS);
        check_equal(gty_palette_filter(vstr_from_cstr("save"), 0u, &result), GTY_OK); check_equal(result.count, (size_t)0u);
    }
    it("exposes profile creation only when a catalogue and tab capacity are available") {
        gty_palette_result result;
        check_equal(gty_palette_filter(vstr_from_cstr("new_tab_profile"), gty_action_mask(GTY_ACTION_NEW_TAB_PROFILE), &result), GTY_OK);
        check_equal(result.count, (size_t)1u); check_equal(result.commands[0]->action, GTY_ACTION_NEW_TAB_PROFILE);
        check_equal(gty_palette_filter(vstr_from_cstr("launch profile"), 0u, &result), GTY_OK); check_equal(result.count, (size_t)0u);
    }
    it("filters tab and pane detach by current window admission") {
        gty_palette_result result;
        uint64_t available = gty_action_mask(GTY_ACTION_DETACH_TAB) | gty_action_mask(GTY_ACTION_DETACH_PANE);
        check_equal(gty_palette_filter(vstr_from_cstr("detach window"), available, &result), GTY_OK);
        check_equal(result.count, (size_t)2u);
        check_equal(result.commands[0]->action, GTY_ACTION_DETACH_TAB);
        check_equal(result.commands[1]->action, GTY_ACTION_DETACH_PANE);
        check_equal(gty_palette_filter(vstr_from_cstr("detach_pane"), available, &result), GTY_OK);
        check_equal(result.count, (size_t)1u); check_equal(result.commands[0]->action, GTY_ACTION_DETACH_PANE);
        check_equal(gty_palette_filter(vstr_from_cstr("detach"), 0u, &result), GTY_OK);
        check_equal(result.count, (size_t)0u);
    }
    it("admits the rename editor by reflected name and label") {
        gty_palette_result result;
        uint64_t available = gty_action_mask(GTY_ACTION_RENAME_TAB);
        check_equal(gty_palette_filter(vstr_from_cstr("rename tab"), available, &result), GTY_OK);
        check_equal(result.count, (size_t)1u); check_equal(result.commands[0]->action, GTY_ACTION_RENAME_TAB);
        check_equal(gty_palette_filter(vstr_from_cstr("rename_tab"), 0u, &result), GTY_OK);
        check_equal(result.count, (size_t)0u);
    }
    it("exposes only the admitted tab movement directions") {
        gty_palette_result result;
        uint64_t available = gty_action_mask(GTY_ACTION_MOVE_TAB_LEFT) | gty_action_mask(GTY_ACTION_MOVE_TAB_RIGHT);
        check_equal(gty_palette_filter(vstr_from_cstr("move tab"), available, &result), GTY_OK);
        check_equal(result.count, (size_t)2u);
        check_equal(result.commands[0]->action, GTY_ACTION_MOVE_TAB_LEFT);
        check_equal(result.commands[1]->action, GTY_ACTION_MOVE_TAB_RIGHT);
        check_equal(gty_palette_filter(vstr_from_cstr("move_tab_left"),
            gty_action_mask(GTY_ACTION_MOVE_TAB_RIGHT), &result), GTY_OK);
        check_equal(result.count, (size_t)0u);
    }
    it("filters zoom by its label and reflected action only when available") {
        gty_palette_result result;
        uint64_t available = gty_action_mask(GTY_ACTION_TOGGLE_PANE_ZOOM);
        check_equal(gty_palette_filter(vstr_from_cstr("focused zoom"), available, &result), GTY_OK);
        check_equal(result.count, (size_t)1u);
        check_equal(result.commands[0]->action, GTY_ACTION_TOGGLE_PANE_ZOOM);
        check_equal(gty_palette_filter(vstr_from_cstr("toggle_pane_zoom"), available, &result), GTY_OK);
        check_equal(result.count, (size_t)1u);
        check_equal(gty_palette_filter(vstr_from_cstr("zoom"), 0u, &result), GTY_OK);
        check_equal(result.count, (size_t)0u);
    }
    it("keeps ratio reset separate from split creation filtering at capacity") {
        gty_palette_result result;
        uint64_t available = gty_action_mask(GTY_ACTION_EQUALIZE_PANES);
        check_equal(gty_palette_filter(vstr_from_cstr("split"), available, &result), GTY_OK);
        check_equal(result.count, (size_t)0u);
        check_equal(gty_palette_filter(vstr_from_cstr("ratios"), available, &result), GTY_OK);
        check_equal(result.count, (size_t)1u);
        check_equal(result.commands[0]->action, GTY_ACTION_EQUALIZE_PANES);
    }
    it("lists only implemented commands in stable order") {
        gty_palette_result result;
        uint64_t actions = gty_palette_actions();
        check_equal(gty_palette_filter(vstr_from_cstr(""), UINT64_MAX, &result), GTY_OK);
        check_equal(result.count, (size_t)GTY_PALETTE_MAX_COMMANDS);
        check_equal(result.commands[0]->action, GTY_ACTION_COPY);
        check_equal(result.commands[5]->action, GTY_ACTION_SCROLL_LINE_DOWN);
        check_true((actions & gty_action_mask(GTY_ACTION_RELOAD_CONFIG)) != 0u);
        check_true((actions & gty_action_mask(GTY_ACTION_NEW_TAB)) != 0u);
        check_equal(result.commands[9]->action, GTY_ACTION_PREVIOUS_TAB);
        check_equal(actions & gty_action_mask(GTY_ACTION_COMMAND_PALETTE), UINT64_C(0));
        check_equal(actions & gty_action_mask(GTY_ACTION_RESET_TERMINAL), UINT64_C(0));
        check_true((actions & gty_action_mask(GTY_ACTION_PREVIOUS_PROMPT)) != 0u);
        check_true((actions & gty_action_mask(GTY_ACTION_SELECT_NEXT_OUTPUT)) != 0u);
    }
    it("matches all tokens against labels and reflected action names ignoring ASCII case") {
        gty_palette_result result;
        check_equal(gty_palette_filter(vstr_from_cstr("  uP\tSCROLL "), gty_palette_actions(), &result), GTY_OK);
        check_equal(result.count, (size_t)1u);
        check_equal(result.commands[0]->action, GTY_ACTION_SCROLL_LINE_UP);
        check_equal(gty_palette_filter(vstr_from_cstr("configuration reload"), gty_palette_actions(), &result), GTY_OK);
        check_equal(result.commands[0]->action, GTY_ACTION_RELOAD_CONFIG);
        check_equal(gty_palette_filter(vstr_from_cstr("scroll_line_d"), gty_palette_actions(), &result), GTY_OK);
        check_equal(result.count, (size_t)1u);
        check_equal(result.commands[0]->action, GTY_ACTION_SCROLL_LINE_DOWN);
        check_equal(gty_palette_filter(vstr_from_cstr("reload viewport"), gty_palette_actions(), &result), GTY_OK);
        check_equal(result.count, (size_t)0u);
    }
    it("intersects filtering with current caller capabilities") {
        gty_palette_result result;
        uint64_t available = gty_action_mask(GTY_ACTION_SEARCH) | gty_action_mask(GTY_ACTION_COPY);
        check_equal(gty_palette_filter(vstr_from_cstr(""), available, &result), GTY_OK);
        check_equal(result.count, (size_t)2u);
        check_equal(result.commands[1]->action, GTY_ACTION_SEARCH);
        check_equal(gty_palette_filter(vstr_from_cstr("reload"), available, &result), GTY_OK);
        check_equal(result.count, (size_t)0u);
        check_equal(gty_palette_filter(vstr_from_cstr(""), 0u, &result), GTY_OK);
        check_equal(result.count, (size_t)0u);
    }
    it("accepts bounded UTF-8 and whitespace while retaining no query storage") {
        char query[] = "copy";
        gty_palette_result result;
        check_equal(gty_palette_filter(vstr_from_cstr(query), gty_palette_actions(), &result), GTY_OK);
        memset(query, 'x', sizeof(query) - 1u);
        check_equal(result.commands[0]->label, "Copy selection or viewport");
        check_equal(gty_palette_filter(vstr_from_cstr("\r\n\t "), gty_palette_actions(), &result), GTY_OK);
        check_equal(result.count, (size_t)GTY_PALETTE_MAX_COMMANDS);
        check_equal(gty_palette_filter(vstr_from_cstr("\xe4\xb8\xad\xe6\x96\x87"), gty_palette_actions(), &result), GTY_OK);
        check_equal(result.count, (size_t)0u);
    }
    it("rejects invalid controls UTF-8 and budgets without changing output") {
        char query[GTY_PALETTE_MAX_QUERY_BYTES + 1];
        gty_palette_result result;
        check_equal(gty_palette_filter(vstr_from_cstr("copy"), gty_palette_actions(), &result), GTY_OK);
        memset(query, ' ', sizeof(query));
        check_equal(gty_palette_filter(vstr_from_buf(query, GTY_PALETTE_MAX_QUERY_SCALARS),
            gty_palette_actions(), &result), GTY_OK);
        check_equal(result.count, (size_t)GTY_PALETTE_MAX_COMMANDS);
        check_equal(gty_palette_filter(vstr_from_buf(query, GTY_PALETTE_MAX_QUERY_SCALARS + 1u),
            gty_palette_actions(), &result), GTY_CAPACITY_EXCEEDED);
        check_equal(gty_palette_filter(vstr_from_buf(query, sizeof(query)),
            gty_palette_actions(), &result), GTY_CAPACITY_EXCEEDED);
        check_equal(gty_palette_filter(vstr_from_cstr("\xc0\xaf"), gty_palette_actions(), &result), GTY_INVALID_DATA);
        check_equal(gty_palette_filter(vstr_from_cstr("\xc2\x85"), gty_palette_actions(), &result), GTY_INVALID_DATA);
        query[0] = '\0';
        check_equal(gty_palette_filter(vstr_from_buf(query, 1u), gty_palette_actions(), &result), GTY_INVALID_DATA);
        check_equal(result.count, (size_t)GTY_PALETTE_MAX_COMMANDS);
        check_equal(result.commands[0]->action, GTY_ACTION_COPY);
    }
}
