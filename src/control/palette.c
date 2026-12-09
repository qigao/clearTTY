#include <cleartty/palette.h>

static const cleartty_palette_command palette_commands[] = {
    {CLEARTTY_ACTION_COPY, "Copy selection or viewport"},
    {CLEARTTY_ACTION_PASTE, "Paste clipboard"},
    {CLEARTTY_ACTION_SEARCH, "Find in history"},
    {CLEARTTY_ACTION_RELOAD_CONFIG, "Reload configuration"},
    {CLEARTTY_ACTION_SCROLL_LINE_UP, "Scroll one line up"},
    {CLEARTTY_ACTION_SCROLL_LINE_DOWN, "Scroll one line down"},
    {CLEARTTY_ACTION_NEW_TAB, "New tab"},
    {CLEARTTY_ACTION_CLOSE_TAB, "Close current tab"},
    {CLEARTTY_ACTION_NEXT_TAB, "Next tab"},
    {CLEARTTY_ACTION_PREVIOUS_TAB, "Previous tab"},
    {CLEARTTY_ACTION_SPLIT_HORIZONTAL, "Split top and bottom"},
    {CLEARTTY_ACTION_SPLIT_VERTICAL, "Split left and right"},
    {CLEARTTY_ACTION_CLOSE_PANE, "Close focused pane"},
    {CLEARTTY_ACTION_NEXT_PANE, "Next pane"},
    {CLEARTTY_ACTION_PREVIOUS_PANE, "Previous pane"},
    {CLEARTTY_ACTION_RESIZE_PANE_LEFT, "Move pane divider left"},
    {CLEARTTY_ACTION_RESIZE_PANE_RIGHT, "Move pane divider right"},
    {CLEARTTY_ACTION_RESIZE_PANE_UP, "Move pane divider up"},
    {CLEARTTY_ACTION_RESIZE_PANE_DOWN, "Move pane divider down"},
    {CLEARTTY_ACTION_EQUALIZE_PANES, "Reset pane ratios"},
    {CLEARTTY_ACTION_LINKS, "Browse links and configured hints"},
    {CLEARTTY_ACTION_TOGGLE_PANE_ZOOM, "Toggle focused pane zoom"},
    {CLEARTTY_ACTION_MOVE_TAB_LEFT, "Move current tab left"},
    {CLEARTTY_ACTION_MOVE_TAB_RIGHT, "Move current tab right"},
    {CLEARTTY_ACTION_RENAME_TAB, "Rename current tab"},
    {CLEARTTY_ACTION_DETACH_TAB, "Detach current tab to a new window"},
    {CLEARTTY_ACTION_DETACH_PANE, "Detach focused pane to a new window"},
    {CLEARTTY_ACTION_NEW_TAB_PROFILE, "New tab from a launch profile"},
    {CLEARTTY_ACTION_SAVE_SESSION, "Save session workspace"},
    {CLEARTTY_ACTION_SAVE_SESSION_AS, "Save session workspace as"},
    {CLEARTTY_ACTION_FOCUS_PANE_LEFT, "Focus pane to the left"},
    {CLEARTTY_ACTION_FOCUS_PANE_RIGHT, "Focus pane to the right"},
    {CLEARTTY_ACTION_FOCUS_PANE_UP, "Focus pane above"},
    {CLEARTTY_ACTION_FOCUS_PANE_DOWN, "Focus pane below"},
    {CLEARTTY_ACTION_PREVIOUS_PROMPT, "Jump to previous shell prompt"},
    {CLEARTTY_ACTION_NEXT_PROMPT, "Jump to next shell prompt"},
    {CLEARTTY_ACTION_SELECT_PREVIOUS_OUTPUT, "Select previous command output"},
    {CLEARTTY_ACTION_SELECT_NEXT_OUTPUT, "Select next command output"},
    {CLEARTTY_ACTION_TOGGLE_VI, "Toggle Vi history browsing"}
};
_Static_assert(sizeof(palette_commands) / sizeof(palette_commands[0]) == CLEARTTY_PALETTE_MAX_COMMANDS,
    "palette result capacity must match catalogue");

uint64_t cleartty_palette_actions(void) {
    uint64_t mask = 0u;
    size_t index;
    for (index = 0u; index < CLEARTTY_PALETTE_MAX_COMMANDS; ++index)
        mask |= cleartty_action_mask(palette_commands[index].action);
    return mask;
}

static unsigned char palette_fold(unsigned char byte) {
    return byte >= 'A' && byte <= 'Z' ? (unsigned char)(byte + ('a' - 'A')) : byte;
}
static bool palette_space(unsigned char byte) {
    return byte == ' ' || byte == '\t' || byte == '\r' || byte == '\n';
}
static bool palette_contains(vstr text, vstr token) {
    size_t start, index;
    if (token.len > text.len) return false;
    for (start = 0u; start <= text.len - token.len; ++start) {
        for (index = 0u; index < token.len; ++index)
            if (palette_fold((unsigned char)text.data[start + index]) !=
                palette_fold((unsigned char)token.data[index])) break;
        if (index == token.len) return true;
    }
    return false;
}

cleartty_status cleartty_palette_filter(vstr query, uint64_t available, cleartty_palette_result *out_result) {
    cleartty_palette_result result = {0};
    vstr remaining = query;
    size_t count = 0u, command;
    uint32_t scalar;
    if (out_result == NULL || !vstr_is_valid(query)) return CLEARTTY_INVALID_ARGUMENT;
    if (query.len > CLEARTTY_PALETTE_MAX_QUERY_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (!vstr_utf8_valid(query)) return CLEARTTY_INVALID_DATA;
    while (remaining.len != 0u) {
        if (!vstr_utf8_next(&remaining, &scalar)) return CLEARTTY_INVALID_DATA;
        if (++count > CLEARTTY_PALETTE_MAX_QUERY_SCALARS) return CLEARTTY_CAPACITY_EXCEEDED;
        if ((scalar < 0x20u && !palette_space((unsigned char)scalar)) ||
            (scalar >= 0x7fu && scalar <= 0x9fu)) return CLEARTTY_INVALID_DATA;
    }
    for (command = 0u; command < CLEARTTY_PALETTE_MAX_COMMANDS; ++command) {
        const cleartty_palette_command *entry = &palette_commands[command];
        size_t offset = 0u;
        bool matches = true;
        if ((available & cleartty_action_mask(entry->action)) == 0u) continue;
        while (offset < query.len) {
            size_t start;
            vstr token;
            while (offset < query.len && palette_space((unsigned char)query.data[offset])) ++offset;
            start = offset;
            while (offset < query.len && !palette_space((unsigned char)query.data[offset])) ++offset;
            if (start == offset) break;
            token = vstr_from_buf(query.data + start, offset - start);
            if (!palette_contains(vstr_from_cstr(entry->label), token) &&
                !palette_contains(vstr_from_cstr(cleartty_action_to_string(entry->action)), token)) {
                matches = false; break;
            }
        }
        if (matches) result.commands[result.count++] = entry;
    }
    *out_result = result;
    return CLEARTTY_OK;
}
