#ifndef CLEARTTY_FONT_LEGACY_INTERNAL_H
#define CLEARTTY_FONT_LEGACY_INTERNAL_H
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_FONT_FORMATS_H
#include FT_TRUETYPE_TABLES_H
#include FT_BDF_H
#include FT_WINFONTS_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <cleartty/font.h>
#include "charset_internal.h"
#include "source_internal.h"

gty_status gty_font_admit_bdf(stl_allocator allocator,vstr bytes, FT_Face face);
/* Owns <=64MiB backend bytes plus NUL on BDF success; empty means non-BDF.
 * FT faces borrow the result. Close only after destroying every such face;
 * copied allocator context/code outlive that close. Input stays immutable
 * through both scans. Failure preserves *out; success requires an empty slot. */
gty_status gty_font_prepare_bdf(stl_allocator allocator,vstr bytes,gty_font_decoded *out);
gty_status gty_font_admit_pcf(vstr bytes,FT_Face face,gty_font_charset *charset);
/* Select the one raw PCF map and open its explicit converter. Failure does not
 * publish an owner; success must close it before releasing the FT source. */
gty_status gty_font_pcf_charset(stl_allocator allocator,FT_Face face,gty_font_charset *out);
enum { GTY_FNT_MAX_FACES = 256 };
typedef struct gty_fnt_resource { vstr bytes; uint16_t ordinal,language; } gty_fnt_resource;
/* Synchronous views into immutable input, no storage ownership. Non-Windows
 * source commits count0; recognized source validates every resource before
 * publication. Public index is leaf order; each raw decoder opens index0. */
typedef struct gty_fnt_container { gty_fnt_resource fonts[GTY_FNT_MAX_FACES]; unsigned count; } gty_fnt_container;
gty_status gty_font_collect_winfont(stl_allocator allocator,vstr bytes,gty_fnt_container *out);
gty_status gty_font_preflight_winfont(stl_allocator allocator,vstr bytes);
/* bytes is the selected raw FNT slice; face is its index0, one-face decoder. */
gty_status gty_font_admit_fnt(stl_allocator allocator,vstr bytes, FT_Face face);
gty_status gty_font_fnt_charset(stl_allocator allocator,FT_Face face,gty_font_charset *out);

/* These are admitted physical metadata values, never inferred from pixels or
 * substituted for missing/unknown weight names. Shared with native file selection. */
static inline bool gty_font_is_legacy(FT_Face face) {
    const char *format = FT_Get_Font_Format(face);
    return format != NULL && (strcmp(format,"BDF") == 0 || strcmp(format,"PCF") == 0 || strcmp(format,"Windows FNT") == 0);
}
static inline uint32_t gty_font_physical_weight(FT_Face face) {
    const char *format = FT_Get_Font_Format(face);
    if (format != NULL && strcmp(format,"Windows FNT") == 0) {
        FT_WinFNT_HeaderRec header;
        return FT_Get_WinFNT_Header(face,&header) == 0 && header.weight >= 100u && header.weight <= 1000u ? header.weight : 0u;
    }
    if (gty_font_is_legacy(face)) {
        BDF_PropertyRec property;
        if (FT_Get_BDF_Property(face,"WEIGHT_NAME",&property) != 0 ||
            property.type != BDF_PROPERTY_TYPE_ATOM || property.u.atom == NULL) return 0u;
        if (strcmp(property.u.atom,"Regular") == 0 || strcmp(property.u.atom,"Medium") == 0) return 400u;
        if (strcmp(property.u.atom,"Bold") == 0) return 700u;
        return 0u;
    }
    const TT_OS2 *os2 = FT_Get_Sfnt_Table(face,FT_SFNT_OS2);
    return os2 != NULL && os2->version != 0xffffu && os2->usWeightClass >= 100u &&
        os2->usWeightClass <= 1000u ? os2->usWeightClass : 0u;
}
#endif
