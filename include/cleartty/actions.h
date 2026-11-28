#ifndef CLEARTTY_ACTIONS_H
#define CLEARTTY_ACTIONS_H

#include <cleartty/status.h>
#include <cmeta/ace_interceptor.h>
#include <cmeta/enum.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <core/vstr.h>

#define GTY_ACTION_SCHEMA(M) \
    Schema(M, \
    (GTY_ACTION_NONE, 0, "none"), \
    (GTY_ACTION_TEXT, 1, "text"), \
    (GTY_ACTION_COPY, 2, "copy"), \
    (GTY_ACTION_PASTE, 3, "paste"), \
    (GTY_ACTION_NEW_TAB, 4, "new_tab"), \
    (GTY_ACTION_CLOSE_TAB, 5, "close_tab"), \
    (GTY_ACTION_SPLIT_HORIZONTAL, 6, "split_horizontal"), \
    (GTY_ACTION_SPLIT_VERTICAL, 7, "split_vertical"), \
    (GTY_ACTION_SEARCH, 8, "search"), \
    (GTY_ACTION_COMMAND_PALETTE, 9, "command_palette"), \
    (GTY_ACTION_SCROLL_LINE_UP, 10, "scroll_line_up"), \
    (GTY_ACTION_SCROLL_LINE_DOWN, 11, "scroll_line_down"), \
    (GTY_ACTION_RESET_TERMINAL, 12, "reset_terminal"), \
    (GTY_ACTION_RELOAD_CONFIG, 13, "reload_config"), \
    (GTY_ACTION_NEXT_TAB, 14, "next_tab"), \
    (GTY_ACTION_PREVIOUS_TAB, 15, "previous_tab")) \
    Schema(M, \
    (GTY_ACTION_CLOSE_PANE, 16, "close_pane"), \
    (GTY_ACTION_NEXT_PANE, 17, "next_pane"), \
    (GTY_ACTION_PREVIOUS_PANE, 18, "previous_pane"), \
    (GTY_ACTION_RESIZE_PANE_LEFT, 19, "resize_pane_left"), \
    (GTY_ACTION_RESIZE_PANE_RIGHT, 20, "resize_pane_right"), \
    (GTY_ACTION_RESIZE_PANE_UP, 21, "resize_pane_up"), \
    (GTY_ACTION_RESIZE_PANE_DOWN, 22, "resize_pane_down"), \
    (GTY_ACTION_EQUALIZE_PANES, 23, "equalize_panes"), \
    (GTY_ACTION_LINKS, 24, "links"), \
    (GTY_ACTION_TOGGLE_PANE_ZOOM, 25, "toggle_pane_zoom"), \
    (GTY_ACTION_MOVE_TAB_LEFT, 26, "move_tab_left"), \
    (GTY_ACTION_MOVE_TAB_RIGHT, 27, "move_tab_right"), \
    (GTY_ACTION_RENAME_TAB, 28, "rename_tab"), \
    (GTY_ACTION_DETACH_TAB, 29, "detach_tab"), \
    (GTY_ACTION_DETACH_PANE, 30, "detach_pane"), \
    (GTY_ACTION_NEW_TAB_PROFILE, 31, "new_tab_profile")) \
    Schema(M, \
    (GTY_ACTION_SAVE_SESSION, 32, "save_session"), \
    (GTY_ACTION_SAVE_SESSION_AS, 33, "save_session_as"), \
    (GTY_ACTION_KEY_PREFIX, 34, "prefix"), \
    (GTY_ACTION_SEND_PREFIX, 35, "send_prefix"), \
    (GTY_ACTION_FOCUS_PANE_LEFT, 36, "focus_pane_left"), \
    (GTY_ACTION_FOCUS_PANE_RIGHT, 37, "focus_pane_right"), \
    (GTY_ACTION_FOCUS_PANE_UP, 38, "focus_pane_up"), \
    (GTY_ACTION_FOCUS_PANE_DOWN, 39, "focus_pane_down"), \
    (GTY_ACTION_PREVIOUS_PROMPT, 40, "previous_prompt"), \
    (GTY_ACTION_NEXT_PROMPT, 41, "next_prompt"), \
    (GTY_ACTION_SELECT_PREVIOUS_OUTPUT, 42, "select_previous_output"), \
    (GTY_ACTION_SELECT_NEXT_OUTPUT, 43, "select_next_output"), \
    (GTY_ACTION_TOGGLE_VI, 44, "toggle_vi"))

/* Replay bounded groups using the SDK's enum projections. One schema remains
 * authoritative; the descriptor and exact same typed facade remain CMeta ABI. */
typedef enum gty_action { Replay(GTY_ACTION_SCHEMA, CMETA_ENUM_ITEM_DECL) } gty_action;
CMETA_LOCAL const cmeta_enum_item_desc gty_action__enum_items[] = {
    Replay(GTY_ACTION_SCHEMA, CMETA_ENUM_ITEM_DESC)
};
CMETA_LOCAL const cmeta_enum_desc gty_action__enum_meta = {
    "gty_action", gty_action__enum_items, sizeof(gty_action__enum_items) / sizeof(gty_action__enum_items[0])
};
CMETA_INLINE const cmeta_enum_desc *gty_action_meta(void) { return &gty_action__enum_meta; }
CMETA_INLINE const char *gty_action_to_string(gty_action a) { return cmeta_enum_to_string(gty_action_meta(), a); }
CMETA_INLINE const char *gty_action_to_symbol(gty_action a) { return cmeta_enum_to_symbol(gty_action_meta(), a); }
CMETA_INLINE bool gty_action_from_string(const char *s, gty_action *out) {
    int64_t raw;
    if (out == NULL || !cmeta_enum_from_string(gty_action_meta(), s, &raw)) return false;
    *out = (gty_action)raw; return true;
}
#undef GTY_ACTION_SCHEMA

enum {
    GTY_MOD_SHIFT = 1u << 0,
    GTY_MOD_CONTROL = 1u << 1,
    GTY_MOD_ALT = 1u << 2,
    GTY_MOD_SUPER = 1u << 3,
    /* Key-table namespace only; never an OS or PTY modifier. */
    GTY_MOD_PREFIX = 1u << 4
};

typedef struct gty_action_request {
    gty_action action;
    uint32_t key;
    uint32_t mods;
    vstr text;
} gty_action_request;

typedef struct gty_action_response { bool handled; } gty_action_response;

CMETA_INTERCEPTOR_TYPE(gty_action_interceptor, gty_action_request, gty_action_response);

enum { GTY_ACTION_MAX_HOOKS = 16, GTY_KEYBIND_MAX_ENTRIES = 64 };

typedef struct gty_action_chain {
    gty_action_interceptor interceptor;
    gty_action_interceptor_hook hooks[GTY_ACTION_MAX_HOOKS];
    size_t hook_count;
    bool invoking;
} gty_action_chain;

typedef struct gty_keybind {
    uint32_t key;
    uint32_t mods;
    gty_action action;
} gty_keybind;

typedef struct gty_keybind_table {
    gty_keybind entries[GTY_KEYBIND_MAX_ENTRIES];
    size_t count;
} gty_keybind_table;

typedef struct gty_action_modal_gate {
    bool active;
    uint64_t allowed_actions;
    size_t consumed_count;
} gty_action_modal_gate;

/* Target, hooks, and hook contexts are borrowed until chain reset/destroy. */
gty_status gty_action_chain_init(gty_action_chain *chain, void *target_context,
                                 gty_action_interceptor_target_fn target);
gty_status gty_action_chain_add(gty_action_chain *chain,
                                gty_action_interceptor_hook hook);
void gty_action_chain_reset(gty_action_chain *chain);

/* Synchronous dispatch never retains request.text. On failure response is unchanged. */
gty_status gty_action_chain_dispatch(gty_action_chain *chain,
                                     const gty_action_request *request,
                                     gty_action_response *response);

/* Copies, sorts, and owns entries. Duplicate/invalid entries fail closed.
 * Prefix bindings require exactly one Ctrl+A..Z=prefix declaration; that
 * declaration requires at least one Prefix binding. send_prefix is secondary
 * only. No nested prefixes. Invalid data clears the destination table. */
gty_status gty_keybind_table_init(gty_keybind_table *table,
                                  const gty_keybind *entries, size_t count);
bool gty_keybind_table_lookup(const gty_keybind_table *table, uint32_t key,
                              uint32_t mods, gty_action *out_action);

uint64_t gty_action_mask(gty_action action);
cmeta_status gty_action_modal_before(void *context,
                                     const gty_action_request *request,
                                     bool *proceed);

#endif
