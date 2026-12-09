#include <cleartty/session_options.h>
#include <cleartty/transcript.h>
#include <string.h>

cleartty_status cleartty_session_options_validate(const cleartty_session_options *options) {
    if (options == NULL || options->cols == 0u || options->cols > CLEARTTY_MAX_SCREEN_COLS ||
        options->rows == 0u || options->rows > CLEARTTY_MAX_SCREEN_ROWS ||
        options->cell_width == 0u || options->cell_width > 4096u ||
        options->cell_height == 0u || options->cell_height > 4096u ||
        options->history_rows > CLEARTTY_HISTORY_MAX_ROWS ||
        !vstr_is_valid(options->command_line) ||
        !vstr_is_valid(options->directory) || !vstr_is_valid(options->transcript) ||
        options->cursor_style < CLEARTTY_CURSOR_BLINK_BLOCK || options->cursor_style > CLEARTTY_CURSOR_STEADY_BAR ||
        !cleartty_terminal_colors_valid(options->colors) ||
        (options->clipboard_permissions & ~(unsigned)(CLEARTTY_OSC52_READ|CLEARTTY_OSC52_WRITE)) != 0u ||
        !cleartty_notification_policy_valid(&options->notifications)) return CLEARTTY_INVALID_ARGUMENT;
    if (options->directory.len > CLEARTTY_SESSION_MAX_DIRECTORY_BYTES ||
        options->transcript.len > CLEARTTY_TRANSCRIPT_MAX_BYTES ||
        (uint64_t)options->history_rows * options->cols * sizeof(cleartty_cell) > CLEARTTY_HISTORY_MAX_BYTES)
        return CLEARTTY_CAPACITY_EXCEEDED;
    switch (options->launch_kind) {
    case CLEARTTY_SESSION_LAUNCH_WIN32:
        if (options->command_line.len == 0u || options->posix.executable != NULL ||
            options->posix.argv != NULL || options->posix.envp != NULL)
            return CLEARTTY_INVALID_ARGUMENT;
        break;
    case CLEARTTY_SESSION_LAUNCH_POSIX:
        if (options->command_line.len != 0u || options->posix.executable == NULL ||
            options->posix.executable[0] != '/' || options->posix.argv == NULL ||
            options->posix.argv[0] == NULL || options->posix.argv[0][0] == '\0' ||
            options->posix.envp == NULL ||
            (options->directory.len != 0u && (options->directory.data[0] != '/' ||
             memchr(options->directory.data, 0, options->directory.len) != NULL)))
            return CLEARTTY_INVALID_ARGUMENT;
        break;
    default:
        return CLEARTTY_INVALID_ARGUMENT;
    }
    return CLEARTTY_OK;
}
