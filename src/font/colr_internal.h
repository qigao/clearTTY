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

typedef struct colr_directory {
    hb_blob_t *blob;
    const uint8_t *bytes;
    uint32_t base, count, clips, clip_count;
} colr_directory;
/* Read-only declaration admission; preserves absent vs malformed v1/clip data. */
cleartty_status colr_directory_init(hb_face_t *face, uint32_t glyph_count, colr_directory *out);
void colr_directory_destroy(colr_directory *directory);
bool colr_directory_has(const colr_directory *directory, uint32_t glyph);
bool colr_directory_has_clip(const colr_directory *directory, uint32_t glyph);

typedef struct colr_raster {
    uint8_t *pixels; /* Owned temporary contiguous RGBA planes. */
    stl_allocator allocator;
    size_t pixel_bytes; /* Original allocation extent; destroy retires it once. */
    uint32_t width, height;
    int16_t left, top;
    uint8_t layers; /* Affine1..2, program1..64 linear-light RGBA planes. */
    uint16_t foreground;
    uint32_t instruction_count; /* Includes header; zero selects affine tiles. */
    cleartty_paint_instruction instructions[CLEARTTY_PAINT_MAX_OPS + 1u];
} colr_raster;
/* Constructor-time COLRv1 raster/program adapter. No retained FT/borrowed state.
 * Zero output required; failure leaves it zero. Unsupported/malformed graphs
 * fail INVALID_DATA; graph/tile/coordinate bounds fail CAPACITY_EXCEEDED.
 * Output stack fits max_width*max_height RGBA; clip masks use <=64MiB.
 * work_left is the owner's remaining pixel/node evaluation budget.
 * Allocator context must outlive output retirement; no FT state is retained. */
cleartty_status colr_rasterize(stl_allocator allocator, FT_Face face, const colr_directory *directory, uint32_t glyph,
    uint32_t max_width, uint32_t max_height, uint64_t *work_left, colr_raster *out);
void colr_raster_destroy(colr_raster *raster);
#endif
