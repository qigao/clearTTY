#ifndef CLEARTTY_IMAGE_SENDER_H
#define CLEARTTY_IMAGE_SENDER_H
#include <cleartty/allocation.h>
#include <cleartty/status.h>
#include <core/vstr.h>

typedef gty_status (*gty_image_write_fn)(void *context, vstr bytes);
typedef enum gty_image_carrier { GTY_IMAGE_APC, GTY_IMAGE_OSC } gty_image_carrier;
/* Synchronous PNG/JPEG -> straight RGBA Kitty transmission. Input/context borrow
 * through return. The selected allocator owns decoder/pixel storage; no image
 * or output buffer survives return. Each write callback borrows one complete
 * packet with <=4096 Base64 bytes. columns/rows0 select intrinsic
 * extent; positive values request cell extents (<=4096). Pixel/format/codec
 * bounds follow image_codec.h. Failure stops output and propagates exactly;
 * successful writes mean transmission, not a receiver acknowledgement. */
gty_status gty_image_send_kitty(stl_allocator allocator, vstr image,
    uint32_t columns, uint32_t rows, gty_image_carrier carrier,
    gty_image_write_fn write, void *context);
#endif
