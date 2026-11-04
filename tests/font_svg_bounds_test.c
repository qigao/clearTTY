#include "../src/font/svg_private.h"
#include "../src/font/svg_math.h"
#include <tinytest.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <limits.h>
#include FT_OUTLINE_H

static gty_svg_font *owner;
static FT_Library library;
static FT_FaceRec face;
static FT_GlyphSlotRec slot;
static FT_SizeRec size;
static unsigned node(unsigned type,unsigned parent) {
    unsigned index = owner->node_count++; gty_svg_node *n = owner->nodes+index; n->type = type; n->parent = parent; n->reference = n->child = n->last = n->next = UINT_MAX; n->matrix = gty_svg_identity(); n->style = gty_svg_initial_style();
    if (parent != UINT_MAX) { gty_svg_node *p = owner->nodes+parent; if (p->last == UINT_MAX) p->child = index; else owner->nodes[p->last].next = index; p->last = index; } return index;
}
static gty_status path(unsigned index,const char *text) { gty_svg_node *n = owner->nodes+index; n->point_start = owner->point_count; n->contour_start = owner->contour_count; return gty_svg_path(owner,n,vstr_from_cstr(text)); }
static gty_svg_style stroke(unsigned cap) {
    gty_svg_style s = gty_svg_initial_style(); s.stroke = (gty_svg_paint){.kind = GTY_SVG_FIXED,.alpha = 1.}; s.stroke_width = 10.; s.linecap = cap; s.mask |= GTY_SVG_STROKE|GTY_SVG_STROKE_WIDTH|GTY_SVG_LINECAP; return s;
}
static gty_svg_style used_stroke(const char *source) {
    gty_svg_tile_length width; check_equal(gty_svg_math_used_length(owner,vstr_from_cstr(source),&width),GTY_OK);
    gty_svg_style style = stroke(2u); style.stroke_width = width.value; style.stroke_percent = width.unit == GTY_SVG_TILE_PERCENT; style.stroke_math = width.math; return style;
}
static void frame_declaration(gty_svg_frame *frame,unsigned axis,const char *source) {
    gty_svg_tile_length value; check_equal(gty_svg_math_used_length(owner,vstr_from_cstr(source),&value),GTY_OK);
    if (axis == 0u) frame->x = value.value; else if (axis == 1u) frame->y = value.value; else if (axis == 2u) frame->viewport.width = value.value; else frame->viewport.height = value.value;
    frame->math[axis] = value.math; frame->percent = (frame->percent&~(1u<<axis))|(value.unit == GTY_SVG_TILE_PERCENT ? 1u<<axis : 0u); frame->specified |= 1u<<axis;
}
static uint64_t hash(const void *data,size_t bytes) { uint64_t value = UINT64_C(14695981039346656037); for (size_t i = 0; i < bytes; ++i) value = (value^((const uint8_t *)data)[i])*UINT64_C(1099511628211); return value; }
static uint64_t outline_hash(const FT_Outline *o) { return hash(o->points,(size_t)o->n_points*sizeof(*o->points))^hash(o->tags,o->n_points)^hash(o->contours,(size_t)o->n_contours*sizeof(*o->contours)); }
static gty_status box(unsigned index,bool own,gty_svg_matrix reference,gty_svg_style style,gty_svg_box *out) { unsigned visits = 0u; return gty_svg_stroke_bounds(owner,index,own,reference,style,&visits,out); }
static void same_box(gty_svg_box actual,gty_svg_box expected,double tolerance) { check_equal(actual.present,expected.present); if (expected.present) { check_within(actual.left,expected.left,tolerance); check_within(actual.top,expected.top,tolerance); check_within(actual.right,expected.right,tolerance); check_within(actual.bottom,expected.bottom,tolerance); } }
static void gradient_declaration(gty_svg_gradient *gradient,unsigned axis,const char *text) {
    gty_svg_tile_length value; check_equal(gty_svg_math_used_length(owner,vstr_from_cstr(text),&value),GTY_OK);
    gradient->vector[axis] = value.value; gradient->math[axis] = value.math;
    gradient->percent = (gradient->percent&~(1u<<axis))|(value.unit == GTY_SVG_TILE_PERCENT ? 1u<<axis : 0u); gradient->specified |= 1u<<axis;
}
static void marker_declaration(gty_svg_marker *marker,unsigned axis,const char *text) {
    gty_svg_tile_length value; check_equal(gty_svg_math_used_length(owner,vstr_from_cstr(text),&value),GTY_OK);
    if (axis == 0u) marker->viewport.width = value.value; else if (axis == 1u) marker->viewport.height = value.value; else marker->ref[axis-2u] = value.value;
    marker->math[axis] = value.math; marker->percent = (marker->percent&~(1u<<axis))|(value.unit == GTY_SVG_TILE_PERCENT ? 1u<<axis : 0u);
}
static gty_svg_dash dash_declaration(const char *text) {
    gty_svg_tile_length value; check_equal(gty_svg_math_dash_length(owner,vstr_from_cstr(text),&value),GTY_OK);
    return (gty_svg_dash){value.value,value.unit == GTY_SVG_TILE_PERCENT,value.math};
}
static void primitive_declaration(gty_svg_primitive *primitive,unsigned axis,const char *text) {
    gty_svg_tile_length value; check_equal(gty_svg_math_used_length(owner,vstr_from_cstr(text),&value),GTY_OK);
    primitive->values[axis] = value.value; primitive->math[axis] = value.math; primitive->specified |= 1u<<axis;
    primitive->percent = (primitive->percent&~(1u<<axis))|(value.unit == GTY_SVG_TILE_PERCENT ? 1u<<axis : 0u);
}
suite("SVG private stroke and mask reference boxes") {
    before_each() {
        check_equal(FT_Init_FreeType(&library),0); owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = gty_heap_allocator(); face = (FT_FaceRec){0}; slot = (FT_GlyphSlotRec){0}; size = (FT_SizeRec){0}; slot.library = library; face.glyph = &slot; face.size = &size; face.units_per_EM = 1024u; size.metrics.x_scale = size.metrics.y_scale = 65536; owner->face = &face; owner->glyph_work = owner->work_left = UINT64_MAX; owner->viewport.width = owner->viewport.height = 1024.;
    }
    after_each() { check_equal(owner->temp_bytes,(size_t)0u); free(owner); owner = NULL; check_equal(FT_Done_FreeType(library),0); library = NULL; }
    for (unsigned property = 0u; property < GTY_SVG_GEOM_COUNT; ++property) for (unsigned mode = 0u; mode < 3u; ++mode) {
    it("resets non-inherited geometry declarations unless explicit inherit selects the actual parent property=%u mode=%u",property,mode) {
        gty_svg_style parent = gty_svg_initial_style(),local = gty_svg_initial_style(); check_equal(gty_svg_math_used_css_length(owner,vstr_from_cstr("calc(25% + 32px)"),&parent.geometry[property]),GTY_OK);
        if (mode == 1u) local.geometry_inherit |= 1u<<property; if (mode == 2u) local.geometry[property] = (gty_svg_tile_length){.value = 64.,.unit = GTY_SVG_TILE_LENGTH};
        gty_svg_style computed = gty_svg_merge_style(parent,local); check_equal(computed.geometry_inherit,0u); check_equal(parent.geometry[property].math.count,3u);
        if (mode == 1u) { check_equal(computed.geometry[property].math.first,parent.geometry[property].math.first); check_equal(computed.geometry[property].math.count,3u); double used; check_equal(gty_svg_math_evaluate(owner,computed.geometry[property].math,128.,&used),GTY_OK); check_equal(used,64.); }
        else { check_equal(computed.geometry[property].math.count,0u); check_equal(computed.geometry[property].value,mode == 2u ? 64. : 0.); check_equal(computed.geometry[property].unit,mode == 2u ? (unsigned)GTY_SVG_TILE_LENGTH : local.geometry[property].unit); }
    }
    }
    for (unsigned automatic = 0u; automatic < 3u; ++automatic) for (unsigned css = 0u; css < 2u; ++css) {
    it("resolves explicit image auto from intrinsic dimensions or the other used axis automatic=%u css=%u",automatic,css) {
        gty_svg_node image = {0}; image.type = GTY_SVG_IMAGE; image.image_width = 400u; image.image_height = 200u; image.frame.viewport.width = 128.; image.frame.viewport.height = 64.; image.frame.autos = automatic == 0u ? 4u : automatic == 1u ? 8u : 12u;
        gty_svg_style style = gty_svg_initial_style(); if (css) { image.geometry_style = 12u; style.geometry[2] = (gty_svg_tile_length){.value = 128.,.unit = automatic == 0u || automatic == 2u ? GTY_SVG_TILE_AUTO : GTY_SVG_TILE_LENGTH}; style.geometry[3] = (gty_svg_tile_length){.value = 64.,.unit = automatic == 1u || automatic == 2u ? GTY_SVG_TILE_AUTO : GTY_SVG_TILE_LENGTH}; image.frame.autos = 0u; }
        gty_svg_viewport result; bool empty = true; check_equal(gty_svg_frame_view(owner,&image,style,NULL,NULL,&result,&empty),GTY_OK); check_false(empty); check_equal(result.width,automatic == 2u ? 400. : 128.); check_equal(result.height,automatic == 2u ? 200. : 64.);
    }
    }
    for (unsigned failure = 0u; failure < 3u; ++failure) {
    it("rejects missing intrinsic image metadata and auto ratio numeric limits without publishing a viewport case=%u",failure) {
        gty_svg_node image = {0}; image.type = GTY_SVG_IMAGE; image.frame.autos = 4u; image.frame.viewport.height = failure == 1u ? 1e7 : 1e-320; image.image_width = failure == 0u ? 0u : failure == 1u ? 400u : 1u; image.image_height = failure == 2u ? UINT_MAX : 200u;
        gty_svg_viewport result,original; memset(&result,0x5a,sizeof(result)); memcpy(&original,&result,sizeof(result)); bool empty = true; check_equal(gty_svg_frame_view(owner,&image,gty_svg_initial_style(),NULL,NULL,&result,&empty),failure ? GTY_CAPACITY_EXCEEDED : GTY_INVALID_DATA); check_equal(&result,&original,sizeof(result)); check_true(empty);
    }
    }
    it("keeps explicit zero image size empty when the opposite dimension is auto") {
        gty_svg_node image = {0}; image.type = GTY_SVG_IMAGE; image.frame.autos = 4u; image.image_width = 400u; image.image_height = 200u; gty_svg_viewport result; bool empty = false; check_equal(gty_svg_frame_view(owner,&image,gty_svg_initial_style(),NULL,NULL,&result,&empty),GTY_OK); check_true(empty); check_equal(result.width,0.); check_equal(result.height,0.);
    }
    for (unsigned shape = 0u; shape < 4u; ++shape) for (unsigned math = 0u; math < 2u; ++math) for (unsigned viewport = 0u; viewport < 3u; ++viewport) {
    it("materializes basic geometry and marker directions from each actual viewport without changing document storage shape=%u math=%u viewport=%u",shape,math,viewport) {
        static const unsigned kinds[] = {GTY_SVG_RECT,GTY_SVG_CIRCLE,GTY_SVG_ELLIPSE,GTY_SVG_LINE};
        unsigned index = node(GTY_SVG_SHAPE,UINT_MAX); gty_svg_node *n = &owner->nodes[index]; n->primitive.kind = kinds[shape];
        double width = viewport ? 448. : 1024.,height = viewport ? 64. : 1024.;
        owner->viewport = (gty_svg_viewport){.width = viewport == 2u ? 777. : width,.height = viewport == 2u ? 333. : height,.box = {73.,-91.,width,height},.has_box = viewport == 2u};
        static const char *raw[][6] = {{"12.5%","-25%","25%","50%","3.125%"},{"12.5%","-25%","20%"},{"12.5%","-25%","6.25%","25%"},{"12.5%","-25%","25%","50%"}};
        static const char *computed[][6] = {{"calc(12.5% + 8px)","calc(-25%)","calc(25%)","calc(50%)","calc(3.125%)"},{"calc(12.5% + 8px)","calc(-25%)","calc(20%)"},{"calc(12.5% + 8px)","calc(-25%)","calc(6.25%)","calc(25%)"},{"calc(12.5% + 8px)","calc(-25%)","calc(25%)","calc(50%)"}};
        unsigned count = shape == 0u ? 5u : shape == 1u ? 3u : 4u;
        for (unsigned i = 0u; i < count; ++i) primitive_declaration(&n->primitive,i,math ? computed[shape][i] : raw[shape][i]);
        gty_svg_node snapshot; memcpy(&snapshot,n,sizeof(snapshot)); unsigned checkpoint = owner->math_count; uint64_t pool = hash(owner->math_ops,checkpoint*sizeof(*owner->math_ops));
        gty_svg_primitive_storage storage; gty_svg_geometry actual; check_equal(gty_svg_geometry_get(owner,n,gty_svg_initial_style(),&storage,&actual),GTY_OK);
        check_equal(owner->point_count,0u); check_equal(owner->contour_count,0u); check_equal(owner->vertex_count,0u); check_equal(n,&snapshot,sizeof(snapshot)); check_equal(owner->math_count,checkpoint); check_equal(hash(owner->math_ops,checkpoint*sizeof(*owner->math_ops)),pool); check_equal(owner->status,GTY_OK);
        unsigned numeric = node(GTY_SVG_SHAPE,UINT_MAX); gty_svg_node *reference = &owner->nodes[numeric];
        double values[] = {.125*width+(math ? 8. : 0.),-.25*height,.25*width,.5*height,.03125*width,0.};
        if (shape == 1u) values[2] = .2*hypot(width,height)/sqrt(2.);
        if (shape == 2u) { values[2] = .0625*width; values[3] = .25*height; }
        vstr no_points = {0}; check_equal(gty_svg_shape(owner,reference,kinds[shape],values,n->primitive.specified,no_points),GTY_OK); check_equal(gty_svg_compile_vertices(owner,reference),GTY_OK);
        check_equal(actual.path.point_count,reference->points); check_equal(actual.path.contour_count,reference->contours); check_equal(actual.vertex_count,reference->vertices); check_equal(actual.paint_empty,reference->paint_empty); check_equal(actual.fill_empty,reference->fill_empty);
        for (unsigned i = 0u; i < actual.path.point_count; ++i) { check_within(actual.path.points[i].x,owner->points[i].x,1e-10); check_within(actual.path.points[i].y,owner->points[i].y,1e-10); check_equal(actual.path.points[i].tag,owner->points[i].tag); check_equal(actual.path.points[i].vertex,owner->points[i].vertex); check_equal(actual.path.points[i].continuous,owner->points[i].continuous); }
        for (unsigned i = 0u; i < actual.vertex_count; ++i) { check_within(actual.vertices[i].x,owner->vertices[i].x,1e-10); check_within(actual.vertices[i].y,owner->vertices[i].y,1e-10); check_within(actual.vertices[i].incoming.x,owner->vertices[i].incoming.x,1e-10); check_within(actual.vertices[i].outgoing.y,owner->vertices[i].outgoing.y,1e-10); check_equal(actual.vertices[i].roles,owner->vertices[i].roles); check_equal(actual.vertices[i].flags,owner->vertices[i].flags); }
    }
    }
    for (unsigned failure = 0u; failure < 9u; ++failure) {
    it("preserves geometry output and declarations on domain negative magnitude underflow and work failure case=%u",failure) {
        static const char *bad[] = {"calc(25% - 512px)","calc(1px/sign(50% - 512px))","calc(sqrt(sign(25% - 512px))*1px)","calc(100%*1000000)","1e-300%","calc(exp(-1000*sign(25%))*1px)","25%","calc(25%)","calc(25%)"};
        unsigned index = node(GTY_SVG_SHAPE,UINT_MAX); gty_svg_node *n = &owner->nodes[index]; n->primitive.kind = GTY_SVG_RECT; n->primitive.values[3] = 64.; primitive_declaration(&n->primitive,2u,bad[failure]);
        if (failure == 4u) owner->viewport.width = 1e-100;
        if (failure == 6u) owner->work_left = GTY_SVG_PRIMITIVE_WORK-1u;
        if (failure == 7u) owner->glyph_work = 0u;
        if (failure == 8u) owner->glyph_work = GTY_SVG_PRIMITIVE_WORK;
        gty_svg_node snapshot; memcpy(&snapshot,n,sizeof(snapshot)); gty_svg_viewport saved; memcpy(&saved,&owner->viewport,sizeof(saved)); unsigned checkpoint = owner->math_count;
        gty_svg_primitive_storage storage; gty_svg_geometry actual,original; memset(&actual,0x5a,sizeof(actual)); memcpy(&original,&actual,sizeof(original));
        check_equal(gty_svg_geometry_get(owner,n,gty_svg_initial_style(),&storage,&actual),failure < 3u ? GTY_INVALID_DATA : GTY_CAPACITY_EXCEEDED); check_equal(&actual,&original,sizeof(actual)); check_equal(n,&snapshot,sizeof(snapshot)); check_equal(&owner->viewport,&saved,sizeof(saved)); check_equal(owner->point_count,0u); check_equal(owner->contour_count,0u); check_equal(owner->vertex_count,0u); check_equal(owner->math_count,checkpoint); check_equal(owner->status,GTY_OK);
    }
    }
    it("keeps independent geometry borrows while reusing the same declaration at different viewport sizes") {
        unsigned index = node(GTY_SVG_SHAPE,UINT_MAX); gty_svg_node *n = &owner->nodes[index]; n->primitive.kind = GTY_SVG_RECT; primitive_declaration(&n->primitive,2u,"calc(50%)"); primitive_declaration(&n->primitive,3u,"calc(25%)");
        gty_svg_primitive_storage first_storage,second_storage; gty_svg_geometry first,second;
        check_equal(gty_svg_geometry_get(owner,n,gty_svg_initial_style(),&first_storage,&first),GTY_OK); uint64_t before = hash(first.path.points,first.path.point_count*sizeof(*first.path.points));
        owner->viewport = (gty_svg_viewport){.width = 128.,.height = 64.}; check_equal(gty_svg_geometry_get(owner,n,gty_svg_initial_style(),&second_storage,&second),GTY_OK);
        check_equal(first.path.points[2].x,512.); check_equal(first.path.points[2].y,256.); check_equal(second.path.points[2].x,64.); check_equal(second.path.points[2].y,16.); check_equal(hash(first.path.points,first.path.point_count*sizeof(*first.path.points)),before);
        gty_svg_box bounds; unsigned visits = 0u; check_equal(gty_svg_geometry_bounds(owner,index,true,gty_svg_identity(),gty_svg_initial_style(),&visits,&bounds),GTY_OK); gty_svg_box expected = {0.,0.,64.,16.,true}; same_box(bounds,expected,0.);
    }
    for (unsigned shape = 0u; shape < 3u; ++shape) {
    it("retains positioned degenerate geometry bounds and suppresses stroke for zero sizes shape=%u",shape) {
        unsigned index = node(GTY_SVG_SHAPE,UINT_MAX); gty_svg_node *n = &owner->nodes[index]; n->primitive.kind = shape == 0u ? GTY_SVG_RECT : shape == 1u ? GTY_SVG_CIRCLE : GTY_SVG_ELLIPSE;
        primitive_declaration(&n->primitive,0u,"calc(6.25%)"); primitive_declaration(&n->primitive,1u,"calc(-6.25%)"); primitive_declaration(&n->primitive,2u,"calc(50% - 50%)"); n->primitive.values[3] = shape == 1u ? 0. : 32.;
        gty_svg_primitive_storage storage; gty_svg_geometry geometry; check_equal(gty_svg_geometry_get(owner,n,gty_svg_initial_style(),&storage,&geometry),GTY_OK); check_true(geometry.paint_empty); check_true(geometry.fill_empty);
        FT_Outline result; check_equal(gty_svg_stroke_outline(owner,index,stroke(2u),gty_svg_identity(),&result),GTY_OK); check_equal(result.n_points,0u);
        unsigned visits = 0u; gty_svg_box bounds; check_equal(gty_svg_geometry_bounds(owner,index,true,gty_svg_identity(),gty_svg_initial_style(),&visits,&bounds),GTY_OK);
        gty_svg_box expected = {64.,shape == 2u ? -96. : -64.,64.,shape == 1u ? -64. : shape == 2u ? -32. : -32.,true}; same_box(bounds,expected,0.);
    }
    }
    it("borrows cached paths and vertices without generating geometry or consuming work") {
        unsigned index = node(GTY_SVG_SHAPE,UINT_MAX); check_equal(path(index,"M10 20L30 40"),GTY_OK); check_equal(gty_svg_compile_vertices(owner,&owner->nodes[index]),GTY_OK); owner->work_left = owner->glyph_work = 0u;
        gty_svg_primitive_storage storage; gty_svg_geometry geometry; check_equal(gty_svg_geometry_get(owner,&owner->nodes[index],gty_svg_initial_style(),&storage,&geometry),GTY_OK); check_equal((const void *)geometry.path.points,(const void *)owner->points); check_equal((const void *)geometry.vertices,(const void *)owner->vertices); check_equal(geometry.path.point_count,2u); check_equal(geometry.vertex_count,2u);
    }
    for (unsigned percent = 0u; percent < 2u; ++percent) for (unsigned aspect = 0u; aspect < 3u; ++aspect) for (unsigned sign = 0u; sign < 2u; ++sign) {
    it("resolves signed dash expressions in the viewBox normalized diagonal independently of aspect ratio percent=%u aspect=%u sign=%u",percent,aspect,sign) {
        owner->viewport = (gty_svg_viewport){.width = 640.,.height = 640.,.box = {13.,-17.,448.,64.},.has_box = true,.none = aspect == 2u,.slice = aspect == 1u};
        gty_svg_dash declaration = dash_declaration(sign ? percent ? "calc(-20%)" : "calc(-10% - 32px)" : percent ? "calc(20%)" : "calc(10% + 32px)"); unsigned checkpoint = owner->math_count; uint64_t original = hash(owner->math_ops,checkpoint*sizeof(*owner->math_ops)); double result = 1234.;
        check_equal(declaration.percent,percent != 0u); check_equal(gty_svg_dash_length(owner,declaration,&result),GTY_OK); check_equal(result,sign ? -64. : 64.); check_equal(owner->math_count,checkpoint); check_equal(hash(owner->math_ops,checkpoint*sizeof(*owner->math_ops)),original);
    }
    }
    for (unsigned i = 0u; i < 7u; ++i) {
    it("propagates dash used domains limits and underflow without publishing numeric output case=%u",i) {
        static const char *bad[] = {"calc(64px/sign(50% - 512px))","calc(sin(asin(2*sign(25%)))*1px)","calc(log(sign(25% - 512px))*1px)","calc(sqrt(sign(25% - 512px))*1px)","calc(100%*1000000)","calc(exp(-1000*sign(25%))*1px)","1e-300%"};
        gty_svg_dash declaration = dash_declaration(bad[i]); if (i == 6u) owner->viewport.width = owner->viewport.height = 1e-100; double result = 1234.; check_equal(gty_svg_dash_length(owner,declaration,&result),i < 4u ? GTY_INVALID_DATA : GTY_CAPACITY_EXCEEDED); check_equal(result,1234.);
    }
    }
    for (unsigned budget = 0u; budget < 2u; ++budget) for (unsigned shortfall = 0u; shortfall < 2u; ++shortfall) for (unsigned odd = 0u; odd < 2u; ++odd) {
    it("evaluates computed all-zero lists once per declaration before explicit solid behavior and skips unused offset budget=%u shortfall=%u odd=%u",budget,shortfall,odd) {
        unsigned shape = node(GTY_SVG_SHAPE,UINT_MAX); check_equal(path(shape,"M0 0H256"),GTY_OK); gty_svg_dash entries[3]; for (unsigned i = 0u; i < 3u; ++i) entries[i] = dash_declaration("calc(25% - 256px)");
        gty_svg_style style = stroke(0u); style.dashes = entries; style.dash_count = odd ? 3u : 2u; style.dash_offset = dash_declaration("calc(64px/sign(50% - 512px))"); uint64_t cost = style.dash_count*8u*entries[0].math.count; if (budget) owner->work_left = cost-shortfall; else owner->glyph_work = cost-shortfall;
        gty_svg_path_view source = {owner->points,owner->contours,owner->closed,NULL,owner->point_count,owner->contour_count},result,original; memset(&result,0xa5,sizeof(result)); memcpy(&original,&result,sizeof(original)); check_equal(gty_svg_dash_path(owner,shape,style,1./64.,source,&result),shortfall ? GTY_CAPACITY_EXCEEDED : GTY_OK);
        if (shortfall) check_equal(&result,&original,sizeof(original)); else { check_equal((const void *)result.points,(const void *)source.points); check_equal(result.point_count,source.point_count); check_equal(result.contour_count,source.contour_count); check_equal(budget ? owner->work_left : owner->glyph_work,UINT64_C(0)); }
    }
    }
    for (unsigned scale = 0u; scale < 3u; ++scale) {
    it("rejects negative used dash entries before changing path output scale=%u",scale) {
        unsigned shape = node(GTY_SVG_SHAPE,UINT_MAX); check_equal(path(shape,"M0 0H256"),GTY_OK); owner->viewport.width = owner->viewport.height = 128.*(1u<<scale); gty_svg_dash entries[] = {dash_declaration("calc(25% - 64px)"),{64.,false,{0}}}; gty_svg_style style = stroke(0u); style.dashes = entries; style.dash_count = 2u;
        gty_svg_path_view source = {owner->points,owner->contours,owner->closed,NULL,owner->point_count,owner->contour_count},result,original; memset(&result,0xa5,sizeof(result)); memcpy(&original,&result,sizeof(original)); check_equal(gty_svg_dash_path(owner,shape,style,1./64.,source,&result),scale ? GTY_OK : GTY_INVALID_DATA); if (!scale) check_equal(&result,&original,sizeof(original));
    }
    }
    it("ignores unused dash expressions while measuring the required undashed stroke reference box") {
        unsigned shape = node(GTY_SVG_SHAPE,UINT_MAX); check_equal(path(shape,"M10 20H90"),GTY_OK); gty_svg_style style = stroke(2u); gty_svg_dash entries[] = {dash_declaration("calc(64px/sign(50% - 512px))"),{64.,false,{0}}}; style.dashes = entries; style.dash_count = 2u; style.dash_offset = entries[0]; gty_svg_box actual; check_equal(box(shape,false,gty_svg_identity(),style,&actual),GTY_OK); const gty_svg_box expected = {5.,15.,95.,25.,true}; same_box(actual,expected,1e-8);
    }
    for (unsigned axis = 0u; axis < 4u; ++axis) for (unsigned boxed = 0u; boxed < 2u; ++boxed) for (unsigned aspect = 0u; aspect < 3u; ++aspect) {
    it("resolves marker dimensions from parent axes and refs from the marker viewport independently of letterboxing axis=%u boxed=%u aspect=%u",axis,boxed,aspect) {
        owner->viewport = (gty_svg_viewport){.width = 640.,.height = 320.,.box = {-9.,13.,448.,64.},.has_box = true,.none = aspect == 2u,.slice = aspect == 1u}; gty_svg_viewport saved; memcpy(&saved,&owner->viewport,sizeof(saved));
        for (unsigned literal = 0u; literal < 2u; ++literal) {
            gty_svg_marker marker = {.viewport = {.width = 128.,.height = 64.,.box = {7.,-11.,256.,128.},.has_box = boxed != 0u,.none = aspect == 2u,.slice = aspect == 1u}}; marker_declaration(&marker,axis,literal ? "25%" : "calc(25% + 1px)"); gty_svg_marker original; memcpy(&original,&marker,sizeof(original));
            unsigned checkpoint = owner->math_count; uint64_t original_pool = hash(owner->math_ops,checkpoint*sizeof(*owner->math_ops)); gty_svg_marker_frame frame; memset(&frame,0xa5,sizeof(frame)); check_equal(gty_svg_marker_layout(owner,&marker,gty_svg_initial_style(),&frame),GTY_OK); check_false(frame.empty);
            double expected = axis == 0u ? 112. : axis == 1u ? 16. : axis == 2u ? boxed ? 64. : 32. : boxed ? 32. : 16.; expected += literal ? 0. : 1.;
            check_equal(frame.viewport.width,axis == 0u ? expected : 128.); check_equal(frame.viewport.height,axis == 1u ? expected : 64.); check_equal(frame.ref[0],axis == 2u ? expected : 0.); check_equal(frame.ref[1],axis == 3u ? expected : 0.);
            check_equal(&marker,&original,sizeof(original)); check_equal(&owner->viewport,&saved,sizeof(saved)); check_equal(owner->math_count,checkpoint); check_equal(hash(owner->math_ops,checkpoint*sizeof(*owner->math_ops)),original_pool);
        }
    }
    }
    for (unsigned boxed = 0u; boxed < 2u; ++boxed) for (unsigned offset = 0u; offset < 3u; ++offset) {
    it("resolves marker refs after both used dimensions and reevaluates one definition across parent viewports boxed=%u offset=%u",boxed,offset) {
        gty_svg_marker marker = {.viewport = {.box = {7.,-11.,256.,128.},.has_box = boxed != 0u}}; marker_declaration(&marker,0u,"calc(25% + 32px)"); marker_declaration(&marker,1u,"calc(50% + 16px)"); marker_declaration(&marker,2u,"calc(50% - 16px)"); marker_declaration(&marker,3u,"calc(25% + 8px)"); unsigned checkpoint = owner->math_count;
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            unsigned scale = (offset+stage)%3u; owner->viewport.width = 128.*(1u<<scale); owner->viewport.height = 64.*(1u<<scale); gty_svg_marker_frame frame; check_equal(gty_svg_marker_layout(owner,&marker,gty_svg_initial_style(),&frame),GTY_OK); check_false(frame.empty);
            static const double widths[] = {64.,96.,160.},heights[] = {48.,80.,144.},x[] = {16.,32.,64.},y[] = {20.,28.,44.}; check_equal(frame.viewport.width,widths[scale]); check_equal(frame.viewport.height,heights[scale]); check_equal(frame.ref[0],boxed ? 112. : x[scale]); check_equal(frame.ref[1],boxed ? 40. : y[scale]); check_equal(owner->math_count,checkpoint);
        }
    }
    }
    for (unsigned axis = 0u; axis < 4u; ++axis) for (unsigned scale = 0u; scale < 3u; ++scale) {
    it("rejects negative marker dimensions allows zero emptiness and retains signed refs axis=%u scale=%u",axis,scale) {
        double dimension = 128.*(1u<<scale); owner->viewport.width = owner->viewport.height = dimension; gty_svg_marker marker = {.viewport = {.width = dimension,.height = dimension}}; marker_declaration(&marker,axis,"calc(25% - 64px)");
        gty_svg_marker_frame frame,original; memset(&frame,0xa5,sizeof(frame)); memcpy(&original,&frame,sizeof(original)); bool invalid = axis < 2u && scale == 0u; check_equal(gty_svg_marker_layout(owner,&marker,gty_svg_initial_style(),&frame),invalid ? GTY_INVALID_DATA : GTY_OK);
        if (invalid) check_equal(&frame,&original,sizeof(original)); else { check_equal(frame.empty,axis < 2u && scale == 1u); double value = axis == 0u ? frame.viewport.width : axis == 1u ? frame.viewport.height : frame.ref[axis-2u]; check_equal(value,scale == 0u ? -32. : scale == 1u ? 0. : 64.); }
    }
    }
    for (unsigned error = 0u; error < 7u; ++error) for (unsigned axis = 0u; axis < 4u; ++axis) {
    it("does not publish partial marker layouts on used domain range and underflow failures error=%u axis=%u",error,axis) {
        static const char *text[] = {"calc(64px/sign(50% - 512px))","calc(sin(asin(2*sign(25%)))*1px)","calc(log(sign(25% - 512px))*1px)","calc(sqrt(sign(25% - 512px))*1px)","calc(100%*1000000)","calc(exp(-1000*sign(25%))*1px)","1e-300%"};
        gty_svg_marker marker = {.viewport = {.width = 1024.,.height = 1024.}}; if (error == 6u) marker.viewport.width = marker.viewport.height = owner->viewport.width = owner->viewport.height = 1e-100; marker_declaration(&marker,axis,text[error]);
        gty_svg_marker_frame frame,original; memset(&frame,0xa5,sizeof(frame)); memcpy(&original,&frame,sizeof(original)); gty_svg_viewport saved; memcpy(&saved,&owner->viewport,sizeof(saved)); check_equal(gty_svg_marker_layout(owner,&marker,gty_svg_initial_style(),&frame),error < 4u ? GTY_INVALID_DATA : GTY_CAPACITY_EXCEEDED); check_equal(&frame,&original,sizeof(original)); check_equal(&owner->viewport,&saved,sizeof(saved));
    }
    }
    for (unsigned axis = 0u; axis < 4u; ++axis) for (unsigned budget = 0u; budget < 2u; ++budget) for (unsigned shortfall = 0u; shortfall < 2u; ++shortfall) {
    it("charges exact marker used-expression work and commits no partial layout on exhaustion axis=%u budget=%u shortfall=%u",axis,budget,shortfall) {
        gty_svg_marker marker = {.viewport = {.width = 1024.,.height = 1024.}}; marker_declaration(&marker,axis,"calc(25% + 1px)"); uint64_t cost = 8u*marker.math[axis].count; if (budget) owner->work_left = cost-shortfall; else owner->glyph_work = cost-shortfall;
        gty_svg_marker_frame frame,original; memset(&frame,0xa5,sizeof(frame)); memcpy(&original,&frame,sizeof(original)); check_equal(gty_svg_marker_layout(owner,&marker,gty_svg_initial_style(),&frame),shortfall ? GTY_CAPACITY_EXCEEDED : GTY_OK); if (shortfall) check_equal(&frame,&original,sizeof(original)); else { double value = axis == 0u ? frame.viewport.width : axis == 1u ? frame.viewport.height : frame.ref[axis-2u]; check_equal(value,257.); }
    }
    }
    for (unsigned empty = 0u; empty < 4u; ++empty) for (unsigned ref = 0u; ref < 2u; ++ref) {
    it("keeps explicit empty-marker semantics without evaluating unused reference math empty=%u ref=%u",empty,ref) {
        gty_svg_marker marker = {.viewport = {.width = empty == 0u ? 0. : 128.,.height = empty == 1u ? 0. : 128.,.has_box = empty >= 2u,.box = {0.,0.,empty == 2u ? 0. : 128.,empty == 3u ? 0. : 128.}}}; marker_declaration(&marker,ref+2u,"calc(1px/sign(25% - 32px))"); owner->glyph_work = 0u;
        gty_svg_marker_frame frame; check_equal(gty_svg_marker_layout(owner,&marker,gty_svg_initial_style(),&frame),GTY_OK); check_true(frame.empty); check_equal(frame.ref[0],0.); check_equal(frame.ref[1],0.); check_equal(owner->glyph_work,UINT64_C(0));
    }
    }
    for (unsigned stroke_units = 0u; stroke_units < 2u; ++stroke_units) for (unsigned computed = 0u; computed < 2u; ++computed) for (unsigned axis = 0u; axis < 2u; ++axis) {
    it("skips unused ref math after zero stroke-width scaling but evaluates it for user units stroke_units=%u computed=%u axis=%u",stroke_units,computed,axis) {
        gty_svg_marker marker = {.viewport = {.width = 3.,.height = 3.},.stroke_units = stroke_units != 0u}; marker_declaration(&marker,axis+2u,"calc(1px/sign(50% - 1.5px))"); gty_svg_style style = stroke(2u); if (computed) style = used_stroke("calc(25% - 256px)"); else style.stroke_width = 0.;
        if (stroke_units) owner->glyph_work = 8u*style.stroke_math.count; gty_svg_marker_frame frame,original; memset(&frame,0xa5,sizeof(frame)); memcpy(&original,&frame,sizeof(original));
        check_equal(gty_svg_marker_layout(owner,&marker,style,&frame),stroke_units ? GTY_OK : GTY_INVALID_DATA); if (stroke_units) { check_true(frame.empty); check_equal(frame.units,0.); check_equal(frame.ref[0],0.); check_equal(frame.ref[1],0.); check_equal(owner->glyph_work,UINT64_C(0)); } else check_equal(&frame,&original,sizeof(original));
    }
    }
    for (unsigned empty = 0u; empty < 2u; ++empty) for (unsigned axis = 0u; axis < 2u; ++axis) {
    it("evaluates stroke-scale errors only after nonempty dimensions and preserves atomic output empty=%u axis=%u",empty,axis) {
        gty_svg_marker marker = {.viewport = {.width = empty && !axis ? 0. : 3.,.height = empty && axis ? 0. : 3.},.stroke_units = true}; gty_svg_style style = used_stroke("calc(1px/sign(50% - 512px))"); if (empty) owner->glyph_work = 0u;
        gty_svg_marker_frame frame,original; memset(&frame,0xa5,sizeof(frame)); memcpy(&original,&frame,sizeof(original)); check_equal(gty_svg_marker_layout(owner,&marker,style,&frame),empty ? GTY_OK : GTY_INVALID_DATA); if (empty) { check_true(frame.empty); check_equal(owner->glyph_work,UINT64_C(0)); } else check_equal(&frame,&original,sizeof(original));
    }
    }
    for (unsigned computed = 0u; computed < 2u; ++computed) {
    it("returns a stroke scale separately without multiplying marker dimensions or refs twice computed=%u",computed) {
        gty_svg_marker marker = {.viewport = {.width = 3.,.height = 1.5},.stroke_units = true}; marker_declaration(&marker,2u,"calc(50%)"); marker_declaration(&marker,3u,"calc(50%)"); gty_svg_style style = stroke(2u); if (computed) style = used_stroke("calc(6.25%)"); else style.stroke_width = 64.; gty_svg_marker_frame frame;
        check_equal(gty_svg_marker_layout(owner,&marker,style,&frame),GTY_OK); check_false(frame.empty); check_equal(frame.units,64.); check_equal(frame.viewport.width,3.); check_equal(frame.viewport.height,1.5); check_equal(frame.ref[0],1.5); check_equal(frame.ref[1],.75);
    }
    }
    for (unsigned radial = 0u; radial < 2u; ++radial) for (unsigned axis = 0u; axis < (radial ? 6u : 4u); ++axis) for (unsigned object = 0u; object < 2u; ++object) for (unsigned aspect = 0u; aspect < 3u; ++aspect) {
    it("resolves gradient math and literal percentages using actual axes and normalized radial diagonal radial=%u axis=%u object=%u aspect=%u",radial,axis,object,aspect) {
        unsigned index = node(radial ? GTY_SVG_RADIAL : GTY_SVG_LINEAR,UINT_MAX); gty_svg_gradient *gradient = &owner->nodes[index].gradient; gradient->object = object != 0u;
        owner->viewport = (gty_svg_viewport){.width = 640.,.height = 640.,.box = {13.,-17.,448.,64.},.has_box = true,.none = aspect == 2u,.slice = aspect == 1u};
        for (unsigned literal = 0u; literal < 2u; ++literal) {
            gradient_declaration(gradient,axis,literal ? "25%" : "calc(25% + 1px)"); unsigned checkpoint = owner->math_count; uint64_t original = hash(owner->math_ops,checkpoint*sizeof(*owner->math_ops));
            double expected = object ? .25 : radial ? axis == 2u || axis == 5u ? 80. : axis == 0u || axis == 3u ? 112. : 16. : axis&1u ? 16. : 112.;
            double values[6] = {1234.,1234.,1234.,1234.,1234.,1234.}; check_equal(gty_svg_gradient_coordinates(owner,&owner->nodes[index],values),GTY_OK); check_equal(values[axis],expected+(literal ? 0. : 1.));
            if (!radial) { check_equal(values[4],1234.); check_equal(values[5],1234.); } check_equal(owner->math_count,checkpoint); check_equal(hash(owner->math_ops,checkpoint*sizeof(*owner->math_ops)),original);
        }
    }
    }
    for (unsigned radial = 0u; radial < 2u; ++radial) for (unsigned axis = 0u; axis < (radial ? 6u : 4u); ++axis) for (unsigned reference = 0u; reference < 3u; ++reference) {
    it("reevaluates immutable gradient declarations in successive viewports and rejects negative used radii radial=%u axis=%u reference=%u",radial,axis,reference) {
        unsigned index = node(radial ? GTY_SVG_RADIAL : GTY_SVG_LINEAR,UINT_MAX); gty_svg_gradient *gradient = &owner->nodes[index].gradient; gradient_declaration(gradient,axis,"calc(25% - 64px)"); unsigned checkpoint = owner->math_count;
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            unsigned scale = (stage+reference)%3u; owner->viewport.width = owner->viewport.height = 128.*(1u<<scale); double values[6] = {1234.,1234.,1234.,1234.,1234.,1234.},original[6]; memcpy(original,values,sizeof(values));
            bool invalid = radial && (axis == 2u || axis == 5u) && scale == 0u; check_equal(gty_svg_gradient_coordinates(owner,&owner->nodes[index],values),invalid ? GTY_INVALID_DATA : GTY_OK);
            if (invalid) check_equal(values,original,sizeof(values)); else check_equal(values[axis],scale == 0u ? -32. : scale == 1u ? 0. : 64.); check_equal(owner->math_count,checkpoint);
        }
    }
    }
    for (unsigned error = 0u; error < 7u; ++error) for (unsigned axis = 0u; axis < 6u; ++axis) {
    it("preserves all gradient coordinate output on used domain range and underflow errors error=%u axis=%u",error,axis) {
        static const char *text[] = {"calc(64px/sign(50% - 512px))","calc(sin(asin(2*sign(25%)))*1px)","calc(log(sign(25% - 512px))*1px)","calc(sqrt(sign(25% - 512px))*1px)","calc(100%*1000000)","calc(exp(-1000*sign(25%))*1px)","1e-300%"};
        unsigned index = node(GTY_SVG_RADIAL,UINT_MAX); gradient_declaration(&owner->nodes[index].gradient,axis,text[error]); if (error == 6u) owner->viewport.width = owner->viewport.height = 1e-100;
        double values[6] = {1.,2.,3.,4.,5.,6.},original[6]; memcpy(original,values,sizeof(values)); check_equal(gty_svg_gradient_coordinates(owner,&owner->nodes[index],values),error < 4u ? GTY_INVALID_DATA : GTY_CAPACITY_EXCEEDED); check_equal(values,original,sizeof(values));
    }
    }
    for (unsigned budget = 0u; budget < 2u; ++budget) for (unsigned shortfall = 0u; shortfall < 2u; ++shortfall) {
    it("charges exact gradient expression work without partial coordinate publication budget=%u shortfall=%u",budget,shortfall) {
        unsigned index = node(GTY_SVG_LINEAR,UINT_MAX); gty_svg_gradient *gradient = &owner->nodes[index].gradient; gradient_declaration(gradient,3u,"calc(25% + 1px)"); uint64_t cost = 8u*gradient->math[3].count; if (budget) owner->work_left = cost-shortfall; else owner->glyph_work = cost-shortfall;
        double values[6] = {1.,2.,3.,4.,5.,6.},original[6]; memcpy(original,values,sizeof(values)); check_equal(gty_svg_gradient_coordinates(owner,&owner->nodes[index],values),shortfall ? GTY_CAPACITY_EXCEEDED : GTY_OK); if (shortfall) check_equal(values,original,sizeof(values)); else check_equal(values[3],257.);
    }
    }
    for (unsigned radial = 0u; radial < 2u; ++radial) for (unsigned literal = 0u; literal < 2u; ++literal) {
    it("resolves percentage gradients in a zero viewport without mistaking zero for underflow radial=%u literal=%u",radial,literal) {
        unsigned index = node(radial ? GTY_SVG_RADIAL : GTY_SVG_LINEAR,UINT_MAX); gty_svg_gradient *gradient = &owner->nodes[index].gradient;
        for (unsigned axis = 0u; axis < (radial ? 6u : 4u); ++axis) gradient_declaration(gradient,axis,literal ? "25%" : "calc(25% + 1px)");
        owner->viewport.width = owner->viewport.height = 0.; double values[6] = {0}; check_equal(gty_svg_gradient_coordinates(owner,&owner->nodes[index],values),GTY_OK); for (unsigned axis = 0u; axis < (radial ? 6u : 4u); ++axis) check_equal(values[axis],literal ? 0. : 1.);
    }
    }
    for (unsigned error = 0u; error < 4u; ++error) {
    it("propagates gradient reference range and corrupted view failures atomically error=%u",error) {
        unsigned index = node(GTY_SVG_LINEAR,UINT_MAX); gradient_declaration(&owner->nodes[index].gradient,3u,"calc(25% + 1px)");
        if (error == 0u) owner->viewport.height = 1e13; else if (error == 1u) owner->viewport.height = INFINITY; else if (error == 2u) owner->viewport.height = -1.; else ++owner->nodes[index].gradient.math[3].first;
        double values[6] = {1.,2.,3.,4.,5.,6.},original[6]; memcpy(original,values,sizeof(values)); check_equal(gty_svg_gradient_coordinates(owner,&owner->nodes[index],values),error < 3u ? GTY_CAPACITY_EXCEEDED : GTY_INVALID_DATA); check_equal(values,original,sizeof(values));
    }
    }
    it("rejects nongradient coordinate requests without changing output") {
        unsigned index = node(GTY_SVG_SHAPE,UINT_MAX); double values[6] = {1.,2.,3.,4.,5.,6.},original[6]; memcpy(original,values,sizeof(values)); check_equal(gty_svg_gradient_coordinates(owner,&owner->nodes[index],values),GTY_INVALID_DATA); check_equal(values,original,sizeof(values));
    }
    for (unsigned axis = 0u; axis < 4u; ++axis) for (unsigned object = 0u; object < 2u; ++object) for (unsigned aspect = 0u; aspect < 3u; ++aspect) {
    it("resolves each frame expression from the selected viewport dimension or unit square axis=%u object=%u aspect=%u",axis,object,aspect) {
        owner->viewport = (gty_svg_viewport){.width = 640.,.height = 320.,.box = {-9.,13.,448.,64.},.has_box = true,.none = aspect == 2u,.slice = aspect == 1u};
        gty_svg_frame frame = {0}; frame_declaration(&frame,axis,"calc(25% + 1px)"); unsigned checkpoint = owner->math_count; double value = 1234.; check_equal(gty_svg_frame_length(owner,&frame,axis,object != 0u,&value),GTY_OK); check_equal(value,object ? 1.25 : axis&1u ? 17. : 113.); check_equal(owner->math_count,checkpoint);
        frame_declaration(&frame,axis,"25%"); check_equal(gty_svg_frame_length(owner,&frame,axis,object != 0u,&value),GTY_OK); check_equal(value,object ? .25 : axis&1u ? 16. : 112.);
    }
    }
    for (unsigned axis = 0u; axis < 4u; ++axis) for (unsigned reference = 0u; reference < 3u; ++reference) {
    it("allows signed positions and zero sizes while rejecting actual negative frame sizes axis=%u reference=%u",axis,reference) {
        owner->viewport.width = owner->viewport.height = 128.*(1u<<reference); gty_svg_frame frame = {0}; frame_declaration(&frame,axis,"calc(25% - 64px)"); double value = 1234.; bool valid = axis < 2u || reference != 0u; check_equal(gty_svg_frame_length(owner,&frame,axis,false,&value),valid ? GTY_OK : GTY_INVALID_DATA); check_equal(value,valid ? reference == 0u ? -32. : reference == 1u ? 0. : 64. : 1234.);
    }
    }
    for (unsigned override = 0u; override < 4u; ++override) {
    it("chooses only the explicitly overridden use width or height expression axis_mask=%u",override) {
        owner->viewport.width = 448.; owner->viewport.height = 64.; gty_svg_node target = {0},use = {0}; frame_declaration(&target.frame,2u,"calc(25% + 1px)"); frame_declaration(&target.frame,3u,"calc(25% + 1px)");
        if (override&1u) frame_declaration(&use.frame,2u,"64"); if (override&2u) frame_declaration(&use.frame,3u,"32"); gty_svg_viewport actual; bool empty = true; check_equal(gty_svg_frame_view(owner,&target,gty_svg_initial_style(),&use,&use.style,&actual,&empty),GTY_OK); check_false(empty); check_equal(actual.width,override&1u ? 64. : 113.); check_equal(actual.height,override&2u ? 32. : 17.);
    }
    }
    for (unsigned axis = 2u; axis < 4u; ++axis) {
    it("does not evaluate an unselected target dimension when a use overrides it axis=%u",axis) {
        owner->viewport.width = owner->viewport.height = 64.; gty_svg_node target = {0},use = {0}; target.frame.viewport.width = target.frame.viewport.height = 128.; frame_declaration(&target.frame,axis,"calc(64px/sign(50% - 32px))"); frame_declaration(&use.frame,axis,"128"); gty_svg_viewport actual; bool empty; check_equal(gty_svg_frame_view(owner,&target,gty_svg_initial_style(),&use,&use.style,&actual,&empty),GTY_OK); check_equal(actual.width,128.); check_equal(actual.height,128.);
    }
    }
    for (unsigned failure = 0u; failure < 3u; ++failure) {
    it("keeps frame translation viewport and image outputs unchanged after a used error kind=%u",failure) {
        owner->viewport.width = 448.; owner->viewport.height = 64.; gty_svg_node target = {0}; target.frame.viewport.width = target.frame.viewport.height = 128.; frame_declaration(&target.frame,0u,"calc(25% + 1px)");
        frame_declaration(&target.frame,failure == 1u ? 3u : 1u,failure == 1u ? "calc(25% - 32px)" : "calc(64px/sign(50% - 32px))"); if (failure == 2u) owner->glyph_work = 0u;
        gty_svg_matrix actual,original; gty_svg_viewport view,prior; memset(&actual,0x5a,sizeof(actual)); memcpy(&original,&actual,sizeof(actual)); memset(&view,0x5a,sizeof(view)); memcpy(&prior,&view,sizeof(view)); bool empty = true;
        gty_status expected = failure == 2u ? GTY_CAPACITY_EXCEEDED : GTY_INVALID_DATA;
        if (failure == 1u) { check_equal(gty_svg_frame_view(owner,&target,gty_svg_initial_style(),NULL,NULL,&view,&empty),expected); check_true(empty); }
        else { check_equal(gty_svg_frame_position(owner,&target.frame,gty_svg_identity(),&actual),expected); check_equal(gty_svg_image_frame(owner,&target,gty_svg_initial_style(),gty_svg_identity(),&actual,&view),expected); }
        check_equal(&actual,&original,sizeof(actual)); check_equal(&view,&prior,sizeof(view)); check_equal(owner->viewport.width,448.); check_equal(owner->viewport.height,64.);
    }
    }
    for (unsigned budget = 0u; budget < 2u; ++budget) for (unsigned shortfall = 0u; shortfall < 2u; ++shortfall) {
    it("uses bounded glyph and face work for frame math budget=%u shortfall=%u",budget,shortfall) {
        gty_svg_frame frame = {0}; frame_declaration(&frame,0u,"calc(25% + 1px)"); double value; uint64_t before = owner->work_left; check_equal(gty_svg_frame_length(owner,&frame,0u,false,&value),GTY_OK); uint64_t cost = before-owner->work_left; check_greater(cost,UINT64_C(0)); if (budget) owner->work_left = cost-shortfall; else owner->glyph_work = cost-shortfall; value = 1234.; check_equal(gty_svg_frame_length(owner,&frame,0u,false,&value),shortfall ? GTY_CAPACITY_EXCEEDED : GTY_OK); check_equal(value,shortfall ? 1234. : 257.); if (!shortfall) check_equal(budget ? owner->work_left : owner->glyph_work,UINT64_C(0));
    }
    }
    for (unsigned kind = 0u; kind < 3u; ++kind) {
    it("rejects used frame range underflow and invalid axis without committing output kind=%u",kind) {
        gty_svg_frame frame = {0}; frame_declaration(&frame,0u,kind == 1u ? "calc(exp(-1000*sign(25%))*1px)" : "calc(100%*1000000)"); double value = 1234.; check_equal(gty_svg_frame_length(owner,&frame,kind == 2u ? 4u : 0u,false,&value),kind == 2u ? GTY_INVALID_DATA : GTY_CAPACITY_EXCEEDED); check_equal(value,1234.);
    }
    }
    static const struct { const char *source; double expected[4]; } used_widths[] = {
        {"calc(12.5% + 16px)",{32,48,80,144}}, {"min(25%,64px)",{32,64,64,64}}, {"max(6.25%,32px)",{32,32,32,64}},
        {"clamp(32px,12.5%,96px)",{32,32,64,96}}, {"hypot(18.75%,25%)",{40,80,160,320}},
        {"round(nearest,12.5%,32px)",{32,32,64,128}}, {"mod(25% - 96px,64px)",{0,32,32,32}},
        {"calc(sin(atan2(25%,64px))*hypot(25%,64px))",{32,64,128,256}},
        {"calc(pow(sign(25% - 96px),2)*64px)",{64,64,64,64}}, {"calc(sign(25%)*64)",{64,64,64,64}}
    };
    for (unsigned i = 0u; i < sizeof(used_widths)/sizeof(*used_widths); ++i) {
    it("resolves typed stroke math in each actual viewport without mutating the declaration case=%u",i) {
        gty_svg_style style = used_stroke(used_widths[i].source); check_greater(style.stroke_math.count,0u); check_false(gty_svg_stroke_zero(style)); unsigned checkpoint = owner->math_count; uint64_t original = hash(owner->math_ops,checkpoint*sizeof(*owner->math_ops));
        for (unsigned j = 0u; j < 4u; ++j) { owner->viewport.width = owner->viewport.height = 128.*(1u<<j); double width = 1234.; check_equal(gty_svg_stroke_width(owner,style,&width),GTY_OK); check_within(width,used_widths[i].expected[j],1e-12); }
        check_equal(owner->math_count,checkpoint); check_equal(hash(owner->math_ops,checkpoint*sizeof(*owner->math_ops)),original);
    }
    }
    for (unsigned i = 0u; i < 3u; ++i) for (unsigned reference = 0u; reference < 3u; ++reference) {
    it("propagates used negative domain and range failures without committing a stroke width case=%u reference=%u",i,reference) {
        static const char *source[] = {"calc(sign(50% - 128px)*64)","calc(64px/sign(50% - 128px))","calc(sin(asin(2*sign(50% - 128px)))*64px)"};
        gty_svg_style style = used_stroke(source[i]); owner->viewport.width = owner->viewport.height = 128.*(1u<<reference); double width = 1234.;
        bool valid = i == 0u ? reference != 0u : i == 1u ? reference == 2u : reference == 1u;
        check_equal(gty_svg_stroke_width(owner,style,&width),valid ? GTY_OK : GTY_INVALID_DATA); check_equal(width,valid ? reference == 1u ? 0. : 64. : 1234.);
    }
    }
    for (unsigned kind = 0u; kind < 3u; ++kind) {
    it("rejects actual used numeric limits and preserves the width output kind=%u",kind) {
        static const char *source[] = {"calc(100%*1000000)","calc(exp(-1000*abs(sign(25%)))*1px)","calc(pow(10000000*sign(25%),2)*1px)"};
        gty_svg_style style = used_stroke(source[kind]); double width = 1234.; check_equal(gty_svg_stroke_width(owner,style,&width),GTY_CAPACITY_EXCEEDED); check_equal(width,1234.);
    }
    }
    for (unsigned literal = 0u; literal < 2u; ++literal) for (unsigned aspect = 0u; aspect < 3u; ++aspect) {
    it("uses viewBox normalized diagonal for literal and computed strokes across meet slice none literal=%u aspect=%u",literal,aspect) {
        owner->viewport = (gty_svg_viewport){.width = 640.,.height = 640.,.box = {13.,-17.,448.,64.},.has_box = true,.none = aspect == 2u,.slice = aspect == 1u};
        gty_svg_style style = literal ? stroke(2u) : used_stroke("calc(10% + 32px)"); if (literal) { style.stroke_width = .2; style.stroke_percent = true; }
        double diagonal = 1234.,width = 1234.; check_equal(gty_svg_viewport_diagonal(owner,&diagonal),GTY_OK); check_equal(diagonal,320.); check_equal(gty_svg_stroke_width(owner,style,&width),GTY_OK); check_equal(width,64.);
    }
    }
    for (unsigned budget = 0u; budget < 2u; ++budget) for (unsigned shortfall = 0u; shortfall < 2u; ++shortfall) {
    it("charges exact glyph and face work for used stroke math without a partial output budget=%u shortfall=%u",budget,shortfall) {
        gty_svg_style style = used_stroke("calc(6.25% + 32px)"); uint64_t before = owner->work_left; double width; check_equal(gty_svg_stroke_width(owner,style,&width),GTY_OK); uint64_t cost = before-owner->work_left; check_greater(cost,UINT64_C(0));
        if (budget) owner->work_left = cost-shortfall; else owner->glyph_work = cost-shortfall; width = 1234.; check_equal(gty_svg_stroke_width(owner,style,&width),shortfall ? GTY_CAPACITY_EXCEEDED : GTY_OK); check_equal(width,shortfall ? 1234. : 96.); if (!shortfall) check_equal(budget ? owner->work_left : owner->glyph_work,UINT64_C(0));
    }
    }
    for (unsigned override = 0u; override < 3u; ++override) {
    it("inherits the expression view and clears it only on an explicit literal width override kind=%u",override) {
        gty_svg_style parent = used_stroke("calc(6.25% + 32px)"),local = gty_svg_initial_style(); if (override) { local.mask |= GTY_SVG_STROKE_WIDTH; local.stroke_width = override == 1u ? 64. : 0.; }
        gty_svg_style actual = gty_svg_merge_style(parent,local); check_equal(actual.stroke_math.count,override ? 0u : (unsigned)parent.stroke_math.count); check_equal(gty_svg_stroke_zero(actual),override == 2u); double width; check_equal(gty_svg_stroke_width(owner,actual,&width),GTY_OK); check_equal(width,override == 1u ? 64. : override == 2u ? 0. : 96.);
    }
    }
    for (unsigned vector = 0u; vector < 2u; ++vector) {
    it("accepts an actual computed zero width without a stroker or non-scaling stroke failure vector=%u",vector) {
        unsigned shape = node(GTY_SVG_SHAPE,UINT_MAX); check_equal(path(shape,"M10 20H90"),GTY_OK); gty_svg_style style = used_stroke("calc(12.5% - 128px)"); if (vector) style.vector_effect = GTY_SVG_VECTOR_STROKE; FT_Outline outline; check_equal(gty_svg_stroke_outline(owner,shape,style,gty_svg_identity(),&outline),GTY_OK); check_equal(outline.n_points,(short)0); gty_svg_path_view geometry; check_equal(gty_svg_stroke_geometry(owner,shape,style,gty_svg_identity(),&geometry),GTY_OK); check_equal(geometry.point_count,0u);
    }
    }
    for (unsigned zero = 0u; zero < 2u; ++zero) {
    it("uses resolved math widths in analytic stroke bounds and restores the owner viewport zero=%u",zero) {
        unsigned shape = node(GTY_SVG_SHAPE,UINT_MAX); check_equal(path(shape,"M10 20H90"),GTY_OK); owner->nodes[shape].style = used_stroke(zero ? "calc(12.5% - 128px)" : "calc(6.25% + 32px)"); gty_svg_box actual; check_equal(box(shape,true,gty_svg_identity(),gty_svg_initial_style(),&actual),GTY_OK); const gty_svg_box expected = {zero ? 10. : -38.,zero ? 20. : -28.,zero ? 90. : 138.,zero ? 20. : 68.,true}; same_box(actual,expected,.01); check_equal(owner->viewport.width,1024.); check_equal(owner->viewport.height,1024.);
    }
    }
    for (unsigned cap = 0; cap < 3u; ++cap) for (unsigned transform = 0; transform < 3u; ++transform) for (unsigned reference = 0; reference < 3u; ++reference) {
    it("computes analytic cap bounds after descendant affine transforms and independent device frames cap=%u transform=%u reference=%u",cap,transform,reference) {
        static const gty_svg_matrix transforms[] = {{1,0,0,1,0,0},{0,-1,1,0,3,-7},{2,.5,-.25,1.5,3,-7}},references[] = {{1,0,0,1,0,0},{.0125,.0075,-.0075,.0125,10,-3},{.02,.005,-.01,.03,-17,13}};
        unsigned root = node(GTY_SVG_GROUP,UINT_MAX),shape = node(GTY_SVG_SHAPE,root); check_equal(path(shape,"M10 20H90"),GTY_OK); owner->nodes[shape].matrix = transforms[transform]; owner->nodes[shape].style = stroke(cap); gty_svg_box actual; check_equal(box(root,true,references[reference],gty_svg_initial_style(),&actual),GTY_OK);
        gty_svg_matrix m = transforms[transform]; double x0 = m.xx*10.+m.xy*20.+m.dx,x1 = m.xx*90.+m.xy*20.+m.dx,y0 = m.yx*10.+m.yy*20.+m.dy,y1 = m.yx*90.+m.yy*20.+m.dy;
        double ex = 5.*(cap == 0u ? fabs(m.xy) : cap == 1u ? hypot(m.xx,m.xy) : fabs(m.xx)+fabs(m.xy)),ey = 5.*(cap == 0u ? fabs(m.yy) : cap == 1u ? hypot(m.yx,m.yy) : fabs(m.yx)+fabs(m.yy)); const gty_svg_box expected = {fmin(x0,x1)-ex,fmin(y0,y1)-ey,fmax(x0,x1)+ex,fmax(y0,y1)+ey,true}; same_box(actual,expected,.025);
    }
    }
    for (unsigned variant = 0; variant < 4u; ++variant) {
    it("ignores dashes/pathLength/paint opacity/clips/markers while retaining the full undashed stroke variant=%u",variant) {
        unsigned shape = node(GTY_SVG_SHAPE,UINT_MAX); check_equal(path(shape,"M10 20H90"),GTY_OK); gty_svg_style s = stroke(2u); const gty_svg_dash dashes[] = {{.value = 1.},{.value = 999.}}; s.dashes = dashes; s.dash_count = 2u; s.dash_offset.value = 11.; s.opacity = s.stroke_opacity = 0.; s.stroke.alpha = 0.; s.fill.kind = GTY_SVG_NONE; s.clip = 999u; s.markers[0] = 999u; if (variant) { owner->nodes[shape].has_path_length = true; owner->nodes[shape].path_length = variant == 1u ? 0. : variant == 2u ? 1e-200 : 1e200; }
        gty_svg_box actual; check_equal(box(shape,false,gty_svg_identity(),s,&actual),GTY_OK); const gty_svg_box expected = {5.,15.,95.,25.,true}; same_box(actual,expected,1e-8);
    }
    }
    for (unsigned cap = 0; cap < 3u; ++cap) for (unsigned absent = 0; absent < 2u; ++absent) {
    it("keeps raw degenerate fill geometry and includes only an existing stroke cap=%u none=%u",cap,absent) {
        unsigned shape = node(GTY_SVG_SHAPE,UINT_MAX); check_equal(path(shape,"M10 20L10 20"),GTY_OK); gty_svg_style s = stroke(cap); if (absent) s.stroke.kind = GTY_SVG_NONE; gty_svg_box actual; check_equal(box(shape,false,gty_svg_identity(),s,&actual),GTY_OK); double r = !absent && cap ? 5. : 0.; const gty_svg_box expected = {10.-r,20.-r,10.+r,20.+r,true}; same_box(actual,expected,1e-8);
    }
    }
    for (unsigned form = 0; form < 3u; ++form) {
    it("uses curve extrema instead of control bounds for quadratic/cubic stroke reference geometry form=%u",form) {
        unsigned shape = node(GTY_SVG_SHAPE,UINT_MAX); check_equal(path(shape,form == 0u ? "M0 0Q100 200 200 0" : form == 1u ? "M0 0C66.6666666666667 133.333333333333 133.333333333333 133.333333333333 200 0" : "M0 0C0 200 200 200 200 0"),GTY_OK); gty_svg_style s = stroke(1u); gty_svg_box actual; check_equal(box(shape,false,gty_svg_identity(),s,&actual),GTY_OK); check_within(actual.top,-5.,.01); check_within(actual.bottom,form == 2u ? 155. : 105.,.025); check_within(actual.left,-5.,.01); check_within(actual.right,205.,.01); check_less(actual.bottom,180.);
    }
    }
    for (unsigned join = 0; join < 5u; ++join) {
    it("retains analytic outer bounds for each admitted acute join style join=%u",join) {
        unsigned shape = node(GTY_SVG_SHAPE,UINT_MAX); check_equal(path(shape,"M20 80L50 20L80 80"),GTY_OK); gty_svg_style s = stroke(0u); s.linejoin = join; s.miter = join >= GTY_SVG_JOIN_MITER_CLIP ? 1.5 : 4.; gty_svg_box actual; check_equal(box(shape,false,gty_svg_identity(),s,&actual),GTY_OK);
        double side = 10./sqrt(5.),top = join == GTY_SVG_JOIN_MITER ? 20.-5.*sqrt(5.) : join == GTY_SVG_JOIN_ROUND ? 15. : join == GTY_SVG_JOIN_BEVEL ? 20.-5./sqrt(5.) : 12.5; const gty_svg_box expected = {20.-side,top,80.+side,80.+5./sqrt(5.),true}; same_box(actual,expected,.025);
    }
    }
    for (unsigned effect = 0; effect < 3u; ++effect) {
    it("uses source width and the existing viewport/host convention for non-scaling strokes effect=%u",effect) {
        unsigned shape = node(GTY_SVG_SHAPE,UINT_MAX); check_equal(path(shape,"M10 20H90"),GTY_OK); gty_svg_style s = stroke(0u); s.vector_effect = GTY_SVG_VECTOR_STROKE; gty_svg_matrix reference = effect == 0u ? (gty_svg_matrix){1./32.,0,0,1./128.,0,0} : effect == 1u ? (gty_svg_matrix){0.,-1./32.,1./128.,0,10,-3} : (gty_svg_matrix){1./32.,1./128.,0.,1./128.,10,-3}; gty_svg_box actual; check_equal(box(shape,false,reference,s,&actual),GTY_OK);
        double vertical = effect == 1u ? 2.5 : 10.,horizontal = effect == 2u ? 2.5 : 0.; const gty_svg_box expected = {10.-horizontal,20.-vertical,90.+horizontal,20.+vertical,true}; same_box(actual,expected,.025);
    }
    }
    for (unsigned hidden = 0; hidden < 2u; ++hidden) {
    it("traverses group/use styles while excluding definitions and marker decorations hidden=%u",hidden) {
        unsigned root = node(GTY_SVG_GROUP,UINT_MAX),use = node(GTY_SVG_USE,root),defs = node(GTY_SVG_DEFS,root),shape = node(GTY_SVG_SHAPE,defs),decoration = node(GTY_SVG_MARKER,root),unused = node(GTY_SVG_SHAPE,decoration); check_equal(path(shape,"M10 20H90"),GTY_OK); check_equal(path(unused,"M-1000 -1000H1000V1000Z"),GTY_OK); owner->nodes[shape].style = stroke(2u); owner->nodes[shape].style.markers[0] = decoration; owner->nodes[shape].style.mask |= GTY_SVG_MARKER_START; owner->nodes[use].reference = shape; owner->nodes[use].frame.x = 7.; owner->nodes[use].frame.y = -11.; if (hidden) { owner->nodes[use].style.opacity = 0.; owner->nodes[use].style.clip = 999u; }
        gty_svg_box actual; check_equal(box(root,true,gty_svg_identity(),gty_svg_initial_style(),&actual),GTY_OK); const gty_svg_box expected = {12.,4.,102.,14.,true}; same_box(actual,expected,1e-8);
    }
    }
    for (unsigned symbol = 0; symbol < 2u; ++symbol) for (unsigned failure = 0; failure < 2u; ++failure) {
    it("resolves viewport/symbol use extents and percentage stroke widths and restores viewport on every exit symbol=%u failure=%u",symbol,failure) {
        unsigned root = node(GTY_SVG_GROUP,UINT_MAX),use = UINT_MAX,container;
        if (symbol) { use = node(GTY_SVG_USE,root); unsigned defs = node(GTY_SVG_DEFS,root); container = node(GTY_SVG_SYMBOL,defs); owner->nodes[use].reference = container; owner->nodes[use].frame = (gty_svg_frame){.x = 7.,.y = -11.,.viewport = {.width = 200.,.height = 100.},.specified = 12u}; }
        else container = node(GTY_SVG_VIEWPORT,root);
        owner->nodes[container].frame = (gty_svg_frame){.x = symbol ? 0. : 7.,.y = symbol ? 0. : -11.,.viewport = {.width = symbol ? 20. : 200.,.height = symbol ? 10. : 100.,.box = {10.,20.,100.,50.},.has_box = true}};
        unsigned shape = node(GTY_SVG_SHAPE,container); check_equal(path(shape,"M10 20H90"),GTY_OK); owner->nodes[shape].style = stroke(2u); owner->nodes[shape].style.stroke_width = failure ? 1e300 : .1; owner->nodes[shape].style.stroke_percent = true;
        gty_svg_viewport saved = owner->viewport; gty_svg_box actual,original; memset(&actual,0x5a,sizeof(actual)); memcpy(&original,&actual,sizeof(actual)); check_equal(box(root,true,gty_svg_identity(),gty_svg_initial_style(),&actual),failure ? GTY_CAPACITY_EXCEEDED : GTY_OK); check_equal(&owner->viewport,&saved,sizeof(saved));
        if (failure) check_equal(&actual,&original,sizeof(actual)); else { double r = hypot(100.,50.)/sqrt(2.)*.1; const gty_svg_box expected = {7.-r,-11.-r,167.+r,-11.+r,true}; same_box(actual,expected,.001); }
    }
    }
    for (unsigned kind = 0; kind <= GTY_SVG_BOX_NONE; ++kind) for (unsigned clipping = 0; clipping < 2u; ++clipping) {
    it("resolves SVG origin/clip aliases independently and retains active viewBox coordinates kind=%u clipping=%u",kind,clipping) {
        unsigned shape = node(GTY_SVG_SHAPE,UINT_MAX); check_equal(path(shape,"M10 20H90"),GTY_OK); gty_svg_style s = stroke(2u); owner->viewport = (gty_svg_viewport){.width = 400.,.height = 200.,.box = {-10.,-20.,100.,50.},.has_box = true}; unsigned visits = 0u; gty_svg_box actual,original; memset(&actual,0x5a,sizeof(actual)); memcpy(&original,&actual,sizeof(actual)); gty_status expected_status = kind == GTY_SVG_BOX_NONE && !clipping ? GTY_INVALID_DATA : GTY_OK; check_equal(gty_svg_mask_box(owner,kind,clipping != 0u,shape,false,gty_svg_identity(),s,&visits,&actual),expected_status);
        if (expected_status != GTY_OK) check_equal(&actual,&original,sizeof(actual)); else if (kind == GTY_SVG_BOX_NONE) check_false(actual.present); else if (kind == GTY_SVG_BOX_VIEW) { const gty_svg_box expected = {-10.,-20.,90.,30.,true}; same_box(actual,expected,0.); } else { bool extended = kind == GTY_SVG_BOX_STROKE || (clipping && kind == GTY_SVG_BOX_BORDER); const gty_svg_box expected = {extended ? 5. : 10.,extended ? 15. : 20.,extended ? 95. : 90.,extended ? 25. : 20.,true}; same_box(actual,expected,1e-8); }
    }
    }
    for (unsigned effect = 0; effect < 2u; ++effect) for (unsigned cap = 0; cap < 3u; ++cap) {
    it("preserves source arrays and existing rounded paint output across double-geometry queries effect=%u cap=%u",effect,cap) {
        unsigned shape = node(GTY_SVG_SHAPE,UINT_MAX); check_equal(path(shape,"M10 20Q30 100 90 20"),GTY_OK); gty_svg_style s = stroke(cap); if (effect) s.vector_effect = GTY_SVG_VECTOR_STROKE; const gty_svg_matrix reference = {.02,.005,-.01,.03,-17,13}; uint64_t source = hash(owner->points,(size_t)owner->point_count*sizeof(*owner->points)); FT_Outline paint; check_equal(gty_svg_stroke_outline(owner,shape,s,reference,&paint),GTY_OK); uint64_t original = outline_hash(&paint); gty_svg_path_view geometry; check_equal(gty_svg_stroke_geometry(owner,shape,s,reference,&geometry),GTY_OK); check_greater(geometry.point_count,0u); check_true(geometry.points == owner->stroke_points); check_equal(hash(owner->points,(size_t)owner->point_count*sizeof(*owner->points)),source); check_equal(gty_svg_stroke_outline(owner,shape,s,reference,&paint),GTY_OK); check_equal(outline_hash(&paint),original);
    }
    }
    for (unsigned budget = 0; budget < 2u; ++budget) {
    it("admits exact measured stroke-box work and fails one less without committing a box budget=%u",budget) {
        unsigned shape = node(GTY_SVG_SHAPE,UINT_MAX); check_equal(path(shape,"M10 20Q30 100 90 20"),GTY_OK); gty_svg_style s = stroke(1u); uint64_t used = 0u;
        for (unsigned run = 0; run < 3u; ++run) { owner->glyph_work = owner->work_left = UINT64_MAX; if (run) { if (budget) owner->work_left = used-(run == 2u ? 1u : 0u); else owner->glyph_work = used-(run == 2u ? 1u : 0u); } uint64_t before = budget ? owner->work_left : owner->glyph_work; gty_svg_box actual,original; memset(&actual,0x5a,sizeof(actual)); memcpy(&original,&actual,sizeof(actual)); check_equal(box(shape,false,gty_svg_identity(),s,&actual),run == 2u ? GTY_CAPACITY_EXCEEDED : GTY_OK); if (!run) used = before-(budget ? owner->work_left : owner->glyph_work); else if (run == 1u) check_equal(budget ? owner->work_left : owner->glyph_work,UINT64_C(0)); else check_equal(&actual,&original,sizeof(actual)); }
    }
    }
    for (unsigned kind = 0; kind < 4u; ++kind) {
    it("fails invalid viewport/visit/work/inverse admission without changing outputs kind=%u",kind) {
        unsigned shape = node(GTY_SVG_SHAPE,UINT_MAX); check_equal(path(shape,"M10 20H90"),GTY_OK); gty_svg_style s = stroke(2u); unsigned visits = kind == 1u ? GTY_SVG_NODES : 0u; gty_svg_matrix reference = gty_svg_identity(); if (kind == 0u) owner->viewport.width = NAN; if (kind == 2u) owner->glyph_work = 0u; if (kind == 3u) reference.xx = 0.; gty_svg_box actual,original; memset(&actual,0x5a,sizeof(actual)); memcpy(&original,&actual,sizeof(actual)); check_equal(gty_svg_mask_box(owner,kind == 0u ? GTY_SVG_BOX_VIEW : GTY_SVG_BOX_STROKE,true,shape,false,reference,s,&visits,&actual),kind == 3u ? GTY_INVALID_DATA : GTY_CAPACITY_EXCEEDED); check_equal(&actual,&original,sizeof(actual));
    }
    }
}
