#ifndef CLEARTTY_IMAGE_H
#define CLEARTTY_IMAGE_H

#include <cleartty/status.h>
#include <cleartty/owned_bytes.h>
#include <stddef.h>
#include <stdint.h>
#include <core/vstr.h>
#include <core/tstr.h>

/* Immutable, independently retained straight-alpha sRGB RGBA8 pixels.
 * No font or GL ownership. Store limits include both terminal screen banks.
 * Pixel/shared-budget allocators remain those of their original allocation;
 * their context/code outlive ALL retained store/draw references, even after the
 * originating Screen dies. Sharing pixels does not allocate or charge twice.
 * Final release may run on the render owner; shared contexts must synchronize. */
typedef struct gty_image_pixels gty_image_pixels;
enum { GTY_IMAGE_PLACEHOLDER = 0x10eeee };
enum { GTY_IMAGE_MAX_IMAGES = 64, GTY_IMAGE_MAX_FRAMES = 64, GTY_IMAGE_MAX_PLACEMENTS = 128,
       GTY_IMAGE_MAX_DRAWS = 4 * GTY_IMAGE_MAX_PLACEMENTS,
       GTY_IMAGE_MAX_DIMENSION = 4096,
       GTY_IMAGE_MAX_BYTES = 16 * 1024 * 1024,
       GTY_IMAGE_STORE_BYTES = 64 * 1024 * 1024 };

enum { GTY_IMAGE_MAX_SOURCE_BYTES = 18 * 1024 * 1024, GTY_IMAGE_MAX_NAME_BYTES = 3072 };
typedef struct gty_image_source {
    vstr name; /* Decoded name; nonempty, no NUL. UTF-8 validation is reader-owned. */
    uint32_t medium; /* 'f' regular file, 't' temporary file, 's' shared memory. */
    uint32_t offset, size; /* S is an exact source-byte count; zero means omitted. */
    uint32_t expected_size; /* Inferred raw RGB/RGBA bytes, or zero for PNG/zlib. */
} gty_image_source;
/* Synchronous owner-serialized callback, no parser reentry or retained borrows.
 * Read only the requested range, bounded by MAX_SOURCE_BYTES; validate regular
 * file/device safety and temporary deletion in the platform adapter. On success
 * transfer binary bytes allocated by the required allocator into an initially
 * zero output. Every partial output transfers even on error and must be fully
 * destructible; core releases its actual descriptor. Success requires one owner
 * in the requested domain, <=MAX_SOURCE_BYTES, including an empty file's NUL.
 * Context/code survive output destruction. No native handle may escape.
 * Example: read(allocator,context,&source,&owned); destroy(&owned). */
typedef gty_status (*gty_image_read_fn)(stl_allocator allocator, void *context,
    const gty_image_source *source, gty_owned_bytes *out);

typedef struct gty_image_draw {
    gty_image_pixels *pixels;
    /* Destination and clipping rectangle in grid-cell coordinates; UV in [0,1]. */
    float x, y, width, height, u, v, uw, vh;
    float clip_x, clip_y, clip_width, clip_height;
    int32_t z;
    uint32_t image_id;
} gty_image_draw;

/* Draw lists own one reference per entry; zero initialization is required.
 * append copies metadata and retains pixels; NULL arguments/pixels return
 * INVALID_ARGUMENT; a full list returns CAPACITY_EXCEEDED with no mutation.
 * Mutate only on the snapshot owner; immutable pixels may cross threads.
 * clear releases all references, including after partial snapshot failure. */
typedef struct gty_image_draw_list {
    size_t count;
    gty_image_draw draws[GTY_IMAGE_MAX_DRAWS];
} gty_image_draw_list;
gty_status gty_image_draw_append(gty_image_draw_list *list, const gty_image_draw *draw);
void gty_image_draw_clear(gty_image_draw_list *list);
/* Synchronous borrow valid until the last owning draw/store is released.
 * NULL arguments return NULL without changing either dimension output. */
const uint8_t *gty_image_pixels_data(const gty_image_pixels *pixels,
    uint32_t *width, uint32_t *height);

#endif
