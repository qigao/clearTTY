#ifndef CLEARTTY_IMAGE_CODEC_H
#define CLEARTTY_IMAGE_CODEC_H
#include <cleartty/image.h>
#include <cleartty/allocation.h>
#include <stdbool.h>

/* Required explicit allocator for RGBA8 and project/PNG/JPEG/zlib scratch. Output extent is
 * width*height*4; caller frees through the same allocator. Context/code survive
 * output destruction, including retained image references. Failure leaves all
 * outputs unchanged; no substitution/retry. Scratch releases before return;
 * Base64 capacity and every codec manager/pool use the selected allocator.
 * Inputs are borrowed only during this synchronous call. */
cleartty_status image_decode(stl_allocator allocator, vstr encoded,uint32_t format,uint32_t width,
    uint32_t height,bool compressed,uint32_t decompressed_size,
    uint8_t **pixels,uint32_t *out_width,uint32_t *out_height);
cleartty_status image_decode_bytes(stl_allocator allocator, vstr bytes,uint32_t format,uint32_t width,
    uint32_t height,bool compressed,uint32_t decompressed_size,
    uint8_t **pixels,uint32_t *out_width,uint32_t *out_height);
/* Strict complete PNG or8-bit JPEG. max_bytes is caller's remaining ownership
 * budget, in addition to codec limits. No truncation/scaling/replacement. */
cleartty_status raster_decode(stl_allocator allocator, vstr bytes,bool jpeg,size_t max_bytes,
    uint8_t **pixels,uint32_t *width,uint32_t *height);
#endif
