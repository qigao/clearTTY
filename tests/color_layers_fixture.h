#ifndef CLEARTTY_TEST_COLOR_LAYERS_FIXTURE_H
#define CLEARTTY_TEST_COLOR_LAYERS_FIXTURE_H

#include <hb-ot.h>
#include <core/vstr.h>

static void test_color_u16(uint8_t *p, unsigned n) { p[0] = (uint8_t)(n >> 8u); p[1] = (uint8_t)n; }
static void test_color_u32(uint8_t *p, unsigned n) {
    p[0] = (uint8_t)(n >> 24u); p[1] = (uint8_t)(n >> 16u);
    p[2] = (uint8_t)(n >> 8u); p[3] = (uint8_t)n;
}

/* Test-only font assembly, using installed outlines through HarfBuzz's builder.
 * Three authored CPAL entries: translucent red, blue and transparent black.
 * Return owns its blob and no longer borrows source. Seventeen layers exercises
 * the production sixteen-layer rejection. No font asset is written or vendored. */
static hb_blob_t *test_color_layers_font(vstr source, const uint32_t *codepoints,
                                         const uint16_t *colors, unsigned count) {
    uint8_t colr[20u + 4u * 17u] = {0};
    uint8_t cpal[26] = {0}; hb_tag_t tags[64]; unsigned tag_count = 64u;
    hb_blob_t *input = NULL, *result = NULL;
    hb_face_t *face = NULL, *builder = NULL; hb_font_t *font = NULL;
    hb_codepoint_t base;
    if (count == 0u || count > 17u) return NULL;
    input = hb_blob_create(source.data, (unsigned)source.len, HB_MEMORY_MODE_READONLY, NULL, NULL);
    face = hb_face_create(input, 0u); font = hb_font_create(face); hb_ot_font_set_funcs(font);
    builder = hb_face_builder_create();
    if (!hb_font_get_nominal_glyph(font, 0x1f600u, &base) || base > UINT16_MAX) goto cleanup;
    test_color_u16(colr + 2u, 1u); test_color_u32(colr + 4u, 14u);
    test_color_u32(colr + 8u, 20u); test_color_u16(colr + 12u, count);
    test_color_u16(colr + 14u, base); test_color_u16(colr + 18u, count);
    for (unsigned i = 0u; i < count; ++i) {
        hb_codepoint_t glyph;
        if (!hb_font_get_nominal_glyph(font, codepoints[i], &glyph) || glyph > UINT16_MAX) goto cleanup;
        test_color_u16(colr + 20u + 4u * i, glyph); test_color_u16(colr + 22u + 4u * i, colors[i]);
    }
    test_color_u16(cpal + 2u, 3u); test_color_u16(cpal + 4u, 1u);
    test_color_u16(cpal + 6u, 3u); test_color_u32(cpal + 8u, 14u);
    cpal[14] = 20u; cpal[15] = 40u; cpal[16] = 220u; cpal[17] = 128u;
    cpal[18] = 170u; cpal[19] = 100u; cpal[20] = 30u; cpal[21] = 200u;
    if (hb_face_get_table_tags(face, 0u, &tag_count, tags) > 64u) goto cleanup;
    for (unsigned i = 0u; i < tag_count; ++i) {
        hb_blob_t *table;
        if (tags[i] == HB_TAG('C','O','L','R'))
            table = hb_blob_create((const char *)colr, 20u + 4u * count, HB_MEMORY_MODE_DUPLICATE, NULL, NULL);
        else if (tags[i] == HB_TAG('C','P','A','L'))
            table = hb_blob_create((const char *)cpal, sizeof(cpal), HB_MEMORY_MODE_DUPLICATE, NULL, NULL);
        else table = hb_face_reference_table(face, tags[i]);
        bool added = hb_blob_get_length(table) != 0u && hb_face_builder_add_table(builder, tags[i], table);
        hb_blob_destroy(table);
        if (!added) goto cleanup;
    }
    result = hb_face_reference_blob(builder);
    if (hb_blob_get_length(result) == 0u) { hb_blob_destroy(result); result = NULL; }
cleanup:
    if (builder != NULL) hb_face_destroy(builder);
    if (font != NULL) hb_font_destroy(font);
    if (face != NULL) hb_face_destroy(face);
    if (input != NULL) hb_blob_destroy(input);
    return result;
}

#endif
