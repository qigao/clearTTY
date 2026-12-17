#include <cleartty/embedded_terminal.h>
#include <cleartty/input.h>
#include <cleartty/render_state.h>
#include "terminal.h"

_Static_assert((unsigned)CLEARTTY_EMBED_SHIFT == (unsigned)CLEARTTY_MOD_SHIFT &&
               (unsigned)CLEARTTY_EMBED_CONTROL == (unsigned)CLEARTTY_MOD_CONTROL &&
               (unsigned)CLEARTTY_EMBED_ALT == (unsigned)CLEARTTY_MOD_ALT &&
               (unsigned)CLEARTTY_EMBED_PASTE_LIMIT == (unsigned)CLEARTTY_INPUT_MAX_TEXT_BYTES,
               "embedding constants must match the input adapter");

static const char *open_terminal(cleartty_embedded_terminal **out, const char *shell, const char *directory,
    uint16_t cols, uint16_t rows, uint32_t cell_width, uint32_t cell_height,
    void (*output)(void *, const char *, size_t), void *context) {
    if (out == NULL || shell == NULL || *shell == '\0')
        return cleartty_status_string(CLEARTTY_INVALID_ARGUMENT);
    canvas_launch launch = {.directory = directory, .output = output, .output_context = context};
#ifdef _WIN32
    launch.command_line = shell;
#else
    char *argv[] = {(char *)shell, "-i", NULL};
    launch.argv = argv;
#endif
    return canvas_terminal_open(out, &launch, cols, rows, cell_width, cell_height);
}

const char *cleartty_embed_open(cleartty_embedded_terminal **out, const char *shell, const char *directory,
    uint16_t cols, uint16_t rows, uint32_t cell_width, uint32_t cell_height) {
    return open_terminal(out, shell, directory, cols, rows, cell_width, cell_height, NULL, NULL);
}

#ifdef _WIN32
const char *cleartty_embed_open_observed(cleartty_embedded_terminal **out, const char *shell,
    const char *directory, uint16_t cols, uint16_t rows, uint32_t cell_width, uint32_t cell_height,
    void (*output)(void *, const char *, size_t), void *context) {
    return open_terminal(out, shell, directory, cols, rows, cell_width, cell_height, output, context);
}
#endif

void cleartty_embed_close(cleartty_embedded_terminal *terminal) {
    canvas_terminal_close(terminal);
}

const char *cleartty_embed_resize(cleartty_embedded_terminal *terminal, uint16_t cols, uint16_t rows) {
    return canvas_terminal_resize(terminal, cols, rows);
}

const char *cleartty_embed_snapshot(cleartty_embedded_terminal *terminal, const cleartty_embedded_snapshot **out,
    cleartty_embedded_frame *frame) {
    const char *error = canvas_terminal_snapshot(terminal, out);
    if (error) return error;
    const cleartty_render_state *state = *out;
    *frame = (cleartty_embedded_frame){
        .rows = state->rows, .cols = state->cols, .cursor_row = state->cursor_row,
        .cursor_col = state->cursor_col, .cursor_style = (uint32_t)state->cursor_style,
        .background = state->background_color, .cursor = state->cursor_color,
        .cursor_visible = state->cursor_visible, .changed = state->dirty != CLEARTTY_DIRTY_NONE
    };
    return NULL;
}

bool cleartty_embed_cell(const cleartty_embedded_snapshot *snapshot, uint32_t row, uint32_t col,
    cleartty_embedded_cell *out) {
    if (!snapshot || !out || row >= snapshot->rows || col >= snapshot->cols) return false;
    const cleartty_cell *cell = cleartty_render_state_cell(snapshot, row, col);
    const bool inverse = (cell->attrs & CLEARTTY_ATTR_INVERSE) != 0u;
    const bool continuation = cleartty_cell_is_continuation(cell);
    cleartty_grapheme_view text = {0};
    if (!continuation && cell->codepoint != CLEARTTY_IMAGE_PLACEHOLDER &&
        cleartty_grapheme_decode(snapshot->graphemes, &cell->codepoint, &text) != CLEARTTY_OK) return false;
    *out = (cleartty_embedded_cell){
        .foreground = inverse ? cell->background : cell->foreground,
        .background = inverse ? cell->foreground : cell->background,
        .scalars = text.scalars, .length = text.length, .width = cell->width, .continuation = continuation,
        .bold = (cell->attrs & CLEARTTY_ATTR_BOLD) != 0u,
        .underline = (cell->attrs & CLEARTTY_ATTR_UNDERLINE) != 0u
    };
    return true;
}

const char *cleartty_embed_exit(cleartty_embedded_terminal *terminal, int *exited, uint32_t *code) {
    return canvas_terminal_exit(terminal, exited, code);
}

const char *cleartty_embed_text(cleartty_embedded_terminal *terminal, const char *bytes, size_t size) {
    return canvas_terminal_commit_text(terminal, bytes, size);
}

const char *cleartty_embed_key(cleartty_embedded_terminal *terminal, uint32_t key, uint32_t mods) {
    return canvas_terminal_key(terminal, key, mods);
}

const char *cleartty_embed_paste(cleartty_embedded_terminal *terminal, char *bytes, size_t size) {
    return canvas_terminal_paste(terminal, bytes, size);
}

_Static_assert((unsigned)CLEARTTY_EMBED_MOUSE_PRESS == (unsigned)CLEARTTY_MOUSE_PRESS &&
               (unsigned)CLEARTTY_EMBED_MOUSE_RELEASE == (unsigned)CLEARTTY_MOUSE_RELEASE &&
               (unsigned)CLEARTTY_EMBED_MOUSE_MOVE == (unsigned)CLEARTTY_MOUSE_MOVE &&
               (unsigned)CLEARTTY_EMBED_MOUSE_WHEEL == (unsigned)CLEARTTY_MOUSE_WHEEL,
               "embedding mouse kinds must match the input adapter");

const char *cleartty_embed_mouse(cleartty_embedded_terminal *terminal, uint32_t kind,
    uint32_t button, uint32_t row, uint32_t col, uint32_t mods, bool *sent) {
    if (!terminal || !sent) return cleartty_status_string(CLEARTTY_INVALID_ARGUMENT);
    *sent = false;
    return canvas_terminal_mouse(terminal, kind, button, row, col, mods, sent);
}

const char *cleartty_embed_scroll(cleartty_embedded_terminal *terminal, int64_t rows) {
    return canvas_terminal_scroll_view(terminal, rows);
}

const char *cleartty_embed_select(cleartty_embedded_terminal *terminal, uint32_t row, uint32_t col) {
    return canvas_terminal_begin_selection(terminal, row, col);
}

const char *cleartty_embed_drag(cleartty_embedded_terminal *terminal, uint32_t row, uint32_t col, bool finish,
    bool *dragging) {
    return canvas_terminal_drag_selection(terminal, row, col, finish, dragging);
}

const char *cleartty_embed_end_selection(cleartty_embedded_terminal *terminal) {
    return canvas_terminal_end_selection(terminal);
}

const char *cleartty_embed_copy(cleartty_embedded_terminal *terminal, char *text, size_t capacity, size_t *length) {
    return canvas_terminal_copy_selection(terminal, text, capacity, length);
}
