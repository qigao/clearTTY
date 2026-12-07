#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "terminal.h"

#include <cleartty/input.h>
#include <cleartty/render_source_native.h>
#include <unicode.h>
#include "../../common/allocation_internal.h"
#include "../../platform/termio_selection_internal.h"

#ifdef _WIN32
#include "../../common/kitty_osc.h"
#include <windows.h>
#else
#include <stdlib.h>
extern char **environ;
#endif

struct canvas_terminal {
    gty_termio *io;
    gty_render_scene scene;
    gty_render_state state;
};

static const char *failure(gty_status status) {
    return status == GTY_OK ? NULL : gty_status_string(status);
}

const char *canvas_terminal_setup_environment(void) {
#ifdef _WIN32
    if (SetEnvironmentVariableW(L"TERM", L"xterm-256color")) {
        if (SetEnvironmentVariableW(GTY_KITTY_OSC_ENV, L"1")) return NULL;
        return "Could not enable Kitty image transport for terminal sessions";
    }
#else
    if (setenv("TERM", "xterm-256color", 1) == 0) return NULL;
#endif
    return "Could not set TERM=xterm-256color for terminal sessions";
}

const char *canvas_terminal_open(canvas_terminal **out, const canvas_launch *launch,
    uint16_t cols, uint16_t rows, uint32_t cell_width, uint32_t cell_height) {
    const stl_allocator allocator = gty_heap_allocator();
    void *storage = NULL;
    size_t bytes = 0;
    gty_status status = gty_array_allocate(allocator, 1, sizeof(canvas_terminal), &storage, &bytes);
    if (status != GTY_OK) return failure(status);
    canvas_terminal *terminal = storage;
    gty_session_options options = {
        .cols = cols, .rows = rows, .history_rows = GTY_HISTORY_DEFAULT_ROWS,
        .cell_width = cell_width, .cell_height = cell_height,
        .cursor_style = GTY_CURSOR_STEADY_BLOCK,
        .colors = launch->colors ? *launch->colors : gty_terminal_colors_defaults()
    };
    options.directory = vstr_from_cstr(launch->directory);
#ifdef _WIN32
    options.command_line = vstr_from_cstr(launch->command_line != NULL ? launch->command_line : launch->argv[0]);
#else
    char *shell_command[] = {"/bin/sh", "-c", (char *)launch->command_line, NULL};
    char **command = launch->command_line != NULL ? shell_command : launch->argv;
    options.launch_kind = GTY_SESSION_LAUNCH_POSIX;
    options.posix = (gty_session_posix_launch){command[0], command, environ};
#endif
    status = gty_render_state_init(allocator, &terminal->state, rows, cols);
    if (status == GTY_OK) status = gty_termio_launch(allocator, &options, &terminal->io);
    if (status == GTY_OK) {
        status = gty_render_scene_init(allocator, &terminal->scene,
            gty_native_render_source_backend(terminal), terminal->io);
    }
    if (status != GTY_OK) {
        canvas_terminal_close(terminal);
        return failure(status);
    }
    *out = terminal;
    return NULL;
}

void canvas_terminal_close(canvas_terminal *terminal) {
    if (!terminal) return;
    gty_render_scene_destroy(&terminal->scene);
    if (terminal->io) gty_termio_destroy(terminal->io);
    gty_render_state_destroy(&terminal->state);
    const stl_allocator allocator = gty_heap_allocator();
    allocator.deallocate(allocator.context, terminal, sizeof(*terminal));
}

const char *canvas_terminal_resize(canvas_terminal *terminal, uint16_t cols, uint16_t rows) {
    if (terminal->state.cols == cols && terminal->state.rows == rows) return NULL;
    gty_render_state next = {0};
    gty_status status = gty_render_state_init(gty_heap_allocator(), &next, rows, cols);
    if (status == GTY_OK) status = gty_render_scene_resize(&terminal->scene, cols, rows);
    if (status == GTY_OK) {
        gty_render_state_destroy(&terminal->state);
        terminal->state = next;
    } else {
        gty_render_state_destroy(&next);
    }
    return failure(status);
}

const char *canvas_terminal_input(canvas_terminal *terminal, const char *bytes, size_t size) {
    return failure(gty_termio_enqueue_input(terminal->io, (const uint8_t *)bytes, size));
}

static bool valid_text(vstr source, bool paste) {
    size_t cursor = 0;
    while (cursor < source.len) {
        unicode_scalar scalar;
        if (unicode_utf8_next(source, &cursor, &scalar) != SALTS_UNICODE_OK || scalar.value == 0)
            return false;
        if (paste && ((scalar.value < 0x20 && scalar.value != '\t' && scalar.value != '\r' && scalar.value != '\n') ||
                      (scalar.value >= 0x7f && scalar.value <= 0x9f))) return false;
    }
    return true;
}

const char *canvas_terminal_commit_text(canvas_terminal *terminal, const char *bytes, size_t size) {
    if (!bytes || size == 0) return failure(GTY_INVALID_ARGUMENT);
    if (!valid_text(vstr_from_buf(bytes, size), false)) return failure(GTY_INVALID_DATA);
    return canvas_terminal_input(terminal, bytes, size);
}

const char *canvas_terminal_paste(canvas_terminal *terminal, char *text, size_t size) {
    if (size == 0) return NULL;
    if (size > GTY_INPUT_MAX_TEXT_BYTES) return failure(GTY_CAPACITY_EXCEEDED);
    if (!text || !valid_text(vstr_from_buf(text, size), true)) return failure(GTY_INVALID_DATA);
    size_t length = 0;
    bool previous_cr = false;
    for (size_t i = 0; i < size; ++i) {
        const char byte = text[i];
        if (byte != '\n' || !previous_cr) text[length++] = byte == '\n' ? '\r' : byte;
        previous_cr = byte == '\r';
    }
    return failure(gty_termio_enqueue_paste(terminal->io, (const uint8_t *)text, length));
}

const char *canvas_terminal_begin_selection(canvas_terminal *terminal, uint32_t row, uint32_t col) {
    return failure(gty_termio_selection_begin(terminal->io, row, col));
}

const char *canvas_terminal_drag_selection(canvas_terminal *terminal, uint32_t row, uint32_t col,
    bool finish, bool *dragging) {
    return failure(gty_termio_selection_drag(terminal->io, 0, row, col, finish, dragging));
}

const char *canvas_terminal_end_selection(canvas_terminal *terminal) {
    return failure(gty_termio_selection_end(terminal->io));
}

const char *canvas_terminal_copy_selection(canvas_terminal *terminal, char *destination,
    size_t capacity, size_t *length) {
    return failure(gty_termio_copy_selection(terminal->io, destination, capacity, length));
}

const char *canvas_terminal_snapshot(canvas_terminal *terminal,
    const gty_render_state **out) {
    size_t copied = 0;
    /* TermIO already has the fixed font metrics installed at launch. */
    const gty_status status = gty_render_scene_sync(&terminal->scene, &terminal->state, 0, 0, &copied);
    if (status == GTY_OK) *out = &terminal->state;
    return failure(status);
}

const char *canvas_terminal_exit(canvas_terminal *terminal, int *exited, uint32_t *code) {
    const gty_status status = gty_termio_poll_exit(terminal->io, code);
    *exited = status == GTY_OK;
    return status == GTY_TIMEOUT ? NULL : failure(status);
}
