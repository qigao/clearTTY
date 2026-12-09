#ifndef CLEARTTY_IMAGE_INTERNAL_H
#define CLEARTTY_IMAGE_INTERNAL_H
#include <cleartty/image.h>
#include <cleartty/screen.h>
#include <core/vstr.h>
#include "../common/image_codec.h"

typedef struct cleartty_image_store cleartty_image_store;
typedef cleartty_status (*image_reply_fn)(void *, const uint8_t *, size_t);
cleartty_status images_command(cleartty_screen *screen, vstr command,
    void *context, image_reply_fn reply, void *source_context, cleartty_image_read_fn reader);
void images_destroy(cleartty_image_store *store);
void images_cancel(cleartty_image_store *store);
void images_clear(cleartty_screen *screen, bool all);
void images_scroll(cleartty_screen *screen, uint32_t top, uint32_t bottom,
    uint32_t count, bool down, bool history);
cleartty_status images_clone(stl_allocator allocator, const cleartty_image_store *source, cleartty_image_store **out);
cleartty_status images_snapshot(cleartty_screen *screen, cleartty_image_draw_list *list);
cleartty_status images_advance(cleartty_screen *screen, uint64_t now_ms, uint32_t *out_delay);
/* Reflow points are logical primary-history rows. No allocation/mutation of source. */
size_t images_points(const cleartty_screen *screen, uint32_t *rows, uint32_t *cols);
void images_map_points(cleartty_screen *screen, const int64_t *rows, const uint32_t *cols);
#endif
