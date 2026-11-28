#ifndef CLEARTTY_IMAGE_INTERNAL_H
#define CLEARTTY_IMAGE_INTERNAL_H
#include <cleartty/image.h>
#include <cleartty/screen.h>
#include <core/vstr.h>
#include "../common/image_codec.h"

typedef struct gty_image_store gty_image_store;
typedef gty_status (*gty_image_reply_fn)(void *, const uint8_t *, size_t);
gty_status gty_images_command(gty_screen *screen, vstr command,
    void *context, gty_image_reply_fn reply, void *source_context, gty_image_read_fn reader);
void gty_images_destroy(gty_image_store *store);
void gty_images_cancel(gty_image_store *store);
void gty_images_clear(gty_screen *screen, bool all);
void gty_images_scroll(gty_screen *screen, uint32_t top, uint32_t bottom,
    uint32_t count, bool down, bool history);
gty_status gty_images_clone(stl_allocator allocator, const gty_image_store *source, gty_image_store **out);
gty_status gty_images_snapshot(gty_screen *screen, gty_image_draw_list *list);
gty_status gty_images_advance(gty_screen *screen, uint64_t now_ms, uint32_t *out_delay);
/* Reflow points are logical primary-history rows. No allocation/mutation of source. */
size_t gty_images_points(const gty_screen *screen, uint32_t *rows, uint32_t *cols);
void gty_images_map_points(gty_screen *screen, const int64_t *rows, const uint32_t *cols);
#endif
