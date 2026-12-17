#include <cleartty/font_discovery.h>
#include "../font/asset_internal.h"
#include "../common/allocation_internal.h"
#include <gcanvas/font_discovery.h>

typedef struct discovery_heap {
    stl_allocator allocator;
    cleartty_status failure;
} discovery_heap;

static void *discovery_allocate(void *context, size_t size) {
    discovery_heap *heap = context;
    void *memory = NULL;
    const stl_status status = heap->allocator.allocate(heap->allocator.context, size, &memory);
    if (status != STL_OK) {
        heap->failure = status_from_allocation(status);
        return NULL;
    }
    if (memory == NULL) heap->failure = CLEARTTY_INVALID_DATA;
    return memory;
}

static void discovery_deallocate(void *context, void *memory, size_t size) {
    const discovery_heap *heap = context;
    heap->allocator.deallocate(heap->allocator.context, memory, size);
}

static cleartty_status discovery_status(gcanvas_font_status status) {
    switch (status) {
    case GCANVAS_FONT_OK: return CLEARTTY_OK;
    case GCANVAS_FONT_INVALID_ARGUMENT: return CLEARTTY_INVALID_ARGUMENT;
    case GCANVAS_FONT_INVALID_STATE: return CLEARTTY_INVALID_STATE;
    case GCANVAS_FONT_INVALID_DATA: return CLEARTTY_INVALID_DATA;
    case GCANVAS_FONT_CAPACITY_EXCEEDED: return CLEARTTY_CAPACITY_EXCEEDED;
    case GCANVAS_FONT_OUT_OF_MEMORY: return CLEARTTY_OUT_OF_MEMORY;
    case GCANVAS_FONT_IO_ERROR: return CLEARTTY_IO_ERROR;
    case GCANVAS_FONT_DEPENDENCY_ERROR: return CLEARTTY_DEPENDENCY_ERROR;
    }
    return CLEARTTY_DEPENDENCY_ERROR;
}

cleartty_status cleartty_font_asset_family(stl_allocator allocator, vstr family,
    uint32_t weight, cleartty_font_asset *out) {

    const cleartty_status admission = font_asset_family_admit(allocator, family, weight, out);
    if (admission != CLEARTTY_OK) return admission;
    discovery_heap heap = {allocator, CLEARTTY_OK};
    const gcanvas_font_allocator discovery_allocator = {
        &heap, discovery_allocate, discovery_deallocate
    };
    gcanvas_font_asset asset = {0};
    gcanvas_font_status status = gcanvas_font_discover(
        discovery_allocator, family.data, family.len, weight, &asset);
#ifdef _WIN32
    // gView 0.0.17 compares the requested name with the localized GDI face.
    // Retry the same family under its other name, never a substitute font.
    if (status == GCANVAS_FONT_INVALID_DATA && heap.failure == CLEARTTY_OK) {
        static const char *const aliases[][2] = {
            {"SimSun", u8"\u5b8b\u4f53"},
            {"NSimSun", u8"\u65b0\u5b8b\u4f53"}
        };
        for (size_t i = 0; i < sizeof(aliases) / sizeof(aliases[0]); ++i) {
            const vstr english = vstr_from_cstr(aliases[i][0]);
            const vstr local = vstr_from_cstr(aliases[i][1]);
            vstr other;
            if (vstr_ieq(family, english)) other = local;
            else if (vstr_eq(family, local)) other = english;
            else continue;
            status = gcanvas_font_discover(discovery_allocator, other.data, other.len, weight, &asset);
            break;
        }
    }
#endif
    if (heap.failure != CLEARTTY_OK) {
        gcanvas_font_asset_destroy(&asset);
        return heap.failure;
    }
    if (status != GCANVAS_FONT_OK) return discovery_status(status);

    /* Discovery returns length+1 bytes from the original allocator. Transfer
     * ownership without retaining the stack-local callback context. */
    *out = (cleartty_font_asset){
        vstr_from_buf((const char *)asset.data, asset.size), allocator,
        asset.face_index, asset.weight
    };
    return CLEARTTY_OK;
}
