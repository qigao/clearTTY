#include <cleartty/input.h>
#include <cleartty/palette.h>
#include <file/fs.h>
#include <core/fmt.h>
#include <tinytest.h>
#include <string.h>

typedef struct keyboard_probe {
    char bytes[8]; size_t length, copies, tabs, splits[2], directions[4];
    cleartty_status status;
} keyboard_probe;
static cleartty_status keyboard_text(void *context, vstr text) {
    keyboard_probe *p = context;
    if (p->status != CLEARTTY_OK) return p->status;
    if (text.len > sizeof(p->bytes) - p->length) return CLEARTTY_CAPACITY_EXCEEDED;
    memcpy(p->bytes + p->length, text.data, text.len); p->length += text.len; return CLEARTTY_OK;
}
static cleartty_status keyboard_copy(void *context) { ++((keyboard_probe *)context)->copies; return CLEARTTY_OK; }
static cleartty_status keyboard_tab(void *context) { keyboard_probe *p = context; ++p->tabs; return p->status; }
static cleartty_status keyboard_split(void *context, bool vertical) {
    keyboard_probe *p = context; ++p->splits[vertical ? 1u : 0u]; return p->status;
}
static cleartty_status keyboard_direction(void *context, bool vertical, bool positive) {
    keyboard_probe *p = context; ++p->directions[(vertical ? 0u : 2u) + (positive ? 1u : 0u)]; return p->status;
}

suite("terminal keyboard styles") {
    it("parses individual chords through the same bounded key-table grammar") {
        const char *texts[] = {"Ctrl+Alt+Space"," Super + Shift + Backtick ","Prefix+Ctrl+B","F12"," Ctrl + Shift + A "};
        for (size_t i = 0u; i < sizeof(texts)/sizeof(*texts); ++i) {
            cleartty_key_chord chord;
            check_equal(cleartty_input_parse_chord(vstr_from_cstr(texts[i]),&chord),CLEARTTY_OK);
            tstr text = tstr_format("{}=none",texts[i]); check_not_null(text);
            cleartty_keybind_table table; cleartty_status status = cleartty_input_parse_keys(tstr_to_v(text),&table); tstr_free(text);
            /* Prefix chords without a prefix declaration are intentionally
             * inadmissible as a complete table, though their grammar is valid. */
            if (i == 2u) check_equal(status,CLEARTTY_INVALID_DATA);
            else { check_equal(status,CLEARTTY_OK); check_equal(table.entries[0].key,chord.key); check_equal(table.entries[0].mods,chord.mods); }
        }
        const char *bad[] = {""," ","Ctrl+","Ctrl++A","Ctrl+Ctrl+A","ctrl+A","A+B","Ctrl+a","F0","F13","Ctrl+Space+"};
        for (size_t i = 0u; i < sizeof(bad)/sizeof(*bad); ++i) {
            cleartty_key_chord chord = {123u,456u};
            check_equal(cleartty_input_parse_chord(vstr_from_cstr(bad[i]),&chord),CLEARTTY_INVALID_DATA);
            check_equal(chord.key,123u); check_equal(chord.mods,456u);
        }
        cleartty_key_chord chord = {123u,456u};
        vstr invalid = {.data=NULL,.len=1u};
        check_equal(cleartty_input_parse_chord(invalid,&chord),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_input_parse_chord(vstr_from_cstr("A"),NULL),CLEARTTY_INVALID_ARGUMENT);
    }
    static keyboard_probe probe;
    static cleartty_input input;
    static fs_buf_t source;
    before_each() {
        probe = (keyboard_probe){0};
        const cleartty_input_host host = {.context = &probe, .text = keyboard_text,
            .copy = keyboard_copy, .paste = keyboard_copy, .new_tab = keyboard_tab,
            .split = keyboard_split, .focus_pane = keyboard_direction};
        check_equal(cleartty_input_init(&input, host, NULL, 0u), CLEARTTY_OK);
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("Ctrl+B=prefix\nPrefix+C=new_tab\n"
            "Prefix+Ctrl+B=send_prefix\nCtrl+Shift+C=copy"), &input.keys), CLEARTTY_OK);
    }
    after_each() { fs_buf_free(&source); }

    it("arms a prefix without PTY bytes and consumes exactly one secondary stroke") {
        bool handled = false;
        check_equal(cleartty_input_key(&input, 'C', CLEARTTY_MOD_CONTROL, &handled), CLEARTTY_OK); check_false(handled);
        check_equal(cleartty_input_key(&input, 'B', CLEARTTY_MOD_CONTROL, &handled), CLEARTTY_OK); check_true(handled);
        check_true(input.prefix_pending); check_equal(probe.length, (size_t)0u);
        check_equal(cleartty_input_key(&input, 0x11u, 0u, &handled), CLEARTTY_OK); check_true(handled); check_true(input.prefix_pending);
        check_equal(cleartty_input_key(&input, 'C', 0u, &handled), CLEARTTY_OK); check_true(handled);
        check_equal(probe.tabs, (size_t)1u); check_false(input.prefix_pending);
        check_equal(cleartty_input_key(&input, 'C', 0u, &handled), CLEARTTY_OK); check_false(handled);
        check_equal(probe.tabs, (size_t)1u); check_equal(probe.length, (size_t)0u);
    }
    it("sends the explicit literal prefix once and propagates send failure") {
        bool handled = false;
        check_equal(cleartty_input_key(&input, 'B', CLEARTTY_MOD_CONTROL, &handled), CLEARTTY_OK);
        probe.status = CLEARTTY_IO_ERROR;
        check_equal(cleartty_input_key(&input, 'B', CLEARTTY_MOD_CONTROL, &handled), CLEARTTY_IO_ERROR);
        check_true(handled); check_true(input.prefix_pending); check_equal(probe.length, (size_t)0u);
        probe.status = CLEARTTY_OK;
        check_equal(cleartty_input_key(&input, 'B', CLEARTTY_MOD_CONTROL, &handled), CLEARTTY_OK);
        check_true(handled); check_false(input.prefix_pending);
        check_equal(probe.length, (size_t)1u); check_equal((unsigned char)probe.bytes[0], (unsigned char)2u);
        handled = false;
        check_equal(cleartty_input_action(&input, CLEARTTY_ACTION_SEND_PREFIX, vstr_from_cstr(""), &handled), CLEARTTY_INVALID_STATE);
        check_false(handled);
    }
    it("cancels unknown and Escape secondary strokes without replaying or executing direct bindings") {
        bool handled = false;
        check_equal(cleartty_input_key(&input, 'B', CLEARTTY_MOD_CONTROL, &handled), CLEARTTY_OK);
        check_equal(cleartty_input_key(&input, 'C', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT, &handled), CLEARTTY_OK);
        check_true(handled); check_false(input.prefix_pending); check_equal(probe.copies, (size_t)0u);
        check_equal(cleartty_input_key(&input, 'B', CLEARTTY_MOD_CONTROL, &handled), CLEARTTY_OK);
        check_equal(cleartty_input_key(&input, 27u, 0u, &handled), CLEARTTY_OK);
        check_true(handled); check_false(input.prefix_pending); check_equal(probe.length, (size_t)0u);
    }
    it("respects modal interception of both the prefix and its command") {
        cleartty_action_modal_gate gate = {.active = true}; bool handled = false;
        const cleartty_action_interceptor_hook hook = {&gate, cleartty_action_modal_before, NULL, NULL};
        check_equal(cleartty_action_chain_add(&input.actions, hook), CLEARTTY_OK);
        check_equal(cleartty_input_key(&input, 'B', CLEARTTY_MOD_CONTROL, &handled), CLEARTTY_OK);
        check_true(handled); check_false(input.prefix_pending);
        gate.allowed_actions = cleartty_action_mask(CLEARTTY_ACTION_KEY_PREFIX);
        check_equal(cleartty_input_key(&input, 'B', CLEARTTY_MOD_CONTROL, &handled), CLEARTTY_OK); check_true(input.prefix_pending);
        check_equal(cleartty_input_key(&input, 'C', 0u, &handled), CLEARTTY_OK);
        check_true(handled); check_false(input.prefix_pending); check_equal(probe.tabs, (size_t)0u);
        check_equal(gate.consumed_count, (size_t)2u);
    }
    it("preserves caller outputs on command failure and rejects synthetic modifiers") {
        bool handled = false;
        check_equal(cleartty_input_key(&input, 'B', CLEARTTY_MOD_CONTROL, &handled), CLEARTTY_OK);
        handled = false; probe.status = CLEARTTY_CAPACITY_EXCEEDED;
        check_equal(cleartty_input_key(&input, 'C', 0u, &handled), CLEARTTY_CAPACITY_EXCEEDED);
        check_false(handled); check_true(input.prefix_pending);
        check_equal(cleartty_input_key(&input, 'C', CLEARTTY_MOD_PREFIX, &handled), CLEARTTY_INVALID_ARGUMENT);
        check_false(handled); check_true(input.prefix_pending);
        cleartty_input_cancel(&input); check_false(input.prefix_pending);
    }
    it("cancels prefix state on focus cancellation and composition without stealing IME keys") {
        bool handled = false;
        check_equal(cleartty_input_key(&input, 'B', CLEARTTY_MOD_CONTROL, &handled), CLEARTTY_OK);
        cleartty_input_cancel(&input);
        check_equal(cleartty_input_key(&input, 'C', 0u, &handled), CLEARTTY_OK); check_false(handled);
        check_equal(cleartty_input_key(&input, 'B', CLEARTTY_MOD_CONTROL, &handled), CLEARTTY_OK);
        input.composing = true;
        check_equal(cleartty_input_key(&input, 'C', 0u, &handled), CLEARTTY_OK);
        check_false(handled); check_false(input.prefix_pending); check_equal(probe.tabs, (size_t)0u);
    }
    it("rejects malformed prefix grammars atomically for parsed and archived key tables") {
        const char *invalid[] = {"Prefix+C=new_tab", "Ctrl+B=prefix", "B=prefix\nPrefix+C=new_tab",
            "Alt+B=prefix\nPrefix+C=new_tab", "Ctrl+F1=prefix\nPrefix+C=new_tab",
            "Ctrl+B=prefix\nCtrl+X=prefix\nPrefix+C=new_tab",
            "Ctrl+B=prefix\nPrefix+C=prefix", "Ctrl+B=send_prefix",
            "Ctrl+B=prefix\nPrefix+Prefix+C=new_tab", "Ctrl+B=prefix\nPrefix+C=new_tab\nPrefix+C=copy",
            "Ctrl+B=prefix\nPrefix+Escape=new_tab"};
        const cleartty_keybind_table saved = input.keys;
        for (size_t i = 0u; i < sizeof(invalid)/sizeof(*invalid); ++i) {
            check_equal(cleartty_input_parse_keys(vstr_from_cstr(invalid[i]), &input.keys), CLEARTTY_INVALID_DATA);
            check_equal(memcmp(&input.keys, &saved, sizeof(saved)), 0);
        }
        cleartty_keybind bad[] = {{'C', CLEARTTY_MOD_PREFIX, CLEARTTY_ACTION_NEW_TAB}};
        cleartty_keybind_table out = saved;
        check_equal(cleartty_keybind_table_init(&out, bad, 1u), CLEARTTY_INVALID_DATA); check_equal(out.count, (size_t)0u);
        bad[0] = (cleartty_keybind){'C', 32u, CLEARTTY_ACTION_COPY};
        check_equal(cleartty_keybind_table_init(&out, bad, 1u), CLEARTTY_INVALID_DATA);
    }
    const char *styles[] = {"windows", "vi", "emacs", "tmux"};
    const char *paths[] = {CLEARTTY_KEYS_DIR "/windows.keys", CLEARTTY_KEYS_DIR "/vi.keys",
        CLEARTTY_KEYS_DIR "/emacs.keys", CLEARTTY_KEYS_DIR "/tmux.keys"};
    const uint32_t prefixes[] = {0u, 'W', 'X', 'B'};
    for (size_t style = 0u; style < 4u; ++style) {
        it("loads complete shipped %s style and dispatches its split and direction commands", styles[style]) {
            check_equal(fs_read_file(paths[style], &source), 0);
            check_equal(cleartty_input_parse_keys(vstr_from_buf(source.base, source.len), &input.keys), CLEARTTY_OK);
            cleartty_action action = CLEARTTY_ACTION_NONE; bool handled = false;
            check_true(cleartty_keybind_table_lookup(&input.keys, 'C', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT, &action));
            check_equal(action, CLEARTTY_ACTION_COPY);
            check_true(cleartty_keybind_table_lookup(&input.keys,0x20u,CLEARTTY_MOD_CONTROL|CLEARTTY_MOD_SHIFT,&action));
            check_equal(action,CLEARTTY_ACTION_TOGGLE_VI);
            check_false(cleartty_keybind_table_lookup(&input.keys, 'C', CLEARTTY_MOD_CONTROL, &action));
            if (style != 0u) check_false(cleartty_keybind_table_lookup(&input.keys, 'V', CLEARTTY_MOD_CONTROL, &action));
            if (prefixes[style] != 0u) check_equal(cleartty_input_key(&input, prefixes[style], CLEARTTY_MOD_CONTROL, &handled), CLEARTTY_OK);
            const uint32_t split_key[] = {'D', 'V', '3', '5'};
            const uint32_t split_mod[] = {CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT, 0u, 0u, CLEARTTY_MOD_SHIFT};
            check_equal(cleartty_input_key(&input, split_key[style], split_mod[style], &handled), CLEARTTY_OK);
            check_true(handled); check_equal(probe.splits[1], (size_t)1u);
            if (prefixes[style] != 0u) check_equal(cleartty_input_key(&input, prefixes[style], CLEARTTY_MOD_CONTROL, &handled), CLEARTTY_OK);
            check_equal(cleartty_input_key(&input, style == 1u ? 'H' : 0x25u, style == 0u ? CLEARTTY_MOD_ALT : 0u, &handled), CLEARTTY_OK);
            check_true(handled); check_equal(probe.directions[0], (size_t)1u);
            if (prefixes[style] != 0u) {
                check_equal(cleartty_input_key(&input, prefixes[style], CLEARTTY_MOD_CONTROL, &handled), CLEARTTY_OK);
                check_equal(cleartty_input_key(&input, prefixes[style], CLEARTTY_MOD_CONTROL, &handled), CLEARTTY_OK);
                check_equal(probe.length, (size_t)1u);
                check_equal((uint32_t)(unsigned char)probe.bytes[0], prefixes[style] - 'A' + 1u);
            }
        }
    }
    it("exposes spatial commands to the palette without exposing prefix machinery") {
        cleartty_palette_result result;
        check_equal(cleartty_palette_filter(vstr_from_cstr("focus_pane_"), UINT64_MAX, &result), CLEARTTY_OK);
        check_equal(result.count, (size_t)4u);
        check_equal(cleartty_palette_actions() & (cleartty_action_mask(CLEARTTY_ACTION_KEY_PREFIX) |
            cleartty_action_mask(CLEARTTY_ACTION_SEND_PREFIX)), UINT64_C(0));
        input.host.focus_pane = NULL; bool handled = true;
        check_equal(cleartty_input_action(&input, CLEARTTY_ACTION_FOCUS_PANE_LEFT, vstr_from_cstr(""), &handled), CLEARTTY_INVALID_STATE);
        check_true(handled);
    }
}
