#include <cleartty/nerd_font.h>

#include <stddef.h>

typedef struct nf_range { uint32_t lo, hi; uint16_t constraint; } nf_range;

#include "nf_generated.inc"

static const nf_range *nf_find(uint32_t codepoint) {
    size_t left = 0u, right = sizeof(ranges) / sizeof(ranges[0]);
    while (left < right) {
        const size_t middle = left + (right - left) / 2u;
        if (codepoint < ranges[middle].lo) right = middle;
        else if (codepoint > ranges[middle].hi) left = middle + 1u;
        else return &ranges[middle];
    }
    return NULL;
}

const cleartty_nf_constraint *cleartty_nf_lookup(uint32_t codepoint) {
    const nf_range *range = nf_find(codepoint);
    return range == NULL ? NULL : &constraints[range->constraint];
}

bool cleartty_nf_is_symbol(uint32_t codepoint) { return nf_find(codepoint) != NULL; }

bool cleartty_nf_no_min_contrast(uint32_t codepoint) {
    return codepoint == UINT32_C(0x0009) ||
        (codepoint >= UINT32_C(0x2500) && codepoint <= UINT32_C(0x259f)) ||
        (codepoint >= UINT32_C(0xe0a0) && codepoint <= UINT32_C(0xe0d7)) ||
        (codepoint >= UINT32_C(0x1fb00) && codepoint <= UINT32_C(0x1fbff));
}

unsigned cleartty_nf_constraint_width(uint32_t codepoint, uint32_t next_codepoint, bool line_end) {
    const cleartty_nf_constraint *constraint = cleartty_nf_lookup(codepoint);
    unsigned width;
    if (constraint == NULL) return 1u;
    width = !line_end && next_codepoint == (uint32_t)' ' && !cleartty_nf_is_symbol(next_codepoint) ? 2u : 1u;
    return width > constraint->max_width ? constraint->max_width : width;
}

bool cleartty_nf_validate_tables(void) {
    size_t index;
    for (index = 0u; index < sizeof(ranges) / sizeof(ranges[0]); ++index) {
        if (ranges[index].lo > ranges[index].hi ||
            ranges[index].constraint >= sizeof(constraints) / sizeof(constraints[0])) return false;
        if (index != 0u && ranges[index - 1u].hi >= ranges[index].lo) return false;
    }
    return true;
}
