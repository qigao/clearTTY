#ifndef CLEARTTY_RENDER_STATE_H
#define CLEARTTY_RENDER_STATE_H

#include <cleartty/screen.h>
#include <cleartty/allocation.h>

typedef enum cleartty_dirty_kind { CLEARTTY_DIRTY_NONE = 0, CLEARTTY_DIRTY_PARTIAL, CLEARTTY_DIRTY_FULL } cleartty_dirty_kind;

typedef struct cleartty_render_state {
    cleartty_image_draw_list images; /* Snapshot-owned immutable image references. */
    uint32_t frame_delay_ms; /* Minimum source image/sync deadline; UINT32_MAX idle. */
    uint32_t rows;
    uint32_t cols;
    uint32_t cursor_row;
    uint32_t cursor_col;
    bool cursor_visible;
    cleartty_cell *cells; /* Resolved RGBA; flags contain only CONTINUATION. No source references. */
    uint64_t *dirty_words;
    size_t dirty_word_count;
    cleartty_dirty_kind dirty;
    uint64_t source_generation;
    bool has_snapshot; /* First sync defines every row, including initial held blanks. */
    cleartty_cursor_style cursor_style;
    uint32_t background_color, cursor_color;
    bool background_override, cursor_override; /* Focused source's explicit OSC overrides. */
    cleartty_grapheme_store *graphemes; /* Independent owned text snapshot; no Screen borrow. */
    bool has_preedit;
    uint32_t preedit_first_row, preedit_last_row; /* Prior derived overlay, restored by sync. */
    stl_allocator _allocator;
    size_t _cells_bytes, _dirty_bytes; /* Allocated extents, never edit/copy live. */
} cleartty_render_state;

/* Required copied allocator for cell/dirty arrays and grapheme storage;
 * context/code outlive destroy. Image payloads are separate. Never init
 * over a live owner. Invalid input leaves output untouched; construction failure
 * leaves an empty disposable output. Allocator errors propagate, no replacement.
 * Example: init(cleartty_heap_allocator(),&snapshot,24,80); destroy(&snapshot). */
cleartty_status cleartty_render_state_init(stl_allocator allocator, cleartty_render_state *state, uint32_t rows, uint32_t cols);
void cleartty_render_state_destroy(cleartty_render_state *state);
/* Normal sync copies source dirty rows. Mode2026 keeps the prior owned body,
 * updating only its timeout hint and consuming no source damage. A first held
 * sync publishes the configured blank initial state, hiding cursor. Release
 * copies accumulated damage. A visible browse point supplies an independent
 * steady-block cursor, even if VT hides its own cursor; offscreen browse points
 * hide it. Explicit mode exit restores the native cursor policy. No borrowed
 * browse state survives the call. Invalid browse state fails before snapshot
 * mutation. One damage consumer, exclusive Screen ownership. */
cleartty_status cleartty_render_state_sync(cleartty_render_state *state, cleartty_screen *screen, size_t *out_rows_copied);
bool cleartty_render_state_row_dirty(const cleartty_render_state *state, uint32_t row);
void cleartty_render_state_mark_row_clean(cleartty_render_state *state, uint32_t row);
void cleartty_render_state_mark_clean(cleartty_render_state *state);
const cleartty_cell *cleartty_render_state_cell(const cleartty_render_state *state, uint32_t row, uint32_t col);

#endif
