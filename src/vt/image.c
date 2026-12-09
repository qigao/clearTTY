#include "image_internal.h"
#include "../common/allocation_internal.h"
#include "../common/owned_bytes_internal.h"
#include <core/fmt.h>
#include <cstl/vec_alloc.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <float.h>
#include "../common/base64.h"

enum { IMAGE_ENCODED_BYTES = 24 * 1024 * 1024,
       IMAGE_CHUNK_BYTES = 4096,
       IMAGE_PIN = 0, IMAGE_VIRTUAL = 1, IMAGE_RELATIVE = 2,
       IMAGE_MAX_DEPTH = 16 };
typedef struct image_budget { stl_allocator allocator; atomic_uint references; atomic_size_t bytes; } image_budget;
struct cleartty_image_pixels {
    stl_allocator allocator;
    size_t bytes;
    atomic_uint references;
    image_budget *budget;
    uint32_t width, height;
    uint8_t *data;
};
typedef struct image_frame { cleartty_image_pixels *pixels; uint32_t gap; } image_frame;
typedef struct image_animation {
    stl_allocator allocator;
    image_frame frames[CLEARTTY_IMAGE_MAX_FRAMES];
    uint32_t count, current, state, loops, limit;
    uint64_t shown_at;
    bool waiting;
} image_animation;
typedef struct image_entry {
    uint32_t id, number;
    bool alternate;
    /* Owns pixels for static images; borrows frames[current] for animations. */
    cleartty_image_pixels *pixels;
    image_animation *animation;
} image_entry;
typedef struct image_placement {
    bool used, alternate;
    uint32_t slot, id;
    int64_t row;
    uint32_t col, x, y, w, h, columns, rows, offset_x, offset_y;
    int32_t z;
    float clip_top, clip_bottom; /* Retained crop in rows relative to the anchor. */
    uint32_t kind, parent;
    int32_t relative_x, relative_y;
} image_placement;
typedef struct image_command { uint32_t values[52]; uint64_t present; } image_command;
struct cleartty_image_store {
    stl_allocator allocator;
    image_budget *budget;
    image_entry images[CLEARTTY_IMAGE_MAX_IMAGES];
    image_placement placements[CLEARTTY_IMAGE_MAX_PLACEMENTS];
    image_command pending;
    vec_alloc_t *encoded;
    bool loading, alternate;
    uint32_t next_id;
};
typedef struct image_origin { double x, y; bool present; } image_origin;
static cleartty_status images_origins(cleartty_screen *screen, image_origin *origins, cleartty_image_draw_list *list);

static vstr image_encoded_view(const vec_alloc_t *encoded) {
    if (encoded==NULL) return vstr_from_buf(NULL,0u);
    const vec_t *view=vec_alloc_view(encoded);
    return vstr_from_buf(vec_data_const(view),vec_size(view)-1u);
}
/* Vec growth is transactional. Do not retain data pointers over resize or
 * publish an initial owner until its byte/NUL storage is fully admitted. */
static cleartty_status image_encoded_append(stl_allocator allocator,vec_alloc_t **encoded,vstr data) {
    size_t length=image_encoded_view(*encoded).len;
    if (data.len>IMAGE_ENCODED_BYTES-length) return CLEARTTY_CAPACITY_EXCEEDED;
    vec_alloc_t *candidate=*encoded;
    stl_status status=STL_OK;
    if (candidate==NULL)
        status=vec_alloc_new_bytes(1u,_Alignof(unsigned char),IMAGE_ENCODED_BYTES+1u,&allocator,&candidate);
    if (status==STL_OK) status=vec_alloc_resize(candidate,length+data.len+1u);
    if (status!=STL_OK) {
        if (*encoded==NULL) vec_alloc_destroy(candidate);
        return status_from_allocation(status);
    }
    unsigned char *target=vec_alloc_at(candidate,length);
    if (data.len!=0u) memcpy(target,data.data,data.len);
    target[data.len]=0u; *encoded=candidate; return CLEARTTY_OK;
}

static void budget_release(image_budget *budget) {
    if (atomic_fetch_sub_explicit(&budget->references, 1u, memory_order_acq_rel) == 1u) {
        stl_allocator allocator = budget->allocator;
        allocator.deallocate(allocator.context, budget, sizeof(*budget));
    }
}
static bool budget_reserve(image_budget *budget, size_t bytes) {
    size_t previous = atomic_load_explicit(&budget->bytes, memory_order_relaxed);
    do {
        if (previous > CLEARTTY_IMAGE_STORE_BYTES - bytes) return false;
    } while (!atomic_compare_exchange_weak_explicit(&budget->bytes, &previous,
        previous + bytes, memory_order_relaxed, memory_order_relaxed));
    return true;
}
static void pixels_release(cleartty_image_pixels *pixels) {
    if (pixels != NULL && atomic_fetch_sub_explicit(&pixels->references, 1u, memory_order_acq_rel) == 1u) {
        stl_allocator allocator = pixels->allocator;
        image_budget *budget = pixels->budget; size_t bytes = pixels->bytes;
        allocator.deallocate(allocator.context, pixels->data, bytes);
        allocator.deallocate(allocator.context, pixels, sizeof(*pixels));
        atomic_fetch_sub_explicit(&budget->bytes, bytes, memory_order_relaxed);
        budget_release(budget);
    }
}
static void image_entry_release(image_entry *entry) {
    if (entry->animation != NULL) {
        for (uint32_t i = 0u; i < entry->animation->count; ++i)
            pixels_release(entry->animation->frames[i].pixels);
        stl_allocator allocator = entry->animation->allocator;
        allocator.deallocate(allocator.context, entry->animation, sizeof(*entry->animation));
    } else pixels_release(entry->pixels);
    *entry = (image_entry){0};
}
const uint8_t *cleartty_image_pixels_data(const cleartty_image_pixels *pixels, uint32_t *width, uint32_t *height) {
    if (pixels == NULL || width == NULL || height == NULL) return NULL;
    *width = pixels->width; *height = pixels->height; return pixels->data;
}
cleartty_status cleartty_image_draw_append(cleartty_image_draw_list *list, const cleartty_image_draw *draw) {
    if (list == NULL || draw == NULL || draw->pixels == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (list->count >= CLEARTTY_IMAGE_MAX_DRAWS) return CLEARTTY_CAPACITY_EXCEEDED;
    /* At most the bounded store/snapshot/draw references; cannot approach UINT_MAX. */
    atomic_fetch_add_explicit(&draw->pixels->references, 1u, memory_order_relaxed);
    list->draws[list->count++] = *draw; return CLEARTTY_OK;
}
void cleartty_image_draw_clear(cleartty_image_draw_list *list) {
    if (list == NULL) return;
    for (size_t i = 0u; i < list->count; ++i) pixels_release(list->draws[i].pixels);
    list->count = 0u;
}
void images_cancel(cleartty_image_store *store) {
    if (store == NULL) return;
    vec_alloc_destroy(store->encoded); store->encoded = NULL; store->loading = false;
}
void images_destroy(cleartty_image_store *store) {
    if (store == NULL) return;
    for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_IMAGES; ++i) image_entry_release(&store->images[i]);
    images_cancel(store); budget_release(store->budget);
    stl_allocator allocator = store->allocator;
    allocator.deallocate(allocator.context, store, sizeof(*store));
}
static cleartty_status images_ensure(cleartty_screen *screen) {
    cleartty_image_store *store;
    if (screen->images != NULL) return CLEARTTY_OK;
    stl_allocator allocator = screen->_allocator;
    void *storage = NULL; size_t bytes;
    cleartty_status status = array_allocate(allocator, 1u, sizeof(*store), &storage, &bytes);
    if (status != CLEARTTY_OK) return status;
    store = storage; store->allocator = allocator; storage = NULL;
    status = array_allocate(allocator, 1u, sizeof(*store->budget), &storage, &bytes);
    if (status != CLEARTTY_OK) { allocator.deallocate(allocator.context, store, sizeof(*store)); return status; }
    store->budget = storage; store->budget->allocator = allocator;
    atomic_init(&store->budget->references, 1u); atomic_init(&store->budget->bytes, 0u);
    store->next_id = 1u; screen->images = store; return CLEARTTY_OK;
}
static void placement_remove(cleartty_image_store *store, size_t target) {
    bool removed[CLEARTTY_IMAGE_MAX_PLACEMENTS] = {false};
    bool child_images[CLEARTTY_IMAGE_MAX_IMAGES] = {false};
    removed[target] = true;
    for (size_t pass = 0u; pass < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++pass) {
        bool changed = false;
        for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++i) {
            const image_placement *p = &store->placements[i];
            if (p->used && !removed[i] && p->kind == IMAGE_RELATIVE && removed[p->parent]) {
                removed[i] = true; child_images[p->slot] = true; changed = true;
            }
        }
        if (!changed) break;
    }
    for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++i) if (removed[i]) store->placements[i].used = false;
    for (size_t image = 0u; image < CLEARTTY_IMAGE_MAX_IMAGES; ++image) if (child_images[image]) {
        bool referenced = false;
        for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++i)
            if (store->placements[i].used && store->placements[i].slot == image) referenced = true;
        if (!referenced) {
            image_entry_release(&store->images[image]);
        }
    }
}
static void image_remove(cleartty_image_store *store, size_t slot) {
    for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++i)
        if (store->placements[i].used && store->placements[i].slot == slot) placement_remove(store, i);
    image_entry_release(&store->images[slot]);
}
static void placement_extent(const cleartty_screen *screen, const image_placement *p,
    double *width, double *height) {
    *width = p->columns != 0u ? (double)p->columns * screen->cell_width : p->w;
    *height = p->rows != 0u ? (double)p->rows * screen->cell_height : p->h;
    if (p->columns == 0u && p->rows != 0u) *width = *height * p->w / p->h;
    if (p->rows == 0u && p->columns != 0u) *height = *width * p->h / p->w;
}
void images_clear(cleartty_screen *screen, bool all) {
    cleartty_image_store *store = screen->images;
    if (store == NULL) return;
    images_cancel(store);
    if (all || screen->alternate_active) {
        for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_IMAGES; ++i)
            if (store->images[i].pixels != NULL && (all || store->images[i].alternate)) image_remove(store, i);
    } else {
        for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++i) {
            image_placement *p = &store->placements[i];
            double width, height;
            if (!p->used || p->alternate || p->kind != IMAGE_PIN) continue;
            placement_extent(screen, p, &width, &height);
            if ((double)p->row + (height + p->offset_y) / screen->cell_height > 0.0 && p->row < screen->rows) placement_remove(store, i);
        }
    }
}
static unsigned image_key_index(char key) { return key >= 'a' && key <= 'z' ? (unsigned)(key - 'a') : 26u + (unsigned)(key - 'A'); }
static bool image_command_has_key(const image_command *cmd, char key) { return (cmd->present & (UINT64_C(1) << image_key_index(key))) != 0u; }
static uint32_t image_command_value(const image_command *cmd, char key, uint32_t omitted) {
    return image_command_has_key(cmd, key) ? cmd->values[image_key_index(key)] : omitted;
}
static cleartty_status image_parse(vstr text, image_command *cmd, vstr *data) {
    size_t pos = 0u;
    *cmd = (image_command){0}; *data = vstr_from_buf("", 0u);
    while (pos < text.len && text.data[pos] != ';') {
        char key = text.data[pos++];
        size_t start;
        uint64_t value = 0u;
        bool negative = false;
        if (!((key >= 'a' && key <= 'z') || (key >= 'A' && key <= 'Z')) ||
            pos == text.len || text.data[pos++] != '=' || image_command_has_key(cmd, key)) return CLEARTTY_INVALID_DATA;
        start = pos;
        if (pos < text.len && text.data[pos] == '-') { negative = true; ++pos; }
        if (pos == text.len) return CLEARTTY_INVALID_DATA;
        if (!negative && (text.data[pos] < '0' || text.data[pos] > '9')) {
            value = (uint8_t)text.data[pos++];
        } else {
            size_t digits = pos;
            while (pos < text.len && text.data[pos] >= '0' && text.data[pos] <= '9') {
                value = value * 10u + (unsigned)(text.data[pos++] - '0');
                if (value > UINT32_MAX) return CLEARTTY_INVALID_DATA;
            }
            if (pos == digits) return CLEARTTY_INVALID_DATA;
        }
        bool signed_value = key == 'z' || key == 'H' || key == 'V';
        if (pos == start || (negative && (!signed_value || value > UINT64_C(2147483648))) ||
            (!negative && signed_value && value > INT32_MAX)) return CLEARTTY_INVALID_DATA;
        if (negative) value = (uint32_t)(0u - (uint32_t)value);
        cmd->values[image_key_index(key)] = (uint32_t)value;
        cmd->present |= UINT64_C(1) << image_key_index(key);
        if (pos < text.len && text.data[pos] == ',') { if (++pos == text.len) return CLEARTTY_INVALID_DATA; }
        else if (pos < text.len && text.data[pos] != ';') return CLEARTTY_INVALID_DATA;
    }
    if (pos < text.len) *data = vstr_from_buf(text.data + pos + 1u, text.len - pos - 1u);
    return CLEARTTY_OK;
}
static size_t image_find(const cleartty_screen *screen, const image_command *cmd) {
    size_t found = CLEARTTY_IMAGE_MAX_IMAGES;
    uint32_t id = image_command_value(cmd, 'i', 0u), number = image_command_value(cmd, 'I', 0u);
    const cleartty_image_store *store = screen->images;
    for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_IMAGES; ++i)
        if (store->images[i].pixels != NULL && store->images[i].alternate == screen->alternate_active &&
            ((id != 0u && store->images[i].id == id) || (number != 0u && store->images[i].number == number)))
            if (found == CLEARTTY_IMAGE_MAX_IMAGES || store->images[i].id > store->images[found].id) found = i;
    return found;
}
static cleartty_status animation_ensure(stl_allocator allocator, image_entry *image, uint64_t now) {
    if (image->animation != NULL) return CLEARTTY_OK;
    void *storage = NULL; size_t bytes;
    cleartty_status status = array_allocate(allocator, 1u, sizeof(image_animation), &storage, &bytes);
    if (status != CLEARTTY_OK) return status;
    image_animation *a = storage; a->allocator = allocator;
    a->count = 1u; a->state = 1u; a->shown_at = now;
    a->frames[0].pixels = image->pixels;
    image->animation = a;
    return CLEARTTY_OK;
}
static uint64_t animation_duration(const image_animation *a) {
    uint64_t duration = 0u;
    for (uint32_t i = 0u; i < a->count; ++i) duration += a->frames[i].gap;
    return duration;
}
static cleartty_status animation_tick(image_animation *a, uint64_t now, uint32_t *delay) {
    uint64_t duration = animation_duration(a);
    *delay = UINT32_MAX;
    if (a->state == 1u || a->waiting || duration == 0u) return CLEARTTY_OK;
    uint64_t elapsed = now - a->shown_at;
    /* At frame zero whole cycles can be skipped arithmetically. Before/after
     * that point each frame is visited at most once, even after years asleep. */
    for (;;) {
        if (a->current == 0u && a->state == 3u && elapsed >= duration) {
            uint64_t cycles = elapsed / duration;
            if (a->limit != 0u && cycles >= a->limit - a->loops) {
                a->current = a->count - 1u; a->loops = a->limit;
                a->state = 1u; return CLEARTTY_OK;
            }
            if (a->limit != 0u) a->loops += (uint32_t)cycles;
            a->shown_at += cycles * duration; elapsed %= duration;
        }
        uint32_t gap = a->frames[a->current].gap;
        if (elapsed < gap) {
            uint32_t remaining = gap - (uint32_t)elapsed;
            if (now > UINT64_MAX - remaining) return CLEARTTY_CAPACITY_EXCEEDED;
            *delay = remaining; return CLEARTTY_OK;
        }
        elapsed -= gap; a->shown_at += gap;
        if (a->current + 1u < a->count) ++a->current;
        else if (a->state == 2u) { a->waiting = true; return CLEARTTY_OK; }
        else {
            if (a->limit != 0u && ++a->loops == a->limit) {
                a->state = 1u; return CLEARTTY_OK;
            }
            a->current = 0u;
        }
    }
}
cleartty_status images_advance(cleartty_screen *screen, uint64_t now, uint32_t *out_delay) {
    *out_delay = UINT32_MAX;
    if (screen->images == NULL) return CLEARTTY_OK;
    for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_IMAGES; ++i) {
        image_entry *image = &screen->images->images[i];
        if (image->animation == NULL) continue;
        image_animation candidate = *image->animation;
        uint32_t delay;
        cleartty_status status = animation_tick(&candidate, now, &delay);
        if (status != CLEARTTY_OK) return status;
        *image->animation = candidate;
        if (image->pixels != candidate.frames[candidate.current].pixels) {
            image->pixels = candidate.frames[candidate.current].pixels;
            if (image->alternate == screen->alternate_active) cleartty_screen_mark_all_dirty(screen);
        }
        if (image->alternate == screen->alternate_active && delay < *out_delay) *out_delay = delay;
    }
    return CLEARTTY_OK;
}
static cleartty_status frame_canvas(cleartty_image_store *store, const cleartty_image_pixels *root,
    const cleartty_image_pixels *base, uint32_t background, cleartty_image_pixels **out) {
    size_t bytes = (size_t)root->width * root->height * 4u;
    *out = NULL;
    if (!budget_reserve(store->budget, bytes)) return CLEARTTY_CAPACITY_EXCEEDED;
    void *storage = NULL, *buffer = NULL; size_t allocated;
    stl_allocator allocator = store->allocator;
    cleartty_status status = array_allocate(allocator, 1u, sizeof(cleartty_image_pixels), &storage, &allocated);
    if (status == CLEARTTY_OK) status = array_allocate(allocator, bytes, 1u, &buffer, &allocated);
    if (status != CLEARTTY_OK) {
        if (storage != NULL) allocator.deallocate(allocator.context, storage, sizeof(cleartty_image_pixels));
        atomic_fetch_sub_explicit(&store->budget->bytes, bytes, memory_order_relaxed);
        return status;
    }
    cleartty_image_pixels *p = storage; uint8_t *data = buffer;
    p->allocator = allocator; p->bytes = bytes;
    if (base != NULL) memcpy(data, base->data, bytes);
    else for (size_t i = 0u; i < bytes; i += 4u) {
        data[i] = (uint8_t)(background >> 24u); data[i + 1u] = (uint8_t)(background >> 16u);
        data[i + 2u] = (uint8_t)(background >> 8u); data[i + 3u] = (uint8_t)background;
    }
    atomic_init(&p->references, 1u); p->budget = store->budget;
    atomic_fetch_add_explicit(&store->budget->references, 1u, memory_order_relaxed);
    p->width = root->width; p->height = root->height; p->data = data; *out = p; return CLEARTTY_OK;
}
static void frame_blend(uint8_t *dst, const uint8_t *src, bool replace) {
    if (replace) { memcpy(dst, src, 4u); return; }
    uint32_t sa = src[3], da = dst[3], alpha = sa * 255u + da * (255u - sa);
    if (alpha == 0u) { memset(dst, 0, 4u); return; }
    for (size_t c = 0u; c < 3u; ++c)
        dst[c] = (uint8_t)((src[c] * sa * 255u + dst[c] * da * (255u - sa) + alpha / 2u) / alpha);
    dst[3] = (uint8_t)((alpha + 127u) / 255u);
}
static void frame_rect(cleartty_image_pixels *dst, const uint8_t *src, uint32_t stride,
    uint32_t width, uint32_t height, uint32_t dx, uint32_t dy, bool replace) {
    /* Upload rectangles clip at the canvas edge; composition validates bounds. */
    if (dx >= dst->width || dy >= dst->height) return;
    if (width > dst->width - dx) width = dst->width - dx;
    if (height > dst->height - dy) height = dst->height - dy;
    for (uint32_t y = 0u; y < height; ++y) for (uint32_t x = 0u; x < width; ++x)
        frame_blend(dst->data + ((size_t)(dy + y) * dst->width + dx + x) * 4u,
            src + ((size_t)y * stride + x) * 4u, replace);
}
static void frame_commit(cleartty_screen *screen, image_entry *image,
    uint32_t index, cleartty_image_pixels *pixels) {
    image_animation *a = image->animation;
    pixels_release(a->frames[index].pixels); a->frames[index].pixels = pixels;
    if (index == a->current) {
        image->pixels = pixels; a->shown_at = screen->clock_ms;
        cleartty_screen_mark_all_dirty(screen);
    }
}
static cleartty_status frame_upload(cleartty_screen *screen, image_entry *image,
    const image_command *cmd, const uint8_t *data, uint32_t width, uint32_t height, uint32_t *number) {
    uint32_t count = image->animation != NULL ? image->animation->count : 1u;
    uint32_t r = image_command_value(cmd, 'r', 0u), c = image_command_value(cmd, 'c', 0u), mode = image_command_value(cmd, 'X', 0u);
    bool append = r == 0u || r == count + 1u;
    if (r > count + 1u || mode > 1u || width > image->pixels->width || height > image->pixels->height ||
        (append && c > count)) return CLEARTTY_INVALID_DATA;
    if (append && count == CLEARTTY_IMAGE_MAX_FRAMES) return CLEARTTY_CAPACITY_EXCEEDED;
    cleartty_status status = animation_ensure(screen->images->allocator, image, screen->clock_ms);
    if (status != CLEARTTY_OK) return status;
    image_animation *a = image->animation;
    uint32_t index = append ? count : r - 1u;
    const cleartty_image_pixels *base = append ? (c == 0u ? NULL : a->frames[c - 1u].pixels) : a->frames[index].pixels;
    cleartty_image_pixels *pixels;
    status = frame_canvas(screen->images, image->pixels, base, image_command_value(cmd, 'Y', 0u), &pixels);
    if (status != CLEARTTY_OK) return status;
    uint64_t old_duration = animation_duration(a);
    frame_rect(pixels, data, width, width, height, image_command_value(cmd, 'x', 0u), image_command_value(cmd, 'y', 0u), mode == 1u);
    int32_t gap = (int32_t)image_command_value(cmd, 'z', 0u);
    if (append) {
        a->frames[index] = (image_frame){pixels, gap == 0 ? 40u : gap > 0 ? (uint32_t)gap : 0u};
        ++a->count;
        if (a->waiting && a->state == 2u) {
            a->current = index; a->waiting = false; image->pixels = pixels;
            a->shown_at = screen->clock_ms; cleartty_screen_mark_all_dirty(screen);
        }
    } else {
        if (gap != 0) a->frames[index].gap = gap > 0 ? (uint32_t)gap : 0u;
        frame_commit(screen, image, index, pixels);
    }
    if (old_duration == 0u) a->shown_at = screen->clock_ms;
    *number = index + 1u; return CLEARTTY_OK;
}
static cleartty_status animation_control(cleartty_screen *screen, image_entry *image,
    const image_command *cmd) {
    uint32_t count = image->animation != NULL ? image->animation->count : 1u;
    uint32_t r = image_command_value(cmd, 'r', 0u), c = image_command_value(cmd, 'c', 0u), state = image_command_value(cmd, 's', 0u);
    int32_t gap = (int32_t)image_command_value(cmd, 'z', 0u);
    if (r > count || c > count || state > 3u || (gap != 0 && r == 0u)) return CLEARTTY_INVALID_DATA;
    cleartty_status status = animation_ensure(screen->images->allocator, image, screen->clock_ms);
    if (status != CLEARTTY_OK) return status;
    image_animation *a = image->animation;
    bool zero_duration = animation_duration(a) == 0u;
    if (r != 0u && gap != 0) a->frames[r - 1u].gap = gap > 0 ? (uint32_t)gap : 0u;
    if (c != 0u) {
        a->current = c - 1u; image->pixels = a->frames[a->current].pixels;
        a->waiting = false; a->shown_at = screen->clock_ms; cleartty_screen_mark_all_dirty(screen);
    }
    if (state != 0u) {
        if (state != a->state) {
            if (a->state == 1u) a->loops = 0u;
            a->shown_at = screen->clock_ms; a->waiting = false;
        }
        a->state = state;
        if (state == 1u) { a->loops = 0u; a->waiting = false; }
    }
    uint32_t loops = image_command_value(cmd, 'v', 0u);
    if (loops != 0u) { a->limit = loops - 1u; a->loops = 0u; }
    if (zero_duration || (r != 0u && r - 1u == a->current && gap != 0)) a->shown_at = screen->clock_ms;
    return CLEARTTY_OK;
}
static cleartty_status frame_compose(cleartty_screen *screen, image_entry *image,
    const image_command *cmd, const char **failure) {
    uint32_t r = image_command_value(cmd, 'r', 0u), c = image_command_value(cmd, 'c', 0u);
    uint32_t count = image->animation != NULL ? image->animation->count : 1u;
    if (r == 0u || c == 0u || r > count || c > count) {
        *failure = "ENOENT:frame not found"; return CLEARTTY_INVALID_DATA;
    }
    uint32_t width = image->pixels->width, height = image->pixels->height;
    uint32_t w = image_command_value(cmd, 'w', width), h = image_command_value(cmd, 'h', height);
    if (w == 0u) w = width;
    if (h == 0u) h = height;
    uint32_t sx = image_command_value(cmd, 'X', 0u), sy = image_command_value(cmd, 'Y', 0u);
    uint32_t dx = image_command_value(cmd, 'x', 0u), dy = image_command_value(cmd, 'y', 0u), mode = image_command_value(cmd, 'C', 0u);
    if (mode > 1u || w == 0u || h == 0u || sx >= width || dx >= width || sy >= height || dy >= height ||
        w > width - sx || w > width - dx || h > height - sy || h > height - dy ||
        (r == c && sx < (uint64_t)dx + w && dx < (uint64_t)sx + w && sy < (uint64_t)dy + h && dy < (uint64_t)sy + h))
        return CLEARTTY_INVALID_DATA;
    cleartty_status status = animation_ensure(screen->images->allocator, image, screen->clock_ms);
    if (status != CLEARTTY_OK) return status;
    image_animation *a = image->animation;
    cleartty_image_pixels *pixels;
    status = frame_canvas(screen->images, image->pixels, a->frames[c - 1u].pixels, 0u, &pixels);
    if (status != CLEARTTY_OK) return status;
    const uint8_t *src = a->frames[r - 1u].pixels->data + ((size_t)sy * width + sx) * 4u;
    frame_rect(pixels, src, width, w, h, dx, dy, mode == 1u);
    frame_commit(screen, image, c - 1u, pixels); return CLEARTTY_OK;
}
static cleartty_status frame_delete(cleartty_screen *screen, const image_command *cmd, bool release) {
    images_cancel(screen->images);
    size_t slot = image_find(screen, cmd);
    if (slot == CLEARTTY_IMAGE_MAX_IMAGES) return CLEARTTY_INVALID_DATA;
    image_entry *image = &screen->images->images[slot];
    image_animation *a = image->animation;
    uint32_t count = a != NULL ? a->count : 1u, r = image_command_value(cmd, 'r', 1u);
    if (r == 0u) r = 1u;
    if (r > count) return CLEARTTY_INVALID_DATA;
    if (count == 1u) {
        if (release) { image_remove(screen->images, slot); cleartty_screen_mark_all_dirty(screen); }
        return CLEARTTY_OK;
    }
    pixels_release(a->frames[r - 1u].pixels);
    memmove(&a->frames[r - 1u], &a->frames[r], (count - r) * sizeof(a->frames[0]));
    a->frames[--a->count] = (image_frame){0};
    if (a->current >= r) --a->current;
    else if (a->current == r - 1u && a->current == a->count) --a->current;
    image->pixels = a->frames[a->current].pixels; a->shown_at = screen->clock_ms;
    a->waiting = false; a->loops = 0u;
    cleartty_screen_mark_all_dirty(screen); return CLEARTTY_OK;
}
static size_t parent_find(const cleartty_screen *screen, uint32_t image, uint32_t placement) {
    for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++i) {
        const image_placement *p = &screen->images->placements[i];
        if (p->used && p->alternate == screen->alternate_active && p->id == placement &&
            screen->images->images[p->slot].id == image) return i;
    }
    return CLEARTTY_IMAGE_MAX_PLACEMENTS;
}
static cleartty_status placement_validate_graph(const cleartty_image_store *store,
    size_t target, const image_placement *candidate, const char **failure) {
    for (size_t start = 0u; start < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++start) {
        bool visited[CLEARTTY_IMAGE_MAX_PLACEMENTS] = {false};
        size_t current = start, depth = 0u;
        const image_placement *p = current == target ? candidate : &store->placements[current];
        if (!p->used || p->alternate != candidate->alternate) continue;
        while (p->kind == IMAGE_RELATIVE) {
            if (visited[current]) { *failure = "ECYCLE:relative placement cycle"; return CLEARTTY_INVALID_DATA; }
            visited[current] = true; ++depth; current = p->parent;
            if (current >= CLEARTTY_IMAGE_MAX_PLACEMENTS) return CLEARTTY_INVALID_STATE;
            p = current == target ? candidate : &store->placements[current];
            if (!p->used || p->alternate != candidate->alternate) return CLEARTTY_INVALID_STATE;
        }
        if (depth > IMAGE_MAX_DEPTH) { *failure = "ETOODEEP:relative placement depth"; return CLEARTTY_CAPACITY_EXCEEDED; }
    }
    return CLEARTTY_OK;
}
static cleartty_status image_place(cleartty_screen *screen, const image_command *cmd, size_t slot, const char **failure) {
    cleartty_image_store *store = screen->images;
    cleartty_image_pixels *pixels = store->images[slot].pixels;
    image_placement p = {0};
    size_t target = CLEARTTY_IMAGE_MAX_PLACEMENTS;
    double width, height;
    uint32_t move_rows;
    if (screen->cell_width == 0u || screen->cell_height == 0u ||
        screen->cell_width > CLEARTTY_IMAGE_MAX_DIMENSION || screen->cell_height > CLEARTTY_IMAGE_MAX_DIMENSION) return CLEARTTY_INVALID_STATE;
    p.slot = (uint32_t)slot; p.used = true; p.alternate = screen->alternate_active;
    p.id = store->images[slot].id == 0u ? 0u : image_command_value(cmd, 'p', 0u); p.row = screen->cursor_row;
    p.col = screen->cursor_col < screen->cols ? screen->cursor_col : screen->cols - 1u;
    p.x = image_command_value(cmd, 'x', 0u); p.y = image_command_value(cmd, 'y', 0u);
    if (p.x >= pixels->width || p.y >= pixels->height) return CLEARTTY_INVALID_DATA;
    p.w = image_command_value(cmd, 'w', pixels->width - p.x); p.h = image_command_value(cmd, 'h', pixels->height - p.y);
    if (p.w == 0u) p.w = pixels->width - p.x;
    if (p.h == 0u) p.h = pixels->height - p.y;
    if (p.w > pixels->width - p.x) p.w = pixels->width - p.x;
    if (p.h > pixels->height - p.y) p.h = pixels->height - p.y;
    p.columns = image_command_value(cmd, 'c', 0u); p.rows = image_command_value(cmd, 'r', 0u);
    p.offset_x = image_command_value(cmd, 'X', 0u); p.offset_y = image_command_value(cmd, 'Y', 0u);
    p.z = (int32_t)image_command_value(cmd, 'z', 0u);
    p.kind = image_command_value(cmd, 'U', 0u) != 0u ? IMAGE_VIRTUAL :
        image_command_value(cmd, 'P', 0u) != 0u ? IMAGE_RELATIVE : IMAGE_PIN;
    p.relative_x = (int32_t)image_command_value(cmd, 'H', 0u); p.relative_y = (int32_t)image_command_value(cmd, 'V', 0u);
    if (image_command_value(cmd, 'U', 0u) > 1u ||
        (p.kind == IMAGE_VIRTUAL && (store->images[slot].id == 0u || image_command_value(cmd, 'P', 0u) != 0u)) ||
        (image_command_value(cmd, 'P', 0u) == 0u && (image_command_value(cmd, 'Q', 0u) != 0u || p.relative_x != 0 || p.relative_y != 0)))
        return CLEARTTY_INVALID_DATA;
    if (p.kind == IMAGE_RELATIVE) {
        size_t parent = parent_find(screen, image_command_value(cmd, 'P', 0u), image_command_value(cmd, 'Q', 0u));
        if (parent == CLEARTTY_IMAGE_MAX_PLACEMENTS) { *failure = "ENOPARENT:placement not found"; return CLEARTTY_INVALID_DATA; }
        p.parent = (uint32_t)parent;
    }
    p.clip_top = -FLT_MAX; p.clip_bottom = FLT_MAX;
    if (p.columns > (double)CLEARTTY_MAX_SCREEN_COLS || p.rows > (double)CLEARTTY_MAX_SCREEN_ROWS ||
        p.offset_x >= screen->cell_width || p.offset_y >= screen->cell_height ||
        image_command_value(cmd, 'C', 0u) > 1u) return CLEARTTY_INVALID_DATA;
    for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++i) {
        if (store->placements[i].used && store->placements[i].slot == slot && p.id != 0u &&
            store->placements[i].id == p.id) { target = i; break; }
        if (!store->placements[i].used && target == CLEARTTY_IMAGE_MAX_PLACEMENTS) target = i;
    }
    if (target == CLEARTTY_IMAGE_MAX_PLACEMENTS) return CLEARTTY_CAPACITY_EXCEEDED;
    placement_extent(screen, &p, &width, &height);
    if (width / screen->cell_width > (double)CLEARTTY_MAX_SCREEN_COLS || height / screen->cell_height > (double)CLEARTTY_MAX_SCREEN_ROWS)
        return CLEARTTY_CAPACITY_EXCEEDED;
    if (p.kind == IMAGE_VIRTUAL) {
        if (p.columns == 0u) p.columns = (p.w + screen->cell_width - 1u) / screen->cell_width;
        if (p.rows == 0u) p.rows = (p.h + screen->cell_height - 1u) / screen->cell_height;
    }
    cleartty_status graph_status = placement_validate_graph(store, target, &p, failure);
    if (graph_status != CLEARTTY_OK) return graph_status;
    store->placements[target] = p;
    move_rows = (uint32_t)ceil((height + p.offset_y) / screen->cell_height);
    if (p.kind == IMAGE_PIN && image_command_value(cmd, 'C', 0u) == 0u) {
        uint32_t target_col = p.col + (uint32_t)ceil((width + p.offset_x) / screen->cell_width);
        bool wrap = target_col >= screen->cols;
        uint32_t lines = move_rows - 1u + (wrap ? 1u : 0u);
        for (uint32_t i = 0u; i < lines; ++i) cleartty_screen_line_feed(screen);
        cleartty_screen_set_cursor(screen, screen->cursor_row, wrap ? 0u : target_col);
    }
    cleartty_screen_mark_all_dirty(screen); return CLEARTTY_OK;
}
static cleartty_status image_delete(cleartty_screen *screen, const image_command *cmd) {
    cleartty_image_store *store = screen->images;
    char mode = (char)image_command_value(cmd, 'd', 'a');
    bool release = mode >= 'A' && mode <= 'Z';
    bool selected[CLEARTTY_IMAGE_MAX_IMAGES] = {false};
    size_t found = image_find(screen, cmd);
    image_origin origins[CLEARTTY_IMAGE_MAX_PLACEMENTS] = {0};
    if (release) mode = (char)(mode - 'A' + 'a');
    if (strchr("ainrcpqxyz", mode) == NULL) return CLEARTTY_INVALID_DATA;
    if (mode != 'i' && mode != 'n' && mode != 'r') {
        cleartty_status status = images_origins(screen, origins, NULL);
        if (status != CLEARTTY_OK) return status;
    }
    if ((mode == 'i' || mode == 'n') && found != CLEARTTY_IMAGE_MAX_IMAGES && !image_command_has_key(cmd, 'p')) selected[found] = true;
    if (mode == 'r') for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_IMAGES; ++i)
        if (store->images[i].id >= image_command_value(cmd, 'x', 0u) && store->images[i].id <= image_command_value(cmd, 'y', 0u)) selected[i] = true;
    images_cancel(store);
    for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++i) {
        image_placement *p = &store->placements[i];
        double h, w;
        bool match;
        if (!p->used || p->alternate != screen->alternate_active) continue;
        if ((p->kind == IMAGE_VIRTUAL || !origins[i].present) && mode != 'i' && mode != 'n' && mode != 'r') continue;
        double origin_row = origins[i].y, origin_col = origins[i].x;
        placement_extent(screen, p, &w, &h);
        h = (h + p->offset_y) / screen->cell_height; w = (w + p->offset_x) / screen->cell_width;
        match = mode == 'a' ? origin_row + h > 0.0 && origin_row < screen->rows :
            mode == 'i' || mode == 'n' ? p->slot == found &&
                (!image_command_has_key(cmd, 'p') || p->id == image_command_value(cmd, 'p', 0u)) :
            mode == 'r' ? store->images[p->slot].id >= image_command_value(cmd, 'x', 0u) &&
                store->images[p->slot].id <= image_command_value(cmd, 'y', 0u) :
            mode == 'z' ? p->z == (int32_t)image_command_value(cmd, 'z', 0u) :
            (mode == 'y' || mode == 'x' || mode == 'c' || mode == 'p' || mode == 'q');
        if (match && (mode == 'c' || mode == 'p' || mode == 'q' || mode == 'x' || mode == 'y')) {
            int64_t row = mode == 'c' ? screen->cursor_row : (int64_t)image_command_value(cmd, 'y', 1u) - 1;
            int64_t col = mode == 'c' ? screen->cursor_col : (int64_t)image_command_value(cmd, 'x', 1u) - 1;
            match = (mode == 'x' || ((double)row >= origin_row && (double)row < origin_row + h)) &&
                (mode == 'y' || ((double)col >= origin_col && (double)col < origin_col + w)) &&
                (mode != 'q' || p->z == (int32_t)image_command_value(cmd, 'z', 0u));
        }
        if (match) { selected[p->slot] = true; placement_remove(store, i); }
    }
    if (release) for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_IMAGES; ++i) {
        bool referenced = false;
        if (store->images[i].pixels == NULL || store->images[i].alternate != screen->alternate_active) continue;
        if (!selected[i]) continue;
        for (size_t j = 0u; j < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++j)
            if (store->placements[j].used && store->placements[j].slot == i) referenced = true;
        if (!referenced) image_remove(store, i);
    }
    cleartty_screen_mark_all_dirty(screen); return CLEARTTY_OK;
}
static cleartty_status image_read_source(stl_allocator allocator, vstr encoded, const image_command *cmd,
    void *context, cleartty_image_read_fn reader, uint8_t **pixels, uint32_t *width, uint32_t *height,
    const char **failure) {
    uint32_t format = image_command_value(cmd, 'f', 32u), w = image_command_value(cmd, 's', 0u), h = image_command_value(cmd, 'v', 0u);
    if (format != 24u && format != 32u && format != 100u) return CLEARTTY_INVALID_DATA;
    if (format != 100u && (w == 0u || h == 0u || w > CLEARTTY_IMAGE_MAX_DIMENSION || h > CLEARTTY_IMAGE_MAX_DIMENSION ||
        (size_t)w * h > CLEARTTY_IMAGE_MAX_BYTES / 4u)) return CLEARTTY_INVALID_DATA;
    if (encoded.len == 0u || memchr(encoded.data, 0, encoded.len) != NULL) return CLEARTTY_INVALID_DATA;
    base64_payload decoded={0};
    cleartty_status status=base64_decode(allocator,encoded,CLEARTTY_IMAGE_MAX_SOURCE_BYTES,&decoded);
    if (status!=CLEARTTY_OK) return status;
    cleartty_owned_bytes raw = {0};
    *failure = "EBADF:Failed to read image file";
    if (decoded.bytes.len == 0u || decoded.bytes.len > CLEARTTY_IMAGE_MAX_NAME_BYTES ||
        memchr(decoded.bytes.data, 0, decoded.bytes.len) != NULL) status = CLEARTTY_INVALID_DATA;
    else if (reader == NULL) status = CLEARTTY_DEPENDENCY_ERROR;
    else {
        cleartty_image_source source = {
            vstr_from_buf((const char *)decoded.bytes.data, decoded.bytes.len), image_command_value(cmd, 't', 'd'),
            image_command_value(cmd, 'O', 0u), image_command_value(cmd, 'S', 0u),
            format == 100u || image_command_has_key(cmd, 'o') ? 0u : w * h * (format == 24u ? 3u : 4u)};
        status = reader(allocator,context, &source, &raw);
        if (status == CLEARTTY_OK && (raw.bytes.data == NULL || !owned_bytes_matches(&raw,allocator))) status = CLEARTTY_INVALID_DATA;
        if (status == CLEARTTY_OK && raw.bytes.len > CLEARTTY_IMAGE_MAX_SOURCE_BYTES) status = CLEARTTY_CAPACITY_EXCEEDED;
        if (status == CLEARTTY_OK) {
            *failure = "EINVAL:invalid image command";
            status = image_decode_bytes(allocator, raw.bytes, format, w, h,
                image_command_has_key(cmd, 'o'), 0u, pixels, width, height);
        }
    }
    cleartty_owned_bytes_destroy(&raw); base64_payload_destroy(&decoded); return status;
}

cleartty_status images_command(cleartty_screen *screen, vstr text, void *context, image_reply_fn reply,
    void *source_context, cleartty_image_read_fn reader) {
    image_command cmd;
    cleartty_image_store *store;
    vstr data;
    uint32_t action, quiet, id, number, placement, frame = 0u;
    const char *failure = "EINVAL:invalid image command";
    cleartty_status status = image_parse(text, &cmd, &data);
    if (status != CLEARTTY_OK) return status;
    {
        uint64_t supported = 0u;
        const char *keys = "afqistSvImopxywhcrXYzCdOUPQHVN";
        for (size_t i = 0u; keys[i] != 0; ++i) supported |= UINT64_C(1) << image_key_index(keys[i]);
        if ((cmd.present & ~supported) != 0u) return CLEARTTY_INVALID_DATA;
    }
    status = images_ensure(screen);
    if (status != CLEARTTY_OK) return status;
    store = screen->images; quiet = image_command_value(&cmd, 'q', 0u);
    action = image_command_value(&cmd, 'a', 't');
    if (quiet > 2u || (image_command_has_key(&cmd, 'i') && image_command_has_key(&cmd, 'I'))) return CLEARTTY_INVALID_DATA;
    if (image_command_value(&cmd, 'U', 0u) > 1u) return CLEARTTY_INVALID_DATA;
    /* N=1 is a protocol-defined optional hint. This memory-only profile has
     * neither disk caching nor eviction, so it deliberately ignores that hint. */
    if (image_command_value(&cmd, 'N', 0u) > 1u) return CLEARTTY_INVALID_DATA;
    if (action == 'd') {
        uint32_t mode = image_command_value(&cmd, 'd', 'a');
        if (mode == 'f' || mode == 'F') return frame_delete(screen, &cmd, mode == 'F');
        return image_delete(screen, &cmd);
    }
    if (store->loading) {
        uint64_t allowed = (UINT64_C(1) << image_key_index('m')) | (UINT64_C(1) << image_key_index('q'));
        if (image_command_value(&store->pending, 'a', 't') == 'f') {
            if (action != 'f') return CLEARTTY_INVALID_DATA;
            allowed |= UINT64_C(1) << image_key_index('a');
        }
        if ((cmd.present & ~allowed) != 0u || store->alternate != screen->alternate_active) return CLEARTTY_INVALID_DATA;
        image_command pending=store->pending;
        quiet = image_command_value(&cmd, 'q', image_command_value(&pending, 'q', 0u));
        if (image_command_has_key(&cmd, 'q')) {
            pending.values[image_key_index('q')] = quiet;
            pending.present |= UINT64_C(1) << image_key_index('q');
        }
        pending.values[image_key_index('m')] = image_command_value(&cmd, 'm', 0u);
        cmd = pending; action = image_command_value(&cmd, 'a', 't');
    }
    id = image_command_value(&cmd, 'i', 0u); number = image_command_value(&cmd, 'I', 0u); placement = image_command_value(&cmd, 'p', 0u);
    if (action == 'p' || action == 'a' || action == 'c') {
        size_t slot = image_find(screen, &cmd);
        if (slot == CLEARTTY_IMAGE_MAX_IMAGES) { failure = "ENOENT:image not found"; status = CLEARTTY_INVALID_DATA; }
        else if (data.len != 0u) status = CLEARTTY_INVALID_DATA;
        else {
            id = store->images[slot].id;
            if (action == 'a') status = animation_control(screen, &store->images[slot], &cmd);
            else if (action == 'c') status = frame_compose(screen, &store->images[slot], &cmd, &failure);
            else status = image_place(screen, &cmd, slot, &failure);
        }
    } else if (action == 't' || action == 'T' || action == 'q' || action == 'f') {
        uint8_t *pixels = NULL;
        uint32_t width = 0u, height = 0u;
        size_t slot = CLEARTTY_IMAGE_MAX_IMAGES, bytes;
        uint32_t more = image_command_value(&cmd, 'm', 0u);
        uint32_t medium = image_command_value(&cmd, 't', 'd');
        if (action == 'f' && image_find(screen, &cmd) == CLEARTTY_IMAGE_MAX_IMAGES) {
            failure = "ENOENT:image not found"; status = CLEARTTY_INVALID_DATA; goto respond;
        }
        if ((medium != 'd' && medium != 'f' && medium != 't' && medium != 's') ||
            (medium == 'd' && image_command_value(&cmd, 'O', 0u) != 0u) || (medium != 'd' && more != 0u) || more > 1u || data.len > IMAGE_CHUNK_BYTES ||
            (more != 0u && data.len % 4u != 0u) ||
            (image_command_has_key(&cmd, 'o') && image_command_value(&cmd, 'o', 0u) != 'z')) return CLEARTTY_INVALID_DATA;
        if (medium != 'd') {
            /* Own a NUL-terminated name payload for the Salts Base64 API. */
            cleartty_owned_bytes name={0};
            status=cleartty_owned_bytes_copy(store->allocator,data,IMAGE_CHUNK_BYTES,&name);
            if (status!=CLEARTTY_OK) return status;
            status = image_read_source(store->allocator, name.bytes, &cmd, source_context, reader,
                &pixels, &width, &height, &failure);
            cleartty_owned_bytes_destroy(&name);
        } else {
            status=image_encoded_append(store->allocator,&store->encoded,data);
            if (status!=CLEARTTY_OK) return status;
            store->pending=cmd; store->alternate=screen->alternate_active; store->loading = more != 0u;
            if (store->loading) return CLEARTTY_OK;
            status = image_decode(store->allocator, image_encoded_view(store->encoded),
                image_command_value(&cmd, 'f', 32u), image_command_value(&cmd, 's', 0u), image_command_value(&cmd, 'v', 0u),
                image_command_has_key(&cmd, 'o'), image_command_value(&cmd, 'S', 0u), &pixels, &width, &height);
            images_cancel(store);
        }
        if (status == CLEARTTY_OK && action == 'f') {
            slot = image_find(screen, &cmd); id = store->images[slot].id;
            status = frame_upload(screen, &store->images[slot], &cmd, pixels, width, height, &frame);
        } else if (status == CLEARTTY_OK && action != 'q') {
            cleartty_image_pixels *owned;
            bytes = (size_t)width * height * 4u;
            if (status == CLEARTTY_OK && id != 0u) slot = image_find(screen, &cmd);
            if (status == CLEARTTY_OK && slot == CLEARTTY_IMAGE_MAX_IMAGES)
                for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_IMAGES; ++i)
                    if (store->images[i].pixels == NULL) { slot = i; break; }
            if (status == CLEARTTY_OK && slot == CLEARTTY_IMAGE_MAX_IMAGES) status = CLEARTTY_CAPACITY_EXCEEDED;
            void *storage = NULL; size_t allocated;
            if (status == CLEARTTY_OK) status = array_allocate(store->allocator, 1u, sizeof(*owned), &storage, &allocated);
            owned = storage;
            if (status == CLEARTTY_OK) {
                if (number != 0u) {
                    do {
                        if (store->next_id == 0u) { status = CLEARTTY_CAPACITY_EXCEEDED; break; }
                        id = store->next_id++;
                        image_command probe = {0};
                        probe.present = UINT64_C(1) << image_key_index('i'); probe.values[image_key_index('i')] = id;
                        if (image_find(screen, &probe) == CLEARTTY_IMAGE_MAX_IMAGES) break;
                    } while (true);
                }
                if (status == CLEARTTY_OK && !budget_reserve(store->budget, bytes)) status = CLEARTTY_CAPACITY_EXCEEDED;
                if (status == CLEARTTY_OK) {
                    image_remove(store, slot);
                    atomic_init(&owned->references, 1u); owned->budget = store->budget;
                    owned->allocator = store->allocator; owned->bytes = bytes;
                    atomic_fetch_add_explicit(&store->budget->references, 1u, memory_order_relaxed);
                    owned->width = width; owned->height = height; owned->data = pixels; pixels = NULL;
                    store->images[slot] = (image_entry){id, number, screen->alternate_active, owned, NULL};
                    if (action == 'T') status = image_place(screen, &cmd, slot, &failure);
                    cleartty_screen_mark_all_dirty(screen);
                } else store->allocator.deallocate(store->allocator.context, owned, sizeof(*owned));
            }
        }
        if (pixels != NULL) store->allocator.deallocate(store->allocator.context, pixels, (size_t)width*height*4u);
    } else status = CLEARTTY_INVALID_DATA;
respond:
    if (reply != NULL && !(action == 'a' && status == CLEARTTY_OK) && (id != 0u || number != 0u || action == 'q') && quiet != 2u &&
        !(quiet == 1u && status == CLEARTTY_OK)) {
        char response[160];
        int length;
        const char *message = status == CLEARTTY_OK ? "OK" : strcmp(failure, "EBADF:Failed to read image file") == 0 ? failure :
            status == CLEARTTY_OUT_OF_MEMORY ? "ENOMEM:out of memory" : status == CLEARTTY_CAPACITY_EXCEEDED ?
            (strcmp(failure, "EINVAL:invalid image command") == 0 ? "ENOSPC:image storage full" : failure) : failure;
        if (action == 'f' && number != 0u) length = fmt(response, sizeof(response), "\x1b_Gi={},I={},r={};{}\x1b\\", id, number, frame, message);
        else if (action == 'f') length = fmt(response, sizeof(response), "\x1b_Gi={},r={};{}\x1b\\", id, frame, message);
        else if (number != 0u) length = fmt(response, sizeof(response), "\x1b_Gi={},I={};{}\x1b\\", id, number, message);
        else if (placement != 0u) length = fmt(response, sizeof(response), "\x1b_Gi={},p={};{}\x1b\\", id, placement, message);
        else length = fmt(response, sizeof(response), "\x1b_Gi={};{}\x1b\\", id, message);
        if (length <= 0 || (size_t)length >= sizeof(response)) return CLEARTTY_CAPACITY_EXCEEDED;
        cleartty_status sent = reply(context, (const uint8_t *)response, (size_t)length);
        if (status == CLEARTTY_OK) status = sent;
    }
    return status;
}

void images_scroll(cleartty_screen *screen, uint32_t top, uint32_t bottom,
    uint32_t count, bool down, bool history) {
    cleartty_image_store *store = screen->images;
    if (store == NULL) return;
    for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++i) {
        image_placement *p = &store->placements[i];
        double width, height, end;
        if (!p->used || p->alternate != screen->alternate_active || p->kind != IMAGE_PIN) continue;
        placement_extent(screen, p, &width, &height);
        end = (double)p->row + (height + p->offset_y) / screen->cell_height;
        double visible_start = (double)p->row + p->clip_top;
        double visible_end = (double)p->row + p->clip_bottom;
        if (visible_start < (double)p->row) visible_start = (double)p->row;
        if (visible_end > end) visible_end = end;
        if (history && !down && top == 0u && bottom + 1u == screen->rows) {
            p->row -= count;
            if (end - count <= -(double)screen->history_capacity) placement_remove(store, i);
        } else if (visible_start >= top && visible_end <= bottom + 1.0) {
            p->row += down ? (int64_t)count : -(int64_t)count;
            float clip_top = (float)((int64_t)top - p->row);
            float clip_bottom = (float)((int64_t)bottom + 1 - p->row);
            if (p->clip_top < clip_top) p->clip_top = clip_top;
            if (p->clip_bottom > clip_bottom) p->clip_bottom = clip_bottom;
            if (visible_end + (down ? (double)count : -(double)count) <= top ||
                visible_start + (down ? (double)count : -(double)count) >= bottom + 1.0) placement_remove(store, i);
        }
    }
}
cleartty_status images_clone(stl_allocator allocator, const cleartty_image_store *source, cleartty_image_store **out) {
    cleartty_image_store *copy;
    if (out == NULL || !allocator_valid(allocator)) return CLEARTTY_INVALID_ARGUMENT;
    *out = NULL;
    if (source == NULL) return CLEARTTY_OK;
    void *storage = NULL; size_t bytes;
    cleartty_status status = array_allocate(allocator, 1u, sizeof(*copy), &storage, &bytes);
    if (status != CLEARTTY_OK) return status;
    copy = storage;
    /* Mutable pending transfer remains with the parser's source until resize
     * commits. Duplicate its owned staging so rollback leaves source untouched. */
    *copy = *source;
    copy->allocator = allocator;
    memset(copy->images, 0, sizeof(copy->images));
    copy->encoded=NULL;
    if (source->encoded!=NULL) {
        status=image_encoded_append(allocator,&copy->encoded,image_encoded_view(source->encoded));
        if (status!=CLEARTTY_OK) { allocator.deallocate(allocator.context,copy,sizeof(*copy)); return status; }
    }
    atomic_fetch_add_explicit(&copy->budget->references, 1u, memory_order_relaxed);
    for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_IMAGES; ++i) {
        image_entry entry = source->images[i];
        if (entry.animation != NULL) {
            storage = NULL;
            status = array_allocate(allocator, 1u, sizeof(*entry.animation), &storage, &bytes);
            if (status != CLEARTTY_OK) { images_destroy(copy); return status; }
            entry.animation = storage;
            *entry.animation = *source->images[i].animation;
            entry.animation->allocator = allocator;
            for (uint32_t f = 0u; f < entry.animation->count; ++f)
                atomic_fetch_add_explicit(&entry.animation->frames[f].pixels->references, 1u, memory_order_relaxed);
        } else if (entry.pixels != NULL)
            atomic_fetch_add_explicit(&entry.pixels->references, 1u, memory_order_relaxed);
        copy->images[i] = entry;
    }
    *out = copy;
    return CLEARTTY_OK;
}
static const uint32_t kitty_diacritics[] = {
#include "kitty_diacritics_generated.inc"
};
static cleartty_status diacritic_index(uint32_t cp, uint32_t *out) {
    size_t left = 0u, right = sizeof(kitty_diacritics) / sizeof(kitty_diacritics[0]);
    while (left < right) {
        size_t middle = left + (right - left) / 2u;
        if (kitty_diacritics[middle] < cp) left = middle + 1u;
        else if (kitty_diacritics[middle] > cp) right = middle;
        else { *out = (uint32_t)middle; return CLEARTTY_OK; }
    }
    return CLEARTTY_INVALID_DATA;
}
static cleartty_status image_geometry(const cleartty_screen *screen, const image_placement *p,
    double origin_x, double origin_y, cleartty_image_draw *draw) {
    const image_entry *image = &screen->images->images[p->slot];
    const cleartty_image_pixels *pixels = image->pixels;
    double width, height, x, y;
    placement_extent(screen, p, &width, &height);
    if (width / screen->cell_width > (double)CLEARTTY_MAX_SCREEN_COLS || height / screen->cell_height > (double)CLEARTTY_MAX_SCREEN_ROWS)
        return CLEARTTY_CAPACITY_EXCEEDED;
    x = origin_x * screen->cell_width + p->offset_x;
    y = (origin_y + screen->view_offset) * screen->cell_height + p->offset_y;
    if (p->columns != 0u && p->rows != 0u) {
        double scale = width / p->w < height / p->h ? width / p->w : height / p->h;
        x += (width - p->w * scale) / 2.0; y += (height - p->h * scale) / 2.0;
        width = p->w * scale; height = p->h * scale;
    }
    *draw = (cleartty_image_draw){0};
    draw->pixels = image->pixels; draw->x = (float)(x / screen->cell_width); draw->y = (float)(y / screen->cell_height);
    draw->width = (float)(width / screen->cell_width); draw->height = (float)(height / screen->cell_height);
    draw->u = (float)p->x / (float)pixels->width; draw->v = (float)p->y / (float)pixels->height;
    draw->uw = (float)p->w / (float)pixels->width; draw->vh = (float)p->h / (float)pixels->height;
    draw->clip_width = (float)screen->cols; draw->clip_height = (float)screen->rows;
    draw->z = p->z; draw->image_id = image->id;
    return CLEARTTY_OK;
}
static bool draw_same_image(const cleartty_image_draw *a, const cleartty_image_draw *b) {
    return a->pixels == b->pixels && a->image_id == b->image_id && a->z == b->z &&
        a->x == b->x && a->y == b->y && a->width == b->width && a->height == b->height &&
        a->u == b->u && a->v == b->v && a->uw == b->uw && a->vh == b->vh;
}
static bool draw_visible(const cleartty_screen *screen, const cleartty_image_draw *draw) {
    return draw->x + draw->width > draw->clip_x && draw->y + draw->height > draw->clip_y &&
        draw->x < draw->clip_x + draw->clip_width && draw->y < draw->clip_y + draw->clip_height &&
        draw->clip_x < (float)screen->cols && draw->clip_y < (float)screen->rows;
}
static size_t virtual_find(const cleartty_screen *screen, uint32_t image, uint32_t placement) {
    for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++i) {
        const image_placement *p = &screen->images->placements[i];
        if (p->used && p->kind == IMAGE_VIRTUAL && p->alternate == screen->alternate_active &&
            (placement == 0u || p->id == placement) && screen->images->images[p->slot].id == image) return i;
    }
    return CLEARTTY_IMAGE_MAX_PLACEMENTS;
}
typedef struct placeholder_previous {
    uint32_t foreground, foreground_index, underline, underline_index;
    uint32_t row, col, high;
    bool present;
} placeholder_previous;
static cleartty_status images_unicode(cleartty_screen *screen, image_origin *origins, cleartty_image_draw_list *list) {
    uint32_t history = screen->alternate_active ? 0u : screen->history_count;
    cleartty_image_draw_list row_draws = {0};
    cleartty_status status = CLEARTTY_OK;
    for (uint32_t logical_row = 0u; logical_row < history + screen->rows; ++logical_row) {
        placeholder_previous previous = {0};
        int64_t live_row = (int64_t)logical_row - history;
        int64_t view_row = live_row + screen->view_offset;
        for (uint32_t col = 0u; col < screen->cols; ++col) {
            const cleartty_cell *cell = cleartty_screen_logical_cell(screen, logical_row, col);
            cleartty_grapheme_view text;
            cleartty_grapheme_metadata metadata;
            uint32_t row_index = 0u, col_index = 0u, high = 0u;
            bool same;
            size_t target;
            if (cell->codepoint <= 0x10ffffu && cell->codepoint != CLEARTTY_IMAGE_PLACEHOLDER) { previous.present = false; continue; }
            status = cleartty_grapheme_decode(screen->graphemes, &cell->codepoint, &text);
            if (status != CLEARTTY_OK) goto done;
            if (text.scalars[0] != CLEARTTY_IMAGE_PLACEHOLDER) { previous.present = false; continue; }
            if (text.length > 4u) { status = CLEARTTY_INVALID_DATA; goto done; }
            status = cleartty_grapheme_get_metadata(screen->graphemes, &cell->codepoint, &metadata);
            if (status != CLEARTTY_OK) goto done;
            if (text.length > 1u) { status = diacritic_index(text.scalars[1], &row_index); if (status != CLEARTTY_OK) goto done; }
            if (text.length > 2u) { status = diacritic_index(text.scalars[2], &col_index); if (status != CLEARTTY_OK) goto done; }
            if (text.length > 3u) {
                status = diacritic_index(text.scalars[3], &high);
                if (status != CLEARTTY_OK || high > 255u) { status = CLEARTTY_INVALID_DATA; goto done; }
            }
            same = previous.present && previous.foreground == cell->foreground &&
                previous.foreground_index == metadata.foreground_index && previous.underline == metadata.underline_color &&
                previous.underline_index == metadata.underline_index;
            if (same && text.length == 1u) { row_index = previous.row; col_index = previous.col + 1u; high = previous.high; }
            else if (same && text.length == 2u && row_index == previous.row) { col_index = previous.col + 1u; high = previous.high; }
            else if (same && text.length == 3u && row_index == previous.row && col_index == previous.col + 1u) high = previous.high;
            previous = (placeholder_previous){cell->foreground, metadata.foreground_index, metadata.underline_color,
                metadata.underline_index, row_index, col_index, high, true};
            uint32_t image_id = (metadata.foreground_index == CLEARTTY_COLOR_DEFAULT ? 0u :
                metadata.foreground_index < CLEARTTY_COLOR_DIRECT ? metadata.foreground_index : cell->foreground >> 8u) | (high << 24u);
            uint32_t placement_id = metadata.underline_color == 0u ? 0u :
                metadata.underline_index < CLEARTTY_COLOR_DIRECT ? metadata.underline_index : metadata.underline_color >> 8u;
            target = virtual_find(screen, image_id, placement_id);
            if (target == CLEARTTY_IMAGE_MAX_PLACEMENTS) continue; /* Inactive text after deletion or before upload. */
            const image_placement *p = &screen->images->placements[target];
            if (row_index >= p->rows || col_index >= p->columns) continue; /* Outside the virtual rectangle. */
            if (!origins[target].present) origins[target] = (image_origin){col, (double)live_row, true};
            else {
                if (origins[target].x > col) origins[target].x = col;
                if (origins[target].y > (double)live_row) origins[target].y = (double)live_row;
            }
            if (list == NULL || view_row < 0 || view_row >= screen->rows) continue;
            cleartty_image_draw draw;
            status = image_geometry(screen, p, (double)col - col_index, (double)live_row - row_index, &draw);
            if (status != CLEARTTY_OK) goto done;
            draw.clip_x = (float)col; draw.clip_y = (float)view_row; draw.clip_width = draw.clip_height = 1.f;
            if (!draw_visible(screen, &draw)) continue;
            if (row_draws.count != 0u) {
                cleartty_image_draw *last = &row_draws.draws[row_draws.count - 1u];
                if (draw_same_image(last, &draw) && last->clip_x + last->clip_width == draw.clip_x) {
                    last->clip_width += 1.f; continue;
                }
            }
            status = cleartty_image_draw_append(&row_draws, &draw);
            if (status != CLEARTTY_OK) goto done;
        }
        if (list != NULL) for (size_t r = 0u; r < row_draws.count; ++r) {
            const cleartty_image_draw *draw = &row_draws.draws[r];
            bool merged = false;
            for (size_t i = 0u; i < list->count; ++i) {
                cleartty_image_draw *prior = &list->draws[i];
                if (draw_same_image(prior, draw) && prior->clip_x == draw->clip_x &&
                    prior->clip_width == draw->clip_width && prior->clip_y + prior->clip_height == draw->clip_y) {
                    prior->clip_height += draw->clip_height; merged = true; break;
                }
            }
            if (!merged) { status = cleartty_image_draw_append(list, draw); if (status != CLEARTTY_OK) goto done; }
        }
        cleartty_image_draw_clear(&row_draws);
    }
done:
    cleartty_image_draw_clear(&row_draws); return status;
}
static cleartty_status images_origins(cleartty_screen *screen, image_origin *origins, cleartty_image_draw_list *list) {
    bool virtual_present = false;
    for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++i) {
        const image_placement *p = &screen->images->placements[i];
        if (!p->used || p->alternate != screen->alternate_active) continue;
        if (p->kind == IMAGE_PIN) origins[i] = (image_origin){p->col, (double)p->row, true};
        if (p->kind == IMAGE_VIRTUAL) virtual_present = true;
    }
    if (virtual_present) {
        cleartty_status status = images_unicode(screen, origins, list);
        if (status != CLEARTTY_OK) return status;
    }
    for (size_t depth = 0u; depth < IMAGE_MAX_DEPTH; ++depth)
        for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++i) {
            const image_placement *p = &screen->images->placements[i];
            if (p->used && p->alternate == screen->alternate_active && p->kind == IMAGE_RELATIVE &&
                !origins[i].present && origins[p->parent].present)
                origins[i] = (image_origin){origins[p->parent].x + p->relative_x, origins[p->parent].y + p->relative_y, true};
        }
    return CLEARTTY_OK;
}
cleartty_status images_snapshot(cleartty_screen *screen, cleartty_image_draw_list *list) {
    cleartty_image_store *store = screen->images;
    image_origin origins[CLEARTTY_IMAGE_MAX_PLACEMENTS] = {0};
    cleartty_image_draw_clear(list);
    if (store == NULL) return CLEARTTY_OK;
    /* Prune before deriving dependent origins or retaining any new draw. */
    for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++i) {
        image_placement *p = &store->placements[i];
        double width, height;
        if (!p->used || p->alternate != screen->alternate_active || p->kind != IMAGE_PIN) continue;
        placement_extent(screen, p, &width, &height);
        if (p->row < -(int64_t)screen->history_count &&
            (double)p->row + ceil((height + p->offset_y) / screen->cell_height) <= -(double)screen->history_count)
            placement_remove(store, i);
    }
    cleartty_status status = images_origins(screen, origins, list);
    if (status != CLEARTTY_OK) return status;
    for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++i) {
        const image_placement *p = &store->placements[i];
        cleartty_image_draw draw;
        if (!p->used || p->alternate != screen->alternate_active || p->kind == IMAGE_VIRTUAL || !origins[i].present) continue;
        status = image_geometry(screen, p, origins[i].x, origins[i].y, &draw);
        if (status != CLEARTTY_OK) return status;
        double clip_top = origins[i].y + screen->view_offset + p->clip_top;
        double clip_bottom = origins[i].y + screen->view_offset + p->clip_bottom;
        double retained_top = (double)screen->view_offset - screen->history_count;
        if (clip_top < retained_top) clip_top = retained_top;
        if (clip_top < 0.0) clip_top = 0.0;
        if (clip_bottom > screen->rows) clip_bottom = screen->rows;
        if (clip_bottom <= clip_top) continue;
        draw.clip_y = (float)clip_top; draw.clip_height = (float)(clip_bottom - clip_top);
        if (!draw_visible(screen, &draw)) continue;
        status = cleartty_image_draw_append(list, &draw);
        if (status != CLEARTTY_OK) return status;
    }
    return CLEARTTY_OK;
}
size_t images_points(const cleartty_screen *screen, uint32_t *rows, uint32_t *cols) {
    size_t count = 0u;
    if (screen->images == NULL) return 0u;
    for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++i) {
        const image_placement *p = &screen->images->placements[i];
        if (p->used && !p->alternate && p->kind == IMAGE_PIN) {
            int64_t logical = p->row + screen->history_count;
            rows[count] = logical < 0 ? 0u : (uint32_t)logical; cols[count++] = p->col;
        }
    }
    return count;
}
void images_map_points(cleartty_screen *screen, const int64_t *rows, const uint32_t *cols) {
    size_t count = 0u;
    if (screen->images == NULL) return;
    for (size_t i = 0u; i < CLEARTTY_IMAGE_MAX_PLACEMENTS; ++i) {
        image_placement *p = &screen->images->placements[i];
        if (p->used && !p->alternate && p->kind == IMAGE_PIN) { p->row = rows[count]; p->col = cols[count++]; }
    }
}
