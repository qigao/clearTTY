#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "terminal.h"

#include <cleartty/input.h>
#include <cleartty/render_source_native.h>
#include <file/fs.h>
#include <unicode.h>
#include "../../common/allocation_internal.h"
#include "../../platform/termio_selection_internal.h"

#ifdef _WIN32
#include "../../common/kitty_osc.h"
#include <windows.h>
#include <wchar.h>
#else
#include <stdlib.h>
#include <unistd.h>
extern char **environ;
#endif

struct canvas_terminal {
    cleartty_termio *io;
    cleartty_render_scene scene;
    cleartty_render_state state, pending;
    uint32_t cell_width, cell_height;
};

static const char *failure(cleartty_status status) {
    return status == CLEARTTY_OK ? NULL : cleartty_status_string(status);
}

#ifdef _WIN32
static void enable_cmd_directory_reports(void) {
    // Preserve the default visible prompt and Clink's invisible marker. Never
    // replace a customized PROMPT or change the user's persistent environment.
    const wchar_t report[] = L"$E]9;9;$P$E\\$P$G";
    const wchar_t clink[] = L"C\bL\bI\bN\bK\b \b";
    wchar_t prompt[64];
    DWORD count = GetEnvironmentVariableW(L"PROMPT", prompt, 64);
    if (count >= 64) return;
    if (!count || _wcsicmp(prompt, L"$P$G") == 0) {
        SetEnvironmentVariableW(L"PROMPT", report);
    } else if (wcsncmp(prompt, clink, wcslen(clink)) == 0 && _wcsicmp(prompt + wcslen(clink), L"$P$G") == 0) {
        wcscpy(prompt + wcslen(clink), report);
        SetEnvironmentVariableW(L"PROMPT", prompt);
    }
}
#endif

const char *canvas_terminal_setup_environment(void) {
#ifdef _WIN32
    enable_cmd_directory_reports();
    if (SetEnvironmentVariableW(L"TERM", L"xterm-256color")) {
        if (SetEnvironmentVariableW(KITTY_OSC_ENV, L"1")) return NULL;
        return "Could not enable Kitty image transport for terminal sessions";
    }
#else
    if (setenv("TERM", "xterm-256color", 1) == 0) return NULL;
#endif
    return "Could not set TERM=xterm-256color for terminal sessions";
}

const char *canvas_terminal_open(canvas_terminal **out, const canvas_launch *launch,
    uint16_t cols, uint16_t rows, uint32_t cell_width, uint32_t cell_height) {
    const stl_allocator allocator = cleartty_heap_allocator();
    void *storage = NULL;
    size_t bytes = 0;
    cleartty_status status = array_allocate(allocator, 1, sizeof(canvas_terminal), &storage, &bytes);
    if (status != CLEARTTY_OK) return failure(status);
    canvas_terminal *terminal = storage;
    cleartty_session_options options = {
        .cols = cols, .rows = rows,
        .history_rows = launch->configured_scrollback ? launch->scrollback_lines : CLEARTTY_HISTORY_DEFAULT_ROWS,
        .cell_width = cell_width, .cell_height = cell_height,
        .cursor_style = CLEARTTY_CURSOR_STEADY_BLOCK,
        .colors = launch->colors ? *launch->colors : cleartty_terminal_colors_defaults()
    };
    if (launch->history_sink) options.history_sink = *launch->history_sink;
    options.directory = vstr_from_cstr(launch->directory);
#ifdef _WIN32
    options.output_sink = (cleartty_output_sink){launch->output_context, launch->output};
    options.command_line = vstr_from_cstr(launch->command_line != NULL ? launch->command_line : launch->argv[0]);
#else
    char *shell_command[] = {"/bin/sh", "-c", (char *)launch->command_line, NULL};
    char **command = launch->command_line != NULL ? shell_command : launch->argv;
    options.launch_kind = CLEARTTY_SESSION_LAUNCH_POSIX;
    options.posix = (cleartty_session_posix_launch){command[0], command, environ};
#endif
    status = cleartty_render_state_init(allocator, &terminal->state, rows, cols);
    if (status == CLEARTTY_OK) status = cleartty_termio_launch(allocator, &options, &terminal->io);
    if (status == CLEARTTY_OK) {
        status = cleartty_render_scene_init(allocator, &terminal->scene,
            cleartty_native_render_source_backend(terminal), terminal->io);
    }
    if (status != CLEARTTY_OK) {
        canvas_terminal_close(terminal);
        return failure(status);
    }
    terminal->cell_width = cell_width;
    terminal->cell_height = cell_height;
    *out = terminal;
    return NULL;
}

void canvas_terminal_close(canvas_terminal *terminal) {
    if (!terminal) return;
    cleartty_render_scene_destroy(&terminal->scene);
    if (terminal->io) cleartty_termio_destroy(terminal->io);
    cleartty_render_state_destroy(&terminal->state);
    cleartty_render_state_destroy(&terminal->pending);
    const stl_allocator allocator = cleartty_heap_allocator();
    allocator.deallocate(allocator.context, terminal, sizeof(*terminal));
}

const cleartty_render_state *canvas_terminal_published(const canvas_terminal *terminal) {
    return &terminal->state;
}

static bool local_host(const cleartty_shell_directory *report) {
    if (!report->host_length) return true;
    const vstr host = vstr_from_buf(report->host, report->host_length);
    if (vstr_ieq(host, vstr_from_cstr("localhost"))) return true;
    char name[CLEARTTY_SHELL_HOST_MAX_BYTES + 1] = {0};
#ifdef _WIN32
    DWORD size = sizeof(name);
    if (!GetComputerNameA(name, &size)) return false;
#else
    if (gethostname(name, sizeof(name) - 1) != 0) return false;
#endif
    return vstr_ieq(host, vstr_from_cstr(name));
}

const char *canvas_terminal_directory(canvas_terminal *terminal, cleartty_shell_directory *snapshot) {
    if (cleartty_termio_directory(terminal->io, snapshot) != CLEARTTY_OK ||
        !snapshot->path_length || !local_host(snapshot)) return NULL;
    char *path = snapshot->path;
#ifdef _WIN32
    // Only accept /C:/... from a local file URI. Don't probe UNC or device paths.
    const char drive = path[1];
    if (snapshot->path_length < 4 || path[2] != ':' || path[3] != '/' ||
        !((drive >= 'A' && drive <= 'Z') || (drive >= 'a' && drive <= 'z'))) return NULL;
    char root[] = {drive, ':', '\\', 0};
    if (GetDriveTypeA(root) == DRIVE_REMOTE) return NULL;
    ++path;
    for (char *p = path; *p; ++p) if (*p == '/') *p = '\\';
#else
    if (path[1] == '/' || access(path, X_OK) != 0) return NULL;
#endif
    fs_stat_t info;
    return fs_stat(path, &info) == 0 && info.is_directory ? path : NULL;
}

static const char *prepare_grid(canvas_terminal *terminal, uint16_t cols, uint16_t rows, bool snapshot) {
    cleartty_render_state *next = &terminal->pending;
    cleartty_status status = cleartty_render_state_init(cleartty_heap_allocator(), next, rows, cols);
    if (status == CLEARTTY_OK) status = cleartty_render_scene_resize(&terminal->scene, cols, rows);
    if (status == CLEARTTY_OK && snapshot) {
        size_t copied = 0;
        status = cleartty_render_scene_sync(&terminal->scene, next, 0, 0, &copied);
    }
    if (status != CLEARTTY_OK) cleartty_render_state_destroy(next);
    return failure(status);
}

const char *canvas_terminal_prepare_resize(canvas_terminal *terminal, uint16_t cols, uint16_t rows) {
    return prepare_grid(terminal, cols, rows, true);
}

void canvas_terminal_publish_resize(canvas_terminal *terminal) {
    cleartty_render_state_destroy(&terminal->state);
    terminal->state = terminal->pending;
    terminal->pending = (cleartty_render_state){0};
}

const char *canvas_terminal_resize(canvas_terminal *terminal, uint16_t cols, uint16_t rows) {
    if (terminal->state.cols == cols && terminal->state.rows == rows) return NULL;
    const char *error = prepare_grid(terminal, cols, rows, false);
    if (!error) canvas_terminal_publish_resize(terminal);
    return error;
}

const char *canvas_terminal_input(canvas_terminal *terminal, const char *bytes, size_t size) {
    return failure(cleartty_termio_enqueue_input(terminal->io, (const uint8_t *)bytes, size));
}

const char *canvas_terminal_set_cell_metrics(canvas_terminal *terminal, uint32_t width, uint32_t height) {
    if (terminal->cell_width == width && terminal->cell_height == height) return NULL;
    const cleartty_status status = cleartty_termio_set_cell_metrics(terminal->io, width, height);
    if (status == CLEARTTY_OK) {
        terminal->cell_width = width;
        terminal->cell_height = height;
    }
    return failure(status);
}

const char *canvas_terminal_rebase_colors(canvas_terminal *terminal, const cleartty_terminal_colors *colors) {
    return failure(cleartty_termio_rebase_colors(terminal->io, colors));
}

const char *canvas_terminal_key(canvas_terminal *terminal, uint32_t key, uint32_t mods) {
    cleartty_vt_input_modes modes;
    cleartty_key_sequence packet;
    if (!cleartty_input_special(key, mods, false, &packet)) return NULL;
    const cleartty_status status = cleartty_termio_input_modes(terminal->io, &modes);
    if (status != CLEARTTY_OK) return failure(status);
    if (modes.application_cursor) (void)cleartty_input_special(key, mods, true, &packet);
    return canvas_terminal_input(terminal, packet.bytes, packet.length);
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
    if (!bytes || size == 0) return failure(CLEARTTY_INVALID_ARGUMENT);
    if (!valid_text(vstr_from_buf(bytes, size), false)) return failure(CLEARTTY_INVALID_DATA);
    return canvas_terminal_input(terminal, bytes, size);
}

const char *canvas_terminal_paste(canvas_terminal *terminal, char *text, size_t size) {
    if (size == 0) return NULL;
    if (size > CLEARTTY_INPUT_MAX_TEXT_BYTES) return failure(CLEARTTY_CAPACITY_EXCEEDED);
    if (!text || !valid_text(vstr_from_buf(text, size), true)) return failure(CLEARTTY_INVALID_DATA);
    size_t length = 0;
    bool previous_cr = false;
    for (size_t i = 0; i < size; ++i) {
        const char byte = text[i];
        if (byte != '\n' || !previous_cr) text[length++] = byte == '\n' ? '\r' : byte;
        previous_cr = byte == '\r';
    }
    return failure(cleartty_termio_enqueue_paste(terminal->io, (const uint8_t *)text, length));
}

const char *canvas_terminal_begin_selection(canvas_terminal *terminal, uint32_t row, uint32_t col) {
    return failure(cleartty_termio_selection_begin(terminal->io, row, col));
}

const char *canvas_terminal_drag_selection(canvas_terminal *terminal, uint32_t row, uint32_t col,
    bool finish, bool *dragging) {
    return failure(cleartty_termio_selection_drag(terminal->io, 0, row, col, finish, dragging));
}

const char *canvas_terminal_end_selection(canvas_terminal *terminal) {
    return failure(cleartty_termio_selection_end(terminal->io));
}

const char *canvas_terminal_clear_selection(canvas_terminal *terminal) {
    bool cleared = false;
    return failure(cleartty_termio_selection_clear(terminal->io, &cleared));
}

const char *canvas_terminal_mouse(canvas_terminal *terminal, uint32_t kind, uint32_t button,
    uint32_t row, uint32_t col, uint32_t mods, bool *out_sent) {
    /* Largest coordinate any supported encoding can express. */
    enum { CANVAS_MOUSE_MAX_CELL = 4096 };
    cleartty_vt_input_modes modes;
    cleartty_mouse_sequence packet;
    if (out_sent == NULL || kind > (uint32_t)CLEARTTY_MOUSE_WHEEL || button > 3u ||
        row >= CANVAS_MOUSE_MAX_CELL || col >= CANVAS_MOUSE_MAX_CELL)
        return failure(CLEARTTY_INVALID_ARGUMENT);
    const cleartty_mouse_event event = {
        .row = row, .col = col, .mods = mods, .kind = (cleartty_mouse_kind)kind,
        .button = (uint8_t)button
    };
    cleartty_status status = cleartty_termio_input_modes(terminal->io, &modes);
    if (status != CLEARTTY_OK) return failure(status);
    /* Untracked or unencodable reports stay local: the caller then keeps its
     * own selection or history scrolling. */
    if (!cleartty_input_mouse(&modes, &event, &packet)) { *out_sent = false; return NULL; }
    status = cleartty_termio_enqueue_input(terminal->io, (const uint8_t *)packet.bytes, packet.length);
    if (status != CLEARTTY_OK) return failure(status);
    *out_sent = true;
    return NULL;
}

bool canvas_terminal_at_history_start(canvas_terminal *terminal) {
    cleartty_history_info info;
    return cleartty_termio_history_info(terminal->io, &info) == CLEARTTY_OK &&
        info.capacity && info.view_offset == info.retained_rows;
}

const char *canvas_terminal_scroll_view(canvas_terminal *terminal, int64_t rows) {
    if (rows == 0) return NULL;
    return failure(cleartty_termio_scroll_view(terminal->io, rows));
}

const char *canvas_terminal_copy_selection(canvas_terminal *terminal, char *destination,
    size_t capacity, size_t *length) {
    return failure(termio_copy_selection(terminal->io, destination, capacity, length));
}

const char *canvas_terminal_snapshot(canvas_terminal *terminal,
    const cleartty_render_state **out) {
    size_t copied = 0;
    /* TermIO already has the fixed font metrics installed at launch. */
    const cleartty_status status = cleartty_render_scene_sync(&terminal->scene, &terminal->state, 0, 0, &copied);
    if (status == CLEARTTY_OK) *out = &terminal->state;
    return failure(status);
}

const char *canvas_terminal_exit(canvas_terminal *terminal, int *exited, uint32_t *code) {
    const cleartty_status status = cleartty_termio_poll_exit(terminal->io, code);
    *exited = status == CLEARTTY_OK;
    return status == CLEARTTY_TIMEOUT ? NULL : failure(status);
}
