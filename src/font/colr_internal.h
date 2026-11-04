#ifndef CLEARTTY_COLR_INTERNAL_H
#define CLEARTTY_COLR_INTERNAL_H
#include <cleartty/status.h>
#include <cleartty/allocation.h>
#include <stdint.h>
#include <stdbool.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <hb.h>
#include <cleartty/render.h>

typedef struct gty_colr_directory {
    hb_blob_t *blob;
    const uint8_t *bytes;
    uint32_t base, count, clips, clip_count;
} gty_colr_directory;
/* Read-only declaration admission; preserves absent vs malformed v1/clip data. */
gty_status gty_colr_directory_init(hb_face_t *face, uint32_t glyph_count, gty_colr_directory *out);
void gty_colr_directory_destroy(gty_colr_directory *directory);
bool gty_colr_directory_has(const gty_colr_directory *directory, uint32_t glyph);
bool gty_colr_directory_has_clip(const gty_colr_directory *directory, uint32_t glyph);

typedef struct gty_colr_raster {
    uint8_t *pixels; /* Owned temporary contiguous RGBA planes. */
    stl_allocator allocator;
    size_t pixel_bytes; /* Original allocation extent; destroy retires it once. */
    uint32_t width, height;
    int16_t left, top;
    uint8_t layers; /* Affine1..2, program1..64 linear-light RGBA planes. */
    uint16_t foreground;
    uint32_t instruction_count; /* Includes header; zero selects affine tiles. */
    gty_paint_instruction instructions[GTY_PAINT_MAX_OPS + 1u];
} gty_colr_raster;
/* Constructor-time COLRv1 raster/program adapter. No retained FT/borrowed state.
 * Zero output required; failure leaves it zero. Unsupported/malformed graphs
 * fail INVALID_DATA; graph/tile/coordinate bounds fail CAPACITY_EXCEEDED.
 * Output stack fits max_width*max_height RGBA; clip masks use <=64MiB.
 * work_left is the owner's remaining pixel/node evaluation budget.
 * Allocator context must outlive output retirement; no FT state is retained. */
gty_status gty_colr_rasterize(stl_allocator allocator, FT_Face face, const gty_colr_directory *directory, uint32_t glyph,
    uint32_t max_width, uint32_t max_height, uint64_t *work_left, gty_colr_raster *out);
void gty_colr_raster_destroy(gty_colr_raster *raster);
#endif
