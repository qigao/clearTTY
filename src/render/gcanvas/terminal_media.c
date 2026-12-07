#include "terminal_media.h"

#include "../../common/allocation_internal.h"
#include <cleartty/render_state.h>
#include <math.h>

struct canvas_image_refs {
    gty_image_draw_list list;
};

size_t canvas_image_count(const gty_render_state *snapshot) {
    return snapshot->images.count;
}

int canvas_image_at(const gty_render_state *snapshot, size_t index,
    canvas_image_draw *out) {
    const gty_image_draw *draw = &snapshot->images.draws[index];
    const float x = fmaxf(draw->x, draw->clip_x);
    const float y = fmaxf(draw->y, draw->clip_y);
    const float right = fminf(draw->x + draw->width, draw->clip_x + draw->clip_width);
    const float bottom = fminf(draw->y + draw->height, draw->clip_y + draw->clip_height);
    if (x >= right || y >= bottom) return 0;

    uint32_t width = 0, height = 0;
    const uint8_t *rgba = gty_image_pixels_data(draw->pixels, &width, &height);
    if (!rgba || !width || !height || width > GTY_IMAGE_MAX_DIMENSION || height > GTY_IMAGE_MAX_DIMENSION)
        return -1;
    const float w = right - x, h = bottom - y;
    *out = (canvas_image_draw){draw->pixels, rgba, width, height, x, y, w, h,
        draw->u + (x - draw->x) / draw->width * draw->uw,
        draw->v + (y - draw->y) / draw->height * draw->vh,
        w / draw->width * draw->uw, h / draw->height * draw->vh,
        draw->z, draw->image_id};
    return 1;
}

const char *canvas_image_retain(const gty_render_state *snapshot, canvas_image_refs **out) {
    const stl_allocator allocator = gty_heap_allocator();
    void *storage = NULL;
    size_t bytes = 0;
    gty_status status = gty_array_allocate(allocator, 1, sizeof(canvas_image_refs), &storage, &bytes);
    canvas_image_refs *refs = storage;
    if (status != GTY_OK) return gty_status_string(status);
    for (size_t i = 0; i < snapshot->images.count; ++i) {
        status = gty_image_draw_append(&refs->list, &snapshot->images.draws[i]);
        if (status != GTY_OK) {
            canvas_image_release(refs);
            return gty_status_string(status);
        }
    }
    *out = refs;
    return NULL;
}

void canvas_image_release(canvas_image_refs *refs) {
    if (!refs) return;
    const stl_allocator allocator = gty_heap_allocator();
    gty_image_draw_clear(&refs->list);
    allocator.deallocate(allocator.context, refs, sizeof(*refs));
}
