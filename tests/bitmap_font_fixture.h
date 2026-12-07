#ifndef CLEARTTY_BITMAP_FONT_FIXTURE_H
#define CLEARTTY_BITMAP_FONT_FIXTURE_H
#include <hb-ot.h>
#include <stdbool.h>
#include <string.h>

enum { TEST_BITMAP_SBIX = 0, TEST_BITMAP_CBDT = 1,
       TEST_BITMAP_MONO = 2, TEST_BITMAP_GRAY2 = 3, TEST_BITMAP_GRAY4 = 4, TEST_BITMAP_GRAY8 = 5,
       TEST_BITMAP_HUGE = 6 };
static void test_bitmap_u16(uint8_t *p, unsigned value) { p[0] = (uint8_t)(value >> 8u); p[1] = (uint8_t)value; }
static void test_bitmap_u32(uint8_t *p, uint32_t value) {
    p[0] = (uint8_t)(value >> 24u); p[1] = (uint8_t)(value >> 16u);
    p[2] = (uint8_t)(value >> 8u); p[3] = (uint8_t)value;
}
static bool test_bitmap_table(hb_face_t *face, hb_tag_t tag, const void *data, unsigned length) {
    hb_blob_t *blob = hb_blob_create(data, length, HB_MEMORY_MODE_DUPLICATE, NULL, NULL);
    bool ok = hb_blob_get_length(blob) == length && hb_face_builder_add_table(face, tag, blob);
    hb_blob_destroy(blob); return ok;
}
/* Authored five-glyph SFNT: space,A,M,U+1F600 at16ppem,8px advance. PNG bytes
 * were generated from known2x2 RGBA pixels with Python stdlib zlib, not a font
 * asset or a decoder-produced oracle. EBDT rows explicitly encode1/2/4/8 bits.
 * sbix includes empty outline tables to prove missing strikes cannot use them. */
static hb_blob_t *test_bitmap_font_weight(unsigned kind, bool omit_a, bool duplicate_strike, unsigned weight) {
    static const uint8_t color[] = {137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,2,0,0,0,2,
        8,6,0,0,0,114,182,13,36,0,0,0,22,73,68,65,84,120,156,99,248,207,192,240,31,8,27,24,128,244,
        127,32,135,1,0,62,216,6,123,141,224,50,142,0,0,0,0,73,69,78,68,174,66,96,130};
    static const uint8_t blank[] = {137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,2,0,0,0,2,
        8,6,0,0,0,114,182,13,36,0,0,0,11,73,68,65,84,120,156,99,96,64,7,0,0,18,0,1,119,241,250,
        0,0,0,0,0,73,69,78,68,174,66,96,130};
    uint8_t head[54] = {0}, hhea[36] = {0}, maxp[32] = {0}, os2[96] = {0}, hmtx[20] = {0};
    uint8_t cmap[76] = {0}, name[32] = {0}, image[1024] = {0}, location[192] = {0};
    uint8_t outlines[12] = {0}, loca[12] = {0};
    hb_face_t *builder = hb_face_builder_create(); hb_blob_t *result = NULL;
    bool huge = kind == TEST_BITMAP_HUGE;
    uint8_t huge_png[sizeof(color)]; memcpy(huge_png, color, sizeof(color));
    /* Valid IHDR/CRC requests1GiB of pixels; no such buffer is generated.
     * This exercises the production allocation bound before IDAT decoding. */
    huge_png[18] = huge_png[22] = 64u; huge_png[19] = huge_png[23] = 0u;
    huge_png[29] = 169u; huge_png[30] = 200u; huge_png[31] = 16u; huge_png[32] = 132u;
    if (huge) kind = TEST_BITMAP_SBIX;
    if (kind > TEST_BITMAP_GRAY8) goto cleanup;
    test_bitmap_u32(head, 0x00010000u); test_bitmap_u32(head + 4u, 0x00010000u);
    test_bitmap_u32(head + 12u, 0x5f0f3cf5u); test_bitmap_u16(head + 18u, 1024u);
    test_bitmap_u16(head + 40u, 1024u); test_bitmap_u16(head + 42u, 1024u); test_bitmap_u16(head + 46u, 8u);
    if (weight == 700u) test_bitmap_u16(head + 44u, 1u);
    test_bitmap_u32(hhea, 0x00010000u); test_bitmap_u16(hhea + 4u, 768u);
    test_bitmap_u16(hhea + 6u, 0xff00u); test_bitmap_u16(hhea + 10u, 512u); test_bitmap_u16(hhea + 34u, 5u);
    test_bitmap_u32(maxp, 0x00010000u); test_bitmap_u16(maxp + 4u, 5u);
    test_bitmap_u16(os2, 4u); test_bitmap_u16(os2 + 4u, weight); test_bitmap_u16(os2 + 6u, 5u);
    if (weight == 700u) test_bitmap_u16(os2 + 62u, 32u);
    test_bitmap_u16(os2 + 68u, 768u); test_bitmap_u16(os2 + 70u, 0xff00u);
    test_bitmap_u16(os2 + 74u, 768u); test_bitmap_u16(os2 + 76u, 256u);
    for (unsigned i = 0u; i < 5u; ++i) test_bitmap_u16(hmtx + i * 4u, 512u);
    test_bitmap_u16(cmap + 2u, 1u); test_bitmap_u16(cmap + 4u, 3u); test_bitmap_u16(cmap + 6u, 10u);
    test_bitmap_u32(cmap + 8u, 12u); test_bitmap_u16(cmap + 12u, 12u);
    test_bitmap_u32(cmap + 16u, 64u); test_bitmap_u32(cmap + 24u, 4u);
    const uint32_t cps[] = {32u, 65u, 77u, 0x1f600u};
    for (unsigned i = 0u; i < 4u; ++i) {
        test_bitmap_u32(cmap + 28u + i * 12u, cps[i]); test_bitmap_u32(cmap + 32u + i * 12u, cps[i]);
        test_bitmap_u32(cmap + 36u + i * 12u, i + 1u);
    }
    /* One Unicode family name, independent of any installed host font. */
    test_bitmap_u16(name + 2u, 1u); test_bitmap_u16(name + 4u, 18u);
    test_bitmap_u16(name + 6u, 3u); test_bitmap_u16(name + 8u, 1u); test_bitmap_u16(name + 10u, 0x409u);
    test_bitmap_u16(name + 12u, 1u); test_bitmap_u16(name + 14u, 12u);
    for (unsigned i = 0u; i < 6u; ++i) name[19u + i * 2u] = (uint8_t)"Bitmap"[i];
    if (!test_bitmap_table(builder, HB_TAG('h','e','a','d'), head, sizeof(head)) ||
        !test_bitmap_table(builder, HB_TAG('h','h','e','a'), hhea, sizeof(hhea)) ||
        !test_bitmap_table(builder, HB_TAG('m','a','x','p'), maxp, sizeof(maxp)) ||
        !test_bitmap_table(builder, HB_TAG('O','S','/','2'), os2, sizeof(os2)) ||
        !test_bitmap_table(builder, HB_TAG('h','m','t','x'), hmtx, sizeof(hmtx)) ||
        !test_bitmap_table(builder, HB_TAG('c','m','a','p'), cmap, sizeof(cmap)) ||
        !test_bitmap_table(builder, HB_TAG('n','a','m','e'), name, 30u)) goto cleanup;
    unsigned count = duplicate_strike ? 2u : 1u, image_length;
    if (kind == TEST_BITMAP_SBIX) {
        test_bitmap_u16(image, 1u); test_bitmap_u16(image + 2u, 1u); test_bitmap_u32(image + 4u, count);
        unsigned strike = 8u + count * 4u, offset = 28u;
        for (unsigned i = 0u; i < count; ++i) test_bitmap_u32(image + 8u + i * 4u, strike);
        test_bitmap_u16(image + strike, 16u); test_bitmap_u16(image + strike + 2u, 72u);
        for (unsigned gid = 0u; gid < 5u; ++gid) {
            test_bitmap_u32(image + strike + 4u + gid * 4u, offset);
            if (gid == 0u || (gid == 2u && omit_a)) continue;
            test_bitmap_u16(image + strike + offset, 1u); test_bitmap_u16(image + strike + offset + 2u, 10u);
            memcpy(image + strike + offset + 4u, "png ", 4u);
            const uint8_t *png = gid == 1u ? blank : huge ? huge_png : color;
            unsigned length = gid == 1u ? sizeof(blank) : sizeof(color);
            memcpy(image + strike + offset + 8u, png, length); offset += 8u + length;
        }
        test_bitmap_u32(image + strike + 24u, offset); image_length = strike + offset;
        if (!test_bitmap_table(builder, HB_TAG('g','l','y','f'), outlines, sizeof(outlines)) ||
            !test_bitmap_table(builder, HB_TAG('l','o','c','a'), loca, sizeof(loca)) ||
            !test_bitmap_table(builder, HB_TAG('s','b','i','x'), image, image_length)) goto cleanup;
    } else {
        bool colored = kind == TEST_BITMAP_CBDT;
        unsigned depth = colored ? 32u : 1u << (kind - TEST_BITMAP_MONO);
        unsigned array = 8u + count * 48u, subtable = array + 8u, offset = 0u;
        test_bitmap_u32(image, colored ? 0x00030000u : 0x00020000u);
        test_bitmap_u32(location, colored ? 0x00030000u : 0x00020000u); test_bitmap_u32(location + 4u, count);
        for (unsigned i = 0u; i < count; ++i) {
            uint8_t *size = location + 8u + i * 48u;
            test_bitmap_u32(size, array); test_bitmap_u32(size + 4u, 40u); test_bitmap_u32(size + 8u, 1u);
            size[16] = 12u; size[17] = 0xfcu; size[18] = 8u; size[19] = 1u;
            test_bitmap_u16(size + 42u, 4u); size[44] = size[45] = 16u; size[46] = (uint8_t)depth; size[47] = 1u;
        }
        test_bitmap_u16(location + array + 2u, 4u); test_bitmap_u32(location + array + 4u, 8u);
        test_bitmap_u16(location + subtable, 1u); test_bitmap_u16(location + subtable + 2u, colored ? 17u : 1u);
        test_bitmap_u32(location + subtable + 4u, 4u);
        for (unsigned gid = 0u; gid < 5u; ++gid) {
            test_bitmap_u32(location + subtable + 8u + gid * 4u, offset);
            if (gid == 0u || (gid == 2u && omit_a)) continue;
            uint8_t *glyph = image + 4u + offset;
            glyph[0] = 2u; glyph[1] = colored ? 2u : 4u; glyph[2] = 1u; glyph[3] = 12u; glyph[4] = 8u;
            if (colored) {
                const uint8_t *png = gid == 1u ? blank : color;
                unsigned length = gid == 1u ? sizeof(blank) : sizeof(color);
                test_bitmap_u32(glyph + 5u, length); memcpy(glyph + 9u, png, length); offset += 9u + length;
            } else {
                static const uint8_t rows[][8] = {{0xa0,0x50}, {0x1b,0xe4}, {0x05,0xaf,0xfa,0x50}, {0,85,170,255,255,170,85,0}};
                unsigned length = depth == 1u || depth == 2u ? 2u : depth == 4u ? 4u : 8u;
                if (gid != 1u) memcpy(glyph + 5u, rows[kind - TEST_BITMAP_MONO], length);
                offset += 5u + length;
            }
        }
        test_bitmap_u32(location + subtable + 28u, offset); image_length = 4u + offset;
        if (!test_bitmap_table(builder, colored ? HB_TAG('C','B','D','T') : HB_TAG('E','B','D','T'), image, image_length) ||
            !test_bitmap_table(builder, colored ? HB_TAG('C','B','L','C') : HB_TAG('E','B','L','C'), location, subtable + 32u)) goto cleanup;
    }
    result = hb_face_reference_blob(builder);
    if (hb_blob_get_length(result) == 0u) { hb_blob_destroy(result); result = NULL; }
cleanup:
    hb_face_destroy(builder); return result;
}
static hb_blob_t *test_bitmap_font(unsigned kind, bool omit_a, bool duplicate_strike) {
    return test_bitmap_font_weight(kind, omit_a, duplicate_strike, 400u);
}
/* Authored alternate EBLC layouts: fixed metrics2/5, short offsets3 and sparse
 * pairs4. The image data remains independent known mono rows. */
static inline hb_blob_t *test_bitmap_index_font(unsigned format, bool missing) {
    hb_blob_t *base = test_bitmap_font(TEST_BITMAP_MONO, false, false), *result = NULL;
    hb_face_t *source = NULL, *builder = NULL;
    uint8_t location[128] = {0}, data[64] = {0};
    hb_tag_t tags[32]; unsigned tag_count = 32u;
    if (base == NULL || format < 2u || format > 5u || (format == 2u && missing)) goto cleanup;
    unsigned length;
    source = hb_face_create(base, 0u); builder = hb_face_builder_create();
    hb_blob_t *original = hb_face_reference_table(source, HB_TAG('E','B','L','C'));
    const char *old = hb_blob_get_data(original, &length);
    if (length < 96u) { hb_blob_destroy(original); goto cleanup; }
    memcpy(location, old, 64u); hb_blob_destroy(original);
    location[48] = 0u; location[49] = 1u; /* first glyph1 */
    test_bitmap_u16(location + 56u, 1u);
    test_bitmap_u16(location + 64u, format);
    bool constant = format == 2u || format == 5u;
    test_bitmap_u16(location + 66u, constant ? 5u : 1u); test_bitmap_u32(location + 68u, 4u);
    test_bitmap_u32(data, 0x00020000u);
    unsigned offset = 0u, count = missing ? 3u : 4u;
    if (constant) {
        test_bitmap_u32(location + 72u, 2u);
        location[76] = 2u; location[77] = 4u; location[78] = 1u; location[79] = 12u; location[80] = 8u;
    }
    if (format == 4u) test_bitmap_u32(location + 72u, count);
    if (format == 5u) test_bitmap_u32(location + 84u, count);
    unsigned record = 0u;
    for (unsigned gid = 1u; gid <= 4u; ++gid) {
        if (format == 3u) test_bitmap_u16(location + 72u + (gid - 1u) * 2u, offset);
        if (gid == 2u && missing) continue;
        if (format == 4u) {
            test_bitmap_u16(location + 76u + record * 4u, gid); test_bitmap_u16(location + 78u + record * 4u, offset);
        }
        if (format == 5u) test_bitmap_u16(location + 88u + record * 2u, gid);
        uint8_t *glyph = data + 4u + offset;
        if (!constant) { glyph[0] = 2u; glyph[1] = 4u; glyph[2] = 1u; glyph[3] = 12u; glyph[4] = 8u; glyph += 5u; }
        if (gid != 1u) { glyph[0] = 0xa0u; glyph[1] = 0x50u; }
        offset += constant ? 2u : 7u; ++record;
    }
    unsigned loc_length;
    if (format == 2u) loc_length = 84u;
    else if (format == 3u) { test_bitmap_u16(location + 80u, offset); loc_length = 82u; }
    else if (format == 4u) {
        test_bitmap_u16(location + 76u + count * 4u, 5u); test_bitmap_u16(location + 78u + count * 4u, offset);
        loc_length = 76u + (count + 1u) * 4u;
    } else loc_length = 88u + count * 2u;
    test_bitmap_u32(location + 12u, loc_length - 56u);
    if (hb_face_get_table_tags(source, 0u, &tag_count, tags) > 32u) goto cleanup;
    for (unsigned i = 0u; i < tag_count; ++i) {
        if (tags[i] == HB_TAG('E','B','L','C')) {
            if (!test_bitmap_table(builder, tags[i], location, loc_length)) goto cleanup;
        } else if (tags[i] == HB_TAG('E','B','D','T')) {
            if (!test_bitmap_table(builder, tags[i], data, 4u + offset)) goto cleanup;
        } else {
            hb_blob_t *table = hb_face_reference_table(source, tags[i]);
            bool added = hb_face_builder_add_table(builder, tags[i], table); hb_blob_destroy(table);
            if (!added) goto cleanup;
        }
    }
    result = hb_face_reference_blob(builder);
    if (hb_blob_get_length(result) == 0u) { hb_blob_destroy(result); result = NULL; }
cleanup:
    if (builder != NULL) hb_face_destroy(builder);
    if (source != NULL) hb_face_destroy(source);
    if (base != NULL) hb_blob_destroy(base);
    return result;
}
#endif
