#ifndef CLEARTTY_FONT_FAMILY_INTERNAL_H
#define CLEARTTY_FONT_FAMILY_INTERNAL_H
#include "../font_file_internal.h"

enum { FONT_NATIVE_PATH_BYTES = 4096, FONT_POSTSCRIPT_BYTES = 256 };
/* Exact copied native identity; no retained platform object or default family. */
typedef struct native_font_face {
    char path[FONT_NATIVE_PATH_BYTES];
    char postscript[FONT_POSTSCRIPT_BYTES];
    uint32_t index;
} native_font_face;
cleartty_status native_font_family_select(vstr family, uint32_t weight, native_font_face *out);
#endif
