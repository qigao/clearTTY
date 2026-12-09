#include "keybind_source.h"
#include <ini_parser.h>

static cleartty_status read_ini_bindings(ini_t *ini, cleartty_keybind_table *out) {
    const char *section = "keybindings";
    if (ini_section_count(ini) != 1 || !vstr_eq(ini_section_name_v(ini, 0), vstr_from_cstr(section)))
        return CLEARTTY_INVALID_DATA;
    const size_t keys = ini_key_count(ini, section);
    if (keys > CLEARTTY_KEYBIND_MAX_ENTRIES) return CLEARTTY_CAPACITY_EXCEEDED;
    cleartty_keybind entries[CLEARTTY_KEYBIND_MAX_ENTRIES];
    size_t count = 0;
    const vstr comma = vstr_from_cstr(",");
    for (size_t i = 0; i < keys; ++i) {
        const char *name = ini_key_name(ini, section, i);
        cleartty_action action;
        if (!cleartty_action_from_string(name, &action)) return CLEARTTY_INVALID_DATA;
        vstr chords = ini_get_v(ini, section, name);
        if (vstr_ends_with(chords, comma)) return CLEARTTY_INVALID_DATA;
        do {
            if (count == CLEARTTY_KEYBIND_MAX_ENTRIES) return CLEARTTY_CAPACITY_EXCEEDED;
            cleartty_key_chord chord;
            const cleartty_status status = cleartty_input_parse_chord(vstr_split_next(&chords, comma), &chord);
            if (status != CLEARTTY_OK) return status;
            entries[count++] = (cleartty_keybind){chord.key, chord.mods, action};
        } while (chords.len != 0);
    }
    cleartty_keybind_table candidate;
    const cleartty_status status = cleartty_keybind_table_init(&candidate, entries, count);
    if (status == CLEARTTY_OK) *out = candidate;
    return status;
}

cleartty_status keybind_source_parse(vstr path, vstr source, cleartty_keybind_table *out) {
    if (!out || !vstr_is_valid(path) || !vstr_is_valid(source)) return CLEARTTY_INVALID_ARGUMENT;
    if (source.len > CLEARTTY_INPUT_MAX_KEY_SOURCE_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (!keybind_source_is_ini(path)) return cleartty_input_parse_keys(source, out);
    const vstr bom = vstr_from_cstr("\xef\xbb\xbf");
    if (vstr_starts_with(source, bom)) source = vstr_sub(source, bom.len, source.len - bom.len);
    ini_t *ini = ini_parse(source.data, source.len);
    if (ini == NULL) return CLEARTTY_INVALID_DATA;
    const cleartty_status status = read_ini_bindings(ini, out);
    ini_free(ini);
    return status;
}
