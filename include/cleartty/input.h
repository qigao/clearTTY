#ifndef CLEARTTY_INPUT_H
#define CLEARTTY_INPUT_H

#include <cleartty/actions.h>
#include <cleartty/screen.h>
#include <cleartty/owned_bytes.h>

enum { CLEARTTY_INPUT_MAX_TEXT_BYTES = 65536, CLEARTTY_INPUT_MAX_KEY_SOURCE_BYTES = 16384 };

typedef struct cleartty_input_host {
    void *context;
    cleartty_status (*text)(void *context, vstr text);
    cleartty_status (*copy)(void *context);
    cleartty_status (*paste)(void *context);
    /* Optional viewport scroll host: positive means older history. */
    cleartty_status (*scroll)(void *context, int64_t rows);
    /* Optional synchronous reload. Host owns candidate/commit policy; errors
     * propagate unchanged and leave the caller's handled output unchanged. */
    cleartty_status (*reload_config)(void *context);
    /* Optional GUI-owned modeless search UI; synchronous invocation only. */
    cleartty_status (*search)(void *context);
    /* Optional GUI-owned command palette; synchronous invocation only. */
    cleartty_status (*command_palette)(void *context);
    /* Optional tab commands; same synchronous GUI-owner/error protocol. */
    cleartty_status (*new_tab)(void *context);
    cleartty_status (*close_tab)(void *context);
    cleartty_status (*cycle_tab)(void *context, bool backwards);
    /* Optional split commands. vertical means left/right, false top/bottom. */
    cleartty_status (*split)(void *context, bool vertical);
    cleartty_status (*close_pane)(void *context);
    cleartty_status (*cycle_pane)(void *context, bool backwards);
    /* Optional nearest-divider movement: vertical moves columns; positive
     * means right/down. Optional equalize resets the active tab's ratios. */
    cleartty_status (*resize_pane)(void *context, bool vertical, bool positive);
    cleartty_status (*equalize_panes)(void *context);
    /* GUI-owned native link picker. May be NULL if unused, but explicit links
     * invocation then returns INVALID_STATE; it never falls through as input. */
    cleartty_status (*links)(void *context);
    /* Synchronous GUI-owned focused-pane zoom toggle. Missing host returns
     * INVALID_STATE for an explicit request, preserving handled on failure. */
    cleartty_status (*toggle_pane_zoom)(void *context);
    /* Move active tab one slot without wrapping. left=true selects the previous
     * slot. Synchronous borrow/error contract; absent host is INVALID_STATE. */
    cleartty_status (*move_tab)(void *context, bool left);
    /* GUI-owned tab-name editor; synchronous borrow, absent=>INVALID_STATE. */
    cleartty_status (*rename_tab)(void *context);
    /* Move the existing owner to a new window; absent=>INVALID_STATE. */
    cleartty_status (*detach)(void *context, bool pane);
    /* GUI-owned launch-profile picker; absent host=>INVALID_STATE. */
    cleartty_status (*new_tab_profile)(void *context);
    /* Save the complete workspace; choose_path always requests a native picker.
     * Cancel is successful consumption. Missing host returns INVALID_STATE. */
    cleartty_status (*save_session)(void *context, bool choose_path);
    /* Spatial focus, vertical=true left/right; positive=true right/down.
     * An edge is successful consumption without moving; absent=>INVALID_STATE. */
    cleartty_status (*focus_pane)(void *context, bool vertical, bool positive);
    /* Explicit OSC133 prompt jump/output selection; absent=>INVALID_STATE. */
    cleartty_status (*shell)(void *context, bool output, bool backwards);
    /* GUI-owned Vi browse toggle; required only for its explicit action. */
    cleartty_status (*toggle_vi)(void *context);
    /* Nonempty PASTE request.text is a synchronous supplied-text borrow,
     * independent of the system clipboard. Missing host => INVALID_STATE. */
    cleartty_status (*paste_text)(void *context, vstr text);
} cleartty_input_host;

/* One GUI-thread owner. Host and hooks are synchronous borrows; do not move
 * an initialized controller (its action target points back to this object). */
typedef struct cleartty_input {
    cleartty_input_host host;
    cleartty_action_chain actions;
    cleartty_keybind_table keys;
    cleartty_status host_status;
    uint16_t high_surrogate;
    bool composing;
    bool prefix_pending;
    uint8_t prefix_byte;
} cleartty_input;

cleartty_status cleartty_input_init(cleartty_input *input, cleartty_input_host host,
                          const cleartty_keybind *keys, size_t count);
/* On error handled is unchanged. During IME composition keybinds are bypassed.
 * A consumed prefix waits for one non-modifier key. Escape/unbound secondary
 * keys cancel and are consumed, without replay. send_prefix emits the original
 * Ctrl letter. Focus/context loss must call cancel; pending state is ephemeral. */
cleartty_status cleartty_input_key(cleartty_input *input, uint32_t key, uint32_t mods,
                         bool *handled);
/* Nonempty PASTE text dispatches a supplied UTF8 paste (no NUL, <=64KiB),
 * retaining the usual interceptors. Empty PASTE invokes clipboard paste.
 * The host borrows text only during the call. Composition refuses PASTE;
 * all failures preserve handled. Example: action(input,PASTE,text,&handled). */
cleartty_status cleartty_input_action(cleartty_input *input, cleartty_action action, vstr text,
                            bool *handled);
/* UTF-16 surrogate state commits only after successful dispatch. Unpaired
 * surrogates return INVALID_DATA without dispatch. Focus loss cancels an incomplete pair. */
cleartty_status cleartty_input_utf16(cleartty_input *input, uint16_t unit);
/* GUI-owner context cancellation is valid inside a synchronous host/action
 * callback: clears only surrogate/composition/prefix state, never dispatches or
 * changes the action chain/table/host. Cancellation is not deferred or replayed.
 * NULL is inert. Example: cancel(input) before committing a new active Session. */
void cleartty_input_cancel(cleartty_input *input);

/* Encodes Win32 VK navigation keys (arrows, Home/End, Insert/Delete, PgUp/PgDn).
 * DECCKM selects SS3 for cursor keys, CSI otherwise. Editing keys always use CSI.
 * On true, *out_sequence borrows immutable static bytes. Unknown key/NULL output
 * returns false without changing output. No modifier translation/allocation. */
bool cleartty_input_navigation(uint32_t key, bool application_cursor, vstr *out_sequence);

/* Owned inline packet, including room for a trailing NUL (length excludes it).
 * Its bytes may be borrowed through a synchronous action dispatch only. */
typedef struct cleartty_key_sequence {
    char bytes[8];
    size_t length;
} cleartty_key_sequence;

/* Navigation, F1-F12 and Shift+Tab using xterm Shift/Alt/Control modifiers.
 * Unmodified cursor keys follow DECCKM; modified keys use CSI parameters.
 * Super, unknown modifier bits, unsupported keys and NULL output return false
 * without changing output. Ordinary text/IME stays on the UTF-16 text path. */
bool cleartty_input_special(uint32_t key, uint32_t mods, bool application_cursor,
                        cleartty_key_sequence *out_sequence);

/* Unmodified Win32 keypad keys in DECKPAM. scan is the low 8-bit scan code;
 * extended is message bit 24. Exact non-extended navigation aliases identify
 * keypad digits/decimal, while VK_NUMPAD/DECIMAL retain native numeric input.
 * NumLock overrides application operators/Enter. Main Enter/navigation, numeric
 * mode, unsupported keys or NULL output return false without changing output.
 * Caller gives bindings/IME/modifiers priority; output owns an inline SS3 packet. */
bool cleartty_input_keypad(uint32_t key, uint32_t scan, bool extended,
                       bool application_keypad, bool num_lock, cleartty_key_sequence *out_sequence);

typedef enum cleartty_mouse_kind {
    CLEARTTY_MOUSE_PRESS, CLEARTTY_MOUSE_RELEASE, CLEARTTY_MOUSE_MOVE, CLEARTTY_MOUSE_WHEEL
} cleartty_mouse_kind;
typedef struct cleartty_mouse_event {
    uint32_t row, col, mods; /* Zero-based live cells, Shift/Alt/Control. */
    cleartty_mouse_kind kind;
    uint8_t button; /* 0 left, 1 middle, 2 right; 3 none for MOVE.
                     * WHEEL: 0 up, 1 down, 2 left, 3 right. */
} cleartty_mouse_event;
typedef struct cleartty_mouse_sequence { char bytes[32]; size_t length; } cleartty_mouse_sequence;
/* Pure bounded xterm encoding. SGR takes precedence over UTF-8, then legacy.
 * X10 reports presses only without modifiers. Motion filtering by changed cell
 * belongs to the GUI. False means untracked/invalid/unencodable; output stays
 * unchanged. Legacy coordinates stop at 223, UTF-8 at 2015, SGR at 4096.
 * Packet owns its bytes; enqueue copies them before this borrow expires. */
bool cleartty_input_mouse(const cleartty_vt_input_modes *modes, const cleartty_mouse_event *event,
                      cleartty_mouse_sequence *out_sequence);

/* Strict UTF-16 conversion for clipboard/IME transactions, with at most
 * CLEARTTY_INPUT_MAX_TEXT_BYTES input units and output bytes. If paste is true,
 * CRLF and LF become CR for console input. Source is borrowed during this
 * call. Requires zero output and an explicit allocator. Success transfers selected
 * bytes (including one NUL for empty input); errors preserve output. Destroy
 * with cleartty_owned_bytes_destroy before retiring the allocator context.
 * Malformed UTF-16 is rejected without sending anything. */
cleartty_status cleartty_input_text16(stl_allocator allocator,const uint16_t *units, size_t count, bool paste,
                            cleartty_owned_bytes *out_text);

/* Replaces the table atomically. UTF-8/ASCII lines: Ctrl+Shift+C=copy.
 * Keys: A-Z, 0-9, Insert, Delete, Home, End, Up, Down, Left, Right,
 * PageUp, PageDown, Enter, Tab, Escape, Space, F1-F12; OEM punctuation names
 * Quote/Comma/Period/Minus/Equals/Semicolon/Slash/Backslash/LeftBracket/
 * RightBracket/Backtick (OS keyboard layout determines their characters).
 * Modifiers: Ctrl/Shift/Alt/Super/Prefix. Ctrl+B=prefix and
 * Prefix+C=new_tab define a two-chord sequence. Only one Ctrl+A..Z prefix;
 * Prefix+Ctrl+B=send_prefix explicitly transmits its original control byte.
 * Actions: copy/paste/none/scroll_line_up/scroll_line_down/reload_config/search/command_palette,
 * new_tab/close_tab/next_tab/previous_tab/links.
 * Blank lines and # comments are accepted.
 * At most 64 entries and 16 KiB; duplicate chords or malformed input fail. */
cleartty_status cleartty_input_parse_keys(vstr source, cleartty_keybind_table *out_table);

typedef struct cleartty_key_chord { uint32_t key, mods; } cleartty_key_chord;
/* One chord using the same grammar as parse_keys (including Prefix). Pure,
 * allocation-free, explicit-length input; surrounding token whitespace is
 * accepted. Invalid view/NULL out -> INVALID_ARGUMENT; malformed chord ->
 * INVALID_DATA. Failure preserves out; success owns only copied values.
 * Platform/global-key restrictions are the consumer's separate admission.
 * Example: parse_chord(vstr_from_cstr("Ctrl+Alt+Space"),&chord). */
cleartty_status cleartty_input_parse_chord(vstr source, cleartty_key_chord *out);

#endif
