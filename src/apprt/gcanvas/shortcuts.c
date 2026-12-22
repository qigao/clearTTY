#include "shortcuts.h"
#include "../../common/allocation_internal.h"
#include "../../control/keybind_source.h"
#include "../../platform/config_file_internal.h"

struct canvas_shortcuts {
    cleartty_input input;
    canvas_key_result result;
    bool passthrough;
};

/* The desktop-supported subset of keybindings/tmux.keys plus its tab moves. */
static const char bindings[] =
    "Ctrl+B=prefix\n"
    "Prefix+Ctrl+B=send_prefix\n"
    "Prefix+Shift+5=split_vertical\n"
    "Prefix+Shift+Quote=split_horizontal\n"
    "Prefix+Left=focus_pane_left\n"
    "Prefix+Right=focus_pane_right\n"
    "Prefix+Up=focus_pane_up\n"
    "Prefix+Down=focus_pane_down\n"
    "Prefix+Ctrl+Left=resize_pane_left\n"
    "Prefix+Ctrl+Right=resize_pane_right\n"
    "Prefix+Ctrl+Up=resize_pane_up\n"
    "Prefix+Ctrl+Down=resize_pane_down\n"
    "Prefix+O=next_pane\n"
    "Prefix+X=close_pane\n"
    "Prefix+Z=toggle_pane_zoom\n"
    "Prefix+Space=equalize_panes\n"
    "Prefix+C=new_tab\n"
    "Prefix+N=next_tab\n"
    "Prefix+P=previous_tab\n"
    "Prefix+Comma=rename_tab\n"
    "Ctrl+Shift+C=copy\n"
    "Ctrl+Shift+V=paste\n"
#ifdef __APPLE__
    "Super+C=copy\n"
    "Super+V=paste\n"
#endif
    "Ctrl+Shift+T=new_tab\n"
    "Ctrl+Shift+N=new_window\n"
    "Ctrl+Comma=open_settings\n"
    "Ctrl+Shift+W=close_tab\n"
    "Ctrl+Shift+F2=rename_tab\n"
    "Ctrl+Tab=next_tab\n"
    "Ctrl+Shift+Tab=previous_tab\n"
    "Ctrl+Shift+Left=move_tab_left\n"
    "Ctrl+Shift+Right=move_tab_right\n"
    "Shift+Up=scroll_line_up\n"
    "Shift+Down=scroll_line_down\n";

static bool desktop_action(cleartty_action action) {
    switch (action) {
    case CLEARTTY_ACTION_NONE: case CLEARTTY_ACTION_KEY_PREFIX: case CLEARTTY_ACTION_SEND_PREFIX:
    case CLEARTTY_ACTION_COPY: case CLEARTTY_ACTION_PASTE:
    case CLEARTTY_ACTION_NEW_WINDOW: case CLEARTTY_ACTION_OPEN_SETTINGS:
    case CLEARTTY_ACTION_SCROLL_LINE_UP: case CLEARTTY_ACTION_SCROLL_LINE_DOWN:
    case CLEARTTY_ACTION_NEW_TAB: case CLEARTTY_ACTION_CLOSE_TAB: case CLEARTTY_ACTION_NEXT_TAB: case CLEARTTY_ACTION_RENAME_TAB:
    case CLEARTTY_ACTION_PREVIOUS_TAB: case CLEARTTY_ACTION_MOVE_TAB_LEFT: case CLEARTTY_ACTION_MOVE_TAB_RIGHT:
    case CLEARTTY_ACTION_SPLIT_VERTICAL: case CLEARTTY_ACTION_SPLIT_HORIZONTAL: case CLEARTTY_ACTION_CLOSE_PANE:
    case CLEARTTY_ACTION_NEXT_PANE: case CLEARTTY_ACTION_PREVIOUS_PANE: case CLEARTTY_ACTION_TOGGLE_PANE_ZOOM:
    case CLEARTTY_ACTION_EQUALIZE_PANES:
    case CLEARTTY_ACTION_FOCUS_PANE_LEFT: case CLEARTTY_ACTION_FOCUS_PANE_RIGHT:
    case CLEARTTY_ACTION_FOCUS_PANE_UP: case CLEARTTY_ACTION_FOCUS_PANE_DOWN:
    case CLEARTTY_ACTION_RESIZE_PANE_LEFT: case CLEARTTY_ACTION_RESIZE_PANE_RIGHT:
    case CLEARTTY_ACTION_RESIZE_PANE_UP: case CLEARTTY_ACTION_RESIZE_PANE_DOWN:
        return true;
    default: return false;
    }
}

static cleartty_status load_bindings(const char *path, cleartty_keybind_table *table) {
    if (path == NULL) return cleartty_input_parse_keys(vstr_from_buf(bindings, sizeof(bindings) - 1), table);
    stl_allocator allocator = cleartty_heap_allocator();
    const vstr name = vstr_from_cstr(path);
    cleartty_config_file file = {0};
    cleartty_status status = native_config_read(&allocator, (vstr){0}, name,
        CLEARTTY_INPUT_MAX_KEY_SOURCE_BYTES, &file);
    if (status != CLEARTTY_OK) return status;
    status = keybind_source_parse(name, file.text, table);
    cleartty_config_file_destroy(&file);
    if (status == CLEARTTY_OK && keybind_source_is_ini(name)) {
        for (size_t i = 0; i < table->count; ++i)
            if (!desktop_action(table->entries[i].action)) return CLEARTTY_INVALID_DATA;
    }
    return status;
}

static cmeta_status record_action(void *context, const cleartty_action_request *request, bool *proceed) {
    canvas_shortcuts *shortcuts = context;
    *proceed = request->action == CLEARTTY_ACTION_KEY_PREFIX || request->action == CLEARTTY_ACTION_SEND_PREFIX;
    if (*proceed) return CMETA_OK;
    if (desktop_action(request->action)) shortcuts->result.action = request->action;
    else shortcuts->passthrough = !shortcuts->input.prefix_pending;
    // The shared action chain translates a busy interceptor into a consumed key.
    return CMETA_BUSY;
}

static cleartty_status record_literal(void *context, vstr text) {
    canvas_shortcuts *shortcuts = context;
    if (text.len != 1) return CLEARTTY_INVALID_STATE;
    shortcuts->result.literal = text.data[0];
    return CLEARTTY_OK;
}

static cleartty_status unsupported(void *context) {
    (void)context;
    return CLEARTTY_INVALID_STATE;
}

cleartty_status canvas_shortcuts_open(const char *path, canvas_shortcuts **out) {
    if (!out || *out) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_keybind_table table;
    cleartty_status status = load_bindings(path, &table);
    if (status != CLEARTTY_OK) return status;
    const stl_allocator allocator = cleartty_heap_allocator();
    void *storage = NULL;
    size_t bytes = 0;
    status = array_allocate(allocator, 1, sizeof(canvas_shortcuts), &storage, &bytes);
    if (status != CLEARTTY_OK) return status;
    canvas_shortcuts *shortcuts = storage;
    const cleartty_input_host host = {.context = shortcuts, .text = record_literal, .copy = unsupported, .paste = unsupported};
    status = cleartty_input_init(&shortcuts->input, host, table.entries, table.count);
    if (status == CLEARTTY_OK) {
        const cleartty_action_interceptor_hook hook = {shortcuts, record_action, NULL, NULL};
        status = cleartty_action_chain_add(&shortcuts->input.actions, hook);
    }
    if (status == CLEARTTY_OK) *out = shortcuts;
    else canvas_shortcuts_close(shortcuts);
    return status;
}

void canvas_shortcuts_close(canvas_shortcuts *shortcuts) {
    if (!shortcuts) return;
    const stl_allocator allocator = cleartty_heap_allocator();
    allocator.deallocate(allocator.context, shortcuts, sizeof(*shortcuts));
}

void canvas_shortcuts_cancel(canvas_shortcuts *shortcuts) {
    cleartty_input_cancel(&shortcuts->input);
}

cleartty_status canvas_shortcuts_key(canvas_shortcuts *shortcuts, uint32_t key,
    uint32_t mods, uint32_t layout_alias, canvas_key_result *out) {
    shortcuts->result = (canvas_key_result){0};
    shortcuts->passthrough = false;
    if (layout_alias && layout_alias != key) {
        const uint32_t chord_mods = mods | (shortcuts->input.prefix_pending ? CLEARTTY_MOD_PREFIX : 0u);
        cleartty_action action;
        if (!cleartty_keybind_table_lookup(&shortcuts->input.keys, key, chord_mods, &action) &&
            cleartty_keybind_table_lookup(&shortcuts->input.keys, layout_alias, chord_mods, &action)) key = layout_alias;
    }
    const cleartty_status status = cleartty_input_key(&shortcuts->input, key, mods, &shortcuts->result.handled);
    if (status == CLEARTTY_OK) {
        shortcuts->result.handled &= !shortcuts->passthrough;
        *out = shortcuts->result;
    }
    return status;
}
