#include <cleartty/input.h>
#include <tinytest.h>
#include <string.h>
#include "allocation_fixture.h"

typedef struct input_probe {
    char bytes[64];
    size_t length;
    size_t copies, pastes;
    size_t reloads;
    size_t searches;
    size_t palettes;
    size_t new_tabs, closed_tabs, next_tabs, previous_tabs;
    size_t horizontal_splits, vertical_splits, closed_panes, next_panes, previous_panes;
    size_t resized[4], equalized, links, zooms, moved_tabs[2], renames, detached[2], profiles, saves[2];
    size_t shell[2][2];
    size_t vi_toggles;
    cleartty_input *cancel_target;
    int64_t scroll_rows;
    cleartty_status status;
} input_probe;

static cleartty_status input_text(void *context, vstr text) {
    input_probe *probe = context;
    if (probe->status != CLEARTTY_OK) return probe->status;
    if (probe->cancel_target != NULL) cleartty_input_cancel(probe->cancel_target);
    if (probe->length + text.len > sizeof(probe->bytes)) return CLEARTTY_CAPACITY_EXCEEDED;
    memcpy(probe->bytes + probe->length, text.data, text.len);
    probe->length += text.len;
    return CLEARTTY_OK;
}
static cleartty_status input_copy(void *context) { ++((input_probe *)context)->copies; return CLEARTTY_OK; }
static cleartty_status input_paste(void *context) { ++((input_probe *)context)->pastes; return CLEARTTY_OK; }
static cleartty_status input_reload(void *context) {
    input_probe *probe = context;
    ++probe->reloads;
    return probe->status;
}
static cleartty_status input_search(void *context) {
    input_probe *probe = context;
    ++probe->searches;
    return probe->status;
}
static cleartty_status input_palette(void *context) {
    input_probe *probe = context;
    ++probe->palettes;
    return probe->status;
}
static cleartty_status input_new_tab(void *context) {
    input_probe *probe = context; ++probe->new_tabs; return probe->status;
}
static cleartty_status input_close_tab(void *context) {
    input_probe *probe = context; ++probe->closed_tabs; return probe->status;
}
static cleartty_status input_cycle_tab(void *context, bool backwards) {
    input_probe *probe = context;
    if (backwards) ++probe->previous_tabs; else ++probe->next_tabs;
    return probe->status;
}
static cleartty_status input_split(void *context, bool vertical) {
    input_probe *probe = context;
    if (vertical) ++probe->vertical_splits; else ++probe->horizontal_splits;
    return probe->status;
}
static cleartty_status input_close_pane(void *context) {
    input_probe *probe = context; ++probe->closed_panes; return probe->status;
}
static cleartty_status input_cycle_pane(void *context, bool backwards) {
    input_probe *probe = context;
    if (backwards) ++probe->previous_panes; else ++probe->next_panes;
    return probe->status;
}
static cleartty_status input_resize_pane(void *context, bool vertical, bool positive) {
    input_probe *probe = context;
    ++probe->resized[(vertical ? 0u : 2u) + (positive ? 1u : 0u)]; return probe->status;
}
static cleartty_status input_equalize_panes(void *context) {
    input_probe *probe = context; ++probe->equalized; return probe->status;
}
static cleartty_status input_scroll(void *context, int64_t rows) {
    input_probe *probe = context;
    if (probe->status != CLEARTTY_OK) return probe->status;
    probe->scroll_rows += rows;
    return CLEARTTY_OK;
}
static cleartty_status input_links(void *context) {
    input_probe *probe = context; ++probe->links; return probe->status;
}
static cleartty_status input_zoom(void *context) {
    input_probe *probe = context; ++probe->zooms; return probe->status;
}
static cleartty_status input_move_tab(void *context, bool left) {
    input_probe *probe = context; ++probe->moved_tabs[left ? 0u : 1u]; return probe->status;
}
static cleartty_status input_rename_tab(void *context) {
    input_probe *probe = context; ++probe->renames; return probe->status;
}
static cleartty_status input_detach(void *context, bool pane) {
    input_probe *probe = context; ++probe->detached[pane ? 1u : 0u]; return probe->status;
}
static cleartty_status input_profiles(void *context) {
    input_probe *probe = context; ++probe->profiles; return probe->status;
}
static cleartty_status input_save(void *context, bool choose_path) {
    input_probe *probe = context; ++probe->saves[choose_path ? 1u : 0u]; return probe->status;
}
static cleartty_status input_shell(void *context, bool output, bool backwards) {
    input_probe *probe = context; ++probe->shell[output ? 1u : 0u][backwards ? 1u : 0u]; return probe->status;
}
static cleartty_status input_vi(void *context) {
    input_probe *probe = context; ++probe->vi_toggles;
    if (probe->cancel_target != NULL) cleartty_input_cancel(probe->cancel_target);
    return probe->status;
}

suite("GUI input controller") {
    static input_probe probe;
    static cleartty_input input;
    static cleartty_owned_bytes converted;
    before_each() {
        const cleartty_keybind keys[] = {{'C', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT, CLEARTTY_ACTION_COPY},
                                   {'V', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT, CLEARTTY_ACTION_PASTE}};
        const cleartty_input_host host = {&probe, input_text, input_copy, input_paste, input_scroll,
            input_reload, input_search, input_palette, input_new_tab, input_close_tab, input_cycle_tab,
            input_split, input_close_pane, input_cycle_pane, input_resize_pane, input_equalize_panes, input_links, input_zoom,
            input_move_tab, input_rename_tab, input_detach, input_profiles, input_save, NULL, input_shell, input_vi, input_text};
        probe = (input_probe){0};
        check_equal(cleartty_input_init(&input, host, keys, 2u), CLEARTTY_OK);
    }
    after_each() { cleartty_owned_bytes_destroy(&converted); }
    it("dispatches supplied paste text through hooks without reading the clipboard") {
        bool handled=false;
        check_equal(cleartty_input_action(&input,CLEARTTY_ACTION_PASTE,vstr_from_cstr("C:\\file.txt"),&handled),CLEARTTY_OK);
        check_true(handled); check_equal(probe.pastes,(size_t)0u); check_equal(probe.length,(size_t)11u);
        cleartty_action_modal_gate gate={.active=true};
        cleartty_action_interceptor_hook hook={&gate,cleartty_action_modal_before,NULL,NULL};
        check_equal(cleartty_action_chain_add(&input.actions,hook),CLEARTTY_OK);
        check_equal(cleartty_input_action(&input,CLEARTTY_ACTION_PASTE,vstr_from_cstr("blocked"),&handled),CLEARTTY_OK);
        check_equal(gate.consumed_count,(size_t)1u); check_equal(probe.length,(size_t)11u);
    }
    it("preserves handled on absent failing composing or malformed supplied paste") {
        bool handled=false; input.host.paste_text=NULL;
        check_equal(cleartty_input_action(&input,CLEARTTY_ACTION_PASTE,vstr_from_cstr("x"),&handled),CLEARTTY_INVALID_STATE); check_false(handled);
        input.host.paste_text=input_text; probe.status=CLEARTTY_CAPACITY_EXCEEDED;
        check_equal(cleartty_input_action(&input,CLEARTTY_ACTION_PASTE,vstr_from_cstr("x"),&handled),CLEARTTY_CAPACITY_EXCEEDED); check_false(handled);
        probe.status=CLEARTTY_OK; input.composing=true;
        check_equal(cleartty_input_action(&input,CLEARTTY_ACTION_PASTE,vstr_from_cstr("x"),&handled),CLEARTTY_INVALID_STATE);
        input.composing=false;
        check_equal(cleartty_input_action(&input,CLEARTTY_ACTION_PASTE,vstr_from_cstr("\xff"),&handled),CLEARTTY_INVALID_DATA);
        check_false(handled); check_equal(probe.length,(size_t)0u); check_equal(probe.pastes,(size_t)0u);
    }
    it("parses the explicit Vi toggle and preserves handled on an absent or failing host") {
        cleartty_keybind_table keys;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("Ctrl+Shift+Space=toggle_vi"),&keys),CLEARTTY_OK);
        check_equal(keys.entries[0].action,CLEARTTY_ACTION_TOGGLE_VI);
        bool handled = false; vstr empty = {0};
        check_equal(cleartty_input_action(&input,CLEARTTY_ACTION_TOGGLE_VI,empty,&handled),CLEARTTY_OK); check_true(handled); check_equal(probe.vi_toggles,(size_t)1u);
        probe.status = CLEARTTY_IO_ERROR; handled = false;
        check_equal(cleartty_input_action(&input,CLEARTTY_ACTION_TOGGLE_VI,empty,&handled),CLEARTTY_IO_ERROR); check_false(handled);
        input.host.toggle_vi = NULL;
        check_equal(cleartty_input_action(&input,CLEARTTY_ACTION_TOGGLE_VI,empty,&handled),CLEARTTY_INVALID_STATE); check_false(handled);
        check_equal(probe.length,(size_t)0u);
    }
    it("cancels ephemeral input inside a synchronous action host without replacing the dispatch chain") {
        probe.cancel_target = &input;
        input.high_surrogate = 0xd83du; input.composing = input.prefix_pending = true; input.prefix_byte = 2u;
        bool handled = false; vstr empty = {0};
        check_equal(cleartty_input_action(&input,CLEARTTY_ACTION_TOGGLE_VI,empty,&handled),CLEARTTY_OK); check_true(handled);
        check_equal(input.high_surrogate,(uint16_t)0u); check_false(input.composing); check_false(input.prefix_pending); check_equal(input.prefix_byte,(uint8_t)0u);
        check_false(input.actions.invoking); check_true(input.host.context == &probe);
        check_equal(cleartty_input_utf16(&input,'X'),CLEARTTY_OK); check_equal(probe.length,(size_t)1u); check_equal(probe.bytes[0],'X');
    }
    it("keeps the literal prefix borrow stable when its host cancels the input context before copying") {
        probe.cancel_target = &input;
        input.prefix_pending = true; input.prefix_byte = 2u; input.high_surrogate = 0xd83du;
        bool handled = false; vstr empty = {0};
        check_equal(cleartty_input_action(&input,CLEARTTY_ACTION_SEND_PREFIX,empty,&handled),CLEARTTY_OK); check_true(handled);
        check_equal(probe.length,(size_t)1u); check_equal((unsigned char)probe.bytes[0],(unsigned char)2u);
        check_false(input.prefix_pending); check_equal(input.prefix_byte,(uint8_t)0u); check_equal(input.high_surrogate,(uint16_t)0u);
    }
    for (unsigned variant = 0u; variant < 4u; ++variant) {
    it("routes explicit shell actions and preserves handled on host failure variant=%u",variant) {
        const char *const bindings[] = {"Ctrl+Alt+PageUp=previous_prompt","Ctrl+Alt+PageDown=next_prompt",
            "Ctrl+Alt+Shift+PageUp=select_previous_output","Ctrl+Alt+Shift+PageDown=select_next_output"};
        const cleartty_action actions[] = {CLEARTTY_ACTION_PREVIOUS_PROMPT,CLEARTTY_ACTION_NEXT_PROMPT,
            CLEARTTY_ACTION_SELECT_PREVIOUS_OUTPUT,CLEARTTY_ACTION_SELECT_NEXT_OUTPUT};
        check_equal(cleartty_input_parse_keys(vstr_from_cstr(bindings[variant]),&input.keys),CLEARTTY_OK);
        bool handled = false;
        uint32_t key = (variant%2u) != 0u ? 0x22u : 0x21u;
        uint32_t mods = CLEARTTY_MOD_CONTROL|CLEARTTY_MOD_ALT|(variant >= 2u ? CLEARTTY_MOD_SHIFT : 0u);
        check_equal(cleartty_input_key(&input,key,mods,&handled),CLEARTTY_OK); check_true(handled);
        check_equal(probe.shell[variant >= 2u ? 1u : 0u][variant%2u == 0u ? 1u : 0u],(size_t)1u);
        probe.status = CLEARTTY_IO_ERROR; handled = false;
        check_equal(cleartty_input_key(&input,key,mods,&handled),CLEARTTY_IO_ERROR); check_false(handled);
        input.host.shell = NULL;
        vstr empty = {0};
        check_equal(cleartty_input_action(&input,actions[variant],empty,&handled),CLEARTTY_INVALID_STATE); check_false(handled);
    }
    }
    for (unsigned choose = 0u; choose < 2u; ++choose) {
    it("routes session saving with composition, modal admission and original host errors choose=%u", choose) {
        const cleartty_action action = choose ? CLEARTTY_ACTION_SAVE_SESSION_AS : CLEARTTY_ACTION_SAVE_SESSION;
        const uint32_t mods = CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT | (choose ? CLEARTTY_MOD_ALT : 0u);
        check_equal(cleartty_input_parse_keys(vstr_from_cstr(choose ?
            "Ctrl+Shift+Alt+S=save_session_as" : "Ctrl+Shift+S=save_session"), &input.keys), CLEARTTY_OK);
        bool handled = false;
        check_equal(cleartty_input_key(&input, 'S', mods, &handled), CLEARTTY_OK);
        check_true(handled); check_equal(probe.saves[choose], (size_t)1u);
        input.composing = true;
        check_equal(cleartty_input_key(&input, 'S', mods, &handled), CLEARTTY_OK); check_false(handled);
        check_equal(probe.saves[choose], (size_t)1u); input.composing = false;
        cleartty_action_modal_gate gate = {0}; gate.active = true;
        const cleartty_action_interceptor_hook hook = {&gate, cleartty_action_modal_before, NULL, NULL};
        check_equal(cleartty_action_chain_add(&input.actions, hook), CLEARTTY_OK);
        check_equal(cleartty_input_action(&input, action, vstr_from_cstr(""), &handled), CLEARTTY_OK);
        check_true(handled); check_equal(probe.saves[choose], (size_t)1u); gate.active = false;
        probe.status = CLEARTTY_IO_ERROR; handled = false;
        check_equal(cleartty_input_action(&input, action, vstr_from_cstr(""), &handled), CLEARTTY_IO_ERROR); check_false(handled);
        input.host.save_session = NULL;
        check_equal(cleartty_input_action(&input, action, vstr_from_cstr(""), &handled), CLEARTTY_INVALID_STATE); check_false(handled);
        check_equal(probe.length, (size_t)0u);
    }
    }
    it("routes profile creation through the normal key action composition and host-error contracts") {
        bool handled = false;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("Ctrl+Shift+N=new_tab_profile"), &input.keys), CLEARTTY_OK);
        check_equal(cleartty_input_key(&input, 'N', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT, &handled), CLEARTTY_OK);
        check_true(handled); check_equal(probe.profiles, (size_t)1u);
        input.composing = true;
        check_equal(cleartty_input_key(&input, 'N', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT, &handled), CLEARTTY_OK);
        check_false(handled); check_equal(probe.profiles, (size_t)1u); input.composing = false;
        probe.status = CLEARTTY_IO_ERROR;
        check_equal(cleartty_input_action(&input, CLEARTTY_ACTION_NEW_TAB_PROFILE, vstr_from_cstr(""), &handled), CLEARTTY_IO_ERROR);
        check_false(handled); input.host.new_tab_profile = NULL;
        check_equal(cleartty_input_action(&input, CLEARTTY_ACTION_NEW_TAB_PROFILE, vstr_from_cstr(""), &handled), CLEARTTY_INVALID_STATE);
        check_false(handled); check_equal(probe.length, (size_t)0u);
    }
    for (unsigned pane = 0u; pane < 2u; ++pane) {
    it("routes detach bindings with composition and failure semantics pane=%u", pane) {
        bool handled = false;
        const uint32_t mods = CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT | CLEARTTY_MOD_ALT;
        const cleartty_action action = pane != 0u ? CLEARTTY_ACTION_DETACH_PANE : CLEARTTY_ACTION_DETACH_TAB;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr(pane != 0u ?
            "Ctrl+Shift+Alt+P=detach_pane" : "Ctrl+Shift+Alt+T=detach_tab"), &input.keys), CLEARTTY_OK);
        const uint32_t key = pane != 0u ? 'P' : 'T';
        check_equal(cleartty_input_key(&input, key, mods, &handled), CLEARTTY_OK);
        check_true(handled); check_equal(probe.detached[pane], (size_t)1u);
        input.composing = true;
        check_equal(cleartty_input_key(&input, key, mods, &handled), CLEARTTY_OK);
        check_false(handled); check_equal(probe.detached[pane], (size_t)1u);
        input.composing = false; probe.status = CLEARTTY_IO_ERROR;
        check_equal(cleartty_input_action(&input, action, vstr_from_cstr(""), &handled), CLEARTTY_IO_ERROR);
        check_false(handled); check_equal(probe.detached[pane], (size_t)2u);
        input.host.detach = NULL;
        check_equal(cleartty_input_action(&input, action, vstr_from_cstr(""), &handled), CLEARTTY_INVALID_STATE);
        check_false(handled); check_equal(probe.length, (size_t)0u);
    }
    }
    it("routes the rename shortcut without stealing composed input or suppressing errors") {
        bool handled = false;
        uint32_t mods = CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("Ctrl+Shift+F2=rename_tab"), &input.keys), CLEARTTY_OK);
        check_equal(cleartty_input_key(&input, 0x71u, mods, &handled), CLEARTTY_OK);
        check_true(handled); check_equal(probe.renames, (size_t)1u);
        input.composing = true;
        check_equal(cleartty_input_key(&input, 0x71u, mods, &handled), CLEARTTY_OK);
        check_false(handled); check_equal(probe.renames, (size_t)1u); input.composing = false;
        probe.status = CLEARTTY_IO_ERROR;
        check_equal(cleartty_input_action(&input, CLEARTTY_ACTION_RENAME_TAB, vstr_from_cstr(""), &handled), CLEARTTY_IO_ERROR);
        check_false(handled); input.host.rename_tab = NULL;
        check_equal(cleartty_input_action(&input, CLEARTTY_ACTION_RENAME_TAB, vstr_from_cstr(""), &handled), CLEARTTY_INVALID_STATE);
        check_false(handled); check_equal(probe.length, (size_t)0u);
    }
    it("routes both tab moves without wrapping or swallowing host errors and bypasses IME bindings") {
        bool handled = false;
        uint32_t mods = CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr(
            "Ctrl+Shift+Left=move_tab_left\nCtrl+Shift+Right=move_tab_right"), &input.keys), CLEARTTY_OK);
        for (uint32_t key = 0x25u; key <= 0x27u; key += 2u) {
            check_equal(cleartty_input_key(&input, key, mods, &handled), CLEARTTY_OK); check_true(handled);
        }
        check_equal(probe.moved_tabs[0], (size_t)1u); check_equal(probe.moved_tabs[1], (size_t)1u);
        input.composing = true;
        check_equal(cleartty_input_key(&input, 0x25u, mods, &handled), CLEARTTY_OK); check_false(handled);
        check_equal(probe.moved_tabs[0], (size_t)1u); input.composing = false;
        probe.status = CLEARTTY_IO_ERROR; handled = true;
        check_equal(cleartty_input_action(&input, CLEARTTY_ACTION_MOVE_TAB_LEFT, vstr_from_cstr(""), &handled), CLEARTTY_IO_ERROR);
        check_true(handled); check_equal(probe.moved_tabs[0], (size_t)2u);
        input.host.move_tab = NULL;
        check_equal(cleartty_input_action(&input, CLEARTTY_ACTION_MOVE_TAB_RIGHT, vstr_from_cstr(""), &handled), CLEARTTY_INVALID_STATE);
        check_true(handled); check_equal(probe.moved_tabs[1], (size_t)1u); check_equal(probe.length, (size_t)0u);
    }
    it("routes zoom bindings and propagates host failures without text or IME dispatch") {
        bool handled = false;
        uint32_t mods = CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("Ctrl+Shift+Z=toggle_pane_zoom"), &input.keys), CLEARTTY_OK);
        check_equal(cleartty_input_key(&input, 'Z', mods, &handled), CLEARTTY_OK);
        check_true(handled); check_equal(probe.zooms, (size_t)1u);
        input.composing = true;
        check_equal(cleartty_input_key(&input, 'Z', mods, &handled), CLEARTTY_OK);
        check_false(handled); check_equal(probe.zooms, (size_t)1u);
        input.composing = false; probe.status = CLEARTTY_IO_ERROR; handled = true;
        check_equal(cleartty_input_action(&input, CLEARTTY_ACTION_TOGGLE_PANE_ZOOM, vstr_from_cstr(""), &handled), CLEARTTY_IO_ERROR);
        check_true(handled); check_equal(probe.zooms, (size_t)2u);
        input.host.toggle_pane_zoom = NULL; handled = false;
        check_equal(cleartty_input_key(&input, 'Z', mods, &handled), CLEARTTY_INVALID_STATE);
        check_false(handled); check_equal(probe.zooms, (size_t)2u); check_equal(probe.length, (size_t)0u);
    }
    it("routes parsed link commands and preserves errors while IME bypasses bindings") {
        bool handled = false;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("Ctrl+Shift+L=links"), &input.keys), CLEARTTY_OK);
        check_equal(cleartty_input_key(&input, 'L', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT, &handled), CLEARTTY_OK);
        check_true(handled); check_equal(probe.links, (size_t)1u);
        input.composing = true;
        check_equal(cleartty_input_key(&input, 'L', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT, &handled), CLEARTTY_OK);
        check_false(handled); check_equal(probe.links, (size_t)1u); input.composing = false;
        probe.status = CLEARTTY_CAPACITY_EXCEEDED; handled = false;
        check_equal(cleartty_input_action(&input, CLEARTTY_ACTION_LINKS, vstr_from_cstr(""), &handled), CLEARTTY_CAPACITY_EXCEEDED);
        check_false(handled); input.host.links = NULL;
        check_equal(cleartty_input_action(&input, CLEARTTY_ACTION_LINKS, vstr_from_cstr(""), &handled), CLEARTTY_INVALID_STATE); check_false(handled);
    }
    it("routes all divider directions and reset through optional synchronous hosts") {
        bool handled = false;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("F1=resize_pane_left\nF2=resize_pane_right\n"
            "F3=resize_pane_up\nF4=resize_pane_down\nF5=equalize_panes"), &input.keys), CLEARTTY_OK);
        for (uint32_t key = 0x70u; key <= 0x74u; ++key) {
            check_equal(cleartty_input_key(&input, key, 0u, &handled), CLEARTTY_OK); check_true(handled);
        }
        for (size_t direction = 0u; direction < 4u; ++direction) check_equal(probe.resized[direction], (size_t)1u);
        check_equal(probe.equalized, (size_t)1u); check_equal(probe.length, (size_t)0u);
        input.host.resize_pane = NULL; input.host.equalize_panes = NULL;
        for (uint32_t key = 0x70u; key <= 0x74u; ++key) {
            check_equal(cleartty_input_key(&input, key, 0u, &handled), CLEARTTY_OK); check_false(handled);
        }
    }
    it("preserves divider errors and excludes keyboard moves during IME or a modal gesture") {
        bool handled = false;
        cleartty_action_modal_gate gate = {.active = true};
        cleartty_action_interceptor_hook hook = {&gate, cleartty_action_modal_before, NULL, NULL};
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("F1=resize_pane_left\nF2=equalize_panes"), &input.keys), CLEARTTY_OK);
        probe.status = CLEARTTY_INVALID_STATE;
        check_equal(cleartty_input_key(&input, 0x70u, 0u, &handled), CLEARTTY_INVALID_STATE); check_false(handled);
        input.composing = true;
        check_equal(cleartty_input_key(&input, 0x70u, 0u, &handled), CLEARTTY_OK); check_false(handled);
        input.composing = false;
        check_equal(cleartty_action_chain_add(&input.actions, hook), CLEARTTY_OK);
        check_equal(cleartty_input_key(&input, 0x70u, 0u, &handled), CLEARTTY_OK); check_true(handled);
        check_equal(cleartty_input_key(&input, 0x71u, 0u, &handled), CLEARTTY_OK); check_true(handled);
        check_equal(probe.resized[0], (size_t)1u); check_equal(probe.equalized, (size_t)0u);
    }
    it("routes split orientation and pane actions through optional hosts without text") {
        bool handled = false;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr(
            "F1=split_horizontal\nF2=split_vertical\nF3=close_pane\nF4=next_pane\nF5=previous_pane"), &input.keys), CLEARTTY_OK);
        for (uint32_t key = 0x70u; key <= 0x74u; ++key) {
            check_equal(cleartty_input_key(&input, key, 0u, &handled), CLEARTTY_OK); check_true(handled);
        }
        check_equal(probe.horizontal_splits, (size_t)1u); check_equal(probe.vertical_splits, (size_t)1u);
        check_equal(probe.closed_panes, (size_t)1u); check_equal(probe.next_panes, (size_t)1u);
        check_equal(probe.previous_panes, (size_t)1u); check_equal(probe.length, (size_t)0u);
        input.host.split = NULL; input.host.close_pane = NULL; input.host.cycle_pane = NULL;
        for (uint32_t key = 0x70u; key <= 0x74u; ++key) {
            check_equal(cleartty_input_key(&input, key, 0u, &handled), CLEARTTY_OK); check_false(handled);
        }
    }
    it("propagates split errors while the IME and modal gates exclude pane commands") {
        bool handled = false;
        cleartty_action_modal_gate gate = {.active = true};
        cleartty_action_interceptor_hook hook = {&gate, cleartty_action_modal_before, NULL, NULL};
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("F1=split_vertical"), &input.keys), CLEARTTY_OK);
        probe.status = CLEARTTY_CAPACITY_EXCEEDED;
        check_equal(cleartty_input_key(&input, 0x70u, 0u, &handled), CLEARTTY_CAPACITY_EXCEEDED);
        input.composing = true;
        check_equal(cleartty_input_key(&input, 0x70u, 0u, &handled), CLEARTTY_OK); check_false(handled);
        input.composing = false;
        check_equal(cleartty_action_chain_add(&input.actions, hook), CLEARTTY_OK);
        check_equal(cleartty_input_key(&input, 0x70u, 0u, &handled), CLEARTTY_OK); check_true(handled);
        check_equal(probe.vertical_splits, (size_t)1u);
    }
    it("dispatches tab commands and direction without terminal bytes") {
        bool handled = false;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr(
            "F5=new_tab\nF6=close_tab\nF7=next_tab\nF8=previous_tab"), &input.keys), CLEARTTY_OK);
        check_equal(cleartty_input_key(&input, 0x74u, 0u, &handled), CLEARTTY_OK); check_true(handled);
        check_equal(cleartty_input_key(&input, 0x75u, 0u, &handled), CLEARTTY_OK); check_true(handled);
        check_equal(cleartty_input_key(&input, 0x76u, 0u, &handled), CLEARTTY_OK); check_true(handled);
        check_equal(cleartty_input_key(&input, 0x77u, 0u, &handled), CLEARTTY_OK); check_true(handled);
        check_equal(probe.new_tabs, (size_t)1u); check_equal(probe.closed_tabs, (size_t)1u);
        check_equal(probe.next_tabs, (size_t)1u); check_equal(probe.previous_tabs, (size_t)1u);
        check_equal(probe.length, (size_t)0u);
        input.host.new_tab = NULL; input.host.close_tab = NULL; input.host.cycle_tab = NULL;
        check_equal(cleartty_input_key(&input, 0x74u, 0u, &handled), CLEARTTY_OK); check_false(handled);
        check_equal(cleartty_input_key(&input, 0x75u, 0u, &handled), CLEARTTY_OK); check_false(handled);
        check_equal(cleartty_input_key(&input, 0x76u, 0u, &handled), CLEARTTY_OK); check_false(handled);
        check_equal(cleartty_input_key(&input, 0x77u, 0u, &handled), CLEARTTY_OK); check_false(handled);
    }
    it("preserves tab host failures and leaves IME composition in control") {
        bool handled = false;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("F5=new_tab"), &input.keys), CLEARTTY_OK);
        probe.status = CLEARTTY_CAPACITY_EXCEEDED;
        check_equal(cleartty_input_key(&input, 0x74u, 0u, &handled), CLEARTTY_CAPACITY_EXCEEDED);
        input.composing = true;
        check_equal(cleartty_input_key(&input, 0x74u, 0u, &handled), CLEARTTY_OK); check_false(handled);
        check_equal(probe.new_tabs, (size_t)1u);
    }
    it("dispatches palette bindings without terminal text and permits an absent host") {
        bool handled = false;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("F4=command_palette"), &input.keys), CLEARTTY_OK);
        check_equal(cleartty_input_key(&input, 0x73u, 0u, &handled), CLEARTTY_OK);
        check_true(handled); check_equal(probe.palettes, (size_t)1u);
        check_equal(probe.length, (size_t)0u);
        input.host.command_palette = NULL;
        check_equal(cleartty_input_key(&input, 0x73u, 0u, &handled), CLEARTTY_OK);
        check_false(handled);
    }
    it("preserves palette host errors and bypasses its binding during IME composition") {
        bool handled = false;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("F4=command_palette"), &input.keys), CLEARTTY_OK);
        probe.status = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(cleartty_input_key(&input, 0x73u, 0u, &handled), CLEARTTY_DEPENDENCY_ERROR);
        check_false(handled);
        input.composing = true;
        check_equal(cleartty_input_key(&input, 0x73u, 0u, &handled), CLEARTTY_OK);
        check_equal(probe.palettes, (size_t)1u);
    }
    it("dispatches search bindings to an optional host without forwarding text") {
        bool handled = false;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("F3=search"), &input.keys), CLEARTTY_OK);
        check_equal(cleartty_input_key(&input, 0x72u, 0u, &handled), CLEARTTY_OK);
        check_true(handled); check_equal(probe.searches, (size_t)1u);
        check_equal(probe.length, (size_t)0u);
        input.host.search = NULL;
        check_equal(cleartty_input_key(&input, 0x72u, 0u, &handled), CLEARTTY_OK);
        check_false(handled);
    }
    it("preserves search host failures and bypasses the binding during IME composition") {
        bool handled = false;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("F3=search"), &input.keys), CLEARTTY_OK);
        probe.status = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(cleartty_input_key(&input, 0x72u, 0u, &handled), CLEARTTY_DEPENDENCY_ERROR);
        check_false(handled); check_equal(probe.searches, (size_t)1u);
        input.composing = true;
        check_equal(cleartty_input_key(&input, 0x72u, 0u, &handled), CLEARTTY_OK);
        check_false(handled); check_equal(probe.searches, (size_t)1u);
    }
    it("encodes SGR mouse presses releases motion wheel and modifiers") {
        cleartty_vt_input_modes modes = {0};
        cleartty_mouse_event event = {7u, 19u, CLEARTTY_MOD_SHIFT | CLEARTTY_MOD_ALT | CLEARTTY_MOD_CONTROL,
            CLEARTTY_MOUSE_PRESS, 2u};
        cleartty_mouse_sequence packet;
        modes.mouse_tracking = CLEARTTY_MOUSE_ANY; modes.mouse_sgr = true;
        check_true(cleartty_input_mouse(&modes, &event, &packet));
        check_equal(packet.bytes, "\x1b[<30;20;8M");
        check_equal(packet.length, strlen(packet.bytes));
        event.kind = CLEARTTY_MOUSE_RELEASE;
        check_true(cleartty_input_mouse(&modes, &event, &packet));
        check_equal(packet.bytes, "\x1b[<30;20;8m");
        event.kind = CLEARTTY_MOUSE_MOVE;
        check_true(cleartty_input_mouse(&modes, &event, &packet));
        check_equal(packet.bytes, "\x1b[<62;20;8M");
        event.kind = CLEARTTY_MOUSE_WHEEL; event.button = 0u;
        check_true(cleartty_input_mouse(&modes, &event, &packet));
        check_equal(packet.bytes, "\x1b[<92;20;8M");
        event.button = 3u;
        check_true(cleartty_input_mouse(&modes, &event, &packet));
        check_equal(packet.bytes, "\x1b[<95;20;8M");
        event.row = event.col = 4095u;
        check_true(cleartty_input_mouse(&modes, &event, &packet));
        check_equal(packet.bytes, "\x1b[<95;4096;4096M");
    }
    it("filters mouse events by the negotiated tracking mode") {
        cleartty_vt_input_modes modes = {0};
        cleartty_mouse_event event = {0u, 0u, CLEARTTY_MOD_CONTROL, CLEARTTY_MOUSE_PRESS, 1u};
        cleartty_mouse_sequence packet;
        modes.mouse_tracking = CLEARTTY_MOUSE_X10;
        check_true(cleartty_input_mouse(&modes, &event, &packet));
        check_equal(packet.bytes, "\x1b[M!!!");
        event.kind = CLEARTTY_MOUSE_RELEASE;
        check_false(cleartty_input_mouse(&modes, &event, &packet));
        modes.mouse_tracking = CLEARTTY_MOUSE_NORMAL;
        check_true(cleartty_input_mouse(&modes, &event, &packet));
        check_equal(packet.bytes, "\x1b[M3!!");
        event.kind = CLEARTTY_MOUSE_MOVE;
        check_false(cleartty_input_mouse(&modes, &event, &packet));
        modes.mouse_tracking = CLEARTTY_MOUSE_BUTTON;
        check_true(cleartty_input_mouse(&modes, &event, &packet));
        check_equal(packet.bytes, "\x1b[MQ!!");
        event.button = 3u;
        check_false(cleartty_input_mouse(&modes, &event, &packet));
        modes.mouse_tracking = CLEARTTY_MOUSE_ANY;
        check_true(cleartty_input_mouse(&modes, &event, &packet));
        check_equal(packet.bytes, "\x1b[MS!!");
    }
    it("encodes mouse coordinate boundaries without truncation and prefers SGR") {
        cleartty_vt_input_modes modes = {0};
        cleartty_mouse_event event = {222u, 222u, 0u, CLEARTTY_MOUSE_PRESS, 0u};
        cleartty_mouse_sequence packet;
        modes.mouse_tracking = CLEARTTY_MOUSE_NORMAL;
        check_true(cleartty_input_mouse(&modes, &event, &packet));
        check_equal(packet.length, (size_t)6u);
        check_equal((unsigned char)packet.bytes[4], (unsigned char)255u);
        event.col = 223u;
        check_false(cleartty_input_mouse(&modes, &event, &packet));
        modes.mouse_utf8 = true;
        check_true(cleartty_input_mouse(&modes, &event, &packet));
        check_equal(packet.bytes, "\x1b[M \xc4\x80\xc3\xbf");
        event.col = event.row = 2014u;
        check_true(cleartty_input_mouse(&modes, &event, &packet));
        check_equal(packet.bytes, "\x1b[M \xdf\xbf\xdf\xbf");
        event.col = 2015u;
        check_false(cleartty_input_mouse(&modes, &event, &packet));
        modes.mouse_sgr = true;
        check_true(cleartty_input_mouse(&modes, &event, &packet));
        check_equal(packet.bytes, "\x1b[<0;2016;2015M");
    }
    it("leaves mouse packet output intact for invalid or disabled reports") {
        cleartty_vt_input_modes modes = {0};
        cleartty_mouse_event event = {0u, 0u, 0u, CLEARTTY_MOUSE_PRESS, 0u};
        cleartty_mouse_sequence packet = {{'x', '\0'}, 1u};
        check_false(cleartty_input_mouse(&modes, &event, &packet));
        check_false(cleartty_input_mouse(NULL, &event, &packet));
        modes.mouse_tracking = CLEARTTY_MOUSE_ANY; modes.mouse_sgr = true;
        event.col = UINT32_MAX;
        check_false(cleartty_input_mouse(&modes, &event, &packet));
        event.col = 0u; event.button = 3u;
        check_false(cleartty_input_mouse(&modes, &event, &packet));
        event.button = 0u; event.mods = CLEARTTY_MOD_SUPER;
        check_false(cleartty_input_mouse(&modes, &event, &packet));
        check_equal(packet.bytes, "x"); check_equal(packet.length, (size_t)1u);
    }
    it("dispatches configured chords and leaves ordinary Ctrl+C to the shell") {
        bool handled = true;
        check_equal(cleartty_input_key(&input, 'C', CLEARTTY_MOD_CONTROL, &handled), CLEARTTY_OK);
        check_false(handled);
        check_equal(cleartty_input_key(&input, 'C', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT, &handled), CLEARTTY_OK);
        check_true(handled);
        check_equal(probe.copies, (size_t)1u);
        check_equal(cleartty_input_key(&input, 'V', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT, &handled), CLEARTTY_OK);
        check_equal(probe.pastes, (size_t)1u);
        input.composing = true;
        check_equal(cleartty_input_key(&input, 'C', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT, &handled), CLEARTTY_OK);
        check_false(handled);
        check_equal(probe.copies, (size_t)1u);
    }
    it("routes configured line-scroll actions through the same interceptor host") {
        bool handled = false;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr(
            "Alt+Up=scroll_line_up\nAlt+Down=scroll_line_down"), &input.keys), CLEARTTY_OK);
        check_equal(cleartty_input_key(&input, 0x26u, CLEARTTY_MOD_ALT, &handled), CLEARTTY_OK);
        check_true(handled);
        check_equal(probe.scroll_rows, INT64_C(1));
        check_equal(cleartty_input_key(&input, 0x28u, CLEARTTY_MOD_ALT, &handled), CLEARTTY_OK);
        check_equal(probe.scroll_rows, INT64_C(0));
        probe.status = CLEARTTY_INVALID_STATE;
        check_equal(cleartty_input_key(&input, 0x26u, CLEARTTY_MOD_ALT, &handled), CLEARTTY_INVALID_STATE);
        check_equal(probe.scroll_rows, INT64_C(0));
    }
    it("routes reload chords once and preserves host errors and IME gating") {
        bool handled = false;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("Ctrl+Shift+R=reload_config"), &input.keys), CLEARTTY_OK);
        check_equal(cleartty_input_key(&input, 'R', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT, &handled), CLEARTTY_OK);
        check_true(handled);
        check_equal(probe.reloads, (size_t)1u);
        input.composing = true;
        check_equal(cleartty_input_key(&input, 'R', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT, &handled), CLEARTTY_OK);
        check_false(handled);
        check_equal(probe.reloads, (size_t)1u);
        input.composing = false;
        probe.status = CLEARTTY_INVALID_DATA;
        check_equal(cleartty_input_key(&input, 'R', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT, &handled), CLEARTTY_INVALID_DATA);
        check_false(handled);
        check_equal(probe.reloads, (size_t)2u);
    }

    it("leaves reload unhandled when a host does not implement it") {
        bool handled = true;
        input.host.reload_config = NULL;
        check_equal(cleartty_input_action(&input, CLEARTTY_ACTION_RELOAD_CONFIG,
            vstr_from_cstr(""), &handled), CLEARTTY_OK);
        check_false(handled);
        check_equal(probe.reloads, (size_t)0u);
    }

    it("applies modal reload and search interception before the host callbacks") {
        cleartty_action_modal_gate gate = {true, cleartty_action_mask(CLEARTTY_ACTION_COPY), 0u};
        const cleartty_action_interceptor_hook hook = {&gate, cleartty_action_modal_before, NULL, NULL};
        bool handled = false;
        check_equal(cleartty_action_chain_add(&input.actions, hook), CLEARTTY_OK);
        check_equal(cleartty_input_action(&input, CLEARTTY_ACTION_RELOAD_CONFIG,
            vstr_from_cstr(""), &handled), CLEARTTY_OK);
        check_true(handled);
        check_equal(probe.reloads, (size_t)0u);
        check_equal(gate.consumed_count, (size_t)1u);
        check_equal(cleartty_input_action(&input, CLEARTTY_ACTION_SEARCH,
            vstr_from_cstr(""), &handled), CLEARTTY_OK);
        check_true(handled); check_equal(probe.searches, (size_t)0u);
        check_equal(gate.consumed_count, (size_t)2u);
        check_equal(cleartty_input_action(&input, CLEARTTY_ACTION_COMMAND_PALETTE,
            vstr_from_cstr(""), &handled), CLEARTTY_OK);
        check_equal(probe.palettes, (size_t)0u);
        check_equal(gate.consumed_count, (size_t)3u);
    }

    it("uses the same modal interceptor for text and clipboard actions") {
        cleartty_action_modal_gate gate = {true, cleartty_action_mask(CLEARTTY_ACTION_COPY), 0u};
        const cleartty_action_interceptor_hook hook = {&gate, cleartty_action_modal_before, NULL, NULL};
        bool handled = false;
        check_equal(cleartty_action_chain_add(&input.actions, hook), CLEARTTY_OK);
        check_equal(cleartty_input_utf16(&input, 'x'), CLEARTTY_OK);
        check_equal(probe.length, (size_t)0u);
        check_equal(cleartty_input_action(&input, CLEARTTY_ACTION_PASTE, vstr_from_buf(NULL, 0u), &handled), CLEARTTY_OK);
        check_true(handled);
        check_equal(probe.pastes, (size_t)0u);
        check_equal(gate.consumed_count, (size_t)2u);
    }
    it("retains a surrogate on capacity failure and retries one complete scalar") {
        check_equal(cleartty_input_utf16(&input, 0xd83du), CLEARTTY_OK);
        check_equal(probe.length, (size_t)0u);
        probe.status = CLEARTTY_CAPACITY_EXCEEDED;
        check_equal(cleartty_input_utf16(&input, 0xde00u), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(input.high_surrogate, (uint16_t)0xd83du);
        probe.status = CLEARTTY_OK;
        check_equal(cleartty_input_utf16(&input, 0xde00u), CLEARTTY_OK);
        check_equal(probe.length, (size_t)4u);
        check_equal(memcmp(probe.bytes, "\xf0\x9f\x98\x80", 4u), 0);
        check_equal(input.high_surrogate, (uint16_t)0u);
    }
    it("preserves the host error and caller response on rejected text") {
        bool handled = true;
        probe.status = CLEARTTY_CAPACITY_EXCEEDED;
        check_equal(cleartty_input_action(&input, CLEARTTY_ACTION_TEXT,
            vstr_from_cstr("payload"), &handled), CLEARTTY_CAPACITY_EXCEEDED);
        check_true(handled);
        check_equal(probe.length, (size_t)0u);
    }
    it("rejects unpaired surrogates and cancels pending input on focus loss") {
        check_equal(cleartty_input_utf16(&input, 0xd800u), CLEARTTY_OK);
        check_equal(cleartty_input_utf16(&input, 'A'), CLEARTTY_INVALID_DATA);
        check_equal(probe.length, (size_t)0u);
        check_equal(cleartty_input_utf16(&input, 0xdc00u), CLEARTTY_INVALID_DATA);
        check_equal(probe.length, (size_t)0u);
        check_equal(cleartty_input_utf16(&input, 0xd800u), CLEARTTY_OK);
        input.composing = true;
        cleartty_input_cancel(&input);
        check_false(input.composing);
        check_equal(input.high_surrogate, (uint16_t)0u);
    }
    it("parses a complete replacement table and preserves it on errors") {
        cleartty_keybind_table table = input.keys;
        cleartty_action action = CLEARTTY_ACTION_NONE;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr(
            "# user bindings\nShift+Insert=paste\r\nCtrl+F12 = copy\nAlt+X=none\n"), &table), CLEARTTY_OK);
        check_true(cleartty_keybind_table_lookup(&table, 0x2du, CLEARTTY_MOD_SHIFT, &action));
        check_equal(action, CLEARTTY_ACTION_PASTE);
        check_true(cleartty_keybind_table_lookup(&table, 0x7bu, CLEARTTY_MOD_CONTROL, &action));
        check_equal(action, CLEARTTY_ACTION_COPY);
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("Ctrl+X=copy\nCtrl+X=paste"), &table), CLEARTTY_INVALID_DATA);
        check_equal(table.count, (size_t)3u);
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("Ctrl+Ctrl+X=copy"), &table), CLEARTTY_INVALID_DATA);
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("Ctrl+=copy"), &table), CLEARTTY_INVALID_DATA);
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("F13=copy"), &table), CLEARTTY_INVALID_DATA);
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("Ctrl+C=reset_terminal"), &table), CLEARTTY_INVALID_DATA);
        check_equal(table.count, (size_t)3u);
    }
    it("enforces key source and entry limits without replacing the current table") {
        static char oversized[CLEARTTY_INPUT_MAX_KEY_SOURCE_BYTES + 1u];
        char entries[65u * 7u];
        cleartty_keybind_table table = input.keys;
        size_t index;
        for (index = 0u; index < 65u; ++index) memcpy(entries + index * 7u, "X=copy\n", 7u);
        check_equal(cleartty_input_parse_keys(vstr_from_buf(entries, sizeof(entries)), &table),
                    CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(table.count, (size_t)2u);
        check_equal(cleartty_input_parse_keys(vstr_from_buf(oversized, sizeof(oversized)), &table),
                    CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(table.count, (size_t)2u);
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("\xef\xbb\xbf" "Ctrl+C=copy"), &table), CLEARTTY_OK);
        check_equal(table.count, (size_t)1u);
    }
    it("encodes normal and application navigation without changing editing keys") {
        static const struct { uint32_t key; const char *normal, *application; } cases[] = {
            {0x26u, "\x1b[A", "\x1bOA"}, {0x28u, "\x1b[B", "\x1bOB"},
            {0x27u, "\x1b[C", "\x1bOC"}, {0x25u, "\x1b[D", "\x1bOD"},
            {0x24u, "\x1b[H", "\x1bOH"}, {0x23u, "\x1b[F", "\x1bOF"},
            {0x2du, "\x1b[2~", "\x1b[2~"}, {0x2eu, "\x1b[3~", "\x1b[3~"},
            {0x21u, "\x1b[5~", "\x1b[5~"}, {0x22u, "\x1b[6~", "\x1b[6~"}
        };
        size_t index;
        vstr sequence = vstr_from_cstr("unchanged");
        for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index) {
            check_true(cleartty_input_navigation(cases[index].key, false, &sequence));
            check_equal(sequence.len, strlen(cases[index].normal));
            check_equal(sequence.data, cases[index].normal, sequence.len);
            check_true(cleartty_input_navigation(cases[index].key, true, &sequence));
            check_equal(sequence.len, strlen(cases[index].application));
            check_equal(sequence.data, cases[index].application, sequence.len);
        }
        sequence = vstr_from_cstr("unchanged");
        check_false(cleartty_input_navigation('A', true, &sequence));
        check_equal(sequence.data, "unchanged");
        check_false(cleartty_input_navigation(0x26u, true, NULL));
    }

    it("encodes all unmodified function keys independently of cursor mode") {
        static const char *const expected[] = {
            "\x1bOP", "\x1bOQ", "\x1bOR", "\x1bOS", "\x1b[15~", "\x1b[17~",
            "\x1b[18~", "\x1b[19~", "\x1b[20~", "\x1b[21~", "\x1b[23~", "\x1b[24~"
        };
        unsigned index, mode;
        for (mode = 0u; mode < 2u; ++mode) {
            for (index = 0u; index < 12u; ++index) {
                cleartty_key_sequence sequence;
                check_true(cleartty_input_special(0x70u + index, 0u, mode != 0u, &sequence));
                check_equal(sequence.bytes, expected[index]);
                check_equal(sequence.length, strlen(expected[index]));
            }
        }
    }

    it("encodes all Shift Alt Control combinations for cursor and function key families") {
        static const struct { uint32_t mods; const char *up, *f1, *f5; } cases[] = {
            {CLEARTTY_MOD_SHIFT, "\x1b[1;2A", "\x1b[1;2P", "\x1b[15;2~"},
            {CLEARTTY_MOD_ALT, "\x1b[1;3A", "\x1b[1;3P", "\x1b[15;3~"},
            {CLEARTTY_MOD_SHIFT | CLEARTTY_MOD_ALT, "\x1b[1;4A", "\x1b[1;4P", "\x1b[15;4~"},
            {CLEARTTY_MOD_CONTROL, "\x1b[1;5A", "\x1b[1;5P", "\x1b[15;5~"},
            {CLEARTTY_MOD_SHIFT | CLEARTTY_MOD_CONTROL, "\x1b[1;6A", "\x1b[1;6P", "\x1b[15;6~"},
            {CLEARTTY_MOD_ALT | CLEARTTY_MOD_CONTROL, "\x1b[1;7A", "\x1b[1;7P", "\x1b[15;7~"},
            {CLEARTTY_MOD_SHIFT | CLEARTTY_MOD_ALT | CLEARTTY_MOD_CONTROL, "\x1b[1;8A", "\x1b[1;8P", "\x1b[15;8~"}
        };
        size_t index;
        unsigned mode;
        for (mode = 0u; mode < 2u; ++mode) {
            for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index) {
                cleartty_key_sequence sequence;
                check_true(cleartty_input_special(0x26u, cases[index].mods, mode != 0u, &sequence));
                check_equal(sequence.bytes, cases[index].up);
                check_equal(sequence.length, strlen(cases[index].up));
                check_true(cleartty_input_special(0x70u, cases[index].mods, mode != 0u, &sequence));
                check_equal(sequence.bytes, cases[index].f1);
                check_true(cleartty_input_special(0x74u, cases[index].mods, mode != 0u, &sequence));
                check_equal(sequence.bytes, cases[index].f5);
                check_equal(sequence.length, strlen(cases[index].f5));
            }
        }
    }

    it("keeps navigation mappings compatible and modifies editing keys and the longest F key") {
        static const struct { uint32_t key; const char *modified; } cases[] = {
            {0x28u, "\x1b[1;5B"}, {0x27u, "\x1b[1;5C"}, {0x25u, "\x1b[1;5D"},
            {0x24u, "\x1b[1;5H"}, {0x23u, "\x1b[1;5F"},
            {0x2du, "\x1b[2;5~"}, {0x2eu, "\x1b[3;5~"},
            {0x21u, "\x1b[5;5~"}, {0x22u, "\x1b[6;5~"}
        };
        size_t index;
        cleartty_key_sequence sequence;
        for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index) {
            vstr legacy;
            check_true(cleartty_input_navigation(cases[index].key, true, &legacy));
            check_true(cleartty_input_special(cases[index].key, 0u, true, &sequence));
            check_equal(sequence.length, legacy.len);
            check_equal(sequence.bytes, legacy.data, legacy.len);
            check_true(cleartty_input_special(cases[index].key, CLEARTTY_MOD_CONTROL, true, &sequence));
            check_equal(sequence.bytes, cases[index].modified);
        }
        check_true(cleartty_input_special(0x7bu, CLEARTTY_MOD_SHIFT | CLEARTTY_MOD_ALT | CLEARTTY_MOD_CONTROL, false, &sequence));
        check_equal(sequence.bytes, "\x1b[24;8~");
        check_equal(sequence.length, (size_t)7u);
        check_equal(sequence.bytes[7], '\0');
    }

    it("encodes Shift Tab and leaves ordinary text and system combinations untouched") {
        cleartty_key_sequence sequence = {"saved", 5u};
        check_false(cleartty_input_special('A', 0u, false, &sequence));
        check_false(cleartty_input_special(0x26u, CLEARTTY_MOD_SUPER, false, &sequence));
        check_false(cleartty_input_special(0x26u, UINT32_C(0x80000000), false, &sequence));
        check_false(cleartty_input_special(9u, 0u, false, &sequence));
        check_false(cleartty_input_special(9u, CLEARTTY_MOD_CONTROL, false, &sequence));
        check_false(cleartty_input_special(0x26u, 0u, false, NULL));
        check_equal(sequence.bytes, "saved");
        check_equal(sequence.length, (size_t)5u);
        check_true(cleartty_input_special(9u, CLEARTTY_MOD_SHIFT, false, &sequence));
        check_equal(sequence.bytes, "\x1b[Z");
        check_equal(sequence.length, (size_t)3u);
    }

    it("copies owned key packets through synchronous text dispatch and keeps user chords first") {
        bool handled;
        cleartty_key_sequence sequence;
        check_equal(cleartty_input_parse_keys(vstr_from_cstr("Ctrl+Up=none\nF1=copy"), &input.keys), CLEARTTY_OK);
        check_equal(cleartty_input_key(&input, 0x26u, CLEARTTY_MOD_CONTROL, &handled), CLEARTTY_OK);
        check_true(handled);
        check_equal(probe.length, (size_t)0u);
        check_equal(cleartty_input_key(&input, 0x70u, 0u, &handled), CLEARTTY_OK);
        check_true(handled);
        check_equal(probe.copies, (size_t)1u);
        check_true(cleartty_input_special(0x26u, CLEARTTY_MOD_CONTROL, false, &sequence));
        check_equal(cleartty_input_action(&input, CLEARTTY_ACTION_TEXT,
            vstr_from_buf(sequence.bytes, sequence.length), &handled), CLEARTTY_OK);
        memset(sequence.bytes, '?', sizeof(sequence.bytes));
        check_equal(probe.length, (size_t)6u);
        check_equal(probe.bytes, "\x1b[1;5A", probe.length);
    }

    it("encodes every physical keypad navigation alias in application mode") {
        static const struct { uint32_t key, scan; const char *sequence; } cases[] = {
            {0x2du, 0x52u, "\x1bOp"}, {0x23u, 0x4fu, "\x1bOq"}, {0x28u, 0x50u, "\x1bOr"},
            {0x22u, 0x51u, "\x1bOs"}, {0x25u, 0x4bu, "\x1bOt"}, {0x0cu, 0x4cu, "\x1bOu"},
            {0x27u, 0x4du, "\x1bOv"}, {0x24u, 0x47u, "\x1bOw"}, {0x26u, 0x48u, "\x1bOx"},
            {0x21u, 0x49u, "\x1bOy"}, {0x2eu, 0x53u, "\x1bOn"}
        };
        size_t index;
        for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index) {
            cleartty_key_sequence sequence;
            check_true(cleartty_input_keypad(cases[index].key, cases[index].scan, false, true, false, &sequence));
            check_equal(sequence.bytes, cases[index].sequence);
            check_equal(sequence.length, (size_t)3u);
            /* A keypad-navigation VK is already translated by Windows; the
             * host's toggle snapshot does not turn it into a numeric VK. */
            check_true(cleartty_input_keypad(cases[index].key, cases[index].scan, false, true, true, &sequence));
            check_equal(sequence.bytes, cases[index].sequence);
            check_false(cleartty_input_keypad(cases[index].key, cases[index].scan, true, true, false, &sequence));
            check_false(cleartty_input_keypad(cases[index].key, 0u, false, true, false, &sequence));
            check_false(cleartty_input_keypad(cases[index].key, cases[index].scan, false, false, false, &sequence));
        }
    }

    it("encodes application keypad operators and distinguishes keypad Enter from main Enter") {
        static const struct { uint32_t key; const char *sequence; } cases[] = {
            {0x6au, "\x1bOj"}, {0x6bu, "\x1bOk"}, {0x6cu, "\x1bOl"},
            {0x6du, "\x1bOm"}, {0x6fu, "\x1bOo"}
        };
        size_t index;
        cleartty_key_sequence sequence;
        for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index) {
            check_true(cleartty_input_keypad(cases[index].key, 0u, true, true, false, &sequence));
            check_equal(sequence.bytes, cases[index].sequence);
            check_false(cleartty_input_keypad(cases[index].key, 0u, true, true, true, &sequence));
            check_false(cleartty_input_keypad(cases[index].key, 0u, true, false, false, &sequence));
        }
        check_true(cleartty_input_keypad(13u, 0x1cu, true, true, false, &sequence));
        check_equal(sequence.bytes, "\x1bOM");
        check_false(cleartty_input_keypad(13u, 0x1cu, false, true, false, &sequence));
        check_false(cleartty_input_keypad(13u, 0u, true, true, false, &sequence));
        check_false(cleartty_input_keypad(13u, 0x1cu, true, true, true, &sequence));
    }

    it("leaves native numeric input and invalid keypad packets untouched") {
        uint32_t key;
        cleartty_key_sequence sequence = {"saved", 5u};
        for (key = 0x60u; key <= 0x69u; ++key) {
            check_false(cleartty_input_keypad(key, 0x52u, false, true, true, &sequence));
            check_false(cleartty_input_keypad(key, 0x52u, false, true, false, &sequence));
        }
        check_false(cleartty_input_keypad(0x6eu, 0x53u, false, true, true, &sequence));
        check_false(cleartty_input_keypad('8', 0x09u, false, true, false, &sequence));
        check_false(cleartty_input_keypad(0x26u, 0x148u, false, true, false, &sequence));
        check_false(cleartty_input_keypad(0x26u, 0x48u, false, true, false, NULL));
        check_equal(sequence.bytes, "saved");
        check_equal(sequence.length, (size_t)5u);
    }

    it("normalizes paste line endings while preserving IME result text") {
        const uint16_t units[] = {'A', '\r', '\n', '\n', '\n', 'B', '\r', 'C',
                                  0xd83du, 0xde00u};
        const char *expected = "A\r\r\rB\rC\xf0\x9f\x98\x80";
        check_equal(cleartty_input_text16(cleartty_heap_allocator(),units, sizeof(units) / sizeof(units[0]),
                                      true, &converted), CLEARTTY_OK);
        check_equal(converted.bytes.len, strlen(expected));
        check_equal(converted.bytes.data, expected);
        cleartty_owned_bytes_destroy(&converted);
        check_equal(cleartty_input_text16(cleartty_heap_allocator(),units, sizeof(units) / sizeof(units[0]),
                                      false, &converted), CLEARTTY_OK);
        check_equal(converted.bytes.data, "A\r\n\n\nB\rC\xf0\x9f\x98\x80");
    }
    it("rejects malformed or oversized text before publishing an owned result") {
        const uint16_t invalid[] = {'A', 0xd800u};
        static uint16_t large[22000];
        size_t index;
        check_equal(cleartty_input_text16(cleartty_heap_allocator(),invalid, 2u, false, &converted), CLEARTTY_INVALID_DATA);
        check_null(converted.bytes.data);
        check_equal(cleartty_input_text16(cleartty_heap_allocator(),invalid, 65537u, false, &converted), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(converted.bytes.data);
        for (index = 0u; index < sizeof(large) / sizeof(large[0]); ++index) large[index] = 0x20acu;
        check_equal(cleartty_input_text16(cleartty_heap_allocator(),large, sizeof(large) / sizeof(large[0]),
                                      false, &converted), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(converted.bytes.data);
        check_equal(cleartty_input_text16(cleartty_heap_allocator(),NULL, 0u, true, &converted), CLEARTTY_OK);
        check_equal(converted.bytes.len, (size_t)0u);
    }
}

suite("selected UTF16 text ownership") {
    static allocation_probe memory;
    static cleartty_owned_bytes text;
    before_each() { memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}; }
    after_each() {
        cleartty_owned_bytes_destroy(&text); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates selected UTF8 storage refusal capacity=%u",capacity) {
        uint16_t units[]={0x4e2du,0xd83du,0xde00u};
        memory.fail_at=1u; memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(cleartty_input_text16(allocation_probe_allocator(&memory),units,3u,false,&text),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_null(text.bytes.data); check_equal(memory.calls,(size_t)1u); check_equal(memory.used,(size_t)0u);
    }
    }
    for (unsigned short_limit=0u;short_limit<2u;++short_limit) {
    it("admits exact Chinese supplementary UTF8 extent including NUL short=%u",short_limit) {
        uint16_t units[]={0x4e2du,0xd83du,0xde00u}; memory.limit=8u-short_limit;
        check_equal(cleartty_input_text16(allocation_probe_allocator(&memory),units,3u,false,&text),short_limit!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OK);
        if (short_limit==0u) {
            check_equal(text.bytes.data,"\xe4\xb8\xad\xf0\x9f\x98\x80"); check_equal(text.bytes.len,(size_t)7u);
            check_equal(memory.used,(size_t)8u); check_equal(text.bytes.data[7],'\0');
            units[0]='x'; check_equal((unsigned char)text.bytes.data[0],(unsigned char)0xe4u);
            check_true(text.allocator.context==&memory);
        } else check_null(text.bytes.data);
    }
    }
    it("owns the exact one-byte empty result through its copied allocator") {
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(cleartty_input_text16(allocator,NULL,0u,true,&text),CLEARTTY_OK); allocator=(stl_allocator){0};
        check_null(allocator.allocate); check_not_null(text.bytes.data); check_equal(text.bytes.len,(size_t)0u);
        check_equal(text.bytes.data[0],'\0'); check_equal(memory.used,(size_t)1u);
    }
    it("rejects missing allocator malformed input and bounds before allocation") {
        stl_allocator absent={0}; uint16_t bad[]={0xd800u,'x'};
        check_equal(cleartty_input_text16(absent,bad,2u,false,&text),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_input_text16(allocation_probe_allocator(&memory),bad,2u,false,&text),CLEARTTY_INVALID_DATA);
        check_equal(cleartty_input_text16(allocation_probe_allocator(&memory),bad,CLEARTTY_INPUT_MAX_TEXT_BYTES+1u,false,&text),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memory.calls,(size_t)0u); check_null(text.bytes.data);
    }
    it("preserves occupied output without modifying its original descriptor") {
        check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&memory),vstr_from_cstr("kept"),4u,&text),CLEARTTY_OK);
        const char *identity=text.bytes.data; uint16_t unit='N';
        check_equal(cleartty_input_text16(allocation_probe_allocator(&memory),&unit,1u,false,&text),CLEARTTY_INVALID_STATE);
        check_true(text.bytes.data==identity); check_equal(text.bytes.data,"kept"); check_equal(memory.calls,(size_t)1u);
    }
}
