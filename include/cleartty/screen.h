#ifndef CLEARTTY_SCREEN_H
#define CLEARTTY_SCREEN_H

#include <cleartty/status.h>
#include <cleartty/grapheme.h>
#include <cleartty/image.h>
#include <cleartty/terminal_colors.h>
#include <cleartty/keyboard.h>
#include <cleartty/shell_directory.h>
#include <cleartty/progress.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { CLEARTTY_ATTR_BOLD = 1u << 0, CLEARTTY_ATTR_INVERSE = 1u << 1, CLEARTTY_ATTR_UNDERLINE = 1u << 2,
       CLEARTTY_ATTR_BACKGROUND_SET = 1u << 3, CLEARTTY_ATTR_STYLE_MASK = 7u,
       CLEARTTY_ATTR_CELL_MASK = 15u, CLEARTTY_ATTR_LINK_SHIFT = 4u };
enum { CLEARTTY_HISTORY_DEFAULT_ROWS = 1000, CLEARTTY_HISTORY_MAX_ROWS = 10000,
       CLEARTTY_HISTORY_MAX_BYTES = 64 * 1024 * 1024 };
enum { CLEARTTY_MAX_SCREEN_ROWS = 4096, CLEARTTY_MAX_SCREEN_COLS = 4096,
       CLEARTTY_TAB_WORDS = CLEARTTY_MAX_SCREEN_COLS / 64 };

enum { CLEARTTY_CELL_CONTINUATION = 1u, CLEARTTY_CELL_FG_INDEXED = 2u, CLEARTTY_CELL_FG_DEFAULT = 4u,
       CLEARTTY_CELL_BG_INDEXED = 8u, CLEARTTY_CELL_BG_DEFAULT = 16u, CLEARTTY_CELL_FLAGS_MASK = 31u };
typedef struct cleartty_cell {
    uint32_t codepoint; /* Scalar or owner-local grapheme handle; resolve with grapheme_decode. */
    uint32_t foreground; /* RGBA, palette index, or zero for default; selected by flags. */
    uint32_t background;
    uint16_t attrs; /* Low4: CELL_MASK (style+explicit BG); high12: hyperlink handle. */
    uint8_t width;
    uint8_t flags; /* Continuation and independent foreground/background origins. */
} cleartty_cell;

_Static_assert(sizeof(cleartty_cell) == 16u, "cell storage must preserve the history budget");

static inline bool cleartty_cell_is_continuation(const cleartty_cell *cell) {
    return (cell->flags & CLEARTTY_CELL_CONTINUATION) != 0u;
}
/* Stable initialized colors/cell; no mutation/allocation. Resolve only after
 * valid_color_refs. Direct RGBA (including alpha) is never remapped by RGB equality. */
static inline bool cleartty_cell_valid_color_refs(const cleartty_cell *cell) {
    return (cell->flags & ~CLEARTTY_CELL_FLAGS_MASK) == 0u &&
        (cell->flags & (CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT)) != (CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT) &&
        (cell->flags & (CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT)) != (CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT) &&
        ((cell->flags & CLEARTTY_CELL_FG_INDEXED) == 0u || cell->foreground < CLEARTTY_PALETTE_SIZE) &&
        ((cell->flags & CLEARTTY_CELL_BG_INDEXED) == 0u || cell->background < CLEARTTY_PALETTE_SIZE) &&
        ((cell->flags & CLEARTTY_CELL_FG_DEFAULT) == 0u || cell->foreground == 0u) &&
        ((cell->flags & CLEARTTY_CELL_BG_DEFAULT) == 0u || cell->background == 0u);
}
static inline uint32_t cleartty_cell_foreground(const cleartty_dynamic_colors *colors, const cleartty_cell *cell) {
    return cell->flags & CLEARTTY_CELL_FG_INDEXED ? colors->palette[cell->foreground] :
        cell->flags & CLEARTTY_CELL_FG_DEFAULT ? colors->foreground : cell->foreground;
}
static inline uint32_t cleartty_cell_background(const cleartty_dynamic_colors *colors, const cleartty_cell *cell) {
    return cell->flags & CLEARTTY_CELL_BG_INDEXED ? colors->palette[cell->background] :
        cell->flags & CLEARTTY_CELL_BG_DEFAULT ? colors->background : cell->background;
}

/* Used cells include printable spaces; erase paint is grid padding. wrap_at is
 * zero for a hard boundary, otherwise the contributed prefix before soft wrap. */
typedef struct cleartty_row_state {
    uint32_t used, wrap_at;
} cleartty_row_state;

enum { CLEARTTY_SEMANTIC_PROMPT = 1u, CLEARTTY_SEMANTIC_INPUT = 2u,
       CLEARTTY_SEMANTIC_OUTPUT = 4u, CLEARTTY_SEMANTIC_END = 8u, CLEARTTY_SEMANTIC_MASK = 15u };
typedef enum cleartty_shell_phase {
    CLEARTTY_SHELL_NONE, CLEARTTY_SHELL_PROMPT, CLEARTTY_SHELL_INPUT, CLEARTTY_SHELL_OUTPUT
} cleartty_shell_phase;
typedef struct cleartty_shell_state {
    cleartty_shell_phase phase;
    bool exit_known;
    int64_t exit_status; /* Latest D; meaningful only when exit_known. */
} cleartty_shell_state;

enum { CLEARTTY_CHARSET_ASCII = 0, CLEARTTY_CHARSET_DEC_SPECIAL, CLEARTTY_CHARSET_UK,
       CLEARTTY_CHARSET_SLOTS = 4, CLEARTTY_CHARSET_NO_SINGLE_SHIFT = 4 };

/* ISO-2022 GL designations and invocation. Only supported 94-character sets
 * are stored. NO_SINGLE_SHIFT selects gl rather than a one-character override. */
typedef struct cleartty_charset_state {
    uint8_t sets[CLEARTTY_CHARSET_SLOTS];
    uint8_t gl, single_shift;
} cleartty_charset_state;

typedef struct cleartty_saved_cursor {
    uint32_t row, col;
    cleartty_cell rendition;
    bool origin_mode, auto_wrap;
    cleartty_charset_state charsets;
    cleartty_grapheme_metadata color_metadata;
} cleartty_saved_cursor;

/* Parser-owned shared modes plus a derived active-bank keyboard flag snapshot. */
enum { CLEARTTY_MOUSE_OFF = 0, CLEARTTY_MOUSE_X10 = 9, CLEARTTY_MOUSE_NORMAL = 1000,
       CLEARTTY_MOUSE_BUTTON = 1002, CLEARTTY_MOUSE_ANY = 1003 };
typedef struct cleartty_vt_input_modes {
    bool application_cursor;
    bool bracketed_paste;
    bool application_keypad;
    uint16_t mouse_tracking; /* One selected tracking mode; last DECSET wins. */
    bool mouse_utf8, mouse_sgr, focus_events;
    uint8_t keyboard_flags; /* Read-only active-bank cache, derived by VT only. */
} cleartty_vt_input_modes;

/* DECSCUSR values. The initial default is a steady underline; explicit
 * DECSCUSR 0/omitted selects blinking block. Shared across screen banks. */
typedef enum cleartty_cursor_style {
    CLEARTTY_CURSOR_BLINK_BLOCK = 1, CLEARTTY_CURSOR_STEADY_BLOCK = 2,
    CLEARTTY_CURSOR_BLINK_UNDERLINE = 3, CLEARTTY_CURSOR_STEADY_UNDERLINE = 4,
    CLEARTTY_CURSOR_BLINK_BAR = 5, CLEARTTY_CURSOR_STEADY_BAR = 6
} cleartty_cursor_style;

#define CLEARTTY_CURSOR_DEFAULT_STYLE CLEARTTY_CURSOR_STEADY_UNDERLINE
enum { CLEARTTY_SYNCHRONIZED_OUTPUT_TIMEOUT_MS = 1000 };

typedef struct cleartty_text_point { uint32_t row, col; } cleartty_text_point;
typedef struct cleartty_browse_cursor {
    cleartty_text_point point;
    uint32_t preferred_col;
    bool active;
} cleartty_browse_cursor;

/* Optional observer for primary text leaving the bounded screen. Chunks
 * contain UTF-8 and LF, with soft wraps joined. Called under the parser
 * lock: copy immediately, never call back into the screen or perform I/O. */
typedef struct cleartty_history_sink {
    void (*append)(void *context, const char *text, size_t bytes);
    void *context;
} cleartty_history_sink;

typedef struct cleartty_screen {
    cleartty_shell_directory shell_directory; /* Sole OSC7 truth; independent of screen banks. */
    cleartty_progress progress; /* Sole OSC9;4 truth; copied by locked Session queries. */
    cleartty_keyboard_stack _keyboard[2]; /* Authoritative main/alternate protocol stacks. */
    struct cleartty_image_store *images; /* Owned session image truth; independent screen banks. */
    uint64_t clock_ms; /* Authoritative monotonic terminal clock; use advance_time. */
    uint64_t _sync_until_ms; /* VT-owned deadline;0 means reset. No direct mutation. */
    uint32_t cell_width, cell_height; /* Explicit pixel metrics; zero means not supplied. */
    uint32_t rows;
    uint32_t cols;
    uint32_t cursor_row;
    uint32_t cursor_col;
    bool cursor_visible;
    cleartty_cell current;
    cleartty_grapheme_metadata color_metadata; /* Current palette origin and SGR58/59. */
    cleartty_terminal_colors colors; /* Owned session defaults, including selection paint. */
    cleartty_dynamic_colors dynamic_colors; /* Sole active protocol palette/default state. */
    cleartty_cell *cells;
    uint64_t *dirty_words;
    size_t dirty_word_count;
    uint64_t generation;
    /* Owned fixed-width history matrix. Logical row 0 is oldest; viewport
     * offset counts rows back from the live bottom. No per-output allocation. */
    cleartty_cell *history_cells;
    uint32_t history_capacity, history_count, history_start, view_offset;
    cleartty_history_sink history_sink;
    cleartty_browse_cursor _browse; /* Independent control cursor; use browse APIs. */
    /* Two owned fixed grids. cells is active; other_cells is inactive. Cursor,
     * margins and rendition are shared; DEC saved cursors belong to each grid. */
    cleartty_cell *other_cells;
    cleartty_saved_cursor saved_cursor[2];
    uint32_t scroll_top, scroll_bottom;
    bool alternate_active, origin_mode, auto_wrap, insert_mode;
    cleartty_vt_input_modes input_modes;
    cleartty_charset_state charsets;
    /* Shared across buffers. Hidden column stops survive shrink/grow; fixed
     * storage covers the maximum width, including when all stops are cleared. */
    uint64_t tab_stops[CLEARTTY_TAB_WORDS];
    cleartty_cursor_style cursor_style;
    cleartty_cursor_style initial_cursor_style; /* Session policy; retained across resets/resize. */
    /* Owned bounded URL table. Cell attrs high 12 bits contain screen-local
     * handles, never pointers. Snapshots must not resolve these handles. */
    struct cleartty_hyperlinks *hyperlinks;
    uint16_t active_hyperlink;
    uint64_t hyperlink_rejections; /* Saturating invalid/full OSC 8 counter. */
    /* Owned cell/soft-connection row versions. Move with rows; no output allocation.
     * next_row_token never wraps: zero means the issuer is exhausted. */
    uint64_t *row_tokens, *other_row_tokens, *history_row_tokens;
    uint64_t next_row_token;
    cleartty_row_state *row_states, *other_row_states, *history_row_states;
    /* Owning row-major boundary matrices, stride cols+1. VT is sole writer. */
    uint8_t *semantic_marks, *other_semantic_marks, *history_semantic_marks;
    cleartty_shell_state shell_state[2];
    cleartty_grapheme_store *graphemes;
    uint32_t grapheme_row, grapheme_col;
    uint64_t grapheme_row_token;
    bool grapheme_pending;
    stl_allocator _allocator;
    size_t _array_bytes[13]; /* Private exact extents; paired banks have equal sizes. */
} cleartty_screen;

/* Copy input modes under the caller's exclusive Screen ownership/lock. The
 * keyboard cache must match its authoritative active-bank stack; invalid stack
 * or stale cache => INVALID_STATE, no repair. NULL/uninitialized => INVALID_ARGUMENT.
 * On error out is untouched. No allocation/callback/borrow after return.
 * Example: input_modes(&screen,&modes); encode using modes.keyboard_flags. */
cleartty_status cleartty_screen_input_modes(const cleartty_screen *screen, cleartty_vt_input_modes *out);

/* Stable initialized Screen, exclusive owner/lock for setters and advance.
 * Enable is idempotent and never extends the first1000ms deadline. Disable
 * publishes pending damage. No allocation/input queueing. Invalid Screen =>
 * INVALID_ARGUMENT; deadline overflow => CAPACITY_EXCEEDED, unchanged.
 * Query borrows a non-NULL initialized Screen; no mutation or clock advance.
 * Example: set_synchronized_output(&s,true); parse writes; set(...,false). */
cleartty_status cleartty_screen_set_synchronized_output(cleartty_screen *screen, bool enabled);
static inline bool cleartty_screen_synchronized_output(const cleartty_screen *screen) {
    return screen->_sync_until_ms != 0u;
}
/* Advance image playback and mode2026 using monotonic milliseconds; no decoding
 * or allocation. Output is next active-bank image/sync deadline, UINT32_MAX if
 * idle. Backward time/invalid arguments => INVALID_ARGUMENT; future image
 * deadline overflow => CAPACITY_EXCEEDED. Output publishes only on success.
 * Timer errors propagate; mutation on scheduler failure follows image contracts.
 * Example: advance_time(&s,now_ms,&delay); wait for damage or delay. */
cleartty_status cleartty_screen_advance_time(cleartty_screen *screen, uint64_t now_ms, uint32_t *out_delay);

/* Normalized inclusive range in the coordinate domain of the producing API.
 * Contains no borrowed pointers; caller must track row lifetime/content changes. */
typedef struct cleartty_selection {
    uint32_t first_row, first_col, last_row, last_col;
    bool active;
    bool rectangular; /* Independent row/column bounds; whole glyphs per row. */
} cleartty_selection;

typedef enum cleartty_selection_unit {
    CLEARTTY_SELECT_CHARACTER = 0, CLEARTTY_SELECT_WORD, CLEARTTY_SELECT_LINE, CLEARTTY_SELECT_RECTANGLE
} cleartty_selection_unit;

enum { CLEARTTY_SEARCH_MAX_CODEPOINTS = 256, CLEARTTY_SEARCH_MAX_REGEX_EXPANSION = 4096 };
typedef struct cleartty_search_origin {
    uint32_t row, col; /* Logical row: retained history first, then live grid. */
    bool exclusive;
} cleartty_search_origin;

typedef struct cleartty_semantic_position {
    uint32_t row, col; /* Chronological logical row; boundary col may equal cols. */
    bool found;
} cleartty_semantic_position;
/* Stable initialized Screen under its exclusive owner/lock; synchronous borrow,
 * no allocation or callback. Origin is a logical boundary (col<=cols). Prompt
 * lookup is strict in either direction, without wrap; exclusive is ignored.
 * Output lookup compares C starts with origin, obeying exclusive. Closed output
 * ends at the next D/A/B/C, open output at the active output cursor. Empty
 * output is skipped. Endpoints expand to whole glyphs. Success without a match
 * publishes found=false / selection.active=false. Invalid args=>INVALID_ARGUMENT,
 * corrupt metadata=>INVALID_STATE; error leaves output untouched. Returned
 * values expire on mutation, eviction, resize or bank switch. Example:
 * prompt(&s,{history_count,0,false},true,&p); scroll to p.row if p.found. */
cleartty_status cleartty_screen_prompt(const cleartty_screen *screen, cleartty_search_origin origin,
                            bool backwards, cleartty_semantic_position *out);
cleartty_status cleartty_screen_command_output(const cleartty_screen *screen, cleartty_search_origin origin,
                                    bool backwards, cleartty_selection *out);
typedef struct cleartty_search_match {
    uint32_t row, first_col, last_col; /* Start row/column and inclusive end column. */
    bool found, wrapped;
    uint32_t last_row; /* Inclusive end row, possibly after row across soft wraps. */
} cleartty_search_match;
/* Case-sensitive literal Unicode search over retained history + live rows,
 * or only the active alternate grid. Query is a synchronous borrow of 1..256
 * non-control Unicode scalars. Continuations do not count as characters; visual
 * soft continuations join; hard boundaries stop matches. Padding is excluded,
 * explicit printed spaces are text. Searches in either direction and wraps once.
 * O(cells + query length), bounded stack storage, no allocation/mutation.
 * Origin must address a logical cell; exclusive skips a match starting there.
 * Success with found=false means absent; errors leave output intact. Requires
 * a stable initialized screen; returned coordinates expire on content mutation,
 * resize/history eviction/bank switch. Example: {'a','b'}, {0,0,false}, false
 * finds the first "ab" from the oldest row and wraps if needed. */
cleartty_status cleartty_screen_find(const cleartty_screen *screen, const uint32_t *query, size_t length,
                           cleartty_search_origin origin, bool backwards,
                           cleartty_search_match *out_match);
/* Case-sensitive TRE POSIX ERE over the same logical lines; additive to literal
 * find. Pattern borrows1..256 non-control Unicode scalars. Pattern/input are
 * encoded as UTF-16 units on every host: dot/classes/repetitions operate on
 * units, not scalars/graphemes. Use (emoji)+ to repeat an entire surrogate pair.
 * Enumerates leftmost-longest non-overlapping nonempty matches per logical line;
 * ^/$ address hard boundaries. Zero-width matches are skipped. Match endpoints
 * expand to whole owners, with the same origin/direction/wrap/output contract.
 * No terminal text copy or persistent allocations; TRE temporary compile/match
 * allocations are freed before return. Syntax, word-boundary extensions,
 * backreferences and approximate
 * constructs return INVALID_DATA; allocation failure OUT_OF_MEMORY, unexpected
 * engine failure DEPENDENCY_ERROR. Exclusive stable screen access is required.
 * Counted repetition admission charges pattern UTF-16 length times the product
 * of all interval upper bounds (unbounded intervals charge minimum+1, zero1).
 * Escaped/bracketed braces do not charge. A conservative charge above4096 returns
 * CAPACITY_EXCEEDED before compilation, even for independent repetitions.
 * Example: {'a','[','0','-','9',']','+'} matches a numeric suffix after a. */
cleartty_status cleartty_screen_find_regex(const cleartty_screen *screen, const uint32_t *pattern, size_t length,
                                 cleartty_search_origin origin, bool backwards,
                                 cleartty_search_match *out_match);

/* Orders endpoints and expands either half of a wide cell to its whole glyph.
 * Invalid coordinates return CLEARTTY_INVALID_ARGUMENT without changing selection. */
cleartty_status cleartty_selection_set(cleartty_selection *selection, const cleartty_screen *screen,
                              uint32_t anchor_row, uint32_t anchor_col,
                              uint32_t extent_row, uint32_t extent_col);
/* Expands both endpoints to whole terminal words or visual rows, then selects
 * their inclusive union. CHARACTER is exactly selection_set. WORD groups ASCII
 * letters/digits/underscore and non-ASCII scalars, stopping at Unicode whitespace,
 * ASCII punctuation and common CJK punctuation. Whitespace groups as a run;
 * punctuation selects one whole grapheme. No dictionary/soft-wrap joining.
 * LINE includes all columns. RECTANGLE orders rows and columns independently;
 * per-row export includes intersected wide glyphs. Export trims ASCII blanks. Width-2
 * halves have identical spans. Stable initialized screen/exclusive mutation
 * exclusion required; no allocation, O(columns). Invalid args/unit leave output
 * intact. Example: WORD from col1 to col8 in "one two_three" selects both words. */
cleartty_status cleartty_selection_set_unit(cleartty_selection *selection, const cleartty_screen *screen,
                                  uint32_t anchor_row, uint32_t anchor_col,
                                  uint32_t extent_row, uint32_t extent_col,
                                  cleartty_selection_unit unit);
/* Same normalization/error/exclusion contract, but rows address retained history
 * followed by live rows, or the alternate grid alone. RECTANGLE orders the row
 * and column endpoints independently. Row export includes intersected whole
 * width-2 glyphs and original graphemes, with trimmed blanks/CRLF row separators.
 * Example: RECTANGLE from (2,4) to (0,1) covers columns1..4 in rows0..2. */
cleartty_status cleartty_selection_set_logical_unit(cleartty_selection *selection, const cleartty_screen *screen,
    uint32_t anchor_row, uint32_t anchor_col, uint32_t extent_row, uint32_t extent_col,
    cleartty_selection_unit unit);
bool cleartty_selection_contains(const cleartty_selection *selection, uint32_t row, uint32_t col);
/* Same export/ownership/capacity contract as cleartty_screen_copy_text, limited to
 * an active range. Retains selected row breaks; trims trailing ASCII spaces. */
cleartty_status cleartty_screen_copy_selection(const cleartty_screen *screen,
                                     const cleartty_selection *selection,
                                     char *destination, size_t capacity, size_t *out_length);
/* Logical-row variant of copy_selection. Two-pass capacity check leaves the
 * destination unchanged on error; out_length reports required bytes on capacity
 * failure. Copies synchronously; caller owns output and excludes mutation. */
cleartty_status cleartty_screen_copy_logical_selection(const cleartty_screen *screen,
    const cleartty_selection *selection, char *destination, size_t capacity, size_t *out_length);
/* Logical-line text export: joins recorded soft wraps, excludes wide wrap padding
 * and retains soft-row spaces. Hard boundaries/rectangles use CRLF; hard-row tails
 * trim ASCII blanks. selection addresses retained history+live rows, or NULL
 * exports just the visible viewport. Same two-pass capacity/error/ownership
 * contract as copy_selection. No mutation/allocation; caller excludes writers.
 * Example: a selected soft-wrapped "abc"+"def" copies "abcdef". */
cleartty_status cleartty_screen_copy_logical_lines(const cleartty_screen *screen, const cleartty_selection *selection,
    char *destination, size_t capacity, size_t *out_length);

/* Required copied allocator owns live/bank/dirty/token/row-state/history arrays
 * and grapheme storage through destroy. Context/code outlive destruction; exact
 * private extents survive reset/bank swaps. Image/hyperlink metadata and image
 * pixels use it too; URI/staging strings and codec/vendor scratch are separate.
 * Never init/copy over a live owner. Invalid input leaves output untouched;
 * construction failure leaves an empty disposable owner and propagates the
 * first allocator error. No allocator substitution or retry.
 * Example: init(cleartty_heap_allocator(),&screen,24,80); destroy(&screen). */
cleartty_status cleartty_screen_init(stl_allocator allocator, cleartty_screen *screen, uint32_t rows, uint32_t cols);
/* 0 disables history. At most 10,000 rows and 64 MiB; overflow/capacity fails.
 * Full history evicts its oldest row. All storage is allocated at init. */
cleartty_status cleartty_screen_init_with_history(stl_allocator allocator, cleartty_screen *screen, uint32_t rows, uint32_t cols,
                                        uint32_t history_rows);
/* Copies into an independently initialized destination of any size.
 * Retains newest history up to destination capacity, clips wide pairs at the
 * right edge in both grids, clamps current/saved cursors, resets margins to the
 * full height and returns to live bottom. No reflow; URL table is deep-copied.
 * Identical dimensions preserve current/saved pending-wrap columns in both banks.
 * Allocation failure leaves destination intact. Clone metadata uses the
 * destination allocator; shared immutable image pixels/budgets retain their
 * original allocator. Both contexts/code outlive all derived image references,
 * including snapshots after source Screen destruction (see image.h).
 * Caller excludes mutation of both screens; invalid input leaves output intact. */
cleartty_status cleartty_screen_copy_resized(const cleartty_screen *source, cleartty_screen *destination);
/* Same ownership/exclusion/failure contract as copy_resized. Width changes pack
 * primary history/live text by recorded soft wraps; alternate stays clipped.
 * Preserves complete width-2 glyphs; a one-column destination returns
 * CAPACITY_EXCEEDED if the primary text contains one. Preserves style,
 * links and mapped primary cursors. Hard-line trailing ASCII blanks are padding
 * unless needed by a cursor position; soft-wrapped spaces stay text. Keeps the
 * visible primary cursor in view (hidden cursor clamps as a grid position), clips
 * lower overflow and evicts older rows beyond fixed history capacity. Trailing
 * unused live rows are omitted during width packing; view returns to bottom and selection expires.
 * Height-only shrink moves displaced whole primary rows into bounded history;
 * growth adds blanks, keeping history browsable and the live origin unchanged.
 * Identical dimensions use copy_resized and preserve pending-wrap columns. Width packing uses two
 * O(source cells + destination cells) passes after validation; height-only copies
 * admitted rows. Bounded stack, no extra allocation beyond URL clone. Invalid
 * metadata returns INVALID_DATA without mutation. Example: soft-wrapped ABCDEF
 * at width4 becomes ABCDEF at width8; explicit CR/LF keeps separate rows. */
cleartty_status cleartty_screen_copy_reflowed(const cleartty_screen *source, cleartty_screen *destination);
void cleartty_screen_destroy(cleartty_screen *screen);
void cleartty_screen_reset(cleartty_screen *screen);
/* Exclusive initialized Screen owner; synchronous/no allocation. Validate every
 * opaque candidate color before replacing baseline and nonoverridden active
 * values. Explicit OSC assignments survive even when equal to the old baseline;
 * subsequent OSC resets use the new baseline. Text, history, saved rendition,
 * color origins and row versions remain intact. Success ends mode2026 and marks
 * all rows dirty. NULL/uninitialized/invalid colors => INVALID_ARGUMENT, unchanged.
 * Input borrows only for this call and may alias screen->colors.
 * Example: rebase_colors(&screen,&configured_colors), then sync its snapshot. */
cleartty_status cleartty_screen_rebase_colors(cleartty_screen *screen, const cleartty_terminal_colors *colors);
/* DECSTR, with xterm/Windows Terminal default autowrap enabled. Preserves both
 * grids, history/view, active buffer, cursor position, tabs, bracketed paste,
 * mouse tracking/encoding and focus reporting.
 * Cancels pending wrap; resets rendition, charsets, margins, cursor/keypad modes,
 * insert/origin modes, visibility/style, active hyperlink and only the active saved cursor.
 * Painted hyperlink metadata is retained. No allocation.
 * Like all Screen mutation, requires exclusive access; NULL/uninitialized no-op. */
void cleartty_screen_soft_reset(cleartty_screen *screen);
/* Borrow expires on mutation, screen switch, resize or destroy. */
const cleartty_cell *cleartty_screen_cell(const cleartty_screen *screen, uint32_t row, uint32_t col);
/* Visible history/live cell. Borrow expires on mutation, scroll, resize or destroy.
 * A row's cells are contiguous. cleartty_screen_cell always addresses the live grid. */
const cleartty_cell *cleartty_screen_view_cell(const cleartty_screen *screen, uint32_t row, uint32_t col);
/* O(1), allocation-free identity of an unchanged viewport row version. Content
 * edits/erase/reset replace it; scroll/history moves preserve it. Compare only
 * within one screen lifetime, never across resize/copy/destroy. No ownership
 * transfer; caller excludes mutation. Zero means invalid row/screen or exhausted
 * issuer (new versions become unaddressable, never alias old ones). Example:
 * save view_row_token(s,1), scroll_up(s,1), compare view_row_token(s,0). */
uint64_t cleartty_screen_view_row_token(const cleartty_screen *screen, uint32_t row);
/* Logical history+live row queries. Borrowed cells expire on mutation/destroy.
 * Invalid coordinates return NULL/zero, matching view query contracts; zero
 * token also means issuer exhaustion. Alternate ignores primary history. */
const cleartty_cell *cleartty_screen_logical_cell(const cleartty_screen *screen, uint32_t row, uint32_t col);
uint64_t cleartty_screen_logical_row_token(const cleartty_screen *screen, uint32_t row);
/* Positive rows browse older, negative newer; clamps at oldest/live, including
 * INT64_MIN/MAX. Returns whether the viewport changed; content stays intact. */
bool cleartty_screen_scroll_view(cleartty_screen *screen, int64_t rows);
/* At teardown, emit retained primary history and the live tail once. */
void cleartty_screen_archive_tail(const cleartty_screen *screen);
void cleartty_screen_clear_history(cleartty_screen *screen);
/* VT SU/SD within the current margins. Count clamps to region height; cursor
 * stays put. Only full-height main-screen scroll-up retains displaced rows. */
void cleartty_screen_scroll_up(cleartty_screen *screen, uint32_t rows);
void cleartty_screen_scroll_down(cleartty_screen *screen, uint32_t rows);
/* DECSET/DECRST 47, 1047, 1048, 1049. Other values are ignored. Switching
 * allocates nothing, returns to live bottom and invalidates the whole display.
 * Alternate output/browsing/CSI 3 J never changes primary history. */
void cleartty_screen_buffer_mode(cleartty_screen *screen, unsigned mode, bool enabled);
/* Save/restore cursor, rendition, origin/wrap and character sets in the active grid. */
void cleartty_screen_save_cursor(cleartty_screen *screen);
void cleartty_screen_restore_cursor(cleartty_screen *screen);
/* Inclusive zero-based margins. Invalid/empty regions are ignored; valid
 * changes home the cursor according to origin mode. A one-row screen permits 0,0. */
void cleartty_screen_set_margins(cleartty_screen *screen, uint32_t top, uint32_t bottom);
void cleartty_screen_set_origin(cleartty_screen *screen, bool enabled);
void cleartty_screen_reverse_index(cleartty_screen *screen);
/* IL/DL are confined to cursor..bottom margin and ignored outside margins.
 * ICH/DCH/ECH stop at the right edge; split wide glyphs become blanks. No history. */
void cleartty_screen_insert_lines(cleartty_screen *screen, uint32_t count);
void cleartty_screen_delete_lines(cleartty_screen *screen, uint32_t count);
void cleartty_screen_insert_chars(cleartty_screen *screen, uint32_t count);
void cleartty_screen_delete_chars(cleartty_screen *screen, uint32_t count);
void cleartty_screen_erase_chars(cleartty_screen *screen, uint32_t count);
/* Non-destructive UTF-8 viewport export. Trims trailing spaces per row and
 * trailing empty rows; CRLF separates retained rows. Skips continuation cells.
 * out_length receives the exact byte count, excluding NUL, also on capacity
 * failure. Destination is unchanged unless capacity > byte count. No allocation.
 * Caller must exclude concurrent mutation. Original cluster scalar order is
 * preserved; invalid owner-local handles return INVALID_DATA. */
cleartty_status cleartty_screen_copy_text(const cleartty_screen *screen, char *destination,
                                size_t capacity, size_t *out_length);
/* Complete plain-text archive: primary history/live, then active alternate text.
 * Joins soft rows, retains printed spaces and original grapheme scalars; unused
 * trailing live-grid padding is excluded. Every logical line ends with LF.
 * Two-pass export leaves destination unchanged on error; CAPACITY_EXCEEDED
 * reports required bytes excluding NUL. Caller excludes mutation throughout.
 * Archive contains no VT commands, styles or image rasters. Example: measure
 * with NULL/0, allocate required+1, then copy under the same owner lock. */
cleartty_status cleartty_screen_copy_transcript(const cleartty_screen *screen, char *destination,
    size_t capacity, size_t *out_length);
bool cleartty_screen_row_dirty(const cleartty_screen *screen, uint32_t row);
void cleartty_screen_mark_all_dirty(cleartty_screen *screen);
void cleartty_screen_clear_row_dirty(cleartty_screen *screen, uint32_t row);
/* Append one scalar (zero is ignored; invalid values return INVALID_DATA).
 * Extended grapheme boundaries use Salts Unicode17 across calls. At most
 * 16 scalars/cluster and4096 simultaneously retained multi-scalar
 * values; capacity failure leaves that scalar/cursor/cells uncommitted. Earlier
 * input stays committed. Views resolve through screen->graphemes. */
cleartty_status cleartty_screen_put(cleartty_screen *screen, uint32_t codepoint);
void cleartty_screen_carriage_return(cleartty_screen *screen);
void cleartty_screen_line_feed(cleartty_screen *screen);
void cleartty_screen_backspace(cleartty_screen *screen);
void cleartty_screen_tab(cleartty_screen *screen);
/* CHT/CBT: zero means one, clamps at horizontal edges, never wraps or edits.
 * Runtime is bounded by column count even for UINT32_MAX. */
void cleartty_screen_tabs(cleartty_screen *screen, uint32_t count, bool backward);
/* HTS sets the current stop. TBC 0 clears current, 3 clears all (including hidden
 * columns); unsupported modes are ignored. These do not move the cursor.
 * RIS restores stops every eight columns. Resize preserves the full stop map.
 * Example: set_cursor(s, 0, 4); set_tab(s); set_cursor(s, 0, 0); tab(s) -> col 4.
 * All tab mutations require exclusive access; NULL/uninitialized is a no-op. */
void cleartty_screen_set_tab(cleartty_screen *screen);
void cleartty_screen_clear_tabs(cleartty_screen *screen, unsigned mode);
void cleartty_screen_move_cursor(cleartty_screen *screen, int row_delta, int col_delta);
void cleartty_screen_set_cursor(cleartty_screen *screen, uint32_t row, uint32_t col);
void cleartty_screen_erase_display(cleartty_screen *screen, unsigned mode);
void cleartty_screen_erase_line(cleartty_screen *screen, unsigned mode);

#endif
