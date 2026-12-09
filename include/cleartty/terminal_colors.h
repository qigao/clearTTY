#ifndef CLEARTTY_TERMINAL_COLORS_H
#define CLEARTTY_TERMINAL_COLORS_H

#include <cmeta/pp.h>
#include <stdbool.h>
#include <stdint.h>

/* Shared configuration baseline; VT has no dependency on the loader.
 * Opaque sRGB 0xRRGGBBAA. Protocol overrides belong to each Screen. */
/* Row order is the ANSI index; preserve all sixteen positions. */
#define CLEARTTY_PALETTE_CONFIG_SCHEMA(M) Schema(M, \
    (COLOR, palette, uint32_t, color0, UINT32_C(0x000000ff), 0, 0, LIVE), \
    (COLOR, palette, uint32_t, color1, UINT32_C(0xcd3131ff), 0, 0, LIVE), \
    (COLOR, palette, uint32_t, color2, UINT32_C(0x0dbc79ff), 0, 0, LIVE), \
    (COLOR, palette, uint32_t, color3, UINT32_C(0xe5e510ff), 0, 0, LIVE), \
    (COLOR, palette, uint32_t, color4, UINT32_C(0x2472c8ff), 0, 0, LIVE), \
    (COLOR, palette, uint32_t, color5, UINT32_C(0xbc3fbcff), 0, 0, LIVE), \
    (COLOR, palette, uint32_t, color6, UINT32_C(0x11a8cdff), 0, 0, LIVE), \
    (COLOR, palette, uint32_t, color7, UINT32_C(0xe5e5e5ff), 0, 0, LIVE), \
    (COLOR, palette, uint32_t, color8, UINT32_C(0x666666ff), 0, 0, LIVE), \
    (COLOR, palette, uint32_t, color9, UINT32_C(0xf14c4cff), 0, 0, LIVE), \
    (COLOR, palette, uint32_t, color10, UINT32_C(0x23d18bff), 0, 0, LIVE), \
    (COLOR, palette, uint32_t, color11, UINT32_C(0xf5f543ff), 0, 0, LIVE), \
    (COLOR, palette, uint32_t, color12, UINT32_C(0x3b8eeaff), 0, 0, LIVE), \
    (COLOR, palette, uint32_t, color13, UINT32_C(0xd670d6ff), 0, 0, LIVE), \
    (COLOR, palette, uint32_t, color14, UINT32_C(0x29b8dbff), 0, 0, LIVE), \
    (COLOR, palette, uint32_t, color15, UINT32_C(0xffffffff), 0, 0, LIVE))

#define CLEARTTY_COLORS_CONFIG_SCHEMA(M) Schema(M, \
    (COLOR, colors, uint32_t, foreground, UINT32_C(0xffffffff), 0, 0, LIVE), \
    (COLOR, colors, uint32_t, background, UINT32_C(0x000000ff), 0, 0, LIVE), \
    (COLOR, colors, uint32_t, selection_foreground, UINT32_C(0xffffffff), 0, 0, LIVE), \
    (COLOR, colors, uint32_t, selection_background, UINT32_C(0x264f78ff), 0, 0, LIVE), \
    (COLOR, colors, uint32_t, cursor, UINT32_C(0xffffffff), 0, 0, LIVE), \
    (COLOR, colors, uint32_t, cursor_text, UINT32_C(0x000000ff), 0, 0, LIVE))

#define CLEARTTY_COLORS_DECLARE(kind, section, type, member, initial, low, high, update) type member;
typedef struct cleartty_terminal_palette { Replay(CLEARTTY_PALETTE_CONFIG_SCHEMA, CLEARTTY_COLORS_DECLARE) } cleartty_terminal_palette;
typedef struct cleartty_terminal_colors {
    Replay(CLEARTTY_COLORS_CONFIG_SCHEMA, CLEARTTY_COLORS_DECLARE)
    cleartty_terminal_palette palette;
} cleartty_terminal_colors;
#undef CLEARTTY_COLORS_DECLARE

enum { CLEARTTY_PALETTE_SIZE = 256 };
typedef struct cleartty_dynamic_colors {
    uint32_t palette[CLEARTTY_PALETTE_SIZE];
    uint32_t foreground, background, cursor;
    /* OSC ownership is independent of RGB equality with the baseline. Value
     * copies (including resize/reflow) must keep these bits with the colors. */
    uint64_t palette_overrides[CLEARTTY_PALETTE_SIZE / 64];
    bool foreground_override, background_override, cursor_override;
} cleartty_dynamic_colors;

/* index is an admitted ANSI/256-color index. Initial cube/grays are independent
 * of the configured first sixteen entries. Value-only; no shared ownership. */
static inline uint32_t cleartty_terminal_initial_color(const cleartty_terminal_colors *colors, unsigned index) {
    if (index < 16u) {
#define CLEARTTY_PALETTE_VALUE(kind, section, type, member, initial, low, high, update) colors->palette.member,
        const uint32_t ansi[] = { Replay(CLEARTTY_PALETTE_CONFIG_SCHEMA, CLEARTTY_PALETTE_VALUE) };
#undef CLEARTTY_PALETTE_VALUE
        return ansi[index];
    }
    if (index >= 232u) return ((8u+(index-232u)*10u)*UINT32_C(0x01010100)) | 255u;
    index -= 16u;
    unsigned r = index/36u, g = index/6u%6u, b = index%6u;
    return ((r == 0u ? 0u : 55u+r*40u) << 24u) |
        ((g == 0u ? 0u : 55u+g*40u) << 16u) |
        ((b == 0u ? 0u : 55u+b*40u) << 8u) | 255u;
}
static inline cleartty_dynamic_colors cleartty_dynamic_colors_initial(const cleartty_terminal_colors *colors) {
    cleartty_dynamic_colors value = {0};
    for (unsigned i = 0u; i < CLEARTTY_PALETTE_SIZE; ++i) value.palette[i] = cleartty_terminal_initial_color(colors, i);
    value.foreground = colors->foreground; value.background = colors->background; value.cursor = colors->cursor;
    return value;
}

/* Value-only construction/validation. No allocation, borrowing or global state. */
#define CLEARTTY_COLORS_INITIAL(kind, section, type, member, initial, low, high, update) value.member = initial;
static inline cleartty_terminal_palette cleartty_terminal_palette_defaults(void) {
    cleartty_terminal_palette value;
    Replay(CLEARTTY_PALETTE_CONFIG_SCHEMA, CLEARTTY_COLORS_INITIAL)
    return value;
}
static inline cleartty_terminal_colors cleartty_terminal_colors_defaults(void) {
    cleartty_terminal_colors value;
    Replay(CLEARTTY_COLORS_CONFIG_SCHEMA, CLEARTTY_COLORS_INITIAL)
    value.palette = cleartty_terminal_palette_defaults();
    return value;
}
#undef CLEARTTY_COLORS_INITIAL
/* Opacity is part of the native constructor contract, not a default request. */
#define CLEARTTY_COLORS_OPAQUE(kind, section, type, member, initial, low, high, update) (value.member & 255u) == 255u &&
static inline bool cleartty_terminal_palette_valid(cleartty_terminal_palette value) {
    return Replay(CLEARTTY_PALETTE_CONFIG_SCHEMA, CLEARTTY_COLORS_OPAQUE) true;
}
static inline bool cleartty_terminal_colors_valid(cleartty_terminal_colors value) {
    return Replay(CLEARTTY_COLORS_CONFIG_SCHEMA, CLEARTTY_COLORS_OPAQUE) cleartty_terminal_palette_valid(value.palette);
}
#undef CLEARTTY_COLORS_OPAQUE

#endif
