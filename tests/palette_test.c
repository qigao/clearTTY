#include <cleartty/palette.h>
#include <tinytest.h>
#include <string.h>

suite("bounded command palette catalogue") {
    it("offers Vi browsing by its reflected action and human label") {
        cleartty_palette_result result;
        check_equal(cleartty_palette_filter(vstr_from_cstr("Vi history"),cleartty_palette_actions(),&result),CLEARTTY_OK);
        check_equal(result.count,(size_t)1u); check_equal(result.commands[0]->action,CLEARTTY_ACTION_TOGGLE_VI);
        check_equal(cleartty_palette_filter(vstr_from_cstr("toggle_vi"),0u,&result),CLEARTTY_OK); check_equal(result.count,(size_t)0u);
    }
    it("filters both session save commands by availability and reflected name") {
        cleartty_palette_result result;
        const uint64_t mask = cleartty_action_mask(CLEARTTY_ACTION_SAVE_SESSION) | cleartty_action_mask(CLEARTTY_ACTION_SAVE_SESSION_AS);
        check_equal(cleartty_palette_filter(vstr_from_cstr("save workspace"), mask, &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)2u); check_equal(result.commands[0]->action, CLEARTTY_ACTION_SAVE_SESSION);
        check_equal(result.commands[1]->action, CLEARTTY_ACTION_SAVE_SESSION_AS);
        check_equal(cleartty_palette_filter(vstr_from_cstr("save_session_as"), mask, &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)1u); check_equal(result.commands[0]->action, CLEARTTY_ACTION_SAVE_SESSION_AS);
        check_equal(cleartty_palette_filter(vstr_from_cstr("save"), 0u, &result), CLEARTTY_OK); check_equal(result.count, (size_t)0u);
    }
    it("exposes profile creation only when a catalogue and tab capacity are available") {
        cleartty_palette_result result;
        check_equal(cleartty_palette_filter(vstr_from_cstr("new_tab_profile"), cleartty_action_mask(CLEARTTY_ACTION_NEW_TAB_PROFILE), &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)1u); check_equal(result.commands[0]->action, CLEARTTY_ACTION_NEW_TAB_PROFILE);
        check_equal(cleartty_palette_filter(vstr_from_cstr("launch profile"), 0u, &result), CLEARTTY_OK); check_equal(result.count, (size_t)0u);
    }
    it("filters tab and pane detach by current window admission") {
        cleartty_palette_result result;
        uint64_t available = cleartty_action_mask(CLEARTTY_ACTION_DETACH_TAB) | cleartty_action_mask(CLEARTTY_ACTION_DETACH_PANE);
        check_equal(cleartty_palette_filter(vstr_from_cstr("detach window"), available, &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)2u);
        check_equal(result.commands[0]->action, CLEARTTY_ACTION_DETACH_TAB);
        check_equal(result.commands[1]->action, CLEARTTY_ACTION_DETACH_PANE);
        check_equal(cleartty_palette_filter(vstr_from_cstr("detach_pane"), available, &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)1u); check_equal(result.commands[0]->action, CLEARTTY_ACTION_DETACH_PANE);
        check_equal(cleartty_palette_filter(vstr_from_cstr("detach"), 0u, &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)0u);
    }
    it("admits the rename editor by reflected name and label") {
        cleartty_palette_result result;
        uint64_t available = cleartty_action_mask(CLEARTTY_ACTION_RENAME_TAB);
        check_equal(cleartty_palette_filter(vstr_from_cstr("rename tab"), available, &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)1u); check_equal(result.commands[0]->action, CLEARTTY_ACTION_RENAME_TAB);
        check_equal(cleartty_palette_filter(vstr_from_cstr("rename_tab"), 0u, &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)0u);
    }
    it("exposes only the admitted tab movement directions") {
        cleartty_palette_result result;
        uint64_t available = cleartty_action_mask(CLEARTTY_ACTION_MOVE_TAB_LEFT) | cleartty_action_mask(CLEARTTY_ACTION_MOVE_TAB_RIGHT);
        check_equal(cleartty_palette_filter(vstr_from_cstr("move tab"), available, &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)2u);
        check_equal(result.commands[0]->action, CLEARTTY_ACTION_MOVE_TAB_LEFT);
        check_equal(result.commands[1]->action, CLEARTTY_ACTION_MOVE_TAB_RIGHT);
        check_equal(cleartty_palette_filter(vstr_from_cstr("move_tab_left"),
            cleartty_action_mask(CLEARTTY_ACTION_MOVE_TAB_RIGHT), &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)0u);
    }
    it("filters zoom by its label and reflected action only when available") {
        cleartty_palette_result result;
        uint64_t available = cleartty_action_mask(CLEARTTY_ACTION_TOGGLE_PANE_ZOOM);
        check_equal(cleartty_palette_filter(vstr_from_cstr("focused zoom"), available, &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)1u);
        check_equal(result.commands[0]->action, CLEARTTY_ACTION_TOGGLE_PANE_ZOOM);
        check_equal(cleartty_palette_filter(vstr_from_cstr("toggle_pane_zoom"), available, &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)1u);
        check_equal(cleartty_palette_filter(vstr_from_cstr("zoom"), 0u, &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)0u);
    }
    it("keeps ratio reset separate from split creation filtering at capacity") {
        cleartty_palette_result result;
        uint64_t available = cleartty_action_mask(CLEARTTY_ACTION_EQUALIZE_PANES);
        check_equal(cleartty_palette_filter(vstr_from_cstr("split"), available, &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)0u);
        check_equal(cleartty_palette_filter(vstr_from_cstr("ratios"), available, &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)1u);
        check_equal(result.commands[0]->action, CLEARTTY_ACTION_EQUALIZE_PANES);
    }
    it("lists only implemented commands in stable order") {
        cleartty_palette_result result;
        uint64_t actions = cleartty_palette_actions();
        check_equal(cleartty_palette_filter(vstr_from_cstr(""), UINT64_MAX, &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)CLEARTTY_PALETTE_MAX_COMMANDS);
        check_equal(result.commands[0]->action, CLEARTTY_ACTION_COPY);
        check_equal(result.commands[5]->action, CLEARTTY_ACTION_SCROLL_LINE_DOWN);
        check_true((actions & cleartty_action_mask(CLEARTTY_ACTION_RELOAD_CONFIG)) != 0u);
        check_true((actions & cleartty_action_mask(CLEARTTY_ACTION_NEW_TAB)) != 0u);
        check_equal(result.commands[9]->action, CLEARTTY_ACTION_PREVIOUS_TAB);
        check_equal(actions & cleartty_action_mask(CLEARTTY_ACTION_COMMAND_PALETTE), UINT64_C(0));
        check_equal(actions & cleartty_action_mask(CLEARTTY_ACTION_RESET_TERMINAL), UINT64_C(0));
        check_true((actions & cleartty_action_mask(CLEARTTY_ACTION_PREVIOUS_PROMPT)) != 0u);
        check_true((actions & cleartty_action_mask(CLEARTTY_ACTION_SELECT_NEXT_OUTPUT)) != 0u);
    }
    it("matches all tokens against labels and reflected action names ignoring ASCII case") {
        cleartty_palette_result result;
        check_equal(cleartty_palette_filter(vstr_from_cstr("  uP\tSCROLL "), cleartty_palette_actions(), &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)1u);
        check_equal(result.commands[0]->action, CLEARTTY_ACTION_SCROLL_LINE_UP);
        check_equal(cleartty_palette_filter(vstr_from_cstr("configuration reload"), cleartty_palette_actions(), &result), CLEARTTY_OK);
        check_equal(result.commands[0]->action, CLEARTTY_ACTION_RELOAD_CONFIG);
        check_equal(cleartty_palette_filter(vstr_from_cstr("scroll_line_d"), cleartty_palette_actions(), &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)1u);
        check_equal(result.commands[0]->action, CLEARTTY_ACTION_SCROLL_LINE_DOWN);
        check_equal(cleartty_palette_filter(vstr_from_cstr("reload viewport"), cleartty_palette_actions(), &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)0u);
    }
    it("intersects filtering with current caller capabilities") {
        cleartty_palette_result result;
        uint64_t available = cleartty_action_mask(CLEARTTY_ACTION_SEARCH) | cleartty_action_mask(CLEARTTY_ACTION_COPY);
        check_equal(cleartty_palette_filter(vstr_from_cstr(""), available, &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)2u);
        check_equal(result.commands[1]->action, CLEARTTY_ACTION_SEARCH);
        check_equal(cleartty_palette_filter(vstr_from_cstr("reload"), available, &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)0u);
        check_equal(cleartty_palette_filter(vstr_from_cstr(""), 0u, &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)0u);
    }
    it("accepts bounded UTF-8 and whitespace while retaining no query storage") {
        char query[] = "copy";
        cleartty_palette_result result;
        check_equal(cleartty_palette_filter(vstr_from_cstr(query), cleartty_palette_actions(), &result), CLEARTTY_OK);
        memset(query, 'x', sizeof(query) - 1u);
        check_equal(result.commands[0]->label, "Copy selection or viewport");
        check_equal(cleartty_palette_filter(vstr_from_cstr("\r\n\t "), cleartty_palette_actions(), &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)CLEARTTY_PALETTE_MAX_COMMANDS);
        check_equal(cleartty_palette_filter(vstr_from_cstr("\xe4\xb8\xad\xe6\x96\x87"), cleartty_palette_actions(), &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)0u);
    }
    it("rejects invalid controls UTF-8 and budgets without changing output") {
        char query[CLEARTTY_PALETTE_MAX_QUERY_BYTES + 1];
        cleartty_palette_result result;
        check_equal(cleartty_palette_filter(vstr_from_cstr("copy"), cleartty_palette_actions(), &result), CLEARTTY_OK);
        memset(query, ' ', sizeof(query));
        check_equal(cleartty_palette_filter(vstr_from_buf(query, CLEARTTY_PALETTE_MAX_QUERY_SCALARS),
            cleartty_palette_actions(), &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)CLEARTTY_PALETTE_MAX_COMMANDS);
        check_equal(cleartty_palette_filter(vstr_from_buf(query, CLEARTTY_PALETTE_MAX_QUERY_SCALARS + 1u),
            cleartty_palette_actions(), &result), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_palette_filter(vstr_from_buf(query, sizeof(query)),
            cleartty_palette_actions(), &result), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_palette_filter(vstr_from_cstr("\xc0\xaf"), cleartty_palette_actions(), &result), CLEARTTY_INVALID_DATA);
        check_equal(cleartty_palette_filter(vstr_from_cstr("\xc2\x85"), cleartty_palette_actions(), &result), CLEARTTY_INVALID_DATA);
        query[0] = '\0';
        check_equal(cleartty_palette_filter(vstr_from_buf(query, 1u), cleartty_palette_actions(), &result), CLEARTTY_INVALID_DATA);
        check_equal(result.count, (size_t)CLEARTTY_PALETTE_MAX_COMMANDS);
        check_equal(result.commands[0]->action, CLEARTTY_ACTION_COPY);
    }
}
