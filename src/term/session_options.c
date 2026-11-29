#include <cleartty/session_options.h>
#include <cleartty/transcript.h>
#include <string.h>

gty_status gty_session_options_validate(const gty_session_options *options) {
    if (options == NULL || options->cols == 0u || options->cols > GTY_MAX_SCREEN_COLS ||
        options->rows == 0u || options->rows > GTY_MAX_SCREEN_ROWS ||
        options->cell_width == 0u || options->cell_width > 4096u ||
        options->cell_height == 0u || options->cell_height > 4096u ||
        options->history_rows > GTY_HISTORY_MAX_ROWS ||
        !vstr_is_valid(options->command_line) ||
        !vstr_is_valid(options->directory) || !vstr_is_valid(options->transcript) ||
        options->cursor_style < GTY_CURSOR_BLINK_BLOCK || options->cursor_style > GTY_CURSOR_STEADY_BAR ||
        !gty_terminal_colors_valid(options->colors) ||
        (options->clipboard_permissions & ~(unsigned)(GTY_OSC52_READ|GTY_OSC52_WRITE)) != 0u ||
        !gty_notification_policy_valid(&options->notifications)) return GTY_INVALID_ARGUMENT;
    if (options->directory.len > GTY_SESSION_MAX_DIRECTORY_BYTES ||
        options->transcript.len > GTY_TRANSCRIPT_MAX_BYTES ||
        (uint64_t)options->history_rows * options->cols * sizeof(gty_cell) > GTY_HISTORY_MAX_BYTES)
        return GTY_CAPACITY_EXCEEDED;
    switch (options->launch_kind) {
    case GTY_SESSION_LAUNCH_WIN32:
        if (options->command_line.len == 0u || options->posix.executable != NULL ||
            options->posix.argv != NULL || options->posix.envp != NULL)
            return GTY_INVALID_ARGUMENT;
        break;
    case GTY_SESSION_LAUNCH_POSIX:
        if (options->command_line.len != 0u || options->posix.executable == NULL ||
            options->posix.executable[0] != '/' || options->posix.argv == NULL ||
            options->posix.argv[0] == NULL || options->posix.argv[0][0] == '\0' ||
            options->posix.envp == NULL ||
            (options->directory.len != 0u && (options->directory.data[0] != '/' ||
             memchr(options->directory.data, 0, options->directory.len) != NULL)))
            return GTY_INVALID_ARGUMENT;
        break;
    default:
        return GTY_INVALID_ARGUMENT;
    }
    return GTY_OK;
}
