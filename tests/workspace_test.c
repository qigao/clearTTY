#include <cleartty/workspace.h>
#include <cleartty/input.h>
#include <tinytest.h>
#include "workspace_data_fixture.h"
#include <core/fmt.h>
#include <string.h>
#include <zlib.h>

static gty_status config_read(void *context, vstr parent, vstr name, size_t maximum, gty_config_file *out) {
    (void)parent; (void)maximum;
    ++*(unsigned *)context;
    bool root = vstr_eq(name, vstr_from_cstr("root.ini")) != 0;
    const char *text = root ? "include=font.ini\n[surface]\nrows=24\ncols=80\n[window]\ntaskbar_progress=false\ndrop_quoting=powershell\n[notifications]\ndesktop=true\ncommand_finished=unfocused\ncommand_min_duration_ms=1234" : "[font]\nfile=Face.ttf";
    gty_config_file file = {.device = 7u, .object = root ? 1u : 2u, .object_high = UINT64_C(0xabcdef0123456789)};
    file.path = vstr_from_cstr(root ? "C:/saved/root.ini" : "C:/saved/fonts/font.ini"); file.text = vstr_from_cstr(text);
    return gty_config_file_copy(gty_heap_allocator(),&file,out);
}
static void replace_u32(gty_owned_bytes bytes, size_t offset, uint32_t value) {
    for (unsigned i = 0u; i < 4u; ++i) ((char *)bytes.bytes.data)[offset+i] = (char)(value >> (8u*i));
}
static void repair_header(gty_owned_bytes bytes, size_t length) {
    replace_u32(bytes, 12u, (uint32_t)length);
    replace_u32(bytes, 16u, (uint32_t)crc32(0u, (const Bytef *)bytes.bytes.data+24u, (uInt)(length-24u)));
}

suite("bounded versioned workspace codec") {
    static gty_workspace *saved, *decoded;
    static gty_owned_bytes bytes, copy;
    static gty_config_diagnostic diagnostic;
    static unsigned reads;
    before_each() {
        reads = 0u;
        check_equal(gty_workspace_create(gty_heap_allocator(), &saved), GTY_OK);
        check_equal(gty_workspace_grow_windows(saved, 1u), GTY_OK);
        check_equal(gty_workspace_grow_tabs(saved, 0u, 2u), GTY_OK);
        gty_workspace_window *w = &saved->windows[0];
        w->rows = 24u; w->cols = 80u; w->width = 800u; w->height = 600u; w->x = -1700; w->y = 120;
        w->maximized = true; w->active_tab = 1u;
        w->command = workspace_test_take(tstr_dup("cmd.exe /d")); w->config_path = workspace_test_take(tstr_dup("C:/saved/root.ini"));
        w->keybind_path = workspace_test_take(tstr_dup("C:/saved/selected.keys")); w->keybinds_explicit = true;
        check_not_null(w->keybind_path.bytes.data);
        check_not_null(w->command.bytes.data); check_not_null(w->config_path.bytes.data);
        check_equal(gty_config_load(gty_heap_allocator(),gty_heap_allocator(),vstr_from_cstr("root.ini"), 17, config_read, &reads, &w->config, &w->source, &diagnostic), GTY_OK);
        const gty_keybind keys[] = {{'N', GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_NEW_TAB_PROFILE},
            {'C', GTY_MOD_CONTROL, GTY_ACTION_COPY}, {'X', GTY_MOD_CONTROL, GTY_ACTION_NONE}};
        check_equal(gty_keybind_table_init(&w->keys, keys, sizeof(keys)/sizeof(keys[0])), GTY_OK);
        for (unsigned i = 0u; i < 2u; ++i) {
            gty_workspace_tab *t = &w->tabs[i];
            t->command = workspace_test_take(tstr_dup("cmd.exe /d")); t->directory = workspace_test_take(tstr_dup("C:/saved/work"));
            t->name = workspace_test_take(tstr_dup(i == 0u ? "\xe5\xbc\x80\xe5\x8f\x91" : "custom tab"));
            check_not_null(t->command.bytes.data); check_not_null(t->directory.bytes.data); check_not_null(t->name.bytes.data);
            unsigned pane = i == 0u ? 0u : 1u;
            t->focused_pane = pane; check_equal(gty_split_init(&t->split, (uint8_t)pane), GTY_OK);
            t->panes[pane].present = true; t->panes[pane].rows = 24u; t->panes[pane].cols = 80u;
            t->panes[pane].directory = workspace_test_take(tstr_format("C:/saved/pane-{}",pane)); check_not_null(t->panes[pane].directory.bytes.data);
            t->panes[pane].transcript = workspace_test_take(tstr_dup("saved-marker  \n\xe4\xb8\xad" "e\xcc\x81\xf0\x9f\x98\x80\n"));
            check_not_null(t->panes[pane].transcript.bytes.data);
        }
        gty_workspace_tab *first = &w->tabs[0];
        check_equal(gty_split_add(&first->split, 0u, 2u, true), GTY_OK);
        check_equal(gty_split_set_ratio(&first->split, 0u, 3000u), GTY_OK);
        first->focused_pane = 2u; first->zoomed = true;
        first->panes[2].present = true; first->panes[2].rows = 24u; first->panes[2].cols = 55u;
        first->panes[2].directory = workspace_test_take(tstr_dup("D:/work \xe4\xb8\xad")); check_not_null(first->panes[2].directory.bytes.data);
    }
    after_each() {
        gty_workspace_destroy(saved); saved = NULL; gty_workspace_destroy(decoded); decoded = NULL;
        gty_owned_bytes_destroy(&bytes); bytes=(gty_owned_bytes){0}; gty_owned_bytes_destroy(&copy); copy=(gty_owned_bytes){0};
        gty_config_diagnostic_destroy(&diagnostic);
    }
    it("roundtrips sparse pane topology focus zoom names keys launch and independent config text") {
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_OK);
        check_equal(memcmp(bytes.bytes.data, "CTTYSESS", 8u), 0);
        check_equal(gty_workspace_decode(gty_heap_allocator(), bytes.bytes, &decoded), GTY_OK);
        check_equal(reads, 2u);
        check_equal(gty_workspace_encode(gty_heap_allocator(),decoded, &copy), GTY_OK);
        check_equal(copy.bytes.len, bytes.bytes.len); check_equal(memcmp(copy.bytes.data, bytes.bytes.data, bytes.bytes.len), 0);
        gty_workspace_destroy(saved); saved = NULL;
        gty_workspace_window *w = &decoded->windows[0];
        check_equal(w->x, -1700); check_equal(w->y, 120); check_true(w->maximized);
        check_equal(w->active_tab, UINT32_C(1)); check_equal(w->config.generation, 17);
        check_false(w->config.window.taskbar_progress);
        check_true(w->config.notifications.desktop); check_equal(w->config.notifications.command_min_duration_ms,1234);
        check_true(vstr_eq(w->config.window.drop_quoting,vstr_from_cstr("powershell"))!=0);
        check_true(vstr_eq(w->config.notifications.command_finished,vstr_from_cstr("unfocused"))!=0);
        check_true(w->keybinds_explicit); check_equal(w->keybind_path.bytes.data, "C:/saved/selected.keys");
        check_equal(strcmp(gty_config_font_origin(w->source), "C:/saved/fonts/font.ini"), 0);
        check_true(vstr_eq(w->config.font.file, vstr_from_cstr("Face.ttf")));
        check_equal(w->tabs[0].focused_pane, UINT32_C(2)); check_true(w->tabs[0].zoomed);
        check_equal(w->tabs[0].split.nodes[0].ratio, (uint16_t)3000u);
        check_true(w->tabs[0].panes[2].present); check_false(w->tabs[0].panes[1].present);
        check_equal(strcmp(w->tabs[1].name.bytes.data, "custom tab"), 0);
        check_equal(strcmp(w->tabs[1].directory.bytes.data, "C:/saved/work"), 0);
        check_equal(w->tabs[0].panes[0].directory.bytes.data,"C:/saved/pane-0");
        check_equal(w->tabs[0].panes[2].directory.bytes.data,"D:/work \xe4\xb8\xad");
        check_equal(strcmp(w->tabs[1].panes[1].transcript.bytes.data, "saved-marker  \n\xe4\xb8\xad" "e\xcc\x81\xf0\x9f\x98\x80\n"), 0);
        gty_action action;
        check_true(gty_keybind_table_lookup(&w->keys, 'N', GTY_MOD_CONTROL | GTY_MOD_SHIFT, &action));
        check_equal(action, GTY_ACTION_NEW_TAB_PROFILE);
        check_true(gty_keybind_table_lookup(&w->keys, 'X', GTY_MOD_CONTROL, &action));
        check_equal(action, GTY_ACTION_NONE);
    }
    it("roundtrips explicit prefix tables without persisting transient input state") {
        check_equal(gty_input_parse_keys(vstr_from_cstr("Ctrl+B=prefix\nPrefix+C=new_tab\n"
            "Prefix+Ctrl+B=send_prefix\nPrefix+Left=focus_pane_left"), &saved->windows[0].keys), GTY_OK);
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_OK);
        check_equal(gty_workspace_decode(gty_heap_allocator(), bytes.bytes, &decoded), GTY_OK);
        check_equal(gty_workspace_encode(gty_heap_allocator(),decoded, &copy), GTY_OK);
        check_equal(bytes.bytes.len, copy.bytes.len); check_equal(memcmp(bytes.bytes.data, copy.bytes.data, bytes.bytes.len), 0);
        gty_action action;
        check_true(gty_keybind_table_lookup(&decoded->windows[0].keys, 'B', GTY_MOD_CONTROL, &action));
        check_equal(action, GTY_ACTION_KEY_PREFIX);
        check_true(gty_keybind_table_lookup(&decoded->windows[0].keys, 'B', GTY_MOD_PREFIX | GTY_MOD_CONTROL, &action));
        check_equal(action, GTY_ACTION_SEND_PREFIX);
        saved->windows[0].keys.entries[0].mods |= 32u;
        check_equal(gty_workspace_validate(saved), GTY_INVALID_DATA);
    }
    it("roundtrips all32 pane slots including the highest focus and node bits") {
        gty_workspace_tab *tab = &saved->windows[0].tabs[0]; tab->focused_pane = 31u;
        for (uint8_t p = 1u; p < GTY_SPLIT_MAX_PANES; ++p) if (p != 2u) {
            check_equal(gty_split_add(&tab->split, 0u, p, true), GTY_OK);
            tab->panes[p] = (gty_workspace_pane){.present = true, .rows = 24u, .cols = 1u};
            tab->panes[p].directory = workspace_test_take(tstr_dup("C:/pane")); check_not_null(tab->panes[p].directory.bytes.data);
        }
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_OK);
        check_equal(gty_workspace_decode(gty_heap_allocator(), bytes.bytes, &decoded), GTY_OK);
        uint32_t mask;
        check_equal(gty_split_validate(&decoded->windows[0].tabs[0].split, &mask), GTY_OK);
        check_equal(mask, UINT32_MAX); check_equal(decoded->windows[0].tabs[0].focused_pane, 31u);
        check_true(decoded->windows[0].tabs[0].panes[31].present);
    }
    it("rejects corrupt payload and unsupported or damaged header fields before publishing") {
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_OK);
        replace_u32(bytes, 8u, 1u);
        check_equal(gty_workspace_decode(gty_heap_allocator(), bytes.bytes, &decoded), GTY_INVALID_DATA); check_null(decoded);
        replace_u32(bytes, 8u, 2u);
        check_equal(gty_workspace_decode(gty_heap_allocator(), bytes.bytes, &decoded), GTY_INVALID_DATA); check_null(decoded);
        replace_u32(bytes, 8u, 3u);
        check_equal(gty_workspace_decode(gty_heap_allocator(), bytes.bytes, &decoded), GTY_INVALID_DATA); check_null(decoded);
        replace_u32(bytes, 8u, 4u);
        for (size_t i = 0u; i < 24u; ++i) {
            ((char *)bytes.bytes.data)[i] ^= 0x40;
            check_equal(gty_workspace_decode(gty_heap_allocator(), bytes.bytes, &decoded), GTY_INVALID_DATA); check_null(decoded);
            ((char *)bytes.bytes.data)[i] ^= 0x40;
        }
        ((char *)bytes.bytes.data)[bytes.bytes.len-1u] ^= 0x40;
        check_equal(gty_workspace_decode(gty_heap_allocator(), bytes.bytes, &decoded), GTY_INVALID_DATA); check_null(decoded);
    }
    it("rejects every truncated record even with a repaired enclosing length and checksum") {
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_OK);
        for (size_t length = 0u; length < bytes.bytes.len; ++length) {
            if (length >= 24u) repair_header(bytes, length);
            check_not_equal(gty_workspace_decode(gty_heap_allocator(), vstr_from_buf(bytes.bytes.data, length), &decoded), GTY_OK);
            check_null(decoded);
        }
    }
    it("rejects excessive counts and hostile string lengths with a valid checksum") {
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_OK);
        replace_u32(bytes, 24u, UINT32_MAX); repair_header(bytes, bytes.bytes.len);
        check_equal(gty_workspace_decode(gty_heap_allocator(), bytes.bytes, &decoded), GTY_INVALID_DATA); check_null(decoded);
        replace_u32(bytes, 24u, 1u);
        /* Header24 + workspace8 + nine window scalar fields36. */
        replace_u32(bytes, 68u, UINT32_MAX); repair_header(bytes, bytes.bytes.len);
        check_equal(gty_workspace_decode(gty_heap_allocator(), bytes.bytes, &decoded), GTY_INVALID_DATA); check_null(decoded);
    }
    it("validates source syntax and archived controls after checking a valid payload checksum") {
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_OK);
        size_t offset = vstr_find(bytes.bytes, vstr_from_cstr("saved-marker"));
        check_true(offset < bytes.bytes.len);
        ((char *)bytes.bytes.data)[offset] = '\x1b'; repair_header(bytes, bytes.bytes.len);
        check_equal(gty_workspace_decode(gty_heap_allocator(), bytes.bytes, &decoded), GTY_INVALID_DATA); check_null(decoded);
        ((char *)bytes.bytes.data)[offset] = 's';
        offset = vstr_find(bytes.bytes, vstr_from_cstr("file=Face.ttf"));
        check_true(offset < bytes.bytes.len);
        ((char *)bytes.bytes.data)[offset] = 'x'; repair_header(bytes, bytes.bytes.len);
        check_equal(gty_workspace_decode(gty_heap_allocator(), bytes.bytes, &decoded), GTY_INVALID_DATA); check_null(decoded);
    }
    it("rejects unknown key actions and modifiers and invalid profile IDs without publication") {
        gty_workspace_window *w = &saved->windows[0]; gty_action action = w->keys.entries[0].action;
        w->keys.entries[0].action = (gty_action)10000;
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_INVALID_DATA); check_null(bytes.bytes.data);
        w->keys.entries[0].action = action;
        uint32_t mods = w->keys.entries[0].mods; w->keys.entries[0].mods = UINT32_MAX;
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_INVALID_DATA); check_null(bytes.bytes.data);
        w->keys.entries[0].mods = mods;
        w->tabs[0].profile = workspace_test_take(tstr_dup("bad.id")); check_not_null(w->tabs[0].profile.bytes.data);
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_INVALID_DATA); check_null(bytes.bytes.data);
    }
    it("rejects aliased split nodes duplicate pane owners and invalid active indices on encode") {
        gty_workspace_window *w = &saved->windows[0]; gty_workspace_tab *t = &w->tabs[0];
        uint8_t second = t->split.nodes[0].second;
        t->split.nodes[0].second = t->split.nodes[0].first;
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_INVALID_DATA); check_null(bytes.bytes.data);
        t->split.nodes[0].second = second;
        uint8_t pane = t->split.nodes[second].pane; t->split.nodes[second].pane = 0u;
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_INVALID_DATA); check_null(bytes.bytes.data);
        t->split.nodes[second].pane = pane;
        w->active_tab = w->tab_count;
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_INVALID_DATA); check_null(bytes.bytes.data);
    }
    for (unsigned fault = 0u; fault < 4u; ++fault) {
    it("requires each present pane's own valid bounded directory fault=%u",fault) {
        gty_workspace_pane *pane = &saved->windows[0].tabs[0].panes[0];
        gty_owned_bytes_destroy(&pane->directory); pane->directory=(gty_owned_bytes){0};
        if (fault == 1u) pane->directory = workspace_test_take(tstr_dup(""));
        if (fault == 2u) {
            pane->directory = workspace_test_take(tstr_new_len(NULL,GTY_CONFIG_MAX_PATH_BYTES+1u)); check_not_null(pane->directory.bytes.data);
            memset((void *)pane->directory.bytes.data,'x',GTY_CONFIG_MAX_PATH_BYTES+1u);
        }
        if (fault == 3u) pane->directory = workspace_test_take(tstr_dup("/bad\x01/path"));
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved,&bytes),GTY_INVALID_DATA); check_null(bytes.bytes.data);
    }
    }
    it("rejects a directory owner in an absent pane rather than silently omitting it") {
        saved->windows[0].tabs[0].panes[1].directory = workspace_test_take(tstr_dup("orphan"));
        check_not_null(saved->windows[0].tabs[0].panes[1].directory.bytes.data);
        check_equal(gty_workspace_validate(saved),GTY_INVALID_DATA);
    }
    it("rejects invalid text without exporting a partial workspace") {
        gty_workspace_pane *p = &saved->windows[0].tabs[0].panes[0];
        gty_owned_bytes_destroy(&p->transcript); p->transcript = workspace_test_take(tstr_dup("\x1b[2J\n")); check_not_null(p->transcript.bytes.data);
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_INVALID_DATA); check_null(bytes.bytes.data);
    }
    it("rejects single-pane zoom before admitting native activation") {
        saved->windows[0].tabs[1].zoomed = true;
        check_equal(gty_workspace_validate(saved), GTY_INVALID_DATA);
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_INVALID_DATA); check_null(bytes.bytes.data);
    }
    it("checks the workspace byte quota before reading an oversized view") {
        vstr large = vstr_from_buf("x", (size_t)GTY_WORKSPACE_MAX_BYTES+1u);
        check_equal(gty_workspace_decode(gty_heap_allocator(), large, &decoded), GTY_CAPACITY_EXCEEDED); check_null(decoded);
    }
}
