#ifndef CLEARTTY_KEYBIND_SOURCE_H
#define CLEARTTY_KEYBIND_SOURCE_H

#include <cleartty/input.h>

static inline bool keybind_source_is_ini(vstr path) {
    const vstr extension = vstr_from_cstr(".ini");
    return path.len >= extension.len &&
        vstr_ieq(vstr_sub(path, path.len - extension.len, extension.len), extension);
}

/* Parses the bounded immutable snapshot. A .ini path selects Salts INI
 * syntax, all other paths use the original chord=action format. On failure
 * out is unchanged. The table retains no views into the source. */
cleartty_status keybind_source_parse(vstr path, vstr source, cleartty_keybind_table *out);

#endif
