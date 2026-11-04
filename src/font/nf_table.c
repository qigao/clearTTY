#include <cleartty/nerd_font.h>

#include <stddef.h>

typedef struct gty_nf_range { uint32_t lo, hi; uint16_t constraint; } gty_nf_range;

#include "nf_generated.inc"

static const gty_nf_range *gty_nf_find(uint32_t codepoint) {
    size_t left = 0u, right = sizeof(ranges) / sizeof(ranges[0]);
    while (left < right) {
        const size_t middle = left + (right - left) / 2u;
        if (codepoint < ranges[middle].lo) right = middle;
        else if (codepoint > ranges[middle].hi) left = middle + 1u;
        else return &ranges[middle];
    }
    return NULL;
}

const gty_nf_constraint *gty_nf_lookup(uint32_t codepoint) {
    const gty_nf_range *range = gty_nf_find(codepoint);
    return range == NULL ? NULL : &constraints[range->constraint];
}

bool gty_nf_is_symbol(uint32_t codepoint) { return gty_nf_find(codepoint) != NULL; }

bool gty_nf_no_min_contrast(uint32_t codepoint) {
    return codepoint == UINT32_C(0x0009) ||
        (codepoint >= UINT32_C(0x2500) && codepoint <= UINT32_C(0x259f)) ||
        (codepoint >= UINT32_C(0xe0a0) && codepoint <= UINT32_C(0xe0d7)) ||
        (codepoint >= UINT32_C(0x1fb00) && codepoint <= UINT32_C(0x1fbff));
}

unsigned gty_nf_constraint_width(uint32_t codepoint, uint32_t next_codepoint, bool line_end) {
    const gty_nf_constraint *constraint = gty_nf_lookup(codepoint);
    unsigned width;
    if (constraint == NULL) return 1u;
    width = !line_end && next_codepoint == (uint32_t)' ' && !gty_nf_is_symbol(next_codepoint) ? 2u : 1u;
    return width > constraint->max_width ? constraint->max_width : width;
}

bool gty_nf_validate_tables(void) {
    size_t index;
    for (index = 0u; index < sizeof(ranges) / sizeof(ranges[0]); ++index) {
        if (ranges[index].lo > ranges[index].hi ||
            ranges[index].constraint >= sizeof(constraints) / sizeof(constraints[0])) return false;
        if (index != 0u && ranges[index - 1u].hi >= ranges[index].lo) return false;
    }
    return true;
}
