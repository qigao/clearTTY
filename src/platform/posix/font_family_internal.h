#ifndef CLEARTTY_FONT_FAMILY_INTERNAL_H
#define CLEARTTY_FONT_FAMILY_INTERNAL_H
#include "../font_file_internal.h"

enum { GTY_FONT_NATIVE_PATH_BYTES = 4096, GTY_FONT_POSTSCRIPT_BYTES = 256 };
/* Exact copied native identity; no retained platform object or default family. */
typedef struct gty_native_font_face {
    char path[GTY_FONT_NATIVE_PATH_BYTES];
    char postscript[GTY_FONT_POSTSCRIPT_BYTES];
    uint32_t index;
} gty_native_font_face;
gty_status gty_native_font_family_select(vstr family, uint32_t weight, gty_native_font_face *out);
#endif
