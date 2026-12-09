#ifndef CLEARTTY_GCANVAS_TERMINAL_MEDIA_H
#define CLEARTTY_GCANVAS_TERMINAL_MEDIA_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct cleartty_render_state;
struct cleartty_image_pixels;
typedef struct canvas_image_refs canvas_image_refs;

typedef struct canvas_image_draw {
    const struct cleartty_image_pixels *identity;
    const uint8_t *rgba;
    uint32_t width, height;
    float x, y, w, h, u, v, uw, vh;
    int32_t z;
    uint32_t image_id;
} canvas_image_draw;

/* Draw geometry is cropped to the snapshot's clip rectangles. Returns one for
 * a visible placement, zero for clipped, and -1 for malformed snapshot data.
 * Pixels borrow the snapshot. Retain its image identities before caching them. */
size_t canvas_image_count(const struct cleartty_render_state *snapshot);
int canvas_image_at(const struct cleartty_render_state *snapshot, size_t index,
    canvas_image_draw *out);
const char *canvas_image_retain(const struct cleartty_render_state *snapshot, canvas_image_refs **out);
void canvas_image_release(canvas_image_refs *refs);

#ifdef __cplusplus
}
#endif

#endif
