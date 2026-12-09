#ifndef CLEARTTY_CONSTRAINT_INTERNAL_H
#define CLEARTTY_CONSTRAINT_INTERNAL_H

#include <cleartty/nerd_font.h>

/* Private geometry entry: scale changes only icon sizing, not cell alignment.
 * Constructor validates scale; public default transform remains ratio1. */
cleartty_nf_transform nf_transform_for_height(const cleartty_nf_constraint *constraint,
    double glyph_width, double glyph_height, double cell_width, double cell_height,
    unsigned constraint_width, double icon_height_scale);

#endif
