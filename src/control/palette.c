#include <cleartty/palette.h>

static const gty_palette_command gty_commands[] = {
    {GTY_ACTION_COPY, "Copy selection or viewport"},
    {GTY_ACTION_PASTE, "Paste clipboard"},
    {GTY_ACTION_SEARCH, "Find in history"},
    {GTY_ACTION_RELOAD_CONFIG, "Reload configuration"},
    {GTY_ACTION_SCROLL_LINE_UP, "Scroll one line up"},
    {GTY_ACTION_SCROLL_LINE_DOWN, "Scroll one line down"},
    {GTY_ACTION_NEW_TAB, "New tab"},
    {GTY_ACTION_CLOSE_TAB, "Close current tab"},
    {GTY_ACTION_NEXT_TAB, "Next tab"},
    {GTY_ACTION_PREVIOUS_TAB, "Previous tab"},
    {GTY_ACTION_SPLIT_HORIZONTAL, "Split top and bottom"},
    {GTY_ACTION_SPLIT_VERTICAL, "Split left and right"},
    {GTY_ACTION_CLOSE_PANE, "Close focused pane"},
    {GTY_ACTION_NEXT_PANE, "Next pane"},
    {GTY_ACTION_PREVIOUS_PANE, "Previous pane"},
    {GTY_ACTION_RESIZE_PANE_LEFT, "Move pane divider left"},
    {GTY_ACTION_RESIZE_PANE_RIGHT, "Move pane divider right"},
    {GTY_ACTION_RESIZE_PANE_UP, "Move pane divider up"},
    {GTY_ACTION_RESIZE_PANE_DOWN, "Move pane divider down"},
    {GTY_ACTION_EQUALIZE_PANES, "Reset pane ratios"},
    {GTY_ACTION_LINKS, "Browse links and configured hints"},
    {GTY_ACTION_TOGGLE_PANE_ZOOM, "Toggle focused pane zoom"},
    {GTY_ACTION_MOVE_TAB_LEFT, "Move current tab left"},
    {GTY_ACTION_MOVE_TAB_RIGHT, "Move current tab right"},
    {GTY_ACTION_RENAME_TAB, "Rename current tab"},
    {GTY_ACTION_DETACH_TAB, "Detach current tab to a new window"},
    {GTY_ACTION_DETACH_PANE, "Detach focused pane to a new window"},
    {GTY_ACTION_NEW_TAB_PROFILE, "New tab from a launch profile"},
    {GTY_ACTION_SAVE_SESSION, "Save session workspace"},
    {GTY_ACTION_SAVE_SESSION_AS, "Save session workspace as"},
    {GTY_ACTION_FOCUS_PANE_LEFT, "Focus pane to the left"},
    {GTY_ACTION_FOCUS_PANE_RIGHT, "Focus pane to the right"},
    {GTY_ACTION_FOCUS_PANE_UP, "Focus pane above"},
    {GTY_ACTION_FOCUS_PANE_DOWN, "Focus pane below"},
    {GTY_ACTION_PREVIOUS_PROMPT, "Jump to previous shell prompt"},
    {GTY_ACTION_NEXT_PROMPT, "Jump to next shell prompt"},
    {GTY_ACTION_SELECT_PREVIOUS_OUTPUT, "Select previous command output"},
    {GTY_ACTION_SELECT_NEXT_OUTPUT, "Select next command output"},
    {GTY_ACTION_TOGGLE_VI, "Toggle Vi history browsing"}
};
_Static_assert(sizeof(gty_commands) / sizeof(gty_commands[0]) == GTY_PALETTE_MAX_COMMANDS,
    "palette result capacity must match catalogue");

uint64_t gty_palette_actions(void) {
    uint64_t mask = 0u;
    size_t index;
    for (index = 0u; index < GTY_PALETTE_MAX_COMMANDS; ++index)
        mask |= gty_action_mask(gty_commands[index].action);
    return mask;
}

static unsigned char gty_palette_fold(unsigned char byte) {
    return byte >= 'A' && byte <= 'Z' ? (unsigned char)(byte + ('a' - 'A')) : byte;
}
static bool gty_palette_space(unsigned char byte) {
    return byte == ' ' || byte == '\t' || byte == '\r' || byte == '\n';
}
static bool gty_palette_contains(vstr text, vstr token) {
    size_t start, index;
    if (token.len > text.len) return false;
    for (start = 0u; start <= text.len - token.len; ++start) {
        for (index = 0u; index < token.len; ++index)
            if (gty_palette_fold((unsigned char)text.data[start + index]) !=
                gty_palette_fold((unsigned char)token.data[index])) break;
        if (index == token.len) return true;
    }
    return false;
}

gty_status gty_palette_filter(vstr query, uint64_t available, gty_palette_result *out_result) {
    gty_palette_result result = {0};
    vstr remaining = query;
    size_t count = 0u, command;
    uint32_t scalar;
    if (out_result == NULL || !vstr_is_valid(query)) return GTY_INVALID_ARGUMENT;
    if (query.len > GTY_PALETTE_MAX_QUERY_BYTES) return GTY_CAPACITY_EXCEEDED;
    if (!vstr_utf8_valid(query)) return GTY_INVALID_DATA;
    while (remaining.len != 0u) {
        if (!vstr_utf8_next(&remaining, &scalar)) return GTY_INVALID_DATA;
        if (++count > GTY_PALETTE_MAX_QUERY_SCALARS) return GTY_CAPACITY_EXCEEDED;
        if ((scalar < 0x20u && !gty_palette_space((unsigned char)scalar)) ||
            (scalar >= 0x7fu && scalar <= 0x9fu)) return GTY_INVALID_DATA;
    }
    for (command = 0u; command < GTY_PALETTE_MAX_COMMANDS; ++command) {
        const gty_palette_command *entry = &gty_commands[command];
        size_t offset = 0u;
        bool matches = true;
        if ((available & gty_action_mask(entry->action)) == 0u) continue;
        while (offset < query.len) {
            size_t start;
            vstr token;
            while (offset < query.len && gty_palette_space((unsigned char)query.data[offset])) ++offset;
            start = offset;
            while (offset < query.len && !gty_palette_space((unsigned char)query.data[offset])) ++offset;
            if (start == offset) break;
            token = vstr_from_buf(query.data + start, offset - start);
            if (!gty_palette_contains(vstr_from_cstr(entry->label), token) &&
                !gty_palette_contains(vstr_from_cstr(gty_action_to_string(entry->action)), token)) {
                matches = false; break;
            }
        }
        if (matches) result.commands[result.count++] = entry;
    }
    *out_result = result;
    return GTY_OK;
}
