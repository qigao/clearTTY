#ifndef CLEARTTY_FONT_AXES_H
#define CLEARTTY_FONT_AXES_H

#include <cleartty/status.h>
#include <stdint.h>
#include <core/vstr.h>

enum { CLEARTTY_FONT_MAX_AXES = 16 };
typedef struct cleartty_font_axis { uint32_t tag; float value; } cleartty_font_axis;
typedef struct cleartty_font_axes {
    uint32_t count;
    cleartty_font_axis values[CLEARTTY_FONT_MAX_AXES];
} cleartty_font_axes;

/* Parse a borrowed list such as "wght:650,wdth:85" or "none". Tags are four
 * ASCII letters/digits, case sensitive. Coordinates are signed decimal numbers
 * representable in OpenType 16.16; duplicate tags are rejected. No allocation.
 * Success replaces the complete set; errors leave output intact. Syntax returns
 * INVALID_DATA, excess axes/coordinate overflow CAPACITY_EXCEEDED. */
cleartty_status cleartty_font_axes_parse(vstr text, cleartty_font_axes *out);
/* Validate an already assembled set. Invalid count/tag/duplicate/nonfinite or
 * out-of-16.16 coordinate returns INVALID_ARGUMENT; no font-specific range check. */
cleartty_status cleartty_font_axes_validate(const cleartty_font_axes *axes);

#endif
