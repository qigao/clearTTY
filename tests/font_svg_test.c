#include <cleartty/font.h>
#include <cleartty/terminal.h>
#include <tinytest.h>
#include <core/fmt.h>
#include <math.h>
#include "svg_font_fixture.h"
#include "raster_fixture.h"
#include "svg_clip_fixture.h"
#include "svg_length_fixture.h"
#include "svg_initial_size_fixture.h"
#define CONTEXT_RECT "x='64' y='-768' width='128' height='128'"
#define CONTEXT_MARKER "markerUnits='userSpaceOnUse' markerWidth='128' markerHeight='128'"

static cleartty_status create(hb_blob_t *blob,cleartty_font **out) {
    unsigned length; const char *bytes = hb_blob_get_data(blob,&length);
    const cleartty_font_options options = {16u,128u,128u,8u,true};
    return cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,out);
}
suite("bounded OpenType SVG vector fonts") {
    static hb_blob_t *blob; static cleartty_font *font; static cleartty_terminal terminal; static cleartty_render_state state; static tstr xml,uri,raster_source;
    before_each() { check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2,8),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2,8),CLEARTTY_OK); }
    after_each() { cleartty_font_destroy(font); font = NULL; if (blob) hb_blob_destroy(blob); blob = NULL; tstr_free(xml); xml = NULL; tstr_free(uri); uri = NULL; tstr_free(raster_source); raster_source = NULL; cleartty_render_state_destroy(&state); cleartty_terminal_destroy(&terminal); }
    for (unsigned used = 0u; used < 12u; ++used) for (unsigned kind = 0u; kind < (unsigned)(used == 11u ? TEST_SVG_INITIAL_SIZE_CASES : used == 10u ? TEST_SVG_CSS_GEOMETRY_CASES : used == 9u ? TEST_SVG_GEOMETRY_MATH_CASES : used == 8u ? TEST_SVG_DASH_MATH_CASES : used == 7u ? TEST_SVG_DIMENSION_MATH_CASES : used == 6u ? TEST_SVG_ORIENTATION_MATH_CASES : used == 5u ? TEST_SVG_MARKER_MATH_CASES : used == 4u ? TEST_SVG_GRADIENT_MATH_CASES : used == 3u ? TEST_SVG_ROOT_MATH_CASES : used == 2u ? TEST_SVG_FRAME_MATH_CASES : used ? TEST_SVG_USED_STROKE_CASES : TEST_SVG_LENGTH_CASES); ++kind) for (unsigned compressed = 0u; compressed < (used == 3u ? 4u : 2u); ++compressed) {
    it("renders SVG constant and used length math against authored numeric geometry across cache and SGR used=%u kind=%u compressed=%u",used,kind,compressed) {
        if (used == 10u && kind >= TEST_SVG_CSS_GEOMETRY_ROOT_FIRST) blob = test_svg_css_geometry_root_font(kind,compressed != 0u);
        else if (used == 3u) blob = test_svg_root_math_font(kind,(compressed&1u) != 0u,(compressed&2u) != 0u);
        else if (used == 7u && kind >= 12u) blob = test_svg_dimension_root_math_font(kind,compressed != 0u);
        else { xml = used == 11u ? test_svg_initial_size_document(kind) : used == 10u ? test_svg_css_geometry_document(kind) : used == 9u ? test_svg_geometry_math_document(kind) : used == 8u ? test_svg_dash_math_document(kind) : used == 7u ? test_svg_dimension_math_document(kind) : used == 6u ? test_svg_orientation_math_document(kind) : used == 5u ? test_svg_marker_math_document(kind) : used == 4u ? test_svg_gradient_math_document(kind) : used == 2u ? test_svg_frame_math_document(kind) : used ? test_svg_used_stroke_document(kind) : test_svg_length_document(kind); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),compressed != 0u,3u,used && compressed ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); }
        check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0x40c08080) : UINT32_C(0xffa040ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
            check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(cells[0].bearing_x,cells[1].bearing_x); check_equal(cells[0].bearing_y,cells[1].bearing_y); check_equal(cells[0].flags,cells[1].flags);
            for (unsigned y = 0u; y < cells[0].glyph_h; ++y) { const uint8_t *a = atlas.pixels+((size_t)(cells[0].glyph_y+y)*atlas.width+cells[0].glyph_x)*4u,*b = atlas.pixels+((size_t)(cells[1].glyph_y+y)*atlas.width+cells[1].glyph_x)*4u; check_equal(a,b,(size_t)cells[0].glyph_w*4u); }
        }
    }
    }
    static const struct { const char *body; cleartty_status status; } bad_css_geometry_nodes[] = {
        {"<rect style='width:calc(25% - 512px);height:128px'/>",CLEARTTY_INVALID_DATA},
        {"<circle style='cx:128px;cy:-704px;r:calc(25% - 512px)'/>",CLEARTTY_INVALID_DATA},
        {"<ellipse style='rx:64px;ry:calc(25% - 512px)'/>",CLEARTTY_INVALID_DATA},
        {"<svg style='width:calc(25% - 512px);height:128px'/>",CLEARTTY_INVALID_DATA},
        {"<use href='#s'/><symbol id='s' style='width:calc(1px/sign(50% - 512px))'><rect width='64' height='64'/></symbol>",CLEARTTY_INVALID_DATA},
        {"<rect style='width:calc(100%*1000000);height:128px'/>",CLEARTTY_CAPACITY_EXCEEDED},
        {"<rect style='x:calc(1px/sign(50% - 512px));width:128px;height:128px'/>",CLEARTTY_INVALID_DATA},
        {"<rect width='-1' style='width:128px;height:128px'/>",CLEARTTY_INVALID_DATA},
        {"<rect style='width:128px!important;width:calc(-1px)'/>",CLEARTTY_INVALID_DATA},
        {"<circle style='r:auto'/>",CLEARTTY_INVALID_DATA}
    };
    for (unsigned i = 0u; i < sizeof(bad_css_geometry_nodes)/sizeof(*bad_css_geometry_nodes); ++i) for (unsigned compressed = 0u; compressed < 2u; ++compressed) {
    it("rejects used CSS geometry domains negatives magnitude and superseded invalid declarations case=%u compressed=%u",i,compressed) {
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2'>{}</g>" TEST_SVG_END,bad_css_geometry_nodes[i].body); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),compressed != 0u,2u,0u); check_not_null(blob); check_equal(create(blob,&font),bad_css_geometry_nodes[i].status); check_null(font);
    }
    }
    for (unsigned i = 0u; i < 4u; ++i) {
    it("rejects root CSS size failures during parsing even when a later important declaration overrides them case=%u",i) {
        static const char *bad_sizes[] = {"0","calc(25% - 512px)","calc(1px/sign(50% - 512px))","calc(100%*1000000)"}; xml = tstr_format("<svg xmlns='http://www.w3.org/2000/svg' style='width:{};width:1024px!important'><rect id='glyph2' x='64' y='-768' width='128' height='128'/></svg>",bad_sizes[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),i == 3u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    it("does not evaluate a nonapplicable reference dependent CSS geometry property") {
        xml = tstr_dup(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -768H192V-640H64Z' style='width:calc(1px/sign(50% - 512px))'/>" TEST_SVG_END); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK);
    }
    static const struct { const char *node; cleartty_status status; } bad_geometry[] = {
        {"<rect width='calc(25% - 512px)' height='128'/>",CLEARTTY_INVALID_DATA},
        {"<rect width='calc(1px/sign(50% - 512px))' height='128'/>",CLEARTTY_INVALID_DATA},
        {"<circle r='calc(25% - 512px)'/>",CLEARTTY_INVALID_DATA},
        {"<ellipse rx='64' ry='calc(25% - 512px)'/>",CLEARTTY_INVALID_DATA},
        {"<line x1='calc(1px/sign(50% - 512px))' stroke='currentColor'/>",CLEARTTY_INVALID_DATA},
        {"<rect width='calc(100%*1000000)' height='128'/>",CLEARTTY_CAPACITY_EXCEEDED},
        {"<circle r='calc(exp(-1000*sign(25%))*1px)'/>",CLEARTTY_CAPACITY_EXCEEDED},
        {"<rect x='9999999' width='calc(25%)' height='64'/>",CLEARTTY_CAPACITY_EXCEEDED}
    };
    for (unsigned i = 0u; i < sizeof(bad_geometry)/sizeof(*bad_geometry); ++i) for (unsigned compressed = 0u; compressed < 2u; ++compressed) {
    it("rejects actual basic geometry domain sign and numeric failures without publishing a font case=%u compressed=%u",i,compressed) {
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2'>{}</g>" TEST_SVG_END,bad_geometry[i].node); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),compressed != 0u,2u,0u); check_not_null(blob); check_equal(create(blob,&font),bad_geometry[i].status); check_null(font);
    }
    }
    for (unsigned used = 0u; used < 2u; ++used) {
    it("retains the existing bounded rounded dash calibration rejection for cached and used paths used=%u",used) {
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='{}' y='-768' width='128' height='128' rx='16' fill='none' stroke='currentColor' stroke-width='16' pathLength='512' stroke-dasharray='64 32'/>" TEST_SVG_END,used ? "calc(6.25%)" : "64"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    }
    static const struct { const char *source; cleartty_status status; } bad_dash_values[] = {
        {"calc(25% - 512px)",CLEARTTY_INVALID_DATA},{"calc(64px/sign(50% - 512px))",CLEARTTY_INVALID_DATA},
        {"calc(sin(asin(2*sign(25%)))*1px)",CLEARTTY_INVALID_DATA},{"calc(log(sign(25% - 512px))*1px)",CLEARTTY_INVALID_DATA},
        {"calc(1deg)",CLEARTTY_INVALID_DATA},{"calc(100%*1000000)",CLEARTTY_CAPACITY_EXCEEDED},
        {"calc(exp(-1000*sign(25%))*1px)",CLEARTTY_CAPACITY_EXCEEDED}
    };
    for (unsigned i = 0u; i < sizeof(bad_dash_values)/sizeof(*bad_dash_values); ++i) for (unsigned offset = 0u; offset < (i ? 2u : 1u); ++offset) for (unsigned css = 0u; css < 2u; ++css) {
    it("fails actual used dash domains negative entries and limits without publishing a font case=%u offset=%u css=%u",i,offset,css) {
        const char *value = bad_dash_values[i].source;
        tstr declaration = css ? tstr_format("style='stroke-dasharray:{};stroke-dashoffset:{}'",offset ? "64 64" : value,offset ? value : "0") : tstr_format("stroke-dasharray='{}' stroke-dashoffset='{}'",offset ? "64 64" : value,offset ? value : "0"); check_not_null(declaration);
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -704H320' fill='none' stroke='currentColor' stroke-width='64' {}/>" TEST_SVG_END,declaration); tstr_free(declaration); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),bad_dash_values[i].status); check_null(font);
    }
    }
    for (unsigned offset = 0u; offset < 2u; ++offset) {
    it("does not evaluate unused dash domains when the used stroke width is zero offset=%u",offset) {
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -704H320' fill='none' stroke='currentColor' stroke-width='0' stroke-dasharray='{}' stroke-dashoffset='{}'/>" TEST_SVG_END,offset ? "64 64" : "calc(25% - 512px) 64",offset ? "calc(64px/sign(50% - 512px))" : "0"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)0u);
    }
    }
    static const struct { const char *node; cleartty_status status; } invalid_dimensions[] = {
        {"<rect width='calc(1px*1px)'/>",CLEARTTY_INVALID_DATA},{"<rect width='calc(1px*1deg)'/>",CLEARTTY_INVALID_DATA},
        {"<marker orient='calc(90deg*1px)'/>",CLEARTTY_INVALID_DATA},{"<linearGradient x2='calc(50%*1px)'/>",CLEARTTY_INVALID_DATA},
        {"<rect stroke-width='calc(50%*50%)'/>",CLEARTTY_INVALID_DATA},{"<rect style='mask-image:linear-gradient(calc(90deg*1px),white,transparent)'/>",CLEARTTY_INVALID_DATA},
        {"<rect width='calc((1000000px*1000000px*1000000px)/(1000000px*1000000px))'/>",CLEARTTY_CAPACITY_EXCEEDED},
        {"<rect width='calc((1e-200px*1e-200px)/1e-200px)'/>",CLEARTTY_CAPACITY_EXCEEDED}
    };
    for (unsigned i = 0u; i < sizeof(invalid_dimensions)/sizeof(*invalid_dimensions); ++i) for (unsigned hidden = 0u; hidden < 2u; ++hidden) {
    it("rejects irreducible or numerically invalid dimensional products even on unused definitions case=%u hidden=%u",i,hidden) {
        xml = tstr_format(TEST_SVG_BEGIN TEST_SVG_RECT "{}{}{}" TEST_SVG_END,hidden ? "<defs>" : "",invalid_dimensions[i].node,hidden ? "</defs>" : ""); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),invalid_dimensions[i].status); check_null(font);
    }
    }
    static const struct { const char *text; cleartty_status status; } invalid_orientations[] = {
        {"calc(90 + 1deg)",CLEARTTY_INVALID_DATA},{"calc(1px)",CLEARTTY_INVALID_DATA},{"calc(0%)",CLEARTTY_INVALID_DATA},
        {"calc(90/0)",CLEARTTY_INVALID_DATA},{"calc(sqrt(-1))",CLEARTTY_INVALID_DATA},{"tan(90deg)",CLEARTTY_INVALID_DATA},
        {"calc(log(0))",CLEARTTY_INVALID_DATA},{"atan2(25%,1px)",CLEARTTY_INVALID_DATA},{"calc(45+45)",CLEARTTY_INVALID_DATA},
        {"calc(1deg*1deg)",CLEARTTY_INVALID_DATA},{"calc(var(--orient))",CLEARTTY_INVALID_DATA},{"calc(90)junk",CLEARTTY_INVALID_DATA},
        {"calc(1000000*1000000*1000000)",CLEARTTY_CAPACITY_EXCEEDED},{"calc(1e-300deg*1e-22)",CLEARTTY_CAPACITY_EXCEEDED},
        {"calc(exp(-1000))",CLEARTTY_CAPACITY_EXCEEDED},{"calc(1deg/1e-300)",CLEARTTY_CAPACITY_EXCEEDED}
    };
    for (unsigned i = 0u; i < sizeof(invalid_orientations)/sizeof(*invalid_orientations); ++i) for (unsigned unused = 0u; unused < 2u; ++unused) {
    it("rejects malformed or out-of-range orientation math even on unused empty marker definitions case=%u unused=%u",i,unused) {
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -768H192' fill='none' {}/><marker id='m' markerUnits='userSpaceOnUse' markerWidth='{}' markerHeight='128' orient='{}'><rect width='128' height='128'/></marker>" TEST_SVG_END,unused ? "" : "marker-start='url(#m)'",unused ? "0" : "128",invalid_orientations[i].text); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),invalid_orientations[i].status); check_null(font);
    }
    }
    for (unsigned axis = 0u; axis < 4u; ++axis) for (unsigned error = 0u; error < 6u; ++error) {
    it("rejects used marker length errors without publishing partial fonts axis=%u error=%u",axis,error) {
        static const char *attributes[] = {"markerWidth","markerHeight","refX","refY"},*bad[] = {"calc(64px/sign(50% - 512px))","calc(sin(asin(2*sign(25%)))*1px)","calc(log(sign(25% - 512px))*1px)","calc(100%*1000000)","calc(exp(-1000*sign(25%))*1px)","calc(1deg)"};
        const char *other = axis == 0u ? "markerHeight='1024'" : axis == 1u ? "markerWidth='1024'" : "markerWidth='1024' markerHeight='1024'";
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -768H192' fill='none' marker-start='url(#m)'/><marker id='m' markerUnits='userSpaceOnUse' {} {}='{}'><rect width='128' height='128'/></marker>" TEST_SVG_END,other,attributes[axis],bad[error]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),error >= 3u && error < 5u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned axis = 0u; axis < 2u; ++axis) for (unsigned negative = 0u; negative < 2u; ++negative) for (unsigned stroke_units = 0u; stroke_units < 2u; ++stroke_units) {
    it("treats computed zero marker sizes as empty and negative sizes as errors in either unit system axis=%u negative=%u stroke_units=%u",axis,negative,stroke_units) {
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -768H192' fill='none' stroke-width='64' marker-start='url(#m)'/><marker id='m' markerUnits='{}' {}='{}'><rect width='128' height='128'/></marker>" TEST_SVG_END,stroke_units ? "strokeWidth" : "userSpaceOnUse",axis ? "markerHeight" : "markerWidth",negative ? "calc(25% - 512px)" : "calc(25% - 256px)"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),negative ? CLEARTTY_INVALID_DATA : CLEARTTY_OK); if (negative) check_null(font); else { check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)0u); }
    }
    }
    for (unsigned computed = 0u; computed < 2u; ++computed) for (unsigned axis = 0u; axis < 2u; ++axis) {
    it("keeps zero-stroke markers empty without evaluating otherwise invalid used reference expressions computed=%u axis=%u",computed,axis) {
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -768H192' fill='none' stroke-width='{}' marker-start='url(#m)'/><marker id='m' {}='calc(1px/sign(50% - 1.5px))'><rect width='3' height='3'/></marker>" TEST_SVG_END,computed ? "calc(25% - 256px)" : "0",axis ? "refY" : "refX"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)0u);
    }
    }
    static const struct { const char *text; cleartty_status status; } invalid_gradient_values[] = {
        {"calc(64px/sign(50% - 512px))",CLEARTTY_INVALID_DATA},{"calc(sin(asin(2*sign(25%)))*1px)",CLEARTTY_INVALID_DATA},
        {"calc(log(sign(25% - 512px))*1px)",CLEARTTY_INVALID_DATA},{"calc(100%*1000000)",CLEARTTY_CAPACITY_EXCEEDED},
        {"calc(exp(-1000*sign(25%))*1px)",CLEARTTY_CAPACITY_EXCEEDED},{"calc(1deg)",CLEARTTY_INVALID_DATA}
    };
    for (unsigned radial = 0u; radial < 2u; ++radial) for (unsigned i = 0u; i < sizeof(invalid_gradient_values)/sizeof(*invalid_gradient_values); ++i) {
    it("rejects actual used gradient failures without publishing a font radial=%u case=%u",radial,i) {
        const char *tag = radial ? "radialGradient" : "linearGradient"; xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><{} id='p' gradientUnits='userSpaceOnUse' {}='{}'>" TEST_SVG_LINEAR_FIXED "</{}>" TEST_SVG_END,tag,radial ? "r" : "x2",invalid_gradient_values[i].text,tag); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),invalid_gradient_values[i].status); check_null(font);
    }
    }
    for (unsigned radius = 0u; radius < 2u; ++radius) for (unsigned object = 0u; object < 2u; ++object) {
    it("rejects negative computed radial radii in both coordinate systems radius=%u object=%u",radius,object) {
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><radialGradient id='p' gradientUnits='{}' {}='{}'>" TEST_SVG_LINEAR_FIXED "</radialGradient>" TEST_SVG_END,object ? "objectBoundingBox" : "userSpaceOnUse",radius ? "fr" : "r",object ? "calc(25% - .5px)" : "calc(25% - 512px)"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    static const struct { const char *source; cleartty_status status; } invalid_root_sizes[] = {
        {"0%",CLEARTTY_INVALID_DATA},{"calc(50% - 512px)",CLEARTTY_INVALID_DATA},{"calc(25% - 512px)",CLEARTTY_INVALID_DATA},
        {"calc(64px/sign(50% - 512px))",CLEARTTY_INVALID_DATA},{"calc(sin(asin(2*sign(25%)))*1px)",CLEARTTY_INVALID_DATA},
        {"calc(sqrt(sign(25% - 512px))*1px)",CLEARTTY_INVALID_DATA},{"calc(pow(-2,.5*sign(25%))*1px)",CLEARTTY_INVALID_DATA},
        {"calc(log(sign(25% - 512px))*1px)",CLEARTTY_INVALID_DATA},{"calc(exp(-1000*sign(25%))*1px)",CLEARTTY_CAPACITY_EXCEEDED},
        {"calc(100%*1000000)",CLEARTTY_CAPACITY_EXCEEDED},{"calc(100%*10000000*10000000)",CLEARTTY_CAPACITY_EXCEEDED},
        {"calc(1deg)",CLEARTTY_INVALID_DATA},{"pi",CLEARTTY_INVALID_DATA},{"calc(1px +1px)",CLEARTTY_INVALID_DATA}
    };
    for (unsigned i = 0u; i < sizeof(invalid_root_sizes)/sizeof(*invalid_root_sizes); ++i) for (unsigned axis = 0u; axis < 2u; ++axis) {
    it("rejects actual outer SVG percentage size failures on either axis without publishing a font case=%u axis=%u",i,axis) {
        xml = tstr_format("<svg xmlns='http://www.w3.org/2000/svg' width='{}' height='{}'><rect id='glyph2' x='64' y='-768' width='128' height='128'/></svg>",axis ? "100%" : invalid_root_sizes[i].source,axis ? invalid_root_sizes[i].source : "100%"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),invalid_root_sizes[i].status); check_null(font);
    }
    }
    for (unsigned kind = 0u; kind < 6u; ++kind) for (unsigned error = 0u; error < 6u; ++error) {
    it("rejects used frame width failures without publishing nested use symbol image or mask fonts kind=%u error=%u",kind,error) {
        static const char *bad[] = {"calc(25% - 512px)","calc(64px/sign(50% - 512px))","calc(sin(asin(2*sign(25%)))*1px)","calc(log(sign(25% - 512px))*1px)","calc(100%*10000000*10000000)","calc(exp(-1000*sign(25%))*1px)"};
        xml = test_svg_frame_width_document(kind,bad[error]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),error < 4u ? CLEARTTY_INVALID_DATA : CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    }
    for (unsigned kind = 0u; kind < 6u; ++kind) {
    it("constructs computed zero frame sizes without drawable glyph cells kind=%u",kind) {
        xml = test_svg_frame_width_document(kind,kind == 5u ? "calc(25% - .25px)" : "calc(25% - 256px)"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)0u);
    }
    }
    static const struct { const char *source; cleartty_status status; } bad_used_widths[] = {
        {"calc(25% - 512px)",CLEARTTY_INVALID_DATA},{"calc(64px/sign(50% - 512px))",CLEARTTY_INVALID_DATA},
        {"calc(sin(asin(2*sign(25%)))*1px)",CLEARTTY_INVALID_DATA},{"calc(sqrt(sign(25% - 512px))*1px)",CLEARTTY_INVALID_DATA},
        {"calc(pow(-2,.5*sign(25%))*1px)",CLEARTTY_INVALID_DATA},{"calc(log(sign(25% - 512px))*1px)",CLEARTTY_INVALID_DATA},
        {"calc(100%*1000000)",CLEARTTY_CAPACITY_EXCEEDED},{"calc(exp(-1000*abs(sign(25%)))*1px)",CLEARTTY_CAPACITY_EXCEEDED}
    };
    for (unsigned i = 0u; i < sizeof(bad_used_widths)/sizeof(*bad_used_widths); ++i) for (unsigned css = 0u; css < 2u; ++css) {
    it("rejects actual used stroke errors in attribute and inline declarations without publishing a font case=%u css=%u",i,css) {
        xml = css ? tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -704H192' fill='none' stroke='currentColor' stroke-width='64' style='stroke-width:{}'/>" TEST_SVG_END,bad_used_widths[i].source) : tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -704H192' fill='none' stroke='currentColor' stroke-width='{}'/>" TEST_SVG_END,bad_used_widths[i].source); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),bad_used_widths[i].status); check_null(font);
    }
    }
    for (unsigned i = 0u; i < 3u; ++i) for (unsigned marker = 0u; marker < 2u; ++marker) {
    it("constructs used zero-width strokes and strokeWidth markers without drawable cells case=%u marker=%u",i,marker) {
        static const char *zero[] = {"calc(12.5% - 128px)","calc(sign(50% - 512px)*64)","mod(6.25%,64px)"};
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -704H192' fill='none' stroke='currentColor' stroke-width='{}' {}/><defs><marker id='zero' markerWidth='1' markerHeight='1'><rect width='1' height='1'/></marker></defs>" TEST_SVG_END,zero[i],marker ? "marker-start='url(#zero)'" : ""); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)0u);
    }
    }
    static const char *invalid_length_nodes[] = {
        "<rect width='calc(1px + 1)'/>","<rect width='calc(1deg)'/>","<rect width='calc(-1px)'/>","<circle r='calc(-1px)'/>","<ellipse rx='calc(-1px)'/>",
        "<rect width='calc(0% + 1deg)'/>","<rect width='calc(50% - 50% + 1deg)'/>","<rect stroke-width='calc(-1px)'/>","<rect stroke-width='calc(tan(90deg)*1px)'/>",
        "<rect stroke-dasharray='min(1px,2px),'/>","<rect stroke-dasharray=',min(1px,2px)'/>","<rect stroke-dasharray='1px,,min(1px,2px)'/>",
        "<rect stroke-dasharray='min(1px,2px)3px'/>","<rect stroke-dasharray='min(1px,2px) calc(-1px)'/>","<rect stroke-dasharray='min(1px,2px' />",
        "<rect stroke-dasharray='calc(6.25% + 1deg)'/>","<rect stroke-dashoffset='calc(6.25% + 1deg)'/>",
        "<svg width='calc(-1px)'/>","<use href='#glyph2' x='calc(1deg)'/>","<linearGradient x1='calc(50% + 1deg)'/>","<radialGradient r='calc(-1px)'/>",
        "<marker markerWidth='calc(-1px)'/>","<marker refX='calc(0% + 1deg)'/>","<mask width='calc(-1px)'/>","<rect width='calc(sqrt(-1)*1px)'/>",
        "<rect stroke-width='calc(1px/0)' style='stroke-width:64'/>","<g style='stroke-dasharray:min(1px,2px),'/>","<rect width='pi'/>",
        "<rect width='calc(1.px)'/>"
    };
    for (unsigned i = 0u; i < sizeof(invalid_length_nodes)/sizeof(*invalid_length_nodes); ++i) for (unsigned hidden = 0u; hidden < 2u; ++hidden) {
    it("rejects invalid SVG length mathematics even on unused or superseded declarations case=%u hidden=%u",i,hidden) {
        xml = tstr_format(TEST_SVG_BEGIN TEST_SVG_RECT "{}{}{}" TEST_SVG_END,hidden ? "<defs>" : "",invalid_length_nodes[i],hidden ? "</defs>" : "");
        check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned zero = 0u; zero < 2u; ++zero) {
    it("retains strictly positive outer viewport dimensions after length math zero=%u",zero) {
        xml = tstr_format("<svg xmlns='http://www.w3.org/2000/svg' width='{}' height='128'><rect id='glyph2'/></svg>",zero ? "calc(0px)" : "calc(-1px)"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned excess = 0u; excess < 2u; ++excess) {
    it("admits64 full math dash components and rejects the65th without publishing a font excess=%u",excess) {
        xml = tstr_dup(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -736H320' fill='none' stroke='currentColor' stroke-width='64' stroke-dasharray='"); check_not_null(xml);
        for (unsigned i = 0u; i < 64u+excess; ++i) { xml = tstr_cat(xml,i ? ",min(4pc,64px)" : "min(4pc,64px)"); check_not_null(xml); } xml = tstr_cat(xml,"'/>" TEST_SVG_END); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    for (unsigned kind = 0; kind < TEST_SVG_CLIP_CASES; ++kind) for (unsigned transform = 0; transform < 3u; ++transform) for (unsigned paint = 0; paint < 3u; ++paint) for (unsigned masked = 0; masked < 2u; ++masked) {
    it("unions clip silhouettes before AA with nested clips/units/paints/cache kind=%u transform=%u paint=%u masked=%u",kind,transform,paint,masked) {
        xml = test_svg_union_document(kind,transform,paint,masked != 0u,false); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3u,masked ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK);
        uint8_t saved[8192]; size_t saved_bytes = 0u;
        for (unsigned stage = 0; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0x40c08080) : UINT32_C(0xffa040ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; const cleartty_paint_instruction *ops; uint32_t total; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK);
            check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(cells[0].bearing_x,cells[1].bearing_x); check_equal(cells[0].bearing_y,cells[1].bearing_y);
            unsigned layers[2]; for (unsigned i = 0; i < 2u; ++i) layers[i] = (cells[i].flags&CLEARTTY_CELL_PAINT_GRAPH) == CLEARTTY_CELL_PAINT_GRAPH ? ops[cells[i].padding[0]+((unsigned)cells[i].padding[1]<<8u)].b : cells[i].flags&CLEARTTY_CELL_LAYERED_COLOR ? (cells[i].flags&CLEARTTY_CELL_LAYER_COUNT_MASK)+1u : 1u; check_equal(layers[0],layers[1]);
            size_t bytes = (size_t)cells[0].glyph_w*4u; check_less_equal(bytes*cells[0].glyph_h*layers[0],sizeof(saved)); size_t at = 0u;
            for (unsigned y = 0; y < cells[0].glyph_h*layers[0]; ++y) {
                const uint8_t *a = atlas.pixels+((size_t)(cells[0].glyph_y+y)*atlas.width+cells[0].glyph_x)*4u,*b = atlas.pixels+((size_t)(cells[1].glyph_y+y)*atlas.width+cells[1].glyph_x)*4u;
                /* Fractional nested holes/tiny curves use the authored region
                 * oracle; coarse FT AA differs by up to33 bytes there. Ordinary
                 * line cases still compare the independent single-clip path. */
                for (size_t i = 0; i < bytes; ++i) check_within((double)a[i],(double)b[i],kind >= 10u && kind <= 11u ? 2. : 1.);
                if (stage) check_equal(a,saved+at,bytes); else memcpy(saved+at,a,bytes); at += bytes;
            }
            if (stage) check_equal(at,saved_bytes); else saved_bytes = at;
        }
    }
    }
    for (unsigned kind = 0; kind < 3u; ++kind) {
    it("keeps analytic fractional clip area after geometric AND/OR and group opacity kind=%u",kind) {
        xml = test_svg_union_document(kind == 0u ? 0u : kind == 1u ? 1u : 12u,0u,0u,false,false); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,c,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(c[0].bearing_x,(int16_t)1); check_equal(c[0].bearing_y,(int16_t)0); check_equal(c[0].glyph_w,1u); check_equal(c[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t top[] = {96u,0u,0u,96u},bottom[] = {32u,0u,0u,32u}; check_equal(atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u,top,4u); check_equal(atlas.pixels+((size_t)(c[0].glyph_y+1u)*atlas.width+c[0].glyph_x)*4u,kind ? top : bottom,4u);
    }
    }
    for (unsigned kind = 0; kind < 3u; ++kind) {
    it("integrates fractional holes and quadratic union against exact authored pixel areas kind=%u",kind) {
        xml = test_svg_union_document(kind == 0u ? 4u : kind == 1u ? 10u : 11u,0u,0u,false,false); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,c,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        if (!kind) { check_equal(c[0].glyph_w,4u); check_equal(c[0].glyph_h,4u); const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+1u)*atlas.width+c[0].glyph_x+1u)*4u; check_equal(p[3],(uint8_t)128u); }
        else { check_equal(c[0].glyph_w,kind == 1u ? 3u : 2u); check_equal(c[0].glyph_h,1u); check_equal(c[0].bearing_y,(int16_t)1); for (unsigned x = 0; x < c[0].glyph_w; ++x) { const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x+x)*4u; check_within((double)p[3],kind == 1u && x == 1u ? 234. : 170.,1.); } }
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) for (unsigned unused = 0; unused < 2u; ++unused) {
    it("bounds direct clip silhouettes and validates unused sibling lists excess=%u unused=%u",excess,unused) {
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " CONTEXT_RECT " {}/><defs><clipPath id='c'>",unused ? "" : "clip-path='url(#c)'"); check_not_null(xml);
        for (unsigned i = 0; i < 64u+excess; ++i) { xml = tstr_cat(xml,"<rect " CONTEXT_RECT "/>"); check_not_null(xml); } xml = tstr_cat(xml,"</clipPath></defs>" TEST_SVG_END); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds aggregate winding leaves across a definition intersection excess=%u",excess) {
        xml = tstr_dup(TEST_SVG_BEGIN "<rect id='glyph2' " CONTEXT_RECT " clip-path='url(#c)'/><clipPath id='c' clip-path='url(#n)'>"); check_not_null(xml); for (unsigned i = 0; i < 63u+excess; ++i) { xml = tstr_cat(xml,"<rect " CONTEXT_RECT "/>"); check_not_null(xml); } xml = tstr_cat(xml,"</clipPath><clipPath id='n'><rect " CONTEXT_RECT "/></clipPath>" TEST_SVG_END); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    for (unsigned invalid = 0; invalid < 2u; ++invalid) {
    it("validates hidden multi-clip geometry and unclipped source bounds invalid=%u",invalid) {
        xml = invalid ? tstr_dup(TEST_SVG_BEGIN "<rect id='glyph2' width='65536' height='128' clip-path='url(#c)'/><clipPath id='c'><rect width='1' height='1'/><rect width='1' height='1'/></clipPath>" TEST_SVG_END) : tstr_dup(TEST_SVG_BEGIN "<rect id='glyph2' " CONTEXT_RECT " clip-path='url(#c)'/><clipPath id='c' clip-path='url(#n)'><rect width='0' height='1'/><rect width='1' height='0'/></clipPath><clipPath id='n'><rect x='1000000000' width='128' height='128'/></clipPath>" TEST_SVG_END); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    }
    for (unsigned empty = 0; empty < 2u; ++empty) {
    it("distinguishes an empty multi-clip from no effect on zero object bounds empty=%u",empty) {
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='{}' fill='none' stroke='red' stroke-width='128' clip-path='url(#c)'/><clipPath id='c' clipPathUnits='objectBoundingBox'><rect width='0' height='1'/><rect width='1' height='0'/></clipPath>" TEST_SVG_END,empty ? "M64 -768H192V-640" : "M64 -768V-640"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,c,8u,&count),CLEARTTY_OK); check_equal(count,empty ? (size_t)0u : (size_t)1u);
    }
    }
    for (unsigned format = 0; format < 3u; ++format) for (unsigned percent = 0; percent < 2u; ++percent) for (unsigned reference = 0; reference < 2u; ++reference) {
    it("bakes inline PNG/baseline/progressive JPEG from base64/percent data URIs and local use format=%u percent=%u reference=%u",format,percent,reference) {
        raster_source = format ? test_raster_jpeg(format-1u) : tstr_new_len(test_raster_png,sizeof(test_raster_png)); check_not_null(raster_source); uri = test_raster_uri(tstr_to_v(raster_source),format != 0u,percent != 0u); check_not_null(uri);
        xml = reference ? tstr_format(TEST_SVG_BEGIN "<use id='glyph2' href='#p' x='64' y='-768' width='0' height='0'/><defs><image id='p' width='128' height='128' href='{}' fill='none' stroke='red' stroke-width='100'/></defs>" TEST_SVG_END,uri) : tstr_format(TEST_SVG_BEGIN "<image id='glyph2' " CONTEXT_RECT " href='{}' fill='none' stroke='red' stroke-width='100'/>" TEST_SVG_END,uri); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),percent != 0u,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK);
        for (unsigned stage = 0; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0x00ff0080) : UINT32_C(0xff00ffff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x00ffffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u); check_equal(c[0].bearing_x,(int16_t)1); check_equal(c[0].bearing_y,(int16_t)0); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
            const uint8_t expected[] = {255,0,0,255,0,128,0,128,0,0,255,255,0,0,0,0},gray[] = {128,128,128,255,128,128,128,255}; for (unsigned y = 0; y < 2u; ++y) check_equal(atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u,format ? gray : expected+y*8u,8u);
        }
    }
    }
    static const char *bad_uris[] = {"","file:///blocked.png","https://example.invalid/a.png","#local","data:image/svg+xml;base64,AAAA","data:image/gif;base64,AAAA","data:image/png;base64,","data:image/png;base64,A===","data:image/png;base64,AB==","data:image/png;base64,AAA","data:image/png;base64,AA$=","data:image/png,%GG","data:image/png,%0","data:image/png;unknown,AAAA"};
    for (unsigned i = 0; i < sizeof(bad_uris)/sizeof(*bad_uris); ++i) for (unsigned unused = 0; unused < 2u; ++unused) {
    it("rejects invalid image sources even when unused or zero geometry case=%u unused=%u",i,unused) {
        xml = unused ? tstr_format(TEST_SVG_BEGIN TEST_SVG_RECT "<defs><image width='0' height='0' href='{}'/></defs>" TEST_SVG_END,bad_uris[i]) : tstr_format(TEST_SVG_BEGIN "<image id='glyph2' " CONTEXT_RECT " href='{}'/>" TEST_SVG_END,bad_uris[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned quality = 0; quality < 4u; ++quality) {
    it("uses inherited/explicit sampling policy and premultiplied interpolation without transparent-red fringes quality=%u",quality) {
        uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); check_not_null(uri);
        const char *policy[] = {"optimizeQuality","optimizeSpeed","auto","inherit"}; xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' image-rendering='optimizeSpeed'><image x='64' y='-768' width='256' height='256' href='{}' style='image-rendering:{}'/></g>" TEST_SVG_END,uri,policy[quality]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,4u); check_equal(c[0].glyph_h,4u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t smooth[] = {255,0,0,255,191,32,0,223,64,96,0,160,0,128,0,128,191,0,64,255,143,24,48,215,48,72,16,136,0,96,0,96,64,0,191,255,48,8,143,199,16,24,48,88,0,32,0,32,0,0,255,255,0,0,191,191,0,0,64,64,0,0,0,0},native[] = {255,0,0,255,0,128,0,128,0,0,255,255,0,0,0,0};
        for (unsigned y = 0; y < 4u; ++y) for (unsigned x = 0; x < 4u; ++x) check_equal(atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x+x)*4u,quality&1u ? native+((y/2u)*2u+x/2u)*4u : smooth+(y*4u+x)*4u,4u);
    }
    }
    static const struct { const char *attributes,*defs; unsigned width,height; int left,top; uint8_t pixels[16]; } raster_geometry[] = {
        {"x='0' y='0' transform='matrix(0 1 -1 0 192 -768)' width='128' height='128'","",2,2,1,0,{0,0,255,255,255,0,0,255,0,0,0,0,0,128,0,128}},
        {"x='0' y='0' transform='matrix(-1 0 0 1 192 -768)' width='128' height='128'","",2,2,1,0,{0,128,0,128,255,0,0,255,0,0,0,0,0,0,255,255}},
        {CONTEXT_RECT " opacity='.5'","",2,2,1,0,{128,0,0,128,0,64,0,64,0,0,128,128,0,0,0,0}},
        {CONTEXT_RECT " clip-path='url(#c)'","<clipPath id='c'><rect x='64' y='-768' width='64' height='128'/></clipPath>",1,2,1,0,{255,0,0,255,0,0,255,255}},
        {CONTEXT_RECT " clip-path='url(#c)'","<clipPath id='c' clipPathUnits='objectBoundingBox'><rect width='.5' height='1'/></clipPath>",1,2,1,0,{255,0,0,255,0,0,255,255}},
        {"x='64' y='-768' width='256' height='128' preserveAspectRatio='xMinYMin meet'","",2,2,1,0,{255,0,0,255,0,128,0,128,0,0,255,255,0,0,0,0}},
        {"x='64' y='-768' width='256' height='128' preserveAspectRatio='xMidYMid meet'","",2,2,2,0,{255,0,0,255,0,128,0,128,0,0,255,255,0,0,0,0}},
        {"x='64' y='-768' width='256' height='128' preserveAspectRatio='xMaxYMax meet'","",2,2,3,0,{255,0,0,255,0,128,0,128,0,0,255,255,0,0,0,0}},
        {"x='6.25%' y='-75%' width='12.5%' height='12.5%'","",2,2,1,0,{255,0,0,255,0,128,0,128,0,0,255,255,0,0,0,0}}
    };
    for (unsigned i = 0; i < sizeof(raster_geometry)/sizeof(*raster_geometry); ++i) {
    it("maps image transforms/opacity/user and object clips/aspect/percentage geometry case=%u",i) {
        uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); check_not_null(uri); xml = tstr_format(TEST_SVG_BEGIN "<image id='glyph2' {} href='{}'/>{}" TEST_SVG_END,raster_geometry[i].attributes,uri,raster_geometry[i].defs); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,raster_geometry[i].width); check_equal(c[0].glyph_h,raster_geometry[i].height); check_equal(c[0].bearing_x,(int16_t)raster_geometry[i].left); check_equal(c[0].bearing_y,(int16_t)raster_geometry[i].top); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        for (unsigned y = 0; y < c[0].glyph_h; ++y) check_equal(atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u,raster_geometry[i].pixels+(size_t)y*c[0].glyph_w*4u,(size_t)c[0].glyph_w*4u);
    }
    }
    for (unsigned kind = 0; kind < 4u; ++kind) for (unsigned reference = 0; reference < 2u; ++reference) {
    it("composites image and dynamic foreground planes with viewport/reference scopes kind=%u reference=%u",kind,reference) {
        xml = test_svg_raster_document(kind,reference != 0u); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t native[] = {255,0,0,255,0,128,0,128,0,0,255,255,0,0,0,0},mixed[] = {96,0,0,96,0,80,0,80,0,0,96,96,0,0,0,64},gray[] = {128,128,128,255,128,128,128,255},fraction[] = {85,85,85,85,153,153,153,153,85,85,85,85,255,255,255,255};
        for (unsigned y = 0; y < 2u; ++y) { const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u; check_equal(p,kind == 2u ? gray : (kind == 3u ? mixed : native)+y*8u,8u); if (kind == 3u) { check_equal(c[0].flags&CLEARTTY_CELL_PAINT_GRAPH,CLEARTTY_CELL_PAINT_GRAPH); check_equal(p+(size_t)c[0].glyph_h*atlas.width*4u,fraction+y*8u,8u); } }
    }
    }
    for (unsigned separate = 0; separate < 2u; ++separate) {
    it("copies image pixels into immutable atlas before replacing cached source document separate=%u",separate) {
        uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); check_not_null(uri); xml = tstr_format(TEST_SVG_BEGIN "<image id='glyph2' " CONTEXT_RECT " href='{}'/><image id='glyph3' x='256' y='-768' width='128' height='128' href='{}'/>" TEST_SVG_END,uri,uri); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3u,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); const uint8_t expected[] = {255,0,0,255,0,128,0,128,0,0,255,255,0,0,0,0};
        for (unsigned i = 0; i < 2u; ++i) for (unsigned y = 0; y < 2u; ++y) check_equal(atlas.pixels+((size_t)(c[i].glyph_y+y)*atlas.width+c[i].glyph_x)*4u,expected+y*8u,8u);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds aggregate source-pixel decode work across a valid image document excess=%u",excess) {
        raster_source = test_raster_black_png(); check_not_null(raster_source); uri = test_raster_uri(tstr_to_v(raster_source),false,false); check_not_null(uri); xml = tstr_dup(TEST_SVG_BEGIN "<g id='glyph2'>"); check_not_null(xml);
        for (unsigned i = 0; i < 15u+excess; ++i) { xml = tstr_append_format(xml,"<image " CONTEXT_RECT " href='{}'/>",uri); check_not_null(xml); } xml = tstr_cat(xml,"</g>" TEST_SVG_END); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    static const char *bad_image_attributes[] = {"width='auto auto'", "height='inherit auto'", "width='-1'", "height='calc(-1px)'", "width='-1' height='128'", "width='128' height='-1%'", "width='128' height='128' viewBox='0 0 2 2'", "width='128' height='128' image-rendering='pixelated'"};
    for (unsigned i = 0; i < sizeof(bad_image_attributes)/sizeof(*bad_image_attributes); ++i) {
    it("rejects malformed or unsupported image geometry/style declarations case=%u",i) {
        uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); check_not_null(uri); xml = tstr_format(TEST_SVG_BEGIN "<image id='glyph2' {} href='{}'/>" TEST_SVG_END,bad_image_attributes[i],uri); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned selection = 0; selection < 3u; ++selection) {
    it("selects image href before legacy xlink with no alternate source recovery selection=%u",selection) {
        uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); check_not_null(uri);
        const char *preferred = selection == 0u ? "https://example.invalid/bad" : uri,*legacy = selection == 2u ? "file:///blocked.png" : uri;
        xml = tstr_format("<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink'><image id='glyph2' " CONTEXT_RECT " href='{}' xlink:href='{}'/></svg>",preferred,legacy); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),selection ? CLEARTTY_OK : CLEARTTY_INVALID_DATA); if (!selection) check_null(font);
    }
    }
    for (unsigned mode = 0; mode < 3u; ++mode) {
    it("handles nonuniform image scaling and slice overflow through premultiplied samples mode=%u",mode) {
        uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); check_not_null(uri); xml = tstr_format(TEST_SVG_BEGIN "<image id='glyph2' x='64' y='-768' width='256' height='128' preserveAspectRatio='{}' overflow='{}' href='{}'/>" TEST_SVG_END,mode ? "xMidYMid slice" : "none",mode == 2u ? "visible" : "hidden",uri); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,4u); check_equal(c[0].glyph_h,mode == 2u ? 4u : 2u); check_equal(c[0].bearing_y,(int16_t)(mode == 2u ? -1 : 0)); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t smooth[] = {255,0,0,255,191,32,0,223,64,96,0,160,0,128,0,128,191,0,64,255,143,24,48,215,48,72,16,136,0,96,0,96,64,0,191,255,48,8,143,199,16,24,48,88,0,32,0,32,0,0,255,255,0,0,191,191,0,0,64,64,0,0,0,0};
        for (unsigned y = 0; y < c[0].glyph_h; ++y) { unsigned row = mode == 0u ? y*3u : mode == 1u ? y+1u : y; check_equal(atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u,smooth+row*16u,16u); }
    }
    }
    for (unsigned zero = 0; zero < 2u; ++zero) {
    it("disables zero image geometry without using backing outlines zero-axis=%u",zero) {
        uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); check_not_null(uri); xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2'><image width='{}' height='{}' href='{}'/><rect " CONTEXT_RECT " fill='red'/></g>" TEST_SVG_END,zero ? 128u : 0u,zero ? 0u : 128u,uri); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); const uint8_t red[] = {255,0,0,255}; check_equal(atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u,red,4u);
    }
    }
    it("accepts legacy-only xlink with XML-normalized wrapped base64 data") {
        uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); check_not_null(uri); const char *payload = strchr(uri,',')+1;
        xml = tstr_format("<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink'><image id='glyph2' " CONTEXT_RECT " xlink:href='data:image/png;base64, \n{}\t '/></svg>",payload); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK);
    }
    for (unsigned unused = 0; unused < 2u; ++unused) {
    it("propagates corrupt image CRC to atomic candidate failure even for unused content unused=%u",unused) {
        raster_source = tstr_new_len(test_raster_png,sizeof(test_raster_png)); check_not_null(raster_source); raster_source[29] ^= 1; uri = test_raster_uri(tstr_to_v(raster_source),false,false); check_not_null(uri);
        xml = unused ? tstr_format(TEST_SVG_BEGIN TEST_SVG_RECT "<defs><image width='0' height='0' href='{}'/></defs>" TEST_SVG_END,uri) : tstr_format(TEST_SVG_BEGIN "<image id='glyph2' " CONTEXT_RECT " href='{}'/>" TEST_SVG_END,uri); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    static const struct { const char *body; unsigned width,height; int left,top; uint8_t alpha; } frames[] = {
        {"<use id='glyph2' href='#s' x='64' y='-768' width='128' height='128' fill='red'/><symbol id='s' viewBox='0 0 128 128'><rect width='128' height='128'/></symbol>",2,2,1,0,255},
        {"<svg id='glyph2' x='64' y='-768' width='128' height='128' viewBox='0 0 128 128' fill='red'><rect width='128' height='128'/></svg>",2,2,1,0,255},
        {"<use id='glyph2' href='#s' x='64' y='-768' width='128' height='128' fill='red'/><defs><svg id='s' width='64' height='512' viewBox='0 0 128 128'><rect width='128' height='128'/></svg></defs>",2,2,1,0,255},
        {"<use id='glyph2' href='#s' x='6.25%' y='-75%' width='12.5%' height='12.5%' fill='red'/><symbol id='s' viewBox='0 0 128 128'><rect width='128' height='128'/></symbol>",2,2,1,0,255},
        {"<svg id='glyph2' x='6.25%' y='-75%' width='12.5%' height='12.5%' viewBox='0 0 128 128' fill='red'><rect width='128' height='128'/></svg>",2,2,1,0,255},
        {"<use id='glyph2' href='#s' x='64' y='-768' fill='red'/><symbol id='s' viewBox='0 0 128 128'><rect width='128' height='128'/></symbol>",16,16,1,0,255},
        {"<use id='glyph2' href='#s' x='64' y='-768' fill='red'/><defs><svg id='s' viewBox='0 0 128 128'><rect width='128' height='128'/></svg></defs>",16,16,1,0,255},
        {"<use id='glyph2' href='#s' width='0' height='0' fill='red'/><defs><rect id='s' " CONTEXT_RECT "/></defs>",2,2,1,0,255},
        {"<symbol id='glyph2' overflow='visible' fill='red'><rect " CONTEXT_RECT "/></symbol>",2,2,1,0,255},
        {"<svg id='glyph2' x='64' y='-768' width='128' height='128' viewBox='0 0 64 64' fill='red'><svg width='50%' height='50%' viewBox='0 0 128 128'><rect width='128' height='128'/></svg></svg>",1,1,1,0,255},
        {"<svg id='glyph2' x='64' y='-768' width='128' height='128' fill='red'><rect x='-64' width='256' height='128'/></svg>",2,2,1,0,255},
        {"<svg id='glyph2' x='64' y='-768' width='128' height='128' overflow='visible' fill='red'><rect x='-64' width='256' height='128'/></svg>",4,2,0,0,255},
        {"<svg id='glyph2' x='64' y='-768' width='128' height='128' opacity='.5' fill='red'><rect width='128' height='128'/><rect width='128' height='128'/></svg>",2,2,1,0,128},
        {"<use id='glyph2' href='#s' x='64' y='-768' width='128' height='128' fill='red' opacity='.5'/><symbol id='s' viewBox='0 0 128 128' opacity='.5'><rect width='128' height='128'/></symbol>",2,2,1,0,64},
        {"<use id='glyph2' href='#s' transform='scale(2)' x='32' y='-384' width='64' height='64' fill='red'/><symbol id='s' viewBox='0 0 128 128'><rect width='128' height='128'/></symbol>",2,2,1,0,255},
        {"<use id='glyph2' href='#s' x='32' y='-768' fill='red'/><defs><svg id='s' x='32' width='128' height='128'><rect width='128' height='128'/></svg></defs>",2,2,1,0,255},
        {"<use id='glyph2' href='#s' x='64' y='-768' width='128' fill='red'/><defs><svg id='s' width='64' height='128' viewBox='0 0 128 128'><rect width='128' height='128'/></svg></defs>",2,2,1,0,255},
        {"<use id='glyph2' href='#s' x='64' y='-768' height='128' fill='red'/><defs><svg id='s' width='128' height='64' viewBox='0 0 128 128'><rect width='128' height='128'/></svg></defs>",2,2,1,0,255},
        {"<use id='glyph2' href='#s' x='64' y='-768' width='128' fill='red'/><defs><svg id='s' width='0' height='128' viewBox='0 0 128 128'><rect width='128' height='128'/></svg></defs>",2,2,1,0,255},
        {"<svg id='glyph2' x='64' y='-768' width='128' height='128' overflow='inherit' fill='red'><rect x='-64' width='256' height='128'/></svg>",4,2,0,0,255},
        {"<svg id='glyph2' x='64' y='-768' width='128' height='128' style='overflow:visible; fill:red'><rect x='-64' width='256' height='128'/></svg>",4,2,0,0,255}
    };
    for (unsigned i = 0; i < sizeof(frames)/sizeof(*frames); ++i) for (unsigned gzip = 0; gzip < 2u; ++gzip) {
    it("establishes symbol/svg viewports with sizes/overrides/percent placement/clipping/opacity case=%u gzip=%u",i,gzip) {
        xml = tstr_format(TEST_SVG_BEGIN "{}" TEST_SVG_END,frames[i].body); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),gzip != 0u,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,frames[i].width); check_equal(c[0].glyph_h,frames[i].height); check_equal(c[0].bearing_x,(int16_t)frames[i].left); check_equal(c[0].bearing_y,(int16_t)frames[i].top); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        for (unsigned y = 0; y < c[0].glyph_h; ++y) for (unsigned x = 0; x < c[0].glyph_w; ++x) { const uint8_t expected[] = {frames[i].alpha,0,0,frames[i].alpha}; check_equal(atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x+x)*4u,expected,4u); }
    }
    }
    static const char *empty_frames[] = {
        "<svg width='0'><rect " CONTEXT_RECT "/></svg>","<svg height='0'><rect " CONTEXT_RECT "/></svg>",
        "<svg viewBox='0 0 0 128'><rect " CONTEXT_RECT "/></svg>","<svg viewBox='0 0 128 0'><rect " CONTEXT_RECT "/></svg>",
        "<use href='#s' width='0' height='128'/><symbol id='s'><rect " CONTEXT_RECT "/></symbol>",
        "<use href='#s' width='128' height='0'/><symbol id='s'><rect " CONTEXT_RECT "/></symbol>",
        "<symbol><rect x='-100000' width='200000' height='128'/></symbol>"
    };
    for (unsigned i = 0; i < sizeof(empty_frames)/sizeof(*empty_frames); ++i) {
    it("keeps zero-sized/viewBox and uninstanced symbol content unpainted case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' fill='red'>{}<rect " CONTEXT_RECT "/></g>" TEST_SVG_END,empty_frames[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); const uint8_t red[] = {255,0,0,255}; check_equal(atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u,red,4u);
    }
    }
    for (unsigned align = 0; align < 9u; ++align) for (unsigned mode = 0; mode < 3u; ++mode) {
    it("maps nested viewport aspect none/meet/slice and all alignment pairs align=%u mode=%u",align,mode) {
        const char *positions[] = {"Min","Mid","Max"};
        xml = mode == 0u ? tstr_dup(TEST_SVG_BEGIN "<svg id='glyph2' x='64' y='-768' width='256' height='256' viewBox='0 0 256 128' preserveAspectRatio='none' fill='red'><rect width='256' height='128'/></svg>" TEST_SVG_END) : tstr_format(TEST_SVG_BEGIN "<svg id='glyph2' x='64' y='-768' width='256' height='256' viewBox='0 0 256 128' preserveAspectRatio='x{}Y{} {}' fill='red'><rect width='256' height='128'/></svg>" TEST_SVG_END,positions[align/3u],positions[align%3u],mode == 1u ? "meet" : "slice");
        check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,4u); check_equal(c[0].glyph_h,mode == 1u ? 2u : 4u); check_equal(c[0].bearing_x,(int16_t)1); check_equal(c[0].bearing_y,(int16_t)(mode == 1u ? align%3u : 0u)); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        for (unsigned y = 0; y < c[0].glyph_h; ++y) for (unsigned x = 0; x < c[0].glyph_w; ++x) { const uint8_t red[] = {255,0,0,255}; check_equal(atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x+x)*4u,red,4u); }
    }
    }
    static const struct { const char *body; unsigned width,left; uint8_t row[12]; } frame_geometry[] = {
        {"<g id='glyph2' clip-path='url(#c)' fill='red'><svg x='64' y='-768' width='256' height='128' viewBox='0 0 128 64'><rect width='128' height='64'/></svg></g><clipPath id='c' clipPathUnits='objectBoundingBox'><rect width='.5' height='1'/></clipPath>",2,1,{255,0,0,255,255,0,0,255}},
        {"<use id='glyph2' href='#s' x='64' y='-768' width='256' height='128' clip-path='url(#c)' fill='red'/><symbol id='s' viewBox='0 0 128 64'><rect width='128' height='64'/></symbol><clipPath id='c' clipPathUnits='objectBoundingBox'><rect width='.5' height='1'/></clipPath>",2,1,{255,0,0,255,255,0,0,255}},
        {"<svg id='glyph2' x='64' y='-768' width='256' height='128' viewBox='0 0 128 64' clip-path='url(#c)' fill='red'><rect width='128' height='64'/></svg><clipPath id='c' clipPathUnits='objectBoundingBox'><rect width='.5' height='1'/></clipPath>",2,1,{255,0,0,255,255,0,0,255}},
        {"<svg id='glyph2' transform='matrix(0 1 -1 0 192 -768)' width='128' height='128' fill='red'><rect x='-64' width='256' height='128'/></svg>",2,1,{255,0,0,255,255,0,0,255}},
        {"<svg id='glyph2' x='64' y='-768' width='128' height='128' viewBox='0 0 64 64'><rect width='64' height='64' fill='url(#p)'/></svg><linearGradient id='p' gradientUnits='userSpaceOnUse' x2='100%'><stop stop-color='red'/><stop offset='1' stop-color='blue'/></linearGradient>",2,1,{191,0,64,255,64,0,191,255}},
        {"<svg id='glyph2' x='64' y='-768' width='128' height='128' viewBox='0 0 64 64'><rect width='64' height='64' fill='url(#p)'/></svg><linearGradient id='p'><stop stop-color='red'/><stop offset='1' stop-color='blue'/></linearGradient>",2,1,{191,0,64,255,64,0,191,255}},
        {"<svg id='glyph2' x='32' y='-768' width='128' height='128' fill='red'><rect x='-32' width='192' height='128'/></svg>",3,0,{128,0,0,128,255,0,0,255,128,0,0,128}},
        {"<svg id='glyph2' x='64' y='-768' width='128' height='128' clip-path='url(#c)' fill='red'><rect x='-64' width='256' height='128'/></svg><clipPath id='c' clipPathUnits='objectBoundingBox'><rect width='.5' height='1'/></clipPath>",1,1,{255,0,0,255}}
    };
    for (unsigned i = 0; i < sizeof(frame_geometry)/sizeof(*frame_geometry); ++i) {
    it("shares viewport geometry for object clips/gradients and transformed/subpixel overflow case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "{}" TEST_SVG_END,frame_geometry[i].body); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,frame_geometry[i].width); check_equal(c[0].glyph_h,2u); check_equal(c[0].bearing_x,(int16_t)frame_geometry[i].left); check_equal(c[0].bearing_y,(int16_t)0); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        for (unsigned y = 0; y < 2u; ++y) check_equal(atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u,frame_geometry[i].row,(size_t)c[0].glyph_w*4u);
    }
    }
    for (unsigned separate = 0; separate < 2u; ++separate) {
    it("restores invoking viewports across differently-sized references and cached documents separate=%u",separate) {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<use id='glyph2' href='#s' x='64' y='-768' width='128' height='128' fill='red'/><use id='glyph3' href='#s' x='256' y='-768' width='64' height='128' fill='blue'/><symbol id='s' viewBox='0 0 64 64' preserveAspectRatio='none'><rect width='64' height='64'/></symbol>" TEST_SVG_END),true,3u,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        for (unsigned i = 0; i < 2u; ++i) { check_equal(c[i].glyph_w,i ? 1u : 2u); check_equal(c[i].glyph_h,2u); const uint8_t expected[] = {i ? 0 : 255,0,i ? 255 : 0,255}; check_equal(atlas.pixels+((size_t)c[i].glyph_y*atlas.width+c[i].glyph_x)*4u,expected,4u); }
    }
    }
    static const struct { const char *body; cleartty_status status; } bad_frames[] = {
        {"<svg id='glyph2' width='-1'/>",CLEARTTY_INVALID_DATA},{"<svg id='glyph2' height='-1%'/>",CLEARTTY_INVALID_DATA},
        {"<svg id='glyph2' width='1em'/>",CLEARTTY_INVALID_DATA},{"<svg id='glyph2' x='5%%'/>",CLEARTTY_INVALID_DATA},
        {"<svg id='glyph2' viewBox='0 0 -1 1'/>",CLEARTTY_INVALID_DATA},{"<svg id='glyph2' viewBox='0 0 1'/>",CLEARTTY_INVALID_DATA},
        {"<svg id='glyph2' preserveAspectRatio='xMidYMid bad'/>",CLEARTTY_INVALID_DATA},{"<svg id='glyph2' version='2.0'/>",CLEARTTY_INVALID_DATA},
        {"<symbol id='glyph2' width='calc(25% + 1deg)'/>",CLEARTTY_INVALID_DATA},{"<use id='glyph2' href='#s' height='-1'/><symbol id='s'/>",CLEARTTY_INVALID_DATA},
        {"<use id='glyph2' href='#s'/><symbol id='s'><use href='#s'/></symbol>",CLEARTTY_INVALID_DATA},
        {"<svg id='glyph2'><use href='#glyph2'/></svg>",CLEARTTY_INVALID_DATA},
        {"<use id='glyph2' href='#s' width='128'/><svg id='s' width='-1'/>",CLEARTTY_INVALID_DATA},
        {"<svg id='glyph2' width='1e8'/>",CLEARTTY_CAPACITY_EXCEEDED},{"<svg id='glyph2' x='1e8%'/>",CLEARTTY_CAPACITY_EXCEEDED},
        {"<svg id='glyph2' viewBox='0 0 1e-300 128' preserveAspectRatio='none'><rect width='1' height='128'/></svg>",CLEARTTY_CAPACITY_EXCEEDED}
    };
    for (unsigned i = 0; i < sizeof(bad_frames)/sizeof(*bad_frames); ++i) {
    it("rejects invalid viewport declarations/cycles/numeric excess atomically case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "{}" TEST_SVG_END,bad_frames[i].body); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),bad_frames[i].status); check_null(font);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("counts viewport overflow applications toward the shared16-clip bound excess=%u",excess) {
        xml = tstr_dup(TEST_SVG_BEGIN "<g id='glyph2' transform='translate(64 -768)' fill='red'>"); check_not_null(xml); for (unsigned i = 0; i < 16u+excess; ++i) { xml = tstr_cat(xml,"<svg width='128' height='128'>"); check_not_null(xml); } xml = tstr_cat(xml,"<rect width='128' height='128'/>"); check_not_null(xml); for (unsigned i = 0; i < 16u+excess; ++i) { xml = tstr_cat(xml,"</svg>"); check_not_null(xml); } xml = tstr_cat(xml,"</g>" TEST_SVG_END); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    for (unsigned kind = 0; kind < 4u; ++kind) for (unsigned reference = 0; reference < 2u; ++reference) {
    it("retains CPAL/mixed/context-source and rotated foreground paint through viewport scopes kind=%u reference=%u",kind,reference) {
        blob = test_svg_palette_font(vstr_from_cstr(test_svg_frame_document(kind,reference != 0u)),true,2u,0u,TEST_SVG_CPAL_V1); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK);
        for (unsigned stage = 0; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0x00ff0080) : UINT32_C(0xff00ffff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x00ffffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
            const uint8_t expected[4][8] = {{64,32,0,64,64,32,0,64},{128,0,0,128,128,0,0,128},{128,0,0,128,128,0,0,128},{0,0,0,0,0,0,0,0}};
            for (unsigned y = 0; y < 2u; ++y) { const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u; check_equal(p,expected[kind],8u); if (kind) { const uint8_t fraction[] = {kind == 3u ? 128 : 64,kind == 3u ? 128 : 64,kind == 3u ? 128 : 64,kind == 3u ? 128 : 64,kind == 3u ? 128 : 191,kind == 3u ? 128 : 191,kind == 3u ? 128 : 191,kind == 3u ? 128 : 191}; check_equal(p+(size_t)c[0].glyph_h*atlas.width*4u,fraction,8u); } }
        }
    }
    }
    static const struct { const char *body; uint8_t pixel[4]; } palette_paths[] = {
        {"<rect id='glyph2' " CONTEXT_RECT " fill='var(--color0)'/>",{128,64,0,128}},
        {"<rect id='glyph2' " CONTEXT_RECT " style='fill: VaR( --color0 ); fill-opacity:.5; opacity:.5'/>",{32,16,0,32}},
        {"<path id='glyph2' d='M64 -704H192' fill='none' stroke='var(--color0)' stroke-width='128' stroke-opacity='.5'/>",{64,32,0,64}},
        {"<g id='glyph2' color='var(--color0)' fill-opacity='.5'><rect " CONTEXT_RECT " fill='currentColor'/></g>",{64,32,0,64}},
        {"<use id='glyph2' href='#p' fill='var(--color0)' fill-opacity='0'/><defs><rect id='p' " CONTEXT_RECT " fill='context-fill' fill-opacity='.5'/></defs>",{64,32,0,64}},
        {"<path id='glyph2' d='M64 -704H192' fill='var(--color0)' fill-opacity='0' marker-start='url(#m)'/><marker id='m' " CONTEXT_MARKER " refY='64'><rect width='128' height='128' fill='context-fill' opacity='.5'/></marker>",{64,32,0,64}},
        {"<rect id='glyph2' " CONTEXT_RECT " fill='url(#g)'/><defs><linearGradient id='g' href='#base'/><linearGradient id='base'><stop stop-color='var(--color0)' stop-opacity='.5'/><stop offset='1' stop-color='var(--color0)' stop-opacity='.5'/></linearGradient></defs>",{64,32,0,64}},
        {"<rect id='glyph2' " CONTEXT_RECT " fill='var(--color1)'/>",{0,0,255,255}},
        {"<g id='glyph2' fill='var(--color0)' fill-opacity='.5'><rect " CONTEXT_RECT " fill-opacity='inherit'/></g>",{64,32,0,64}}
    };
    for (unsigned kind = 0; kind < 3u; ++kind) for (unsigned i = 0; i < sizeof(palette_paths)/sizeof(*palette_paths); ++i) for (unsigned cache = 0; cache < 2u; ++cache) {
    it("resolves palette0 BGRA alpha through paints/current/context/templates and document cache kind=%u path=%u cache=%u",kind,i,cache) {
        xml = tstr_format(TEST_SVG_BEGIN "{}<rect id='glyph3' x='256' y='-768' width='128' height='128' fill='var(--color1)'/>" TEST_SVG_END,palette_paths[i].body); check_not_null(xml);
        blob = test_svg_palette_font(tstr_to_v(xml),cache != 0u,3u,cache ? TEST_SVG_SEPARATE : TEST_SVG_SHARED,kind); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK);
        for (unsigned stage = 0; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0x00ff0080) : UINT32_C(0xff00ffff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x00ffffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
            for (unsigned j = 0; j < 2u; ++j) { check_equal(c[j].glyph_w,2u); check_equal(c[j].glyph_h,2u); check_false((c[j].flags&CLEARTTY_CELL_LAYERED_COLOR) != 0u); for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { const uint8_t *p = atlas.pixels+((size_t)(c[j].glyph_y+y)*atlas.width+c[j].glyph_x+x)*4u; const uint8_t blue[] = {0,0,255,255}; check_equal(p,j ? blue : palette_paths[i].pixel,4u); } }
        }
    }
    }
    for (unsigned kind = 0; kind < 3u; ++kind) for (unsigned reference = 0; reference < 2u; ++reference) {
    it("bakes palette color/transparent/mixed stops into immutable atlas planes kind=%u reference=%u",kind,reference) {
        blob = test_svg_palette_font(vstr_from_cstr(test_svg_palette_document(kind,reference != 0u)),true,2u,0u,TEST_SVG_CPAL_V1); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t expected[3][8] = {{64,32,0,64,64,32,0,64},{80,40,0,80,112,56,0,112},{36,18,0,48,4,2,0,16}};
        for (unsigned y = 0; y < 2u; ++y) { const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u; check_equal(p,expected[kind],8u); if (kind == 1u) { const uint8_t fraction[] = {64,64,64,64,191,191,191,191}; check_equal(c[0].flags&CLEARTTY_CELL_PAINT_GRAPH,CLEARTTY_CELL_PAINT_GRAPH); check_equal(p+(size_t)c[0].glyph_h*atlas.width*4u,fraction,8u); } }
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("admits the final entry of a maximum-size CPAL and rejects the next index excess=%u",excess) {
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " CONTEXT_RECT " fill='var(--color{})'/>" TEST_SVG_END,65534u+excess); check_not_null(xml); blob = test_svg_palette_font(tstr_to_v(xml),false,2u,0u,TEST_SVG_CPAL_MAX); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_INVALID_DATA : CLEARTTY_OK);
        if (excess) check_null(font);
        else { check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); const uint8_t blue[] = {0,0,255,255}; check_equal(atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u,blue,4u); }
    }
    }
    for (unsigned fault = TEST_SVG_CPAL_EMPTY; fault < TEST_SVG_CPAL_FAULTS; ++fault) for (unsigned variable = 0; variable < 2u; ++variable) {
    it("rejects malformed declared CPAL before publication even without variable use fault=%u variable=%u",fault,variable) {
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " CONTEXT_RECT " fill='{}'/>" TEST_SVG_END,variable ? "var(--color0)" : "red"); check_not_null(xml);
        blob = test_svg_palette_font(tstr_to_v(xml),false,2u,0u,fault); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    static const struct { const char *attributes; cleartty_status status; } palette_invalid[] = {
        {"fill='var(--color3)'",CLEARTTY_INVALID_DATA},{"color='var(--color65535)'",CLEARTTY_INVALID_DATA},
        {"fill='var(--color65536)'",CLEARTTY_CAPACITY_EXCEEDED},{"stroke='var(--color100000)'",CLEARTTY_CAPACITY_EXCEEDED},
        {"fill='var(--Color0)'",CLEARTTY_INVALID_DATA},{"fill='var(--color00)'",CLEARTTY_INVALID_DATA},
        {"fill='var(--color0,red)'",CLEARTTY_INVALID_DATA},{"fill='var(--color99,red)'",CLEARTTY_INVALID_DATA},
        {"fill-opacity='var(--color0)'",CLEARTTY_INVALID_DATA},{"rx='var(--color0)'",CLEARTTY_INVALID_DATA},
        {"style='--color0:red;fill:var(--color0)'",CLEARTTY_INVALID_DATA},{"style='fill:var(--arbitrary)'",CLEARTTY_INVALID_DATA}
    };
    for (unsigned i = 0; i < sizeof(palette_invalid)/sizeof(*palette_invalid); ++i) {
    it("fails undefined/unsupported/fallback host-variable declarations atomically case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " CONTEXT_RECT " {}/></svg>",palette_invalid[i].attributes); check_not_null(xml); blob = test_svg_palette_font(tstr_to_v(xml),false,2u,0u,TEST_SVG_CPAL_V1); check_not_null(blob); check_equal(create(blob,&font),palette_invalid[i].status); check_null(font);
    }
    }
    for (unsigned kind = 0; kind < 6u; ++kind) for (unsigned reference = 0; reference < 2u; ++reference) {
    it("bakes CSS color alpha independently of operation opacity and currentColor kind=%u reference=%u",kind,reference) {
        blob = test_svg_font(vstr_from_cstr(test_svg_css_document(kind,reference != 0u)),true,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK);
        for (unsigned stage = 0; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xff00ffff) : UINT32_C(0x40c08080); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x00ffffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
            const uint8_t expected[6][8] = {{64,32,0,64,64,32,0,64},{0,32,0,32,0,32,0,32},{18,0,0,24,2,0,0,8},{67,0,0,67,65,0,0,65},{26,13,38,64,26,13,38,64},{64,32,0,64,64,32,0,64}};
            for (unsigned y = 0; y < 2u; ++y) { const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u; check_equal(p,expected[kind],8u); if (kind == 3u) { const uint8_t weight[] = {64,64,64,64,191,191,191,191}; check_equal(c[0].flags&CLEARTTY_CELL_PAINT_GRAPH,CLEARTTY_CELL_PAINT_GRAPH); check_equal(p+(size_t)c[0].glyph_h*atlas.width*4u,weight,8u); } else check_false((c[0].flags&CLEARTTY_CELL_LAYERED_COLOR) != 0u); }
        }
    }
    }
    static const struct { const char *body; uint8_t pixel[4]; } css_alpha[] = {
        {"<rect id='glyph2' " CONTEXT_RECT " fill='rgba(255,0,0,.5)' fill-opacity='.5' opacity='.5'/>",{32,0,0,32}},
        {"<path id='glyph2' d='M64 -704H192' fill='none' stroke='rgb(0 0 255/50%)' stroke-width='128' stroke-opacity='.5' opacity='.5'/>",{0,0,32,32}},
        {"<use id='glyph2' href='#p' color='rgba(255 0 0/.5)' fill='currentColor'/><defs><rect id='p' " CONTEXT_RECT " color='lime' fill='context-fill' fill-opacity='.5'/></defs>",{64,0,0,64}},
        {"<path id='glyph2' d='M64 -704H192' fill='rgba(255 0 0/.5)' fill-opacity='0' marker-start='url(#m)'/><marker id='m' " CONTEXT_MARKER " refY='64'><rect width='128' height='128' fill='context-fill' fill-opacity='.5'/></marker>",{64,0,0,64}},
        {"<g id='glyph2' color='rgb(0 0 255/.5)'><rect " CONTEXT_RECT " fill='CURRENTCOLOR' color='red' style='color:currentCOLOR'/></g>",{0,0,128,128}},
        {"<g id='glyph2' fill='rgba(255 0 0/.5)'><rect " CONTEXT_RECT " fill='url(#missing)' style='fill:INHERIT'/></g>",{128,0,0,128}},
        {"<rect id='glyph2' " CONTEXT_RECT " fill='url(#p)'/><linearGradient id='p' color='rgb(255 0 0/.5)' stop-color='currentColor' stop-opacity='.5'><stop color='blue' stop-color='inherit' stop-opacity='inherit'/><stop offset='1' color='blue' stop-color='inherit' stop-opacity='inherit'/></linearGradient>",{64,0,0,64}},
        {"<rect id='glyph2' " CONTEXT_RECT " fill='url(#p)'/><linearGradient id='p' color='transparent'><stop stop-color='currentColor'/></linearGradient>",{0,0,0,0}},
        {"<rect id='glyph2' " CONTEXT_RECT " fill='red' clip-path='url(#c)'/><clipPath id='c'><rect " CONTEXT_RECT " fill='transparent'/></clipPath>",{255,0,0,255}},
        {"<rect id='glyph2' " CONTEXT_RECT " fill='rgb(10.51 0 0)' opacity='.5'/>",{5,0,0,128}},
        {"<rect id='glyph2' " CONTEXT_RECT " fill='rgb(4.12156862745098%,0%,0%)' opacity='.5'/>",{5,0,0,128}},
        {"<rect id='glyph2' " CONTEXT_RECT " fill='rgba(255 0 0/.0412)' opacity='.5'/>",{5,0,0,5}},
        {"<rect id='glyph2' " CONTEXT_RECT " fill='rgb(-1 300 100%/150%)'/>",{0,255,255,255}},
        {"<rect id='glyph2' " CONTEXT_RECT " fill='transparent'/>",{0,0,0,0}},
        {"<rect id='glyph2' " CONTEXT_RECT " fill='hsl(-1e-300 100% 50%)'/>",{255,0,0,255}}
    };
    for (unsigned i = 0; i < sizeof(css_alpha)/sizeof(*css_alpha); ++i) for (unsigned separate = 0; separate < 2u; ++separate) {
    it("preserves CSS alpha through inheritance/context/precision and cache replacement case=%u separate=%u",i,separate) {
        xml = tstr_format(TEST_SVG_BEGIN "{}<rect id='glyph3' " CONTEXT_RECT " fill='blue'/></svg>",css_alpha[i].body); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)(css_alpha[i].pixel[3] ? 2u : 1u)); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        if (css_alpha[i].pixel[3]) { check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u); for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x+x)*4u; check_equal(p,css_alpha[i].pixel,4u); } }
        const uint8_t *p = atlas.pixels+((size_t)c[count-1u].glyph_y*atlas.width+c[count-1u].glyph_x)*4u; const uint8_t blue[] = {0,0,255,255}; check_equal(p,blue,4u);
    }
    }
    static const struct { const char *attributes; cleartty_status status; } css_invalid[] = {
        {"fill='rgba(255,0,0,.5) red'",CLEARTTY_INVALID_DATA},{"fill='rgb(1 2,3)'",CLEARTTY_INVALID_DATA},
        {"fill='hsl(0px 100% 50%)'",CLEARTTY_INVALID_DATA},{"style='fill:var(--color0)'",CLEARTTY_INVALID_DATA},
        {"fill='rgb(1e8 0 0)'",CLEARTTY_CAPACITY_EXCEEDED},{"color='hsl(1e8 100% 50%)'",CLEARTTY_CAPACITY_EXCEEDED},
        {"fill='rgb(0 0 0/1e8)'",CLEARTTY_CAPACITY_EXCEEDED},{"fill='rgb(1e-301 0 0)'",CLEARTTY_CAPACITY_EXCEEDED}
    };
    for (unsigned i = 0; i < sizeof(css_invalid)/sizeof(*css_invalid); ++i) {
    it("propagates CSS syntax/resource errors to atomic font publication case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " CONTEXT_RECT " {}/></svg>",css_invalid[i].attributes); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),css_invalid[i].status); check_null(font);
    }
    }
    for (unsigned kind = 0; kind < 4u; ++kind) for (unsigned reference = 0; reference < 2u; ++reference) {
    it("publishes mixed SVG basis planes/tape and preserves them across SGR kind=%u reference=%u",kind,reference) {
        blob = test_svg_font(vstr_from_cstr(test_svg_mixed_document(kind,reference != 0u)),true,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK);
        for (unsigned stage = 0; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xff00ffff) : UINT32_C(0x40c08080); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x00ffffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u); check_equal(c[0].flags&CLEARTTY_CELL_PAINT_GRAPH,CLEARTTY_CELL_PAINT_GRAPH); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
            const cleartty_paint_instruction *ops; uint32_t n; check_equal(cleartty_font_get_paints(font,&ops,&n),CLEARTTY_OK); unsigned index = c[0].padding[0]+((unsigned)c[0].padding[1]<<8u); check_true(index+1u < n); const cleartty_paint_instruction expected_ops[] = {{CLEARTTY_PAINT_HEADER,1u,2u,16u},{CLEARTTY_PAINT_SRGB_SAMPLE,0u,1u,0u}}; check_equal(ops+index,expected_ops,sizeof(expected_ops));
            const uint8_t alphas[4][2] = {{96,48},{96,48},{104,52},{112,40}},weights[4][2] = {{170,170},{85,85},{118,118},{64,191}};
            for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) {
                const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x+x)*4u,*w = p+(size_t)c[0].glyph_h*atlas.width*4u;
                const uint8_t fixed[] = {kind == 2u ? (x ? 22 : 44) : alphas[kind][x],0,kind == 2u ? (x ? 30 : 59) : 0,alphas[kind][x]},fraction[] = {weights[kind][x],weights[kind][x],weights[kind][x],weights[kind][x]}; check_equal(p,fixed,4u); check_equal(w,fraction,4u);
            }
        }
    }
    }
    for (unsigned reference = 0; reference < 2u; ++reference) {
    it("preserves mixed focal-circle gradient weights through group opacity and antialiased clipping reference=%u",reference) {
        blob = test_svg_font(vstr_from_cstr(test_svg_mixed_document(4u,reference != 0u)),true,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t alphas[] = {128,53,106,44},weights[] = {0,85,85,155};
        for (unsigned j = 0; j < 4u; ++j) { const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+j/2u)*atlas.width+c[0].glyph_x+j%2u)*4u,*w = p+(size_t)c[0].glyph_h*atlas.width*4u; const uint8_t fixed[] = {alphas[j],0,0,alphas[j]},fraction[] = {weights[j],weights[j],weights[j],weights[j]}; check_equal(p,fixed,4u); check_equal(w,fraction,4u); }
    }
    }
    static const struct { const char *body; uint8_t fixed[4],fraction; unsigned width; } mixed_paths[] = {
        {"<rect id='glyph2' " CONTEXT_RECT " fill='red' fill-opacity='.5' stroke='currentColor' stroke-width='128' stroke-opacity='.5'/>",{191,0,0,191},170,4},
        {"<rect id='glyph2' " CONTEXT_RECT " fill='red' fill-opacity='.5' stroke='currentColor' stroke-width='128' stroke-opacity='.5' paint-order='stroke'/>",{191,0,0,191},85,4},
        {"<path id='glyph2' d='M64 -704H192' fill='none' stroke='blue' stroke-width='128' stroke-opacity='.5' marker-start='url(#m)'/><marker id='m' " CONTEXT_MARKER " refY='64'><rect width='128' height='128' fill='currentColor' opacity='.5'/></marker>",{0,0,191,191},170,2},
        {"<path id='glyph2' d='M64 -704H192' fill='none' stroke='blue' stroke-width='128' stroke-opacity='.5' marker-start='url(#m)'/><marker id='m' " CONTEXT_MARKER " refY='64'><rect width='128' height='128' fill='currentColor' opacity='.5'/><rect width='128' height='128' fill='context-stroke' opacity='.5'/></marker>",{0,0,223,223},73,2},
        {"<use id='glyph2' href='#p' fill='currentColor'/><defs><g id='p'><rect " CONTEXT_RECT " fill='context-fill' opacity='.5'/><rect " CONTEXT_RECT " fill='blue' opacity='.5'/></g></defs>",{0,0,191,191},85,2},
        {"<g id='glyph2'><rect " CONTEXT_RECT " fill='currentColor'/><rect " CONTEXT_RECT " fill='red'/></g>",{255,0,0,255},0,2},
        {"<g id='glyph2'><rect " CONTEXT_RECT " fill='red'/><rect " CONTEXT_RECT " fill='currentColor'/></g>",{0,0,0,255},255,2},
        {"<g id='glyph2' opacity='0'><rect " CONTEXT_RECT " fill='red'/><rect " CONTEXT_RECT " fill='currentColor'/></g>",{0,0,0,0},0,0}
    };
    for (unsigned i = 0; i < sizeof(mixed_paths)/sizeof(*mixed_paths); ++i) for (unsigned separate = 0; separate < 2u; ++separate) {
    it("retains mixed fill/stroke/marker/context order and zero weights across cache replacement case=%u separate=%u",i,separate) {
        xml = tstr_format(TEST_SVG_BEGIN "{}<rect id='glyph3' " CONTEXT_RECT " fill='red'/></svg>",mixed_paths[i].body); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)(mixed_paths[i].width ? 2u : 1u)); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        if (mixed_paths[i].width) {
            check_equal(c[0].flags&CLEARTTY_CELL_PAINT_GRAPH,CLEARTTY_CELL_PAINT_GRAPH); check_equal(c[0].glyph_w,mixed_paths[i].width); check_equal(c[0].glyph_h,mixed_paths[i].width); unsigned offset = mixed_paths[i].width == 4u ? 1u : 0u;
            const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+offset)*atlas.width+c[0].glyph_x+offset)*4u,*w = p+(size_t)c[0].glyph_h*atlas.width*4u; const uint8_t fraction[] = {mixed_paths[i].fraction,mixed_paths[i].fraction,mixed_paths[i].fraction,mixed_paths[i].fraction}; check_equal(p,mixed_paths[i].fixed,4u); check_equal(w,fraction,4u);
            if (offset) { const uint8_t edge[] = {0,0,0,128},edge_fraction[] = {255,255,255,255}; p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; check_equal(p,edge,4u); check_equal(p+(size_t)c[0].glyph_h*atlas.width*4u,edge_fraction,4u); }
        }
        const uint8_t red[] = {255,0,0,255}; const uint8_t *p = atlas.pixels+((size_t)c[count-1u].glyph_y*atlas.width+c[count-1u].glyph_x)*4u; check_equal(p,red,4u); check_false((c[count-1u].flags&CLEARTTY_CELL_PAINT_GRAPH) == CLEARTTY_CELL_PAINT_GRAPH);
    }
    }
    for (unsigned alpha = 0; alpha < 2u; ++alpha) {
    it("integrates mixed terminal/fixed periodic mean before premultiplication alpha=%u",alpha) {
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='256' y='-768' width='128' height='128' fill='url(#p)'/><radialGradient id='p' gradientUnits='userSpaceOnUse' cx='96' cy='-736' fx='224' fy='-736' r='128' spreadMethod='repeat'><stop offset='.25' stop-color='red'/><stop offset='.75' stop-color='currentColor' stop-opacity='{}'/></radialGradient></svg>",alpha ? "0" : "1"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); uint8_t a = alpha ? 128u : 255u,k = alpha ? 43u : 128u; const uint8_t fixed[] = {a,0,0,a},weight[] = {k,k,k,k};
        for (unsigned y = 0; y < c[0].glyph_h; ++y) for (unsigned x = 0; x < c[0].glyph_w; ++x) { const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x+x)*4u; check_equal(p,fixed,4u); check_equal(p+(size_t)c[0].glyph_h*atlas.width*4u,weight,4u); }
    }
    }
    for (unsigned context = 0; context < 2u; ++context) for (unsigned separate = 0; separate < 2u; ++separate) {
    it("resolves mixed template stops using receiver style through context and document changes context=%u separate=%u",context,separate) {
        const char *shape = context ? "<use id='glyph2' href='#piece' fill='url(#p)'/><defs><rect id='piece' " CONTEXT_RECT " fill='context-fill'/></defs>" : "<rect id='glyph2' " CONTEXT_RECT " fill='url(#p)'/>";
        xml = tstr_format(TEST_SVG_BEGIN "{}<rect id='glyph3' " CONTEXT_RECT " fill='url(#q)'/><linearGradient id='p' href='#base'/><linearGradient id='q' color='blue' href='#base'/><linearGradient id='base' color='lime'><stop stop-color='red'/><stop offset='1' stop-color='currentColor' stop-opacity='.5'/></linearGradient></svg>",shape); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(c[0].flags&CLEARTTY_CELL_PAINT_GRAPH,CLEARTTY_CELL_PAINT_GRAPH); check_false((c[1].flags&CLEARTTY_CELL_PAINT_GRAPH) == CLEARTTY_CELL_PAINT_GRAPH);
        const uint8_t fixed[] = {223,0,0,223,159,0,0,159},weights[] = {64,64,64,64,191,191,191,191},control[] = {167,0,56,223,40,0,120,159};
        for (unsigned y = 0; y < 2u; ++y) { const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u,*q = atlas.pixels+((size_t)(c[1].glyph_y+y)*atlas.width+c[1].glyph_x)*4u; check_equal(p,fixed,8u); check_equal(p+(size_t)c[0].glyph_h*atlas.width*4u,weights,8u); check_equal(q,control,8u); }
    }
    }
    const struct { const char *attributes; double t[6]; unsigned spread; } circles[] = {
        {"cx='0' cy='0' r='2' fr='1'",{-1,0,1,0,sqrt(2.)-1.,sqrt(5.)-1.},0},
        {"cx='0' cy='0' r='2' fr='1' spreadMethod='repeat'",{-1,0,1,0,sqrt(2.)-1.,sqrt(5.)-1.},2},
        {"cx='0' cy='0' r='2' fr='1' spreadMethod='reflect'",{-1,0,1,0,sqrt(2.)-1.,sqrt(5.)-1.},1},
        {"cx='0' cy='0' r='1' fr='2'",{2,1,0,1,2.-sqrt(2.),2.-sqrt(5.)},0},
        {"cx='0' cy='0' r='1' fr='2' spreadMethod='repeat'",{2,1,0,1,2.-sqrt(2.),2.-sqrt(5.)},2},
        {"cx='0' cy='0' r='0' fr='2'",{1,.5,0,.5,1.-sqrt(2.)/2.,1.-sqrt(5.)/2.},0},
        {"cx='1' cy='0' r='2' fx='0' fr='.5'",{-.2,.2,.6,(sqrt(6.)-1.5)/2.5,(sqrt(21.)-3.5)/2.5,(sqrt(54.)-5.5)/2.5},0},
        {"cx='0' cy='0' r='1' fx='2'",{2,1,NAN,5./3.,NAN,NAN},0},
        {"cx='0' cy='0' r='1' fx='2' spreadMethod='reflect'",{2,1,NAN,5./3.,NAN,NAN},1},
        {"cx='0' cy='0' r='2' fx='2' spreadMethod='repeat'",{.5,.25,INFINITY,.625,.5,INFINITY},2},
        {"cx='0' cy='0' r='2' fx='2' spreadMethod='reflect'",{.5,.25,INFINITY,.625,.5,INFINITY},1},
        {"cx='0' cy='0' r='2' fx='2'",{.5,.25,INFINITY,.625,.5,INFINITY},0},
        {"cx='0' cy='0' r='1' fr='1'",{NAN,NAN,NAN,NAN,NAN,NAN},0},
        {"cx='-1' cy='0' r='2' fx='0' fr='1' spreadMethod='repeat'",{-.5,INFINITY,NAN,0,NAN,NAN},2},
        {"cx='1' cy='0' r='1' fx='0' fr='2' spreadMethod='reflect'",{1,1.5,2,.75,1,NAN},1},
        {"cx='1' cy='0' r='1' fx='0' fr='1' spreadMethod='reflect'",{1,2,3,0,1,2},1},
        {"cx='2' cy='0' r='2' fx='0' fr='1' spreadMethod='repeat'",{1,2,3,2./3.,1.+sqrt(6.)/3.,(5.+sqrt(13.))/3.},2}
    };
    for (unsigned i = 0; i < sizeof(circles)/sizeof(*circles); ++i) for (unsigned foreground = 0; foreground < 2u; ++foreground) for (unsigned reference = 0; reference < 2u; ++reference) {
    it("solves authored two-circle/edge/cone radial pixels case=%u foreground=%u reference=%u",i,foreground,reference) {
        const char *shape = reference ? "<use id='glyph2' href='#piece' fill='url(#p)'/><defs><rect id='piece' x='64' y='-768' width='192' height='128'/></defs>" : "<rect id='glyph2' x='64' y='-768' width='192' height='128' fill='url(#p)'/>";
        xml = tstr_format(TEST_SVG_BEGIN "{}<radialGradient id='p' gradientUnits='userSpaceOnUse' gradientTransform='translate(96 -736) scale(64)' {}>{}</radialGradient></svg>",shape,circles[i].attributes,foreground ? TEST_SVG_LINEAR_CURRENT : TEST_SVG_LINEAR_FIXED); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),reference != 0u,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        uint8_t expected[6][4]; unsigned minx = 3u,miny = 2u,maxx = 0u,maxy = 0u;
        for (unsigned j = 0; j < 6u; ++j) {
            double t = circles[i].t[j]; uint8_t *p = expected[j]; memset(p,0,4u);
            if (!isnan(t)) {
                if (isinf(t)) t = circles[i].spread ? .5 : 1.;
                else if (circles[i].spread == 1u) { t = fmod(t,2.); if (t < 0.) t += 2.; if (t > 1.) t = 2.-t; }
                else if (circles[i].spread == 2u) t -= floor(t);
                t = fmax(0.,fmin(1.,t));
                p[0] = (uint8_t)floor((foreground ? t : 1.-t)*255.+.5); p[1] = foreground ? p[0] : 0u; p[2] = (uint8_t)floor(t*255.+.5); p[3] = foreground ? p[0] : 255u;
            }
            if (p[3]) { unsigned x = j%3u,y = j/3u; if (x < minx) minx = x; if (x+1u > maxx) maxx = x+1u; if (y < miny) miny = y; if (y+1u > maxy) maxy = y+1u; }
        }
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)(maxx ? 1u : 0u));
        if (maxx) {
            check_equal(c[0].bearing_x,(int16_t)(1u+minx)); check_equal(c[0].bearing_y,(int16_t)miny); check_equal(c[0].glyph_w,maxx-minx); check_equal(c[0].glyph_h,maxy-miny); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
            for (unsigned y = miny; y < maxy; ++y) for (unsigned x = minx; x < maxx; ++x) { const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y-miny+(foreground ? c[0].glyph_h : 0u))*atlas.width+c[0].glyph_x+x-minx)*4u; check_equal(p,expected[y*3u+x],4u); }
        }
    }
    }
    for (unsigned spread = 0; spread < 2u; ++spread) for (unsigned alpha = 0; alpha < 2u; ++alpha) {
    it("integrates the complete on-edge paint period including constant ends and alpha spread=%u alpha=%u",spread,alpha) {
        const char *stops = alpha ? "<stop offset='.25' stop-color='red'/><stop offset='.75' stop-color='blue' stop-opacity='0'/>" : "<stop offset='.25' stop-color='red'/><stop offset='.75' stop-color='blue'/>";
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='256' y='-768' width='128' height='128' fill='url(#p)'/><radialGradient id='p' gradientUnits='userSpaceOnUse' cx='96' cy='-736' r='128' fx='224' fy='-736' spreadMethod='{}'>{}</radialGradient></svg>",spread ? "repeat" : "reflect",stops); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t opaque[] = {128,0,128,255},translucent[] = {106,0,21,128};
        for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x+x)*4u; check_equal(p,alpha ? translucent : opaque,4u); }
    }
    }
    for (unsigned user = 0; user < 2u; ++user) for (unsigned rotated = 0; rotated < 2u; ++rotated) for (unsigned context = 0; context < 2u; ++context) for (unsigned separate = 0; separate < 2u; ++separate) {
    it("inherits focal circles through templates and source coordinates under affine/context/cache reuse user=%u rotated=%u context=%u separate=%u",user,rotated,context,separate) {
        const char *geometry = context ? "<use id='glyph2' href='#piece'" : "<rect id='glyph2' width='128' height='128'";
        const char *definition = context ? "<defs><rect id='piece' width='128' height='128' fill='context-fill'/></defs>" : "";
        const char *attributes = user ? "gradientUnits='userSpaceOnUse' cx='6.25%' cy='6.25%' r='6.25%' fr='3.125%'" : "cx='.5' cy='.5' r='.5' fr='.25'";
        xml = tstr_format(TEST_SVG_BEGIN "{} transform='{}' fill='url(#p)'/>{}<radialGradient id='p' href='#base'/><radialGradient id='base' {}>" TEST_SVG_LINEAR_FIXED "</radialGradient><rect id='glyph3' x='64' y='-768' width='128' height='128' fill='blue'/></svg>",geometry,rotated ? "matrix(0 1 -1 0 192 -768)" : "translate(64 -768)",definition,attributes); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        double t = sqrt(2.)-1.; const uint8_t expected[] = {(uint8_t)floor((1.-t)*255.+.5),0,(uint8_t)floor(t*255.+.5),255},blue[] = {0,0,255,255};
        for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x+x)*4u; check_equal(p,expected,4u); }
        const uint8_t *p = atlas.pixels+((size_t)c[1].glyph_y*atlas.width+c[1].glyph_x)*4u; check_equal(p,blue,4u);
    }
    }
    static const char *circle_precision[] = {"r='1' fr='1.0000000000000002'","r='1' fr='1e-300'","r='1' fx='1e12' fr='1e-300'","cx='0' cy='0' fx='1e-300' fy='0' r='1' fr='1'"};
    for (unsigned i = 0; i < sizeof(circle_precision)/sizeof(*circle_precision); ++i) {
    it("fails unresolved circle radii and parameter precision explicitly case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' width='128' height='128' fill='url(#p)'/><radialGradient id='p' {}>" TEST_SVG_LINEAR_FIXED "</radialGradient></svg>",circle_precision[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    }
    static const struct { const char *body; uint8_t rgba[4]; } contexts[] = {
        {"<rect id='glyph2' " CONTEXT_RECT " fill='context-fill'/>",{0,0,0,0}},
        {"<rect id='glyph2' " CONTEXT_RECT " fill='context-stroke'/>",{0,0,0,0}},
        {"<use id='glyph2' href='#p' fill='red'/><defs><rect id='p' " CONTEXT_RECT " fill='context-fill'/></defs>",{255,0,0,255}},
        {"<use id='glyph2' href='#p' stroke='blue'/><defs><rect id='p' " CONTEXT_RECT " fill='context-stroke' stroke='none'/></defs>",{0,0,255,255}},
        {"<use id='glyph2' href='#p' color='red' fill='currentColor'/><defs><rect id='p' " CONTEXT_RECT " color='lime' fill='context-fill'/></defs>",{255,0,0,255}},
        {"<use id='glyph2' href='#p' fill='red' fill-opacity='.25'/><defs><rect id='p' " CONTEXT_RECT " fill='context-fill' fill-opacity='.5'/></defs>",{128,0,0,128}},
        {"<use id='glyph2' href='#p' fill='red' opacity='.5'/><defs><rect id='p' " CONTEXT_RECT " fill='context-fill' fill-opacity='.5'/></defs>",{64,0,0,64}},
        {"<use id='glyph2' href='#p' fill='none' stroke='blue'/><defs><rect id='p' " CONTEXT_RECT " fill='context-fill' stroke='none'/></defs>",{0,0,0,0}},
        {"<use id='glyph2' href='#u' fill='red'/><defs><use id='u' href='#p' fill='context-fill'/><rect id='p' " CONTEXT_RECT " fill='context-fill'/></defs>",{255,0,0,255}},
        {"<use id='glyph2' href='#u' fill='red' stroke='blue'/><defs><use id='u' href='#p' fill='context-stroke' stroke='none'/><rect id='p' " CONTEXT_RECT " fill='context-fill'/></defs>",{0,0,255,255}},
        {"<path id='glyph2' d='M64 -768H192' fill='currentColor' color='red' fill-opacity='0' marker-start='url(#m)'/><marker id='m' " CONTEXT_MARKER " color='lime'><rect width='128' height='128' fill='context-fill'/></marker>",{255,0,0,255}},
        {"<path id='glyph2' d='M64 -768H192' fill='none' stroke='blue' stroke-width='64' stroke-opacity='0' marker-start='url(#m)'/><marker id='m' " CONTEXT_MARKER "><rect width='128' height='128' fill='context-stroke'/></marker>",{0,0,255,255}},
        {"<path id='glyph2' d='M64 -768H192' fill='red' fill-opacity='0' marker-start='url(#m)'/><marker id='m' " CONTEXT_MARKER "><path d='M0 64H128' fill='none' stroke='context-fill' stroke-width='128'/></marker>",{255,0,0,255}},
        {"<g id='glyph2'><use href='#p' fill='blue'/><rect x='192' y='-768' width='128' height='128' fill='context-fill'/></g><defs><rect id='p' " CONTEXT_RECT " fill='context-fill'/></defs>",{0,0,255,255}},
        {"<use id='glyph2' href='#p' fill='red'/><defs><rect id='p' " CONTEXT_RECT " fill='url(#unused)' style='fill:context-fill'/></defs>",{255,0,0,255}},
        {"<use id='glyph2' href='#p' fill='red'/><defs><g id='p' fill='context-fill'><rect " CONTEXT_RECT " fill='blue' style='fill:inherit'/></g></defs>",{255,0,0,255}},
        {"<path id='glyph2' d='M64 -768H192' fill='red' fill-opacity='0' marker-start='url(#m)'/><marker id='m' " CONTEXT_MARKER "><path d='M0 0H128' fill='context-fill' fill-opacity='0' marker-start='url(#n)'/></marker><marker id='n' " CONTEXT_MARKER "><rect width='128' height='128' fill='context-fill'/></marker>",{255,0,0,255}},
        {"<path id='glyph2' d='M64 -768H192' fill='red' fill-opacity='0' marker-start='url(#m)'/><marker id='m' " CONTEXT_MARKER "><use href='#p' fill='context-fill'/></marker><defs><rect id='p' width='128' height='128' fill='context-fill'/></defs>",{255,0,0,255}}
    };
    for (unsigned i = 0; i < sizeof(contexts)/sizeof(*contexts); ++i) for (unsigned separate = 0; separate < 2u; ++separate) {
    it("resolves context value/CSS/currentColor without copying source opacity and restores scope case=%u separate=%u",i,separate) {
        xml = tstr_format(TEST_SVG_BEGIN "{}<rect id='glyph3' " CONTEXT_RECT " fill='lime'/></svg>",contexts[i].body); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),true,3,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)(contexts[i].rgba[3] ? 2u : 1u)); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        if (contexts[i].rgba[3]) { check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u); for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x+x)*4u; check_equal(p,contexts[i].rgba,4u); } }
        const uint8_t *p = atlas.pixels+((size_t)c[count-1u].glyph_y*atlas.width+c[count-1u].glyph_x)*4u; const uint8_t lime[] = {0,255,0,255}; check_equal(p,lime,4u);
    }
    }
    for (unsigned radial = 0; radial < 2u; ++radial) for (unsigned user = 0; user < 2u; ++user) for (unsigned foreground = 0; foreground < 2u; ++foreground) for (unsigned reference = 0; reference < 2u; ++reference) for (unsigned rotated = 0; rotated < 2u; ++rotated) {
    it("evaluates context gradients with source bounds/matrix/viewport radial=%u user=%u foreground=%u reference=%u rotated=%u",radial,user,foreground,reference,rotated) {
        const char *tag = radial ? "radialGradient" : "linearGradient",*attributes = radial ? user ? "gradientUnits='userSpaceOnUse' cx='12.5%' cy='6.25%' r='25%'" : "cx='.5' cy='.5' r='1'" : user ? "gradientUnits='userSpaceOnUse' x2='25%'" : "";
        const char *transform = rotated ? "matrix(0 1 -1 0 192 -768)" : "translate(64 -768)",*stops = foreground ? TEST_SVG_LINEAR_CURRENT : TEST_SVG_LINEAR_FIXED;
        const char *start = reference ? "<use id='glyph2' href='#p'" : "<path id='glyph2' d='M0 0V128H256V0H128'",*definition = reference ? "<defs><path id='p' d='M0 0V128H256V0H128' fill='context-fill'/></defs>" : "";
        xml = tstr_format(TEST_SVG_BEGIN "{} transform='{}' fill='url(#paint)' fill-opacity='0' marker-start='url(#m)' marker-end='url(#m)'/>{}<marker id='m' " CONTEXT_MARKER "><rect width='128' height='128' fill='context-fill'/></marker><{} id='paint' {}>{}</{}></svg>",start,transform,definition,tag,attributes,stops,tag); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),true,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,rotated ? 2u : 4u); check_equal(c[0].glyph_h,rotated ? 4u : 2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        for (unsigned y = 0; y < c[0].glyph_h; ++y) for (unsigned x = 0; x < c[0].glyph_w; ++x) {
            double px = rotated ? (y+.5)*64. : (x+.5)*64.,py = rotated ? (1.5-x)*64. : (y+.5)*64.;
            double t = radial ? hypot((px-128.)/256.,(py-64.)/(user ? 256. : 128.)) : px/256.;
            const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y+(foreground ? c[0].glyph_h : 0u))*atlas.width+c[0].glyph_x+x)*4u;
            const uint8_t expected[] = {foreground ? (uint8_t)floor(t*255.+.5) : (uint8_t)floor((1.-t)*255.+.5),foreground ? (uint8_t)floor(t*255.+.5) : 0,(uint8_t)floor(t*255.+.5),foreground ? (uint8_t)floor(t*255.+.5) : 255}; check_equal(p,expected,4u);
        }
    }
    }
    for (unsigned separate = 0; separate < 2u; ++separate) {
    it("restores marker viewport after context brush preparation and root viewport after the instance separate=%u",separate) {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -768H192' fill='url(#p)' fill-opacity='0' marker-start='url(#m)'/><marker id='m' markerUnits='userSpaceOnUse' markerWidth='128' markerHeight='64'><rect width='64' height='64' fill='context-fill'/><rect x='64' width='64' height='64' fill='url(#p)'/></marker><linearGradient id='p' gradientUnits='userSpaceOnUse' x2='100%'>" TEST_SVG_LINEAR_FIXED "</linearGradient><rect id='glyph3' x='64' y='-640' width='64' height='64' fill='url(#p)'/></svg>"),true,3,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob);
        check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t first[] = {231,0,24,255,64,0,191,255},second[] = {231,0,24,255}; const uint8_t *a = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u,*b = atlas.pixels+((size_t)c[1].glyph_y*atlas.width+c[1].glyph_x)*4u; check_equal(a,first,8u); check_equal(b,second,4u);
    }
    }
    static const char *bad_contexts[] = {
        "<rect id='glyph2' color='context-fill'/>","<rect id='glyph2' style='color:context-stroke'/>",
        "<rect id='glyph2'/><linearGradient><stop stop-color='context-fill'/></linearGradient>",
        "<rect id='glyph2'/><linearGradient><stop stop-color='context-stroke'/></linearGradient>",
        "<rect id='glyph2' fill='context-fill red'/>","<rect id='glyph2' fill='context-stroke()'/>",
        "<use id='glyph2' href='#p' fill='url(#missing)'/><defs><rect id='p' " CONTEXT_RECT " fill='context-fill'/></defs>"
    };
    for (unsigned i = 0; i < sizeof(bad_contexts)/sizeof(*bad_contexts); ++i) {
    it("propagates malformed/missing-source context paint errors case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "{}</svg>",bad_contexts[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned gradient = 0; gradient < 2u; ++gradient) for (unsigned foreground = 0; foreground < 2u; ++foreground) for (unsigned reference = 0; reference < 2u; ++reference) {
    it("keeps context paint continuous across markers and recursive use gradient=%u foreground=%u reference=%u",gradient,foreground,reference) {
        blob = test_svg_font(vstr_from_cstr(test_svg_context_document(gradient != 0u,foreground != 0u,reference != 0u)),true,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,3u); check_equal(c[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t expected[2][2][12] = {{{128,0,0,128,0,0,0,0,128,0,0,128},{128,128,128,128,0,0,0,0,128,128,128,128}},{{96,0,32,128,0,0,0,0,0,0,128,128},{32,32,32,32,0,0,0,0,128,128,128,128}}};
        for (unsigned y = 0; y < 2u; ++y) { const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y+(foreground ? c[0].glyph_h : 0u))*atlas.width+c[0].glyph_x)*4u; check_equal(p,expected[gradient][foreground],12u); }
    }
    }
    for (unsigned gradient = 0; gradient < 2u; ++gradient) for (unsigned foreground = 0; foreground < 2u; ++foreground) for (unsigned reference = 0; reference < 2u; ++reference) {
    it("bakes fixed/dynamic marker paints in each marker viewport gradient=%u foreground=%u reference=%u",gradient,foreground,reference) {
        blob = test_svg_font(vstr_from_cstr(test_svg_marker_document(gradient != 0u,foreground != 0u,reference != 0u)),true,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,3u); check_equal(c[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t expected[2][2][12] = {{{128,0,0,128,0,0,0,0,128,0,0,128},{128,128,128,128,0,0,0,0,128,128,128,128}},{{64,0,64,128,0,0,0,0,64,0,64,128},{64,64,64,64,0,0,0,0,64,64,64,64}}};
        for (unsigned y = 0; y < 2u; ++y) { const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y+(foreground ? c[0].glyph_h : 0u))*atlas.width+c[0].glyph_x)*4u; check_equal(p,expected[gradient][foreground],12u); }
    }
    }
    static const struct { const char *parent,*child; unsigned width; } marker_styles[] = {
        {"marker='url(#m)'","",3u},{"marker='url(#m)'","marker='none'",0u},
        {"marker='url(#m)'","marker='none' style='marker-start:inherit'",1u},
        {"marker='url(#m)'","marker='none' style='marker:inherit'",3u},
        {"marker='url(#m)'","marker='url(#missing)' style='marker:none'",0u},
        {"marker='url(#m)'","marker-end='none'",1u},{"marker='none'","marker-start='url(#m)'",1u}
    };
    for (unsigned i = 0; i < sizeof(marker_styles)/sizeof(*marker_styles); ++i) for (unsigned separate = 0; separate < 2u; ++separate) {
    it("inherits marker declarations while retaining definition paint and document ownership case=%u separate=%u",i,separate) {
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' color='red' fill='none' {}><path d='M64 -768H192' {}/></g><defs><g fill='blue'><marker id='m' markerUnits='userSpaceOnUse' markerWidth='64' markerHeight='64'><rect width='64' height='64'/></marker></g></defs><rect id='glyph3' x='64' y='-640' width='64' height='64' fill='red'/></svg>",marker_styles[i].parent,marker_styles[i].child); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),true,3,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)(marker_styles[i].width ? 2u : 1u)); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        if (marker_styles[i].width) { check_equal(c[0].glyph_w,marker_styles[i].width); const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t blue[] = {0,0,255,255}; check_equal(p,blue,4u); }
        const uint8_t *p = atlas.pixels+((size_t)c[count-1u].glyph_y*atlas.width+c[count-1u].glyph_x)*4u; const uint8_t red[] = {255,0,0,255}; check_equal(p,red,4u);
    }
    }
    for (unsigned foreground = 0; foreground < 2u; ++foreground) {
    it("restores the root viewport after marker gradient evaluation foreground=%u",foreground) {
        const char *stops = foreground ? TEST_SVG_LINEAR_CURRENT : TEST_SVG_LINEAR_FIXED;
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -768H192' fill='none' marker-start='url(#m)'/><marker id='m' markerUnits='userSpaceOnUse' markerWidth='64' markerHeight='64'><rect width='64' height='64' fill='url(#p)'/></marker><linearGradient id='p' gradientUnits='userSpaceOnUse' x2='100%'>{}</linearGradient><rect id='glyph3' x='64' y='-768' width='64' height='64' fill='url(#p)'/></svg>",stops); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,3,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        for (unsigned glyph = 0; glyph < 2u; ++glyph) {
            const uint8_t *p = atlas.pixels+((size_t)(c[glyph].glyph_y+(foreground ? c[glyph].glyph_h : 0u))*atlas.width+c[glyph].glyph_x)*4u;
            const uint8_t expected[2][2][4] = {{{128,0,128,255},{231,0,24,255}},{{128,128,128,128},{24,24,24,24}}}; check_equal(p,expected[foreground][glyph],4u);
        }
    }
    }
    for (unsigned position = 0; position < 4u; ++position) {
    it("renders inherited-independent local marker references at the selected semantic vertices position=%u",position) {
        const char *properties[] = {"marker-start","marker-mid","marker-end","marker"};
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -768H192V-640' fill='none' {}='url(#m)'/><defs><marker id='m' markerUnits='userSpaceOnUse' markerWidth='128' markerHeight='128' fill='red'><rect width='64' height='64'/></marker></defs></svg>",properties[position]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].bearing_x,(int16_t)(position == 1u || position == 2u ? 3 : 1)); check_equal(c[0].bearing_y,(int16_t)(position == 2u ? 2 : 0)); check_equal(c[0].glyph_w,position == 3u ? 3u : 1u); check_equal(c[0].glyph_h,position == 3u ? 3u : 1u);
        for (unsigned y = 0; y < c[0].glyph_h; ++y) for (unsigned x = 0; x < c[0].glyph_w; ++x) {
            uint8_t alpha = position != 3u || (y == 0u && x != 1u) || (y == 2u && x == 2u) ? 255u : 0u;
            const uint8_t expected[] = {alpha,0,0,alpha}; const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x+x)*4u; check_equal(p,expected,4u);
        }
    }
    }
    it("paints global start/end and both middle seam occurrences in the specified order") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -768H128Z M256 -768H320Z' fill='none' marker-start='url(#s)' marker-mid='url(#m)' marker-end='url(#e)'/><defs><marker id='s' markerUnits='userSpaceOnUse' markerWidth='64' markerHeight='64' fill='red' fill-opacity='.5'><rect width='64' height='64'/></marker><marker id='m' markerUnits='userSpaceOnUse' markerWidth='64' markerHeight='64' fill='blue' fill-opacity='.5'><rect width='64' height='64'/></marker><marker id='e' markerUnits='userSpaceOnUse' markerWidth='64' markerHeight='64' fill='lime' fill-opacity='.5'><rect width='64' height='64'/></marker></defs></svg>"),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,5u); check_equal(c[0].glyph_h,1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t expected[] = {64,0,128,191,0,0,128,128,0,0,0,0,0,128,64,191,0,0,128,128}; const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; check_equal(p,expected,sizeof(expected));
    }
    static const struct { const char *attributes,*rectangle,*reference; } marker_viewports[] = {
        {"markerWidth='128' markerHeight='64' viewBox='0 0 64 64'","width='64' height='64'","x='128' y='-640' width='64' height='64'"},
        {"markerWidth='128' markerHeight='64' viewBox='0 0 64 64' preserveAspectRatio='none'","width='64' height='64'","x='128' y='-640' width='128' height='64'"},
        {"markerWidth='128' markerHeight='64' viewBox='0 0 64 64' preserveAspectRatio='xMidYMid slice'","width='64' height='64'","x='128' y='-608' width='128' height='64'"},
        {"markerWidth='128' markerHeight='64' viewBox='0 0 64 64' preserveAspectRatio='none' refX='50%' refY='top'","width='64' height='64'","x='64' y='-640' width='128' height='64'"},
        {"markerWidth='128' markerHeight='64' viewBox='0 0 64 64' preserveAspectRatio='none' refX='right' refY='bottom'","width='64' height='64'","x='0' y='-704' width='128' height='64'"},
        {"markerWidth='128' markerHeight='64' refX='64'","width='192' height='128'","x='64' y='-640' width='128' height='64'"},
        {"markerWidth='128' markerHeight='64' refX='64' overflow='visible'","width='192' height='128'","x='64' y='-640' width='192' height='128'"},
        {"markerWidth='12.5%' markerHeight='6.25%'","width='192' height='128'","x='128' y='-640' width='128' height='64'"}
    };
    for (unsigned i = 0; i < sizeof(marker_viewports)/sizeof(*marker_viewports); ++i) {
    it("maps marker viewBox/reference/viewport clips to independent geometry case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M128 -640H320' fill='none' marker-start='url(#m)'/><defs><marker id='m' markerUnits='userSpaceOnUse' {} fill='red'><rect {}/></marker></defs><rect id='glyph3' fill='red' {}/></svg>",marker_viewports[i].attributes,marker_viewports[i].rectangle,marker_viewports[i].reference); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,3,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].glyph_w,c[1].glyph_w); check_equal(c[0].glyph_h,c[1].glyph_h); check_equal(c[0].bearing_x,c[1].bearing_x); check_equal(c[0].bearing_y,c[1].bearing_y);
        for (unsigned y = 0; y < c[0].glyph_h; ++y) { const uint8_t *a = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u,*b = atlas.pixels+((size_t)(c[1].glyph_y+y)*atlas.width+c[1].glyph_x)*4u; check_equal(a,b,(size_t)c[0].glyph_w*4u); }
    }
    }
    for (unsigned host = 0; host < 2u; ++host) {
    it("uses strokeWidth marker units with the correct ordinary/non-scaling geometry host=%u",host) {
        const char *reference = host ? "M128 -640H256V-576H128Z" : "M128 -640H384L448 -448H192Z";
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M0 0H128' transform='matrix(2 0 1 3 128 -640)' fill='none' stroke-width='64' {} marker-start='url(#m)'/><defs><marker id='m' markerWidth='2' markerHeight='1' overflow='visible' fill='red'><rect width='2' height='1'/></marker></defs><path id='glyph3' d='{}' fill='red'/></svg>",host ? "vector-effect='non-scaling-stroke'" : "",reference); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,3,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].glyph_w,c[1].glyph_w); check_equal(c[0].glyph_h,c[1].glyph_h); check_equal(c[0].bearing_x,c[1].bearing_x); check_equal(c[0].bearing_y,c[1].bearing_y);
        for (unsigned y = 0; y < c[0].glyph_h; ++y) { const uint8_t *a = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u,*b = atlas.pixels+((size_t)(c[1].glyph_y+y)*atlas.width+c[1].glyph_x)*4u; check_equal(a,b,(size_t)c[0].glyph_w*4u); }
    }
    }
    for (unsigned empty = 0; empty < 4u; ++empty) {
    it("keeps explicit zero marker viewport/viewBox/strokeWidth semantics empty=%u",empty) {
        const char *attributes[] = {"markerWidth='0'","markerHeight='0'","viewBox='0 0 0 64'",""};
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -768H192' fill='none' stroke-width='{}' marker='url(#m)'/><marker id='m' {}><rect width='64' height='64'/></marker></svg>",empty == 3u ? "0" : "64",attributes[empty]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)0);
    }
    }
    static const char *bad_markers[] = {
        "<path id='glyph2' marker='url(#missing)'/>","<path id='glyph2' marker='url(#r)'/><rect id='r'/>","<path id='glyph2' marker='url(https://x/m)'/>",
        "<path id='glyph2' marker='url(#m) red'/><marker id='m'/>","<rect id='glyph2'/><marker markerUnits='invalid'/>",
        "<rect id='glyph2'/><marker markerWidth='-1'/>","<rect id='glyph2'/><marker markerHeight='-1'/>","<rect id='glyph2'/><marker refX='invalid'/>",
        "<rect id='glyph2'/><marker orient='NaN'/>","<rect id='glyph2'/><marker orient='1px'/>","<rect id='glyph2'/><marker overflow='auto'/>","<rect id='glyph2'/><marker transform='scale(2)'/>",
        "<rect id='glyph2'/><marker id='m'><path marker-end='url(#m)'/></marker>",
    };
    for (unsigned i = 0; i < sizeof(bad_markers)/sizeof(*bad_markers); ++i) {
    it("rejects malformed/unsupported marker requests and reference cycles case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "{}</svg>",bad_markers[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds repeated marker expansion at the existing1024-node visit budget excess=%u",excess) {
        xml = tstr_dup(TEST_SVG_BEGIN "<path id='glyph2' fill='none' marker='url(#m)' d='M64 -768"); check_not_null(xml);
        for (unsigned i = 1; i < 511u+excess; ++i) { xml = tstr_cat(xml,"h0"); check_not_null(xml); }
        xml = tstr_cat(xml,"'/><marker id='m' markerUnits='userSpaceOnUse' markerWidth='64' markerHeight='64' fill='red'><rect width='64' height='64'/></marker></svg>"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    for (unsigned orient = 0; orient < 8u; ++orient) {
    it("matches authored marker angle/auto/reverse placements with independent rectangles orient=%u",orient) {
        const char *angles[] = {"0","auto","auto-start-reverse","90","1.5707963267948966rad","100grad",".25turn","-90deg"};
        const char *start[] = {"0","0","180","90","90","90","90","-90"},*middle[] = {"0","45","45","90","90","90","90","-90"},*end[] = {"0","90","90","90","90","90","90","-90"};
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M128 -640H320V-448' fill='none' marker='url(#m)'/><defs><marker id='m' markerUnits='userSpaceOnUse' markerWidth='128' markerHeight='64' overflow='visible' orient='{}' fill='red'><rect width='128' height='64'/></marker></defs><g id='glyph3' fill='red'><rect width='128' height='64' transform='translate(128 -640) rotate({})'/><rect width='128' height='64' transform='translate(320 -640) rotate({})'/><rect width='128' height='64' transform='translate(320 -448) rotate({})'/></g></svg>",angles[orient],start[orient],middle[orient],end[orient]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,3,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].glyph_w,c[1].glyph_w); check_equal(c[0].glyph_h,c[1].glyph_h); check_equal(c[0].bearing_x,c[1].bearing_x); check_equal(c[0].bearing_y,c[1].bearing_y);
        for (unsigned y = 0; y < c[0].glyph_h; ++y) { const uint8_t *a = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u,*b = atlas.pixels+((size_t)(c[1].glyph_y+y)*atlas.width+c[1].glyph_x)*4u; check_equal(a,b,(size_t)c[0].glyph_w*4u); }
    }
    }
    static const char *bad_dashes[] = {"stroke-dasharray=''","stroke-dasharray='1,'","stroke-dasharray=',1'","stroke-dasharray='1,,2'","stroke-dasharray='1px2px'","stroke-dasharray='1%2%'","stroke-dasharray='-1 2'","stroke-dasharray='1em 2'","stroke-dasharray='NaN'","stroke-dasharray='inherit none'","stroke-dashoffset='NaN'","stroke-dashoffset='1 2'","pathLength='-1'","pathLength='1px'"};
    for (unsigned i = 0; i < sizeof(bad_dashes)/sizeof(*bad_dashes); ++i) {
    it("rejects malformed dash declarations and path calibration case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -736H320' stroke='red' stroke-width='64' {}/></svg>",bad_dashes[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    static const char *capacity_dashes[] = {"stroke-dasharray='1e-300 64'","stroke-dasharray='1e-400 64'","stroke-dasharray='64 64' stroke-dashoffset='-1e-300'","stroke-dasharray='64 64' pathLength='1e-300'","stroke-dasharray='1e-300 6.25%' stroke-dashoffset='1' pathLength='0'","stroke-dasharray='6.25% 6.25%' stroke-dashoffset='1' pathLength='0'","stroke-dasharray='.1 .1' stroke-dashoffset='.5' pathLength='0'","stroke-dasharray='.1 .1' stroke-dashoffset='1' pathLength='0'"};
    for (unsigned i = 0; i < sizeof(capacity_dashes)/sizeof(*capacity_dashes); ++i) {
    it("fails unresolved dash precision and undefined infinite phase explicitly case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -736H320' stroke='red' stroke-width='64' {}/></svg>",capacity_dashes[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    }
    /* Four source pixels; bits are independent finite on/off interval oracles.
     * Numeric values share K->infinity, while6.25% is exactly one source pixel. */
    static const struct { const char *pattern,*offset; unsigned pixels; } zero_author[] = {
        {"1 1","0",15u},{"1 1",".25",15u},{"1 1","1",0u},{"1 1","1.5",0u},
        {"1 1","2",15u},{"1 1","-.25",0u},{"1 1","-1",0u},{"1 1","-1.5",15u},
        {"1 1","-2",15u},{"1 1","256",15u},{"1 1","257",0u},{"1","1",0u},
        {"0 1","0",0u},{"1 0","0",15u},{"0 0 0","1",15u},
        {"1 6.25%","0",15u},{"1 6.25%","1",14u},{"1 6.25%","2",13u},
        {"1 6.25%","3",11u},{"1 6.25%","4",7u},{"1 6.25%","5",15u},
        {"1 6.25%","-1",15u},{"1 6.25%","6.25%",15u},
        {"1 6.25%","-6.25%",14u},{"1 6.25%","-12.5%",13u},
        {"6.25% 1","0",1u},{"6.25% 1","1",2u},{"6.25% 1","2",4u},
        {"6.25% 1","3",8u},{"6.25% 1","4",0u},{"6.25% 1","-1",0u},
        {"6.25% 1","6.25%",0u},{"6.25% 1","-6.25%",2u},
        {"1 6.25% 0","0",15u},{"1 6.25% 0","1",0u},{"1 6.25% 0","2",14u},
        {".5 .5",".5",0u},{".5 .5","1",15u},{".1 .1",".05",15u}
    };
    for (unsigned i = 0; i < sizeof(zero_author)/sizeof(*zero_author); ++i) {
    it("preserves infinite calibration ratios and finite percentage residues case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -736H320' stroke='red' stroke-width='64' pathLength='0' stroke-dasharray='{}' stroke-dashoffset='{}'/></svg>",zero_author[i].pattern,zero_author[i].offset); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)(zero_author[i].pixels ? 1u : 0u));
        if (zero_author[i].pixels) {
            unsigned first = 0u,last = 3u; while (!(zero_author[i].pixels&(1u<<first))) ++first; while (!(zero_author[i].pixels&(1u<<last))) --last;
            check_equal(c[0].bearing_x,(int16_t)(1u+first)); check_equal(c[0].bearing_y,(int16_t)0); check_equal(c[0].glyph_w,last-first+1u); check_equal(c[0].glyph_h,1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
            const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u;
            for (unsigned x = first; x <= last; ++x) { uint8_t alpha = zero_author[i].pixels&(1u<<x) ? 255u : 0u; const uint8_t expected[] = {alpha,0,0,alpha}; check_equal(p+(x-first)*4u,expected,4u); }
        }
    }
    }
    for (unsigned geometry = 0; geometry < 5u; ++geometry) for (unsigned transform = 0; transform < 2u; ++transform) for (unsigned separate = 0; separate < 2u; ++separate) {
    it("retains infinite dash curves/closed joins/zero caps through inherited style and cache geometry=%u transform=%u separate=%u",geometry,transform,separate) {
        const char *paths[] = {"M128 -704H256V-576H128Z","M64 -736Q128 -608 320 -736","M64 -736C128 -608 256 -864 320 -736","M96 -736H320","M96 -736H320"};
        const char *cap = geometry == 4u ? "square" : "round",*matrix = transform ? "matrix(1 0 .25 1 192 0)" : "matrix(1 0 0 1 0 0)";
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' fill='none' stroke='red' stroke-width='64' stroke-linecap='{}' transform='{}'><g stroke-dasharray='{}'><path pathLength='0' d='{}'/></g></g><g id='glyph3' fill='none' stroke='red' stroke-width='64' stroke-linecap='{}' transform='{}'><path d='{}'/></g></svg>",cap,matrix,geometry >= 3u ? "0 1" : "1 1",paths[geometry],cap,matrix,geometry >= 3u ? "M96 -736L96 -736" : paths[geometry]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),true,3,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].bearing_x,c[1].bearing_x); check_equal(c[0].bearing_y,c[1].bearing_y); check_equal(c[0].glyph_w,c[1].glyph_w); check_equal(c[0].glyph_h,c[1].glyph_h);
        for (unsigned y = 0; y < c[0].glyph_h; ++y) { const uint8_t *a = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u,*b = atlas.pixels+((size_t)(c[1].glyph_y+y)*atlas.width+c[1].glyph_x)*4u; for (unsigned x = 0; x < c[0].glyph_w*4u; ++x) check_within((double)a[x],(double)b[x],1.); }
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("admits64 parsed dash values and rejects the next one excess=%u",excess) {
        xml = tstr_dup(TEST_SVG_BEGIN "<line id='glyph2' x1='64' y1='-736' x2='192' y2='-736' stroke='red' stroke-width='64' stroke-dasharray='"); check_not_null(xml);
        for (unsigned i = 0; i < 64u+excess; ++i) { xml = tstr_cat(xml,"0 "); check_not_null(xml); }
        xml = tstr_cat(xml,"'/></svg>"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    it("counts all parsed declarations against the4096-value document budget excess=%u",excess) {
        xml = tstr_dup(TEST_SVG_BEGIN "<rect id='glyph2'/><defs>"); check_not_null(xml);
        for (unsigned i = 0; i < 64u+excess; ++i) {
            xml = tstr_cat(xml,"<g stroke-dasharray='"); check_not_null(xml);
            for (unsigned j = 0; j < 64u; ++j) { xml = tstr_cat(xml,"0 "); check_not_null(xml); }
            xml = tstr_cat(xml,"'/>"); check_not_null(xml);
        }
        xml = tstr_cat(xml,"</defs></svg>"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    it("admits8192 zero-dash positions and fails the next position excess=%u",excess) {
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -736H{}' stroke='red' stroke-width='64' stroke-dasharray='0 .5'/></svg>",excess ? "4160.5" : "4160"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    it("shares the stroke export point budget with generated dash contours excess=%u",excess) {
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -736H{}' stroke='red' stroke-width='64' stroke-dasharray='.5 .5'/></svg>",excess ? 4161u : 1088u); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    for (unsigned transform = 0; transform < 2u; ++transform) {
    it("measures dash distances before nonuniform/skew transforms transform=%u",transform) {
        const char *matrix = transform ? "matrix(1 0 1 1 64 -768)" : "matrix(2 0 0 1 64 -768)";
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M0 64H320' stroke='red' stroke-width='64' stroke-dasharray='64 64' transform='{}'/><g id='glyph3' fill='red' transform='{}'><rect y='32' width='64' height='64'/><rect x='128' y='32' width='64' height='64'/><rect x='256' y='32' width='64' height='64'/></g></svg>",matrix,matrix); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,3,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(c[0].glyph_w,c[1].glyph_w); check_equal(c[0].glyph_h,c[1].glyph_h);
        for (unsigned y = 0; y < c[0].glyph_h; ++y) { const uint8_t *a = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u,*b = atlas.pixels+((size_t)(c[1].glyph_y+y)*atlas.width+c[1].glyph_x)*4u; for (unsigned i = 0; i < c[0].glyph_w*4u; ++i) check_within((double)a[i],(double)b[i],1.); }
    }
    }
    for (unsigned curve = 0; curve < 2u; ++curve) {
    it("dashes closed circles and ellipses within the integration budget curve=%u",curve) {
        const char *shape[] = {"<circle id='glyph2' cx='128' cy='-704' r='64' fill='none' stroke='red' stroke-width='32' stroke-dasharray='50 30'/>","<ellipse id='glyph2' cx='192' cy='-704' rx='128' ry='64' fill='none' stroke='red' stroke-width='32' stroke-dasharray='50 30'/>"};
        xml = tstr_format(TEST_SVG_BEGIN "{}</svg>",shape[curve]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1);
    }
    }
    for (unsigned mode = 0; mode < 3u; ++mode) for (unsigned gradient = 0; gradient < 2u; ++gradient) for (unsigned reference = 0; reference < 2u; ++reference) for (unsigned foreground = 0; foreground < 2u; ++foreground) {
    it("bakes dashed solid/gradient/currentColor paints with independent opacity mode=%u gradient=%u reference=%u foreground=%u",mode,gradient,reference,foreground) {
        const char *document = mode == 2u ? test_svg_vector_document(gradient != 0u,foreground != 0u,reference != 0u) : mode ? test_svg_zero_dash_document(gradient != 0u,foreground != 0u,reference != 0u) : test_svg_dash_document(gradient != 0u,foreground != 0u,reference != 0u);
        blob = test_svg_font(vstr_from_cstr(document),true,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,3u); check_equal(c[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u;
        if (foreground) { check_equal(c[0].flags&CLEARTTY_CELL_LINEAR_COLOR,CLEARTTY_CELL_LINEAR_COLOR); p += (size_t)c[0].glyph_h*atlas.width*4u; }
        const uint8_t expected[2][2][12] = {{{128,0,0,128,0,0,0,0,128,0,0,128},{128,128,128,128,0,0,0,0,128,128,128,128}},{{112,0,16,128,0,0,0,0,48,0,80,128},{16,16,16,16,0,0,0,0,80,80,80,80}}}; check_equal(p,expected[gradient][foreground],12u);
    }
    }
    for (unsigned calibration = 0; calibration < 3u; ++calibration) {
    it("calibrates numeric dash distances with pathLength independently of percentages calibration=%u",calibration) {
        const char *patterns[] = {"25.6 25.6","6.25% 6.25%","25.6px,6.25%"};
        xml = tstr_format(TEST_SVG_BEGIN "<line id='glyph2' x1='64' y1='-736' x2='384' y2='-736' pathLength='128' stroke='red' stroke-width='64' stroke-dasharray='{}'/></svg>",patterns[calibration]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(c[0].glyph_w,5u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; for (unsigned x = 0; x < 5u; ++x) check_equal(p[x*4u+3u],(uint8_t)(x&1u ? 0u : 255u));
    }
    }
    it("calibrates numeric dash offset and resets phase under whole-path calibration") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -736H256 M64 -672H256' pathLength='192' stroke='red' stroke-width='64' stroke-dasharray='32 32' stroke-dashoffset='32'/>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(c[0].glyph_w,1u); check_equal(c[0].glyph_h,2u); check_equal(c[0].bearing_x,(int16_t)2);
    }
    for (unsigned mode = 0; mode < 3u; ++mode) {
    it("honors dash none/inherit/CSS precedence independently of offset mode=%u",mode) {
        const char *attributes[] = {"stroke-dasharray='1' stroke-dashoffset='32' style='stroke-dasharray:inherit;stroke-dashoffset:inherit'","stroke-dasharray='none'","style='stroke-dasharray:0,0'"};
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' stroke='red' stroke-width='64' stroke-dasharray='64 64'><path d='M64 -736H384' {}/></g></svg>",attributes[mode]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(c[0].glyph_w,5u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x+1u)*4u; check_equal(p[3],(uint8_t)(mode ? 255u : 0u));
    }
    }
    for (unsigned separate = 0; separate < 2u; ++separate) {
    it("keeps borrowed dash declarations valid across reuse/replacement separate=%u",separate) {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -736H384' stroke='red' stroke-width='64' stroke-dasharray='64 64'/><path id='glyph3' d='M64 -736H384' stroke='blue' stroke-width='64' stroke-dasharray='128 64'/>" TEST_SVG_END),true,3,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *a = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x+1u)*4u,*b = atlas.pixels+((size_t)c[1].glyph_y*atlas.width+c[1].glyph_x+1u)*4u; check_equal(a[3],(uint8_t)0); check_equal(b[3],(uint8_t)255); check_equal(b[2],(uint8_t)255);
    }
    }
    it("does not calibrate percentage dash offset with pathLength") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -736H384' stroke='red' stroke-width='64' pathLength='128' stroke-dasharray='25.6 25.6' stroke-dashoffset='6.25%'/>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,3u); check_equal(c[0].bearing_x,(int16_t)2);
    }
    it("admits zero pathLength when all relevant dash distances are percentages") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -736H384' stroke='red' stroke-width='64' pathLength='0' stroke-dasharray='6.25% 6.25%'/>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,5u);
    }
    for (unsigned infinite = 0; infinite < 2u; ++infinite) for (unsigned mode = 0; mode < 3u; ++mode) {
    it("preserves moveto-only and zero-length subpath phase semantics infinite=%u mode=%u",infinite,mode) {
        const char *geometry[] = {"d='M96 -736' stroke-dasharray='0 64'","d='M96 -736L96 -736' stroke-dasharray='64 64' stroke-dashoffset='96'","d='M96 -736Z' stroke-dasharray='0 64'"};
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' stroke='red' stroke-width='64' stroke-linecap='round' {} {}/></svg>",infinite ? "pathLength='0'" : "",geometry[mode]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)(mode == 2u ? 1u : 0u));
    }
    }
    for (unsigned kind = 0; kind < 6u; ++kind) {
    it("applies dash lists with numeric/px/percent/odd/all-zero semantics kind=%u",kind) {
        const char *patterns[] = {"64 64","64px, 6.25%","64","64,0,64","0,0,0","6.25% 64"};
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -736H384' stroke='red' stroke-width='64' stroke-dasharray='{}'/></svg>",patterns[kind]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,5u); check_equal(c[0].glyph_h,1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t expected[3][5] = {{255,0,255,0,255},{255,255,0,0,255},{255,255,255,255,255}}; const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u;
        for (unsigned x = 0; x < 5u; ++x) check_equal(p[x*4u+3u],expected[kind == 3u ? 1u : kind == 4u ? 2u : 0u][x]);
    }
    }
    for (unsigned offset = 0; offset < 5u; ++offset) {
    it("uses signed modulo phase including an exact dash boundary offset=%u",offset) {
        const char *values[] = {"32","-32","64","-64","192"};
        xml = tstr_format(TEST_SVG_BEGIN "<line id='glyph2' x1='64' y1='-736' x2='384' y2='-736' stroke='red' stroke-width='64' stroke-dasharray='64 64' stroke-dashoffset='{}'/></svg>",values[offset]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].glyph_w,offset < 2u ? 5u : 3u); check_equal(c[0].bearing_x,(int16_t)(offset < 2u ? 1 : 2));
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u;
        for (unsigned x = 0; x < c[0].glyph_w; ++x) check_within((double)p[x*4u+3u],offset < 2u ? 128. : x == 1u ? 0. : 255.,1.);
    }
    }
    it("restarts the same dash phase for every subpath") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -736H160 M64 -672H160' stroke='red' stroke-width='64' stroke-dasharray='64 64'/>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,1u); check_equal(c[0].glyph_h,2u);
    }
    it("joins a painted closed seam instead of adding caps at the original moveto") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<path id='glyph2' d='M128 -704H256V-576H128Z' fill='none' stroke='red' stroke-width='128' stroke-dasharray='256 256' stroke-dashoffset='64'/>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)((int)c[0].glyph_y-c[0].bearing_y)*atlas.width+(size_t)((int)c[0].glyph_x+1-c[0].bearing_x))*4u; check_equal(p[3],(uint8_t)255);
    }
    for (unsigned form = 0; form < 3u; ++form) {
    it("cuts collinear quadratic/cubic curves by arc distance rather than linear parameter form=%u",form) {
        const char *curves[] = {"M64 -736Q64 -736 320 -736","M64 -736C64 -736 64 -736 320 -736","M64 -736C64 -736 320 -736 320 -736"};
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='{}' stroke='red' stroke-width='64' stroke-dasharray='64 64'/><path id='glyph3' d='M64 -736H320' stroke='red' stroke-width='64' stroke-dasharray='64 64'/></svg>",curves[form]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,3,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(c[0].glyph_w,c[1].glyph_w); check_equal(c[0].glyph_h,c[1].glyph_h);
        for (unsigned y = 0; y < c[0].glyph_h; ++y) { const uint8_t *a = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u,*b = atlas.pixels+((size_t)(c[1].glyph_y+y)*atlas.width+c[1].glyph_x)*4u; for (unsigned i = 0; i < c[0].glyph_w*4u; ++i) check_within((double)a[i],(double)b[i],1.); }
    }
    }
    it("cuts a quadratic at its analytic half-length using original Bezier geometry") {
        /* Half length =32*sqrt(5)+16*asinh(2); the exact midpoint split has controls96,-800 and128,-800. */
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -736Q128 -864 192 -736' fill='none' stroke='red' stroke-width='32' stroke-dasharray='94.65234288285424 1000'/><path id='glyph3' d='M64 -736Q96 -800 128 -800' fill='none' stroke='red' stroke-width='32'/>" TEST_SVG_END),false,3,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(c[0].glyph_w,c[1].glyph_w); check_equal(c[0].glyph_h,c[1].glyph_h); check_equal(c[0].bearing_x,c[1].bearing_x); check_equal(c[0].bearing_y,c[1].bearing_y);
        for (unsigned y = 0; y < c[0].glyph_h; ++y) { const uint8_t *a = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u,*b = atlas.pixels+((size_t)(c[1].glyph_y+y)*atlas.width+c[1].glyph_x)*4u; for (unsigned i = 0; i < c[0].glyph_w*4u; ++i) check_within((double)a[i],(double)b[i],1.); }
    }
    for (unsigned cap = 0; cap < 3u; ++cap) {
    it("draws zero-width dash caps without inventing a tiny line cap=%u",cap) {
        const char *names[] = {"butt","round","square"}; xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -736H320' stroke='red' stroke-width='64' stroke-dasharray='0 128' stroke-linecap='{}'/></svg>",names[cap]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)(cap ? 1u : 0u));
        if (cap) { check_equal(c[0].glyph_w,4u); check_equal(c[0].glyph_h,1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; for (unsigned x = 0; x < 4u; ++x) check_within((double)p[x*4u+3u],cap == 1u ? 100. : 128.,2.); }
    }
    }
    for (unsigned cap = 0; cap < 2u; ++cap) {
    it("uses incoming/outgoing tangent directions for a zero dash at a corner cap=%u",cap) {
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M128 -640V-768H256' fill='none' stroke='red' stroke-width='64' stroke-dasharray='0 128' stroke-linecap='{}'/></svg>",cap ? "square" : "round"); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)((int)c[0].glyph_y-c[0].bearing_y)*atlas.width+(size_t)((int)c[0].glyph_x+2-c[0].bearing_x))*4u; check_equal(p[3],(uint8_t)0);
    }
    }
    it("orients square zero-width dashes along a diagonal tangent") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<path id='glyph2' d='M96 -736L224 -608' stroke='red' stroke-width='64' stroke-dasharray='0 128' stroke-linecap='square'/>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        /* A unit square rotated45 degrees covers2*sqrt(2)-2 of its central pixel. */
        const uint8_t *p = atlas.pixels+((size_t)((int)c[0].glyph_y-c[0].bearing_y)*atlas.width+(size_t)((int)c[0].glyph_x+1-c[0].bearing_x))*4u; check_within((double)p[3],211.24891681027853,2.);
    }
    it("uses normalized viewport diagonal for percentage stroke width") {
        blob = test_svg_font(vstr_from_cstr("<svg xmlns='http://www.w3.org/2000/svg' width='192' height='256'><line id='glyph2' x1='64' y1='-736' x2='192' y2='-736' stroke='currentColor' stroke-width='28.2842712474619%'/></svg>"),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,1u); check_equal(c[0].flags&CLEARTTY_CELL_LINEAR_COLOR,CLEARTTY_CELL_LINEAR_COLOR);
    }
    it("applies stroke URL replacement/inherit and independent stroke/group opacity") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<g id='glyph2' fill='none' stroke='red' stroke-width='64' stroke-opacity='.5' opacity='.5'><path d='M64 -736H192' stroke='url(#missing)' stroke-width='32' stroke-opacity='1' stroke-linecap='square' style='stroke:inherit;stroke-width:inherit;stroke-opacity:inherit;stroke-linecap:inherit'/></g>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {64,0,0,64}; check_equal(p,expected,4u);
    }
    it("paints fill then stroke with separate alpha before element opacity") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='red' stroke='blue' stroke-width='128' stroke-opacity='.5' opacity='.5'/>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+1u)*atlas.width+c[0].glyph_x+1u)*4u; const uint8_t expected[] = {64,0,64,128}; check_equal(p,expected,4u);
    }
    it("uses raw shape bounds for object gradient strokes") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='128' y='-704' width='128' height='128' fill='none' stroke='url(#p)' stroke-width='128'/><linearGradient id='p'>" TEST_SVG_LINEAR_FIXED "</linearGradient>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(c[0].glyph_w,4u); check_equal(c[0].glyph_h,4u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {255,0,0,255,191,0,64,255,64,0,191,255,0,0,255,255}; check_equal(p,expected,16u);
    }
    it("excludes stroke extent from object clip bounds") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='128' y='-704' width='128' height='128' fill='none' stroke='red' stroke-width='128' clip-path='url(#c)'/><clipPath id='c' clipPathUnits='objectBoundingBox'><rect width='.5' height='1'/></clipPath>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,1u); check_equal(c[0].glyph_h,2u); check_equal(c[0].bearing_x,(int16_t)2); check_equal(c[0].bearing_y,(int16_t)1);
    }
    for (unsigned separate = 0; separate < 2u; ++separate) {
    it("retains open/closed contour metadata and stroke URLs across document replacement separate=%u",separate) {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<line id='glyph2' x1='64' y1='-736' x2='192' y2='-736' stroke='url(#p)' stroke-width='64'/><rect id='glyph3' x='64' y='-768' width='128' height='128' fill='none' stroke='url(#p)' stroke-width='64'/><linearGradient id='p' href='#base'/><linearGradient id='base' gradientUnits='userSpaceOnUse'><stop stop-color='red'/></linearGradient>" TEST_SVG_END),true,3,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,1u); check_equal(c[1].glyph_w,4u); check_equal(c[1].glyph_h,4u);
    }
    }
    for (unsigned curve = 0; curve < 3u; ++curve) {
    it("strokes quadratic/cubic/arc geometry curve=%u",curve) {
        const char *paths[] = {"M64 -736Q128 -864 192 -736","M64 -736C64 -864 192 -864 192 -736","M64 -736A64 64 0 0 1 192 -736"};
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' fill='none' stroke='red' stroke-width='32' d='{}'/></svg>",paths[curve]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_true(c[0].glyph_w >= 2u); check_true(c[0].glyph_h >= 2u);
    }
    }
    for (unsigned transform = 0; transform < 6u; ++transform) for (unsigned cap = 0; cap < 3u; ++cap) for (unsigned dash = 0; dash < 5u; ++dash) for (unsigned separate = 0; separate < 2u; ++separate) {
    it("strokes and dashes in host space under author transforms transform=%u cap=%u dash=%u separate=%u",transform,cap,dash,separate) {
        const char *matrices[] = {"matrix(2 0 0 1 64 -768)","matrix(1 0 1 1 64 -768)","matrix(0 1 -2 0 256 -768)","matrix(-1 0 0 2 256 -768)","matrix(2 1 1 1 64 -768)","matrix(1 0 0 1 -999936 -768)"};
        const char *references[] = {"M64 -704H320","M128 -704H256","M128 -768V-640","M256 -640H128","M128 -704L384 -576","M64 -704H192"};
        const char *caps[] = {"butt","round","square"},*dashes[] = {"","stroke-dasharray='64 64'","stroke-dasharray='6.25% 6.25%' stroke-dashoffset='-6.25%'","stroke-dasharray='32 32' pathLength='128'","stroke-dasharray='1 6.25%' stroke-dashoffset='2' pathLength='0'"};
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='{}' transform='{}' vector-effect='non-scaling-stroke' fill='none' stroke='red' stroke-width='64' stroke-linecap='{}' {}/><path id='glyph3' d='{}' fill='none' stroke='red' stroke-width='64' stroke-linecap='{}' {}/></svg>",transform == 5u ? "M1000000 64H1000128" : "M0 64H128",matrices[transform],caps[cap],dashes[dash],references[transform],caps[cap],dashes[dash]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),true,3,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].glyph_w,c[1].glyph_w); check_equal(c[0].glyph_h,c[1].glyph_h); check_equal(c[0].bearing_x,c[1].bearing_x); check_equal(c[0].bearing_y,c[1].bearing_y);
        for (unsigned y = 0; y < c[0].glyph_h; ++y) { const uint8_t *a = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u,*b = atlas.pixels+((size_t)(c[1].glyph_y+y)*atlas.width+c[1].glyph_x)*4u; check_equal(a,b,(size_t)c[0].glyph_w*4u); }
    }
    }
    for (unsigned geometry = 0; geometry < 5u; ++geometry) for (unsigned cap = 0; cap < 2u; ++cap) for (unsigned dash = 0; dash < 2u; ++dash) {
    it("preserves host Beziers/closed joins and directed zero dash caps geometry=%u cap=%u dash=%u",geometry,cap,dash) {
        const char *local[] = {"M0 0Q0 128 128 128","M0 0C0 128 128 128 128 0","M0 0H128V128H0Z","M0 0L0 0","M0 0Z"};
        const char *reference[] = {"M64 -768Q192 -640 448 -640","M64 -768C192 -640 448 -640 320 -768","M64 -768H320L448 -640H192Z","M64 -768L64 -768","M64 -768Z"};
        const char *cap_name = cap ? "square" : "round",*dash_attr = dash ? "stroke-dasharray='0 128'" : "";
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='{}' transform='matrix(2 0 1 1 64 -768)' vector-effect='non-scaling-stroke' fill='none' stroke='red' stroke-width='64' stroke-linecap='{}' {}/><path id='glyph3' d='{}' fill='none' stroke='red' stroke-width='64' stroke-linecap='{}' {}/></svg>",local[geometry],cap_name,dash_attr,reference[geometry],cap_name,dash_attr); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,3,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].glyph_w,c[1].glyph_w); check_equal(c[0].glyph_h,c[1].glyph_h); check_equal(c[0].bearing_x,c[1].bearing_x); check_equal(c[0].bearing_y,c[1].bearing_y);
        for (unsigned y = 0; y < c[0].glyph_h; ++y) { const uint8_t *a = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u,*b = atlas.pixels+((size_t)(c[1].glyph_y+y)*atlas.width+c[1].glyph_x)*4u; check_equal(a,b,(size_t)c[0].glyph_w*4u); }
    }
    }
    for (unsigned root_transform = 0; root_transform < 2u; ++root_transform) for (unsigned percent = 0; percent < 2u; ++percent) for (unsigned doubled = 0; doubled < 2u; ++doubled) {
    it("keeps author viewBox/root scale outside the host stroke and font pixels outside artwork root=%u percent=%u doubled=%u",root_transform,percent,doubled) {
        const char *path = root_transform ? "M16 -176H80" : "M32 -352H160",*target_width = percent ? "12.5%" : "64";
        const char *reference_width = percent ? root_transform ? "3.125%" : "6.25%" : root_transform ? "16" : "32";
        xml = tstr_format("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 512 512' {}><path id='glyph2' d='{}' vector-effect='non-scaling-stroke' fill='none' stroke='red' stroke-width='{}' stroke-dasharray='{} {}'/><path id='glyph3' d='{}' fill='none' stroke='red' stroke-width='{}' stroke-dasharray='{} {}'/></svg>",root_transform ? "transform='scale(2)'" : "",path,target_width,target_width,target_width,path,reference_width,reference_width,reference_width); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,3,0); check_not_null(blob); unsigned length; const char *bytes = hb_blob_get_data(blob,&length); const cleartty_font_options options = {doubled ? 32u : 16u,128u,128u,8u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].glyph_w,c[1].glyph_w); check_equal(c[0].glyph_h,c[1].glyph_h); check_equal(c[0].glyph_w,doubled ? 6u : 3u); check_equal(c[0].glyph_h,2u); check_equal(c[0].bearing_x,c[1].bearing_x); check_equal(c[0].bearing_y,c[1].bearing_y);
        for (unsigned y = 0; y < c[0].glyph_h; ++y) { const uint8_t *a = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u,*b = atlas.pixels+((size_t)(c[1].glyph_y+y)*atlas.width+c[1].glyph_x)*4u; check_equal(a,b,(size_t)c[0].glyph_w*4u); }
    }
    }
    static const struct { const char *parent,*child; unsigned height; } vector_styles[] = {
        {"vector-effect='non-scaling-stroke'","",4u},
        {"vector-effect='non-scaling-stroke'","vector-effect='inherit'",2u},
        {"vector-effect='non-scaling-stroke'","vector-effect='inherit' style='vector-effect:none'",4u},
        {"vector-effect='non-scaling-stroke'","vector-effect='none' style='vector-effect:inherit'",2u},
        {"vector-effect='none'","vector-effect='none' style='vector-effect:non-scaling-stroke'",2u},
        {"vector-effect='none'","vector-effect='inherit'",4u}
    };
    for (unsigned i = 0; i < sizeof(vector_styles)/sizeof(*vector_styles); ++i) {
    it("resets the non-inherited vector effect unless CSS or attributes explicitly inherit case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' stroke='red' stroke-width='128' {}><path d='M0 0H64' transform='matrix(2 0 0 2 64 -704)' {}/></g></svg>",vector_styles[i].parent,vector_styles[i].child); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_h,vector_styles[i].height);
    }
    }
    for (unsigned singular = 0; singular < 3u; ++singular) {
    it("does not display an exactly singular non-scaling stroke transform case=%u",singular) {
        const char *matrices[] = {"scale(0)","matrix(1 1 1 1 64 -768)","scale(1 0)"};
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M0 0H128V128Z' transform='{}' fill='none' stroke='red' stroke-width='64' vector-effect='non-scaling-stroke'/></svg>",matrices[singular]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)0);
    }
    }
    for (unsigned i = 0; i < 3u; ++i) {
    it("fails unresolved host geometry and determinant precision explicitly case=%u",i) {
        const char *matrices[] = {"scale(.000001)","scale(1e-200)","matrix(1e-160 1e-160 1e-160 1.000000000000001e-160 0 0)"};
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M0 0H128' transform='{}' fill='none' stroke='red' stroke-width='64' vector-effect='non-scaling-stroke'/></svg>",matrices[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    }
    for (unsigned clip = 0; clip < 2u; ++clip) for (unsigned order = 0; order < 2u; ++order) for (unsigned foreground = 0; foreground < 2u; ++foreground) {
    it("preserves object gradient coordinates and clip/paint isolation for host strokes clip=%u order=%u foreground=%u",clip,order,foreground) {
        const char *stops = foreground ? "<stop stop-color='currentColor' stop-opacity='.25'/><stop offset='1' stop-color='currentColor'/>" : "<stop stop-color='red'/><stop offset='1' stop-color='blue'/>";
        const char *stroke = foreground ? "currentColor" : "blue",*paint_order = order ? "stroke" : "normal",*clipping = clip ? "clip-path='url(#c)'" : "";
        xml = tstr_format(TEST_SVG_BEGIN "<defs><linearGradient id='p'>{}</linearGradient><clipPath id='c'><rect x='64' y='-768' width='64' height='256'/></clipPath></defs><g id='glyph2' opacity='.5' {}><path d='M32 -704H96V-576H32Z' transform='scale(2 1)' vector-effect='non-scaling-stroke' fill='url(#p)' stroke='{}' stroke-width='64' stroke-opacity='.25' paint-order='{}'/></g><g id='glyph3' opacity='.5' {}><path d='M64 -704H192V-576H64Z' fill='url(#p)' stroke='{}' stroke-width='64' stroke-opacity='.25' paint-order='{}'/></g></svg>",stops,clipping,stroke,paint_order,clipping,stroke,paint_order); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,3,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].glyph_w,c[1].glyph_w); check_equal(c[0].glyph_h,c[1].glyph_h); check_equal(c[0].bearing_x,c[1].bearing_x); check_equal(c[0].bearing_y,c[1].bearing_y); check_equal(c[0].flags,c[1].flags);
        for (unsigned y = 0; y < c[0].glyph_h*(foreground ? 2u : 1u); ++y) { const uint8_t *a = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u,*b = atlas.pixels+((size_t)(c[1].glyph_y+y)*atlas.width+c[1].glyph_x)*4u; check_equal(a,b,(size_t)c[0].glyph_w*4u); }
    }
    }
    static const char *bad_strokes[] = {
        "stroke-width='-1'","stroke-linecap='triangle'","stroke-linejoin='arcs bevel'","stroke-miterlimit='.5'",
        "stroke-width='1em'","stroke-opacity='NaN'","stroke-dasharray='1 -2'","stroke-dashoffset='1em'",
        "vector-effect='non-scaling-unknown'","paint-order='stroke stroke'","stroke='context-stroke red'",
        "stroke='url(#missing)'","stroke='url(#glyph2)'","stroke='url(#p) red'"
    };
    for (unsigned i = 0; i < sizeof(bad_strokes)/sizeof(*bad_strokes); ++i) {
    it("rejects malformed or not-yet-supported stroke requests case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' stroke='red' {}/></svg>",bad_strokes[i]); check_not_null(xml);
        /* The last four cases supply their own stroke attribute. */
        if (i >= 10u) { tstr_free(xml); xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' {}/></svg>",bad_strokes[i]); check_not_null(xml); }
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    static const struct { const char *value; bool stroke_first; } orders[] = {
        {"normal",false},{"fill",false},{"stroke",true},{"markers",false},
        {"fill stroke",false},{"fill markers",false},{"stroke fill",true},
        {"stroke markers",true},{"markers fill",false},{"markers stroke",true},
        {"fill stroke markers",false},{"fill markers stroke",false},
        {"stroke fill markers",true},{"stroke markers fill",true},
        {"markers fill stroke",false},{"markers stroke fill",true}
    };
    for (unsigned order = 0; order < sizeof(orders)/sizeof(*orders); ++order) for (unsigned css = 0; css < 2u; ++css) {
    it("composites every complete/partial paint order before isolated opacity order=%u css=%u",order,css) {
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='128' y='-704' width='128' height='128' fill='red' stroke='blue' stroke-width='128' fill-opacity='.5' stroke-opacity='.25' opacity='.5' {}='{}{}'/></svg>",css ? "style" : "paint-order",css ? "paint-order:" : "",orders[order].value); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,4u); check_equal(c[0].glyph_h,4u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        for (unsigned y = 0; y < 4u; ++y) for (unsigned x = 0; x < 4u; ++x) {
            bool inside = x > 0u && x < 3u && y > 0u && y < 3u;
            const uint8_t expected[] = {inside ? (orders[order].stroke_first ? 64u : 48u) : 0u,0,inside ? (orders[order].stroke_first ? 16u : 32u) : 32u,inside ? 80u : 32u};
            const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x+x)*4u; check_equal(p,expected,4u);
        }
    }
    }
    for (unsigned order = 0; order < sizeof(orders)/sizeof(*orders); ++order) {
    it("composites all three marker/fill/stroke stages before isolated opacity order=%u",order) {
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -704H192V-576H64Z' fill='red' fill-opacity='.5' stroke='blue' stroke-width='128' stroke-opacity='.25' marker-start='url(#m)' opacity='.5' paint-order='{}'/><defs><marker id='m' markerUnits='userSpaceOnUse' markerWidth='64' markerHeight='64' fill='lime' fill-opacity='.5'><rect width='64' height='64'/></marker></defs></svg>",orders[order].value); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t colors[16][3] = {{24,64,16},{24,64,16},{32,64,8},{48,24,32},{24,64,16},{24,48,32},{32,64,8},{64,32,8},{48,24,32},{64,24,16},{24,64,16},{24,48,32},{32,64,8},{64,32,8},{48,24,32},{64,24,16}};
        const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+1u)*atlas.width+c[0].glyph_x+1u)*4u; check_equal(p,colors[order],3u); check_equal(p[3],(uint8_t)104u);
    }
    }
    static const char *bad_orders[] = {"","normal fill","inherit stroke","fill fill","stroke markers stroke","fill,stroke","fillstroke","background","Fill","markers fill stroke markers"};
    for (unsigned i = 0; i < sizeof(bad_orders)/sizeof(*bad_orders); ++i) {
    it("rejects invalid paint order grammar case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' width='64' height='64' paint-order='{}'/></svg>",bad_orders[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    static const struct { const char *parent,*child; bool first; } inherited_orders[] = {
        {"stroke","",true},{"stroke","paint-order='normal'",false},
        {"stroke","paint-order='fill' style='paint-order:inherit'",true},
        {"fill","paint-order='stroke' style='paint-order:normal'",false},
        {"fill","paint-order='normal' style='paint-order:inherit'",false},
        {"normal","paint-order='normal' style='paint-order:markers stroke'",true},
        {"stroke","style='paint-order:fill'",false},{"stroke","paint-order='inherit'",true}
    };
    for (unsigned i = 0; i < sizeof(inherited_orders)/sizeof(*inherited_orders); ++i) for (unsigned separate = 0; separate < 2u; ++separate) {
    it("applies inherited paint order and CSS override across document reuse case=%u separate=%u",i,separate) {
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' fill='red' stroke='blue' stroke-width='128' fill-opacity='.5' stroke-opacity='.25' opacity='.5' paint-order='{}'><rect x='128' y='-704' width='128' height='128' {}/></g><rect id='glyph3' x='128' y='-704' width='128' height='128' fill='red' stroke='blue' stroke-width='128' fill-opacity='.5' stroke-opacity='.25' opacity='.5' paint-order='normal'/></svg>",inherited_orders[i].parent,inherited_orders[i].child); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),true,3,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        for (unsigned glyph = 0; glyph < 2u; ++glyph) { const uint8_t *p = atlas.pixels+((size_t)(c[glyph].glyph_y+1u)*atlas.width+c[glyph].glyph_x+1u)*4u; bool first = glyph == 0u && inherited_orders[i].first; const uint8_t expected[] = {first ? 64u : 48u,0,first ? 16u : 32u,80}; check_equal(p,expected,4u); }
    }
    }
    for (unsigned form = 0; form < 4u; ++form) for (unsigned separate = 0; separate < 2u; ++separate) {
    it("matches explicitly ordered shapes for gradients/dashes/clips/transforms form=%u separate=%u",form,separate) {
        const char *matrix = form ? "matrix(1 0 .25 1 192 0)" : "matrix(1 0 0 1 0 0)",*clip = form >= 2u ? "clip-path='url(#c)'" : "",*dash = form&1u ? "stroke-dasharray='64 64'" : "";
        const char *stops = form == 3u ? "<stop stop-color='currentColor' stop-opacity='.25'/><stop offset='1' stop-color='currentColor'/>" : "<stop stop-color='red'/><stop offset='1' stop-color='blue'/>";
        const char *fill = form == 1u ? "red" : "url(#p)",*stroke = form ? "url(#p)" : "blue";
        xml = tstr_format(TEST_SVG_BEGIN "<defs><linearGradient id='p'>{}</linearGradient><clipPath id='c'><rect x='128' y='-768' width='128' height='256'/></clipPath></defs><g id='glyph2' opacity='.5' transform='{}' {}><rect x='128' y='-704' width='128' height='128' fill='{}' fill-opacity='.5' stroke='{}' stroke-width='128' stroke-opacity='.25' paint-order='stroke' {}/></g><g id='glyph3' opacity='.5' transform='{}' {}><rect x='128' y='-704' width='128' height='128' fill='none' stroke='{}' stroke-width='128' stroke-opacity='.25' {}/><rect x='128' y='-704' width='128' height='128' fill='{}' fill-opacity='.5'/></g></svg>",stops,matrix,clip,fill,stroke,dash,matrix,clip,stroke,dash,fill); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),true,3,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].glyph_w,c[1].glyph_w); check_equal(c[0].glyph_h,c[1].glyph_h); check_equal(c[0].bearing_x,c[1].bearing_x); check_equal(c[0].bearing_y,c[1].bearing_y); check_equal(c[0].flags,c[1].flags);
        for (unsigned y = 0; y < c[0].glyph_h*(form == 3u ? 2u : 1u); ++y) { const uint8_t *a = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u,*b = atlas.pixels+((size_t)(c[1].glyph_y+y)*atlas.width+c[1].glyph_x)*4u; check_equal(a,b,(size_t)c[0].glyph_w*4u); }
    }
    }
    static const char *capacity_strokes[] = {"stroke-width='1e-300'","stroke-width='10000000'","stroke-miterlimit='32768'","stroke-width='1e-400'","stroke-width='1' transform='scale(.000001)'"};
    for (unsigned i = 0; i < sizeof(capacity_strokes)/sizeof(*capacity_strokes); ++i) {
    it("rejects stroke numeric overflow/underflow domains without changing the requested stroke case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -736H192' fill='none' stroke='red' {}/></svg>",capacity_strokes[i]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    }
    it("rejects a nonzero implicit closing segment below stroke precision") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -736H192L64.000001 -736Z' fill='none' stroke='red' stroke-width='64'/>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    for (unsigned mode = 0; mode < 4u; ++mode) {
    it("keeps no-stroke/zero-width/degenerate-object-gradient semantics explicit mode=%u",mode) {
        const char *attrs[] = {"stroke='red' stroke-width='0'","stroke='url(#missing)' style='stroke:none'","stroke='red' style='stroke:inherit'","stroke='url(#p)'"};
        xml = tstr_format(TEST_SVG_BEGIN "<line id='glyph2' x1='64' y1='-736' x2='192' y2='-736' {}/><linearGradient id='p'><stop stop-color='red'/></linearGradient></svg>",attrs[mode]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)0);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("admits the zero-length-cap point budget and fails the next contour excess=%u",excess) {
        xml = tstr_dup(TEST_SVG_BEGIN "<path id='glyph2' fill='none' stroke='red' stroke-width='64' stroke-linecap='round' d='"); check_not_null(xml);
        for (unsigned i = 0; i < 334u+excess; ++i) { xml = tstr_cat(xml,"M96 -736L96 -736 "); check_not_null(xml); }
        xml = tstr_cat(xml,"'/></svg>"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    it("charges continuous stroke source work across repeated instances excess=%u",excess) {
        xml = tstr_dup(TEST_SVG_BEGIN "<defs><path id='s' d='M64 -736H192"); check_not_null(xml);
        for (unsigned i = 0; i < 9998u; ++i) { xml = tstr_cat(xml,"L192 -736"); check_not_null(xml); }
        xml = tstr_cat(xml,"'/></defs><g id='glyph2' fill='none' stroke='red' stroke-width='64'>"); check_not_null(xml);
        for (unsigned i = 0; i < (excess ? 28u : 24u); ++i) { xml = tstr_cat(xml,"<use href='#s'/>"); check_not_null(xml); }
        xml = tstr_cat(xml,"</g></svg>"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    it("does not use a clip to bypass the source stroke atlas bounds") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<path id='glyph2' d='M0 -64H8192' fill='none' stroke='red' stroke-width='128' stroke-linecap='square' clip-path='url(#c)'/><clipPath id='c'><rect width='1' height='1'/></clipPath>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    for (unsigned form = 0; form < 4u; ++form) {
    it("distinguishes explicit closure and open polyline caps form=%u",form) {
        const char *geometry[] = {"<path d='M128 -768H384V-512'/>","<path d='M128 -768H384V-512Z'/>","<polyline points='128,-768 384,-768 384,-512'/>","<polygon points='128,-768 384,-768 384,-512'/>"};
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' fill='none' stroke='red' stroke-width='64'>{}</g></svg>",geometry[form]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)((int)c[0].glyph_y+2-c[0].bearing_y)*atlas.width+(size_t)((int)c[0].glyph_x+4-c[0].bearing_x))*4u;
        if (form&1u) check_true(p[3] > 200u); else check_equal(p[3],(uint8_t)0);
    }
    }
    for (unsigned join = 0; join < 4u; ++join) {
    it("applies miter/round/bevel joins and the SVG miter limit join=%u",join) {
        const char *names[] = {"miter","round","bevel","miter"};
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M128 -640V-768H256' fill='none' stroke='red' stroke-width='128' stroke-linejoin='{}' stroke-miterlimit='{}'/></svg>",names[join],join == 3u ? 1u : 4u); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)((int)c[0].glyph_y-1-c[0].bearing_y)*atlas.width+(size_t)((int)c[0].glyph_x+1-c[0].bearing_x))*4u; const double expected[] = {255.,200.,128.,128.}; check_within((double)p[3],expected[join],2.);
    }
    }
    for (unsigned transform = 0; transform < 4u; ++transform) {
    it("strokes in local coordinates before anisotropic/skew/rotation/reflection transforms transform=%u",transform) {
        const char *matrices[] = {"matrix(2 0 0 1 64 -768)","matrix(1 0 1 1 64 -768)","matrix(0 1 -2 0 256 -768)","matrix(-1 0 0 2 256 -768)"};
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M0 64H128' fill='none' stroke='red' stroke-width='64' transform='{}'/><rect id='glyph3' x='0' y='32' width='128' height='64' fill='red' transform='{}'/></svg>",matrices[transform],matrices[transform]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,3,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].glyph_w,c[1].glyph_w); check_equal(c[0].glyph_h,c[1].glyph_h); check_equal(c[0].bearing_x,c[1].bearing_x); check_equal(c[0].bearing_y,c[1].bearing_y);
        for (unsigned y = 0; y < c[0].glyph_h; ++y) { const uint8_t *a = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u,*b = atlas.pixels+((size_t)(c[1].glyph_y+y)*atlas.width+c[1].glyph_x)*4u; for (unsigned i = 0; i < c[0].glyph_w*4u; ++i) check_within((double)a[i],(double)b[i],1.); }
    }
    }
    for (unsigned cap = 0; cap < 3u; ++cap) for (unsigned form = 0; form < 5u; ++form) {
    it("handles actual zero-length paths separately from moveto and degenerate primitives cap=%u form=%u",cap,form) {
        const char *names[] = {"butt","round","square"},*geometry[] = {"<path d='M96 -736'/>","<path d='M96 -736L96 -736'/>","<path d='M96 -736Z'/>","<rect x='96' y='-736' width='0' height='128'/>","<circle cx='96' cy='-736' r='0'/>"};
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' fill='none' stroke='red' stroke-width='64' stroke-linecap='{}'>{}</g></svg>",names[cap],geometry[form]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK);
        bool ink = cap != 0u && (form == 1u || form == 2u); check_equal(count,(size_t)(ink ? 1u : 0u));
        if (ink) { check_equal(c[0].glyph_w,1u); check_equal(c[0].glyph_h,1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; check_within((double)p[3],cap == 1u ? 200. : 255.,2.); }
    }
    }
    for (unsigned cap = 1; cap < 3u; ++cap) {
    it("unions zero-length caps with an existing closed stroke without cancelling winding cap=%u",cap) {
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -768H192V-640H64Z M128 -768L128 -768' fill='none' stroke='red' stroke-width='64' stroke-linecap='{}'/><path id='glyph3' d='M64 -768H192V-640H64Z' fill='none' stroke='red' stroke-width='64'/></svg>",cap == 1u ? "round" : "square"); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,3,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].glyph_w,c[1].glyph_w); check_equal(c[0].glyph_h,c[1].glyph_h);
        /* Both half-pixel edges remain covered; opposite winding would cut a hole. */
        for (unsigned x = 1; x < 3u; ++x) { const uint8_t *a = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x+x)*4u; check_true(a[3] >= 128u); }
    }
    }
    for (unsigned gradient = 0; gradient < 2u; ++gradient) for (unsigned reference = 0; reference < 2u; ++reference) for (unsigned foreground = 0; foreground < 2u; ++foreground) {
    it("paints inherited direct/use continuous strokes with gradients/opacity gradient=%u reference=%u foreground=%u",gradient,reference,foreground) {
        blob = test_svg_font(vstr_from_cstr(test_svg_stroke_document(gradient != 0u,foreground != 0u,reference != 0u)),true,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u;
        if (foreground) { check_equal(c[0].flags&CLEARTTY_CELL_LINEAR_COLOR,CLEARTTY_CELL_LINEAR_COLOR); p += (size_t)c[0].glyph_h*atlas.width*4u; }
        const uint8_t expected[2][2][8] = {{{128,0,0,128,64,0,0,64},{128,128,128,128,64,64,64,64}},{{96,0,32,128,16,0,48,64},{32,32,32,32,48,48,48,48}}}; check_equal(p,expected[gradient][foreground],8u);
    }
    }
    for (unsigned cap = 0; cap < 2u; ++cap) {
    it("honors butt/square caps for line geometry with default fill cap=%u",cap) {
        xml = tstr_format(TEST_SVG_BEGIN "<line id='glyph2' x1='64' y1='-736' x2='192' y2='-736' stroke='#804020' stroke-width='64' stroke-linecap='{}'/></svg>",cap ? "square" : "butt"); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,cap ? 4u : 2u); check_equal(c[0].glyph_h,1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[2][4] = {{128,64,32,255},{64,32,16,128}};
        for (unsigned channel = 0; channel < 4u; ++channel) check_within((double)p[channel],(double)expected[cap][channel],1.);
    }
    }
    it("intersects independently antialiased clip edges before group opacity") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<g id='glyph2' opacity='.5' clip-path='url(#c)'><rect x='64' y='-768' width='128' height='128' fill='red'/><rect x='64' y='-768' width='128' height='128' fill='red'/></g><clipPath id='c' clip-path='url(#n)'><rect x='64' y='-768' width='96' height='128'/></clipPath><clipPath id='n'><rect x='64' y='-768' width='96' height='128'/></clipPath>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {128,0,0,128,32,0,0,32}; check_equal(p,expected,8u);
    }
    for (unsigned where = 0; where < 3u; ++where) {
    it("maps nested user clips in each transformed owner coordinate system where=%u",where) {
        const char *geometry[] = {
            "<clipPath id='c' transform='translate(64 -768)' clip-path='url(#n)'><rect width='256' height='128'/></clipPath>",
            "<clipPath id='c' transform='translate(64 -768)'><use href='#shape' transform='translate(64)' clip-path='url(#n)'/></clipPath><rect id='shape' x='-64' width='256' height='128'/>",
            "<clipPath id='c' transform='translate(64 -768)'><use href='#shape' transform='translate(64)'/></clipPath><rect id='shape' x='-64' width='256' height='128' transform='translate(64)' clip-path='url(#n)'/>"};
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='128' fill='red' clip-path='url(#c)'/>{}<clipPath id='n'><rect width='64' height='128'/></clipPath></svg>",geometry[where]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,1u); check_equal(c[0].bearing_x,(int16_t)(where+1u)); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {255,0,0,255}; check_equal(p,expected,4u);
    }
    }
    for (unsigned inherit = 0; inherit < 2u; ++inherit) {
    it("ignores definition ancestor clipping unless explicitly inherited inherit=%u",inherit) {
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='red' clip-path='url(#c)'/><defs clip-path='url(#empty)'><clipPath id='c' {}><rect x='64' y='-768' width='128' height='128'/></clipPath></defs><clipPath id='empty'/></svg>",inherit ? "clip-path='inherit'" : ""); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)(inherit ? 0u : 1u));
    }
    }
    for (unsigned separate = 0; separate < 2u; ++separate) {
    it("recomputes nested object clips per subject across cache replacement separate=%u",separate) {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='red' clip-path='url(#c)'/><rect id='glyph3' x='64' y='-768' width='256' height='128' fill='blue' clip-path='url(#c)'/><clipPath id='c' clipPathUnits='objectBoundingBox' clip-path='url(#n)'><rect width='1' height='1'/></clipPath><clipPath id='n' clipPathUnits='objectBoundingBox'><rect width='.5' height='1'/></clipPath>" TEST_SVG_END),true,3,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(c[0].glyph_w,1u); check_equal(c[1].glyph_w,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t expected[2][4] = {{255,0,0,255},{0,0,255,255}};
        for (unsigned i = 0; i < 2u; ++i) { const uint8_t *p = atlas.pixels+((size_t)c[i].glyph_y*atlas.width+c[i].glyph_x)*4u; check_equal(p,expected[i],4u); }
    }
    }
    for (unsigned empty = 0; empty < 4u; ++empty) {
    it("keeps empty nested geometry clipped when a degenerate object clip has no effect empty=%u",empty) {
        const char *definitions[] = {
            "<clipPath id='c' clip-path='url(#n)'><rect x='64' y='-768' width='128' height='128'/></clipPath><clipPath id='n'/>",
            "<clipPath id='c' clip-path='url(#n)'/><clipPath id='n'><rect x='64' y='-768' width='128' height='128'/></clipPath>",
            "<clipPath id='c' clip-path='url(#n)'><rect x='64' y='-768' width='0' height='128'/></clipPath><clipPath id='n' clipPathUnits='objectBoundingBox'><rect width='1' height='1'/></clipPath>",
            "<clipPath id='c'><rect x='64' y='-768' width='128' height='0' clip-path='url(#n)'/></clipPath><clipPath id='n' clipPathUnits='objectBoundingBox'><rect width='1' height='1'/></clipPath>"};
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='red' clip-path='url(#c)'/>{}</svg>",definitions[empty]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)0);
    }
    }
    static const char *bad_clip_references[] = {
        "<clipPath id='c' clip-path='url(#missing)'><rect width='128' height='128'/></clipPath>",
        "<clipPath id='c'><rect width='128' height='128' clip-path='url(#c)'/></clipPath>",
        "<clipPath id='c' clip-path='url(#n)'><rect width='128' height='128'/></clipPath><clipPath id='n' clip-path='url(#c)'/>",
        "<clipPath id='c'><use href='#shape' clip-path='url(#c)'/></clipPath><rect id='shape' width='128' height='128'/>",
        "<clipPath id='c'><use href='#shape'/></clipPath><rect id='shape' width='128' height='128' clip-path='url(#c)'/>",
        "<defs clip-path='url(#c)'><clipPath id='c' clip-path='inherit'><rect width='128' height='128'/></clipPath></defs>",
        "<defs clip-path='url(#c)'><clipPath id='c' clip-path='inherit'/></defs>",
        "<clipPath id='c'><use href='#shape' clip-path='url(#n)'/></clipPath><rect id='shape' width='128' height='128' clip-path='inherit'/><clipPath id='n' clip-path='url(#c)'/>",
        "<clipPath id='c'><rect width='128' height='128' clip-path='url(file:///blocked.svg#n)'/></clipPath>",
        "<clipPath id='c' clip-path='url(#n)'><rect/></clipPath><linearGradient id='n'/>"
    };
    for (unsigned i = 0; i < sizeof(bad_clip_references)/sizeof(*bad_clip_references); ++i) for (unsigned compound = 0; compound < 2u; ++compound) {
    it("rejects malformed explicit or inherited clip-definition cycles case=%u compound=%u",i,compound) {
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='red' clip-path='url(#{})'/>{}{}</svg>",compound ? "multi" : "c",bad_clip_references[i],compound ? "<clipPath id='multi'><use href='#s' clip-path='url(#c)'/><rect width='0' height='1'/></clipPath><rect id='s' width='128' height='128'/>" : ""); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned ancestor = 0; ancestor < 3u; ++ancestor) for (unsigned excess = 0; excess < 2u; ++excess) for (unsigned compound = 0; compound < 2u; ++compound) {
    it("counts nested clip references with content/root clips toward16 applications ancestor=%u excess=%u compound=%u",ancestor,excess,compound) {
        unsigned count = (ancestor ? 15u : 16u)+excess;
        const char *prefix[] = {
            TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' clip-path='url(#c0)'/>",
            TEST_SVG_BEGIN "<g id='glyph2' clip-path='url(#a)'><rect x='64' y='-768' width='128' height='128' clip-path='url(#c0)'/></g>",
            "<svg xmlns='http://www.w3.org/2000/svg' clip-path='url(#a)'><rect id='glyph2' x='64' y='-768' width='128' height='128' clip-path='url(#c0)'/>"};
        xml = tstr_dup(prefix[ancestor]); check_not_null(xml);
        for (unsigned i = 0; i < count; ++i) {
            xml = tstr_append_format(xml,"<clipPath id='c{}'",i); check_not_null(xml);
            if (i+1u < count) { xml = tstr_append_format(xml," clip-path='url(#c{})'",i+1u); check_not_null(xml); }
            xml = tstr_cat(xml,compound && i == 0u ? "><rect width='0' height='1'/><rect x='64' y='-768' width='128' height='128'/></clipPath>" : "><rect x='64' y='-768' width='128' height='128'/></clipPath>"); check_not_null(xml);
        }
        xml = tstr_cat(xml,"<clipPath id='a'><rect x='64' y='-768' width='128' height='128'/></clipPath></svg>"); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("counts a clipPath own clip while validating its child clip chain excess=%u",excess) {
        unsigned count = 14u+excess;
        xml = tstr_dup(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' clip-path='url(#c)'/><clipPath id='c' clip-path='url(#a)'><rect x='64' y='-768' width='128' height='128' clip-path='url(#c0)'/></clipPath><clipPath id='a'><rect x='64' y='-768' width='128' height='128'/></clipPath>"); check_not_null(xml);
        for (unsigned i = 0; i < count; ++i) {
            xml = tstr_append_format(xml,"<clipPath id='c{}'",i); check_not_null(xml);
            if (i+1u < count) { xml = tstr_append_format(xml," clip-path='url(#c{})'",i+1u); check_not_null(xml); }
            xml = tstr_cat(xml,"><rect x='64' y='-768' width='128' height='128'/></clipPath>"); check_not_null(xml);
        }
        xml = tstr_cat(xml,TEST_SVG_END); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    it("admits simultaneous nested masks within64MiB and fails the next canvas size excess=%u",excess) {
        unsigned units = (excess ? 1200u : 1024u)*64u;
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' width='{}' height='{}' clip-path='url(#c0)'/>",units,units); check_not_null(xml);
        for (unsigned i = 0; i < 16u; ++i) {
            xml = tstr_append_format(xml,"<clipPath id='c{}'",i); check_not_null(xml);
            if (i+1u < 16u) { xml = tstr_append_format(xml," clip-path='url(#c{})'",i+1u); check_not_null(xml); }
            xml = tstr_append_format(xml,"><rect width='{}' height='{}'/></clipPath>",units,units); check_not_null(xml);
        }
        xml = tstr_cat(xml,TEST_SVG_END); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob,&length); const cleartty_font_options options = {16,4096,4096,8,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    for (unsigned object = 0; object < 2u; ++object) {
    it("uses clip contents raw bounds for an independently mapped nested clip object=%u",object) {
        const char *inner[] = {"<clipPath id='n'><rect x='.25' width='.25' height='1'/></clipPath>","<clipPath id='n' clipPathUnits='objectBoundingBox'><rect width='.5' height='1'/></clipPath>"};
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='128' fill='red' clip-path='url(#c)'/><clipPath id='c' clipPathUnits='objectBoundingBox' clip-path='url(#n)'><rect width='.5' height='1' transform='translate(.25)'/></clipPath>{}</svg>",inner[object]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,1u); check_equal(c[0].bearing_x,(int16_t)2);
    }
    }
    for (unsigned override = 0; override < 2u; ++override) {
    it("inherits nested clip-rule through the use instance and admits an explicit target rule override=%u",override) {
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='256' fill='red' clip-path='url(#c)'/><clipPath id='c' clip-path='url(#n)'><rect x='64' y='-768' width='256' height='256'/></clipPath><defs clip-rule='evenodd'><clipPath id='n'><use href='#ring'/></clipPath></defs><g clip-rule='nonzero'><path id='ring' {} d='M64 -768h256v256h-256z M128 -704h128v128h-128z'/></g></svg>",override ? "clip-rule='nonzero'" : ""); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+1u)*atlas.width+c[0].glyph_x+1u)*4u; check_equal(p[3],(uint8_t)(override ? 255u : 0u));
    }
    }
    it("validates a nested outline coordinate domain even when the outer clip has no ink") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' clip-path='url(#c)'/><clipPath id='c' clip-path='url(#n)'/><clipPath id='n'><rect x='1000000000' width='128' height='128'/></clipPath>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    for (unsigned object = 0; object < 2u; ++object) for (unsigned reference = 0; reference < 2u; ++reference) for (unsigned foreground = 0; foreground < 2u; ++foreground) {
    it("intersects clip definitions/use/shape clips with group opacity object=%u reference=%u foreground=%u",object,reference,foreground) {
        blob = test_svg_font(vstr_from_cstr(test_svg_nested_clip_document(object != 0u,foreground != 0u,reference != 0u)),true,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u;
        if (foreground) { check_equal(c[0].flags&CLEARTTY_CELL_LINEAR_COLOR,CLEARTTY_CELL_LINEAR_COLOR); p += (size_t)c[0].glyph_h*atlas.width*4u; }
        const uint8_t expected[2][8] = {{128,0,0,128,64,0,0,64},{128,128,128,128,64,64,64,64}}; check_equal(p,expected[foreground],8u);
    }
    }
    for (unsigned radial = 0; radial < 2u; ++radial) for (unsigned user = 0; user < 2u; ++user) for (unsigned foreground = 0; foreground < 2u; ++foreground) {
    it("compiles cross-kind gradient template chains radial=%u user=%u foreground=%u",radial,user,foreground) {
        blob = test_svg_font(vstr_from_cstr(test_svg_template_document(radial != 0u,foreground != 0u,user != 0u)),true,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas;
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u;
        if (foreground) { check_equal(c[0].flags&CLEARTTY_CELL_LINEAR_COLOR,CLEARTTY_CELL_LINEAR_COLOR); p += (size_t)c[0].glyph_h*atlas.width*4u; }
        const uint8_t expected[2][2][8] = {{{96,0,32,128,32,0,96,128},{32,32,32,32,96,96,96,96}},{{128,0,0,128,64,0,64,128},{0,0,0,0,64,64,64,64}}};
        check_equal(p,expected[radial][foreground],8u);
    }
    }
    for (unsigned order = 0; order < 2u; ++order) {
    it("replaces template common/vector attributes with explicit initial values order=%u",order) {
        const char *receiver = "<linearGradient id='p' href='#base' gradientUnits='objectBoundingBox' gradientTransform='matrix(1 0 0 1 0 0)' spreadMethod='pad' x1='0%' x2='100%'/>",
            *source = "<linearGradient id='base' gradientUnits='userSpaceOnUse' gradientTransform='translate(64 -768)' spreadMethod='reflect' x1='32' x2='64'>" TEST_SVG_LINEAR_FIXED "</linearGradient>";
        xml = tstr_dup(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/>"); check_not_null(xml);
        xml = tstr_cat(xml,order ? source : receiver); check_not_null(xml); xml = tstr_cat(xml,order ? receiver : source); check_not_null(xml); xml = tstr_cat(xml,TEST_SVG_END); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {191,0,64,255,64,0,191,255}; check_equal(p,expected,8u);
    }
    }
    for (unsigned explicit_focus = 0; explicit_focus < 2u; ++explicit_focus) {
    it("defaults focal coordinates after template center resolution explicit_focus=%u",explicit_focus) {
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><radialGradient id='base' cx='25%' cy='25%' r='100%' {}>" TEST_SVG_LINEAR_FIXED "</radialGradient><radialGradient id='p' href='#base' cx='75%'/></svg>",explicit_focus ? "fx='25%'" : ""); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[2][8] = {{128,0,128,255,255,0,0,255},{255,0,0,255,170,0,85,255}}; check_equal(p,expected[explicit_focus],8u);
    }
    }
    for (unsigned own = 0; own < 2u; ++own) {
    it("inherits template spread unless the receiver explicitly requests pad own=%u",own) {
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='128' fill='url(#p)'/><linearGradient id='p' href='#base' {}/><linearGradient id='base' gradientUnits='userSpaceOnUse' x1='96' x2='160' spreadMethod='reflect'>" TEST_SVG_LINEAR_FIXED "</linearGradient></svg>",own ? "spreadMethod='pad'" : ""); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t red[2][4] = {{255,0,255,0},{255,0,0,0}};
        for (unsigned x = 0; x < 4u; ++x) { const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x+x)*4u; check_equal(p[0],red[own][x]); check_equal(p[2],(uint8_t)(255u-red[own][x])); }
    }
    }
    it("resolves each vector attribute from its nearest explicit template declaration") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><linearGradient id='p' href='#mid' x1='0%'/><linearGradient id='mid' href='#base' x2='50%'/><linearGradient id='base' x1='25%' x2='100%'>" TEST_SVG_LINEAR_FIXED "</linearGradient>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {128,0,128,255,0,0,255,255}; check_equal(p,expected,8u);
    }
    for (unsigned style = 0; style < 3u; ++style) {
    it("computes cloned stop declarations in receiving gradient style style=%u",style) {
        const char *stops[] = {"<stop stop-color='currentColor'/>","<stop color='lime' stop-color='inherit' stop-opacity='inherit'/>","<stop color='blue' style='stop-color:currentColor;stop-opacity:.25'/>"};
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' color='lime' x='64' y='-768' width='128' height='128' fill='url(#p)'/><linearGradient id='base' color='blue' stop-color='blue'>{}</linearGradient><linearGradient id='p' href='#base' color='red' stop-color='currentColor' stop-opacity='.5'/></svg>",stops[style]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[3][4] = {{255,0,0,255},{128,0,0,128},{0,0,64,64}}; check_equal(p,expected[style],4u);
    }
    }
    for (unsigned local = 0; local < 3u; ++local) {
    it("replaces inherited stops only when actual local stops exist local=%u",local) {
        const char *children[] = {"<title>inherited</title>","<stop stop-color='lime'/>","<stop/>"};
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><linearGradient id='p' href='#base'>{}</linearGradient><linearGradient id='base'><stop stop-color='red'/></linearGradient></svg>",children[local]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[3][4] = {{255,0,0,255},{0,255,0,255},{0,0,0,255}}; check_equal(p,expected[local],4u);
    }
    }
    for (unsigned selected = 0; selected < 3u; ++selected) {
    it("selects the gradient reference before validating the unused legacy attribute selected=%u",selected) {
        const char *attrs[] = {"xlink:href='#base'","href='#base' xlink:href='https://example.invalid/no.svg#p'","xlink:href='#missing' href='#base'"};
        xml = tstr_format("<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink'><rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><linearGradient id='p' {}/><radialGradient id='base'><stop stop-color='red'/></radialGradient></svg>",attrs[selected]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {255,0,0,255}; check_equal(p,expected,4u);
    }
    }
    it("keeps kind-specific coordinates separate while traversing a cross-kind template") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><linearGradient id='p' href='#mid'/><radialGradient id='mid' href='#base' cx='.9' cy='.9' r='1'/><linearGradient id='base' x1='25%' x2='75%'>" TEST_SVG_LINEAR_FIXED "</linearGradient>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {255,0,0,255,0,0,255,255}; check_equal(p,expected,8u);
    }
    for (unsigned separate = 0; separate < 2u; ++separate) {
    it("keeps template stop styles independent across receivers and document replacement separate=%u",separate) {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#red)'/><rect id='glyph3' x='64' y='-768' width='128' height='128' fill='url(#blue)'/><linearGradient id='base' color='lime'><stop stop-color='currentColor'/></linearGradient><linearGradient id='red' color='red' href='#base'/><linearGradient id='blue' color='blue' href='#base'/>" TEST_SVG_END),true,3,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t expected[2][4] = {{255,0,0,255},{0,0,255,255}};
        for (unsigned i = 0; i < 2u; ++i) { const uint8_t *p = atlas.pixels+((size_t)c[i].glyph_y*atlas.width+c[i].glyph_x)*4u; check_equal(p,expected[i],4u); }
    }
    }
    static const char *bad_templates[] = {
        "<linearGradient id='p' href='#missing'/>",
        "<linearGradient id='p' href='#p'/>",
        "<linearGradient id='p' href='#q'/><radialGradient id='q' href='#p'/>",
        "<linearGradient id='p' href='#glyph2'/>",
        "<linearGradient id='p' href='file:///blocked.svg#q'/>",
        "<linearGradient id='p' href='#%71'/><linearGradient id='q'/>",
        "<linearGradient id='p' href='' xlink:href='#q'/><linearGradient id='q'/>",
        "<linearGradient id='p' href='#missing' xlink:href='#q'><stop stop-color='red'/></linearGradient><linearGradient id='q'/>",
        "<radialGradient id='p' href='#q' fr='-1'/><radialGradient id='q' fx='.25'/>",
        "<linearGradient id='p' href='#q' x1='NaN'/><linearGradient id='q'/>"
    };
    for (unsigned i = 0; i < sizeof(bad_templates)/sizeof(*bad_templates); ++i) {
    it("rejects invalid template requests even with local content case=%u",i) {
        xml = tstr_format("<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink'><rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/>{}</svg>",bad_templates[i]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("admits the exact template reference depth including target stops excess=%u",excess) {
        unsigned gradients = 29u+excess;
        xml = tstr_dup(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p0)'/>"); check_not_null(xml);
        for (unsigned i = 0; i < gradients-1u; ++i) { xml = tstr_append_format(xml,"<linearGradient id='p{}' href='#p{}'/>",i,i+1u); check_not_null(xml); }
        xml = tstr_append_format(xml,"<linearGradient id='p{}'><stop stop-color='red'/></linearGradient></svg>",gradients-1u); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    it("charges shared template stops against the compiled document limit excess=%u",excess) {
        xml = tstr_dup(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#base)'/><linearGradient id='base'>"); check_not_null(xml);
        for (unsigned i = 0; i < 64u; ++i) { xml = tstr_cat(xml,"<stop stop-color='red'/>"); check_not_null(xml); }
        xml = tstr_cat(xml,"</linearGradient>"); check_not_null(xml);
        for (unsigned i = 0; i < 15u+excess; ++i) { xml = tstr_append_format(xml,"<linearGradient id='p{}' href='#base'/>",i); check_not_null(xml); }
        xml = tstr_cat(xml,TEST_SVG_END); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    it("retains empty template-chain ink without selecting the backing outline") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><linearGradient id='p' href='#q'/><radialGradient id='q'><desc>no stops</desc></radialGradient>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)0);
    }
    for (unsigned gzip = 0; gzip < 2u; ++gzip) {
    it("selects SVG over backing outline with exact sRGB geometry and preserves other glyphs gzip=%u",gzip) {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN TEST_SVG_RECT TEST_SVG_END),gzip != 0u,2u,0u); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas;
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,cells,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2u);
        check_equal(cells[0].bearing_x,(int16_t)1); check_equal(cells[0].bearing_y,(int16_t)0); check_equal(cells[0].glyph_w,2u); check_equal(cells[0].glyph_h,2u);
        check_equal(cells[1].bearing_x,(int16_t)2); check_true(cells[1].glyph_w > 2u);
        check_true((cells[0].flags&CLEARTTY_CELL_COLOR_GLYPH) != 0u); check_true((cells[0].flags&CLEARTTY_CELL_LAYERED_COLOR) == 0u);
        check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(atlas.format,CLEARTTY_ATLAS_RGBA8);
        const uint8_t *p = atlas.pixels+((size_t)cells[0].glyph_y*atlas.width+cells[0].glyph_x)*4u;
        const uint8_t expected[] = {128,64,32,255}; check_equal(p,expected,4u);
    }
    }
    static const char *shapes[] = {
        "<path d='M64 -768H192V-640H64Z'/>",
        "<path d='m64 -768 128 0 0 128 -128 0z'/>",
        "<path d='M64 -768C64 -768 192 -768 192 -768S192 -640 192 -640L64 -640Z'/>",
        "<path d='M64 -768Q128 -768 192 -768T192 -640L64 -640Z'/>",
        "<path d='M64 -768A64 64 0 01192 -768L192 -640H64Z'/>",
        "<rect x='64' y='-768' width='128' height='128' rx='16'/>",
        "<circle cx='128' cy='-704' r='64'/>","<ellipse cx='128' cy='-704' rx='64' ry='64'/>",
        "<polygon points='64,-768 192,-768 192,-640 64,-640'/>","<polyline points='64,-768 192,-768 192,-640 64,-640'/>"};
    for (unsigned i = 0; i < sizeof(shapes)/sizeof(*shapes); ++i) {
    it("rasterizes path commands and basic geometry case=%u",i) {
        xml = tstr_dup(TEST_SVG_BEGIN "<g id='glyph2' fill='red'>"); check_not_null(xml); xml = tstr_cat(xml,shapes[i]); check_not_null(xml); xml = tstr_cat(xml,"</g>" TEST_SVG_END); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text c[8];
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_true(c[0].glyph_w >= 2u); check_true(c[0].glyph_h >= 2u);
    }
    }
    it("isolates group opacity and applies inline CSS after presentation attributes") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<g id='glyph2' opacity='.5' fill='red' style='fill:rgb(0,0,255);fill-opacity:1'>"
            "<rect x='64' y='-768' width='128' height='128'/><rect x='64' y='-768' width='128' height='128'/></g>" TEST_SVG_END),false,2,0);
        check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {0,0,128,128}; check_equal(p,expected,4u);
    }
    it("retains dynamic currentColor in immutable foreground planes") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='currentColor' opacity='.5'/>" TEST_SVG_END),false,2,0);
        check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = 0xff0000ffu; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].flags&CLEARTTY_CELL_LINEAR_COLOR,CLEARTTY_CELL_LINEAR_COLOR); check_equal(c[0].flags&15u,1u); check_equal(c[0].padding[0],(uint8_t)2); check_equal(c[0].padding[1],(uint8_t)0);
        const uint8_t *base = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u,*p = base+(size_t)c[0].glyph_h*atlas.width*4u;
        const uint8_t zero[] = {0,0,0,0},expected[] = {128,128,128,128}; check_equal(base,zero,4u); check_equal(p,expected,4u);
    }
    for (unsigned shared = 0; shared < 2u; ++shared) {
    it("selects referenced IDs without applying their ancestor transforms shared-record=%u",shared) {
        blob = test_svg_font(vstr_from_cstr("<svg xmlns='http://www.w3.org/2000/svg' width='1024' height='1024' viewBox='0 0 512 512' preserveAspectRatio='none'>"
            "<defs><g transform='translate(5000 5000)' fill='blue'><rect id='glyph2' x='32' y='-384' width='64' height='64' fill='red'/><rect id='glyph3' transform='translate(32 -384) scale(2)' width='32' height='32' fill='lime'/></g></defs></svg>"),false,3,shared ? TEST_SVG_SHARED : 0);
        check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK);
        check_equal(count,(size_t)2); for (unsigned i = 0; i < 2u; ++i) { check_equal(c[i].bearing_x,(int16_t)1); check_equal(c[i].bearing_y,(int16_t)0); check_equal(c[i].glyph_w,2u); check_equal(c[i].glyph_h,2u); }
    }
    }
    for (unsigned fault = 1; fault <= TEST_SVG_PARTIAL; ++fault) {
    if (fault == TEST_SVG_SHARED) continue;
    it("rejects malformed directories or gzip without outline recovery fault=%u",fault) {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN TEST_SVG_RECT TEST_SVG_END),fault >= TEST_SVG_GZIP_CRC && fault <= TEST_SVG_GZIP_TRAILING,2,fault);
        check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned root = 0; root < 2u; ++root) {
    it("applies root transform outside viewBox and root opacity once root-id=%u",root) {
        const char *data[] = {
            "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 512 512' transform='translate(64)' opacity='.5'><rect id='glyph2' x='32' y='-384' width='64' height='64' fill='red'/></svg>",
            "<svg xmlns='http://www.w3.org/2000/svg' id='glyph2' viewBox='0 0 512 512' transform='translate(64)' opacity='.5'><rect x='32' y='-384' width='64' height='64' fill='red'/></svg>"};
        blob = test_svg_font(vstr_from_cstr(data[root]),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas;
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK);
        check_equal(c[0].bearing_x,(int16_t)2); check_equal(c[0].bearing_y,(int16_t)0); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u);
        check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; check_equal(p[3],(uint8_t)128);
    }
    }
    for (unsigned evenodd = 0; evenodd < 2u; ++evenodd) {
    it("uses the requested fill rule for nested contours evenodd=%u",evenodd) {
        const char *data[] = {
            TEST_SVG_BEGIN "<path id='glyph2' fill='red' fill-rule='nonzero' d='M64 -768h256v256h-256z M128 -704h128v128h-128z'/>" TEST_SVG_END,
            TEST_SVG_BEGIN "<path id='glyph2' fill='red' fill-rule='evenodd' d='M64 -768h256v256h-256z M128 -704h128v128h-128z'/>" TEST_SVG_END};
        blob = test_svg_font(vstr_from_cstr(data[evenodd]),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas;
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+1u)*atlas.width+c[0].glyph_x+1u)*4u; check_equal(p[3],(uint8_t)(evenodd ? 0 : 255));
    }
    }
    static const char *bad[] = {
        "<svg><rect id='glyph2'/></svg>",
        TEST_SVG_BEGIN "<rect id='glyph02'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2'/><g id='glyph2'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<path id='glyph2' d='M0 0 L1'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<path id='glyph2' d='M0 0 A1 1 0 2 1 2 2'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<path id='glyph2' d='L1 2'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' width='-1'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' width='2%%'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' style='fill: red;unknown:2'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' color='context-stroke'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' fill='url(#paint)'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<use id='glyph2' href='#a'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<image id='glyph2'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<script/>" TEST_SVG_RECT TEST_SVG_END,
        "<!DOCTYPE svg [<!ENTITY x 'hello'>]>" TEST_SVG_BEGIN TEST_SVG_RECT TEST_SVG_END,
        "<?xml-stylesheet href='file:///no'?>" TEST_SVG_BEGIN TEST_SVG_RECT TEST_SVG_END,
        "<?xml version='1.0' encoding='ISO-8859-1'?>" TEST_SVG_BEGIN TEST_SVG_RECT TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' onload='script'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' transform='translate(1,)'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' opacity='NaN'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' color-interpolation='linearRGB'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2'></svg>"
    };
    for (unsigned i = 0; i < sizeof(bad)/sizeof(*bad); ++i) {
    it("rejects malformed XML and unsupported SVG explicitly case=%u",i) {
        blob = test_svg_font(vstr_from_cstr(bad[i]),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    static const char *capacity[] = {
        TEST_SVG_BEGIN "<rect id='glyph2' x='3000000' width='128' height='128'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' width='10000' height='10000'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<path id='glyph2' d='M1e999 0'/>" TEST_SVG_END};
    for (unsigned i = 0; i < 3u; ++i) {
    it("enforces numeric and atlas capacity case=%u",i) {
        blob = test_svg_font(vstr_from_cstr(capacity[i]),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    }
    it("requires every ID in the declared glyph range") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN TEST_SVG_RECT TEST_SVG_END),false,3,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    for (unsigned mode = 0; mode < 6u; ++mode) {
    it("enforces document depth, node, point and decoded byte budgets mode=%u",mode) {
        xml = tstr_dup(TEST_SVG_BEGIN); check_not_null(xml);
        if (mode == 0u) {
            for (unsigned i = 0; i < 33u; ++i) { xml = tstr_cat(xml,"<g>"); check_not_null(xml); }
            xml = tstr_cat(xml,TEST_SVG_RECT); check_not_null(xml);
            for (unsigned i = 0; i < 33u; ++i) { xml = tstr_cat(xml,"</g>"); check_not_null(xml); }
        } else if (mode == 1u) {
            for (unsigned i = 0; i < 1024u; ++i) { xml = tstr_cat(xml,"<g/>"); check_not_null(xml); }
            xml = tstr_cat(xml,TEST_SVG_RECT); check_not_null(xml);
        } else if (mode == 2u) {
            xml = tstr_cat(xml,"<path id='glyph2' d='M0 0"); check_not_null(xml);
            for (unsigned i = 0; i < 16384u; ++i) { xml = tstr_cat(xml,"L1 1"); check_not_null(xml); }
            xml = tstr_cat(xml,"'/>"); check_not_null(xml);
        } else if (mode == 3u) {
            xml = tstr_cat(xml,"<path id='glyph2' d='"); check_not_null(xml);
            for (unsigned i = 0; i < 8193u; ++i) { xml = tstr_cat(xml,"M0 0"); check_not_null(xml); }
            xml = tstr_cat(xml,"'/>"); check_not_null(xml);
        } else {
            xml = tstr_cat(xml,TEST_SVG_RECT "<!--"); check_not_null(xml);
            for (unsigned i = 0; i < 1025u; ++i) {
                char block[1024]; memset(block,' ',sizeof(block)); xml = tstr_cat_len(xml,block,sizeof(block)); check_not_null(xml);
            }
            xml = tstr_cat(xml,"-->"); check_not_null(xml);
        }
        xml = tstr_cat(xml,TEST_SVG_END); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),mode == 5u,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    }
    for (unsigned initial = 0u; initial < 4u; ++initial) for (unsigned compressed = 0u; compressed < 2u; ++compressed) {
    it("keeps valid empty SVG2 initial geometry empty through font cache reuse initial=%u compressed=%u",initial,compressed) {
        if (initial < 2u) xml = tstr_format(TEST_SVG_BEGIN "<ellipse id='glyph2' {}/>" TEST_SVG_END,
            initial == 0u ? "" : "rx='0'");
        else {
            uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); check_not_null(uri);
            xml = tstr_format(TEST_SVG_BEGIN "<image id='glyph2' {} href='{}'/>" TEST_SVG_END,
                initial == 2u ? "width='0'" : "height='0'",uri);
        }
        check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),compressed != 0u,2u,0u); check_not_null(blob);
        check_equal(create(blob,&font),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 2u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0x40c08080) : UINT32_C(0xffa040ff);
            check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[8];
            check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
            check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)0u);
        }
    }
    }
    for (unsigned empty = 0; empty < 3u; ++empty) {
    it("preserves empty SVG ink without using its backing outline case=%u",empty) {
        const char *data[] = {TEST_SVG_BEGIN "<g id='glyph2'/>" TEST_SVG_END,
            TEST_SVG_BEGIN "<rect id='glyph2' width='128' height='128' fill='none'/>" TEST_SVG_END,
            TEST_SVG_BEGIN "<rect id='glyph2' width='128' height='128' opacity='0'/>" TEST_SVG_END};
        blob = test_svg_font(vstr_from_cstr(data[empty]),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text c[8];
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)0);
    }
    }
    static const char *uses[] = {
        TEST_SVG_BEGIN "<g id='glyph2' fill='#804020'><use href='#piece' x='32' y='-384' transform='scale(2)'/></g><defs><g transform='translate(5000)' fill='blue'><rect id='piece' width='64' height='64'/></g></defs>" TEST_SVG_END,
        "<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink'><defs><rect id='piece' width='64' height='64'/></defs><use id='glyph2' fill='#804020' xlink:href='#piece' x='32' y='-384' transform='scale(2)'/></svg>",
        TEST_SVG_BEGIN "<use id='glyph2' href='#alias' x='64' y='-768' fill='#804020'/><defs><use id='alias' href='#piece'/><rect id='piece' width='128' height='128'/></defs>" TEST_SVG_END,
        "<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink'><use id='glyph2' href='#piece' xlink:href='https://example.invalid/blocked.svg#piece' fill='#804020' x='64' y='-768'/><defs><rect id='piece' width='128' height='128'/></defs></svg>",
        "<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink'><use id='glyph2' xlink:href='#wrong' href='#piece' fill='#804020' x='64' y='-768'/><defs><rect id='wrong' fill='blue' width='256' height='256'/><rect id='piece' width='128' height='128'/></defs></svg>"
    };
    for (unsigned i = 0; i < sizeof(uses)/sizeof(*uses); ++i) {
    it("resolves local use placement, inherited styles and selected attribute case=%u",i) {
        blob = test_svg_font(vstr_from_cstr(uses[i]),(i&1u) != 0u,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas;
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1);
        check_equal(c[0].bearing_x,(int16_t)1); check_equal(c[0].bearing_y,(int16_t)0); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u);
        check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u;
        const uint8_t expected[] = {128,64,32,255}; check_equal(p,expected,4u);
    }
    }
    it("isolates use opacity around the complete referenced subtree") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<use id='glyph2' href='#piece' opacity='.5' fill='red' x='64' y='-768'/><defs><g id='piece'><rect width='128' height='128'/><rect width='128' height='128'/></g></defs>" TEST_SVG_END),false,2,0);
        check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {128,0,0,128}; check_equal(p,expected,4u);
    }
    for (unsigned separate = 0; separate < 2u; ++separate) {
    it("recomputes styles per instance and releases replaced document reference owners separate=%u",separate) {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<use id='glyph2' href='#piece' fill='currentColor'/><use id='glyph3' href='#piece' fill='lime'/><defs><rect id='piece' x='64' y='-768' width='128' height='128'/></defs>" TEST_SVG_END),true,3,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED);
        check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].flags&CLEARTTY_CELL_LINEAR_COLOR,CLEARTTY_CELL_LINEAR_COLOR); check_equal(c[0].padding[0],(uint8_t)2); check_true((c[1].flags&CLEARTTY_CELL_LAYERED_COLOR) == 0u);
        const uint8_t *p = atlas.pixels+((size_t)c[1].glyph_y*atlas.width+c[1].glyph_x)*4u; const uint8_t expected[] = {0,255,0,255}; check_equal(p,expected,4u);
    }
    }
    it("retains a target's explicit paint and treats empty referenced ink as empty") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<use id='glyph2' href='#piece' fill='red'/><use id='glyph3' href='#empty'/><defs><rect id='piece' x='64' y='-768' width='128' height='128' fill='blue'/><g id='empty'/></defs>" TEST_SVG_END),false,3,0);
        check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {0,0,255,255}; check_equal(p,expected,4u);
    }
    static const char *bad_use[] = {
        TEST_SVG_BEGIN "<use id='glyph2'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<use id='glyph2' href=''/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<use id='glyph2' href='#missing'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<use id='glyph2' href='file:///blocked.svg#target'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<use id='glyph2' href='data:image/svg+xml,target'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<use id='glyph2' href='#g%6cyph2'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<use id='glyph2' href='#glyph2'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<use id='glyph2' href='#a'/><defs><use id='a' href='#b'/><use id='b' href='#a'/></defs>" TEST_SVG_END,
        TEST_SVG_BEGIN "<g id='glyph2'><use href='#glyph2'/></g>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2'/><defs><g id='a'><use href='#a'/></g></defs>" TEST_SVG_END,
        TEST_SVG_BEGIN "<use id='glyph2' href='#a'/><defs id='a'/>" TEST_SVG_END,
        "<svg xmlns='http://www.w3.org/2000/svg' id='root'><use id='glyph2' href='#root'/></svg>",
        TEST_SVG_BEGIN "<use id='glyph2' href='#a'/><title id='a'>metadata</title>" TEST_SVG_END,
        TEST_SVG_BEGIN "<use id='glyph2' href='#a' width='-128'/><rect id='a'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<use id='glyph2' href='#a'><rect/></use><rect id='a'/>" TEST_SVG_END,
        "<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink'><use id='glyph2' href='#bad' xlink:href='#good'/><rect id='good'/></svg>",
        "<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink'><use id='glyph2' xlink:href='#good' href=''/><rect id='good'/></svg>"
    };
    for (unsigned i = 0; i < sizeof(bad_use)/sizeof(*bad_use); ++i) {
    it("rejects invalid local references without backing or alternate href recovery case=%u",i) {
        blob = test_svg_font(vstr_from_cstr(bad_use[i]),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned reverse = 0; reverse < 2u; ++reverse) for (unsigned excess = 0; excess < 2u; ++excess) {
    it("enforces reference depth including memoized shared target heights reverse=%u excess=%u",reverse,excess) {
        unsigned links = 29u+excess; xml = tstr_dup(TEST_SVG_BEGIN "<defs>"); check_not_null(xml);
        for (unsigned step = 0; step < links; ++step) { unsigned i = reverse ? links-1u-step : step;
            xml = tstr_append_format(xml,"<use id='r{}' href='#r{}'/>",i,i+1u); check_not_null(xml); }
        xml = tstr_append_format(xml,"<rect id='r{}' x='64' y='-768' width='128' height='128'/></defs><use id='glyph2' href='#r0'/></svg>",links); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK);
        if (excess) check_null(font);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds expanded DAG visits independently of stored node count excess=%u",excess) {
        unsigned levels = 8u+excess; xml = tstr_dup(TEST_SVG_BEGIN "<defs><rect id='r0' x='64' y='-768' width='128' height='128'/>"); check_not_null(xml);
        for (unsigned i = 1; i <= levels; ++i) { xml = tstr_append_format(xml,"<g id='r{}'><use href='#r{}'/><use href='#r{}'/></g>",i,i-1u,i-1u); check_not_null(xml); }
        xml = tstr_append_format(xml,"</defs><use id='glyph2' href='#r{}'/></svg>",levels); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK);
        if (excess) check_null(font);
    }
    }
    static const char *clips[] = {
        TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='256' fill='red' clip-path='url(#c)'/><defs><clipPath id='c'><rect x='128' y='-704' width='128' height='128'/></clipPath></defs>" TEST_SVG_END,
        TEST_SVG_BEGIN "<g id='glyph2' transform='translate(64 -768)' clip-path='url(#c)'><rect width='256' height='256' fill='red'/></g><defs><clipPath id='c' clipPathUnits='userSpaceOnUse'><rect x='64' y='64' width='128' height='128'/></clipPath></defs>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='256' fill='red' clip-path='url(#c)'/><defs><clipPath id='c' transform='translate(64 -768)'><rect transform='translate(64 64)' width='128' height='128' fill='none' opacity='0'/></clipPath></defs>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='256' fill='red' style='clip-path:url(&quot;#c&quot;)'/><defs><clipPath id='c' transform='translate(64 -768)'><use href='#shape' x='64' y='64'/></clipPath><g transform='translate(5000)'><rect id='shape' width='128' height='128'/></g></defs>" TEST_SVG_END,
        "<svg xmlns='http://www.w3.org/2000/svg' clip-path='url(#c)'><rect id='glyph2' x='64' y='-768' width='256' height='256' fill='red'/><defs><clipPath id='c'><path d='M128 -704h128v128h-128z'/></clipPath></defs></svg>",
        "<svg xmlns='http://www.w3.org/2000/svg' id='glyph2' clip-path='url(#c)'><rect x='64' y='-768' width='256' height='256' fill='red'/><defs><clipPath id='c'><rect x='128' y='-704' width='128' height='128'/></clipPath></defs></svg>",
        TEST_SVG_BEGIN "<g id='glyph2' clip-path='url(#c1)'><rect x='64' y='-768' width='256' height='256' fill='red' clip-path='url(#c2)'/></g><defs><clipPath id='c1'><rect x='64' y='-768' width='192' height='256'/></clipPath><clipPath id='c2'><rect x='128' y='-704' width='192' height='128'/></clipPath></defs>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='256' fill='red' clip-path='url(#missing)' style='clip-path:none;clip-path:url( #c )'/><defs><clipPath id='c'><rect x='128' y='-704' width='128' height='128'/></clipPath></defs>" TEST_SVG_END
    };
    for (unsigned i = 0; i < sizeof(clips)/sizeof(*clips); ++i) {
    it("clips exact geometry in local/root coordinates and honors style precedence case=%u",i) {
        blob = test_svg_font(vstr_from_cstr(clips[i]),(i&1u) != 0u,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas;
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1);
        check_equal(c[0].bearing_x,(int16_t)2); check_equal(c[0].bearing_y,(int16_t)1); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u);
        check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u;
        const uint8_t expected[] = {255,0,0,255}; check_equal(p,expected,4u);
    }
    }
    for (unsigned reference = 0; reference < 2u; ++reference) {
    it("clips a completed group once at antialiased edges and then applies its opacity reference=%u",reference) {
        blob = test_svg_font(vstr_from_cstr(test_svg_clip_document(false,reference != 0u)),false,2,0);
        check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {128,0,0,128,64,0,0,64}; check_equal(p,expected,8u);
    }
    }
    for (unsigned rule = 0; rule < 3u; ++rule) {
    it("derives clip-rule from the definition tree rather than the clipped target case=%u",rule) {
        const char *data[] = {
            TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='256' fill='red' clip-rule='nonzero' clip-path='url(#c)'/><defs clip-rule='evenodd'><clipPath id='c'><path d='M64 -768h256v256h-256z M128 -704h128v128h-128z'/></clipPath></defs>" TEST_SVG_END,
            TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='256' fill='red' clip-rule='evenodd' clip-path='url(#c)'/><defs clip-rule='evenodd'><clipPath id='c'><path clip-rule='nonzero' d='M64 -768h256v256h-256z M128 -704h128v128h-128z'/></clipPath></defs>" TEST_SVG_END,
            TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='256' fill='red' clip-path='url(#c)'/><defs><clipPath id='c'><use href='#shape' clip-rule='evenodd'/></clipPath><g clip-rule='nonzero'><path id='shape' d='M64 -768h256v256h-256z M128 -704h128v128h-128z'/></g></defs>" TEST_SVG_END};
        blob = test_svg_font(vstr_from_cstr(data[rule]),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].glyph_w,4u); check_equal(c[0].glyph_h,4u);
        const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+1u)*atlas.width+c[0].glyph_x+1u)*4u; check_equal(p[3],(uint8_t)(rule == 1u ? 255 : 0));
    }
    }
    for (unsigned empty = 0; empty < 3u; ++empty) {
    it("preserves empty clipped ink without backing outline recovery case=%u",empty) {
        const char *data[] = {
            TEST_SVG_BEGIN "<rect id='glyph2' width='128' height='128' clip-path='url(#c)'/><defs><clipPath id='c'/></defs>" TEST_SVG_END,
            TEST_SVG_BEGIN "<rect id='glyph2' width='128' height='128' clip-path='url(#c)'/><defs><clipPath id='c'><rect width='0' height='128'/></clipPath></defs>" TEST_SVG_END,
            TEST_SVG_BEGIN "<rect id='glyph2' width='128' height='128' clip-path='url(#c)'/><defs><clipPath id='c'><rect x='512' width='128' height='128'/></clipPath></defs>" TEST_SVG_END};
        blob = test_svg_font(vstr_from_cstr(data[empty]),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)0);
    }
    }
    static const char *bad_clip[] = {
        TEST_SVG_BEGIN "<rect id='glyph2' clip-path='url(#missing)'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' clip-path='url(#shape)'/><rect id='shape'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' clip-path='url(file:///blocked.svg#c)'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' clip-path='url(#%63)'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' clip-path='url(#c) red'/><clipPath id='c'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' clip-path='url(#c'/><clipPath id='c'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' clip-path='url(#c)'/><clipPath id='c' clipPathUnits='unknown'><rect width='1' height='1'/></clipPath>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' clip-path='url(#c)'/><clipPath id='c'><rect/><g/></clipPath>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' clip-path='url(#c)'/><clipPath id='c'><g/></clipPath>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' clip-path='url(#c)'/><clipPath id='c'><use href='#alias'/></clipPath><use id='alias' href='#shape'/><rect id='shape'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' clip-path='url(#c)'/><clipPath id='c' clip-path='url(#c)'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' clip-path='url(#c)'/><clipPath id='c'><use href='#glyph2'/></clipPath>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2'/><defs><clipPath id='unused'><rect/><g/></clipPath></defs>" TEST_SVG_END,
        TEST_SVG_BEGIN "<clipPath id='glyph2'><rect/></clipPath>" TEST_SVG_END
    };
    for (unsigned i = 0; i < sizeof(bad_clip)/sizeof(*bad_clip); ++i) {
    it("rejects invalid or unsupported clip geometry explicitly case=%u",i) {
        blob = test_svg_font(vstr_from_cstr(bad_clip[i]),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned root = 0; root < 2u; ++root) for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds nested clip applications including the implicit root root=%u excess=%u",root,excess) {
        unsigned groups = 16u-root+excess;
        xml = tstr_dup(root ? "<svg xmlns='http://www.w3.org/2000/svg' clip-path='url(#c)'>" : TEST_SVG_BEGIN); check_not_null(xml);
        for (unsigned i = 0; i < groups; ++i) { xml = tstr_cat(xml,i == 0u ? "<g id='glyph2' clip-path='url(#c)'>" : "<g clip-path='url(#c)'>"); check_not_null(xml); }
        xml = tstr_cat(xml,"<rect x='64' y='-768' width='128' height='128'/>"); check_not_null(xml);
        for (unsigned i = 0; i < groups; ++i) { xml = tstr_cat(xml,"</g>"); check_not_null(xml); }
        xml = tstr_cat(xml,"<defs><clipPath id='c'><rect x='64' y='-768' width='128' height='128'/></clipPath></defs></svg>"); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("accounts for simultaneous clip masks and isolated surfaces in the temporary budget excess=%u",excess) {
        unsigned units = excess ? 131072u : 65536u;
        xml = tstr_format("<svg xmlns='http://www.w3.org/2000/svg'><rect id='glyph2' width='{}' height='65536' clip-path='url(#c)'/><defs><clipPath id='c'><rect width='{}' height='65536'/></clipPath></defs></svg>",units,units); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob,&length); const cleartty_font_options options = {16,4096,4096,8,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    it("does not use a small clip to bypass unclipped source atlas admission") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' width='131072' height='65536' clip-path='url(#c)'/><clipPath id='c'><rect width='128' height='128'/></clipPath>" TEST_SVG_END),false,2,0);
        check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    for (unsigned inherit = 0; inherit < 2u; ++inherit) {
    it("inherits clip-path only when explicitly requested inherit=%u",inherit) {
        const char *data[] = {
            TEST_SVG_BEGIN "<g id='glyph2' fill='red' clip-path='url(#c)'><rect x='64' y='-768' width='256' height='128'/></g><clipPath id='c'><rect x='64' y='-768' width='96' height='128'/></clipPath>" TEST_SVG_END,
            TEST_SVG_BEGIN "<g id='glyph2' fill='red' clip-path='url(#c)'><rect x='64' y='-768' width='256' height='128' clip-path='inherit'/></g><clipPath id='c'><rect x='64' y='-768' width='96' height='128'/></clipPath>" TEST_SVG_END};
        blob = test_svg_font(vstr_from_cstr(data[inherit]),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x+1u)*4u; check_equal(p[3],(uint8_t)(inherit ? 64 : 128));
    }
    }
    it("lets inline none clear a presentation clip without resolving the overridden target") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='256' clip-path='url(#missing)' style='clip-path:none'/>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(c[0].glyph_w,4u); check_equal(c[0].glyph_h,4u);
    }
    it("fails clip coordinate overflow even when that clip would remove all source ink") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' width='128' height='128' clip-path='url(#c)'/><clipPath id='c'><rect x='3000000' width='128' height='128'/></clipPath>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    static const char *boxes[] = {
        TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='256' clip-path='url(#c)'/><clipPath id='c' clipPathUnits='objectBoundingBox'><rect x='.25' y='.25' width='.5' height='.5'/></clipPath>" TEST_SVG_END,
        TEST_SVG_BEGIN "<g id='glyph2' transform='translate(64 -768) scale(2)' clip-path='url(#c)'><rect width='128' height='128'/></g><clipPath id='c' clipPathUnits='objectBoundingBox'><rect x='.25' y='.25' width='.5' height='.5'/></clipPath>" TEST_SVG_END,
        TEST_SVG_BEGIN "<g id='glyph2' clip-path='url(#c)'><rect transform='translate(64 -768) scale(2)' width='128' height='128'/></g><clipPath id='c' clipPathUnits='objectBoundingBox'><rect x='.25' y='.25' width='.5' height='.5'/></clipPath>" TEST_SVG_END,
        TEST_SVG_BEGIN "<use id='glyph2' href='#shape' x='64' y='-768' transform='scale(1)' clip-path='url(#c)'/><defs><rect id='shape' width='256' height='256'/><clipPath id='c' clipPathUnits='objectBoundingBox'><rect x='.25' y='.25' width='.5' height='.5'/></clipPath></defs>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='256' clip-path='url(#c)'/><clipPath id='c' clipPathUnits='objectBoundingBox' transform='translate(.25 .25)'><rect transform='scale(.5)' width='1' height='1'/></clipPath>" TEST_SVG_END,
        "<svg xmlns='http://www.w3.org/2000/svg' clip-path='url(#c)'><g id='glyph2' transform='translate(64 -768)'><rect width='256' height='256'/></g><rect id='unselected' width='4096' height='4096'/><clipPath id='c' clipPathUnits='objectBoundingBox'><rect x='.25' y='.25' width='.5' height='.5'/></clipPath></svg>",
        "<svg xmlns='http://www.w3.org/2000/svg' id='glyph2' transform='scale(2)' clip-path='url(#c)'><rect x='32' y='-384' width='128' height='128'/><clipPath id='c' clipPathUnits='objectBoundingBox'><rect x='.25' y='.25' width='.5' height='.5'/></clipPath></svg>",
        TEST_SVG_BEGIN "<g id='glyph2' clip-path='url(#c)'><rect x='64' y='-768' width='256' height='256'/><defs><rect x='4096' width='4096' height='4096'/></defs></g><clipPath id='c' clipPathUnits='objectBoundingBox'><rect x='.25' y='.25' width='.5' height='.5'/></clipPath>" TEST_SVG_END
    };
    for (unsigned i = 0; i < sizeof(boxes)/sizeof(*boxes); ++i) {
    it("maps object clip units in the subject's local geometry space case=%u",i) {
        blob = test_svg_font(vstr_from_cstr(boxes[i]),(i&1u) != 0u,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1);
        check_equal(c[0].bearing_x,(int16_t)2); check_equal(c[0].bearing_y,(int16_t)1); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u);
    }
    }
    it("evaluates a shared object clip against each glyph's own size") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='256' clip-path='url(#c)'/><use id='glyph3' href='#shape' x='128' y='-640' clip-path='url(#c)'/><defs><rect id='shape' width='512' height='256'/><clipPath id='c' clipPathUnits='objectBoundingBox'><rect x='.25' y='.25' width='.5' height='.5'/></clipPath></defs>" TEST_SVG_END),true,3,TEST_SVG_SHARED);
        check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2);
        check_equal(c[0].bearing_x,(int16_t)2); check_equal(c[0].bearing_y,(int16_t)1); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u);
        check_equal(c[1].bearing_x,(int16_t)4); check_equal(c[1].bearing_y,(int16_t)3); check_equal(c[1].glyph_w,4u); check_equal(c[1].glyph_h,2u);
    }
    for (unsigned cubic = 0; cubic < 2u; ++cubic) {
    it("uses curve extrema instead of the control polygon for normalized clipping cubic=%u",cubic) {
        const char *data[] = {
            TEST_SVG_BEGIN "<path id='glyph2' d='M64 -640Q192 -1152 320 -640L320 -512H64Z' clip-path='url(#c)'/><clipPath id='c' clipPathUnits='objectBoundingBox'><rect width='1' height='.5'/></clipPath>" TEST_SVG_END,
            TEST_SVG_BEGIN "<path id='glyph2' d='M64 -640C64 -1152 320 -1152 320 -640L320 -512H64Z' clip-path='url(#c)'/><clipPath id='c' clipPathUnits='objectBoundingBox'><rect width='1' height='.5'/></clipPath>" TEST_SVG_END};
        blob = test_svg_font(vstr_from_cstr(data[cubic]),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1);
        check_equal(c[0].bearing_y,(int16_t)(cubic ? -4 : -2)); check_equal(c[0].glyph_h,cubic ? 4u : 3u);
    }
    }
    static const char *unpainted[] = {
        "<rect x='320' y='-768' width='256' height='256' fill='none'/>",
        "<rect x='576' y='-768' width='0' height='256'/>",
        "<ellipse cx='576' cy='-640' rx='0' ry='128'/>",
        "<path d='M576 -640'/>",
        "<rect x='320' y='-768' width='256' height='256' opacity='0'/>"};
    for (unsigned i = 0; i < sizeof(unpainted)/sizeof(*unpainted); ++i) {
    it("includes unpainted and positioned degenerate geometry in group object bounds case=%u",i) {
        xml = tstr_dup(TEST_SVG_BEGIN "<g id='glyph2' clip-path='url(#c)'><rect x='64' y='-768' width='256' height='256'/>"); check_not_null(xml);
        xml = tstr_cat(xml,unpainted[i]); check_not_null(xml); xml = tstr_cat(xml,"</g><clipPath id='c' clipPathUnits='objectBoundingBox'><rect x='.25' y='.25' width='.5' height='.5'/></clipPath></svg>"); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1);
        check_equal(c[0].bearing_x,(int16_t)3); check_equal(c[0].bearing_y,(int16_t)1); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u);
    }
    }
    it("accepts normalized clip coordinates outside zero to one") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='256' clip-path='url(#c)'/><clipPath id='c' clipPathUnits='objectBoundingBox'><rect x='-.25' y='-.25' width='1.5' height='1.5'/></clipPath>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(c[0].bearing_x,(int16_t)1); check_equal(c[0].bearing_y,(int16_t)0); check_equal(c[0].glyph_w,4u); check_equal(c[0].glyph_h,4u);
    }
    for (unsigned reference = 0; reference < 2u; ++reference) {
    it("normalizes direct and reused clip masks with isolated opacity reference=%u",reference) {
        blob = test_svg_font(vstr_from_cstr(test_svg_box_document(false,reference != 0u)),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u); const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u;
        const uint8_t expected[] = {128,0,0,128,64,0,0,64}; check_equal(p,expected,8u);
    }
    }
    it("finds transformed cubic extrema on the other coordinate axis") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<g id='glyph2' clip-path='url(#c)'><path transform='rotate(90)' d='M64 -640C64 -1152 320 -1152 320 -640L320 -512H64Z'/></g><clipPath id='c' clipPathUnits='objectBoundingBox'><rect x='.5' width='.5' height='1'/></clipPath>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].bearing_x,(int16_t)12); check_equal(c[0].glyph_w,4u);
    }
    it("keeps zero-extent object geometry empty under its protocol-defined no-effect case") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<path id='glyph2' transform='rotate(45)' d='M0 0L0 128' clip-path='url(#c)'/><clipPath id='c' clipPathUnits='objectBoundingBox'><rect width='1' height='1'/></clipPath>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)0);
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("charges object-bound evaluation against the expanded visit budget excess=%u",excess) {
        unsigned levels = 7u+excess; xml = tstr_dup(TEST_SVG_BEGIN "<defs><rect id='r0' x='64' y='-768' width='128' height='128'/>"); check_not_null(xml);
        for (unsigned i = 1; i <= levels; ++i) { xml = tstr_append_format(xml,"<g id='r{}'><use href='#r{}'/><use href='#r{}'/></g>",i,i-1u,i-1u); check_not_null(xml); }
        xml = tstr_append_format(xml,"</defs><use id='glyph2' href='#r{}' clip-path='url(#c)'/><clipPath id='c' clipPathUnits='objectBoundingBox'><rect width='1' height='1'/></clipPath></svg>",levels); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    for (unsigned user = 0; user < 2u; ++user) for (unsigned foreground = 0; foreground < 2u; ++foreground) {
    it("bakes linear-gradient sRGB or dynamic alpha with object/user transforms user=%u foreground=%u",user,foreground) {
        blob = test_svg_font(vstr_from_cstr(test_svg_linear_document(foreground != 0u,user != 0u)),user != 0u,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        check_equal(c[0].bearing_x,(int16_t)1); check_equal(c[0].bearing_y,(int16_t)0); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u);
        if (foreground) { check_equal(c[0].flags&CLEARTTY_CELL_LINEAR_COLOR,CLEARTTY_CELL_LINEAR_COLOR); check_equal(c[0].padding[0],(uint8_t)2); }
        const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+(foreground ? c[0].glyph_h : 0u))*atlas.width+c[0].glyph_x)*4u;
        const uint8_t fixed[] = {96,0,32,128,32,0,96,128},dynamic[] = {32,32,32,32,96,96,96,96}; check_equal(p,foreground ? dynamic : fixed,8u);
    }
    }
    for (unsigned spread = 0; spread < 3u; ++spread) {
    it("extends a bounded user-space gradient using pad/reflect/repeat spread=%u",spread) {
        const char *names[] = {"pad","reflect","repeat"};
        xml = tstr_format("<svg xmlns='http://www.w3.org/2000/svg'><rect id='glyph2' x='64' y='-768' width='256' height='128' fill='url(#p)'/><linearGradient id='p' gradientUnits='userSpaceOnUse' x1='128' x2='256' spreadMethod='{}'>" TEST_SVG_LINEAR_FIXED "</linearGradient></svg>",names[spread]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const unsigned red[][4] = {{255,191,64,0},{191,191,64,64},{64,191,64,191}};
        for (unsigned x = 0; x < 4u; ++x) { const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x+x)*4u; check_equal(p[0],(uint8_t)red[spread][x]); check_equal(p[2],(uint8_t)(255u-red[spread][x])); check_equal(p[3],(uint8_t)255); }
    }
    }
    it("transforms a user-space radial circle into an ellipse") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='128' fill='url(#p)'/><radialGradient id='p' gradientUnits='userSpaceOnUse' cx='0' cy='0' r='64' gradientTransform='translate(96 -736) scale(2 1)'>" TEST_SVG_LINEAR_FIXED "</radialGradient>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x+1u)*4u; const uint8_t half[] = {128,0,128,255}; check_equal(p,half,4u);
        p = atlas.pixels+((size_t)(c[0].glyph_y+1u)*atlas.width+c[0].glyph_x)*4u; const uint8_t edge[] = {0,0,255,255}; check_equal(p,edge,4u);
    }
    it("interpolates radial colors and alpha separately") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><radialGradient id='p' gradientUnits='userSpaceOnUse' cx='96' cy='-736' r='128'><stop stop-color='red'/><stop offset='1' stop-color='blue' stop-opacity='0'/></radialGradient>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {255,0,0,255,64,0,64,128}; check_equal(p,expected,8u);
    }
    it("combines radial fill with group clipping and opacity once") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<g id='glyph2' opacity='.5' clip-path='url(#c)'><rect x='64' y='-768' width='128' height='128' fill='url(#p)'/></g><radialGradient id='p' gradientUnits='userSpaceOnUse' cx='96' cy='-736' r='128'>" TEST_SVG_LINEAR_FIXED "</radialGradient><clipPath id='c'><rect x='96' y='-768' width='96' height='128'/></clipPath>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {64,0,0,64,64,0,64,128}; check_equal(p,expected,8u);
    }
    for (unsigned separate = 0; separate < 2u; ++separate) {
    it("retains per-subject radial geometry across document reuse/replacement separate=%u",separate) {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><rect id='glyph3' x='64' y='-768' width='256' height='128' fill='url(#p)'/><radialGradient id='p' cx='.25' cy='.25' r='1'>" TEST_SVG_LINEAR_FIXED "</radialGradient>" TEST_SVG_END),true,3,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        for (unsigned i = 0; i < 2u; ++i) { const uint8_t *p = atlas.pixels+((size_t)c[i].glyph_y*atlas.width+c[i].glyph_x)*4u; check_equal(p[0],(uint8_t)(i ? 223 : 255)); check_equal(p[2],(uint8_t)(i ? 32 : 0)); }
    }
    }
    for (unsigned mode = 0; mode < 4u; ++mode) {
    it("implements empty, single-stop, zero-radius and degenerate-object radial semantics mode=%u",mode) {
        const char *data[] = {
            TEST_SVG_BEGIN "<rect id='glyph2' width='128' height='128' fill='url(#p)'/><radialGradient id='p'/>" TEST_SVG_END,
            TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><radialGradient id='p'><stop stop-color='blue'/></radialGradient>" TEST_SVG_END,
            TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><radialGradient id='p' r='0'>" TEST_SVG_LINEAR_FIXED "</radialGradient>" TEST_SVG_END,
            TEST_SVG_BEGIN "<rect id='glyph2' width='0' height='128' fill='url(#p)'/><radialGradient id='p'>" TEST_SVG_LINEAR_FIXED "</radialGradient>" TEST_SVG_END};
        blob = test_svg_font(vstr_from_cstr(data[mode]),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)(mode == 1u || mode == 2u ? 1u : 0u));
        if (count) { check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {0,0,255,255}; check_equal(p,expected,4u); }
    }
    }
    static const char *bad_radials[] = {
        TEST_SVG_BEGIN "<rect id='glyph2'/><radialGradient id='p' r='-1'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2'/><radialGradient id='p' fr='1em'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2'/><radialGradient id='p' fr='-1'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2'/><radialGradient id='p' fx='NaN'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2'/><radialGradient id='p' fx='2em'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' width='128' height='128' fill='url(#p)'/><radialGradient id='p' gradientTransform='scale(0)'>" TEST_SVG_LINEAR_FIXED "</radialGradient>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2'/><radialGradient id='p' href='#other'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2'/><radialGradient id='p' cy='NaN'/>" TEST_SVG_END
    };
    for (unsigned i = 0; i < sizeof(bad_radials)/sizeof(*bad_radials); ++i) {
    it("rejects unsupported radial geometry rather than moving the focus or substituting paint case=%u",i) {
        blob = test_svg_font(vstr_from_cstr(bad_radials[i]),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    it("rejects normalized radial coordinates beyond the numeric domain") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' width='128' height='128' fill='url(#p)'/><radialGradient id='p' r='1e-300'>" TEST_SVG_LINEAR_FIXED "</radialGradient>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    it("charges radial evaluation against the bounded pixel-work budget") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' width='65536' height='65536' fill='url(#p)'/><radialGradient id='p'>" TEST_SVG_LINEAR_FIXED "</radialGradient>" TEST_SVG_END),false,2,0); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob,&length); const cleartty_font_options options = {16,4096,4096,8,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    it("uses an explicitly provided vertical focal percentage on an object ellipse") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='256' fill='url(#p)'/><radialGradient id='p' fy='25%'>" TEST_SVG_LINEAR_FIXED "</radialGradient>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+1u)*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {128,0,128,255,128,0,128,255}; check_equal(p,expected,8u);
    }
    it("interpolates SVG color and opacity separately before premultiplication") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><linearGradient id='p'><stop stop-color='red'/><stop offset='1' stop-color='blue' stop-opacity='0'/></linearGradient>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {143,0,48,191,16,0,48,64}; check_equal(p,expected,8u);
    }
    it("uses the last stop at an exact duplicate offset") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='192' height='128' fill='url(#p)'/><linearGradient id='p'><stop stop-color='red'/><stop offset='.5' stop-color='blue'/><stop offset='.5' stop-color='lime'/><stop offset='1' stop-color='white'/></linearGradient>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x+1u)*4u; const uint8_t expected[] = {0,255,0,255}; check_equal(p,expected,4u);
    }
    it("normalizes decreasing stop offsets in document order rather than sorting") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><linearGradient id='p'><stop offset='.75' stop-color='red'/><stop offset='.25' stop-color='blue'/><stop offset='1' stop-color='white'/></linearGradient>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {255,0,0,255,0,0,255,255}; check_equal(p,expected,8u);
    }
    it("resolves currentColor/stop inheritance from the gradient definition independently of the target") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' color='lime' x='64' y='-768' width='128' height='128' fill='url(#p)'/><linearGradient id='p' color='red' stop-color='currentColor' stop-opacity='.5'><stop color='blue' stop-color='inherit' stop-opacity='inherit'/><stop offset='1' color='blue' stop-color='inherit' stop-opacity='inherit'/></linearGradient>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {128,0,0,128}; check_equal(p,expected,4u);
    }
    for (unsigned mode = 0; mode < 3u; ++mode) {
    it("implements empty, one-stop and zero-vector gradient semantics mode=%u",mode) {
        const char *data[] = {
            TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><linearGradient id='p'/>" TEST_SVG_END,
            TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><linearGradient id='p'><stop stop-color='blue'/></linearGradient>" TEST_SVG_END,
            TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><linearGradient id='p' x1='.5' x2='.5'>" TEST_SVG_LINEAR_FIXED "</linearGradient>" TEST_SVG_END};
        blob = test_svg_font(vstr_from_cstr(data[mode]),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)(mode ? 1u : 0u));
        if (mode) { check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {0,0,255,255}; check_equal(p,expected,4u); }
    }
    }
    for (unsigned mode = 0; mode < 3u; ++mode) {
    it("honors fill CSS replacement and explicit inheritance without stale resource references mode=%u",mode) {
        const char *data[] = {
            TEST_SVG_BEGIN "<g id='glyph2' fill='red'><rect x='64' y='-768' width='128' height='128' fill='url(#missing)' style='fill:inherit'/></g>" TEST_SVG_END,
            TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#missing)' style='fill:red'/>" TEST_SVG_END,
            TEST_SVG_BEGIN "<g id='glyph2' fill='url(#p)'><rect x='64' y='-768' width='128' height='128' fill='url(#missing)' style='fill:inherit'/></g><linearGradient id='p'><stop stop-color='red'/></linearGradient>" TEST_SVG_END};
        blob = test_svg_font(vstr_from_cstr(data[mode]),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {255,0,0,255}; check_equal(p,expected,4u);
    }
    }
    it("normalizes offset/opacity values by SVG rules and honors stop inline style precedence") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><linearGradient id='p'><stop offset='-1' stop-color='blue' stop-opacity='-2' style='stop-color:red;stop-opacity:200%'/><stop offset='200%' stop-color='blue'/></linearGradient>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {191,0,64,255,64,0,191,255}; check_equal(p,expected,8u);
    }
    it("resolves user-space percentages from viewBox dimensions independently of letterboxing") {
        blob = test_svg_font(vstr_from_cstr("<svg xmlns='http://www.w3.org/2000/svg' width='512' height='256' viewBox='0 0 128 128'><rect id='glyph2' x='64' y='-384' width='128' height='64' fill='url(#p)'/><linearGradient id='p' gradientUnits='userSpaceOnUse' x1='25%' x2='75%'>" TEST_SVG_LINEAR_FIXED "</linearGradient></svg>"),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].bearing_x,(int16_t)4); check_equal(c[0].glyph_w,4u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        /* x1=32,x2=96 in the128-unit viewBox; samples at80,112,144,176. */
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {64,0,191,255,0,0,255,255,0,0,255,255,0,0,255,255}; check_equal(p,expected,16u);
    }
    static const char *invalid_gradients[] = {
        TEST_SVG_BEGIN "<rect id='glyph2' fill='url(#p)'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' fill='url(#p)'/><clipPath id='p'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' fill='url(#p) red'/><linearGradient id='p'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' fill='url(https://example.invalid/a.svg#p)'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' fill='url(#p)'/><linearGradient id='p' href='#other'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2'/><radialGradient id='p' fr='1em'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' width='128' height='128' fill='url(#p)'/><linearGradient id='p' gradientTransform='scale(0)'>" TEST_SVG_LINEAR_FIXED "</linearGradient>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2'/><linearGradient id='p' color-interpolation='linearRGB'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2'/><stop/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2'/><linearGradient id='p' spreadMethod='unsupported'/>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2'/><linearGradient id='p'><rect/></linearGradient>" TEST_SVG_END,
        TEST_SVG_BEGIN "<rect id='glyph2' fill='url(#p)'/><linearGradient id='p' fill='url(#p)'/>" TEST_SVG_END
    };
    for (unsigned i = 0; i < sizeof(invalid_gradients)/sizeof(*invalid_gradients); ++i) {
    it("rejects malformed and unsupported gradient requests without alternate paint case=%u",i) {
        blob = test_svg_font(vstr_from_cstr(invalid_gradients[i]),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("admits64 stops and fails the next stop explicitly excess=%u",excess) {
        xml = tstr_dup(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><linearGradient id='p'>"); check_not_null(xml);
        for (unsigned i = 0; i < 64u+excess; ++i) { xml = tstr_cat(xml,"<stop stop-color='red'/>"); check_not_null(xml); }
        xml = tstr_cat(xml,"</linearGradient></svg>"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    it("rejects a tiny nonzero vector that underflows the squared-length domain") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' width='128' height='128' fill='url(#p)'/><linearGradient id='p' x2='1e-300'>" TEST_SVG_LINEAR_FIXED "</linearGradient>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    it("inverse-maps an object gradient transform before projection") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='128' fill='url(#p)'/><linearGradient id='p' gradientTransform='rotate(90)'>" TEST_SVG_LINEAR_FIXED "</linearGradient>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 4u; ++x) { const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x+x)*4u; check_equal(p[0],(uint8_t)(y ? 64 : 191)); check_equal(p[2],(uint8_t)(y ? 191 : 64)); }
    }
    it("clips gradient-filled geometry after straight-alpha interpolation") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<g id='glyph2' opacity='.5' clip-path='url(#c)'><rect x='64' y='-768' width='128' height='128' fill='url(#p)'/></g><linearGradient id='p'>" TEST_SVG_LINEAR_FIXED "</linearGradient><clipPath id='c'><rect x='96' y='-768' width='96' height='128'/></clipPath>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {48,0,16,64,32,0,96,128}; check_equal(p,expected,8u);
    }
    for (unsigned separate = 0; separate < 2u; ++separate) {
    it("retains baked gradient results across shared or replaced document owners separate=%u",separate) {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><rect id='glyph3' x='64' y='-768' width='256' height='128' fill='url(#p)'/><linearGradient id='p'>" TEST_SVG_LINEAR_FIXED "</linearGradient>" TEST_SVG_END),true,3,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)2); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        for (unsigned i = 0; i < 2u; ++i) { const uint8_t *p = atlas.pixels+((size_t)c[i].glyph_y*atlas.width+c[i].glyph_x)*4u; check_equal(p[0],(uint8_t)(i ? 223 : 191)); check_equal(p[2],(uint8_t)(i ? 32 : 64)); }
    }
    }
    it("keeps stop-color and stop-opacity noninherited unless explicitly requested") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><linearGradient id='p' stop-color='red' stop-opacity='.5'><stop/><stop offset='1'/></linearGradient>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x)*4u; const uint8_t expected[] = {0,0,0,255}; check_equal(p,expected,4u);
    }
    it("bounds linear-gradient pixel work before evaluating an oversized tile") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' width='131072' height='65536' fill='url(#p)'/><linearGradient id='p'>" TEST_SVG_LINEAR_FIXED "</linearGradient>" TEST_SVG_END),false,2,0); check_not_null(blob);
        unsigned length; const char *bytes = hb_blob_get_data(blob,&length); const cleartty_font_options options = {16,4096,4096,8,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    it("propagates numeric-domain failure from stop opacity without reclassifying it") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' width='128' height='128' fill='url(#p)'/><linearGradient id='p'><stop stop-opacity='1e999'/></linearGradient>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_CAPACITY_EXCEEDED); check_null(font);
    }
    for (unsigned user = 0; user < 2u; ++user) for (unsigned foreground = 0; foreground < 2u; ++foreground) {
    it("bakes concentric radial color or dynamic alpha with exact focal samples user=%u foreground=%u",user,foreground) {
        blob = test_svg_font(vstr_from_cstr(test_svg_radial_document(foreground != 0u,user != 0u)),user != 0u,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(count,(size_t)1); check_equal(c[0].glyph_w,2u); check_equal(c[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        if (foreground) { check_equal(c[0].flags&CLEARTTY_CELL_LINEAR_COLOR,CLEARTTY_CELL_LINEAR_COLOR); check_equal(c[0].padding[0],(uint8_t)2); }
        const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+(foreground ? c[0].glyph_h : 0u))*atlas.width+c[0].glyph_x)*4u;
        const uint8_t fixed[] = {128,0,0,128,64,0,64,128},dynamic[] = {0,0,0,0,64,64,64,64}; check_equal(p,foreground ? dynamic : fixed,8u);
        p += (size_t)atlas.width*4u; const uint8_t fixed_next[] = {64,0,64,128,37,0,90,128},dynamic_next[] = {64,64,64,64,90,90,90,90}; check_equal(p,foreground ? dynamic_next : fixed_next,8u);
    }
    }
    for (unsigned side = 0; side < 2u; ++side) {
    it("solves contained off-center focal gradients in both directions side=%u",side) {
        xml = tstr_format("<svg xmlns='http://www.w3.org/2000/svg'><rect id='glyph2' x='64' y='-768' width='256' height='128' fill='url(#p)'/><radialGradient id='p' gradientUnits='userSpaceOnUse' cx='160' cy='-736' r='128' fx='{}'>" TEST_SVG_LINEAR_FIXED "</radialGradient></svg>",side ? 224u : 96u); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const unsigned red[][4] = {{255,170,85,0},{85,170,255,0}};
        for (unsigned x = 0; x < 4u; ++x) { const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x+x)*4u; check_equal(p[0],(uint8_t)red[side][x]); check_equal(p[2],(uint8_t)(255u-red[side][x])); }
    }
    }
    it("creates an ellipse from the default object-unit radial gradient") {
        blob = test_svg_font(vstr_from_cstr(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='256' height='128' fill='url(#p)'/><radialGradient id='p'>" TEST_SVG_LINEAR_FIXED "</radialGradient>" TEST_SVG_END),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t expected[] = {25,0,230,255,112,0,143,255,112,0,143,255,25,0,230,255};
        for (unsigned y = 0; y < 2u; ++y) { const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x)*4u; check_equal(p,expected,16u); }
    }
    it("uses the normalized viewport diagonal for a user-space percentage radius") {
        blob = test_svg_font(vstr_from_cstr("<svg xmlns='http://www.w3.org/2000/svg' width='256' height='128'><rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><radialGradient id='p' gradientUnits='userSpaceOnUse' cx='50%' cy='-550%' r='100%'>" TEST_SVG_LINEAR_FIXED "</radialGradient></svg>"),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t expected[] = {198,0,57,255};
        for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { const uint8_t *p = atlas.pixels+((size_t)(c[0].glyph_y+y)*atlas.width+c[0].glyph_x+x)*4u; check_equal(p,expected,4u); }
    }
    for (unsigned spread = 0; spread < 3u; ++spread) {
    it("extends radial parameters using the selected spread method spread=%u",spread) {
        const char *names[] = {"pad","reflect","repeat"}; xml = tstr_format("<svg xmlns='http://www.w3.org/2000/svg'><rect id='glyph2' x='64' y='-768' width='256' height='128' fill='url(#p)'/><radialGradient id='p' gradientUnits='userSpaceOnUse' cx='96' cy='-736' r='64' spreadMethod='{}'>" TEST_SVG_LINEAR_FIXED "</radialGradient></svg>",names[spread]); check_not_null(xml);
        blob = test_svg_font(tstr_to_v(xml),false,2,0); check_not_null(blob); check_equal(create(blob,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0,c,8,&count),CLEARTTY_OK); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const unsigned red[][4] = {{255,0,0,0},{255,0,255,0},{255,255,255,255}};
        for (unsigned x = 0; x < 4u; ++x) { const uint8_t *p = atlas.pixels+((size_t)c[0].glyph_y*atlas.width+c[0].glyph_x+x)*4u; check_equal(p[0],(uint8_t)red[spread][x]); check_equal(p[2],(uint8_t)(255u-red[spread][x])); }
    }
    }
}
