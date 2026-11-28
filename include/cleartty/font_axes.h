#ifndef CLEARTTY_FONT_AXES_H
#define CLEARTTY_FONT_AXES_H

#include <cleartty/status.h>
#include <stdint.h>
#include <core/vstr.h>

enum { GTY_FONT_MAX_AXES = 16 };
typedef struct gty_font_axis { uint32_t tag; float value; } gty_font_axis;
typedef struct gty_font_axes {
    uint32_t count;
    gty_font_axis values[GTY_FONT_MAX_AXES];
} gty_font_axes;

/* Parse a borrowed list such as "wght:650,wdth:85" or "none". Tags are four
 * ASCII letters/digits, case sensitive. Coordinates are signed decimal numbers
 * representable in OpenType 16.16; duplicate tags are rejected. No allocation.
 * Success replaces the complete set; errors leave output intact. Syntax returns
 * INVALID_DATA, excess axes/coordinate overflow CAPACITY_EXCEEDED. */
gty_status gty_font_axes_parse(vstr text, gty_font_axes *out);
/* Validate an already assembled set. Invalid count/tag/duplicate/nonfinite or
 * out-of-16.16 coordinate returns INVALID_ARGUMENT; no font-specific range check. */
gty_status gty_font_axes_validate(const gty_font_axes *axes);

#endif
