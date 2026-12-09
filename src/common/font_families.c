#include <cleartty/font_families.h>

cleartty_status cleartty_font_families_parse(vstr text, cleartty_font_families *out) {
    if (out == NULL || !vstr_is_valid(text)) return CLEARTTY_INVALID_ARGUMENT;
    if (text.len > 4096u) return CLEARTTY_CAPACITY_EXCEEDED;
    cleartty_font_families candidate = {0};
    if (text.len == 0u) { *out = candidate; return CLEARTTY_OK; }
    text = vstr_trim(text, " ");
    if (text.len == 0u) return CLEARTTY_INVALID_DATA;
    if (vstr_eq(text, vstr_from_cstr("none"))) { *out = candidate; return CLEARTTY_OK; }
    vstr scan = text;
    while (scan.len != 0u) {
        uint32_t scalar;
        if (!vstr_utf8_next(&scan, &scalar) || scalar < 0x20u ||
            (scalar >= 0x7fu && scalar <= 0x9fu)) return CLEARTTY_INVALID_DATA;
    }
    for (;;) {
        size_t end = 0u;
        while (end < text.len && text.data[end] != ',') ++end;
        vstr name = vstr_trim(vstr_sub(text, 0u, end), " ");
        if (name.len == 0u || vstr_eq(name, vstr_from_cstr("none"))) return CLEARTTY_INVALID_DATA;
        if (candidate.count == CLEARTTY_FONT_CHAIN_ADDITIONAL_MAX) return CLEARTTY_CAPACITY_EXCEEDED;
        for (size_t i = 0u; i < candidate.count; ++i)
            if (vstr_eq(name, candidate.names[i])) return CLEARTTY_INVALID_DATA;
        candidate.names[candidate.count++] = name;
        if (end == text.len) break;
        text = vstr_sub(text, end+1u, text.len-end-1u);
    }
    *out = candidate; return CLEARTTY_OK;
}
