#ifndef CLEARTTY_ACTIONS_H
#define CLEARTTY_ACTIONS_H

#include <cleartty/status.h>
#include <cmeta/ace_interceptor.h>
#include <cmeta/enum.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <core/vstr.h>

#define CLEARTTY_ACTION_SCHEMA(M) \
    Schema(M, \
    (CLEARTTY_ACTION_NONE, 0, "none"), \
    (CLEARTTY_ACTION_TEXT, 1, "text"), \
    (CLEARTTY_ACTION_COPY, 2, "copy"), \
    (CLEARTTY_ACTION_PASTE, 3, "paste"), \
    (CLEARTTY_ACTION_NEW_TAB, 4, "new_tab"), \
    (CLEARTTY_ACTION_CLOSE_TAB, 5, "close_tab"), \
    (CLEARTTY_ACTION_SPLIT_HORIZONTAL, 6, "split_horizontal"), \
    (CLEARTTY_ACTION_SPLIT_VERTICAL, 7, "split_vertical"), \
    (CLEARTTY_ACTION_SEARCH, 8, "search"), \
    (CLEARTTY_ACTION_COMMAND_PALETTE, 9, "command_palette"), \
    (CLEARTTY_ACTION_SCROLL_LINE_UP, 10, "scroll_line_up"), \
    (CLEARTTY_ACTION_SCROLL_LINE_DOWN, 11, "scroll_line_down"), \
    (CLEARTTY_ACTION_RESET_TERMINAL, 12, "reset_terminal"), \
    (CLEARTTY_ACTION_RELOAD_CONFIG, 13, "reload_config"), \
    (CLEARTTY_ACTION_NEXT_TAB, 14, "next_tab"), \
    (CLEARTTY_ACTION_PREVIOUS_TAB, 15, "previous_tab")) \
    Schema(M, \
    (CLEARTTY_ACTION_CLOSE_PANE, 16, "close_pane"), \
    (CLEARTTY_ACTION_NEXT_PANE, 17, "next_pane"), \
    (CLEARTTY_ACTION_PREVIOUS_PANE, 18, "previous_pane"), \
    (CLEARTTY_ACTION_RESIZE_PANE_LEFT, 19, "resize_pane_left"), \
    (CLEARTTY_ACTION_RESIZE_PANE_RIGHT, 20, "resize_pane_right"), \
    (CLEARTTY_ACTION_RESIZE_PANE_UP, 21, "resize_pane_up"), \
    (CLEARTTY_ACTION_RESIZE_PANE_DOWN, 22, "resize_pane_down"), \
    (CLEARTTY_ACTION_EQUALIZE_PANES, 23, "equalize_panes"), \
    (CLEARTTY_ACTION_LINKS, 24, "links"), \
    (CLEARTTY_ACTION_TOGGLE_PANE_ZOOM, 25, "toggle_pane_zoom"), \
    (CLEARTTY_ACTION_MOVE_TAB_LEFT, 26, "move_tab_left"), \
    (CLEARTTY_ACTION_MOVE_TAB_RIGHT, 27, "move_tab_right"), \
    (CLEARTTY_ACTION_RENAME_TAB, 28, "rename_tab"), \
    (CLEARTTY_ACTION_DETACH_TAB, 29, "detach_tab"), \
    (CLEARTTY_ACTION_DETACH_PANE, 30, "detach_pane"), \
    (CLEARTTY_ACTION_NEW_TAB_PROFILE, 31, "new_tab_profile")) \
    Schema(M, \
    (CLEARTTY_ACTION_SAVE_SESSION, 32, "save_session"), \
    (CLEARTTY_ACTION_SAVE_SESSION_AS, 33, "save_session_as"), \
    (CLEARTTY_ACTION_KEY_PREFIX, 34, "prefix"), \
    (CLEARTTY_ACTION_SEND_PREFIX, 35, "send_prefix"), \
    (CLEARTTY_ACTION_FOCUS_PANE_LEFT, 36, "focus_pane_left"), \
    (CLEARTTY_ACTION_FOCUS_PANE_RIGHT, 37, "focus_pane_right"), \
    (CLEARTTY_ACTION_FOCUS_PANE_UP, 38, "focus_pane_up"), \
    (CLEARTTY_ACTION_FOCUS_PANE_DOWN, 39, "focus_pane_down"), \
    (CLEARTTY_ACTION_PREVIOUS_PROMPT, 40, "previous_prompt"), \
    (CLEARTTY_ACTION_NEXT_PROMPT, 41, "next_prompt"), \
    (CLEARTTY_ACTION_SELECT_PREVIOUS_OUTPUT, 42, "select_previous_output"), \
    (CLEARTTY_ACTION_SELECT_NEXT_OUTPUT, 43, "select_next_output"), \
    (CLEARTTY_ACTION_TOGGLE_VI, 44, "toggle_vi"), \
    (CLEARTTY_ACTION_NEW_WINDOW, 45, "new_window"), \
    (CLEARTTY_ACTION_OPEN_SETTINGS, 46, "open_settings"))

/* Replay bounded groups using the SDK's enum projections. One schema remains
 * authoritative; the descriptor and exact same typed facade remain CMeta ABI. */
typedef enum cleartty_action { Replay(CLEARTTY_ACTION_SCHEMA, CMETA_ENUM_ITEM_DECL) } cleartty_action;
CMETA_LOCAL const cmeta_enum_item_desc cleartty_action__enum_items[] = {
    Replay(CLEARTTY_ACTION_SCHEMA, CMETA_ENUM_ITEM_DESC)
};
CMETA_LOCAL const cmeta_enum_desc cleartty_action__enum_meta = {
    "cleartty_action", cleartty_action__enum_items, sizeof(cleartty_action__enum_items) / sizeof(cleartty_action__enum_items[0])
};
CMETA_INLINE const cmeta_enum_desc *cleartty_action_meta(void) { return &cleartty_action__enum_meta; }
CMETA_INLINE const char *cleartty_action_to_string(cleartty_action a) { return cmeta_enum_to_string(cleartty_action_meta(), a); }
CMETA_INLINE const char *cleartty_action_to_symbol(cleartty_action a) { return cmeta_enum_to_symbol(cleartty_action_meta(), a); }
CMETA_INLINE bool cleartty_action_from_string(const char *s, cleartty_action *out) {
    int64_t raw;
    if (out == NULL || !cmeta_enum_from_string(cleartty_action_meta(), s, &raw)) return false;
    *out = (cleartty_action)raw; return true;
}
#undef CLEARTTY_ACTION_SCHEMA

enum {
    CLEARTTY_MOD_SHIFT = 1u << 0,
    CLEARTTY_MOD_CONTROL = 1u << 1,
    CLEARTTY_MOD_ALT = 1u << 2,
    CLEARTTY_MOD_SUPER = 1u << 3,
    /* Key-table namespace only; never an OS or PTY modifier. */
    CLEARTTY_MOD_PREFIX = 1u << 4
};

typedef struct cleartty_action_request {
    cleartty_action action;
    uint32_t key;
    uint32_t mods;
    vstr text;
} cleartty_action_request;

typedef struct cleartty_action_response { bool handled; } cleartty_action_response;

CMETA_INTERCEPTOR_TYPE(cleartty_action_interceptor, cleartty_action_request, cleartty_action_response);

enum { CLEARTTY_ACTION_MAX_HOOKS = 16, CLEARTTY_KEYBIND_MAX_ENTRIES = 64 };

typedef struct cleartty_action_chain {
    cleartty_action_interceptor interceptor;
    cleartty_action_interceptor_hook hooks[CLEARTTY_ACTION_MAX_HOOKS];
    size_t hook_count;
    bool invoking;
} cleartty_action_chain;

typedef struct cleartty_keybind {
    uint32_t key;
    uint32_t mods;
    cleartty_action action;
} cleartty_keybind;

typedef struct cleartty_keybind_table {
    cleartty_keybind entries[CLEARTTY_KEYBIND_MAX_ENTRIES];
    size_t count;
} cleartty_keybind_table;

typedef struct cleartty_action_modal_gate {
    bool active;
    uint64_t allowed_actions;
    size_t consumed_count;
} cleartty_action_modal_gate;

/* Target, hooks, and hook contexts are borrowed until chain reset/destroy. */
cleartty_status cleartty_action_chain_init(cleartty_action_chain *chain, void *target_context,
                                 cleartty_action_interceptor_target_fn target);
cleartty_status cleartty_action_chain_add(cleartty_action_chain *chain,
                                cleartty_action_interceptor_hook hook);
void cleartty_action_chain_reset(cleartty_action_chain *chain);

/* Synchronous dispatch never retains request.text. On failure response is unchanged. */
cleartty_status cleartty_action_chain_dispatch(cleartty_action_chain *chain,
                                     const cleartty_action_request *request,
                                     cleartty_action_response *response);

/* Copies, sorts, and owns entries. Duplicate/invalid entries fail closed.
 * Prefix bindings require exactly one Ctrl+A..Z=prefix declaration; that
 * declaration requires at least one Prefix binding. send_prefix is secondary
 * only. No nested prefixes. Invalid data clears the destination table. */
cleartty_status cleartty_keybind_table_init(cleartty_keybind_table *table,
                                  const cleartty_keybind *entries, size_t count);
bool cleartty_keybind_table_lookup(const cleartty_keybind_table *table, uint32_t key,
                              uint32_t mods, cleartty_action *out_action);

uint64_t cleartty_action_mask(cleartty_action action);
cmeta_status cleartty_action_modal_before(void *context,
                                     const cleartty_action_request *request,
                                     bool *proceed);

#endif
