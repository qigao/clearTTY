#include "terminal_media.h"

#include "../../common/allocation_internal.h"
#include <cleartty/render_state.h>
#include <math.h>

struct canvas_image_refs {
    cleartty_image_draw_list list;
};

size_t canvas_image_count(const cleartty_render_state *snapshot) {
    return snapshot->images.count;
}

int canvas_image_at(const cleartty_render_state *snapshot, size_t index,
    canvas_image_draw *out) {
    const cleartty_image_draw *draw = &snapshot->images.draws[index];
    const float x = fmaxf(draw->x, draw->clip_x);
    const float y = fmaxf(draw->y, draw->clip_y);
    const float right = fminf(draw->x + draw->width, draw->clip_x + draw->clip_width);
    const float bottom = fminf(draw->y + draw->height, draw->clip_y + draw->clip_height);
    if (x >= right || y >= bottom) return 0;

    uint32_t width = 0, height = 0;
    const uint8_t *rgba = cleartty_image_pixels_data(draw->pixels, &width, &height);
    if (!rgba || !width || !height || width > CLEARTTY_IMAGE_MAX_DIMENSION || height > CLEARTTY_IMAGE_MAX_DIMENSION)
        return -1;
    const float w = right - x, h = bottom - y;
    *out = (canvas_image_draw){draw->pixels, rgba, width, height, x, y, w, h,
        draw->u + (x - draw->x) / draw->width * draw->uw,
        draw->v + (y - draw->y) / draw->height * draw->vh,
        w / draw->width * draw->uw, h / draw->height * draw->vh,
        draw->z, draw->image_id};
    return 1;
}

const char *canvas_image_retain(const cleartty_render_state *snapshot, canvas_image_refs **out) {
    const stl_allocator allocator = cleartty_heap_allocator();
    void *storage = NULL;
    size_t bytes = 0;
    cleartty_status status = array_allocate(allocator, 1, sizeof(canvas_image_refs), &storage, &bytes);
    canvas_image_refs *refs = storage;
    if (status != CLEARTTY_OK) return cleartty_status_string(status);
    for (size_t i = 0; i < snapshot->images.count; ++i) {
        status = cleartty_image_draw_append(&refs->list, &snapshot->images.draws[i]);
        if (status != CLEARTTY_OK) {
            canvas_image_release(refs);
            return cleartty_status_string(status);
        }
    }
    *out = refs;
    return NULL;
}

void canvas_image_release(canvas_image_refs *refs) {
    if (!refs) return;
    const stl_allocator allocator = cleartty_heap_allocator();
    cleartty_image_draw_clear(&refs->list);
    allocator.deallocate(allocator.context, refs, sizeof(*refs));
}
