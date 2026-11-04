#include "../src/font/svg_private.h"
#include <tinytest.h>
#include <stdlib.h>
#include <math.h>
static double angle(gty_svg_direction d) { return atan2(d.y,d.x); }

suite("SVG marker semantic geometry") {
    static gty_svg_font *owner;
    before_each() { owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = gty_heap_allocator(); }
    after_each() { free(owner); owner = NULL; }
    it("keeps semantic endpoints instead of internal arc approximation vertices") {
        gty_svg_node *n = &owner->nodes[0];
        check_equal(gty_svg_path(owner,n,vstr_from_cstr("M0 0A64 64 0 0 1 64 64L128 64")),GTY_OK);
        check_greater(n->points,6u); check_equal(gty_svg_compile_vertices(owner,n),GTY_OK); check_equal(n->vertices,3u);
        const gty_svg_vertex *v = owner->vertices+n->vertex_start;
        check_equal(v[0].roles,(unsigned)GTY_SVG_MARK_START); check_equal(v[1].roles,(unsigned)GTY_SVG_MARK_MID); check_equal(v[2].roles,(unsigned)GTY_SVG_MARK_END);
        check_within(angle(v[0].outgoing),0.,1e-12); check_within(angle(v[1].incoming),acos(-1.)/2.,1e-12); check_within(angle(v[1].outgoing),0.,1e-12);
        check_equal(v[1].x,64.); check_equal(v[1].y,64.); check_equal(v[2].x,128.);
    }
    it("uses higher order endpoint tangents when Bezier controls coincide") {
        gty_svg_node *n = &owner->nodes[0];
        check_equal(gty_svg_path(owner,n,vstr_from_cstr("M0 0C0 0 64 0 64 64Q64 64 128 128")),GTY_OK);
        check_equal(gty_svg_compile_vertices(owner,n),GTY_OK); check_equal(n->vertices,3u);
        const gty_svg_vertex *v = owner->vertices+n->vertex_start;
        check_within(angle(v[0].outgoing),0.,1e-12); check_within(angle(v[1].incoming),acos(-1.)/2.,1e-12); check_within(angle(v[1].outgoing),acos(-1.)/4.,1e-12); check_within(angle(v[2].incoming),acos(-1.)/4.,1e-12);
    }
    it("orients the two ends of a zero segment from their distinct neighboring segments") {
        gty_svg_node *n = &owner->nodes[0];
        check_equal(gty_svg_path(owner,n,vstr_from_cstr("M0 0H64L64 0V64")),GTY_OK); check_equal(gty_svg_compile_vertices(owner,n),GTY_OK); check_equal(n->vertices,4u);
        const gty_svg_vertex *v = owner->vertices+n->vertex_start;
        check_within(angle(v[1].incoming),0.,1e-12); check_within(angle(v[1].outgoing),0.,1e-12);
        check_within(angle(v[2].incoming),acos(-1.)/2.,1e-12); check_within(angle(v[2].outgoing),acos(-1.)/2.,1e-12);
    }
    it("resolves leading and trailing zero segments within their own subpath") {
        gty_svg_node *n = &owner->nodes[0];
        check_equal(gty_svg_path(owner,n,vstr_from_cstr("M0 0L0 0V64L0 64M128 0H192")),GTY_OK); check_equal(gty_svg_compile_vertices(owner,n),GTY_OK); check_equal(n->vertices,6u);
        const gty_svg_vertex *v = owner->vertices+n->vertex_start;
        for (unsigned i = 0; i < 4u; ++i) { check_within(angle(v[i].incoming),acos(-1.)/2.,1e-12); check_within(angle(v[i].outgoing),acos(-1.)/2.,1e-12); }
        check_equal(v[4].roles,(unsigned)GTY_SVG_MARK_MID); check_equal(v[5].roles,(unsigned)GTY_SVG_MARK_END); check_within(angle(v[4].outgoing),0.,1e-12);
    }
    it("retains a closed seam's incoming direction and distinct final authored vertex") {
        gty_svg_node *n = &owner->nodes[0];
        check_equal(gty_svg_path(owner,n,vstr_from_cstr("M0 0H64V64Z")),GTY_OK); check_equal(gty_svg_compile_vertices(owner,n),GTY_OK); check_equal(n->vertices,4u);
        const gty_svg_vertex *v = owner->vertices+n->vertex_start;
        check_equal(v[0].roles,(unsigned)GTY_SVG_MARK_START); check_equal(v[2].roles,(unsigned)GTY_SVG_MARK_MID); check_equal(v[3].roles,(unsigned)GTY_SVG_MARK_END); check_equal(v[0].x,v[3].x); check_equal(v[0].y,v[3].y);
        check_within(angle(v[0].incoming),-3.*acos(-1.)/4.,1e-12); check_within(angle(v[2].outgoing),-3.*acos(-1.)/4.,1e-12);
    }
    it("keeps a zero closing segment distinct from an explicit return line") {
        gty_svg_node *n = &owner->nodes[0];
        check_equal(gty_svg_path(owner,n,vstr_from_cstr("M0 0H64L0 0Z")),GTY_OK); check_equal(gty_svg_compile_vertices(owner,n),GTY_OK); check_equal(n->vertices,4u);
        const gty_svg_vertex *v = owner->vertices+n->vertex_start;
        check_equal(v[2].roles,(unsigned)GTY_SVG_MARK_MID); check_within(angle(v[2].outgoing),acos(-1.),1e-12); check_within(angle(v[0].incoming),0.,1e-12);
    }
    it("preserves moveto-only and wholly zero subpaths with the specified positive-x direction") {
        gty_svg_node *n = &owner->nodes[0];
        check_equal(gty_svg_path(owner,n,vstr_from_cstr("M10 20M30 40L30 40Z")),GTY_OK); check_equal(gty_svg_compile_vertices(owner,n),GTY_OK); check_equal(n->vertices,4u);
        const gty_svg_vertex *v = owner->vertices+n->vertex_start;
        check_equal(v[0].roles,(unsigned)GTY_SVG_MARK_START); check_equal(v[0].x,10.); check_equal(v[0].y,20.);
        for (unsigned i = 0; i < 4u; ++i) { check_equal(v[i].incoming.x,1.); check_equal(v[i].incoming.y,0.); check_equal(v[i].outgoing.x,1.); check_equal(v[i].outgoing.y,0.); }
    }
    it("does not create an authored vertex for an omitted same-endpoint arc") {
        gty_svg_node *n = &owner->nodes[0];
        check_equal(gty_svg_path(owner,n,vstr_from_cstr("M0 0A64 64 0 0 1 0 0H64")),GTY_OK); check_equal(gty_svg_compile_vertices(owner,n),GTY_OK); check_equal(n->vertices,2u);
    }
    it("assigns start/end only to the whole path and retains both closed seam occurrences") {
        gty_svg_node *n = &owner->nodes[0];
        check_equal(gty_svg_path(owner,n,vstr_from_cstr("M0 0H64Z M128 0H192Z")),GTY_OK); check_equal(gty_svg_compile_vertices(owner,n),GTY_OK); check_equal(n->vertices,6u);
        for (unsigned i = 0; i < 6u; ++i) check_equal(owner->vertices[i].roles,(unsigned)(i == 0u ? GTY_SVG_MARK_START : i == 5u ? GTY_SVG_MARK_END : GTY_SVG_MARK_MID));
        check_equal(owner->vertices[0].x,owner->vertices[2].x); check_equal(owner->vertices[3].x,owner->vertices[5].x);
    }
    it("admits all source points plus one closing record per contour") {
        gty_svg_node *n = &owner->nodes[0]; n->points = GTY_SVG_POINTS; n->contours = GTY_SVG_CONTOURS;
        for (unsigned i = 0; i < GTY_SVG_POINTS; ++i) owner->points[i] = (gty_svg_point){(double)i,0.,FT_CURVE_TAG_ON,true,false};
        for (unsigned c = 0; c < GTY_SVG_CONTOURS; ++c) { owner->closed[c] = true; owner->contours[c] = (unsigned short)(GTY_SVG_POINTS-GTY_SVG_CONTOURS+c); }
        check_equal(gty_svg_compile_vertices(owner,n),GTY_OK); check_equal(owner->vertex_count,(unsigned)GTY_SVG_VERTICES); check_equal(n->vertices,(unsigned)GTY_SVG_VERTICES);
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("admits the fixed vertex record boundary and fails before the next record excess=%u",excess) {
        gty_svg_node *n = &owner->nodes[0]; owner->vertex_count = GTY_SVG_VERTICES-1u+excess;
        check_equal(gty_svg_path(owner,n,vstr_from_cstr("M0 0")),GTY_OK);
        check_equal(gty_svg_compile_vertices(owner,n),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK);
        check_equal(owner->vertex_count,(unsigned)GTY_SVG_VERTICES);
    }
    }
}
