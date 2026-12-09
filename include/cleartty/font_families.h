#ifndef CLEARTTY_FONT_FAMILIES_H
#define CLEARTTY_FONT_FAMILIES_H
#include <cleartty/status.h>
#include <core/vstr.h>
#include <stddef.h>

enum { CLEARTTY_FONT_CHAIN_MAX = 8, CLEARTTY_FONT_CHAIN_ADDITIONAL_MAX = CLEARTTY_FONT_CHAIN_MAX-1 };
enum { CLEARTTY_FONT_STYLE_COUNT = 4, CLEARTTY_FONT_ATLAS_MAX = CLEARTTY_FONT_CHAIN_MAX+CLEARTTY_FONT_STYLE_COUNT-1 };
typedef struct cleartty_font_families {
    size_t count;
    vstr names[CLEARTTY_FONT_CHAIN_ADDITIONAL_MAX];
} cleartty_font_families;
/* Ordered comma-separated installed family names, at most7. Empty input or
 * "none" means no additional faces. Trim ASCII spaces around names. Empty
 * entries, identical duplicates, controls and malformed UTF-8 -> INVALID_DATA;
 * >4096 source bytes or >7 names -> CAPACITY_EXCEEDED. Invalid pointer/view ->
 * INVALID_ARGUMENT. No allocation. Output views borrow text until its owner
 * changes/dies; errors preserve output. Example: parse("SimSun,Segoe UI Emoji"). */
cleartty_status cleartty_font_families_parse(vstr text, cleartty_font_families *out);
#endif
