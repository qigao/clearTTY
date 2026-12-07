#include "keybind_source.h"
#include <ini_parser.h>

static gty_status read_ini_bindings(ini_t *ini, gty_keybind_table *out) {
    const char *section = "keybindings";
    if (ini_section_count(ini) != 1 || !vstr_eq(ini_section_name_v(ini, 0), vstr_from_cstr(section)))
        return GTY_INVALID_DATA;
    const size_t keys = ini_key_count(ini, section);
    if (keys > GTY_KEYBIND_MAX_ENTRIES) return GTY_CAPACITY_EXCEEDED;
    gty_keybind entries[GTY_KEYBIND_MAX_ENTRIES];
    size_t count = 0;
    const vstr comma = vstr_from_cstr(",");
    for (size_t i = 0; i < keys; ++i) {
        const char *name = ini_key_name(ini, section, i);
        gty_action action;
        if (!gty_action_from_string(name, &action)) return GTY_INVALID_DATA;
        vstr chords = ini_get_v(ini, section, name);
        if (vstr_ends_with(chords, comma)) return GTY_INVALID_DATA;
        do {
            if (count == GTY_KEYBIND_MAX_ENTRIES) return GTY_CAPACITY_EXCEEDED;
            gty_key_chord chord;
            const gty_status status = gty_input_parse_chord(vstr_split_next(&chords, comma), &chord);
            if (status != GTY_OK) return status;
            entries[count++] = (gty_keybind){chord.key, chord.mods, action};
        } while (chords.len != 0);
    }
    gty_keybind_table candidate;
    const gty_status status = gty_keybind_table_init(&candidate, entries, count);
    if (status == GTY_OK) *out = candidate;
    return status;
}

gty_status gty_keybind_source_parse(vstr path, vstr source, gty_keybind_table *out) {
    if (!out || !vstr_is_valid(path) || !vstr_is_valid(source)) return GTY_INVALID_ARGUMENT;
    if (source.len > GTY_INPUT_MAX_KEY_SOURCE_BYTES) return GTY_CAPACITY_EXCEEDED;
    if (!gty_keybind_source_is_ini(path)) return gty_input_parse_keys(source, out);
    const vstr bom = vstr_from_cstr("\xef\xbb\xbf");
    if (vstr_starts_with(source, bom)) source = vstr_sub(source, bom.len, source.len - bom.len);
    ini_t *ini = ini_parse(source.data, source.len);
    if (ini == NULL) return GTY_INVALID_DATA;
    const gty_status status = read_ini_bindings(ini, out);
    ini_free(ini);
    return status;
}
