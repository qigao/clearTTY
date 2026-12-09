#include <cleartty/font_axes.h>
#include <math.h>
#include <stdbool.h>

static bool axis_character(unsigned c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}
static bool axis_coordinate(float value) {
    double fixed = (double)value * 65536.0;
    return isfinite(value) && fixed >= -2147483648.0 && fixed <= 2147483647.0;
}
cleartty_status cleartty_font_axes_validate(const cleartty_font_axes *axes) {
    uint32_t i, j;
    if (axes == NULL || axes->count > CLEARTTY_FONT_MAX_AXES) return CLEARTTY_INVALID_ARGUMENT;
    for (i = 0u; i < axes->count; ++i) {
        for (j = 0u; j < 4u; ++j)
            if (!axis_character((axes->values[i].tag >> (j * 8u)) & 255u)) return CLEARTTY_INVALID_ARGUMENT;
        if (!axis_coordinate(axes->values[i].value)) return CLEARTTY_INVALID_ARGUMENT;
        for (j = 0u; j < i; ++j)
            if (axes->values[i].tag == axes->values[j].tag) return CLEARTTY_INVALID_ARGUMENT;
    }
    return CLEARTTY_OK;
}
cleartty_status cleartty_font_axes_parse(vstr text, cleartty_font_axes *out) {
    cleartty_font_axes candidate = {0};
    if (out == NULL || !vstr_is_valid(text)) return CLEARTTY_INVALID_ARGUMENT;
    text = vstr_trim(text, " \t");
    if (vstr_eq(text, vstr_from_cstr("none"))) { *out = candidate; return CLEARTTY_OK; }
    if (text.len == 0u || text.data[text.len - 1u] == ',') return CLEARTTY_INVALID_DATA;
    while (!vstr_empty(text)) {
        vstr item = vstr_trim(vstr_split_next(&text, vstr_from_cstr(",")), " \t");
        cleartty_font_axis axis = {0};
        size_t index = 0u;
        double number = 0.0, fraction = 0.1;
        bool negative = false, decimal = false, digit = false;
        if (candidate.count == CLEARTTY_FONT_MAX_AXES) return CLEARTTY_CAPACITY_EXCEEDED;
        if (item.len < 6u || item.data[4] != ':') return CLEARTTY_INVALID_DATA;
        for (; index < 4u; ++index) {
            unsigned c = (unsigned char)item.data[index];
            if (!axis_character(c)) return CLEARTTY_INVALID_DATA;
            axis.tag = (axis.tag << 8u) | c;
        }
        item = vstr_trim(vstr_sub(item, 5u, item.len - 5u), " \t");
        index = 0u;
        if (item.len != 0u && (item.data[0] == '-' || item.data[0] == '+')) {
            negative = item.data[0] == '-'; ++index;
        }
        for (; index < item.len; ++index) {
            unsigned c = (unsigned char)item.data[index];
            if (c == '.' && !decimal) { decimal = true; continue; }
            if (c < '0' || c > '9') return CLEARTTY_INVALID_DATA;
            digit = true;
            if (decimal) { number += (c - '0') * fraction; fraction *= 0.1; }
            else number = number * 10.0 + (c - '0');
            if (number > 32768.0) return CLEARTTY_CAPACITY_EXCEEDED;
        }
        if (!digit) return CLEARTTY_INVALID_DATA;
        axis.value = (float)(negative ? -number : number);
        if (!axis_coordinate(axis.value)) return CLEARTTY_CAPACITY_EXCEEDED;
        for (uint32_t i = 0u; i < candidate.count; ++i)
            if (candidate.values[i].tag == axis.tag) return CLEARTTY_INVALID_DATA;
        candidate.values[candidate.count++] = axis;
    }
    *out = candidate;
    return CLEARTTY_OK;
}
