#ifndef CLEARTTY_COLR_FONT_FIXTURE_H
#define CLEARTTY_COLR_FONT_FIXTURE_H
#include "bitmap_font_fixture.h"

enum {
    TEST_COLR_SOLID, TEST_COLR_FOREGROUND, TEST_COLR_LAYERS, TEST_COLR_AFFINE,
    TEST_COLR_TRANSLATE, TEST_COLR_SCALE, TEST_COLR_SCALE_CENTER,
    TEST_COLR_UNIFORM, TEST_COLR_UNIFORM_CENTER, TEST_COLR_ROTATE, TEST_COLR_ROTATE_CENTER,
    TEST_COLR_SKEW, TEST_COLR_SKEW_CENTER, TEST_COLR_NESTED_CLIP, TEST_COLR_REFERENCE,
    TEST_COLR_SRC_OVER, TEST_COLR_DEST_OVER, TEST_COLR_CLIPBOX, TEST_COLR_BOX_SOLID,
    TEST_COLR_CYCLE, TEST_COLR_DEPTH, TEST_COLR_LEAVES, TEST_COLR_CLIPS,
    TEST_COLR_GRADIENT, TEST_COLR_BLEND_FOREGROUND, TEST_COLR_BAD_COLOR, TEST_COLR_BAD_ALPHA,
    TEST_COLR_BAD_GLYPH, TEST_COLR_BAD_DIRECTORY, TEST_COLR_BAD_CLIP,
    TEST_COLR_DUAL, TEST_COLR_DUAL_BAD, TEST_COLR_OVERFLOW, TEST_COLR_DEGENERATE,
    TEST_COLR_UNBOUNDED, TEST_COLR_PD_FIRST, TEST_COLR_PD_LAST = TEST_COLR_PD_FIRST + 11u,
    TEST_COLR_GROUP_BOX, TEST_COLR_GROUP_GLYPH, TEST_COLR_FOREGROUND_BACK, TEST_COLR_NO_PALETTE,
    TEST_COLR_WORK_BOUND, TEST_COLR_MIDTONE,
    TEST_COLR_LINEAR_PAD, TEST_COLR_LINEAR_REPEAT, TEST_COLR_LINEAR_REFLECT,
    TEST_COLR_LINEAR_OFFSETS, TEST_COLR_LINEAR_DUPLICATES, TEST_COLR_LINEAR_EMPTY,
    TEST_COLR_LINEAR_SINGLE, TEST_COLR_LINEAR_SAME_PAD, TEST_COLR_LINEAR_SAME_REPEAT,
    TEST_COLR_LINEAR_SAME_REFLECT, TEST_COLR_LINEAR_DEGENERATE, TEST_COLR_LINEAR_SHIFT,
    TEST_COLR_LINEAR_OBLIQUE, TEST_COLR_LINEAR_FOREGROUND, TEST_COLR_LINEAR_TRANSPARENT,
    TEST_COLR_LINEAR_BAD_EXTEND, TEST_COLR_LINEAR_BAD_COLOR, TEST_COLR_LINEAR_BAD_ALPHA,
    TEST_COLR_LINEAR_TRUNCATED, TEST_COLR_LINEAR_STOP_BOUND,
    TEST_COLR_RADIAL, TEST_COLR_RADIAL_REPEAT, TEST_COLR_RADIAL_REFLECT,
    TEST_COLR_RADIAL_CONTAINED, TEST_COLR_RADIAL_SHRINK, TEST_COLR_RADIAL_STRIP,
    TEST_COLR_RADIAL_CONE, TEST_COLR_RADIAL_REVERSE_CONE, TEST_COLR_RADIAL_TANGENT,
    TEST_COLR_RADIAL_ELLIPSE, TEST_COLR_RADIAL_FOREGROUND, TEST_COLR_RADIAL_TRANSPARENT,
    TEST_COLR_RADIAL_IDENTICAL, TEST_COLR_RADIAL_ZERO, TEST_COLR_RADIAL_SINGULAR,
    TEST_COLR_RADIAL_COORD_BOUND, TEST_COLR_RADIAL_BAD_EXTEND, TEST_COLR_RADIAL_TRUNCATED,
    TEST_COLR_RADIAL_WORK_BOUND, TEST_COLR_RADIAL_NUMERIC_BOUND,
    TEST_COLR_SWEEP, TEST_COLR_SWEEP_PAD, TEST_COLR_SWEEP_REVERSE, TEST_COLR_SWEEP_REPEAT,
    TEST_COLR_SWEEP_REFLECT, TEST_COLR_SWEEP_WIDE, TEST_COLR_SWEEP_EQUAL_PAD,
    TEST_COLR_SWEEP_EQUAL_REPEAT, TEST_COLR_SWEEP_EQUAL_REFLECT, TEST_COLR_SWEEP_ROTATE,
    TEST_COLR_SWEEP_MIRROR, TEST_COLR_SWEEP_ELLIPSE, TEST_COLR_SWEEP_SHEAR,
    TEST_COLR_SWEEP_FOREGROUND, TEST_COLR_SWEEP_TRANSPARENT, TEST_COLR_SWEEP_SINGLE,
    TEST_COLR_SWEEP_EMPTY, TEST_COLR_SWEEP_SINGULAR, TEST_COLR_SWEEP_COORD_BOUND,
    TEST_COLR_SWEEP_BAD_EXTEND, TEST_COLR_SWEEP_BAD_COLOR, TEST_COLR_SWEEP_BAD_ALPHA,
    TEST_COLR_SWEEP_TRUNCATED, TEST_COLR_SWEEP_STOP_BOUND, TEST_COLR_SWEEP_WORK_BOUND,
    TEST_COLR_FIXED_BLEND_FIRST, TEST_COLR_FIXED_BLEND_LAST = TEST_COLR_FIXED_BLEND_FIRST+15u,
    TEST_COLR_BLEND_FOREGROUND_AFTER, TEST_COLR_BLEND_FOREGROUND_BEFORE, TEST_COLR_BLEND_CLIP, TEST_COLR_BLEND_GRADIENT,
    TEST_COLR_BLEND_FOREGROUND_GRADIENT, TEST_COLR_BLEND_FOREGROUND_REFERENCE,
    TEST_COLR_BLEND_NESTED_FOREGROUND, TEST_COLR_BLEND_UNKNOWN, TEST_COLR_BLEND_WORK_BOUND,
    TEST_COLR_DYNAMIC_BLEND_FIRST, TEST_COLR_DYNAMIC_BLEND_LAST = TEST_COLR_DYNAMIC_BLEND_FIRST+15u,
    TEST_COLR_DYNAMIC_CLIP, TEST_COLR_DYNAMIC_OP_BOUND, TEST_COLR_DYNAMIC_PLANE_BOUND
};
typedef struct test_colr_data { uint8_t bytes[4096]; unsigned used; bool failed; } test_colr_data;
static unsigned test_colr_alloc(test_colr_data *data, unsigned size) {
    if (size > sizeof(data->bytes) - data->used) { data->failed = true; return 0u; }
    unsigned offset = data->used; data->used += size; return offset;
}
static void test_colr_u24(uint8_t *p, unsigned n) { p[0] = (uint8_t)(n >> 16u); p[1] = (uint8_t)(n >> 8u); p[2] = (uint8_t)n; }
static unsigned test_colr_solid(test_colr_data *data, unsigned color, unsigned alpha) {
    unsigned solid = test_colr_alloc(data, 5u); data->bytes[solid] = 2u;
    test_bitmap_u16(data->bytes + solid + 1u, color); test_bitmap_u16(data->bytes + solid + 3u, alpha); return solid;
}
static unsigned test_colr_glyph(test_colr_data *data, unsigned glyph, unsigned color, unsigned alpha) {
    unsigned paint = test_colr_alloc(data, 6u); data->bytes[paint] = 10u;
    test_bitmap_u16(data->bytes + paint + 4u, glyph);
    unsigned solid = test_colr_solid(data, color, alpha); test_colr_u24(data->bytes + paint + 1u, solid - paint); return paint;
}
static unsigned test_colr_shift(test_colr_data *data, unsigned color, unsigned alpha, unsigned x) {
    unsigned paint = test_colr_alloc(data, 8u); data->bytes[paint] = 14u;
    test_bitmap_u16(data->bytes + paint + 4u, x);
    unsigned child = test_colr_glyph(data, 3u, color, alpha);
    test_colr_u24(data->bytes + paint + 1u, child - paint); return paint;
}
/* Authored8x12-pixel rectangles in a five-glyph SFNT. No host font or renderer
 * output is used as an oracle. Red CPAL alpha128; blue alpha255. A is the color
 * base and M supplies the outline. Emoji is a second referenced color base. */
static inline hb_blob_t *test_colr_font(unsigned kind) {
    hb_blob_t *base = test_bitmap_font(TEST_BITMAP_MONO, false, false), *result = NULL;
    hb_face_t *source = NULL, *builder = NULL;
    test_colr_data data = {0};
    uint8_t glyf[102] = {0}, loca[12] = {0}, maxp[32] = {0}, cpal[26] = {0};
    hb_tag_t tags[64]; unsigned tag_count = 64u;
    if (base == NULL || kind > TEST_COLR_DYNAMIC_PLANE_BOUND) goto cleanup;
    source = hb_face_create(base, 0u); builder = hb_face_builder_create();
    for (unsigned g = 0u; g < 3u; ++g) {
        uint8_t *outline = glyf + g*34u;
        test_bitmap_u16(outline, 1u); test_bitmap_u16(outline + 6u, 512u); test_bitmap_u16(outline + 8u, 768u);
        test_bitmap_u16(outline + 10u, 3u);
        memset(outline + 14u, 1, 4u);
        test_bitmap_u16(outline + 20u, 512u); test_bitmap_u16(outline + 24u, 0xfe00u);
        test_bitmap_u16(outline + 30u, 768u);
    }
    test_bitmap_u16(loca + 6u, 17u); test_bitmap_u16(loca + 8u, 34u); test_bitmap_u16(loca + 10u, 51u);
    test_bitmap_u32(maxp, 0x00010000u); test_bitmap_u16(maxp + 4u, 5u);
    test_bitmap_u16(maxp + 6u, 4u); test_bitmap_u16(maxp + 8u, 1u); test_bitmap_u16(maxp + 14u, 1u);
    test_bitmap_u16(cpal + 2u, 3u); test_bitmap_u16(cpal + 4u, 1u); test_bitmap_u16(cpal + 6u, 3u);
    test_bitmap_u32(cpal + 8u, 14u); cpal[16] = 255u; cpal[17] = 128u; cpal[18] = 255u; cpal[21] = 255u;
    if (kind == TEST_COLR_MIDTONE) { cpal[14] = 192u; cpal[15] = 64u; cpal[16] = 128u; }
    bool reference = kind == TEST_COLR_REFERENCE || kind == TEST_COLR_BLEND_FOREGROUND_REFERENCE;
    data.used = reference ? 50u : 44u;
    test_bitmap_u16(data.bytes, 1u); test_bitmap_u32(data.bytes + 14u, 34u);
    test_bitmap_u32(data.bytes + 34u, reference ? 2u : 1u);
    test_bitmap_u16(data.bytes + 38u, 2u); test_bitmap_u32(data.bytes + 40u, data.used - 34u);
    unsigned root = data.used;
    if (kind == TEST_COLR_DYNAMIC_OP_BOUND || kind == TEST_COLR_DYNAMIC_PLANE_BOUND) {
        unsigned roots = kind == TEST_COLR_DYNAMIC_OP_BOUND ? 5u : 1u;
        for (unsigned i = 0u; i < roots; ++i) {
            unsigned clip = test_colr_alloc(&data,6u); data.bytes[clip] = 10u;
            test_colr_u24(data.bytes+clip+1u,6u); test_bitmap_u16(data.bytes+clip+4u,3u);
        }
        unsigned layers = test_colr_alloc(&data,6u); data.bytes[layers] = 1u; data.bytes[layers+1u] = 8u;
        unsigned list = test_colr_alloc(&data,36u); test_bitmap_u32(data.bytes+18u,list); test_bitmap_u32(data.bytes+list,8u);
        for (unsigned i = 0u; i < 8u; ++i) {
            test_bitmap_u32(data.bytes+list+4u+i*4u,data.used-list);
            for (unsigned j = 0u; j < 4u; ++j) {
                unsigned clip = test_colr_alloc(&data,6u); data.bytes[clip] = 10u;
                test_colr_u24(data.bytes+clip+1u,6u); test_bitmap_u16(data.bytes+clip+4u,3u);
            }
            unsigned paint = test_colr_alloc(&data,8u); data.bytes[paint] = 32u; data.bytes[paint+4u] = 23u;
            unsigned back = test_colr_solid(&data,kind == TEST_COLR_DYNAMIC_OP_BOUND ? 0u : 0xffffu,0x2000u);
            unsigned front = test_colr_solid(&data,0xffffu,0x2000u);
            test_colr_u24(data.bytes+paint+1u,front-paint); test_colr_u24(data.bytes+paint+5u,back-paint);
        }
    } else if (kind == TEST_COLR_BLEND_WORK_BOUND) {
        unsigned transform = test_colr_alloc(&data,7u); data.bytes[transform] = 12u;
        unsigned affine = test_colr_alloc(&data,24u); test_colr_u24(data.bytes+transform+4u,affine-transform);
        test_bitmap_u32(data.bytes+affine,64u*65536u); test_bitmap_u32(data.bytes+affine+12u,64u*65536u);
        unsigned glyph = test_colr_alloc(&data,6u); data.bytes[glyph] = 10u; test_bitmap_u16(data.bytes+glyph+4u,3u);
        test_colr_u24(data.bytes+transform+1u,glyph-transform); test_colr_u24(data.bytes+glyph+1u,6u);
        unsigned layers = test_colr_alloc(&data,6u); data.bytes[layers] = 1u; data.bytes[layers+1u] = 4u;
        unsigned list = test_colr_alloc(&data,20u); test_bitmap_u32(data.bytes+18u,list); test_bitmap_u32(data.bytes+list,4u);
        for (unsigned i = 0u; i < 4u; ++i) {
            unsigned composite = test_colr_alloc(&data,8u); data.bytes[composite] = 32u; data.bytes[composite+4u] = 23u;
            test_bitmap_u32(data.bytes+list+4u+i*4u,composite-list);
            unsigned back = test_colr_solid(&data,0u,0x4000u), front = test_colr_solid(&data,1u,0x2000u);
            test_colr_u24(data.bytes+composite+1u,front-composite); test_colr_u24(data.bytes+composite+5u,back-composite);
        }
    } else if (kind >= TEST_COLR_FIXED_BLEND_FIRST) {
        unsigned layers = 0u;
        if (kind == TEST_COLR_BLEND_FOREGROUND_AFTER || kind == TEST_COLR_BLEND_FOREGROUND_BEFORE) {
            unsigned clip = test_colr_alloc(&data,6u); data.bytes[clip] = 10u;
            test_colr_u24(data.bytes+clip+1u,6u); test_bitmap_u16(data.bytes+clip+4u,3u);
            unsigned paint = test_colr_alloc(&data,6u); data.bytes[paint] = 1u; data.bytes[paint+1u] = 2u;
            layers = test_colr_alloc(&data,12u); test_bitmap_u32(data.bytes+18u,layers); test_bitmap_u32(data.bytes+layers,2u);
            test_bitmap_u32(data.bytes+layers+4u,data.used-layers);
            if (kind == TEST_COLR_BLEND_FOREGROUND_BEFORE) {
                (void)test_colr_solid(&data,0xffffu,0x2000u); test_bitmap_u32(data.bytes+layers+8u,data.used-layers);
            }
        }
        unsigned paint = test_colr_alloc(&data,8u); data.bytes[paint] = 32u;
        data.bytes[paint+4u] = kind <= TEST_COLR_FIXED_BLEND_LAST ? (uint8_t)(12u+kind-TEST_COLR_FIXED_BLEND_FIRST) :
            kind >= TEST_COLR_DYNAMIC_BLEND_FIRST && kind <= TEST_COLR_DYNAMIC_BLEND_LAST ? (uint8_t)(12u+kind-TEST_COLR_DYNAMIC_BLEND_FIRST) :
            kind == TEST_COLR_BLEND_CLIP ? 13u : kind == TEST_COLR_BLEND_UNKNOWN ? 255u : 23u;
        unsigned back = test_colr_glyph(&data,3u,0u,0x4000u), front;
        if (kind == TEST_COLR_BLEND_GRADIENT || kind == TEST_COLR_BLEND_FOREGROUND_GRADIENT) {
            front = test_colr_alloc(&data,6u); data.bytes[front] = 10u; test_colr_u24(data.bytes+front+1u,6u); test_bitmap_u16(data.bytes+front+4u,3u);
            unsigned gradient = test_colr_alloc(&data,16u); data.bytes[gradient] = 4u;
            test_bitmap_u16(data.bytes+gradient+8u,448u); test_bitmap_u16(data.bytes+gradient+14u,768u);
            unsigned line = test_colr_alloc(&data,15u); test_colr_u24(data.bytes+gradient+1u,line-gradient);
            test_bitmap_u16(data.bytes+line+1u,2u); test_bitmap_u16(data.bytes+line+7u,0x4000u); test_bitmap_u16(data.bytes+line+9u,0x4000u);
            test_bitmap_u16(data.bytes+line+11u,kind == TEST_COLR_BLEND_FOREGROUND_GRADIENT ? 0xffffu : 1u);
            test_bitmap_u16(data.bytes+line+13u,kind == TEST_COLR_BLEND_FOREGROUND_GRADIENT ? 0x2000u : 0x4000u);
        } else if (kind == TEST_COLR_BLEND_FOREGROUND_REFERENCE) {
            front = test_colr_alloc(&data,3u); data.bytes[front] = 11u; test_bitmap_u16(data.bytes+front+1u,4u);
            test_bitmap_u16(data.bytes+44u,4u); test_bitmap_u32(data.bytes+46u,data.used-34u);
            (void)test_colr_glyph(&data,3u,0xffffu,0x2000u);
        } else if (kind == TEST_COLR_BLEND_NESTED_FOREGROUND) {
            front = test_colr_alloc(&data,8u); data.bytes[front] = 32u; data.bytes[front+4u] = 3u;
            unsigned nested_back = test_colr_glyph(&data,3u,1u,0x2000u), nested_front = test_colr_glyph(&data,3u,0xffffu,0x2000u);
            test_colr_u24(data.bytes+front+1u,nested_front-front); test_colr_u24(data.bytes+front+5u,nested_back-front);
        } else front = test_colr_glyph(&data,3u,kind >= TEST_COLR_DYNAMIC_BLEND_FIRST ? 0xffffu : 1u,0x2000u);
        test_colr_u24(data.bytes+paint+1u,front-paint); test_colr_u24(data.bytes+paint+5u,back-paint);
        if (kind == TEST_COLR_BLEND_FOREGROUND_AFTER) {
            test_bitmap_u32(data.bytes+layers+8u,data.used-layers); (void)test_colr_solid(&data,0xffffu,0x2000u);
        }
    } else if (kind == TEST_COLR_WORK_BOUND) {
        unsigned transform = test_colr_alloc(&data, 7u); data.bytes[transform] = 12u;
        unsigned affine = test_colr_alloc(&data, 24u); test_colr_u24(data.bytes + transform + 4u, affine - transform);
        test_bitmap_u32(data.bytes + affine, 64u*65536u); test_bitmap_u32(data.bytes + affine + 12u, 64u*65536u);
        unsigned paint = test_colr_alloc(&data, 6u); data.bytes[paint] = 1u; data.bytes[paint + 1u] = 10u;
        test_colr_u24(data.bytes + transform + 1u, paint - transform);
        unsigned layers = test_colr_alloc(&data, 44u); test_bitmap_u32(data.bytes + layers, 10u); test_bitmap_u32(data.bytes + 18u, layers);
        for (unsigned i = 0u; i < 10u; ++i) {
            test_bitmap_u32(data.bytes + layers + 4u + i*4u, data.used - layers);
            for (unsigned j = 0u; j < 16u; ++j) {
                unsigned clip = test_colr_alloc(&data, 6u); data.bytes[clip] = 10u;
                test_bitmap_u16(data.bytes + clip + 4u, 3u); test_colr_u24(data.bytes + clip + 1u, 6u);
            }
            (void)test_colr_solid(&data, 0u, 0x4000u);
        }
    } else if (kind == TEST_COLR_GROUP_BOX || kind == TEST_COLR_GROUP_GLYPH || kind == TEST_COLR_FOREGROUND_BACK) {
        if (kind == TEST_COLR_GROUP_GLYPH) {
            unsigned shift = test_colr_alloc(&data, 8u); data.bytes[shift] = 14u;
            test_bitmap_u16(data.bytes + shift + 4u, 32u); test_colr_u24(data.bytes + shift + 1u, 8u);
            unsigned clip = test_colr_alloc(&data, 6u); data.bytes[clip] = 10u;
            test_bitmap_u16(data.bytes + clip + 4u, 3u); test_colr_u24(data.bytes + clip + 1u, 6u);
        }
        unsigned paint = test_colr_alloc(&data, 6u); data.bytes[paint] = 1u; data.bytes[paint + 1u] = 2u;
        unsigned layers = test_colr_alloc(&data, 12u);
        test_bitmap_u32(data.bytes + 18u, layers); test_bitmap_u32(data.bytes + layers, 2u);
        for (unsigned i = 0u; i < 2u; ++i) {
            unsigned color = kind == TEST_COLR_FOREGROUND_BACK ? (i == 0u ? 0xffffu : 0u) : i;
            unsigned alpha = color == 0u ? 0x4000u : 0x2000u;
            unsigned child = kind == TEST_COLR_GROUP_GLYPH ? test_colr_solid(&data, color, alpha) : test_colr_glyph(&data, 3u, color, alpha);
            test_bitmap_u32(data.bytes + layers + 4u + i*4u, child - layers);
        }
    } else if (kind >= TEST_COLR_PD_FIRST && kind <= TEST_COLR_PD_LAST) {
        unsigned paint = test_colr_alloc(&data, 8u); data.bytes[paint] = 32u;
        unsigned back = test_colr_glyph(&data, 3u, 0u, 0x2000u);
        unsigned front = test_colr_glyph(&data, 3u, 1u, 0x3000u);
        test_colr_u24(data.bytes + paint + 1u, front - paint); data.bytes[paint + 4u] = (uint8_t)(kind - TEST_COLR_PD_FIRST);
        test_colr_u24(data.bytes + paint + 5u, back - paint);
    } else if (kind == TEST_COLR_LAYERS || kind == TEST_COLR_LEAVES) {
        unsigned count = kind == TEST_COLR_LEAVES ? 17u : 2u;
        unsigned paint = test_colr_alloc(&data, 6u); data.bytes[paint] = 1u; data.bytes[paint + 1u] = (uint8_t)count;
        unsigned layers = test_colr_alloc(&data, 4u + count*4u);
        test_bitmap_u32(data.bytes + 18u, layers); test_bitmap_u32(data.bytes + layers, count);
        for (unsigned i = 0u; i < count; ++i) {
            unsigned child = i == 0u ? test_colr_glyph(&data, 3u, 0u, 0x4000u) :
                test_colr_shift(&data, 0xffffu, 0x2000u, 256u);
            test_bitmap_u32(data.bytes + layers + 4u + i*4u, child - layers);
        }
    } else if (kind == TEST_COLR_SRC_OVER || kind == TEST_COLR_DEST_OVER || kind == TEST_COLR_BLEND_FOREGROUND) {
        unsigned paint = test_colr_alloc(&data, 8u); data.bytes[paint] = 32u;
        unsigned back = test_colr_glyph(&data, 3u, 0u, 0x4000u);
        unsigned front = test_colr_shift(&data, kind == TEST_COLR_BLEND_FOREGROUND ? 0xffffu : 1u, 0x4000u, 256u);
        test_colr_u24(data.bytes + paint + 1u, front - paint);
        data.bytes[paint + 4u] = kind == TEST_COLR_SRC_OVER ? 3u : kind == TEST_COLR_DEST_OVER ? 4u : 23u;
        test_colr_u24(data.bytes + paint + 5u, back - paint);
    } else if (kind == TEST_COLR_REFERENCE || kind == TEST_COLR_CYCLE) {
        unsigned paint = test_colr_alloc(&data, 3u); data.bytes[paint] = 11u;
        test_bitmap_u16(data.bytes + paint + 1u, kind == TEST_COLR_CYCLE ? 2u : 4u);
        if (kind == TEST_COLR_REFERENCE) {
            test_bitmap_u16(data.bytes + 44u, 4u); test_bitmap_u32(data.bytes + 46u, data.used - 34u);
            (void)test_colr_glyph(&data, 3u, 1u, 0x4000u);
        }
    } else if (kind == TEST_COLR_BOX_SOLID || kind == TEST_COLR_UNBOUNDED) {
        (void)test_colr_solid(&data, 0u, 0x4000u);
    } else if (kind >= TEST_COLR_SWEEP && kind != TEST_COLR_SWEEP_WORK_BOUND) {
        unsigned glyph = test_colr_alloc(&data,6u); data.bytes[glyph] = 10u; test_bitmap_u16(data.bytes+glyph+4u,3u);
        if ((kind >= TEST_COLR_SWEEP_ROTATE && kind <= TEST_COLR_SWEEP_SHEAR) || kind == TEST_COLR_SWEEP_SINGULAR || kind == TEST_COLR_SWEEP_COORD_BOUND) {
            unsigned transform = test_colr_alloc(&data,7u); data.bytes[transform] = 12u;
            test_colr_u24(data.bytes+glyph+1u,transform-glyph); glyph = transform;
            unsigned affine = test_colr_alloc(&data,24u); test_colr_u24(data.bytes+transform+4u,affine-transform);
            test_bitmap_u32(data.bytes+affine,65536u); test_bitmap_u32(data.bytes+affine+12u,65536u);
            if (kind == TEST_COLR_SWEEP_ROTATE) {
                test_bitmap_u32(data.bytes+affine,0u); test_bitmap_u32(data.bytes+affine+4u,65536u);
                test_bitmap_u32(data.bytes+affine+8u,0xffff0000u); test_bitmap_u32(data.bytes+affine+12u,0u);
                test_bitmap_u32(data.bytes+affine+16u,640u*65536u); test_bitmap_u32(data.bytes+affine+20u,192u*65536u);
            } else if (kind == TEST_COLR_SWEEP_MIRROR) {
                test_bitmap_u32(data.bytes+affine,0xffff0000u); test_bitmap_u32(data.bytes+affine+16u,448u*65536u);
            } else if (kind == TEST_COLR_SWEEP_ELLIPSE) {
                test_bitmap_u32(data.bytes+affine,131072u); test_bitmap_u32(data.bytes+affine+12u,32768u);
                test_bitmap_u32(data.bytes+affine+16u,(uint32_t)(-224*65536)); test_bitmap_u32(data.bytes+affine+20u,208u*65536u);
            } else if (kind == TEST_COLR_SWEEP_SHEAR) {
                test_bitmap_u32(data.bytes+affine+8u,32768u); test_bitmap_u32(data.bytes+affine+16u,(uint32_t)(-208*65536));
            } else test_bitmap_u32(data.bytes+affine,kind == TEST_COLR_SWEEP_SINGULAR ? 0u : 16384u*65536u);
        }
        unsigned sweep = test_colr_alloc(&data,12u); data.bytes[sweep] = 8u; test_colr_u24(data.bytes+glyph+1u,sweep-glyph);
        test_bitmap_u16(data.bytes+sweep+4u,224u); test_bitmap_u16(data.bytes+sweep+6u,416u);
        unsigned start = 0xc000u, end = 0x4000u; /* Biased F2DOT14:0deg..360deg. */
        if (kind == TEST_COLR_SWEEP_PAD) { start = 0xe000u; end = 0x2000u; }
        if (kind == TEST_COLR_SWEEP_REVERSE) { start = 0x2000u; end = 0xe000u; }
        if (kind == TEST_COLR_SWEEP_REPEAT || kind == TEST_COLR_SWEEP_REFLECT) { start = 0xe000u; end = 0u; }
        if (kind == TEST_COLR_SWEEP_WIDE) { start = 0xa000u; end = 0x6000u; }
        if (kind >= TEST_COLR_SWEEP_EQUAL_PAD && kind <= TEST_COLR_SWEEP_EQUAL_REFLECT) start = end = 0u;
        test_bitmap_u16(data.bytes+sweep+8u,start); test_bitmap_u16(data.bytes+sweep+10u,end);
        unsigned count = kind == TEST_COLR_SWEEP_EMPTY ? 0u : kind == TEST_COLR_SWEEP_SINGLE ? 1u : kind == TEST_COLR_SWEEP_STOP_BOUND ? 65u : 2u;
        unsigned line = test_colr_alloc(&data,3u+count*6u); test_colr_u24(data.bytes+sweep+1u,line-sweep);
        data.bytes[line] = kind == TEST_COLR_SWEEP_REPEAT || kind == TEST_COLR_SWEEP_EQUAL_REPEAT ? 1u :
            kind == TEST_COLR_SWEEP_REFLECT || kind == TEST_COLR_SWEEP_EQUAL_REFLECT ? 2u : kind == TEST_COLR_SWEEP_BAD_EXTEND ? 3u : 0u;
        test_bitmap_u16(data.bytes+line+1u,kind == TEST_COLR_SWEEP_TRUNCATED ? 3u : count);
        for (unsigned i = 0u; i < count; ++i) {
            unsigned color = i == 0u ? 0u : 1u, alpha = 0x4000u;
            if (kind == TEST_COLR_SWEEP_SINGLE) color = 1u;
            if (kind == TEST_COLR_SWEEP_FOREGROUND && i != 0u) { color = 0xffffu; alpha = 0x2000u; }
            if (kind == TEST_COLR_SWEEP_TRANSPARENT && i != 0u) color = 2u;
            if (kind == TEST_COLR_SWEEP_BAD_COLOR) color = 0xfffeu;
            if (kind == TEST_COLR_SWEEP_BAD_ALPHA) alpha = 0x7fffu;
            uint8_t *stop = data.bytes+line+3u+i*6u;
            test_bitmap_u16(stop,i == 0u ? 0u : 0x4000u); test_bitmap_u16(stop+2u,color); test_bitmap_u16(stop+4u,alpha);
        }
    } else if (kind == TEST_COLR_RADIAL_WORK_BOUND || kind == TEST_COLR_SWEEP_WORK_BOUND) {
        unsigned transform = test_colr_alloc(&data,7u); data.bytes[transform] = 12u;
        unsigned affine = test_colr_alloc(&data,24u); test_colr_u24(data.bytes+transform+4u,affine-transform);
        test_bitmap_u32(data.bytes+affine,64u*65536u); test_bitmap_u32(data.bytes+affine+12u,64u*65536u);
        unsigned glyph = test_colr_alloc(&data,6u); data.bytes[glyph] = 10u; test_bitmap_u16(data.bytes+glyph+4u,3u);
        test_colr_u24(data.bytes+transform+1u,glyph-transform); test_colr_u24(data.bytes+glyph+1u,6u);
        unsigned layers = test_colr_alloc(&data,6u); data.bytes[layers] = 1u; data.bytes[layers+1u] = 16u;
        unsigned list = test_colr_alloc(&data,68u); test_bitmap_u32(data.bytes+18u,list); test_bitmap_u32(data.bytes+list,16u);
        bool sweep = kind == TEST_COLR_SWEEP_WORK_BOUND;
        unsigned radial = test_colr_alloc(&data,sweep ? 12u : 16u); data.bytes[radial] = sweep ? 8u : 6u;
        for (unsigned i = 0u; i < 16u; ++i) test_bitmap_u32(data.bytes+list+4u+i*4u,radial-list);
        test_bitmap_u16(data.bytes+radial+4u,224u); test_bitmap_u16(data.bytes+radial+6u,416u);
        if (sweep) { test_bitmap_u16(data.bytes+radial+8u,0xc000u); test_bitmap_u16(data.bytes+radial+10u,0x4000u); }
        else { test_bitmap_u16(data.bytes+radial+10u,224u); test_bitmap_u16(data.bytes+radial+12u,416u); test_bitmap_u16(data.bytes+radial+14u,512u); }
        unsigned line = test_colr_alloc(&data,15u); test_colr_u24(data.bytes+radial+1u,line-radial);
        test_bitmap_u16(data.bytes+line+1u,2u); test_bitmap_u16(data.bytes+line+7u,0x4000u);
        test_bitmap_u16(data.bytes+line+9u,0x4000u); test_bitmap_u16(data.bytes+line+11u,1u); test_bitmap_u16(data.bytes+line+13u,0x4000u);
    } else if (kind >= TEST_COLR_RADIAL) {
        unsigned glyph = test_colr_alloc(&data,6u); data.bytes[glyph] = 10u;
        test_bitmap_u16(data.bytes+glyph+4u,3u);
        unsigned transforms = kind == TEST_COLR_RADIAL_NUMERIC_BOUND ? 30u :
            kind == TEST_COLR_RADIAL_ELLIPSE || kind == TEST_COLR_RADIAL_SINGULAR || kind == TEST_COLR_RADIAL_COORD_BOUND ? 1u : 0u;
        for (unsigned i = 0u; i < transforms; ++i) {
            unsigned transform = test_colr_alloc(&data,7u); data.bytes[transform] = 12u;
            test_colr_u24(data.bytes+glyph+1u,transform-glyph); glyph = transform;
            unsigned affine = test_colr_alloc(&data,24u); test_colr_u24(data.bytes+transform+4u,affine-transform);
            test_bitmap_u32(data.bytes+affine,kind == TEST_COLR_RADIAL_ELLIPSE ? 2u*65536u : kind == TEST_COLR_RADIAL_SINGULAR ? 0u : kind == TEST_COLR_RADIAL_NUMERIC_BOUND ? 1u : 4096u*65536u);
            test_bitmap_u32(data.bytes+affine+12u,kind == TEST_COLR_RADIAL_ELLIPSE ? 32768u : kind == TEST_COLR_RADIAL_NUMERIC_BOUND ? 1u : 65536u);
        }
        unsigned radial = test_colr_alloc(&data,16u); data.bytes[radial] = 6u;
        test_colr_u24(data.bytes+glyph+1u,radial-glyph);
        unsigned x0 = 224u, x1 = 224u, r0 = 0u, r1 = 512u;
        if (kind == TEST_COLR_RADIAL_REPEAT || kind == TEST_COLR_RADIAL_REFLECT) r1 = 128u;
        if (kind == TEST_COLR_RADIAL_CONTAINED) { r0 = 128u; r1 = 384u; }
        if (kind == TEST_COLR_RADIAL_SHRINK) { r0 = 384u; r1 = 128u; }
        if (kind >= TEST_COLR_RADIAL_STRIP && kind <= TEST_COLR_RADIAL_TANGENT) {
            x0 = 96u; x1 = 352u; r0 = kind == TEST_COLR_RADIAL_STRIP ? 128u : 0u; r1 = 128u;
            if (kind == TEST_COLR_RADIAL_REVERSE_CONE) { x0 = 352u; x1 = 96u; r0 = 128u; r1 = 0u; }
            if (kind == TEST_COLR_RADIAL_TANGENT) x1 = 224u;
        }
        if (kind == TEST_COLR_RADIAL_IDENTICAL) r0 = r1 = 128u;
        if (kind == TEST_COLR_RADIAL_ZERO) { r0 = r1 = 0u; x1 = 352u; }
        if (kind == TEST_COLR_RADIAL_NUMERIC_BOUND) { x0 = 0x8000u; x1 = 0x7fffu; }
        test_bitmap_u16(data.bytes+radial+4u,x0); test_bitmap_u16(data.bytes+radial+6u,416u); test_bitmap_u16(data.bytes+radial+8u,r0);
        test_bitmap_u16(data.bytes+radial+10u,x1); test_bitmap_u16(data.bytes+radial+12u,416u); test_bitmap_u16(data.bytes+radial+14u,r1);
        unsigned line = test_colr_alloc(&data,15u); test_colr_u24(data.bytes+radial+1u,line-radial);
        data.bytes[line] = kind == TEST_COLR_RADIAL_REPEAT ? 1u : kind == TEST_COLR_RADIAL_REFLECT ? 2u : kind == TEST_COLR_RADIAL_BAD_EXTEND ? 3u : 0u;
        test_bitmap_u16(data.bytes+line+1u,kind == TEST_COLR_RADIAL_TRUNCATED ? 3u : 2u);
        test_bitmap_u16(data.bytes+line+7u,0x4000u); test_bitmap_u16(data.bytes+line+9u,0x4000u);
        test_bitmap_u16(data.bytes+line+11u,kind == TEST_COLR_RADIAL_FOREGROUND ? 0xffffu : kind == TEST_COLR_RADIAL_TRANSPARENT ? 2u : 1u);
        test_bitmap_u16(data.bytes+line+13u,kind == TEST_COLR_RADIAL_FOREGROUND ? 0x2000u : 0x4000u);
    } else if (kind == TEST_COLR_GRADIENT || kind >= TEST_COLR_LINEAR_PAD) {
        unsigned glyph = test_colr_alloc(&data, 6u); data.bytes[glyph] = 10u; test_bitmap_u16(data.bytes + glyph + 4u, 3u);
        if (kind == TEST_COLR_LINEAR_SHIFT) {
            unsigned shift = test_colr_alloc(&data, 8u); data.bytes[shift] = 14u;
            test_colr_u24(data.bytes + glyph + 1u, shift-glyph); glyph = shift;
            test_bitmap_u16(data.bytes + shift + 4u, 128u);
        }
        unsigned gradient = test_colr_alloc(&data, 16u); data.bytes[gradient] = 4u;
        test_colr_u24(data.bytes + glyph + 1u, gradient - glyph);
        test_bitmap_u16(data.bytes + gradient + 8u, 512u); test_bitmap_u16(data.bytes + gradient + 14u, 768u);
        if (kind >= TEST_COLR_LINEAR_PAD && kind <= TEST_COLR_LINEAR_REFLECT) {
            test_bitmap_u16(data.bytes + gradient + 4u, 128u); test_bitmap_u16(data.bytes + gradient + 8u, 384u);
            test_bitmap_u16(data.bytes + gradient + 12u, 128u);
        }
        if (kind == TEST_COLR_LINEAR_DUPLICATES || (kind >= TEST_COLR_LINEAR_SAME_PAD && kind <= TEST_COLR_LINEAR_SAME_REFLECT))
            test_bitmap_u16(data.bytes + gradient + 8u, 448u);
        if (kind == TEST_COLR_LINEAR_OBLIQUE) test_bitmap_u16(data.bytes + gradient + 12u, 512u);
        if (kind == TEST_COLR_LINEAR_DEGENERATE) {
            test_bitmap_u16(data.bytes + gradient + 12u, 512u); test_bitmap_u16(data.bytes + gradient + 14u, 0u);
        }
        unsigned count = kind == TEST_COLR_LINEAR_EMPTY ? 0u : kind == TEST_COLR_LINEAR_SINGLE ? 1u :
            kind == TEST_COLR_LINEAR_DUPLICATES ? 4u : kind == TEST_COLR_LINEAR_STOP_BOUND ? 65u : 2u;
        unsigned line = test_colr_alloc(&data, 3u+count*6u); test_colr_u24(data.bytes + gradient + 1u, line - gradient);
        test_bitmap_u16(data.bytes + line + 1u, kind == TEST_COLR_LINEAR_TRUNCATED ? 3u : count);
        data.bytes[line] = kind == TEST_COLR_LINEAR_REPEAT || kind == TEST_COLR_LINEAR_SAME_REPEAT ? 1u :
            kind == TEST_COLR_LINEAR_REFLECT || kind == TEST_COLR_LINEAR_SAME_REFLECT ? 2u : kind == TEST_COLR_LINEAR_BAD_EXTEND ? 3u : 0u;
        for (unsigned i = 0u; i < count; ++i) {
            unsigned offset = i == 0u ? 0u : 0x4000u, color = i == 0u ? 0u : 1u, alpha = 0x4000u;
            if (kind == TEST_COLR_LINEAR_OFFSETS) { offset = i == 0u ? 0x6000u : 0xe000u; color = i == 0u ? 1u : 0u; }
            if (kind == TEST_COLR_LINEAR_DUPLICATES) { offset = i == 0u ? 0u : i == 3u ? 0x4000u : 0x2000u; color = i%2u; }
            if (kind >= TEST_COLR_LINEAR_SAME_PAD && kind <= TEST_COLR_LINEAR_SAME_REFLECT) offset = 0x2000u;
            if (kind == TEST_COLR_LINEAR_SINGLE) color = 1u;
            if (kind == TEST_COLR_LINEAR_FOREGROUND && i != 0u) { color = 0xffffu; alpha = 0x2000u; }
            if (kind == TEST_COLR_LINEAR_TRANSPARENT && i != 0u) color = 2u;
            if (kind == TEST_COLR_LINEAR_BAD_COLOR) color = 0xfffeu;
            if (kind == TEST_COLR_LINEAR_BAD_ALPHA) alpha = 0x7fffu;
            uint8_t *stop = data.bytes+line+3u+i*6u;
            test_bitmap_u16(stop, offset); test_bitmap_u16(stop+2u, color); test_bitmap_u16(stop+4u, alpha);
        }
    } else if (kind == TEST_COLR_DEPTH || kind == TEST_COLR_CLIPS) {
        unsigned count = kind == TEST_COLR_DEPTH ? 33u : 17u;
        for (unsigned i = 0u; i < count; ++i) {
            unsigned paint = test_colr_alloc(&data, kind == TEST_COLR_DEPTH ? 8u : 6u);
            data.bytes[paint] = kind == TEST_COLR_DEPTH ? 14u : 10u;
            test_colr_u24(data.bytes + paint + 1u, data.used - paint);
            if (kind == TEST_COLR_CLIPS) test_bitmap_u16(data.bytes + paint + 4u, 3u);
        }
        if (kind == TEST_COLR_DEPTH) (void)test_colr_glyph(&data, 3u, 0u, 0x4000u);
        else (void)test_colr_solid(&data, 0u, 0x4000u);
    } else if (kind >= TEST_COLR_AFFINE && kind <= TEST_COLR_NESTED_CLIP) {
        unsigned formats[] = {12u,14u,16u,18u,20u,22u,24u,26u,28u,30u,10u};
        unsigned sizes[] = {7u,8u,8u,12u,6u,10u,6u,10u,8u,12u,6u};
        unsigned index = kind - TEST_COLR_AFFINE, paint = test_colr_alloc(&data, sizes[index]);
        data.bytes[paint] = (uint8_t)formats[index];
        if (kind == TEST_COLR_TRANSLATE) {
            test_bitmap_u16(data.bytes + paint + 4u, 128u); test_bitmap_u16(data.bytes + paint + 6u, 64u);
        } else if (kind >= TEST_COLR_SCALE && kind <= TEST_COLR_UNIFORM_CENTER) {
            test_bitmap_u16(data.bytes + paint + 4u, 0x2000u);
            if (kind == TEST_COLR_SCALE || kind == TEST_COLR_SCALE_CENTER)
                test_bitmap_u16(data.bytes + paint + 6u, kind == TEST_COLR_SCALE ? 0x4000u : 0x2000u);
            if (kind == TEST_COLR_SCALE_CENTER || kind == TEST_COLR_UNIFORM_CENTER) {
                unsigned center = kind == TEST_COLR_SCALE_CENTER ? 8u : 6u;
                test_bitmap_u16(data.bytes + paint + center, 256u); test_bitmap_u16(data.bytes + paint + center + 2u, 384u);
            }
        } else if (kind == TEST_COLR_ROTATE || kind == TEST_COLR_ROTATE_CENTER) {
            test_bitmap_u16(data.bytes + paint + 4u, 0x2000u);
            if (kind == TEST_COLR_ROTATE_CENTER) {
                test_bitmap_u16(data.bytes + paint + 6u, 256u); test_bitmap_u16(data.bytes + paint + 8u, 384u);
            }
        } else if (kind == TEST_COLR_SKEW || kind == TEST_COLR_SKEW_CENTER) {
            test_bitmap_u16(data.bytes + paint + 4u, 0x1000u);
            if (kind == TEST_COLR_SKEW_CENTER) {
                test_bitmap_u16(data.bytes + paint + 8u, 256u); test_bitmap_u16(data.bytes + paint + 10u, 384u);
            }
        } else if (kind == TEST_COLR_NESTED_CLIP) test_bitmap_u16(data.bytes + paint + 4u, 3u);
        unsigned child = kind == TEST_COLR_NESTED_CLIP ? test_colr_shift(&data, 1u, 0x4000u, 256u) :
            test_colr_glyph(&data, 3u, 0u, 0x4000u);
        test_colr_u24(data.bytes + paint + 1u, child - paint);
        if (kind == TEST_COLR_AFFINE) {
            unsigned affine = test_colr_alloc(&data, 24u); test_colr_u24(data.bytes + paint + 4u, affine - paint);
            test_bitmap_u32(data.bytes + affine, 32768u); test_bitmap_u32(data.bytes + affine + 12u, 65536u);
            test_bitmap_u32(data.bytes + affine + 16u, 128u*65536u);
        }
    } else if (kind == TEST_COLR_OVERFLOW || kind == TEST_COLR_DEGENERATE) {
        unsigned paint = test_colr_alloc(&data, kind == TEST_COLR_OVERFLOW ? 7u : 8u);
        data.bytes[paint] = kind == TEST_COLR_OVERFLOW ? 12u : 16u;
        if (kind == TEST_COLR_DEGENERATE) test_bitmap_u16(data.bytes + paint + 6u, 0x4000u);
        unsigned child = test_colr_glyph(&data, 3u, 0u, 0x4000u); test_colr_u24(data.bytes + paint + 1u, child - paint);
        if (kind == TEST_COLR_OVERFLOW) {
            unsigned affine = test_colr_alloc(&data, 24u); test_colr_u24(data.bytes + paint + 4u, affine - paint);
            test_bitmap_u32(data.bytes + affine, 0x7fff0000u); test_bitmap_u32(data.bytes + affine + 12u, 65536u);
        }
    } else {
        (void)test_colr_glyph(&data, kind == TEST_COLR_BAD_GLYPH ? 6u : 3u,
            kind == TEST_COLR_BAD_COLOR ? 0xfffeu : kind == TEST_COLR_FOREGROUND ? 0xffffu : 0u,
            kind == TEST_COLR_BAD_ALPHA ? 0x7fffu : kind == TEST_COLR_FOREGROUND ? 0x2000u : 0x4000u);
    }
    if (kind == TEST_COLR_CLIPBOX || kind == TEST_COLR_BOX_SOLID || kind == TEST_COLR_BAD_CLIP || kind == TEST_COLR_GROUP_BOX || kind == TEST_COLR_BLEND_CLIP || kind == TEST_COLR_DYNAMIC_CLIP) {
        unsigned clips = test_colr_alloc(&data, 21u); test_bitmap_u32(data.bytes + 22u, clips);
        data.bytes[clips] = 1u; test_bitmap_u32(data.bytes + clips + 1u, 1u);
        test_bitmap_u16(data.bytes + clips + 5u, 2u); test_bitmap_u16(data.bytes + clips + 7u, 2u);
        test_colr_u24(data.bytes + clips + 9u, kind == TEST_COLR_BAD_CLIP ? 0xffffffu : 12u);
        data.bytes[clips + 12u] = 1u; test_bitmap_u16(data.bytes + clips + 17u, 256u); test_bitmap_u16(data.bytes + clips + 19u, 768u);
        if (kind == TEST_COLR_GROUP_BOX || kind == TEST_COLR_BLEND_CLIP || kind == TEST_COLR_DYNAMIC_CLIP) {
            test_bitmap_u16(data.bytes + clips + 13u, 32u); test_bitmap_u16(data.bytes + clips + 17u, 288u);
        }
    }
    if (kind == TEST_COLR_DUAL || kind == TEST_COLR_DUAL_BAD) {
        unsigned v0 = test_colr_alloc(&data, 10u);
        test_bitmap_u16(data.bytes + 2u, 1u); test_bitmap_u32(data.bytes + 4u, v0);
        test_bitmap_u32(data.bytes + 8u, v0 + 6u); test_bitmap_u16(data.bytes + 12u, 1u);
        test_bitmap_u16(data.bytes + v0, 2u); test_bitmap_u16(data.bytes + v0 + 4u, 1u);
        test_bitmap_u16(data.bytes + v0 + 6u, 3u); test_bitmap_u16(data.bytes + v0 + 8u, kind == TEST_COLR_DUAL_BAD ? 0xfffeu : 1u);
    }
    if (kind == TEST_COLR_BAD_DIRECTORY) test_bitmap_u32(data.bytes + 40u, 0xffffffffu);
    if (root == 0u || data.failed) goto cleanup;
    if (hb_face_get_table_tags(source, 0u, &tag_count, tags) > 64u) goto cleanup;
    for (unsigned i = 0u; i < tag_count; ++i) {
        if (tags[i] == HB_TAG('E','B','D','T') || tags[i] == HB_TAG('E','B','L','C') || tags[i] == HB_TAG('m','a','x','p')) continue;
        hb_blob_t *table = hb_face_reference_table(source, tags[i]);
        bool added = hb_face_builder_add_table(builder, tags[i], table); hb_blob_destroy(table);
        if (!added) goto cleanup;
    }
    if (!test_bitmap_table(builder, HB_TAG('g','l','y','f'), glyf, sizeof(glyf)) ||
        !test_bitmap_table(builder, HB_TAG('l','o','c','a'), loca, sizeof(loca)) ||
        !test_bitmap_table(builder, HB_TAG('m','a','x','p'), maxp, sizeof(maxp)) ||
        (kind != TEST_COLR_NO_PALETTE && !test_bitmap_table(builder, HB_TAG('C','P','A','L'), cpal, sizeof(cpal))) ||
        !test_bitmap_table(builder, HB_TAG('C','O','L','R'), data.bytes, data.used)) goto cleanup;
    result = hb_face_reference_blob(builder);
    if (hb_blob_get_length(result) == 0u) { hb_blob_destroy(result); result = NULL; }
cleanup:
    if (builder != NULL) hb_face_destroy(builder);
    if (source != NULL) hb_face_destroy(source);
    if (base != NULL) hb_blob_destroy(base);
    return result;
}
#endif
