#include "colr_internal.h"

static uint32_t colr_u16(const uint8_t *p) { return ((uint32_t)p[0] << 8u) | p[1]; }
static uint32_t colr_u24(const uint8_t *p) { return ((uint32_t)p[0] << 16u) | colr_u16(p + 1u); }
static uint32_t colr_u32(const uint8_t *p) { return (colr_u16(p) << 16u) | colr_u16(p + 2u); }
static bool colr_range(unsigned length, uint64_t offset, uint64_t size) {
    return offset <= length && size <= length - offset;
}
cleartty_status colr_directory_init(hb_face_t *face, uint32_t glyph_count, colr_directory *out) {
    out->blob = hb_face_reference_table(face, HB_TAG('C','O','L','R'));
    unsigned length;
    const uint8_t *bytes = (const uint8_t *)hb_blob_get_data(out->blob, &length);
    out->bytes = bytes;
    if (length == 0u) return CLEARTTY_OK;
    if (length < 14u) return CLEARTTY_INVALID_DATA;
    uint32_t version = colr_u16(bytes);
    if (version == 0u) return CLEARTTY_OK;
    if (version != 1u || length < 34u) return CLEARTTY_INVALID_DATA;
    out->base = colr_u32(bytes + 14u); out->clips = colr_u32(bytes + 22u);
    if (out->base != 0u) {
        if (!colr_range(length, out->base, 4u)) return CLEARTTY_INVALID_DATA;
        out->count = colr_u32(bytes + out->base);
        if (out->count > glyph_count) return CLEARTTY_INVALID_DATA;
        if (!colr_range(length, (uint64_t)out->base + 4u, (uint64_t)out->count * 6u)) return CLEARTTY_INVALID_DATA;
        uint32_t previous = 0u;
        for (uint32_t i = 0u; i < out->count; ++i) {
            const uint8_t *record = bytes + out->base + 4u + (size_t)i * 6u;
            uint32_t glyph = colr_u16(record), offset = colr_u32(record + 2u);
            if (glyph >= glyph_count || (i != 0u && glyph <= previous) || offset < 4u + (uint64_t)out->count * 6u ||
                !colr_range(length, (uint64_t)out->base + offset, 1u)) return CLEARTTY_INVALID_DATA;
            previous = glyph;
        }
    }
    if (out->clips != 0u) {
        if (!colr_range(length, out->clips, 5u) || bytes[out->clips] != 1u) return CLEARTTY_INVALID_DATA;
        out->clip_count = colr_u32(bytes + out->clips + 1u);
        if (out->clip_count > glyph_count || !colr_range(length, (uint64_t)out->clips + 5u,
            (uint64_t)out->clip_count * 7u)) return CLEARTTY_INVALID_DATA;
        uint32_t previous = 0u;
        for (uint32_t i = 0u; i < out->clip_count; ++i) {
            const uint8_t *record = bytes + out->clips + 5u + (size_t)i * 7u;
            uint32_t first = colr_u16(record), last = colr_u16(record + 2u), offset = colr_u24(record + 4u);
            uint64_t box = (uint64_t)out->clips + offset;
            if (first > last || last >= glyph_count || (i != 0u && first <= previous) ||
                offset < 5u + (uint64_t)out->clip_count * 7u || !colr_range(length, box, 1u)) return CLEARTTY_INVALID_DATA;
            unsigned format = bytes[(size_t)box];
            if ((format != 1u && format != 2u) || !colr_range(length, box, format == 1u ? 9u : 13u)) return CLEARTTY_INVALID_DATA;
            const uint8_t *rectangle = bytes + (size_t)box;
            if ((int16_t)colr_u16(rectangle + 1u) > (int16_t)colr_u16(rectangle + 5u) ||
                (int16_t)colr_u16(rectangle + 3u) > (int16_t)colr_u16(rectangle + 7u)) return CLEARTTY_INVALID_DATA;
            previous = last;
        }
    }
    return CLEARTTY_OK;
}
void colr_directory_destroy(colr_directory *directory) {
    if (directory->blob != NULL) hb_blob_destroy(directory->blob);
    *directory = (colr_directory){0};
}
bool colr_directory_has(const colr_directory *directory, uint32_t glyph) {
    uint32_t left = 0u, right = directory->count;
    while (left < right) {
        uint32_t mid = left + (right - left) / 2u;
        uint32_t code = colr_u16(directory->bytes + directory->base + 4u + (size_t)mid * 6u);
        if (code < glyph) left = mid + 1u; else right = mid;
    }
    return left < directory->count && colr_u16(directory->bytes + directory->base + 4u + (size_t)left * 6u) == glyph;
}
bool colr_directory_has_clip(const colr_directory *directory, uint32_t glyph) {
    uint32_t left = 0u, right = directory->clip_count;
    while (left < right) {
        uint32_t mid = left + (right - left) / 2u;
        const uint8_t *record = directory->bytes + directory->clips + 5u + (size_t)mid * 7u;
        if (glyph < colr_u16(record)) right = mid;
        else if (glyph > colr_u16(record + 2u)) left = mid + 1u;
        else return true;
    }
    return false;
}

