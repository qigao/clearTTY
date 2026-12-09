#include <cleartty/font.h>
#include <cleartty/glyph_batch.h>
#include <cleartty/terminal.h>
#include <tinytest.h>
#include <math.h>
#include "colr_font_fixture.h"
#include "allocation_fixture.h"
#include "../src/font/colr_blend_internal.h"
#include "../src/font/colr_internal.h"

suite("bounded COLRv1 paint graphs") {
    static hb_blob_t *blob;
    static cleartty_font *font;
    static cleartty_terminal terminal;
    static cleartty_render_state state;
    static tstr copy;
    before_each() {
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 8u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 8u), CLEARTTY_OK);
    }
    after_each() {
        tstr_free(copy); copy = NULL;
        cleartty_render_state_destroy(&state); cleartty_terminal_destroy(&terminal);
        cleartty_font_destroy(font); font = NULL;
        if (blob != NULL) hb_blob_destroy(blob); blob = NULL;
    }
    for (unsigned mode = 12u; mode < 28u; ++mode) {
    it("matches independent linear-light blend values and transparent operands mode=%u",mode) {
        const double source[] = {.75,.25,.75,1.}, backdrop[] = {.25,.75,.5,1.}; double out[4];
        static const double expected[][3] = {
            {1.,1.,1.},{.8125,.8125,.875},{.375,.625,.75},{.25,.25,.5},{.75,.75,.75},
            {1.,1.,1.},{0.,0.,1./3.},{.625,.375,.75},{.375,.65625,.6035533905932738},
            {.5,.5,.25},{.625,.625,.5},{.1875,.1875,.375},
            {.8675,.3675,.8675},{.25,.75,.5},{.8675,.3675,.8675},{.1325,.6325,.3825}};
        colr_blend(mode,source,backdrop,out);
        for (unsigned c = 0u; c < 3u; ++c) check_within(out[c],expected[mode-12u][c],1e-12);
        check_within(out[3],1.,1e-12);
        const double clear[] = {0.,0.,0.,0.};
        colr_blend(mode,clear,backdrop,out);
        for (unsigned c = 0u; c < 4u; ++c) check_within(out[c],backdrop[c],1e-12);
        colr_blend(mode,source,clear,out);
        for (unsigned c = 0u; c < 4u; ++c) check_within(out[c],source[c],1e-12);
    }
    }
    it("handles alpha, Plus saturation, color extrema and nonseparable gray/clipping branches") {
        const double source[] = {.375,.125,.375,.5}, backdrop[] = {.0625,.1875,.125,.25}; double out[4];
        const unsigned modes[] = {13u,23u,26u};
        const double expected[][4] = {{.4140625,.2890625,.453125,.625},{.3359375,.2109375,.390625,.625},
            {.4209375,.2334375,.4521875,.625}};
        for (unsigned i = 0u; i < 3u; ++i) {
            colr_blend(modes[i],source,backdrop,out);
            for (unsigned c = 0u; c < 4u; ++c) check_within(out[c],expected[i][c],1e-12);
        }
        const double bright[] = {.8,.2,.1,.8}, under[] = {.7,.1,.2,.7}, sum[] = {1.,.3,.3,1.};
        colr_blend(12u,bright,under,out);
        for (unsigned c = 0u; c < 4u; ++c) check_within(out[c],sum[c],1e-12);
        const double extreme_s[] = {1.,0.,1.,1.}, extreme_b[] = {0.,1.,1.,1.};
        for (unsigned mode = 17u; mode <= 18u; ++mode) {
            colr_blend(mode,extreme_s,extreme_b,out);
            for (unsigned c = 0u; c < 4u; ++c) check_within(out[c],extreme_b[c],1e-12);
        }
        const double gray[] = {.8,.8,.8,1.}, color[] = {.2,.4,.6,1.};
        for (unsigned mode = 24u; mode <= 26u; ++mode) {
            colr_blend(mode,gray,color,out);
            for (unsigned c = 0u; c < 3u; ++c) check_within(out[c],.362,1e-12);
        }
        colr_blend(27u,gray,color,out);
        const double clipped[] = {.6638655462184874,.8319327731092437,1.};
        for (unsigned c = 0u; c < 3u; ++c) check_within(out[c],clipped[c],1e-12);
    }
    for (unsigned kind = TEST_COLR_SOLID; kind <= TEST_COLR_BOX_SOLID; ++kind) {
    it("renders authored solid graph geometry and palette semantics kind=%u", kind) {
        blob = test_colr_font(kind); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob, &length);
        const cleartty_font_options options = {16u, 128u, 128u, 8u, true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes, length), &options, &font), CLEARTTY_OK);
        terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = UINT32_C(0xffff00ff);
        check_equal(cleartty_screen_put(&terminal.screen, 'A'), CLEARTTY_OK);
        size_t copied, count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas;
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 8u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)1u); check_true((cells[0].flags & CLEARTTY_CELL_COLOR_GLYPH) != 0u);
        check_equal(cleartty_font_get_atlas(font, &atlas), CLEARTTY_OK); check_equal(atlas.format, CLEARTTY_ATLAS_RGBA8);
        /* Expected left,top,width,height from independently authored rectangles. */
        static const int geometry[][4] = {
            {0,12,8,12},{0,12,8,12},{0,12,12,12},{2,12,4,12},{2,13,8,12},
            {0,12,4,12},{2,9,4,6},{0,6,4,6},{2,9,4,6},{-12,8,12,8},
            {-2,10,12,8},{-12,12,20,12},{-6,12,20,12},{4,12,4,12},{0,12,8,12},
            {0,12,12,12},{0,12,12,12},{0,12,4,12},{0,12,4,12}};
        check_equal(cells[0].bearing_x, (int16_t)geometry[kind][0]);
        check_equal(cells[0].bearing_y, (int16_t)(12 - geometry[kind][1]));
        check_equal(cells[0].glyph_w, (uint32_t)geometry[kind][2]); check_equal(cells[0].glyph_h, (uint32_t)geometry[kind][3]);
        cleartty_font_metrics metrics;
        check_equal(cleartty_font_get_metrics(font, &metrics), CLEARTTY_OK);
        cleartty_glyph_layout layout = {
            .cols = state.cols, .rows = state.rows,
            .cell_width = metrics.cell_width, .cell_height = metrics.cell_height,
            .atlas_width = atlas.width, .atlas_height = atlas.height,
            .atlas_count = 1u, .rgba_mask = UINT32_C(1)
        };
        check_equal(cleartty_font_get_paints(font, &layout.paints, &layout.paint_count), CLEARTTY_OK);
        uint64_t paint_work;
        check_equal(cleartty_glyph_batch_validate(&layout, cells, count, &paint_work), CLEARTTY_OK);
        cleartty_glyph_rect dst = cleartty_glyph_destination(&layout, &cells[0]);
        check_equal(dst.x, (int32_t)geometry[kind][0]);
        check_equal(dst.y, (int32_t)(12 - geometry[kind][1]));
        check_equal(dst.width, (uint32_t)geometry[kind][2]);
        check_equal(dst.height, (uint32_t)geometry[kind][3]);
        unsigned x = cells[0].glyph_w / 2u, y = cells[0].glyph_h / 2u;
        const uint8_t *pixel = atlas.pixels + ((size_t)(cells[0].glyph_y + y) * atlas.width + cells[0].glyph_x + x) * 4u;
        bool blue = kind == TEST_COLR_REFERENCE || kind == TEST_COLR_NESTED_CLIP || kind == TEST_COLR_SRC_OVER;
        if (kind == TEST_COLR_DEST_OVER) {
            check_equal(pixel[0], (uint8_t)128u); check_equal(pixel[2], (uint8_t)127u); check_equal(pixel[3], (uint8_t)255u);
        } else if (kind == TEST_COLR_FOREGROUND || kind == TEST_COLR_LAYERS) {
            check_true((cells[0].flags & CLEARTTY_CELL_LAYERED_COLOR) != 0u);
            check_equal(cells[0].padding[0], (uint8_t)(kind == TEST_COLR_FOREGROUND ? 1u : 2u));
            check_equal(cells[0].color[0], (uint8_t)255u); check_equal(cells[0].color[1], (uint8_t)255u);
            unsigned plane = kind == TEST_COLR_FOREGROUND ? 0u : 1u;
            pixel = atlas.pixels + ((size_t)(cells[0].glyph_y + plane*cells[0].glyph_h + y) * atlas.width + cells[0].glyph_x + x) * 4u;
            check_equal(pixel[0], (uint8_t)128u); check_equal(pixel[1], (uint8_t)128u); check_equal(pixel[3], (uint8_t)128u);
        } else {
            check_equal(cells[0].flags & CLEARTTY_CELL_LINEAR_COLOR, CLEARTTY_CELL_LINEAR_COLOR);
            check_equal(pixel[0], (uint8_t)(blue ? 0u : 128u)); check_equal(pixel[1], (uint8_t)0u);
            check_equal(pixel[2], (uint8_t)(blue ? 255u : 0u)); check_equal(pixel[3], (uint8_t)(blue ? 255u : 128u));
        }
    }
    }
    for (unsigned mode = 0u; mode < 12u; ++mode) {
    it("composes two unequal-alpha colors with Porter-Duff mode=%u", mode) {
        blob = test_colr_font(TEST_COLR_PD_FIRST + mode); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob, &length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length), &options, &font), CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen, 'A'), CLEARTTY_OK);
        size_t copied, count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas;
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 8u, &count), CLEARTTY_OK);
        if (mode == 0u) { check_equal(count, (size_t)0u); }
        else {
            check_equal(count, (size_t)1u); check_equal(cleartty_font_get_atlas(font, &atlas), CLEARTTY_OK);
            /* Literal premultiplied red,blue,alpha: backdrop64/255,source191/255. */
            static const uint8_t expected[][3] = {{0,0,0},{0,191,191},{64,0,64},{16,191,207},{64,143,207},
                {0,48,48},{48,0,48},{0,143,143},{16,0,16},{16,48,64},{48,143,191},{16,143,159}};
            const uint8_t *pixel = atlas.pixels + ((size_t)(cells[0].glyph_y+5u)*atlas.width + cells[0].glyph_x+3u)*4u;
            check_equal(pixel[0], expected[mode][0]); check_equal(pixel[1], (uint8_t)0u);
            check_equal(pixel[2], expected[mode][1]); check_equal(pixel[3], expected[mode][2]);
        }
    }
    }
    for (unsigned kind = TEST_COLR_GROUP_BOX; kind <= TEST_COLR_GROUP_GLYPH; ++kind) {
    it("clips a complete translucent group exactly once at half-pixel boundaries kind=%u", kind) {
        blob = test_colr_font(kind); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob, &length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length), &options, &font), CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen, 'A'), CLEARTTY_OK);
        size_t copied, count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas;
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 8u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)1u); check_equal(cleartty_font_get_atlas(font, &atlas), CLEARTTY_OK);
        const uint8_t *edge = atlas.pixels + ((size_t)(cells[0].glyph_y+5u)*atlas.width + cells[0].glyph_x)*4u;
        /* (red128 then blue128) gives (64,0,128,192); one half clip gives (32,0,64,96). */
        /* FreeType's half-pixel span coverage is127 or128 of255. */
        check_within((double)edge[0], 32., 1.); check_within((double)edge[2], 64., 1.); check_within((double)edge[3], 96., 1.);
        const uint8_t *interior = edge + 8u;
        check_equal(interior[0], (uint8_t)64u); check_equal(interior[2], (uint8_t)128u); check_equal(interior[3], (uint8_t)192u);
    }
    }
    it("factors foreground underneath a fixed translucent color without changing its order") {
        blob = test_colr_font(TEST_COLR_FOREGROUND_BACK); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob, &length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length), &options, &font), CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen, 'A'), CLEARTTY_OK);
        size_t copied, count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas;
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 8u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)1u); check_equal(cleartty_font_get_atlas(font, &atlas), CLEARTTY_OK);
        check_true((cells[0].flags & CLEARTTY_CELL_LAYERED_COLOR) != 0u); check_equal(cells[0].padding[0], (uint8_t)2u);
        const uint8_t *fixed = atlas.pixels + ((size_t)(cells[0].glyph_y+5u)*atlas.width + cells[0].glyph_x+3u)*4u;
        const uint8_t *mask = fixed + (size_t)atlas.width*cells[0].glyph_h*4u;
        check_equal(fixed[0], (uint8_t)171u); check_equal(fixed[3], (uint8_t)171u);
        check_equal(mask[0], (uint8_t)64u); check_equal(mask[3], (uint8_t)64u);
    }
    it("rejects absent palettes and insufficient atlas capacity") {
        blob = test_colr_font(TEST_COLR_NO_PALETTE); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob, &length);
        cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length), &options, &font), CLEARTTY_INVALID_DATA); check_null(font);
        hb_blob_destroy(blob); blob = test_colr_font(TEST_COLR_LAYERS); check_not_null(blob); bytes = hb_blob_get_data(blob, &length);
        options.atlas_height = 24u;
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length), &options, &font), CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    it("rejects excessive pixel-node work before allocating otherwise admitted clip masks") {
        blob = test_colr_font(TEST_COLR_WORK_BOUND); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob, &length);
        const cleartty_font_options options = {16u,2048u,2048u,8u,true};
        /* 512*768*179 evaluations exceed64Mi;160 masks consume only60MiB.
         * Depth, clip depth, leaves, coordinates and atlas geometry are admitted. */
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length), &options, &font), CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    for (unsigned variant = 0u; variant <= TEST_COLR_LINEAR_TRANSPARENT-TEST_COLR_LINEAR_PAD+1u; ++variant) {
    it("evaluates authored linear color lines at independent pixel centers variant=%u", variant) {
        unsigned kind = variant == 0u ? TEST_COLR_GRADIENT : TEST_COLR_LINEAR_PAD+variant-1u;
        blob = test_colr_font(kind); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob, &length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length), &options, &font), CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen, 'A'), CLEARTTY_OK);
        size_t copied, count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas;
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 8u, &count), CLEARTTY_OK);
        bool empty = kind == TEST_COLR_LINEAR_EMPTY || kind == TEST_COLR_LINEAR_SAME_REPEAT ||
            kind == TEST_COLR_LINEAR_SAME_REFLECT || kind == TEST_COLR_LINEAR_DEGENERATE;
        if (empty) { check_equal(count, (size_t)0u); }
        else {
            check_equal(count, (size_t)1u); check_equal(cells[0].flags & CLEARTTY_CELL_LINEAR_COLOR, CLEARTTY_CELL_LINEAR_COLOR);
            check_equal(cells[0].glyph_w, (uint32_t)8u); check_equal(cells[0].glyph_h, (uint32_t)12u);
            check_equal(cleartty_font_get_atlas(font, &atlas), CLEARTTY_OK);
            double weights[3] = {1./16.,7./16.,15./16.};
            if (kind == TEST_COLR_LINEAR_PAD) { weights[0] = 0.; weights[1] = .375; weights[2] = 1.; }
            if (kind == TEST_COLR_LINEAR_REPEAT) { weights[0] = .625; weights[1] = .375; weights[2] = .375; }
            if (kind == TEST_COLR_LINEAR_REFLECT) { weights[0] = .375; weights[1] = .375; weights[2] = .625; }
            if (kind == TEST_COLR_LINEAR_OFFSETS) { weights[0] = .28125; weights[1] = .46875; weights[2] = .71875; }
            if (kind == TEST_COLR_LINEAR_DUPLICATES) { weights[0] = 1./7.; weights[1] = 0.; weights[2] = 1.; }
            if (kind == TEST_COLR_LINEAR_SINGLE) weights[0] = weights[1] = weights[2] = 1.;
            if (kind == TEST_COLR_LINEAR_SAME_PAD) { weights[0] = 0.; weights[1] = weights[2] = 1.; }
            if (kind == TEST_COLR_LINEAR_SHIFT) { weights[0] = 0.; weights[1] = .1875; weights[2] = .6875; }
            if (kind == TEST_COLR_LINEAR_OBLIQUE) { weights[0] = weights[1] = 0.; weights[2] = 19./48.; }
            const unsigned xs[] = {0u,3u,7u};
            for (unsigned sample = 0u; sample < 3u; ++sample) {
                double weight = weights[sample];
                const uint8_t *pixel = atlas.pixels+((size_t)(cells[0].glyph_y+5u)*atlas.width+cells[0].glyph_x+xs[sample])*4u;
                double red = 128.*(1.-weight), blue = 255.*weight, alpha = red+blue;
                if (kind == TEST_COLR_LINEAR_TRANSPARENT) { blue = 0.; alpha = red; }
                if (kind == TEST_COLR_LINEAR_FOREGROUND) {
                    double foreground = .5*weight;
                    const uint8_t *mask = pixel+(size_t)atlas.width*cells[0].glyph_h*4u;
                    check_equal(cells[0].padding[0], (uint8_t)2u);
                    check_equal(mask[3], (uint8_t)round(foreground*255.));
                    red /= 1.-foreground; blue = 0.; alpha = red;
                }
                check_equal(pixel[0], (uint8_t)round(red)); check_equal(pixel[1], (uint8_t)0u);
                check_equal(pixel[2], (uint8_t)round(blue)); check_equal(pixel[3], (uint8_t)round(alpha));
            }
        }
    }
    }
    for (unsigned kind = TEST_COLR_LINEAR_BAD_EXTEND; kind <= TEST_COLR_LINEAR_STOP_BOUND; ++kind) {
    it("rejects malformed or excessive gradient color stops kind=%u", kind) {
        blob = test_colr_font(kind); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob, &length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length), &options, &font),
            kind == TEST_COLR_LINEAR_STOP_BOUND ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned kind = TEST_COLR_RADIAL; kind <= TEST_COLR_RADIAL_SINGULAR; ++kind) {
    it("evaluates authored two-circle geometry without painting outside its cone or strip kind=%u", kind) {
        blob = test_colr_font(kind); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas;
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK);
        if (kind >= TEST_COLR_RADIAL_IDENTICAL) { check_equal(count,(size_t)0u); }
        else {
            check_equal(count,(size_t)1u); check_equal(cells[0].flags & CLEARTTY_CELL_LINEAR_COLOR,CLEARTTY_CELL_LINEAR_COLOR);
            check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
            const unsigned xs[] = {0u,3u,7u,4u,3u,3u}, ys[] = {9u,8u,5u,5u,5u,7u};
            /* Distances from(3.5,6.5) are5,3,4,1,0 pixels. Negative weights
             * below denote uncovered space, not a color-line position. */
            double weights[] = {.625,.375,.5,.125,-1.,.25};
            if (kind == TEST_COLR_RADIAL_REPEAT) { weights[0] = weights[1] = weights[3] = .5; weights[2] = 1.; }
            if (kind == TEST_COLR_RADIAL_REFLECT) { weights[0] = weights[1] = weights[3] = .5; weights[2] = 0.; }
            if (kind == TEST_COLR_RADIAL_CONTAINED) { weights[0] = .75; weights[1] = .25; weights[2] = .5; weights[3] = 0.; }
            if (kind == TEST_COLR_RADIAL_SHRINK) { weights[0] = .25; weights[1] = .75; weights[2] = .5; weights[3] = 1.; }
            if (kind == TEST_COLR_RADIAL_STRIP) { weights[0] = weights[1] = -1.; weights[2] = weights[3] = weights[4] = 1.; }
            if (kind == TEST_COLR_RADIAL_CONE) { weights[0] = weights[1] = -1.; weights[2] = weights[3] = weights[4] = 1.; }
            if (kind == TEST_COLR_RADIAL_REVERSE_CONE) { weights[0] = weights[1] = -1.; weights[2] = 0.; weights[3] = .5; weights[4] = 2./3.; }
            if (kind == TEST_COLR_RADIAL_TANGENT) { weights[0] = -1.; weights[1] = 1.; weights[2] = 1.; weights[3] = .75; weights[4] = .5; }
            if (kind == TEST_COLR_RADIAL_REPEAT || kind == TEST_COLR_RADIAL_REFLECT || kind == TEST_COLR_RADIAL_SHRINK || kind == TEST_COLR_RADIAL_TANGENT) weights[5] = 1.;
            if (kind == TEST_COLR_RADIAL_CONTAINED) weights[5] = 0.;
            if (kind == TEST_COLR_RADIAL_STRIP) weights[5] = .5; /* Discriminant exactly zero, radius positive. */
            if (kind == TEST_COLR_RADIAL_CONE || kind == TEST_COLR_RADIAL_REVERSE_CONE) weights[5] = -1.;
            for (unsigned sample = 0u; sample < 6u; ++sample) {
                double weight = weights[sample];
                if (kind == TEST_COLR_RADIAL_ELLIPSE) {
                    double dx = (xs[sample]+.5)/2.-3.5, dy = 2.*(11.5-ys[sample])-6.5;
                    weight = hypot(dx,dy)/8.; if (weight > 1.) weight = 1.;
                }
                const uint8_t *pixel = atlas.pixels+((size_t)(cells[0].glyph_y+ys[sample])*atlas.width+cells[0].glyph_x+xs[sample])*4u;
                double red = weight < 0. ? 0. : 128.*(1.-weight), blue = weight < 0. ? 0. : 255.*weight, alpha = red+blue;
                if (kind == TEST_COLR_RADIAL_TRANSPARENT) { blue = 0.; alpha = red; }
                if (kind == TEST_COLR_RADIAL_FOREGROUND) {
                    double foreground = weight < 0. ? 0. : .5*weight;
                    const uint8_t *mask = pixel+(size_t)atlas.width*cells[0].glyph_h*4u;
                    check_equal(mask[3],(uint8_t)round(foreground*255.));
                    red /= 1.-foreground; blue = 0.; alpha = red;
                }
                check_equal(pixel[0],(uint8_t)round(red)); check_equal(pixel[1],(uint8_t)0u);
                check_equal(pixel[2],(uint8_t)round(blue)); check_equal(pixel[3],(uint8_t)round(alpha));
            }
        }
    }
    }
    for (unsigned kind = TEST_COLR_RADIAL_COORD_BOUND; kind <= TEST_COLR_RADIAL_NUMERIC_BOUND; ++kind) {
    it("rejects radial geometry capacity and unreadable color lines kind=%u", kind) {
        blob = test_colr_font(kind); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,2048u,2048u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),
            kind == TEST_COLR_RADIAL_COORD_BOUND || kind == TEST_COLR_RADIAL_WORK_BOUND || kind == TEST_COLR_RADIAL_NUMERIC_BOUND ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned kind = TEST_COLR_SWEEP; kind <= TEST_COLR_SWEEP_SINGULAR; ++kind) {
    it("samples authored sweep directions and transformations without wrapping the endpoint angles kind=%u", kind) {
        blob = test_colr_font(kind); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas;
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK);
        bool empty = kind == TEST_COLR_SWEEP_EQUAL_REPEAT || kind == TEST_COLR_SWEEP_EQUAL_REFLECT ||
            kind == TEST_COLR_SWEEP_EMPTY || kind == TEST_COLR_SWEEP_SINGULAR;
        if (empty) { check_equal(count,(size_t)0u); }
        else {
            check_equal(count,(size_t)1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
            check_equal(cells[0].flags & CLEARTTY_CELL_LINEAR_COLOR,CLEARTTY_CELL_LINEAR_COLOR);
            /* East,north,west,south,NE,NW,SW,SE around(3.5,6.5), plus center. */
            const unsigned xs[] = {5u,3u,1u,3u,5u,1u,1u,5u,3u}, ys[] = {5u,3u,5u,7u,3u,3u,7u,7u,5u};
            double weights[] = {0.,.25,.5,.75,.125,.375,.625,.875};
            const double pad[] = {0.,0.,.5,1.,0.,.25,.75,1.}, reverse[] = {1.,1.,.5,0.,1.,.75,.25,0.};
            const double repeat[] = {0.,0.,1.,1.,.5,.5,.5,.5}, reflect[] = {1.,0.,1.,0.,.5,.5,.5,.5};
            const double wide[] = {1./6.,1./3.,.5,2./3.,.25,5./12.,7./12.,.75}, equal[] = {0.,0.,1.,1.,0.,0.,1.,1.};
            const double rotate[] = {.75,0.,.25,.5,.875,.125,.375,.625}, mirror[] = {.5,.25,0.,.75,.375,.125,.875,.625};
            const double *expected = kind == TEST_COLR_SWEEP_PAD ? pad : kind == TEST_COLR_SWEEP_REVERSE ? reverse :
                kind == TEST_COLR_SWEEP_REPEAT ? repeat : kind == TEST_COLR_SWEEP_REFLECT ? reflect : kind == TEST_COLR_SWEEP_WIDE ? wide :
                kind == TEST_COLR_SWEEP_EQUAL_PAD ? equal : kind == TEST_COLR_SWEEP_ROTATE ? rotate : kind == TEST_COLR_SWEEP_MIRROR ? mirror : NULL;
            if (expected != NULL) memcpy(weights,expected,sizeof(weights));
            if (kind == TEST_COLR_SWEEP_ELLIPSE) {
                double a = atan(4.)/6.28318530717958647692;
                weights[4] = a; weights[5] = .5-a; weights[6] = .5+a; weights[7] = 1.-a;
            }
            if (kind == TEST_COLR_SWEEP_SHEAR) {
                double a = atan(2.)/6.28318530717958647692, b = atan(2./3.)/6.28318530717958647692;
                weights[1] = .5-a; weights[3] = 1.-a; weights[4] = a; weights[5] = .5-b; weights[6] = .5+a; weights[7] = 1.-b;
            }
            if (kind == TEST_COLR_SWEEP_SINGLE) for (unsigned i = 0u; i < 8u; ++i) weights[i] = 1.;
            for (unsigned sample = 0u; sample < 9u; ++sample) {
                double weight = sample == 8u ? 0. : weights[sample];
                double red = sample == 8u ? 0. : 128.*(1.-weight), blue = sample == 8u ? 0. : 255.*weight, alpha = red+blue;
                const uint8_t *pixel = atlas.pixels+((size_t)(cells[0].glyph_y+ys[sample])*atlas.width+cells[0].glyph_x+xs[sample])*4u;
                if (kind == TEST_COLR_SWEEP_TRANSPARENT) { blue = 0.; alpha = red; }
                if (kind == TEST_COLR_SWEEP_FOREGROUND) {
                    const uint8_t *mask = pixel+(size_t)atlas.width*cells[0].glyph_h*4u;
                    check_equal(mask[3],(uint8_t)round(.5*weight*255.));
                    red /= 1.-.5*weight; blue = 0.; alpha = red;
                }
                check_equal(pixel[0],(uint8_t)round(red)); check_equal(pixel[1],(uint8_t)0u);
                check_equal(pixel[2],(uint8_t)round(blue)); check_equal(pixel[3],(uint8_t)round(alpha));
            }
        }
    }
    }
    for (unsigned kind = TEST_COLR_SWEEP_COORD_BOUND; kind <= TEST_COLR_SWEEP_WORK_BOUND; ++kind) {
    it("rejects malformed or excessive sweep requests kind=%u",kind) {
        blob = test_colr_font(kind); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,2048u,2048u,8u,true};
        bool capacity = kind == TEST_COLR_SWEEP_COORD_BOUND || kind == TEST_COLR_SWEEP_STOP_BOUND || kind == TEST_COLR_SWEEP_WORK_BOUND;
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),capacity ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned kind = TEST_COLR_FIXED_BLEND_FIRST; kind <= TEST_COLR_BLEND_GRADIENT; ++kind) {
    it("renders fixed-color blend subgraphs and retains dynamic foreground outside them kind=%u",kind) {
        blob = test_colr_font(kind); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas;
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u);
        check_equal(cells[0].flags & CLEARTTY_CELL_LINEAR_COLOR,CLEARTTY_CELL_LINEAR_COLOR);
        check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        static const uint8_t expected[][4] = {{128,0,128,255},{128,0,128,192},{128,0,64,192},{64,0,64,192},
            {128,0,128,192},{128,0,64,192},{128,0,64,192},{64,0,128,192},{128,0,64,192},{128,0,128,192},
            {128,0,128,192},{64,0,64,192},{77,14,128,192},{128,0,64,192},{77,14,128,192},{87,0,64,192},
            {64,0,64,192},{73,0,73,219},{128,0,128,192},{96,0,64,223}};
        const uint8_t *pixel = atlas.pixels+((size_t)(cells[0].glyph_y+5u)*atlas.width+cells[0].glyph_x+3u)*4u;
        check_equal(pixel,expected[kind-TEST_COLR_FIXED_BLEND_FIRST],(size_t)4u);
        if (kind == TEST_COLR_BLEND_FOREGROUND_AFTER || kind == TEST_COLR_BLEND_FOREGROUND_BEFORE) {
            const uint8_t *mask = pixel+(size_t)atlas.width*cells[0].glyph_h*4u;
            check_equal(cells[0].padding[0],(uint8_t)2u);
            check_equal(mask[3],(uint8_t)(kind == TEST_COLR_BLEND_FOREGROUND_AFTER ? 128u : 32u));
        } else check_equal(cells[0].padding[0],(uint8_t)0u);
        if (kind == TEST_COLR_BLEND_CLIP) {
            const uint8_t *edge = pixel-12u;
            check_within((double)edge[0],64.,1.); check_within((double)edge[2],64.,1.); check_within((double)edge[3],96.,1.);
        }
    }
    }
    for (unsigned kind = TEST_COLR_BLEND_FOREGROUND_GRADIENT; kind <= TEST_COLR_BLEND_WORK_BOUND; ++kind) {
    if (kind < TEST_COLR_BLEND_UNKNOWN) continue;
    it("rejects unknown modes and excessive blend work kind=%u",kind) {
        blob = test_colr_font(kind); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,2048u,2048u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),kind == TEST_COLR_BLEND_WORK_BOUND ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA);
        check_null(font);
    }
    }
    it("validates immutable paint queries without changing outputs on invalid arguments") {
        const cleartty_paint_instruction *ops = NULL; uint32_t count = 17u;
        check_equal(cleartty_font_get_paints(NULL,&ops,&count),CLEARTTY_INVALID_ARGUMENT); check_equal(count,(uint32_t)17u); check_true(ops == NULL);
        blob = test_colr_font(TEST_COLR_SOLID); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        check_equal(cleartty_font_get_paints(font,NULL,&count),CLEARTTY_INVALID_ARGUMENT); check_equal(count,(uint32_t)17u);
        check_equal(cleartty_font_get_paints(font,&ops,NULL),CLEARTTY_INVALID_ARGUMENT); check_true(ops == NULL);
        check_equal(cleartty_font_get_paints(font,&ops,&count),CLEARTTY_OK); check_equal(count,(uint32_t)0u); check_true(ops == NULL);
    }
    for (unsigned variant = 0u; variant < 21u; ++variant) {
    it("compiles immutable currentColor paint programs with bounded previous-register operands variant=%u",variant) {
        unsigned kind = variant < 16u ? TEST_COLR_DYNAMIC_BLEND_FIRST+variant : variant == 16u ? TEST_COLR_BLEND_FOREGROUND_GRADIENT :
            variant == 17u ? TEST_COLR_BLEND_FOREGROUND_REFERENCE : variant == 18u ? TEST_COLR_BLEND_NESTED_FOREGROUND :
            variant == 19u ? TEST_COLR_BLEND_FOREGROUND : TEST_COLR_DYNAMIC_CLIP;
        blob = test_colr_font(kind); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        const cleartty_paint_instruction *ops; uint32_t n;
        check_equal(cleartty_font_get_paints(font,&ops,&n),CLEARTTY_OK); check_not_null(ops); check_true(n > 0u);
        cleartty_font_atlas atlas; check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        copy = tstr_new_len((const char *)atlas.pixels,atlas.length); check_not_null(copy);
        cleartty_paint_instruction saved[CLEARTTY_PAINT_MAX_OPS+1u];
        check_true(n <= CLEARTTY_PAINT_MAX_OPS+1u); memcpy(saved,ops,(size_t)n*sizeof(*ops));
        for (unsigned color = 0u; color < 3u; ++color) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = color == 0u ? UINT32_C(0x8040c0ff) : UINT32_C(0x00ff0080);
            terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0xff0000ff); terminal.screen.current.attrs = color == 2u ? CLEARTTY_ATTR_INVERSE : 0u;
            check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[8];
            check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
            check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u);
            check_equal(cells[0].flags & CLEARTTY_CELL_PAINT_GRAPH,CLEARTTY_CELL_PAINT_GRAPH);
            unsigned first = cells[0].padding[0]+((unsigned)cells[0].padding[1]<<8u);
            check_equal(ops[first].kind,(uint32_t)CLEARTTY_PAINT_HEADER); check_true(ops[first].a <= CLEARTTY_PAINT_MAX_OPS);
            for (unsigned i = 0u; i < ops[first].a; ++i) {
                const cleartty_paint_instruction *op = &ops[first+1u+i];
                if (op->kind == CLEARTTY_PAINT_COMPOSITE) { check_true(op->a < i); check_true(op->b < i); check_true(op->c < 28u); }
                else if (op->kind == CLEARTTY_PAINT_CLIP) { check_true(op->a < i); check_true(op->b < ops[first].b); }
                else { check_equal(op->kind,(uint32_t)CLEARTTY_PAINT_SAMPLE); check_true(op->a < ops[first].b); check_true(op->b == UINT32_MAX || op->b < ops[first].b); }
            }
            check_equal(ops,saved,(size_t)n*sizeof(*ops)); check_equal(atlas.pixels,(const uint8_t *)copy,atlas.length);
        }
    }
    }
    for (unsigned kind = TEST_COLR_DYNAMIC_OP_BOUND; kind <= TEST_COLR_DYNAMIC_PLANE_BOUND; ++kind) {
    it("rejects excessive program instructions or planes before atlas packing kind=%u",kind) {
        blob = test_colr_font(kind); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,2048u,2048u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    }
    it("retains immutable foreground masks across foreground and inverse changes") {
        blob = test_colr_font(TEST_COLR_LAYERS); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob, &length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length), &options, &font), CLEARTTY_OK);
        cleartty_font_atlas atlas; check_equal(cleartty_font_get_atlas(font, &atlas), CLEARTTY_OK);
        copy = tstr_new_len((const char *)atlas.pixels, atlas.length); check_not_null(copy);
        const char *text[] = {"\x1b[38;2;255;0;255mA", "\r\x1b[48;2;0;255;255;7mA"};
        for (unsigned i = 0u; i < 2u; ++i) {
            check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)text[i], strlen(text[i])), CLEARTTY_OK);
            size_t copied, count; cleartty_cell_text cells[8];
            check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
            check_equal(cleartty_font_build_row(font, &state, 0u, cells, 8u, &count), CLEARTTY_OK);
            check_equal(count, (size_t)1u); check_equal(cells[0].color[0], (uint8_t)(i == 0u ? 255u : 0u));
            check_equal(cells[0].color[1], (uint8_t)(i == 0u ? 0u : 255u)); check_equal(cells[0].color[2], (uint8_t)255u);
            check_equal(atlas.pixels, (const uint8_t *)copy, atlas.length);
        }
    }
    for (unsigned kind = TEST_COLR_CYCLE; kind <= TEST_COLR_BAD_CLIP; ++kind) {
    if (kind == TEST_COLR_GRADIENT || kind == TEST_COLR_BLEND_FOREGROUND) continue;
    it("rejects malformed, unsupported or excessive graphs without another representation kind=%u", kind) {
        blob = test_colr_font(kind); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob, &length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        bool capacity = kind == TEST_COLR_DEPTH || kind == TEST_COLR_LEAVES || kind == TEST_COLR_CLIPS;
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length), &options, &font), capacity ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA);
        check_null(font);
    }
    }
    it("selects the established dual-record representation before decoding and never retries a failed one") {
        blob = test_colr_font(TEST_COLR_DUAL); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob, &length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length), &options, &font), CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen, 'A'), CLEARTTY_OK);
        size_t copied, count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas;
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 8u, &count), CLEARTTY_OK);
        check_equal(cleartty_font_get_atlas(font, &atlas), CLEARTTY_OK);
        const uint8_t *pixel = atlas.pixels + ((size_t)(cells[0].glyph_y+5u)*atlas.width + cells[0].glyph_x+3u)*4u;
        check_equal(pixel[0], (uint8_t)0u); check_equal(pixel[2], (uint8_t)255u); check_equal(pixel[3], (uint8_t)255u);
        cleartty_font_destroy(font); font = NULL; hb_blob_destroy(blob); blob = test_colr_font(TEST_COLR_DUAL_BAD); check_not_null(blob);
        bytes = hb_blob_get_data(blob, &length);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length), &options, &font), CLEARTTY_INVALID_DATA); check_null(font);
    }
    it("bounds transformed coordinates and accepts explicitly degenerate geometry") {
        blob = test_colr_font(TEST_COLR_OVERFLOW); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob, &length);
        cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length), &options, &font), CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
        hb_blob_destroy(blob); blob = test_colr_font(TEST_COLR_DEGENERATE); check_not_null(blob); bytes = hb_blob_get_data(blob, &length);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length), &options, &font), CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen, 'A'), CLEARTTY_OK);
        size_t copied, count; cleartty_cell_text cells[8];
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 8u, &count), CLEARTTY_OK); check_equal(count, (size_t)0u);
        cleartty_font_destroy(font); font = NULL; hb_blob_destroy(blob); blob = test_colr_font(TEST_COLR_UNBOUNDED); check_not_null(blob);
        bytes = hb_blob_get_data(blob, &length);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length), &options, &font), CLEARTTY_INVALID_DATA); check_null(font);
    }
}


suite("Selected COLRv1 temporary ownership") {
    static hb_blob_t *source;
    static hb_face_t *hb_face;
    static FT_Library library;
    static FT_Face face;
    static colr_directory directory;
    static colr_raster raster;
    static allocation_probe probe;
    static uint64_t work;
    before_each() {
        probe = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        work = UINT64_MAX;
        source = test_colr_font(TEST_COLR_DYNAMIC_BLEND_FIRST); check_not_null(source);
        hb_face = hb_face_create(source, 0u);
        check_equal(colr_directory_init(hb_face, 5u, &directory), CLEARTTY_OK);
        unsigned length; const char *bytes = hb_blob_get_data(source, &length);
        check_equal(FT_Init_FreeType(&library), 0);
        check_equal(FT_New_Memory_Face(library, (const FT_Byte *)bytes, (FT_Long)length, 0, &face), 0);
        check_equal(FT_Set_Pixel_Sizes(face, 0u, 16u), 0);
    }
    after_each() {
        colr_raster_destroy(&raster);
        colr_directory_destroy(&directory);
        if (face != NULL) check_equal(FT_Done_Face(face), 0); face = NULL;
        if (library != NULL) check_equal(FT_Done_FreeType(library), 0); library = NULL;
        if (hb_face != NULL) hb_face_destroy(hb_face); hb_face = NULL;
        if (source != NULL) hb_blob_destroy(source); source = NULL;
        check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
    }
    for (unsigned failure = 0u; failure < 2u; ++failure) {
    it("stops on each plan pixel or mask rejection and publishes no output failure=%u", failure) {
        check_equal(colr_rasterize(allocation_probe_allocator(&probe), face, &directory,
            2u, 128u, 128u, &work, &raster), CLEARTTY_OK);
        check_equal(probe.calls, (size_t)3u); check_greater(raster.instruction_count, 0u);
        colr_raster_destroy(&raster); check_equal(probe.used, (size_t)0u);
        for (size_t point = 1u; point <= 3u; ++point) {
            probe = (allocation_probe){.limit = SIZE_MAX, .fail_at = point,
                .failure = failure == 0u ? STL_OUT_OF_MEMORY : STL_CAPACITY_EXCEEDED};
            work = UINT64_MAX;
            check_equal(colr_rasterize(allocation_probe_allocator(&probe), face, &directory,
                2u, 128u, 128u, &work, &raster), failure == 0u ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_CAPACITY_EXCEEDED);
            check_null(raster.pixels); check_equal(raster.pixel_bytes, (size_t)0u);
            check_equal(raster.width, 0u); check_equal(raster.instruction_count, 0u);
            check_equal(probe.calls, point); check_equal(probe.used, (size_t)0u);
        }
    }
    }
    it("admits the exact overlapping plan pixel mask peak and rejects one byte less") {
        check_equal(colr_rasterize(allocation_probe_allocator(&probe), face, &directory,
            2u, 128u, 128u, &work, &raster), CLEARTTY_OK);
        size_t peak = probe.peak; check_greater(peak, probe.used);
        colr_raster_destroy(&raster);
        probe = (allocation_probe){.limit = peak}; work = UINT64_MAX;
        check_equal(colr_rasterize(allocation_probe_allocator(&probe), face, &directory,
            2u, 128u, 128u, &work, &raster), CLEARTTY_OK);
        check_equal(probe.peak, peak); colr_raster_destroy(&raster);
        probe = (allocation_probe){.limit = peak-1u}; work = UINT64_MAX;
        check_equal(colr_rasterize(allocation_probe_allocator(&probe), face, &directory,
            2u, 128u, 128u, &work, &raster), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(raster.pixels); check_equal(probe.used, (size_t)0u);
    }
    it("retains only exact pixel bytes through a copied descriptor after the face closes") {
        stl_allocator allocator = allocation_probe_allocator(&probe);
        check_equal(colr_rasterize(allocator, face, &directory,
            2u, 128u, 128u, &work, &raster), CLEARTTY_OK);
        allocator = (stl_allocator){0}; check_null(allocator.allocate);
        check_equal(probe.live, (size_t)1u); check_equal(probe.used, raster.pixel_bytes);
        check_equal(raster.pixel_bytes, (size_t)raster.width*raster.height*raster.layers*4u);
        check_greater(raster.pixel_bytes, (size_t)0u);
        check_equal(FT_Done_Face(face), 0); face = NULL;
        check_equal(FT_Done_FreeType(library), 0); library = NULL;
        unsigned sum = 0u;
        for (size_t i = 0u; i < raster.pixel_bytes; ++i) sum += raster.pixels[i];
        check_greater(sum, 0u);
        colr_raster_destroy(&raster); check_equal(probe.used, (size_t)0u);
        colr_raster_destroy(&raster); check_equal(probe.live, (size_t)0u);
    }
    for (unsigned missing = 0u; missing < 3u; ++missing) {
    it("rejects a missing allocator without admission missing=%u", missing) {
        stl_allocator allocator = allocation_probe_allocator(&probe);
        if (missing != 1u) allocator.allocate = NULL;
        if (missing != 2u) allocator.deallocate = NULL;
        check_equal(colr_rasterize(allocator, face, &directory,
            2u, 128u, 128u, &work, &raster), CLEARTTY_INVALID_ARGUMENT);
        check_equal(probe.calls, (size_t)0u); check_null(raster.pixels);
    }
    }
    for (unsigned empty = 0u; empty < 2u; ++empty) {
    it("retires its plan on a malformed or valid empty graph empty=%u", empty) {
        colr_directory_destroy(&directory);
        check_equal(FT_Done_Face(face), 0); face = NULL;
        hb_face_destroy(hb_face); hb_face = NULL; hb_blob_destroy(source); source = NULL;
        source = test_colr_font(empty != 0u ? TEST_COLR_DEGENERATE : TEST_COLR_CYCLE); check_not_null(source);
        hb_face = hb_face_create(source, 0u);
        check_equal(colr_directory_init(hb_face, 5u, &directory), CLEARTTY_OK);
        unsigned length; const char *bytes = hb_blob_get_data(source, &length);
        check_equal(FT_New_Memory_Face(library, (const FT_Byte *)bytes, (FT_Long)length, 0, &face), 0);
        check_equal(FT_Set_Pixel_Sizes(face, 0u, 16u), 0);
        check_equal(colr_rasterize(allocation_probe_allocator(&probe), face, &directory,
            2u, 128u, 128u, &work, &raster), empty != 0u ? CLEARTTY_OK : CLEARTTY_INVALID_DATA);
        check_equal(probe.calls, (size_t)1u); check_equal(probe.used, (size_t)0u);
        check_null(raster.pixels); check_equal(raster.instruction_count, 0u);
    }
    }
}

suite("Selected font storage ownership") {
    static hb_blob_t *source;
    static cleartty_font *owned, *clone;
    static allocation_probe primary, secondary;
    static const cleartty_font_options options = {16u,128u,128u,8u,true};
    static vstr bytes;
    before_each() {
        primary = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        secondary = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        source = test_colr_font(TEST_COLR_DYNAMIC_BLEND_FIRST); check_not_null(source);
        unsigned length; const char *data = hb_blob_get_data(source, &length);
        bytes = vstr_from_buf(data, length);
    }
    after_each() {
        cleartty_font_destroy(owned); owned = NULL;
        cleartty_font_destroy(clone); clone = NULL;
        if (source != NULL) hb_blob_destroy(source); source = NULL;
        check_equal(primary.used, (size_t)0); check_equal(primary.live, (size_t)0);
        check_equal(secondary.used, (size_t)0); check_equal(secondary.live, (size_t)0);
    }
    for (unsigned absent = 0u; absent < 2u; ++absent) {
    it("preserves font admission errors after successful storage allocation absent=%u", absent) {
        const cleartty_font_axes axes = {0};
        const cleartty_font_source input = {absent != 0u ? bytes : vstr_from_cstr("invalid font bytes"),
            absent != 0u ? 1u : 0u};
        check_equal(cleartty_font_create_configured(allocation_probe_allocator(&primary), input,
            &options, 1.f, &axes, 0u, &owned), CLEARTTY_INVALID_DATA);
        check_null(owned); check_greater(primary.calls, (size_t)3u);
        check_equal(primary.used, (size_t)0u); check_equal(primary.live, (size_t)0u);
    }
    }
    for (unsigned failure = 0u; failure < 2u; ++failure) {
    it("propagates each selected constructor rejection and releases exact extents failure=%u", failure) {
        check_equal(cleartty_font_create(allocation_probe_allocator(&primary), bytes, &options, &owned), CLEARTTY_OK);
        const cleartty_paint_instruction *paints = NULL; uint32_t count = 0u;
        check_equal(cleartty_font_get_paints(owned, &paints, &count), CLEARTTY_OK);
        check_not_null(paints); check_greater(count, (uint32_t)0);
        size_t calls = primary.calls;
        check_greater(calls, (size_t)5);
        cleartty_font_destroy(owned); owned = NULL;
        check_equal(primary.used, (size_t)0); check_equal(primary.live, (size_t)0);
        for (size_t point = 1u; point <= calls; ++point) {
            primary = (allocation_probe){.limit = SIZE_MAX, .fail_at = point,
                .failure = failure == 0u ? STL_OUT_OF_MEMORY : STL_CAPACITY_EXCEEDED};
            info("Selected allocation rejection at %zu of %zu", point, calls);
            check_equal(cleartty_font_create(allocation_probe_allocator(&primary), bytes, &options, &owned),
                failure == 0u ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_CAPACITY_EXCEEDED);
            check_null(owned); check_equal(primary.calls, point);
            check_equal(primary.used, (size_t)0); check_equal(primary.live, (size_t)0);
        }
    }
    }
    it("admits the exact constructor peak and rejects one byte less") {
        check_equal(cleartty_font_create(allocation_probe_allocator(&primary), bytes, &options, &owned), CLEARTTY_OK);
        size_t peak = primary.peak;
        check_greater(peak, primary.used);
        cleartty_font_destroy(owned); owned = NULL; check_equal(primary.used, (size_t)0);
        primary = (allocation_probe){.limit = peak};
        check_equal(cleartty_font_create(allocation_probe_allocator(&primary), bytes, &options, &owned), CLEARTTY_OK);
        check_equal(primary.peak, peak);
        cleartty_font_destroy(owned); owned = NULL; check_equal(primary.used, (size_t)0);
        primary = (allocation_probe){.limit = peak-1u};
        check_equal(cleartty_font_create(allocation_probe_allocator(&primary), bytes, &options, &owned), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(owned); check_equal(primary.used, (size_t)0);
    }
    it("copies allocator descriptors and retains shared bytes once until the last clone") {
        stl_allocator allocator = allocation_probe_allocator(&primary);
        const cleartty_font_source input = {bytes, 0u}; const cleartty_font_axes axes = {0};
        check_equal(cleartty_font_create_configured(allocator, input, &options, 1.f, &axes, 0u, &owned), CLEARTTY_OK);
        allocator = (stl_allocator){0};
        size_t retained = primary.used, calls = primary.calls;
        allocator = allocation_probe_allocator(&secondary);
        check_equal(cleartty_font_clone(allocator, owned, &clone), CLEARTTY_OK);
        allocator = (stl_allocator){0};
        check_equal(primary.calls, calls); check_equal(primary.used, retained);
        /* Handle, selected buffer and its immutable Unicode carrier. */
        check_equal(secondary.calls, (size_t)3); check_equal(secondary.live, (size_t)3);
        check_greater(secondary.used,(size_t)0u);
        cleartty_font_atlas original, copied;
        check_equal(cleartty_font_get_atlas(owned, &original), CLEARTTY_OK);
        check_equal(cleartty_font_get_atlas(clone, &copied), CLEARTTY_OK);
        check_equal((const void *)original.pixels, (const void *)copied.pixels);
        const cleartty_paint_instruction *paints = NULL, *other = NULL; uint32_t count = 0u, other_count = 0u;
        check_equal(cleartty_font_get_paints(owned, &paints, &count), CLEARTTY_OK);
        cleartty_font_destroy(owned); owned = NULL;
        check_less(primary.used,retained); check_greater(primary.used, (size_t)0);
        check_equal(cleartty_font_get_paints(clone, &other, &other_count), CLEARTTY_OK);
        check_equal((const void *)paints, (const void *)other); check_equal(other_count, count);
        check_equal(cleartty_font_get_atlas(clone, &copied), CLEARTTY_OK);
        check_equal((const void *)original.pixels, (const void *)copied.pixels);
        cleartty_font_destroy(clone); clone = NULL;
        check_equal(primary.used, (size_t)0); check_equal(secondary.used, (size_t)0);
    }
    for (unsigned failure = 0u; failure < 2u; ++failure) {
    for(size_t point=1u;point<=3u;++point) {
    it("refuses a clone without modifying its source or shared charge failure=%u point=%zu", failure,point) {
        check_equal(cleartty_font_create(allocation_probe_allocator(&primary), bytes, &options, &owned), CLEARTTY_OK);
        size_t retained = primary.used, calls = primary.calls;
        secondary.fail_at = point; secondary.failure = failure == 0u ? STL_OUT_OF_MEMORY : STL_CAPACITY_EXCEEDED;
        check_equal(cleartty_font_clone(allocation_probe_allocator(&secondary), owned, &clone),
            failure == 0u ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_CAPACITY_EXCEEDED);
        check_null(clone); check_equal(secondary.calls,point);
        check_equal(primary.used, retained); check_equal(primary.calls, calls);
        cleartty_font_metrics metrics; check_equal(cleartty_font_get_metrics(owned, &metrics), CLEARTTY_OK);
        check_greater(metrics.cell_width, (uint32_t)0);
    }
    }
    }
    for (unsigned missing = 0u; missing < 3u; ++missing) {
    it("rejects a missing allocator before storage admission missing=%u", missing) {
        stl_allocator allocator = allocation_probe_allocator(&secondary);
        if (missing != 1u) allocator.allocate = NULL;
        if (missing != 2u) allocator.deallocate = NULL;
        check_equal(cleartty_font_create(allocator, bytes, &options, &clone), CLEARTTY_INVALID_ARGUMENT);
        check_null(clone); check_equal(secondary.calls, (size_t)0);
        const cleartty_font_source input = {bytes, 0u}; const cleartty_font_axes axes = {0};
        check_equal(cleartty_font_create_configured(allocator, input, &options, 1.f, &axes, 0u, &clone), CLEARTTY_INVALID_ARGUMENT);
        check_null(clone); check_equal(secondary.calls, (size_t)0);
        check_equal(cleartty_font_create(allocation_probe_allocator(&primary), bytes, &options, &owned), CLEARTTY_OK);
        size_t retained = primary.used;
        check_equal(cleartty_font_clone(allocator, owned, &clone), CLEARTTY_INVALID_ARGUMENT);
        check_null(clone); check_equal(secondary.calls, (size_t)0); check_equal(primary.used, retained);
    }
    }
}
