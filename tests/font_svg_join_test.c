#include <cleartty/font.h>
#include <cleartty/terminal.h>
#include <tinytest.h>
#include "svg_join_fixture.h"
#include <math.h>

static cleartty_status create(hb_blob_t *blob,cleartty_font **out) {
    unsigned length; const char *bytes = hb_blob_get_data(blob,&length); const cleartty_font_options options = {16u,128u,128u,8u,true};
    return cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,out);
}
static unsigned planes(const cleartty_cell_text *cell,const cleartty_paint_instruction *ops) {
    if ((cell->flags&CLEARTTY_CELL_PAINT_GRAPH) == CLEARTTY_CELL_PAINT_GRAPH) return ops[cell->padding[0]+((unsigned)cell->padding[1]<<8u)].b;
    return cell->flags&CLEARTTY_CELL_LAYERED_COLOR ? (cell->flags&CLEARTTY_CELL_LAYER_COUNT_MASK)+1u : 1u;
}
suite("SVG miter-clip joins") {
    static cleartty_font *font; static hb_blob_t *blob; static tstr xml; static cleartty_terminal terminal; static cleartty_render_state state;
    before_each() { check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,8u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,8u),CLEARTTY_OK); }
    after_each() { cleartty_font_destroy(font); font = NULL; if (blob) hb_blob_destroy(blob); blob = NULL; tstr_free(xml); xml = NULL; cleartty_render_state_destroy(&state); cleartty_terminal_destroy(&terminal); }
    for (unsigned limit = 0; limit < 4u; ++limit) for (unsigned transform = 0; transform < 5u; ++transform) for (unsigned paint = 0; paint < 3u; ++paint) for (unsigned clipped = 0; clipped < 2u; ++clipped) {
    it("matches authored clipping-plane polygons with affine paints/clip/mask/cache limit=%u transform=%u paint=%u clipped=%u",limit,transform,paint,clipped) {
        xml = test_svg_join_document(limit,transform,paint,clipped != 0u); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3u,clipped ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = UINT32_C(0x40c08080); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; const cleartty_paint_instruction *ops; uint32_t total; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK); check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(cells[0].bearing_x,cells[1].bearing_x); check_equal(cells[0].bearing_y,cells[1].bearing_y); unsigned layers = planes(cells,ops); check_equal(layers,planes(cells+1u,ops));
        /* Stroke normalization and authored fill quantize independently; retain
         * the existing one-byte stroke/fill comparison bound on every channel. */
        for (unsigned y = 0; y < cells[0].glyph_h*layers; ++y) { const uint8_t *a = atlas.pixels+((size_t)(cells[0].glyph_y+y)*atlas.width+cells[0].glyph_x)*4u,*b = atlas.pixels+((size_t)(cells[1].glyph_y+y)*atlas.width+cells[1].glyph_x)*4u; for (unsigned i = 0; i < cells[0].glyph_w*4u; ++i) check_within((double)a[i],(double)b[i],1.); }
    }
    }
    static const char *requests[] = {"stroke-linejoin='miter-clip'","style='stroke-linejoin:MITER-CLIP'","stroke-linejoin='round' style='stroke-linejoin:miter-clip'","stroke-linejoin='miter' style='stroke-linejoin:InHeRiT'","stroke-linejoin='inherit'"};
    for (unsigned i = 0; i < sizeof(requests)/sizeof(*requests); ++i) {
    it("inherits or selects miter-clip through presentation/inline CSS with an independent area oracle case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' stroke-linejoin='miter-clip'><path d='M128 -640V-768H256' fill='none' stroke='red' stroke-width='128' stroke-miterlimit='1' transform='translate(0 64)' {}/></g>" TEST_SVG_END,requests[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cell[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cell,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cell[0].glyph_w,3u); check_equal(cell[0].glyph_h,3u); const uint8_t *p = atlas.pixels+((size_t)cell[0].glyph_y*atlas.width+cell[0].glyph_x)*4u; double expected = 1.-.5*pow(2.-sqrt(2.),2.); check_within(p[3]/255.,expected,2./255.); check_greater(p[3],(uint8_t)200u);
    }
    }
    for (unsigned form = 0; form < 2u; ++form) {
    it("clips quadratic and cubic corner tangents at the same angular miter plane form=%u",form) {
        const char *path = form ? "M64 -640C128 -640 128 -704 128 -768C192 -768 256 -768 256 -640" : "M64 -640Q128 -640 128 -768Q256 -768 256 -640";
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='{}' fill='none' stroke='red' stroke-width='128' stroke-linejoin='miter-clip' stroke-miterlimit='1' transform='translate(0 64)'/>" TEST_SVG_END,path); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cell[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cell,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); int x = 1-cell[0].bearing_x,y = -cell[0].bearing_y; check_greater_equal(x,0); check_greater_equal(y,0); check_less((unsigned)x,cell[0].glyph_w); check_less((unsigned)y,cell[0].glyph_h); const uint8_t *p = atlas.pixels+((size_t)(cell[0].glyph_y+(unsigned)y)*atlas.width+cell[0].glyph_x+(unsigned)x)*4u; check_within(p[3]/255.,1.-.5*pow(2.-sqrt(2.),2.),2./255.);
    }
    }
    for (unsigned reverse = 0; reverse < 2u; ++reverse) for (unsigned dashed = 0; dashed < 2u; ++dashed) {
    it("clips every closed seam in either direction while retaining its inner hole reverse=%u dashed=%u",reverse,dashed) {
        const char *path = reverse ? "M128 -640L256 -768H128Z" : "M128 -640V-768H256Z";
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='{}' fill='none' stroke='red' stroke-width='32' stroke-linejoin='miter-clip' stroke-miterlimit='1' {} transform='translate(0 64)'/><path id='glyph3' d='M112 -629.309141793291V-774.627416997970L121.372583002030 -784H266.690858206709L274.873286833652 -764.245869835683L131.754130164317 -621.126713166348Z M144 -752V-678.627416997970L217.372583002030 -752Z' fill='red' transform='translate(0 64)'/>" TEST_SVG_END,path,dashed ? "stroke-dasharray='10000 1'" : ""); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3u,TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(cells[0].bearing_x,cells[1].bearing_x); check_equal(cells[0].bearing_y,cells[1].bearing_y);
        for (unsigned y = 0; y < cells[0].glyph_h; ++y) for (unsigned x = 0; x < cells[0].glyph_w*4u; ++x) check_within((double)atlas.pixels[((size_t)(cells[0].glyph_y+y)*atlas.width+cells[0].glyph_x)*4u+x],(double)atlas.pixels[((size_t)(cells[1].glyph_y+y)*atlas.width+cells[1].glyph_x)*4u+x],1.);
    }
    }
    it("retains a clipped join inside a finite dash with butt caps") {
        xml = tstr_dup(TEST_SVG_BEGIN "<path id='glyph2' d='M128 -640V-768H256' fill='none' stroke='red' stroke-width='128' stroke-linejoin='miter-clip' stroke-miterlimit='1' stroke-dasharray='192 64' transform='translate(0 64)'/><path id='glyph3' d='M64 -640V-794.509667991878L101.490332008122 -832H192V-640Z' fill='red' transform='translate(0 64)'/>" TEST_SVG_END); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3u,TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(cells[0].bearing_x,cells[1].bearing_x); check_equal(cells[0].bearing_y,cells[1].bearing_y);
        for (unsigned y = 0; y < cells[0].glyph_h; ++y) for (unsigned x = 0; x < cells[0].glyph_w*4u; ++x) check_within((double)atlas.pixels[((size_t)(cells[0].glyph_y+y)*atlas.width+cells[0].glyph_x)*4u+x],(double)atlas.pixels[((size_t)(cells[1].glyph_y+y)*atlas.width+cells[1].glyph_x)*4u+x],1.);
    }
    for (unsigned percent = 0; percent < 2u; ++percent) {
    it("clips a non-scaling host-space stroke after anisotropic author transforms percent=%u",percent) {
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M0 0H128V128' transform='matrix(2 0 0 1 64 -768)' vector-effect='non-scaling-stroke' fill='none' stroke='red' stroke-width='{}' stroke-linejoin='miter-clip' stroke-miterlimit='1'/><path id='glyph3' d='M64 -800H333.254833995939L352 -781.254833995939V-640H288V-736H64Z' fill='red'/>" TEST_SVG_END,percent ? "6.25%" : "64"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3u,TEST_SVG_SEPARATE); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(cells[0].bearing_x,cells[1].bearing_x); check_equal(cells[0].bearing_y,cells[1].bearing_y);
        for (unsigned y = 0; y < cells[0].glyph_h; ++y) for (unsigned x = 0; x < cells[0].glyph_w*4u; ++x) check_within((double)atlas.pixels[((size_t)(cells[0].glyph_y+y)*atlas.width+cells[0].glyph_x)*4u+x],(double)atlas.pixels[((size_t)(cells[1].glyph_y+y)*atlas.width+cells[1].glyph_x)*4u+x],1.);
    }
    }
    static const char *bad[] = {"stroke-miterlimit='.5'","stroke-linejoin='miter-clip bevel'","stroke-linejoin='arcs bevel'","stroke-miterlimit='32768'"};
    for (unsigned i = 0; i < sizeof(bad)/sizeof(*bad); ++i) {
    it("rejects malformed/unsupported/excessive join requests without partial publication case=%u",i) {
        xml = i == 1u || i == 2u ? tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M128 -640V-768H256' fill='none' stroke='red' stroke-width='128' {}/>" TEST_SVG_END,bad[i]) : tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M128 -640V-768H256' fill='none' stroke='red' stroke-width='128' stroke-linejoin='miter-clip' {}/>" TEST_SVG_END,bad[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),i == 3u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
}
