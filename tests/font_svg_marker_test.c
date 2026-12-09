#include "../src/font/svg_private.h"
#include <tinytest.h>
#include <stdlib.h>
#include <math.h>
static double angle(svg_direction d) { return atan2(d.y,d.x); }

suite("SVG marker semantic geometry") {
    static svg_font *owner;
    before_each() { owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = cleartty_heap_allocator(); }
    after_each() { free(owner); owner = NULL; }
    it("keeps semantic endpoints instead of internal arc approximation vertices") {
        svg_node *n = &owner->nodes[0];
        check_equal(svg_path(owner,n,vstr_from_cstr("M0 0A64 64 0 0 1 64 64L128 64")),CLEARTTY_OK);
        check_greater(n->points,6u); check_equal(svg_compile_vertices(owner,n),CLEARTTY_OK); check_equal(n->vertices,3u);
        const svg_vertex *v = owner->vertices+n->vertex_start;
        check_equal(v[0].roles,(unsigned)SVG_MARK_START); check_equal(v[1].roles,(unsigned)SVG_MARK_MID); check_equal(v[2].roles,(unsigned)SVG_MARK_END);
        check_within(angle(v[0].outgoing),0.,1e-12); check_within(angle(v[1].incoming),acos(-1.)/2.,1e-12); check_within(angle(v[1].outgoing),0.,1e-12);
        check_equal(v[1].x,64.); check_equal(v[1].y,64.); check_equal(v[2].x,128.);
    }
    it("uses higher order endpoint tangents when Bezier controls coincide") {
        svg_node *n = &owner->nodes[0];
        check_equal(svg_path(owner,n,vstr_from_cstr("M0 0C0 0 64 0 64 64Q64 64 128 128")),CLEARTTY_OK);
        check_equal(svg_compile_vertices(owner,n),CLEARTTY_OK); check_equal(n->vertices,3u);
        const svg_vertex *v = owner->vertices+n->vertex_start;
        check_within(angle(v[0].outgoing),0.,1e-12); check_within(angle(v[1].incoming),acos(-1.)/2.,1e-12); check_within(angle(v[1].outgoing),acos(-1.)/4.,1e-12); check_within(angle(v[2].incoming),acos(-1.)/4.,1e-12);
    }
    it("orients the two ends of a zero segment from their distinct neighboring segments") {
        svg_node *n = &owner->nodes[0];
        check_equal(svg_path(owner,n,vstr_from_cstr("M0 0H64L64 0V64")),CLEARTTY_OK); check_equal(svg_compile_vertices(owner,n),CLEARTTY_OK); check_equal(n->vertices,4u);
        const svg_vertex *v = owner->vertices+n->vertex_start;
        check_within(angle(v[1].incoming),0.,1e-12); check_within(angle(v[1].outgoing),0.,1e-12);
        check_within(angle(v[2].incoming),acos(-1.)/2.,1e-12); check_within(angle(v[2].outgoing),acos(-1.)/2.,1e-12);
    }
    it("resolves leading and trailing zero segments within their own subpath") {
        svg_node *n = &owner->nodes[0];
        check_equal(svg_path(owner,n,vstr_from_cstr("M0 0L0 0V64L0 64M128 0H192")),CLEARTTY_OK); check_equal(svg_compile_vertices(owner,n),CLEARTTY_OK); check_equal(n->vertices,6u);
        const svg_vertex *v = owner->vertices+n->vertex_start;
        for (unsigned i = 0; i < 4u; ++i) { check_within(angle(v[i].incoming),acos(-1.)/2.,1e-12); check_within(angle(v[i].outgoing),acos(-1.)/2.,1e-12); }
        check_equal(v[4].roles,(unsigned)SVG_MARK_MID); check_equal(v[5].roles,(unsigned)SVG_MARK_END); check_within(angle(v[4].outgoing),0.,1e-12);
    }
    it("retains a closed seam's incoming direction and distinct final authored vertex") {
        svg_node *n = &owner->nodes[0];
        check_equal(svg_path(owner,n,vstr_from_cstr("M0 0H64V64Z")),CLEARTTY_OK); check_equal(svg_compile_vertices(owner,n),CLEARTTY_OK); check_equal(n->vertices,4u);
        const svg_vertex *v = owner->vertices+n->vertex_start;
        check_equal(v[0].roles,(unsigned)SVG_MARK_START); check_equal(v[2].roles,(unsigned)SVG_MARK_MID); check_equal(v[3].roles,(unsigned)SVG_MARK_END); check_equal(v[0].x,v[3].x); check_equal(v[0].y,v[3].y);
        check_within(angle(v[0].incoming),-3.*acos(-1.)/4.,1e-12); check_within(angle(v[2].outgoing),-3.*acos(-1.)/4.,1e-12);
    }
    it("keeps a zero closing segment distinct from an explicit return line") {
        svg_node *n = &owner->nodes[0];
        check_equal(svg_path(owner,n,vstr_from_cstr("M0 0H64L0 0Z")),CLEARTTY_OK); check_equal(svg_compile_vertices(owner,n),CLEARTTY_OK); check_equal(n->vertices,4u);
        const svg_vertex *v = owner->vertices+n->vertex_start;
        check_equal(v[2].roles,(unsigned)SVG_MARK_MID); check_within(angle(v[2].outgoing),acos(-1.),1e-12); check_within(angle(v[0].incoming),0.,1e-12);
    }
    it("preserves moveto-only and wholly zero subpaths with the specified positive-x direction") {
        svg_node *n = &owner->nodes[0];
        check_equal(svg_path(owner,n,vstr_from_cstr("M10 20M30 40L30 40Z")),CLEARTTY_OK); check_equal(svg_compile_vertices(owner,n),CLEARTTY_OK); check_equal(n->vertices,4u);
        const svg_vertex *v = owner->vertices+n->vertex_start;
        check_equal(v[0].roles,(unsigned)SVG_MARK_START); check_equal(v[0].x,10.); check_equal(v[0].y,20.);
        for (unsigned i = 0; i < 4u; ++i) { check_equal(v[i].incoming.x,1.); check_equal(v[i].incoming.y,0.); check_equal(v[i].outgoing.x,1.); check_equal(v[i].outgoing.y,0.); }
    }
    it("does not create an authored vertex for an omitted same-endpoint arc") {
        svg_node *n = &owner->nodes[0];
        check_equal(svg_path(owner,n,vstr_from_cstr("M0 0A64 64 0 0 1 0 0H64")),CLEARTTY_OK); check_equal(svg_compile_vertices(owner,n),CLEARTTY_OK); check_equal(n->vertices,2u);
    }
    it("assigns start/end only to the whole path and retains both closed seam occurrences") {
        svg_node *n = &owner->nodes[0];
        check_equal(svg_path(owner,n,vstr_from_cstr("M0 0H64Z M128 0H192Z")),CLEARTTY_OK); check_equal(svg_compile_vertices(owner,n),CLEARTTY_OK); check_equal(n->vertices,6u);
        for (unsigned i = 0; i < 6u; ++i) check_equal(owner->vertices[i].roles,(unsigned)(i == 0u ? SVG_MARK_START : i == 5u ? SVG_MARK_END : SVG_MARK_MID));
        check_equal(owner->vertices[0].x,owner->vertices[2].x); check_equal(owner->vertices[3].x,owner->vertices[5].x);
    }
    it("admits all source points plus one closing record per contour") {
        svg_node *n = &owner->nodes[0]; n->points = SVG_POINTS; n->contours = SVG_CONTOURS;
        for (unsigned i = 0; i < SVG_POINTS; ++i) owner->points[i] = (svg_point){(double)i,0.,FT_CURVE_TAG_ON,true,false};
        for (unsigned c = 0; c < SVG_CONTOURS; ++c) { owner->closed[c] = true; owner->contours[c] = (unsigned short)(SVG_POINTS-SVG_CONTOURS+c); }
        check_equal(svg_compile_vertices(owner,n),CLEARTTY_OK); check_equal(owner->vertex_count,(unsigned)SVG_VERTICES); check_equal(n->vertices,(unsigned)SVG_VERTICES);
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("admits the fixed vertex record boundary and fails before the next record excess=%u",excess) {
        svg_node *n = &owner->nodes[0]; owner->vertex_count = SVG_VERTICES-1u+excess;
        check_equal(svg_path(owner,n,vstr_from_cstr("M0 0")),CLEARTTY_OK);
        check_equal(svg_compile_vertices(owner,n),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK);
        check_equal(owner->vertex_count,(unsigned)SVG_VERTICES);
    }
    }
}
