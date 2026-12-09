#include <cleartty/font.h>
#include <cleartty/terminal.h>
#include <tinytest.h>
#include "svg_vector_fixture.h"
#include "raster_fixture.h"
#include "../src/font/svg_private.h"
#include <stdlib.h>
#include <limits.h>
#include <math.h>

static cleartty_status create(hb_blob_t *blob,unsigned pixels,cleartty_font **out) {
    unsigned length; const char *bytes = hb_blob_get_data(blob,&length); const cleartty_font_options options = {pixels,128u,128u,8u,true};
    return cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,out);
}
static unsigned planes(const cleartty_cell_text *cell,const cleartty_paint_instruction *ops) {
    if ((cell->flags&CLEARTTY_CELL_PAINT_GRAPH) == CLEARTTY_CELL_PAINT_GRAPH) return ops[cell->padding[0]+((unsigned)cell->padding[1]<<8u)].b;
    return cell->flags&CLEARTTY_CELL_LAYERED_COLOR ? (cell->flags&CLEARTTY_CELL_LAYER_COUNT_MASK)+1u : 1u;
}
suite("SVG constrained-coordinate vector effects") {
    static hb_blob_t *blob; static cleartty_font *font; static tstr xml,uri; static cleartty_terminal terminal; static cleartty_render_state state;
    before_each() { check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,8u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,8u),CLEARTTY_OK); }
    after_each() { cleartty_font_destroy(font); font = NULL; if (blob) hb_blob_destroy(blob); blob = NULL; tstr_free(xml); xml = NULL; tstr_free(uri); uri = NULL; cleartty_render_state_destroy(&state); cleartty_terminal_destroy(&terminal); }
    static const char *bad[] = {"","none non-rotation","non-rotation none","inherit fixed-position","non-rotation non-rotation","non-scaling-size,non-rotation","non-scaling-size viewport","fixed-position screen","unknown","non-scaling-stroke non-scaling-stroke","non-scaling-size initial"};
    for (unsigned i = 0; i < sizeof(bad)/sizeof(*bad); ++i) for (unsigned unused = 0; unused < 2u; ++unused) {
    it("rejects malformed/duplicate/unsupported effect combinations even in definitions case=%u unused=%u",i,unused) {
        xml = unused ? tstr_format(TEST_SVG_BEGIN TEST_SVG_RECT "<defs><rect vector-effect='{}'/></defs>" TEST_SVG_END,bad[i]) : tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' width='128' height='128' vector-effect='{}'/>" TEST_SVG_END,bad[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,16u,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned effect = 0; effect < 3u; ++effect) {
    it("aborts singular size constraints without publishing an ordinary replacement effect=%u",effect) {
        const char *values[] = {"non-scaling-size","non-scaling-size non-rotation","fixed-position non-scaling-size non-rotation"}; xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' width='128' height='128' transform='matrix(1 2 2 4 64 -768)' vector-effect='{}'/>" TEST_SVG_END,values[effect]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,16u,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    static const struct { const char *parent,*child,*reference; } inheritance[] = {
        {"non-scaling-size","","matrix(2 0 0 2 64 -768)"},
        {"non-scaling-size","vector-effect='InHeRiT'","matrix(1 0 0 1 64 -768)"},
        {"non-scaling-size","vector-effect='inherit' style='vector-effect:NoNe'","matrix(2 0 0 2 64 -768)"},
        {"non-scaling-size","vector-effect='none' style='vector-effect:INHERIT'","matrix(1 0 0 1 64 -768)"},
        {"non-rotation","","matrix(4 0 0 4 64 -768)"},
        {"NoN-ScAlInG-SiZe NON-ROTATION","vector-effect='inherit'","matrix(1 0 0 1 64 -768)"}
    };
    for (unsigned i = 0; i < sizeof(inheritance)/sizeof(*inheritance); ++i) {
    it("propagates constrained coordinates while vector-effect itself remains non-inherited case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' transform='matrix(2 0 0 2 64 -768)' vector-effect='{}'><rect width='128' height='128' transform='scale(2)' fill='red' {}/></g><rect id='glyph3' width='128' height='128' fill='red' transform='{}'/>" TEST_SVG_END,inheritance[i].parent,inheritance[i].child,inheritance[i].reference); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,3u,TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,16u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(cells[0].bearing_x,cells[1].bearing_x); check_equal(cells[0].bearing_y,cells[1].bearing_y);
        for (unsigned y = 0; y < cells[0].glyph_h; ++y) check_equal(atlas.pixels+((size_t)(cells[0].glyph_y+y)*atlas.width+cells[0].glyph_x)*4u,atlas.pixels+((size_t)(cells[1].glyph_y+y)*atlas.width+cells[1].glyph_x)*4u,(size_t)cells[0].glyph_w*4u);
    }
    }
    for (unsigned effect = 0; effect < 7u; ++effect) for (unsigned placed = 0; placed < 2u; ++placed) {
    it("constrains raster image coordinates while retaining image geometry placement effect=%u placed=%u",effect,placed) {
        uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); check_not_null(uri);
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' transform='translate(128 0)'><image x='{}' width='128' height='128' href='{}' transform='matrix(2 0 1 2 64 -768)' vector-effect='{}'/></g><image id='glyph3' x='{}' width='128' height='128' href='{}' transform='{}'/>" TEST_SVG_END,placed ? 64u : 0u,uri,test_svg_vectors[effect].effect,placed ? 64u : 0u,uri,test_svg_vectors[effect].reference); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3u,TEST_SVG_SEPARATE); check_not_null(blob); check_equal(create(blob,16u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(cells[0].bearing_x,cells[1].bearing_x); check_equal(cells[0].bearing_y,cells[1].bearing_y);
        for (unsigned y = 0; y < cells[0].glyph_h; ++y) check_equal(atlas.pixels+((size_t)(cells[0].glyph_y+y)*atlas.width+cells[0].glyph_x)*4u,atlas.pixels+((size_t)(cells[1].glyph_y+y)*atlas.width+cells[1].glyph_x)*4u,(size_t)cells[0].glyph_w*4u);
    }
    }
    for (unsigned marker = 0; marker < 3u; ++marker) {
    it("retains implied host stroke/marker units for non-scaling-size marker=%u",marker) {
        const char *definition = marker == 0u ? "" : marker == 1u ? "<marker id='m' markerWidth='2' markerHeight='2' overflow='visible'><rect width='1' height='1' fill='currentColor'/></marker>" : "<marker id='m' markerUnits='userSpaceOnUse' markerWidth='128' markerHeight='128'><rect width='64' height='64' fill='currentColor'/></marker>";
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' transform='translate(128 0)'><path d='M0 32H128' transform='matrix(2 0 1 2 64 -768)' vector-effect='non-scaling-size' fill='none' stroke='red' stroke-width='32' {}/></g><path id='glyph3' d='M0 32H128' transform='matrix(1 0 .5 1 192 -768)' vector-effect='non-scaling-stroke' fill='none' stroke='red' stroke-width='32' {}/>{}" TEST_SVG_END,marker ? "marker-start='url(#m)'" : "",marker ? "marker-start='url(#m)'" : "",definition); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3u,TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,16u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; const cleartty_paint_instruction *ops; uint32_t total; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK); check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(cells[0].bearing_x,cells[1].bearing_x); check_equal(cells[0].bearing_y,cells[1].bearing_y); unsigned layers = planes(cells,ops); check_equal(layers,planes(cells+1u,ops));
        for (unsigned y = 0; y < cells[0].glyph_h*layers; ++y) check_equal(atlas.pixels+((size_t)(cells[0].glyph_y+y)*atlas.width+cells[0].glyph_x)*4u,atlas.pixels+((size_t)(cells[1].glyph_y+y)*atlas.width+cells[1].glyph_x)*4u,(size_t)cells[0].glyph_w*4u);
    }
    }
    for (unsigned stroke_context = 0; stroke_context < 2u; ++stroke_context) {
    it("uses the actual constrained instance style for context-paint object bounds stroke-context=%u",stroke_context) {
        const char *paint = stroke_context ? "context-stroke" : "context-fill";
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' transform='translate(128 0)'><use href='#a' transform='matrix(2 0 1 2 64 -768)' vector-effect='non-scaling-size' fill='url(#p)' stroke='url(#p)'/></g><use id='glyph3' href='#b' transform='matrix(1 0 .5 1 192 -768)' fill='url(#p)' stroke='url(#p)'/><defs><rect id='a' width='128' height='128' transform='scale(2)' vector-effect='inherit' fill='{}' stroke='none'/><rect id='b' width='128' height='128' fill='{}' stroke='none'/><linearGradient id='p'><stop stop-color='red'/><stop offset='1' stop-color='currentColor'/></linearGradient></defs>" TEST_SVG_END,paint,paint); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3u,TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,16u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; const cleartty_paint_instruction *ops; uint32_t total; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK); check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(cells[0].bearing_x,cells[1].bearing_x); check_equal(cells[0].bearing_y,cells[1].bearing_y); unsigned layers = planes(cells,ops); check_equal(layers,planes(cells+1u,ops));
        for (unsigned y = 0; y < cells[0].glyph_h*layers; ++y) check_equal(atlas.pixels+((size_t)(cells[0].glyph_y+y)*atlas.width+cells[0].glyph_x)*4u,atlas.pixels+((size_t)(cells[1].glyph_y+y)*atlas.width+cells[1].glyph_x)*4u,(size_t)cells[0].glyph_w*4u);
    }
    }
    for (unsigned effect = 0; effect < 7u; ++effect) for (unsigned percent = 0; percent < 2u; ++percent) {
    it("includes use x/y in its element CTM while fixed placement consumes only transform translation effect=%u percent=%u",effect,percent) {
        const char *reference[] = {"matrix(1 0 .5 1 448 -768)","matrix(2 0 0 2 448 -768)","matrix(1 0 0 1 448 -768)","matrix(2 0 1 2 64 -768)","matrix(1 0 .5 1 64 -768)","matrix(2 0 0 2 64 -768)","matrix(1 0 0 1 64 -768)"};
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' transform='translate(128 0)'><use href='#p' x='{}' y='0' width='0' height='0' transform='matrix(2 0 1 2 64 -768)' vector-effect='{}' fill='red'/></g><rect id='glyph3' width='128' height='128' fill='red' transform='{}'/><defs><rect id='p' width='128' height='128'/></defs>" TEST_SVG_END,percent ? "12.5%" : "128",test_svg_vectors[effect].effect,reference[effect]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,3u,TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,16u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(cells[0].bearing_x,cells[1].bearing_x); check_equal(cells[0].bearing_y,cells[1].bearing_y);
        for (unsigned y = 0; y < cells[0].glyph_h; ++y) check_equal(atlas.pixels+((size_t)(cells[0].glyph_y+y)*atlas.width+cells[0].glyph_x)*4u,atlas.pixels+((size_t)(cells[1].glyph_y+y)*atlas.width+cells[1].glyph_x)*4u,(size_t)cells[0].glyph_w*4u);
    }
    }
    for (unsigned effect = 0; effect < 7u; ++effect) for (unsigned symbol_effect = 0; symbol_effect < 2u; ++symbol_effect) {
    it("keeps use constraints and instanced-symbol constraints at their respective coordinate boundaries effect=%u symbol=%u",effect,symbol_effect) {
        const char *symbol_reference[] = {"matrix(.5 0 .25 .5 192 -768)","matrix(2 0 0 2 192 -768)","matrix(.5 0 0 .5 192 -768)","matrix(2 0 1 2 0 0)","matrix(.5 0 .25 .5 0 0)","matrix(2 0 0 2 0 0)","matrix(.5 0 0 .5 0 0)"};
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' transform='translate(128 0)'><use href='#a' width='128' height='128' transform='matrix(2 0 1 2 64 -768)' vector-effect='{}'/></g><use id='glyph3' href='#b' width='128' height='128' transform='{}'/><defs><symbol id='a' viewBox='0 0 64 64' vector-effect='{}'><rect width='64' height='64' fill='red'/></symbol><symbol id='b' viewBox='0 0 64 64'><rect width='64' height='64' fill='red'/></symbol></defs>" TEST_SVG_END,symbol_effect ? "none" : test_svg_vectors[effect].effect,symbol_effect ? symbol_reference[effect] : test_svg_vectors[effect].reference,symbol_effect ? test_svg_vectors[effect].effect : "none"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3u,TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,16u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(cells[0].bearing_x,cells[1].bearing_x); check_equal(cells[0].bearing_y,cells[1].bearing_y);
        for (unsigned y = 0; y < cells[0].glyph_h; ++y) check_equal(atlas.pixels+((size_t)(cells[0].glyph_y+y)*atlas.width+cells[0].glyph_x)*4u,atlas.pixels+((size_t)(cells[1].glyph_y+y)*atlas.width+cells[1].glyph_x)*4u,(size_t)cells[0].glyph_w*4u);
    }
    }
    for (unsigned effect = 0; effect < 7u; ++effect) for (unsigned masking = 0; masking < 2u; ++masking) {
    it("constrains geometry inside clip and dynamic-mask definitions effect=%u mask=%u",effect,masking) {
        const char *resource = masking ? "mask" : "clipPath",*attribute = masking ? "mask" : "clip-path",*begin = masking ? "<g transform='translate(128 0)'>" : "",*end = masking ? "</g>" : "",*placement = masking ? "" : "transform='translate(128 0)'";
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='0' y='-768' width='1024' height='512' fill='red' {}='url(#a)'/><rect id='glyph3' x='0' y='-768' width='1024' height='512' fill='red' {}='url(#b)'/><{} id='a' {}>{}<rect width='128' height='128' fill='currentColor' transform='matrix(2 0 1 2 64 -768)' vector-effect='{}'/>{}</{}><{} id='b'><rect width='128' height='128' fill='currentColor' transform='{}'/></{}>" TEST_SVG_END,attribute,attribute,resource,placement,begin,test_svg_vectors[effect].effect,end,resource,resource,test_svg_vectors[effect].reference,resource); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3u,TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,16u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; const cleartty_paint_instruction *ops; uint32_t total; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK); check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(cells[0].bearing_x,cells[1].bearing_x); check_equal(cells[0].bearing_y,cells[1].bearing_y); unsigned layers = planes(cells,ops); check_equal(layers,planes(cells+1u,ops));
        for (unsigned y = 0; y < cells[0].glyph_h*layers; ++y) check_equal(atlas.pixels+((size_t)(cells[0].glyph_y+y)*atlas.width+cells[0].glyph_x)*4u,atlas.pixels+((size_t)(cells[1].glyph_y+y)*atlas.width+cells[1].glyph_x)*4u,(size_t)cells[0].glyph_w*4u);
    }
    }
    for (unsigned effect = 0; effect < 7u; ++effect) for (unsigned viewport = 0; viewport < 2u; ++viewport) for (unsigned selection = 0; selection < 2u; ++selection) for (unsigned doubled = 0; doubled < 2u; ++doubled) {
    it("constrains the root exactly once and preserves em scaling effect=%u viewBox=%u selection=%u doubled=%u",effect,viewport,selection,doubled) {
        xml = tstr_format("<svg xmlns='http://www.w3.org/2000/svg' {} {} transform='matrix(2 0 1 2 64 -768)' vector-effect='{}'><rect {} width='128' height='128' fill='#804020'/></svg>",viewport ? "viewBox='0 0 512 512'" : "",selection ? "id='glyph2'" : "",test_svg_vectors[effect].effect,selection ? "" : "id='glyph2'"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,doubled ? 32u : 16u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); unsigned scale = doubled ? 2u : 1u,view = viewport ? 2u : 1u;
        unsigned width = effect == 0u || effect == 4u ? 3u : effect == 1u || effect == 5u ? 4u*view : effect == 3u ? 6u*view : 2u,height = effect == 1u || effect == 3u || effect == 5u ? 4u*view : 2u;
        check_equal(cells[0].glyph_w,width*scale); check_equal(cells[0].glyph_h,height*scale); check_equal(cells[0].bearing_x,(int16_t)scale); check_equal(cells[0].bearing_y,(int16_t)0); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); const uint8_t color[] = {128,64,32,255}; check_equal(atlas.pixels+((size_t)cells[0].glyph_y*atlas.width+cells[0].glyph_x+cells[0].glyph_w/2u)*4u,color,sizeof(color));
    }
    }
    for (unsigned effect = 0; effect < 7u; ++effect) for (unsigned paint = 0; paint < 3u; ++paint) {
    it("derives a constrained nested viewport clip frame from its nonidentity viewBox effect=%u paint=%u",effect,paint) {
        const char *reference[] = {"matrix(.5 0 .25 .5 192 -768)","matrix(2 0 0 2 192 -768)","matrix(.5 0 0 .5 192 -768)","matrix(2 0 1 2 64 -768)","matrix(.5 0 .25 .5 64 -768)","matrix(2 0 0 2 64 -768)","matrix(.5 0 0 .5 64 -768)"};
        const char *fill = paint == 0u ? "#804020" : paint == 1u ? "currentColor" : "url(#p)";
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' transform='translate(128 0)'><svg width='128' height='128' viewBox='0 0 64 64' transform='matrix(2 0 1 2 64 -768)' vector-effect='{}'><rect width='64' height='64' fill='{}'/></svg></g><svg id='glyph3' width='128' height='128' viewBox='0 0 64 64' transform='{}'><rect width='64' height='64' fill='{}'/></svg><linearGradient id='p'><stop stop-color='red'/><stop offset='1' stop-color='currentColor'/></linearGradient>" TEST_SVG_END,test_svg_vectors[effect].effect,fill,reference[effect],fill); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3u,TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,16u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; const cleartty_paint_instruction *ops; uint32_t total; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK); check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(cells[0].bearing_x,cells[1].bearing_x); check_equal(cells[0].bearing_y,cells[1].bearing_y); unsigned layers = planes(cells,ops); check_equal(layers,planes(cells+1u,ops));
        for (unsigned y = 0; y < cells[0].glyph_h*layers; ++y) check_equal(atlas.pixels+((size_t)(cells[0].glyph_y+y)*atlas.width+cells[0].glyph_x)*4u,atlas.pixels+((size_t)(cells[1].glyph_y+y)*atlas.width+cells[1].glyph_x)*4u,(size_t)cells[0].glyph_w*4u);
    }
    }
    for (unsigned effect = 0; effect < 7u; ++effect) for (unsigned scope = 0; scope < 4u; ++scope) for (unsigned paint = 0; paint < 3u; ++paint) for (unsigned stroke = 0; stroke < 2u; ++stroke) for (unsigned clipped = 0; clipped < 2u; ++clipped) {
    it("matches authored host matrices with shape/use/group/CSS and object effects effect=%u scope=%u paint=%u stroke=%u clipped=%u",effect,scope,paint,stroke,clipped) {
        xml = test_svg_constrained_document(effect,scope,paint,stroke != 0u,clipped != 0u); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3u,clipped ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,16u,&font),CLEARTTY_OK); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = UINT32_C(0x40c08080); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; const cleartty_paint_instruction *ops; uint32_t total; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK);
        check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(cells[0].bearing_x,cells[1].bearing_x); check_equal(cells[0].bearing_y,cells[1].bearing_y); check_equal(cells[0].flags,cells[1].flags); unsigned layers = planes(cells,ops); check_equal(layers,planes(cells+1u,ops));
        for (unsigned y = 0; y < cells[0].glyph_h*layers; ++y) { const uint8_t *a = atlas.pixels+((size_t)(cells[0].glyph_y+y)*atlas.width+cells[0].glyph_x)*4u,*b = atlas.pixels+((size_t)(cells[1].glyph_y+y)*atlas.width+cells[1].glyph_x)*4u; check_equal(a,b,(size_t)cells[0].glyph_w*4u); }
    }
    }
}
suite("SVG vector-effect numeric contracts") {
    for (unsigned reflection = 0; reflection < 2u; ++reflection) for (unsigned effects = 0; effects < 16u; ++effects) {
    it("uses determinant area scale and own fixed translation with reflection=%u effects=%u",reflection,effects) {
        svg_matrix input = {reflection ? -4. : 4.,3.,0.,1.,99.,-37.},local = {2.,1.,0.,3.,7.,-11.},output; check_equal(svg_vector_host(input,local,effects,&output),CLEARTTY_OK);
        bool size = (effects&SVG_VECTOR_SIZE) != 0u,rotation = (effects&SVG_VECTOR_ROTATION) != 0u,fixed = (effects&SVG_VECTOR_POSITION) != 0u;
        check_equal(output.xx,rotation ? size ? 1. : 2. : reflection ? size ? -2. : -4. : size ? 2. : 4.); check_equal(output.xy,rotation ? 0. : size ? 1.5 : 3.); check_equal(output.yx,0.); check_equal(output.yy,rotation ? size ? 1. : 2. : size ? .5 : 1.); check_equal(output.dx,fixed ? 7. : 99.); check_equal(output.dy,fixed ? -11. : -37.);
    }
    }
    for (unsigned effects = 0; effects < 16u; ++effects) {
    it("rejects singular size normalization instead of replacing it with none effects=%u",effects) {
        const svg_matrix singular = {1.,2.,2.,4.,7.,-11.},sentinel = {3.,4.,5.,6.,7.,8.}; svg_matrix output = sentinel; check_equal(svg_vector_host(singular,svg_identity(),effects,&output),effects&SVG_VECTOR_SIZE ? CLEARTTY_INVALID_DATA : CLEARTTY_OK); if (effects&SVG_VECTOR_SIZE) check_equal(&output,&sentinel,sizeof(output));
    }
    }
    it("fails determinant underflow and excessive normalized components without changing output") {
        const svg_matrix values[] = {{1e-200,0,0,1e-200,0,0},{1e12,0,0,1e-100,0,0}},sentinel = {1.,2.,3.,4.,5.,6.};
        for (unsigned i = 0; i < 2u; ++i) { svg_matrix output = sentinel; check_equal(svg_vector_host(values[i],svg_identity(),SVG_VECTOR_SIZE,&output),CLEARTTY_CAPACITY_EXCEEDED); check_equal(&output,&sentinel,sizeof(output)); }
    }
    it("computes inverse reference frames with explicit singular and excessive-frame failures") {
        const svg_matrix input = {2.,1.,-1.,3.,7.,-5.}; svg_matrix output; check_equal(svg_inverse(input,&output),CLEARTTY_OK); check_within(output.xx,3./7.,1e-15); check_within(output.xy,-1./7.,1e-15); check_within(output.yx,1./7.,1e-15); check_within(output.yy,2./7.,1e-15); check_within(output.dx,-26./7.,1e-15); check_within(output.dy,3./7.,1e-15);
        const svg_matrix values[] = {{1.,2.,2.,4.,0.,0.},{1e-20,0.,0.,1e-20,0.,0.}},sentinel = {1.,2.,3.,4.,5.,6.};
        for (unsigned i = 0; i < 2u; ++i) { output = sentinel; check_equal(svg_inverse(values[i],&output),i ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA); check_equal(&output,&sentinel,sizeof(output)); }
    }
}
suite("SVG vector host/device admission") {
    static svg_font *owner; static FT_FaceRec face; static FT_SizeRec size;
    before_each() { owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = cleartty_heap_allocator(); face = (FT_FaceRec){0}; size = (FT_SizeRec){0}; face.size = &size; owner->face = &face; owner->glyph_work = owner->work_left = UINT64_MAX; size.metrics.x_scale = 65536; size.metrics.y_scale = 131072; }
    after_each() { free(owner); owner = NULL; }
    it("keeps independent font x/y scales outside host constraints") {
        const svg_node node = {.type = SVG_SHAPE,.matrix = {2.,1.,0.,3.,7.,-11.}}; const svg_style style = {.vector_effect = SVG_VECTOR_SIZE|SVG_VECTOR_ROTATION|SVG_VECTOR_POSITION}; svg_matrix output;
        const svg_matrix input = {4./64.,3./64.,0.,1./32.,99./64.,-37./32.}; check_equal(svg_vector_device(owner,&node,style,input,&output),CLEARTTY_OK); check_equal(output.xx,1./64.); check_equal(output.xy,0.); check_equal(output.yx,0.); check_equal(output.yy,1./32.); check_equal(output.dx,7./64.); check_equal(output.dy,-11./32.); check_equal(owner->glyph_work,UINT64_MAX-32u);
    }
    it("fails work admission before using device outputs") {
        owner->glyph_work = 31u; const svg_node node = {.type = SVG_SHAPE,.matrix = {1.,0.,0.,1.,0.,0.}}; const svg_style style = {.vector_effect = SVG_VECTOR_SIZE}; const svg_matrix sentinel = {1.,2.,3.,4.,5.,6.}; svg_matrix output = sentinel;
        check_equal(svg_vector_device(owner,&node,style,svg_identity(),&output),CLEARTTY_CAPACITY_EXCEEDED); check_equal(&output,&sentinel,sizeof(output));
    }
    it("rejects em conversion underflow rather than silently deleting a nonzero component") {
        size.metrics.x_scale = 13107200; size.metrics.y_scale = 13107200; const svg_node node = {.type = SVG_SHAPE,.matrix = {1.,0.,0.,1.,0.,0.}}; const svg_style style = {.vector_effect = SVG_VECTOR_POSITION}; const svg_matrix sentinel = {1.,2.,3.,4.,5.,6.}; svg_matrix output = sentinel;
        const svg_matrix input = {1.,nextafter(0.,1.),0.,1.,0.,0.}; check_equal(svg_vector_device(owner,&node,style,input,&output),CLEARTTY_CAPACITY_EXCEEDED); check_equal(&output,&sentinel,sizeof(output));
    }
}
