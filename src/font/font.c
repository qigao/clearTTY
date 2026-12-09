#include <cleartty/font.h>
#include <cleartty/font_language.h>
#include <cleartty/nerd_font.h>
#include "constraint_internal.h"
#include "colr_internal.h"
#include "svg_internal.h"
#include "legacy_internal.h"
#include "source_internal.h"
#include "ft_memory.h"
#include "hb_memory.h"
#include "hb_shared_memory.h"
#include "cache_internal.h"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include FT_TRUETYPE_TABLES_H
#include FT_OUTLINE_H
#include FT_COLOR_H
#include FT_BITMAP_H
#include FT_MODULE_H
#include FT_CONFIG_OPTIONS_H
#include FT_PARAMETER_TAGS_H
#ifndef FT_CONFIG_OPTION_USE_PNG
#error FreeType must be built with PNG support for OpenType bitmap strikes
#endif
#include <hb.h>
#include <hb-ot.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "font_refs_internal.h"
#include "font_render_internal.h"


typedef struct font_data {
    stl_allocator allocator;
    size_t atlas_bytes, glyph_bytes, paint_bytes;
    cleartty_font_options options;
    size_t source_length, chain_source_bytes; /* Immutable construction snapshot. */
    uint32_t source_face_index,source_weight;
    cleartty_font_axes source_axes;
    float icon_height_scale;
    bool source_italic;
    bool mtsdf_eligible;
    cleartty_font_metrics metrics;
    uint8_t *face_bytes;
    uint8_t *atlas;
    cleartty_atlas_format atlas_format;
    cached_glyph *glyphs;
    size_t glyph_count;
    hb_blob_t *blob;
    hb_shared_memory shared_memory;
    hb_face_t *face;
    hb_font_t *font;
    vec_alloc_t *symbol_cache;
    vec_alloc_t *nominal_glyphs;
    symbol_cache_index symbol_index;
    nominal_cache_index nominal_index;
    uint32_t pack_x, pack_y, pack_height;
    cleartty_paint_instruction *paints;
    uint32_t paint_count;
    font_refs references;
} font_data;

struct cleartty_font {
    stl_allocator allocator;
    ft_memory_owner *construction_memory; /* Borrowed only until publication. */
    font_data *data; /* Retained immutable payload; callback context lives here. */
    hb_buffer_t *buffer; /* Exclusive shaping workspace of this handle. */
    hb_buffer_memory buffer_memory;
    cleartty_font *additional[CLEARTTY_FONT_ATLAS_MAX-1];
    size_t additional_count;
    size_t coverage_count;
    uint8_t style_slots[CLEARTTY_FONT_STYLE_COUNT];
    bool styled;
    uint32_t paint_base;
    uint8_t atlas_index;
};

static cleartty_status font_shared_status(const cleartty_font *font);
static cleartty_status font_data_status(const font_data *data);

static cleartty_status font_storage(cleartty_font *font, size_t count, size_t size,
    void **out, size_t *out_bytes) {
    ft_memory_owner *memory = font->construction_memory;
    if (memory->failure != CLEARTTY_OK) return memory->failure;
    cleartty_status status = array_allocate(font->allocator, count, size, out, out_bytes);
    if (status != CLEARTTY_OK) memory->failure = status;
    return status;
}

/* Constructor-only scratch shares FreeType's first failure. The constructor
 * returns that precise cleartty_status even when CSTL cannot represent its code. */
static stl_status font_scratch_allocate(void *context, size_t bytes, void **out) {
    cleartty_font *font = context; ft_memory_owner *memory = font->construction_memory;
    *out = NULL;
    if (memory->failure == CLEARTTY_OUT_OF_MEMORY) return STL_OUT_OF_MEMORY;
    if (memory->failure == CLEARTTY_CAPACITY_EXCEEDED) return STL_CAPACITY_EXCEEDED;
    if (memory->failure != CLEARTTY_OK) return STL_INVALID_ARGUMENT;
    stl_status status = font->allocator.allocate(font->allocator.context, bytes, out);
    if (status != STL_OK) memory->failure = status_from_allocation(status);
    else if (*out == NULL) { memory->failure = CLEARTTY_INVALID_DATA; return STL_INVALID_ARGUMENT; }
    return status;
}
static void font_scratch_deallocate(void *context, void *storage, size_t bytes) {
    cleartty_font *font = context;
    font->allocator.deallocate(font->allocator.context, storage, bytes);
}

static cleartty_status font_data_retain(font_data *data) {
    uint32_t count;
    if (font_refs_load(&data->references, memory_order_relaxed, &count) != SALTS_OK)
        return CLEARTTY_INVALID_STATE;
    for (;;) {
        if (count == 0u) return CLEARTTY_INVALID_STATE;
        if (count == UINT32_MAX) return CLEARTTY_CAPACITY_EXCEEDED;
        bool exchanged;
        if (font_refs_compare_exchange(&data->references, &count, count+1u,
            memory_order_relaxed, memory_order_relaxed, &exchanged) != SALTS_OK) return CLEARTTY_INVALID_STATE;
        if (exchanged) return CLEARTTY_OK;
    }
}

static bool font_data_release(font_data *data) {
    uint32_t count;
    if (font_refs_load(&data->references, memory_order_relaxed, &count) != SALTS_OK) abort();
    for (;;) {
        if (count == 0u) abort();
        bool exchanged;
        if (font_refs_compare_exchange(&data->references, &count, count-1u,
            memory_order_acq_rel, memory_order_relaxed, &exchanged) != SALTS_OK) abort();
        if (exchanged) return count == 1u;
    }
}

enum { FONT_MAX_STRIKES = 256 };

/* Startup-only shelf packing; unpublished font owns every reserved tile. */
static cleartty_status font_reserve(cleartty_font *font, uint32_t width, uint32_t height, cached_glyph *entry) {
    uint32_t x = font->data->pack_x, y = font->data->pack_y, shelf_height = font->data->pack_height;
    if (font->data->options.atlas_width <= 2u || font->data->options.atlas_height <= 2u ||
        width > font->data->options.atlas_width - 2u || height > font->data->options.atlas_height - 2u)
        return CLEARTTY_CAPACITY_EXCEEDED;
    if (width + 1u > font->data->options.atlas_width - x) {
        x = 1u;
        if (shelf_height + 1u > font->data->options.atlas_height - y)
            return CLEARTTY_CAPACITY_EXCEEDED;
        y += shelf_height + 1u;
        shelf_height = 0u;
    }
    if (height + 1u > font->data->options.atlas_height - y)
        return CLEARTTY_CAPACITY_EXCEEDED;
    entry->x = x;
    entry->y = y;
    entry->width = width;
    entry->height = height;
    x += width + 1u;
    if (height > shelf_height) shelf_height = height;
    font->data->pack_x = x; font->data->pack_y = y; font->data->pack_height = shelf_height;
    return CLEARTTY_OK;
}

static cleartty_status font_pack(cleartty_font *font, FT_GlyphSlot slot, cached_glyph *entry) {
    FT_Bitmap *bitmap = &slot->bitmap;
    FT_Bitmap converted;
    FT_Bitmap_Init(&converted);
    if (bitmap->width == 0u || bitmap->rows == 0u) return CLEARTTY_OK;
    if (slot->bitmap_left < INT16_MIN || slot->bitmap_left > INT16_MAX ||
        slot->bitmap_top < INT16_MIN || slot->bitmap_top > INT16_MAX)
        return CLEARTTY_CAPACITY_EXCEEDED;
    if (font->data->options.atlas_width <= 2u || font->data->options.atlas_height <= 2u ||
        bitmap->width > font->data->options.atlas_width - 2u || bitmap->rows > font->data->options.atlas_height - 2u)
        return CLEARTTY_CAPACITY_EXCEEDED;
    if (bitmap->pixel_mode == FT_PIXEL_MODE_MONO || bitmap->pixel_mode == FT_PIXEL_MODE_GRAY2 ||
        bitmap->pixel_mode == FT_PIXEL_MODE_GRAY4 || (bitmap->pixel_mode == FT_PIXEL_MODE_GRAY && bitmap->pitch < 0)) {
        if (FT_Bitmap_Convert(slot->library, bitmap, &converted, 1) != 0) {
            (void)FT_Bitmap_Done(slot->library, &converted); return CLEARTTY_INVALID_DATA;
        }
        bitmap = &converted;
    }
    bool colored = bitmap->pixel_mode == FT_PIXEL_MODE_BGRA;
    unsigned channels = font->data->atlas_format == CLEARTTY_ATLAS_RGBA8 ? 4u : 1u;
    cleartty_status status = CLEARTTY_INVALID_DATA;
    if ((!colored && (bitmap->pixel_mode != FT_PIXEL_MODE_GRAY || bitmap->num_grays < 2u || bitmap->num_grays > 256u)) ||
        (colored && channels != 4u) || bitmap->buffer == NULL || bitmap->pitch < 0 ||
        (uint32_t)bitmap->pitch < bitmap->width * (colored ? 4u : 1u)) goto cleanup;
    status = font_reserve(font, bitmap->width, bitmap->rows, entry);
    if (status != CLEARTTY_OK) goto cleanup;
    entry->left = (int16_t)slot->bitmap_left;
    entry->top = (int16_t)slot->bitmap_top;
    entry->colored = colored;
    for (uint32_t row = 0u; row < bitmap->rows; ++row) {
        uint8_t *destination = font->data->atlas + ((size_t)(entry->y + row) * font->data->options.atlas_width + entry->x) * channels;
        const uint8_t *source = bitmap->buffer + (size_t)row * (size_t)bitmap->pitch;
        for (uint32_t col = 0u; col < bitmap->width; ++col) {
            uint8_t *pixel = destination + col * channels;
            if (colored) {
                const uint8_t *bgra = source + col * 4u;
                if (bgra[0] > bgra[3] || bgra[1] > bgra[3] || bgra[2] > bgra[3]) { status = CLEARTTY_INVALID_DATA; goto cleanup; }
                pixel[0] = bgra[2]; pixel[1] = bgra[1]; pixel[2] = bgra[0]; pixel[3] = bgra[3];
            } else {
                if (source[col] >= bitmap->num_grays) { status = CLEARTTY_INVALID_DATA; goto cleanup; }
                uint8_t coverage = (uint8_t)(source[col] * 255u / (bitmap->num_grays - 1u));
                pixel[0] = coverage;
                if (channels == 4u) pixel[1] = pixel[2] = pixel[3] = coverage;
            }
        }
    }
cleanup:
    (void)FT_Bitmap_Done(slot->library, &converted); return status;
}

static cleartty_status font_load_layer(FT_Face face, FT_UInt glyph) {
    if (glyph >= (FT_UInt)face->num_glyphs ||
        FT_Load_Glyph(face, glyph, FT_LOAD_DEFAULT | FT_LOAD_NO_BITMAP) != 0 ||
        face->glyph->format != FT_GLYPH_FORMAT_OUTLINE ||
        FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL) != 0) return CLEARTTY_INVALID_DATA;
    const FT_Bitmap *bitmap = &face->glyph->bitmap;
    if (bitmap->width == 0u || bitmap->rows == 0u) return CLEARTTY_OK;
    if (bitmap->pixel_mode != FT_PIXEL_MODE_GRAY || bitmap->num_grays != 256u ||
        bitmap->buffer == NULL || bitmap->pitch < 0 || (uint32_t)bitmap->pitch < bitmap->width)
        return CLEARTTY_INVALID_DATA;
    return CLEARTTY_OK;
}

/* One immutable vertical tile stack keeps each shaped glyph a single instance.
 * First pass finds the shared bounds; second pass copies independent layer ink. */
static cleartty_status font_pack_layers(cleartty_font *owner, FT_Face face, FT_UInt glyph,
                                       unsigned count, cached_glyph *entry) {
    struct { FT_UInt glyph, color; } sources[CLEARTTY_CELL_MAX_COLOR_LAYERS];
    FT_Palette_Data data = {0}; FT_Color *palette = NULL;
    FT_LayerIterator iterator = {0};
    int64_t left = INT64_MAX, top = INT64_MIN, right = INT64_MIN, bottom = INT64_MAX;
    bool ink = false;
    if (count > CLEARTTY_CELL_MAX_COLOR_LAYERS) return CLEARTTY_CAPACITY_EXCEEDED;
    if (count == 0u || FT_Palette_Data_Get(face, &data) != 0 || data.num_palettes == 0u ||
        FT_Palette_Select(face, 0u, &palette) != 0 || palette == NULL) return CLEARTTY_INVALID_DATA;
    for (unsigned i = 0u; i < count; ++i) {
        if (!FT_Get_Color_Glyph_Layer(face, glyph, &sources[i].glyph, &sources[i].color, &iterator) ||
            (sources[i].color != 0xffffu && sources[i].color >= data.num_palette_entries)) return CLEARTTY_INVALID_DATA;
        cleartty_status status = font_load_layer(face, sources[i].glyph);
        if (status != CLEARTTY_OK) return status;
        const FT_Bitmap *bitmap = &face->glyph->bitmap;
        if (bitmap->width == 0u || bitmap->rows == 0u) continue;
        int64_t x = face->glyph->bitmap_left, y = face->glyph->bitmap_top;
        if (x < left) left = x;
        if (y > top) top = y;
        if (x + bitmap->width > right) right = x + bitmap->width;
        if (y - bitmap->rows < bottom) bottom = y - bitmap->rows;
        ink = true;
    }
    entry->colored = true;
    if (!ink) return CLEARTTY_OK;
    int64_t width = right - left, height = top - bottom;
    if (left < INT16_MIN || left > INT16_MAX || top < INT16_MIN || top > INT16_MAX ||
        width <= 0 || width > UINT32_MAX || height <= 0 || height > UINT32_MAX / count)
        return CLEARTTY_CAPACITY_EXCEEDED;
    cleartty_status status = font_reserve(owner, (uint32_t)width, (uint32_t)height * count, entry);
    if (status != CLEARTTY_OK) return status;
    entry->height = (uint32_t)height;
    entry->left = (int16_t)left; entry->top = (int16_t)top;
    entry->layer_count = (uint8_t)count;
    for (unsigned i = 0u; i < count; ++i) {
        bool foreground = sources[i].color == 0xffffu;
        if (foreground) entry->foreground_layers |= (uint16_t)(1u << i);
        status = font_load_layer(face, sources[i].glyph);
        if (status != CLEARTTY_OK) return status;
        const FT_Bitmap *bitmap = &face->glyph->bitmap;
        if (bitmap->width == 0u || bitmap->rows == 0u) continue;
        int64_t offset_x = (int64_t)face->glyph->bitmap_left - left, offset_y = top - face->glyph->bitmap_top;
        if (offset_x < 0 || offset_x > width || bitmap->width > width - offset_x ||
            offset_y < 0 || offset_y > height || bitmap->rows > height - offset_y) return CLEARTTY_INVALID_DATA;
        uint32_t dx = (uint32_t)offset_x, dy = (uint32_t)offset_y;
        for (uint32_t y = 0u; y < bitmap->rows; ++y) {
            const uint8_t *source = bitmap->buffer + (size_t)y * (size_t)bitmap->pitch;
            uint8_t *output = owner->data->atlas + ((size_t)(entry->y + i * entry->height + dy + y) *
                owner->data->options.atlas_width + entry->x + dx) * 4u;
            for (uint32_t x = 0u; x < bitmap->width; ++x) {
                uint8_t *pixel = output + x * 4u;
                if (foreground) pixel[0] = pixel[1] = pixel[2] = pixel[3] = source[x];
                else {
                    FT_Color color = palette[sources[i].color];
                    unsigned alpha = source[x] * (unsigned)color.alpha / 255u;
                    pixel[0] = (uint8_t)(color.red * alpha / 255u);
                    pixel[1] = (uint8_t)(color.green * alpha / 255u);
                    pixel[2] = (uint8_t)(color.blue * alpha / 255u);
                    pixel[3] = (uint8_t)alpha;
                }
            }
        }
    }
    return CLEARTTY_OK;
}

typedef struct bitmap_coverage {
    hb_blob_t *blob;
    const uint8_t *bytes;
    unsigned length, data_length;
    uint32_t array, end, count;
} bitmap_coverage;
static uint32_t bitmap_u16(const uint8_t *p) { return ((uint32_t)p[0] << 8u) | p[1]; }
static uint32_t bitmap_u32(const uint8_t *p) { return (bitmap_u16(p) << 16u) | bitmap_u16(p + 2u); }
static bool bitmap_range(unsigned length, uint64_t offset, uint64_t count) {
    return offset <= length && count <= length - offset;
}
static cleartty_status font_admit_sbix(hb_face_t *face, FT_Face primary, FT_Face outline) {
    hb_blob_t *blob = hb_face_reference_table(face,HB_TAG('s','b','i','x')); unsigned length;
    const uint8_t *bytes = (const uint8_t *)hb_blob_get_data(blob,&length);
    cleartty_status status = CLEARTTY_INVALID_DATA;
    if (length == 0u) { status = outline == NULL ? CLEARTTY_OK : CLEARTTY_INVALID_DATA; goto cleanup; }
    if (length < 8u || bitmap_u16(bytes) != 1u || (bitmap_u16(bytes+2u) != 1u && bitmap_u16(bytes+2u) != 3u) ||
        !FT_HAS_SBIX(primary) || !FT_HAS_COLOR(primary) || ((bitmap_u16(bytes+2u)&2u) != 0u) != (outline != NULL)) goto cleanup;
    uint32_t strikes = bitmap_u32(bytes+4u);
    if (strikes > FONT_MAX_STRIKES) { status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup; }
    if (strikes == 0u || !bitmap_range(length,8u,(uint64_t)strikes*4u)) goto cleanup;
    for (uint32_t i = 0u; i < strikes; ++i) {
        uint32_t offset = bitmap_u32(bytes+8u+i*4u);
        if (offset < 8u+strikes*4u || !bitmap_range(length,offset,4u+((uint64_t)primary->num_glyphs+1u)*4u)) goto cleanup;
    }
    status = CLEARTTY_OK;
cleanup:
    hb_blob_destroy(blob); return status;
}
static cleartty_status font_pack_sbix(cleartty_font *owner, FT_Face primary, FT_Face outline, FT_UInt glyph, cached_glyph *entry) {
    FT_Error error = FT_Load_Glyph(primary,glyph,FT_LOAD_SBITS_ONLY|FT_LOAD_COLOR);
    if (error != 0) return error == FT_Err_Out_Of_Memory ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_INVALID_DATA;
    const FT_Bitmap *image = &primary->glyph->bitmap;
    if (primary->glyph->format != FT_GLYPH_FORMAT_BITMAP || image->pixel_mode != FT_PIXEL_MODE_BGRA ||
        image->width == 0u || image->rows == 0u || image->buffer == NULL || image->pitch < 0 ||
        (uint64_t)image->pitch < (uint64_t)image->width*4u) return CLEARTTY_INVALID_DATA;
    cleartty_status status = font_load_layer(outline,glyph); if (status != CLEARTTY_OK) return status;
    const FT_Bitmap *mask = &outline->glyph->bitmap;
    int64_t left = primary->glyph->bitmap_left, top = primary->glyph->bitmap_top;
    int64_t right = left+image->width, bottom = top-image->rows;
    if (mask->width != 0u && mask->rows != 0u) {
        int64_t x = outline->glyph->bitmap_left, y = outline->glyph->bitmap_top;
        if (x < left) left = x;
        if (y > top) top = y;
        if (x+mask->width > right) right = x+mask->width;
        if (y-mask->rows < bottom) bottom = y-mask->rows;
    }
    if (left < INT16_MIN || top > INT16_MAX || right > INT16_MAX || bottom < INT16_MIN) return CLEARTTY_CAPACITY_EXCEEDED;
    uint32_t width = (uint32_t)(right-left), height = (uint32_t)(top-bottom);
    status = font_reserve(owner,width,height*2u,entry); if (status != CLEARTTY_OK) return status;
    entry->height = height; entry->left = (int16_t)left; entry->top = (int16_t)top;
    entry->colored = true; entry->linear_color = true; entry->layer_count = 2u; entry->foreground_layers = 2u;
    for (uint32_t row = 0u; row < image->rows; ++row) for (uint32_t col = 0u; col < image->width; ++col) {
        const uint8_t *bgra = image->buffer+(size_t)row*(size_t)image->pitch+col*4u;
        if (bgra[0] > bgra[3] || bgra[1] > bgra[3] || bgra[2] > bgra[3]) return CLEARTTY_INVALID_DATA;
        size_t y = entry->y+(size_t)(top-primary->glyph->bitmap_top)+row;
        size_t x = entry->x+(size_t)(primary->glyph->bitmap_left-left)+col;
        uint8_t *pixel = owner->data->atlas+(y*owner->data->options.atlas_width+x)*4u; pixel[3] = bgra[3];
        for (unsigned c = 0u; c < 3u; ++c) {
            double color = bgra[3] == 0u ? 0. : (double)bgra[2u-c]/bgra[3];
            double linear = color <= .04045 ? color/12.92 : pow((color+.055)/1.055,2.4);
            pixel[c] = (uint8_t)round(linear*bgra[3]);
        }
    }
    for (uint32_t row = 0u; row < mask->rows; ++row) for (uint32_t col = 0u; col < mask->width; ++col) {
        uint8_t coverage = mask->buffer[(size_t)row*(size_t)mask->pitch+col];
        size_t y = entry->y+height+(size_t)(top-outline->glyph->bitmap_top)+row;
        size_t x = entry->x+(size_t)(outline->glyph->bitmap_left-left)+col;
        uint8_t *pixel = owner->data->atlas+(y*owner->data->options.atlas_width+x)*4u;
        pixel[0] = pixel[1] = pixel[2] = pixel[3] = coverage;
    }
    return CLEARTTY_OK;
}
/* FreeType intentionally converts Missing_Bitmap to an empty glyph. Its public
 * API does not distinguish that from encoded whitespace. This read-only EBLC
 * index admission checks presence only; FreeType still decodes every bitmap. */
static cleartty_status bitmap_coverage_init(hb_face_t *face, unsigned x_ppem, unsigned y_ppem, bitmap_coverage *out) {
    out->blob = hb_face_reference_table(face, HB_TAG('E','B','L','C'));
    out->bytes = (const uint8_t *)hb_blob_get_data(out->blob, &out->length);
    hb_blob_t *data = hb_face_reference_table(face, HB_TAG('E','B','D','T'));
    out->data_length = hb_blob_get_length(data); hb_blob_destroy(data);
    const uint8_t *bytes = out->bytes;
    if (out->length < 8u || out->data_length < 4u || bitmap_u32(bytes) != 0x00020000u) return CLEARTTY_INVALID_DATA;
    uint32_t sizes = bitmap_u32(bytes + 4u), found = 0u;
    if (sizes > FONT_MAX_STRIKES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (!bitmap_range(out->length, 8u, (uint64_t)sizes * 48u)) return CLEARTTY_INVALID_DATA;
    for (uint32_t i = 0u; i < sizes; ++i) {
        const uint8_t *size = bytes + 8u + (size_t)i * 48u;
        if (size[44] != x_ppem || size[45] != y_ppem) continue;
        if (++found != 1u) return CLEARTTY_INVALID_DATA;
        out->array = bitmap_u32(size); out->count = bitmap_u32(size + 8u);
        uint32_t table_bytes = bitmap_u32(size + 4u);
        if (out->count == 0u || out->count > 65536u || (uint64_t)out->count * 8u > table_bytes ||
            !bitmap_range(out->length, out->array, table_bytes)) return CLEARTTY_INVALID_DATA;
        out->end = out->array + table_bytes;
        uint32_t previous = 0u;
        for (uint32_t j = 0u; j < out->count; ++j) {
            const uint8_t *range = bytes + out->array + (size_t)j * 8u;
            uint32_t first = bitmap_u16(range), last = bitmap_u16(range + 2u);
            uint32_t offset = bitmap_u32(range + 4u);
            if (first > last || (j != 0u && first <= previous) || offset < (uint64_t)out->count * 8u ||
                !bitmap_range(out->end, (uint64_t)out->array + offset, 8u)) return CLEARTTY_INVALID_DATA;
            previous = last;
        }
    }
    return found == 1u ? CLEARTTY_OK : CLEARTTY_INVALID_DATA;
}
static cleartty_status bitmap_coverage_require(const bitmap_coverage *table, uint32_t glyph) {
    const uint8_t *bytes = table->bytes;
    uint32_t left = 0u, right = table->count;
    uint64_t sub = 0u;
    uint32_t first = 0u, last = 0u;
    while (left < right) {
        uint32_t mid = left + (right - left) / 2u;
        const uint8_t *range = bytes + table->array + (size_t)mid * 8u;
        first = bitmap_u16(range); last = bitmap_u16(range + 2u);
        if (first > last) return CLEARTTY_INVALID_DATA;
        if (glyph < first) right = mid;
        else if (glyph > last) left = mid + 1u;
        else { sub = (uint64_t)table->array + bitmap_u32(range + 4u); break; }
    }
    if (left == right || !bitmap_range(table->end, sub, 8u)) return CLEARTTY_INVALID_DATA;
    const uint8_t *index = bytes + (size_t)sub;
    uint32_t format = bitmap_u16(index), base = bitmap_u32(index + 4u);
    if (base < 4u) return CLEARTTY_INVALID_DATA;
    uint64_t start = 0u, end = 0u;
    if (format == 1u || format == 3u) {
        unsigned stride = format == 1u ? 4u : 2u;
        if (!bitmap_range(table->end, sub + 8u, ((uint64_t)last - first + 2u) * stride)) return CLEARTTY_INVALID_DATA;
        const uint8_t *offset = index + 8u + (size_t)(glyph - first) * stride;
        start = format == 1u ? bitmap_u32(offset) : bitmap_u16(offset);
        end = format == 1u ? bitmap_u32(offset + stride) : bitmap_u16(offset + stride);
        if (start == end) return CLEARTTY_INVALID_DATA;
    } else if (format == 2u) {
        if (!bitmap_range(table->end, sub, 20u)) return CLEARTTY_INVALID_DATA;
        uint32_t size = bitmap_u32(index + 8u);
        start = (uint64_t)(glyph - first) * size; end = start + size;
    } else if (format == 4u || format == 5u) {
        unsigned header = format == 4u ? 12u : 24u, stride = format == 4u ? 4u : 2u;
        if (!bitmap_range(table->end, sub, header)) return CLEARTTY_INVALID_DATA;
        uint32_t count = bitmap_u32(index + header - 4u);
        if (count == 0u || count > 65536u || !bitmap_range(table->end, sub + header,
            ((uint64_t)count + (format == 4u ? 1u : 0u)) * stride)) return CLEARTTY_INVALID_DATA;
        uint32_t lo = 0u, hi = count;
        while (lo < hi) {
            uint32_t mid = lo + (hi - lo) / 2u;
            uint32_t code = bitmap_u16(index + header + (size_t)mid * stride);
            if (code < glyph) lo = mid + 1u; else hi = mid;
        }
        if (lo == count || bitmap_u16(index + header + (size_t)lo * stride) != glyph) return CLEARTTY_INVALID_DATA;
        if (format == 4u) {
            const uint8_t *pair = index + header + (size_t)lo * stride;
            start = bitmap_u16(pair + 2u); end = bitmap_u16(pair + 6u);
            if (start == end) return CLEARTTY_INVALID_DATA;
        } else {
            uint32_t size = bitmap_u32(index + 8u);
            start = (uint64_t)lo * size; end = start + size;
        }
    } else return CLEARTTY_INVALID_DATA;
    return end >= start && bitmap_range(table->data_length, base, end) ? CLEARTTY_OK : CLEARTTY_INVALID_DATA;
}

static cleartty_status font_append_paints(cleartty_font *font,cached_glyph *entry,const cleartty_paint_instruction *instructions,unsigned count) {
    if (count > CLEARTTY_PAINT_MAX_RECORDS-font->data->paint_count) return CLEARTTY_CAPACITY_EXCEEDED;
    if (font->data->paints == NULL) {
        void *storage = NULL;
        cleartty_status status = font_storage(font, CLEARTTY_PAINT_MAX_RECORDS,
            sizeof(*font->data->paints), &storage, &font->data->paint_bytes);
        if (status != CLEARTTY_OK) return status;
        font->data->paints = storage;
    }
    entry->paint_graph = true; entry->paint_index = (uint16_t)font->data->paint_count;
    memcpy(font->data->paints+font->data->paint_count,instructions,count*sizeof(*font->data->paints)); font->data->paint_count += count;
    return CLEARTTY_OK;
}
static cleartty_status font_pack_colr(cleartty_font *font, FT_Face face, const colr_directory *directory,
    uint32_t glyph, uint64_t *work_left, cached_glyph *entry) {
    colr_raster raster = {0};
    stl_allocator scratch = {font, font_scratch_allocate, font_scratch_deallocate};
    cleartty_status status = colr_rasterize(scratch, face, directory, glyph, font->data->options.atlas_width, font->data->options.atlas_height, work_left, &raster);
    if (status != CLEARTTY_OK) return status;
    entry->colored = true;
    if (raster.pixels == NULL) return CLEARTTY_OK; /* Valid graph with no ink. */
    if (raster.instruction_count != 0u) {
        status = font_append_paints(font,entry,raster.instructions,raster.instruction_count);
        if (status != CLEARTTY_OK) { colr_raster_destroy(&raster); return status; }
    }
    unsigned planes = raster.layers == 0u ? 1u : raster.layers;
    status = font_reserve(font, raster.width, raster.height * planes, entry);
    if (status == CLEARTTY_OK) {
        entry->height = raster.height; entry->left = raster.left; entry->top = raster.top;
        entry->layer_count = raster.layers; entry->foreground_layers = raster.foreground; entry->linear_color = true;
        for (uint32_t y = 0u; y < raster.height * planes; ++y)
            memcpy(font->data->atlas + ((size_t)(entry->y + y) * font->data->options.atlas_width + entry->x) * 4u,
                raster.pixels + (size_t)y * raster.width * 4u, (size_t)raster.width * 4u);
    }
    colr_raster_destroy(&raster); return status;
}

static cleartty_status font_pack_svg(cleartty_font *font,svg_font *svg,uint32_t glyph,cached_glyph *entry) {
    svg_raster r = {0};
    cleartty_status status = svg_rasterize(svg,glyph,font->data->options.atlas_width,font->data->options.atlas_height,&r);
    if (status != CLEARTTY_OK) return status;
    entry->colored = true;
    if (!r.pixels) return CLEARTTY_OK;
    unsigned planes = r.instruction_count ? r.planes : r.foreground || r.mixed ? 2u : 1u;
    if (r.instruction_count) {
        status = font_append_paints(font,entry,r.instructions,r.instruction_count);
        if (status != CLEARTTY_OK) { svg_raster_destroy(&r); return status; }
    } else if (r.mixed) {
        const cleartty_paint_instruction instructions[] = {{CLEARTTY_PAINT_HEADER,1u,2u,16u},{CLEARTTY_PAINT_SRGB_SAMPLE,0u,1u,0u}};
        status = font_append_paints(font,entry,instructions,2u);
        if (status != CLEARTTY_OK) { svg_raster_destroy(&r); return status; }
    }
    status = font_reserve(font,r.width,r.height*planes,entry);
    if (status == CLEARTTY_OK) {
        entry->height = r.height; entry->left = r.left; entry->top = r.top;
        entry->linear_color = r.foreground || r.mixed || r.instruction_count; entry->layer_count = (uint8_t)(r.instruction_count ? planes : planes == 2u ? 2u : 0u); entry->foreground_layers = r.foreground ? 2u : 0u;
        if (r.instruction_count) for (unsigned y = 0; y < r.height*planes; ++y) memcpy(font->data->atlas+((size_t)(entry->y+y)*font->data->options.atlas_width+entry->x)*4u,r.pixels+(size_t)y*r.width*4u,(size_t)r.width*4u);
        else for (unsigned y = 0; y < r.height; ++y) {
            uint8_t *p = font->data->atlas+((size_t)(entry->y+y)*font->data->options.atlas_width+entry->x)*4u;
            if (r.foreground) { memset(p,0,(size_t)r.width*4u); p += (size_t)r.height*font->data->options.atlas_width*4u; }
            memcpy(p,r.pixels+(size_t)y*r.width*4u,(size_t)r.width*4u);
            if (r.mixed) memcpy(p+(size_t)r.height*font->data->options.atlas_width*4u,r.pixels+((size_t)r.height+y)*r.width*4u,(size_t)r.width*4u);
        }
    }
    svg_raster_destroy(&r); return status;
}

static cleartty_status font_rasterize(cleartty_font *font,FT_Face face,FT_Face outline,cleartty_font *atlas_owner,font_charset *charset) {
    hb_set_t *normalized = NULL, *required = NULL, *outputs = NULL;
    FT_UInt gid;
    FT_ULong cp;
    unsigned lookup, lookup_count;
    size_t glyph;
    cleartty_status status = CLEARTTY_OK;
    bitmap_coverage coverage = {0};
    colr_directory colr = {0};
    svg_font *svg = NULL;
    uint64_t colr_work_left = UINT64_C(256) * 1024u * 1024u;
    const hb_set_allocator_t set_allocator={&font->data->shared_memory,hb_shared_allocate,hb_shared_deallocate};
    if ((normalized=hb_set_create_with_allocator(&set_allocator))==NULL ||
        (required=hb_set_create_with_allocator(&set_allocator))==NULL ||
        (outputs=hb_set_create_with_allocator(&set_allocator))==NULL) {
        status=hb_shared_status(&font->data->shared_memory);
        if (status==CLEARTTY_OK) status=CLEARTTY_DEPENDENCY_ERROR;
        goto cleanup;
    }
    bool bitmap_face = !FT_IS_SCALABLE(face) || FT_HAS_SBIX(face);
    stl_allocator svg_allocator = {font,font_scratch_allocate,font_scratch_deallocate};
    status = svg_font_create(svg_allocator,font->data->face,face,&svg); if (status != CLEARTTY_OK) goto cleanup;
    if (svg != NULL && font->data->atlas_format != CLEARTTY_ATLAS_RGBA8) { status = CLEARTTY_INVALID_DATA; goto cleanup; }
    status = font_admit_sbix(font->data->face,face,outline); if (status != CLEARTTY_OK) goto cleanup;
    status = colr_directory_init(font->data->face, (uint32_t)font->data->glyph_count, &colr);
    if (status != CLEARTTY_OK) goto cleanup;
    if (colr.count != 0u && font->data->atlas_format != CLEARTTY_ATLAS_RGBA8) { status = CLEARTTY_INVALID_DATA; goto cleanup; }
    if (bitmap_face && FT_IS_SFNT(face) && !FT_HAS_COLOR(face)) {
        status = bitmap_coverage_init(font->data->face, face->size->metrics.x_ppem, face->size->metrics.y_ppem, &coverage);
        if (status != CLEARTTY_OK) goto cleanup;
    }
    if (!hb_set_allocation_successful(normalized) || !hb_set_allocation_successful(required) ||
        !hb_set_allocation_successful(outputs)) { status = CLEARTTY_OUT_OF_MEMORY; goto cleanup; }
    /* NF nominal glyphs are served by contextual rasters. Preserve the raw
     * raster when an ordinary Unicode alias or any GSUB output can use it. */
    for (cp = FT_Get_First_Char(face, &gid); gid != 0u; cp = FT_Get_Next_Char(face, cp, &gid)) {
        if (gid >= font->data->glyph_count) { status = CLEARTTY_INVALID_DATA; goto cleanup; }
        uint32_t scalar = (uint32_t)cp; bool present = true;
        if (charset) { status = font_charset_lookup(charset,scalar,&scalar,&present); if (status != CLEARTTY_OK) goto cleanup; }
        if (face->charmap != NULL && (face->charmap->encoding == FT_ENCODING_UNICODE || charset) &&
            present && cleartty_nf_lookup(scalar) != NULL) hb_set_add(normalized, gid);
        else hb_set_add(required, gid);
    }
    if (!hb_set_allocation_successful(normalized) || !hb_set_allocation_successful(required)) {
        status = CLEARTTY_OUT_OF_MEMORY; goto cleanup;
    }
    lookup_count = hb_ot_layout_table_get_lookup_count(font->data->face, HB_OT_TAG_GSUB);
    for (lookup = 0u; lookup < lookup_count; ++lookup) {
        hb_set_clear(outputs);
        hb_ot_layout_lookup_collect_glyphs(font->data->face, HB_OT_TAG_GSUB, lookup, NULL, NULL, NULL, outputs);
        if (!hb_set_allocation_successful(outputs)) { status = CLEARTTY_OUT_OF_MEMORY; goto cleanup; }
        if (!hb_set_is_empty(outputs) && hb_set_get_max(outputs) >= font->data->glyph_count) {
            status = CLEARTTY_INVALID_DATA; goto cleanup;
        }
        hb_set_union(required, outputs);
        if (!hb_set_allocation_successful(required)) { status = CLEARTTY_OUT_OF_MEMORY; goto cleanup; }
    }
    if (!hb_set_allocation_successful(normalized) || !hb_set_allocation_successful(required)) {
        status = CLEARTTY_OUT_OF_MEMORY; goto cleanup;
    }
    for (glyph = 0u; glyph < font->data->glyph_count; ++glyph) {
        bool color_layers = false;
        bool foreground_layers = false;
        unsigned expected_layers = 0u;
        if (svg_font_has(svg,(uint32_t)glyph)) {
            status = font_pack_svg(atlas_owner,svg,(uint32_t)glyph,&font->data->glyphs[glyph]);
            if (status != CLEARTTY_OK) goto cleanup;
            continue;
        }
        if (bitmap_face && !hb_set_has(required, (hb_codepoint_t)glyph) &&
            !hb_set_has(normalized, (hb_codepoint_t)glyph)) continue;
        if (!FT_IS_SFNT(face)) {
            FT_Error error = FT_Load_Glyph(face,(FT_UInt)glyph,FT_LOAD_SBITS_ONLY);
            if (error != 0 || face->glyph->format != FT_GLYPH_FORMAT_BITMAP) {
                status = error == FT_Err_Out_Of_Memory ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_INVALID_DATA; goto cleanup;
            }
            if (face->glyph->advance.x < 0 || face->glyph->advance.x > 4096*64) { status = CLEARTTY_INVALID_DATA; goto cleanup; }
            font->data->glyphs[glyph].advance = (int32_t)face->glyph->advance.x;
            status = font_pack(atlas_owner,face->glyph,&font->data->glyphs[glyph]);
            if (status != CLEARTTY_OK) goto cleanup;
            continue;
        }
        if (coverage.blob != NULL) {
            status = bitmap_coverage_require(&coverage, (uint32_t)glyph);
            if (status != CLEARTTY_OK) goto cleanup;
        }
        if (bitmap_face && FT_HAS_COLOR(face)) {
            /* sbix can report success with an empty bitmap when its entry is
             * absent. Validate actual PNG coverage rather than treating that
             * as a requested empty glyph or accepting its backing outline. */
            hb_blob_t *png = hb_ot_color_glyph_reference_png(font->data->font, (hb_codepoint_t)glyph);
            bool present = hb_blob_get_length(png) != 0u;
            hb_blob_destroy(png);
            if (!present) { status = CLEARTTY_INVALID_DATA; goto cleanup; }
        }
        if (outline != NULL) {
            status = font_pack_sbix(atlas_owner,face,outline,(FT_UInt)glyph,&font->data->glyphs[glyph]);
            if (status != CLEARTTY_OK) goto cleanup;
            continue;
        }
        if (!FT_HAS_COLOR(face) && hb_set_has(normalized, (hb_codepoint_t)glyph) &&
            !hb_set_has(required, (hb_codepoint_t)glyph)) continue;
        if (font->data->atlas_format == CLEARTTY_ATLAS_RGBA8) {
            FT_OpaquePaint paint = {0};
            FT_LayerIterator layers = {0};
            FT_UInt layer, color;
            /* Keep the established v0 representation for dual-record glyphs.
             * Selection precedes decoding; errors never try another format. */
            expected_layers = hb_ot_color_glyph_get_layers(font->data->face,
                (hb_codepoint_t)glyph, 0u, NULL, NULL);
            if (expected_layers == 0u) {
                bool declared = colr_directory_has(&colr, (uint32_t)glyph);
                bool present = FT_Get_Color_Glyph_Paint(face, (FT_UInt)glyph, FT_COLOR_NO_ROOT_TRANSFORM, &paint) != 0;
                if (declared || present) {
                    if (!declared || !present) { status = CLEARTTY_INVALID_DATA; goto cleanup; }
                    status = font_pack_colr(atlas_owner, face, &colr, (uint32_t)glyph, &colr_work_left, &font->data->glyphs[glyph]);
                    if (status != CLEARTTY_OK) goto cleanup;
                    continue;
                }
            }
            if (expected_layers != 0u) {
                color_layers = true;
                for (unsigned i = 0u; i < expected_layers; ++i) {
                    if (!FT_Get_Color_Glyph_Layer(face, (FT_UInt)glyph, &layer, &color, &layers)) {
                        status = CLEARTTY_INVALID_DATA; goto cleanup;
                    }
                    if (color == 0xffffu) foreground_layers = true;
                }
            }
        }
        if (foreground_layers) {
            status = font_pack_layers(atlas_owner, face, (FT_UInt)glyph, expected_layers, &font->data->glyphs[glyph]);
            if (status != CLEARTTY_OK) goto cleanup;
            continue;
        }
        FT_Int32 load_flags = bitmap_face ? FT_LOAD_SBITS_ONLY | FT_LOAD_COLOR :
            font->data->atlas_format == CLEARTTY_ATLAS_RGBA8 ? FT_LOAD_COLOR : FT_LOAD_NO_BITMAP;
        if (FT_Load_Glyph(face, (FT_UInt)glyph, FT_LOAD_DEFAULT | load_flags) != 0 ||
            (bitmap_face && face->glyph->format != FT_GLYPH_FORMAT_BITMAP) ||
            FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL) != 0) {
            status = CLEARTTY_INVALID_DATA; goto cleanup;
        }
        /* FreeType can return a successful gray outline after a color-layer
         * render fails. That changes the requested representation, so reject it. */
        if (color_layers && face->glyph->bitmap.pixel_mode != FT_PIXEL_MODE_BGRA) {
            status = CLEARTTY_INVALID_DATA; goto cleanup;
        }
        if (bitmap_face && FT_HAS_COLOR(face) && face->glyph->bitmap.pixel_mode != FT_PIXEL_MODE_BGRA) {
            status = CLEARTTY_INVALID_DATA; goto cleanup;
        }
        status = font_pack(atlas_owner, face->glyph, &font->data->glyphs[glyph]);
        if (status != CLEARTTY_OK) goto cleanup;
    }
cleanup:
    svg_font_destroy(svg);
    colr_directory_destroy(&colr);
    if (coverage.blob != NULL) hb_blob_destroy(coverage.blob);
    hb_set_destroy(outputs); hb_set_destroy(required); hb_set_destroy(normalized);
    return status;
}

/* Non-SFNT files have no OpenType cmap/hmtx. These callbacks borrow immutable
 * constructor-owned data, so FreeType can still die before publication. */
static hb_bool_t legacy_nominal(hb_font_t *hb_font, void *data, hb_codepoint_t cp,
    hb_codepoint_t *glyph, void *user) {
    (void)hb_font; (void)user;
    const font_data *owner = data;
    const nominal_entry *found = nominal_cache_find(owner->nominal_index,cp);
    if (found == NULL) return false;
    *glyph = found->glyph; return true;
}
static hb_position_t legacy_advance(hb_font_t *hb_font, void *data, hb_codepoint_t glyph, void *user) {
    (void)hb_font; (void)user;
    const font_data *owner = data;
    return glyph < owner->glyph_count ? owner->glyphs[glyph].advance : 0;
}
static hb_bool_t legacy_extents(hb_font_t *hb_font, void *data, hb_codepoint_t glyph,
    hb_glyph_extents_t *extents, void *user) {
    (void)hb_font; (void)user;
    const font_data *owner = data;
    if (glyph >= owner->glyph_count) return false;
    const cached_glyph *ink = &owner->glyphs[glyph];
    *extents = (hb_glyph_extents_t){ink->left*64,ink->top*64,(int32_t)ink->width*64,-(int32_t)ink->height*64};
    return true;
}
static hb_bool_t legacy_font_extents(hb_font_t *hb_font, void *data, hb_font_extents_t *extents, void *user) {
    (void)hb_font; (void)user;
    const font_data *owner = data;
    memset(extents,0,sizeof(*extents));
    extents->ascender = owner->metrics.baseline*64;
    extents->descender = (owner->metrics.baseline-(int32_t)owner->metrics.cell_height)*64;
    return true;
}
/* BDF/PCF/FNT have no OpenType tables. Their admitted nominal/metrics callbacks
 * below provide the actual font behavior; no mutable table builder is needed. */
static hb_blob_t *legacy_table(hb_face_t *face,hb_tag_t tag,void *context) {
    (void)face;(void)tag;(void)context;return hb_blob_get_empty();
}

static cleartty_status font_legacy_mapping(cleartty_font *font,FT_Face face,font_charset *charset) {
    stl_status mapped=vec_alloc_new_bytes(sizeof(nominal_entry),_Alignof(nominal_entry),
        FONT_CACHE_LIMIT,&font->data->allocator,&font->data->nominal_glyphs);
    if (mapped!=STL_OK) return status_from_allocation(mapped);
    FT_UInt glyph; FT_ULong cp;
    for (cp = FT_Get_First_Char(face,&glyph); glyph != 0u; cp = FT_Get_Next_Char(face,cp,&glyph)) {
        if (cp > UINT32_MAX || glyph >= font->data->glyph_count) return CLEARTTY_INVALID_DATA;
        uint32_t scalar = (uint32_t)cp, index = glyph;
        if (charset) { bool present = false; cleartty_status status = font_charset_lookup(charset,scalar,&scalar,&present); if (status != CLEARTTY_OK) return status; if (!present) continue; }
        if (scalar > 0x10ffffu || (scalar >= 0xd800u && scalar <= 0xdfffu)) return CLEARTTY_INVALID_DATA;
        const nominal_entry entry={scalar,index};
        mapped=vec_alloc_push(font->data->nominal_glyphs,&entry);
        if (mapped!=STL_OK) return status_from_allocation(mapped);
    }
    cleartty_status finished=nominal_cache_finish(font->data->nominal_glyphs,&font->data->nominal_index);
    if (finished!=CLEARTTY_OK) return finished;
    /* BDF's admitted profile encodes every glyph exactly once. PCF permits
     * unencoded glyphs and aliases; its raw encoding table is validated separately. */
    if (strcmp(FT_Get_Font_Format(face),"BDF") == 0 &&
        vec_size(vec_alloc_view(font->data->nominal_glyphs)) != font->data->glyph_count-1u) return CLEARTTY_INVALID_DATA;
    const hb_face_allocator_t face_allocator={&font->data->shared_memory,hb_shared_allocate,hb_shared_deallocate};
    font->data->face = hb_face_create_for_tables_with_allocator(legacy_table,NULL,NULL,&face_allocator);
    if (font->data->face == NULL) {
        cleartty_status status=hb_shared_status(&font->data->shared_memory);
        return status!=CLEARTTY_OK?status:CLEARTTY_DEPENDENCY_ERROR;
    }
    hb_face_set_glyph_count(font->data->face,(unsigned)font->data->glyph_count);
    hb_face_set_upem(font->data->face,font->data->options.pixel_height);
    hb_face_make_immutable(font->data->face);
    font->data->font = hb_font_create_with_allocator(font->data->face,&face_allocator);
    if (font->data->font == NULL) {
        cleartty_status status=hb_shared_status(&font->data->shared_memory);
        return status!=CLEARTTY_OK?status:CLEARTTY_DEPENDENCY_ERROR;
    }
    hb_font_funcs_t *funcs = hb_font_funcs_create_with_allocator(&face_allocator);
    if (funcs == NULL) {
        cleartty_status status=hb_shared_status(&font->data->shared_memory);
        return status!=CLEARTTY_OK?status:CLEARTTY_DEPENDENCY_ERROR;
    }
    hb_font_funcs_set_nominal_glyph_func(funcs,legacy_nominal,NULL,NULL);
    hb_font_funcs_set_glyph_h_advance_func(funcs,legacy_advance,NULL,NULL);
    hb_font_funcs_set_glyph_extents_func(funcs,legacy_extents,NULL,NULL);
    hb_font_funcs_set_font_h_extents_func(funcs,legacy_font_extents,NULL,NULL);
    if (!hb_font_funcs_allocation_successful(funcs)) {
        hb_font_funcs_destroy(funcs);
        cleartty_status status=hb_shared_status(&font->data->shared_memory);
        return status!=CLEARTTY_OK?status:CLEARTTY_DEPENDENCY_ERROR;
    }
    hb_font_funcs_make_immutable(funcs);
    hb_font_set_funcs(font->data->font,funcs,font->data,NULL); hb_font_funcs_destroy(funcs);
    return CLEARTTY_OK;
}

/* Face/metrics are fixed by the cache owner. Codepoint distinguishes aliases
 * with different constraints; the two entries distinguish available cell spans.
 * Construction is the only mutation phase. Row shaping only borrows entries. */
static cleartty_status font_cache_symbols(cleartty_font *font, FT_Face face,
                                         cleartty_font *atlas_owner,
                                         const cleartty_font_metrics *metrics,font_charset *charset) {
    FT_UInt gid;
    FT_ULong cp;
    stl_status mapped=vec_alloc_new_bytes(sizeof(symbol_entry),_Alignof(symbol_entry),
        FONT_CACHE_LIMIT,&font->data->allocator,&font->data->symbol_cache);
    if (mapped!=STL_OK) return status_from_allocation(mapped);
    for (cp = FT_Get_First_Char(face, &gid); gid != 0u;
         cp = FT_Get_Next_Char(face, cp, &gid)) {
        uint32_t codepoint = (uint32_t)cp;
        if (charset) { bool present = false; cleartty_status status = font_charset_lookup(charset,codepoint,&codepoint,&present); if (status != CLEARTTY_OK) return status; if (!present) continue; }
        const cleartty_nf_constraint *constraint = cleartty_nf_lookup(codepoint);
        symbol_glyphs variants = {0};
        FT_Matrix previous_matrix = {0};
        FT_Vector previous_delta = {0};
        bool previous_ready = false;
        unsigned span;
        if (constraint == NULL) continue;
        if (gid >= font->data->glyph_count) return CLEARTTY_INVALID_DATA;
        if (font->data->glyphs[gid].colored) continue; /* Preserve the primary's palette glyph. */
        for (span = 1u; span <= 2u; ++span) {
            FT_BBox box;
            FT_Matrix matrix;
            FT_Vector delta;
            cleartty_nf_transform transform;
            double dx, dy;
            cleartty_status status;
            FT_Set_Transform(face, NULL, NULL);
            if (FT_Load_Glyph(face, gid, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) != 0 ||
                face->glyph->format != FT_GLYPH_FORMAT_OUTLINE) return CLEARTTY_INVALID_DATA;
            FT_Outline_Get_CBox(&face->glyph->outline, &box);
            if (box.xMax <= box.xMin || box.yMax <= box.yMin) continue;
            transform = nf_transform_for_height(constraint,
                ((double)box.xMax - (double)box.xMin) / 64.0,
                ((double)box.yMax - (double)box.yMin) / 64.0,
                metrics->cell_width, metrics->cell_height, span, font->data->icon_height_scale);
            /* FreeType FT_Pos is long: 64-bit on LP64, 32-bit on Windows.
             * Convert at the floating-point geometry boundary, as above. */
            dx = transform.translate_x * 64.0 - (double)box.xMin * transform.scale_x;
            dy = ((double)metrics->baseline - transform.translate_y) * 64.0 -
                (double)box.yMax * transform.scale_y;
            if (!isfinite(transform.scale_x) || !isfinite(transform.scale_y) ||
                transform.scale_x < 0.0 || transform.scale_y < 0.0 ||
                transform.scale_x > 32767.0 || transform.scale_y > 32767.0 ||
                !isfinite(dx) || !isfinite(dy) || dx < INT32_MIN || dx > INT32_MAX ||
                dy < INT32_MIN || dy > INT32_MAX) return CLEARTTY_CAPACITY_EXCEEDED;
            matrix.xx = (FT_Fixed)(transform.scale_x * 65536.0 + 0.5);
            matrix.yy = (FT_Fixed)(transform.scale_y * 65536.0 + 0.5);
            matrix.xy = matrix.yx = 0;
            delta.x = (FT_Pos)llround(dx);
            delta.y = (FT_Pos)llround(dy);
            /* Equal linear transforms and pixel phases share pixels, retaining
             * distinct whole-pixel bearings within the fixed atlas budget. */
            if (previous_ready && matrix.xx == previous_matrix.xx && matrix.yy == previous_matrix.yy) {
                int64_t shift_x = (int64_t)delta.x - previous_delta.x;
                int64_t shift_y = (int64_t)delta.y - previous_delta.y;
                if (shift_x % 64 == 0 && shift_y % 64 == 0) {
                    int64_t left = (int64_t)variants.width[0].left + shift_x / 64;
                    int64_t top = (int64_t)variants.width[0].top + shift_y / 64;
                    if (left < INT16_MIN || left > INT16_MAX || top < INT16_MIN || top > INT16_MAX)
                        return CLEARTTY_CAPACITY_EXCEEDED;
                    variants.width[span - 1u] = variants.width[0];
                    variants.width[span - 1u].left = (int16_t)left;
                    variants.width[span - 1u].top = (int16_t)top;
                    continue;
                }
            }
            FT_Set_Transform(face, &matrix, &delta);
            if (FT_Load_Glyph(face, gid, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) != 0 ||
                FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL) != 0)
                return CLEARTTY_INVALID_DATA;
            status = font_pack(atlas_owner, face->glyph, &variants.width[span - 1u]);
            if (status != CLEARTTY_OK) return status;
            previous_matrix = matrix; previous_delta = delta; previous_ready = true;
        }
        const symbol_entry entry={codepoint,(uint32_t)vec_size(vec_alloc_view(font->data->symbol_cache)),variants};
        mapped=vec_alloc_push(font->data->symbol_cache,&entry);
        if (mapped!=STL_OK) return status_from_allocation(mapped);
    }
    FT_Set_Transform(face, NULL, NULL);
    return symbol_cache_finish(font->data->symbol_cache,&font->data->symbol_index);
}

static cleartty_status font_apply_axes(FT_Library library, FT_Face face,
    const cleartty_font_axes *axes, uint32_t weight, float *design, unsigned *out_count) {
    FT_MM_Var *metadata = NULL;
    FT_Fixed coordinates[CLEARTTY_FONT_MAX_AXES];
    cleartty_status status = CLEARTTY_OK;
    FT_Error error;
    unsigned i;
    *out_count = 0u;
    if (axes == NULL || (axes->count == 0u && weight == 0u)) return CLEARTTY_OK;
    if (!FT_HAS_MULTIPLE_MASTERS(face)) {
        if (axes->count != 0u || (weight != 0u && font_physical_weight(face) != weight)) return CLEARTTY_INVALID_DATA;
        return CLEARTTY_OK;
    }
    error = FT_Get_MM_Var(face, &metadata);
    if (error != 0) return error == FT_Err_Out_Of_Memory ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_INVALID_DATA;
    if (metadata->num_axis == 0u) { status = CLEARTTY_INVALID_DATA; goto cleanup; }
    if (metadata->num_axis > CLEARTTY_FONT_MAX_AXES) { status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup; }
    if (weight != 0u) {
        for (i = 0u; i < metadata->num_axis; ++i)
            if (metadata->axis[i].tag == FT_MAKE_TAG('w','g','h','t')) break;
        if (i == metadata->num_axis) {
            const TT_OS2 *os2 = FT_Get_Sfnt_Table(face, FT_SFNT_OS2);
            if (os2 == NULL || os2->version == 0xffffu || os2->usWeightClass != weight) {
                status = CLEARTTY_INVALID_DATA; goto cleanup;
            }
        }
    }
    for (i = 0u; i < metadata->num_axis; ++i) {
        const FT_Var_Axis *axis = &metadata->axis[i];
        if (axis->minimum > axis->def || axis->def > axis->maximum) { status = CLEARTTY_INVALID_DATA; goto cleanup; }
        coordinates[i] = axis->def;
        bool explicit_axis = false;
        for (uint32_t j = 0u; j < axes->count; ++j) if (axes->values[j].tag == axis->tag) explicit_axis = true;
        if (weight != 0u && !explicit_axis && axis->tag == FT_MAKE_TAG('w','g','h','t')) {
            FT_Fixed requested = (FT_Fixed)(weight * 65536u);
            if (requested < axis->minimum || requested > axis->maximum) { status = CLEARTTY_INVALID_DATA; goto cleanup; }
            coordinates[i] = requested;
        }
        for (uint32_t j = 0u; j < axes->count; ++j) if (axes->values[j].tag == axis->tag) {
            double fixed = (double)axes->values[j].value * 65536.0;
            FT_Fixed value = (FT_Fixed)(fixed + (fixed < 0.0 ? -0.5 : 0.5));
            if (value < axis->minimum || value > axis->maximum) { status = CLEARTTY_INVALID_DATA; goto cleanup; }
            coordinates[i] = value;
        }
        design[i] = (float)((double)coordinates[i] / 65536.0);
        /* HB's public design-coordinate ABI is float. Canonicalize FT to the
         * same representable value, including defaults, instead of letting
         * the two engines use different low bits from an fvar coordinate. */
        coordinates[i] = (FT_Fixed)((double)design[i] * 65536.0);
        if (coordinates[i] < axis->minimum || coordinates[i] > axis->maximum) {
            status = CLEARTTY_INVALID_DATA; goto cleanup;
        }
    }
    for (uint32_t j = 0u; j < axes->count; ++j) {
        for (i = 0u; i < metadata->num_axis && axes->values[j].tag != metadata->axis[i].tag; ++i) {}
        if (i == metadata->num_axis) { status = CLEARTTY_INVALID_DATA; goto cleanup; }
    }
    error = FT_Set_Var_Design_Coordinates(face, metadata->num_axis, coordinates);
    if (error != 0) status = error == FT_Err_Out_Of_Memory ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_INVALID_DATA;
    else *out_count = metadata->num_axis;
cleanup:
    (void)FT_Done_MM_Var(library, metadata);
    return status;
}

static cleartty_status font_create_face(stl_allocator allocator, vstr face_bytes, const cleartty_font_options *options,
                                       float icon_height_scale, uint32_t face_index,
                                       const cleartty_font_axes *axes, uint32_t weight,
                                       cleartty_font *grid_owner,
                                       cleartty_font **out_font) {
    cleartty_font *font = NULL;
    FT_Library library = NULL;
    FT_Face face = NULL, outline = NULL;
    font_decoded bdf_backend = {0},decoded_source = {0};
    fnt_container winfonts; vstr winfont_bytes = {0}; size_t winfont_offset = 0u;
    font_charset legacy_charset = {0};
    ft_memory_owner memory;
    ft_memory_init(&memory, allocator);
    float design[CLEARTTY_FONT_MAX_AXES];
    unsigned axis_count = 0u;
    cleartty_status status = CLEARTTY_INVALID_DATA;
    if (out_font == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out_font = NULL;
    if (!allocator_valid(allocator) || options == NULL || !vstr_is_valid(face_bytes) ||
        face_bytes.len == 0u || face_bytes.len > 64u * 1024u * 1024u ||
        options->pixel_height < 4u || options->pixel_height > 128u ||
        options->atlas_width == 0u || options->atlas_width > 4096u ||
        options->atlas_height == 0u || options->atlas_height > 4096u ||
        options->max_columns == 0u || options->max_columns > 4096u || face_index > 255u ||
        !isfinite(icon_height_scale) || icon_height_scale < CLEARTTY_NF_ICON_HEIGHT_MIN_SCALE ||
        icon_height_scale > CLEARTTY_NF_ICON_HEIGHT_MAX_SCALE)
        return CLEARTTY_INVALID_ARGUMENT;
    *out_font = NULL;
    status=cleartty_font_language_status();
    if(status!=CLEARTTY_OK)return status;
    if (!cleartty_nf_validate_tables()) return CLEARTTY_INVALID_DATA;
    size_t source_budget = grid_owner != NULL ? FONT_SOURCE_BYTES-grid_owner->data->chain_source_bytes : FONT_SOURCE_BYTES;
    if (source_budget == 0u) return CLEARTTY_CAPACITY_EXCEEDED;
    status = font_source_decode(allocator,face_bytes,source_budget,&decoded_source); if (status != CLEARTTY_OK) return status;
    if (decoded_source.bytes.data != NULL) face_bytes = decoded_source.bytes;
    if (face_bytes.len > source_budget) { status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup; }
    status = font_collect_winfont(allocator,face_bytes,&winfonts); if (status != CLEARTTY_OK) goto cleanup;
    if (winfonts.count) {
        if (face_index >= winfonts.count) { status = CLEARTTY_INVALID_DATA; goto cleanup; }
        winfont_bytes = winfonts.fonts[face_index].bytes; winfont_offset = (size_t)(winfont_bytes.data-face_bytes.data);
    }
    status = font_prepare_bdf(allocator,face_bytes,&bdf_backend); if (status != CLEARTTY_OK) goto cleanup;
    status = CLEARTTY_INVALID_DATA;
    void *storage = NULL; size_t bytes = 0u;
    status = array_allocate(allocator, 1u, sizeof(*font), &storage, &bytes);
    if (status != CLEARTTY_OK) goto cleanup;
    font = storage; font->allocator = allocator; font->construction_memory = &memory;
    storage = NULL;
    status = font_storage(font, 1u, sizeof(*font->data), &storage, &bytes);
    if (status != CLEARTTY_OK) goto cleanup;
    font->data = storage; font->data->allocator = allocator;
    if (font_refs_init(&font->data->references, 1u) != SALTS_OK) abort();
    hb_shared_init(&font->data->shared_memory,allocator,&memory.failure);
    font->data->options = *options;
    font->data->source_length = font->data->chain_source_bytes = face_bytes.len;
    font->data->source_face_index = face_index; font->data->source_weight = weight;
    if (axes != NULL) font->data->source_axes = *axes;
    font->data->icon_height_scale = icon_height_scale;
    font->data->pack_x = font->data->pack_y = 1u;
    storage = NULL;
    status = font_storage(font, face_bytes.len, 1u, &storage, &bytes);
    if (status != CLEARTTY_OK) goto cleanup;
    font->data->face_bytes = storage;
    memcpy(font->data->face_bytes, face_bytes.data, face_bytes.len);
    face_bytes = vstr_from_buf((const char *)font->data->face_bytes,face_bytes.len);
    if (winfonts.count) winfont_bytes.data = face_bytes.data+winfont_offset;
    font_source_close(&decoded_source);
    status = CLEARTTY_INVALID_DATA;
    if (FT_New_Library(&memory.memory, &library) != 0) goto cleanup;
    FT_Add_Default_Modules(library);
    if (memory.failure != CLEARTTY_OK) goto cleanup;
    FT_Set_Default_Properties(library);
    if (memory.failure != CLEARTTY_OK) goto cleanup;
    const FT_Byte *decoder_bytes = winfonts.count ? (const FT_Byte *)winfont_bytes.data : bdf_backend.bytes.data != NULL ? (const FT_Byte *)bdf_backend.bytes.data : font->data->face_bytes;
    size_t decoder_length = winfonts.count ? winfont_bytes.len : bdf_backend.bytes.data != NULL ? bdf_backend.bytes.len : face_bytes.len;
    if (FT_New_Memory_Face(library, decoder_bytes, (FT_Long)decoder_length, winfonts.count ? 0 : (FT_Long)face_index, &face) != 0) goto cleanup;
    font->data->source_italic = (face->style_flags & FT_STYLE_FLAG_ITALIC) != 0;
    if (memory.failure != CLEARTTY_OK) goto cleanup;
    bool bitmap_face = !FT_IS_SCALABLE(face) || FT_HAS_SBIX(face);
    bool legacy = !FT_IS_SFNT(face);
    const char *format = FT_Get_Font_Format(face); if (format == NULL) goto cleanup;
    bool winfont = strcmp(format,"Windows FNT") == 0;
    bool pcf = strcmp(format,"PCF") == 0;
    if (pcf) {
        status = font_pcf_charset(allocator,face,&legacy_charset); if (status != CLEARTTY_OK) goto cleanup;
        status = CLEARTTY_INVALID_DATA;
    }
    if (winfont) { status = font_fnt_charset(allocator,face,&legacy_charset); if (status != CLEARTTY_OK) goto cleanup; status = CLEARTTY_INVALID_DATA; }
    if ((legacy && (!font_is_legacy(face) || face->charmap == NULL ||
            (!winfont && !pcf && face->charmap->encoding != FT_ENCODING_UNICODE) || font_physical_weight(face) == 0u)) ||
        (bitmap_face && !FT_HAS_FIXED_SIZES(face)) ||
        face->num_glyphs <= 0 || face->num_glyphs > 65536)
        goto cleanup;
    if (bitmap_face && face->num_fixed_sizes > FONT_MAX_STRIKES) {
        status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup;
    }
    font->data->atlas_format = FT_HAS_COLOR(face) ? CLEARTTY_ATLAS_RGBA8 : CLEARTTY_ATLAS_R8;
    storage = NULL;
    status = font_storage(font, (size_t)options->atlas_width * options->atlas_height,
        font->data->atlas_format == CLEARTTY_ATLAS_RGBA8 ? 4u : 1u, &storage, &font->data->atlas_bytes);
    if (status != CLEARTTY_OK) goto cleanup;
    font->data->atlas = storage;
    status = font_apply_axes(library, face, axes, weight, design, &axis_count);
    if (status != CLEARTTY_OK) goto cleanup;
    font->data->mtsdf_eligible = face_index == 0u && axis_count == 0u &&
        !legacy && !bitmap_face && !FT_HAS_COLOR(face);
    status = CLEARTTY_INVALID_DATA;
    if (!bitmap_face) {
        if (FT_Set_Pixel_Sizes(face, 0u, options->pixel_height) != 0) goto cleanup;
    } else {
        int strike = -1;
        for (int i = 0; i < face->num_fixed_sizes; ++i) {
            if (face->available_sizes[i].y_ppem != (FT_Pos)options->pixel_height * 64) continue;
            if (strike != -1) goto cleanup;
            strike = i;
        }
        if (strike == -1 || FT_Select_Size(face, strike) != 0) goto cleanup;
    }
    if (FT_HAS_SBIX_OVERLAY(face)) {
        FT_Parameter parameter = {FT_PARAM_TAG_IGNORE_SBIX,NULL}; FT_Open_Args args = {0};
        args.flags = FT_OPEN_MEMORY|FT_OPEN_PARAMS; args.memory_base = font->data->face_bytes; args.memory_size = (FT_Long)face_bytes.len;
        args.num_params = 1; args.params = &parameter;
        if (FT_Open_Face(library,&args,(FT_Long)face_index,&outline) != 0 || !FT_IS_SCALABLE(outline) ||
            outline->num_glyphs != face->num_glyphs) goto cleanup;
        if (axis_count != 0u) {
            FT_Fixed coordinates[CLEARTTY_FONT_MAX_AXES];
            if (FT_Get_Var_Design_Coordinates(face,axis_count,coordinates) != 0 ||
                FT_Set_Var_Design_Coordinates(outline,axis_count,coordinates) != 0) goto cleanup;
        }
        if (FT_Set_Pixel_Sizes(outline,0u,options->pixel_height) != 0) goto cleanup;
    }
    if (legacy) {
        status = winfont ? font_admit_fnt(allocator,winfont_bytes,face) : strcmp(FT_Get_Font_Format(face),"PCF") == 0 ?
            font_admit_pcf(face_bytes,face,&legacy_charset) : font_admit_bdf(allocator,face_bytes,face);
        if (status != CLEARTTY_OK) goto cleanup;
    }
    status = CLEARTTY_INVALID_DATA;
    font->data->glyph_count = (size_t)face->num_glyphs;
    storage = NULL;
    status = font_storage(font, font->data->glyph_count, sizeof(*font->data->glyphs),
        &storage, &font->data->glyph_bytes);
    if (status != CLEARTTY_OK) goto cleanup;
    font->data->glyphs = storage;
    status = CLEARTTY_INVALID_DATA;
    if (grid_owner != NULL) font->data->metrics = grid_owner->data->metrics;
    else {
        if (FT_Get_Char_Index(face, 'M') == 0u || FT_Get_Char_Index(face, ' ') == 0u ||
            FT_Load_Char(face, (FT_ULong)'M', bitmap_face ? FT_LOAD_SBITS_ONLY | FT_LOAD_COLOR : FT_LOAD_DEFAULT) != 0) goto cleanup;
        if (face->glyph->advance.x <= 0 || face->glyph->advance.x > 4096 * 64 ||
            face->size->metrics.height <= 0 || face->size->metrics.height > 4096 * 64 ||
            face->size->metrics.ascender < 0 || face->size->metrics.ascender > 4096 * 64)
            goto cleanup;
        font->data->metrics.cell_width = (uint32_t)((face->glyph->advance.x + 63) / 64);
        font->data->metrics.cell_height = (uint32_t)((face->size->metrics.height + 63) / 64);
        font->data->metrics.baseline = (int32_t)((face->size->metrics.ascender + 63) / 64);
        if (font->data->metrics.cell_width == 0u || font->data->metrics.cell_height == 0u) goto cleanup;
    }
    const hb_blob_allocator_t blob_allocator={&font->data->shared_memory,hb_shared_allocate,hb_shared_deallocate};
    font->data->blob = hb_blob_create_with_allocator((const char *)font->data->face_bytes,
        (unsigned)face_bytes.len, HB_MEMORY_MODE_READONLY, NULL, NULL,&blob_allocator);
    if (font->data->blob == NULL) {
        status=hb_shared_status(&font->data->shared_memory);
        if (status==CLEARTTY_OK) status=CLEARTTY_OUT_OF_MEMORY;
        goto cleanup;
    }
    if (legacy) {
        status = font_legacy_mapping(font,face,pcf || winfont ? &legacy_charset : NULL); if (status != CLEARTTY_OK) goto cleanup;
    } else {
        const hb_face_allocator_t face_allocator={&font->data->shared_memory,hb_shared_allocate,hb_shared_deallocate};
        font->data->face = hb_face_create_with_allocator(font->data->blob,face_index,&face_allocator);
        if (font->data->face == NULL) {
            status=hb_shared_status(&font->data->shared_memory);
            if (status==CLEARTTY_OK) status=CLEARTTY_INVALID_DATA;
            goto cleanup;
        }
        font->data->font = hb_font_create_with_allocator(font->data->face,&face_allocator);
        if (font->data->font == NULL) {
            status=hb_shared_status(&font->data->shared_memory);
            if (status==CLEARTTY_OK) status=CLEARTTY_DEPENDENCY_ERROR;
            goto cleanup;
        }
    }
    status = hb_buffer_create_owned(allocator,&memory.failure,&font->buffer_memory,&font->buffer);
    if (status != CLEARTTY_OK) goto cleanup;
    if (hb_blob_get_length(font->data->blob) == 0u ||
        hb_face_get_glyph_count(font->data->face) != font->data->glyph_count ||
        !hb_buffer_pre_allocate(font->buffer, options->max_columns * CLEARTTY_GRAPHEME_MAX_SCALARS * 4u)) {
        status = CLEARTTY_OUT_OF_MEMORY; goto cleanup;
    }
    hb_font_set_scale(font->data->font, (int)options->pixel_height * 64,
                       (int)options->pixel_height * 64);
    hb_font_set_ppem(font->data->font, options->pixel_height, options->pixel_height);
    if (axis_count != 0u) hb_font_set_var_coords_design(font->data->font, design, axis_count);
    status = font_rasterize(font,face,outline,font,pcf || winfont ? &legacy_charset : NULL);
    if (status != CLEARTTY_OK) goto cleanup;
    status = font_cache_symbols(font,face,font,&font->data->metrics,pcf || winfont ? &legacy_charset : NULL);
    if (status != CLEARTTY_OK) goto cleanup;
    hb_font_make_immutable(font->data->font);
    if (memory.failure != CLEARTTY_OK) goto cleanup;
    status=font_data_status(font->data);
    if (status!=CLEARTTY_OK) goto cleanup;
    if (outline != NULL) (void)FT_Done_Face(outline);
    (void)FT_Done_Face(face);
    (void)FT_Done_Library(library);
    if (memory.bytes != 0u) abort();
    font_source_close(&bdf_backend);
    font_charset_close(&legacy_charset);
    font->data->shared_memory.construction_failure = NULL;
    font->buffer_memory.construction_failure = NULL;
    font->construction_memory = NULL;
    *out_font = font;
    return CLEARTTY_OK;

cleanup:
    font_charset_close(&legacy_charset);
    if (outline != NULL) (void)FT_Done_Face(outline);
    if (face != NULL) (void)FT_Done_Face(face);
    font_source_close(&bdf_backend);
    font_source_close(&decoded_source);
    if (library != NULL) (void)FT_Done_Library(library);
    if (memory.bytes != 0u) abort();
    if (memory.failure != CLEARTTY_OK) status = memory.failure;
    cleartty_font_destroy(font);
    return status;
}

cleartty_status cleartty_font_create(stl_allocator allocator, vstr face_bytes, const cleartty_font_options *options,
                            cleartty_font **out_font) {
    return font_create_face(allocator, face_bytes, options, 1.0f, 0u, NULL, 0u, NULL, out_font);
}

cleartty_status cleartty_font_get_metrics(const cleartty_font *font, cleartty_font_metrics *out) {
    if (font == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out = font->data->metrics;
    return CLEARTTY_OK;
}

cleartty_status cleartty_font_create_configured(stl_allocator allocator, cleartty_font_source source, const cleartty_font_options *options,
    float icon_height_scale, const cleartty_font_axes *axes, uint32_t weight, cleartty_font **out_font) {
    if (out_font == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out_font = NULL;
    if (axes == NULL || cleartty_font_axes_validate(axes) != CLEARTTY_OK ||
        (weight != 0u && (weight < 100u || weight > 1000u))) return CLEARTTY_INVALID_ARGUMENT;
    return font_create_face(allocator, source.bytes, options, icon_height_scale, source.face_index, axes, weight, NULL, out_font);
}
/* Consumes next, including on error; published only with its root owner. */
static cleartty_status font_attach(cleartty_font *font, cleartty_font *next) {
    if (font->additional_count == CLEARTTY_FONT_ATLAS_MAX-1u) { cleartty_font_destroy(next); return CLEARTTY_CAPACITY_EXCEEDED; }
    next->atlas_index = (uint8_t)(font->additional_count+1u);
    font->additional[font->additional_count++] = next;
    font->data->chain_source_bytes += next->data->source_length;
    if (next->data->paint_count > CLEARTTY_PAINT_MAX_RECORDS-font->data->paint_count) return CLEARTTY_CAPACITY_EXCEEDED;
    next->paint_base = font->data->paint_count;
    if (next->data->paint_count != 0u) {
        if (font->data->paints == NULL) {
            void *storage = NULL;
            cleartty_status status = array_allocate(font->allocator, CLEARTTY_PAINT_MAX_RECORDS, sizeof(*font->data->paints),
                &storage, &font->data->paint_bytes);
            if (status != CLEARTTY_OK) return status;
            font->data->paints = storage;
        }
        memcpy(font->data->paints+font->data->paint_count, next->data->paints,
            (size_t)next->data->paint_count*sizeof(*font->data->paints));
        font->data->paint_count += next->data->paint_count;
    }
    return CLEARTTY_OK;
}

cleartty_status cleartty_font_create_chain(stl_allocator allocator, const cleartty_font_source *sources,
    size_t count, const cleartty_font_options *options, float icon_height_scale,
    const cleartty_font_axes *axes, uint32_t weight, cleartty_font **out_font) {
    if (out_font == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out_font = NULL;
    if (sources == NULL || count == 0u || count > CLEARTTY_FONT_CHAIN_MAX ||
        axes == NULL || cleartty_font_axes_validate(axes) != CLEARTTY_OK ||
        (weight != 0u && (weight < 100u || weight > 1000u))) return CLEARTTY_INVALID_ARGUMENT;
    for (size_t i = 0u; i < count; ++i)
        if (!vstr_is_valid(sources[i].bytes) || sources[i].bytes.len == 0u ||
            sources[i].bytes.len > FONT_SOURCE_BYTES || sources[i].face_index > 255u)
            return CLEARTTY_INVALID_ARGUMENT;
    cleartty_font *font = NULL;
    cleartty_status status = font_create_face(allocator, sources[0].bytes, options,
        icon_height_scale, sources[0].face_index, axes, weight, NULL, &font);
    if (status != CLEARTTY_OK) return status;
    const cleartty_font_axes no_axes = {0};
    for (size_t i = 1u; i < count; ++i) {
        cleartty_font *next = NULL;
        status = font_create_face(allocator, sources[i].bytes, options, icon_height_scale,
            sources[i].face_index, &no_axes, weight, font, &next);
        if (status != CLEARTTY_OK) { cleartty_font_destroy(font); return status; }
        status = font_attach(font,next);
        if (status != CLEARTTY_OK) { cleartty_font_destroy(font); return status; }
    }
    font->coverage_count = count-1u;
    *out_font = font; return CLEARTTY_OK;
}

cleartty_status cleartty_font_create_styled_chain(stl_allocator allocator, const cleartty_font_source *sources,
    size_t count, const cleartty_font_style_source styles[CLEARTTY_FONT_STYLE_COUNT-1],
    const cleartty_font_options *options, float icon_height_scale,
    const cleartty_font_axes *axes, uint32_t weight, cleartty_font **out_font) {
    if (out_font == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out_font = NULL;
    if (styles == NULL) return CLEARTTY_INVALID_ARGUMENT;
    for (size_t i = 0u; i < CLEARTTY_FONT_STYLE_COUNT-1u; ++i) {
        const cleartty_font_style_source *style = &styles[i];
        if (!vstr_is_valid(style->source.bytes) || style->source.face_index > 255u) return CLEARTTY_INVALID_ARGUMENT;
        if (style->source.bytes.len == 0u) {
            if (style->source.face_index != 0u || style->weight != 0u) return CLEARTTY_INVALID_ARGUMENT;
        } else if (style->weight < 100u || style->weight > 1000u) return CLEARTTY_INVALID_ARGUMENT;
    }
    cleartty_font *font = NULL;
    cleartty_status status = cleartty_font_create_chain(allocator,sources,count,options,icon_height_scale,axes,weight,&font);
    if (status != CLEARTTY_OK) return status;
    if (font->data->source_italic) { cleartty_font_destroy(font); return CLEARTTY_INVALID_DATA; }
    font->styled = true;
    for (size_t i = 1u; i < CLEARTTY_FONT_STYLE_COUNT; ++i) font->style_slots[i] = UINT8_MAX;
    const cleartty_font_axes no_axes = {0};
    for (size_t i = 0u; i < CLEARTTY_FONT_STYLE_COUNT-1u; ++i) {
        if (styles[i].source.bytes.len == 0u) continue;
        cleartty_font *next = NULL;
        status = font_create_face(allocator,styles[i].source.bytes,options,icon_height_scale,
            styles[i].source.face_index,&no_axes,styles[i].weight,font,&next);
        if (status != CLEARTTY_OK) { cleartty_font_destroy(font); return status; }
        if (next->data->source_italic != (i != 0u)) {
            cleartty_font_destroy(next); cleartty_font_destroy(font); return CLEARTTY_INVALID_DATA;
        }
        uint8_t slot = (uint8_t)(font->additional_count+1u);
        status = font_attach(font,next);
        if (status != CLEARTTY_OK) { cleartty_font_destroy(font); return status; }
        font->style_slots[i+1u] = slot;
    }
    *out_font = font; return CLEARTTY_OK;
}
cleartty_status cleartty_font_clone(stl_allocator allocator, const cleartty_font *source,cleartty_font **out_font) {
    if (out_font == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out_font = NULL;
    if (source == NULL || !allocator_valid(allocator)) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_status shared_status=font_shared_status(source);
    if (shared_status!=CLEARTTY_OK) return shared_status;
    void *storage = NULL; size_t bytes = 0u;
    cleartty_status status = array_allocate(allocator, 1u, sizeof(cleartty_font), &storage, &bytes);
    if (status != CLEARTTY_OK) return status;
    cleartty_font *copy = storage; copy->allocator = allocator;
    status = hb_buffer_create_owned(allocator,NULL,&copy->buffer_memory,&copy->buffer);
    if (status != CLEARTTY_OK) { cleartty_font_destroy(copy); return status; }
    status = font_data_retain(source->data);
    if (status != CLEARTTY_OK) { cleartty_font_destroy(copy); return status; }
    copy->data = source->data;
    copy->atlas_index = source->atlas_index; copy->paint_base = source->paint_base;
    copy->coverage_count = source->coverage_count; copy->styled = source->styled;
    memcpy(copy->style_slots,source->style_slots,sizeof(copy->style_slots));
    for (size_t i = 0u; i < source->additional_count; ++i) {
        status = cleartty_font_clone(allocator, source->additional[i], &copy->additional[i]);
        if (status != CLEARTTY_OK) { cleartty_font_destroy(copy); return status; }
        ++copy->additional_count;
    }
    *out_font = copy;
    return CLEARTTY_OK;
}

cleartty_status cleartty_font_get_atlas(const cleartty_font *font, cleartty_font_atlas *out) {
    if (font == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out = (cleartty_font_atlas){font->data->atlas,
        (size_t)font->data->options.atlas_width * font->data->options.atlas_height *
            (font->data->atlas_format == CLEARTTY_ATLAS_RGBA8 ? 4u : 1u),
        font->data->options.atlas_width, font->data->options.atlas_height, font->data->atlas_format};
    return CLEARTTY_OK;
}
cleartty_status cleartty_font_get_paints(const cleartty_font *font, const cleartty_paint_instruction **out_items, uint32_t *out_count) {
    if (font == NULL || out_items == NULL || out_count == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out_items = font->data->paints; *out_count = font->data->paint_count; return CLEARTTY_OK;
}

cleartty_status cleartty_font_get_atlas_count(const cleartty_font *font, size_t *out_count) {
    if (font == NULL || out_count == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out_count = font->additional_count+1u; return CLEARTTY_OK;
}
cleartty_status cleartty_font_get_atlas_at(const cleartty_font *font, size_t index, cleartty_font_atlas *out) {
    if (font == NULL || out == NULL || index > font->additional_count) return CLEARTTY_INVALID_ARGUMENT;
    return cleartty_font_get_atlas(index == 0u ? font : font->additional[index-1u],out);
}
static cleartty_status font_data_status(const font_data *data) {
    cleartty_status status=hb_shared_status(&data->shared_memory);
    if (status!=CLEARTTY_OK) return status;
    if (!hb_face_data_successful(data->face)) return CLEARTTY_INVALID_DATA;
    if(!hb_font_allocation_successful(data->font))return CLEARTTY_DEPENDENCY_ERROR;
    return cleartty_font_language_status();
}
static cleartty_status font_shared_status(const cleartty_font *font) {
    cleartty_status status=font_data_status(font->data);
    if (status!=CLEARTTY_OK) return status;
    for(size_t i=0u;i<font->additional_count;++i) {
        status=font_data_status(font->additional[i]->data);
        if (status!=CLEARTTY_OK) return status;
    }
    return CLEARTTY_OK;
}
static cleartty_status font_nominal(const cleartty_font *font,uint32_t cp,hb_codepoint_t *out) {
    cleartty_status status=font_data_status(font->data);
    if (status!=CLEARTTY_OK) return status;
    hb_codepoint_t glyph=0u;
    bool present=hb_font_get_nominal_glyph(font->data->font,cp,&glyph)!=0;
    status=font_data_status(font->data);
    if (status==CLEARTTY_OK) *out=present?glyph:0u;
    return status;
}
cleartty_status cleartty_font_has_codepoint(const cleartty_font *font, uint32_t cp, bool *out) {
    if (font == NULL || out == NULL || cp > 0x10ffffu || (cp >= 0xd800u && cp <= 0xdfffu))
        return CLEARTTY_INVALID_ARGUMENT;
    cleartty_status status=font_shared_status(font);
    if (status!=CLEARTTY_OK) return status;
    hb_codepoint_t glyph=0u;
    status=font_nominal(font,cp,&glyph);
    if (status!=CLEARTTY_OK) return status;
    for(size_t i=0u;glyph==0u && i<font->coverage_count;++i) {
        status=font_nominal(font->additional[i],cp,&glyph);
        if (status!=CLEARTTY_OK) return status;
    }
    *out=glyph!=0u;return CLEARTTY_OK;
}

static cleartty_status font_covers_text(const cleartty_font *font,cleartty_grapheme_view text,bool *out) {
    for(size_t i=0u;i<text.length;++i) {
        uint32_t cp=text.scalars[i];
        if(cp==0x200du || cp==0xfe0eu || cp==0xfe0fu ||
            (cp>=0xe0020u && cp<=0xe007fu) || (cp>=0xe0100u && cp<=0xe01efu)) continue;
        hb_codepoint_t glyph=0u;cleartty_status status=font_nominal(font,cp,&glyph);
        if(status!=CLEARTTY_OK) return status;
        if(glyph==0u) {*out=false;return CLEARTTY_OK;}
    }
    *out=true;return CLEARTTY_OK;
}
static cleartty_status font_slot_for_text(const cleartty_font *font,cleartty_grapheme_view text,size_t *out) {
    bool present;cleartty_status status=font_covers_text(font,text,&present);
    if(status!=CLEARTTY_OK) return status;
    if(present) {*out=0u;return CLEARTTY_OK;}
    for(size_t i=0u;i<font->coverage_count;++i) {
        status=font_covers_text(font->additional[i],text,&present);
        if(status!=CLEARTTY_OK) return status;
        if(present) {*out=i+1u;return CLEARTTY_OK;}
    }
    *out=SIZE_MAX;return CLEARTTY_OK;
}
cleartty_status cleartty_font_resolve_grapheme(const cleartty_font *font, cleartty_grapheme_view text, size_t *out) {
    if (font == NULL || out == NULL || text.scalars == NULL || text.length == 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (text.length > CLEARTTY_GRAPHEME_MAX_SCALARS) return CLEARTTY_CAPACITY_EXCEEDED;
    for (size_t i = 0u; i < text.length; ++i)
        if (text.scalars[i] > 0x10ffffu || (text.scalars[i] >= 0xd800u && text.scalars[i] <= 0xdfffu)) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_status status=font_shared_status(font);
    return status==CLEARTTY_OK?font_slot_for_text(font,text,out):status;
}
static cleartty_status font_face_for_text(cleartty_font *font,cleartty_grapheme_view text,unsigned style,cleartty_font **out) {
    if(font->styled && style!=0u) {
        size_t primary=font->style_slots[style];
        if(primary==UINT8_MAX) {*out=NULL;return CLEARTTY_OK;}
        cleartty_font *face=font->additional[primary-1u];bool present;
        cleartty_status status=font_covers_text(face,text,&present);
        if(status!=CLEARTTY_OK) return status;
        if(present) {*out=face;return CLEARTTY_OK;}
        for(size_t i=0u;i<font->coverage_count;++i) {
            status=font_covers_text(font->additional[i],text,&present);
            if(status!=CLEARTTY_OK) return status;
            if(present) {*out=font->additional[i];return CLEARTTY_OK;}
        }
        *out=NULL;return CLEARTTY_OK;
    }
    size_t slot;cleartty_status status=font_slot_for_text(font,text,&slot);
    if(status==CLEARTTY_OK) *out=slot==SIZE_MAX?NULL:slot==0u?font:font->additional[slot-1u];
    return status;
}


static uint32_t font_foreground(const cleartty_cell *cell) {
    return (cell->attrs & CLEARTTY_ATTR_INVERSE) != 0u ? cell->background : cell->foreground;
}

vstr font_mtsdf_source(const cleartty_font *font, size_t atlas) {
    if (atlas > font->additional_count) return (vstr){0};
    const font_data *data = atlas == 0u ? font->data : font->additional[atlas - 1u]->data;
    return data->mtsdf_eligible ? vstr_from_buf((const char *)data->face_bytes, data->source_length) : (vstr){0};
}

/* O(columns + shaped glyphs); all caller-side storage is preallocated. */
cleartty_status font_build_row(cleartty_font *font, const cleartty_render_state *state,
    uint32_t row, cleartty_cell_text *instances, font_mtsdf_glyph *details,
    size_t capacity, size_t *out_count) {
    uint32_t start = 0u;
    size_t total = 0u;
    if (font == NULL || state == NULL || out_count == NULL || row >= state->rows ||
        (capacity != 0u && instances == NULL)) return CLEARTTY_INVALID_ARGUMENT;
    *out_count = 0u;
    cleartty_status shared_status=font_shared_status(font);
    if (shared_status!=CLEARTTY_OK) return shared_status;
    if (state->cols > font->data->options.max_columns) return CLEARTTY_CAPACITY_EXCEEDED;
    for (uint32_t col = 0u; col < state->cols; ++col) {
        const cleartty_cell *cell = cleartty_render_state_cell(state, row, col);
        cleartty_grapheme_view text;
        if (cleartty_cell_is_continuation(cell)) continue;
        if (cleartty_grapheme_decode(state->graphemes, &cell->codepoint, &text) != CLEARTTY_OK) return CLEARTTY_INVALID_DATA;
    }
    while (start < state->cols) {
        uint32_t end = start + 1u, col;
        const cleartty_cell *first = cleartty_render_state_cell(state, row, start);
        if (cleartty_cell_is_continuation(first)) { ++start; continue; }
        cleartty_grapheme_view first_text;
        cleartty_grapheme_metadata first_metadata;
        cleartty_font *face;
        if (cleartty_grapheme_decode(state->graphemes, &first->codepoint, &first_text) != CLEARTTY_OK) return CLEARTTY_INVALID_DATA;
        if (cleartty_grapheme_get_metadata(state->graphemes, &first->codepoint, &first_metadata) != CLEARTTY_OK) return CLEARTTY_INVALID_DATA;
        /* Missing coverage is a valid no-ink cluster, not malformed terminal
         * data. Keep its grid cells/text untouched and break shaping runs at
         * this boundary so ligatures cannot bridge the omitted cluster. */
        unsigned style = ((first->attrs & CLEARTTY_ATTR_BOLD) != 0u ? 1u : 0u) |
            ((first_metadata.attributes & CLEARTTY_TEXT_ITALIC) != 0u ? 2u : 0u);
        cleartty_status face_status=font_face_for_text(font,first_text,style,&face);
        if(face_status!=CLEARTTY_OK) return face_status;
        if (first_text.scalars[0] == CLEARTTY_IMAGE_PLACEHOLDER || face == NULL) { ++start; continue; }
        const uint32_t foreground = font_foreground(first);
        const bool no_min_contrast = cleartty_nf_no_min_contrast(first_text.scalars[0]);
        const bool symbol_run = symbol_cache_find(face->data->symbol_index,first_text.scalars[0]) != NULL;
        hb_glyph_info_t *info;
        hb_glyph_position_t *positions;
        unsigned count = 0u, i;
        uint32_t previous_cluster = UINT32_MAX;
        int64_t pen_x = 0;
        hb_feature_t features[3] = {
            {HB_TAG('l','i','g','a'), font->data->options.ligatures ? 1u : 0u, 0u, UINT_MAX},
            {HB_TAG('c','a','l','t'), font->data->options.ligatures ? 1u : 0u, 0u, UINT_MAX},
            {HB_TAG('k','e','r','n'), 0u, 0u, UINT_MAX}
        };
        while (end < state->cols) {
            const cleartty_cell *next = cleartty_render_state_cell(state, row, end);
            if (cleartty_cell_is_continuation(next)) { ++end; continue; }
            cleartty_grapheme_view next_text;
            cleartty_grapheme_metadata next_metadata;
            if (cleartty_grapheme_decode(state->graphemes, &next->codepoint, &next_text) != CLEARTTY_OK) return CLEARTTY_INVALID_DATA;
            if (cleartty_grapheme_get_metadata(state->graphemes, &next->codepoint, &next_metadata) != CLEARTTY_OK) return CLEARTTY_INVALID_DATA;
            if(next_text.scalars[0]==CLEARTTY_IMAGE_PLACEHOLDER) break;
            cleartty_font *next_face;
            face_status=font_face_for_text(font,next_text,
                ((next->attrs & CLEARTTY_ATTR_BOLD)!=0u?1u:0u) | ((next_metadata.attributes & CLEARTTY_TEXT_ITALIC)!=0u?2u:0u),&next_face);
            if(face_status!=CLEARTTY_OK) return face_status;
            if (next_face != face ||
                symbol_run || symbol_cache_find(face->data->symbol_index,next_text.scalars[0]) != NULL ||
                font_foreground(next) != foreground ||
                next_metadata.attributes != first_metadata.attributes ||
                (next->attrs & CLEARTTY_ATTR_STYLE_MASK) != (first->attrs & CLEARTTY_ATTR_STYLE_MASK) ||
                (!cleartty_cell_is_continuation(next) &&
                 cleartty_nf_no_min_contrast(next_text.scalars[0]) != no_min_contrast))
                break;
            ++end;
        }
        hb_buffer_clear_contents(face->buffer);
        hb_buffer_set_content_type(face->buffer, HB_BUFFER_CONTENT_TYPE_UNICODE);
        hb_buffer_set_direction(face->buffer, HB_DIRECTION_LTR);
        for (col = start; col < end; ++col) {
            const cleartty_cell *cell = cleartty_render_state_cell(state, row, col);
            cleartty_grapheme_view text;
            size_t scalar;
            if (cleartty_cell_is_continuation(cell)) continue;
            if (cleartty_grapheme_decode(state->graphemes, &cell->codepoint, &text) != CLEARTTY_OK) return CLEARTTY_INVALID_DATA;
            for (scalar = 0u; scalar < text.length; ++scalar) hb_buffer_add(face->buffer, text.scalars[scalar], col);
        }
        hb_buffer_guess_segment_properties(face->buffer);
        shared_status=font_data_status(face->data);
        if(shared_status!=CLEARTTY_OK)return shared_status;
        const char *shapers[]={"ot",NULL};
        bool shaped=hb_shape_full(face->data->font,face->buffer,features,3u,shapers)!=0;
        shared_status=font_data_status(face->data);
        if(shared_status!=CLEARTTY_OK) return shared_status;
        if (face->buffer_memory.failure != CLEARTTY_OK) return face->buffer_memory.failure;
        if (!hb_buffer_allocation_successful(face->buffer)) return CLEARTTY_OUT_OF_MEMORY;
        if (!shaped) return CLEARTTY_DEPENDENCY_ERROR;
        info = hb_buffer_get_glyph_infos(face->buffer, &count);
        positions = hb_buffer_get_glyph_positions(face->buffer, NULL);
        for (i = 0u; i < count; ++i)
            if (info[i].codepoint >= face->data->glyph_count || info[i].cluster >= state->cols)
                return CLEARTTY_INVALID_DATA;
        unsigned cluster_end = 0u;
        unsigned cluster_start = 0u;
        for (i = 0u; i < count; ++i) {
            if (i == cluster_end) {
                bool missing = info[i].codepoint == 0u;
                cluster_start = i;
                cluster_end = i + 1u;
                while (cluster_end < count && info[cluster_end].cluster == info[i].cluster) {
                    missing = missing || info[cluster_end].codepoint == 0u;
                    ++cluster_end;
                }
                /* Glyph0 represents missing output, not a replacement to draw.
                 * Omit its whole shaped cluster, including any partial marks. */
                if (missing) { i = cluster_end - 1u; continue; }
            }
            const cached_glyph *glyph;
            int64_t bearing_x, bearing_y;
            bool normalized_symbol = false;
            glyph = &face->data->glyphs[info[i].codepoint];
            if (symbol_run) {
                uint32_t cluster = info[i].cluster;
                cleartty_grapheme_view text;
                hb_codepoint_t nominal = 0u;
                uint32_t codepoint;
                if (cleartty_grapheme_decode(state->graphemes, &cleartty_render_state_cell(state, row, cluster)->codepoint, &text) != CLEARTTY_OK)
                    return CLEARTTY_INVALID_DATA;
                codepoint = text.scalars[0];
                shared_status=font_nominal(face,codepoint,&nominal);
                if(shared_status!=CLEARTTY_OK) return shared_status;
                const symbol_glyphs *variants = symbol_cache_find(face->data->symbol_index,codepoint);
                bool line_end = cluster + 1u == state->cols;
                uint32_t next = line_end ? 0u :
                    cleartty_render_state_cell(state, row, cluster + 1u)->codepoint;
                if (!line_end) {
                    cleartty_grapheme_view next_text;
                    if (cleartty_grapheme_decode(state->graphemes, &next, &next_text) != CLEARTTY_OK) return CLEARTTY_INVALID_DATA;
                    next = next_text.scalars[0];
                }
                unsigned span = cleartty_nf_constraint_width(codepoint, next, line_end);
                if (variants == NULL || span < 1u || span > 2u) return CLEARTTY_INVALID_DATA;
                if (info[i].codepoint == nominal) {
                    glyph = &variants->width[span - 1u];
                    normalized_symbol = true;
                }
            }
            if (previous_cluster != info[i].cluster) {
                pen_x = 0;
                previous_cluster = info[i].cluster;
            }
            bearing_x = (pen_x + positions[i].x_offset) / 64 + glyph->left;
            bearing_y = (int64_t)font->data->metrics.baseline - glyph->top -
                positions[i].y_offset / 64;
            if (normalized_symbol) {
                bearing_x = glyph->left;
                bearing_y = (int64_t)font->data->metrics.baseline - glyph->top;
            }
            pen_x += positions[i].x_advance;
            if (glyph->width == 0u || glyph->height == 0u) continue;
            if (bearing_x < INT16_MIN || bearing_x > INT16_MAX ||
                bearing_y < INT16_MIN || bearing_y > INT16_MAX)
                return CLEARTTY_CAPACITY_EXCEEDED;
            if (total < capacity) {
                cleartty_cell_text *output = &instances[total];
                *output = (cleartty_cell_text){0};
                output->glyph_x = glyph->x;
                output->glyph_y = glyph->y;
                output->glyph_w = glyph->width;
                output->glyph_h = glyph->height;
                output->bearing_x = (int16_t)bearing_x;
                output->bearing_y = (int16_t)bearing_y;
                output->grid_x = (uint16_t)info[i].cluster;
                output->grid_y = (uint16_t)row;
                output->color[0] = (uint8_t)(foreground >> 24u);
                output->color[1] = (uint8_t)(foreground >> 16u);
                output->color[2] = (uint8_t)(foreground >> 8u);
                output->color[3] = (uint8_t)foreground;
                output->atlas = face->atlas_index;
                if (glyph->colored) output->flags |= CLEARTTY_CELL_COLOR_GLYPH;
                if (glyph->layer_count != 0u) {
                    output->flags |= (uint8_t)(CLEARTTY_CELL_LAYERED_COLOR | (glyph->layer_count - 1u));
                    if (glyph->linear_color) output->flags |= CLEARTTY_CELL_LINEAR_COLOR;
                    output->padding[0] = (uint8_t)glyph->foreground_layers;
                    output->padding[1] = (uint8_t)(glyph->foreground_layers >> 8u);
                }
                if (glyph->paint_graph) {
                    output->flags = CLEARTTY_CELL_PAINT_GRAPH;
                    uint32_t index = face->paint_base+glyph->paint_index;
                    output->padding[0] = (uint8_t)index; output->padding[1] = (uint8_t)(index >> 8u);
                }
                if (no_min_contrast) output->flags |= CLEARTTY_CELL_NO_MIN_CONTRAST;
                if (details != NULL) {
                    details[total] = (font_mtsdf_glyph){0};
                    if (face->data->mtsdf_eligible && !symbol_run && !glyph->colored &&
                        cluster_start == i && cluster_end == i + 1u) {
                        const cleartty_cell *cell = cleartty_render_state_cell(state, row, info[i].cluster);
                        cleartty_grapheme_view text;
                        shared_status = cleartty_grapheme_decode(state->graphemes, &cell->codepoint, &text);
                        if (shared_status != CLEARTTY_OK) return shared_status;
                        if (text.length == 1u) {
                            hb_codepoint_t nominal;
                            shared_status = font_nominal(face, text.scalars[0], &nominal);
                            if (shared_status != CLEARTTY_OK) return shared_status;
                            if (nominal == info[i].codepoint)
                                details[total] = (font_mtsdf_glyph){text.scalars[0], glyph->left, glyph->top};
                        }
                    }
                }
            }
            ++total;
        }
        start = end;
    }
    *out_count = total;
    return total > capacity ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK;
}

cleartty_status cleartty_font_build_row(cleartty_font *font, const cleartty_render_state *state,
    uint32_t row, cleartty_cell_text *instances, size_t capacity, size_t *out_count) {
    return font_build_row(font, state, row, instances, NULL, capacity, out_count);
}

void cleartty_font_destroy(cleartty_font *font) {
    if (font == NULL) return;
    for (size_t i = 0u; i < font->additional_count; ++i) cleartty_font_destroy(font->additional[i]);
    if (font->buffer != NULL) hb_buffer_destroy(font->buffer);
    if (font->buffer_memory.bytes != 0u) abort();
    font_data *data = font->data;
    font->allocator.deallocate(font->allocator.context, font, sizeof(*font));
    if (data == NULL || !font_data_release(data)) return;
    if (data->paints != NULL) data->allocator.deallocate(data->allocator.context, data->paints, data->paint_bytes);
    vec_alloc_destroy(data->symbol_cache);
    if (data->font != NULL) hb_font_destroy(data->font);
    vec_alloc_destroy(data->nominal_glyphs);
    if (data->face != NULL) hb_face_destroy(data->face);
    if (data->blob != NULL) hb_blob_destroy(data->blob);
    if (hb_shared_used(&data->shared_memory) != 0u) abort();
    if (data->glyphs != NULL) data->allocator.deallocate(data->allocator.context, data->glyphs, data->glyph_bytes);
    if (data->atlas != NULL) data->allocator.deallocate(data->allocator.context, data->atlas, data->atlas_bytes);
    if (data->face_bytes != NULL) data->allocator.deallocate(data->allocator.context, data->face_bytes, data->source_length);
    data->allocator.deallocate(data->allocator.context, data, sizeof(*data));
}
