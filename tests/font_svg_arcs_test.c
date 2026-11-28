#include "../src/font/svg_arcs.h"
#include "svg_arcs_fixture.h"
#include <cleartty/font.h>
#include <cleartty/terminal.h>
#include <tinytest.h>
#include <math.h>
#include <float.h>
#include <string.h>
#include <stdlib.h>
#include <core/fmt.h>
#include FT_OUTLINE_H
#include FT_STROKER_H

/* Independent analytic circles, in radius units: these values do not come from
 * the radical-axis solver under test. A reflected/reversed input must describe
 * exactly the same region in its transformed coordinates. */
static gty_svg_direction map(gty_svg_direction p,unsigned rotation,bool reflect) {
    static const double cosine[] = {1.,0.,.6},sine[] = {0.,1.,.8};
    if (reflect) p.y = -p.y;
    return (gty_svg_direction){cosine[rotation]*p.x-sine[rotation]*p.y,sine[rotation]*p.x+cosine[rotation]*p.y};
}
static gty_svg_direction negate(gty_svg_direction p) { return (gty_svg_direction){-p.x,-p.y}; }
static double product(gty_svg_direction a,gty_svg_direction b) { return a.x*b.x+a.y*b.y; }
static gty_svg_direction rotate(gty_svg_direction p,double angle) { double c = cos(angle),s = sin(angle); return (gty_svg_direction){c*p.x-s*p.y,s*p.x+c*p.y}; }
static double outline_area(const FT_Outline *outline,unsigned begin) {
    double area = 0.; unsigned end = (unsigned)outline->n_points;
    for (unsigned i = begin,j = end-1u; i < end; j = i++) area += (double)outline->points[j].x*(double)outline->points[i].y-(double)outline->points[i].x*(double)outline->points[j].y;
    return .5*area;
}
static gty_status append_outline(FT_Outline *to,const FT_Outline *from) {
    unsigned base = to->n_points;
    if ((unsigned)from->n_points > GTY_SVG_POINTS-base || (unsigned)from->n_contours > GTY_SVG_CONTOURS-(unsigned)to->n_contours) return GTY_CAPACITY_EXCEEDED;
    memcpy(to->points+base,from->points,(size_t)from->n_points*sizeof(*from->points)); memcpy(to->tags+base,from->tags,from->n_points);
    for (unsigned i = 0; i < (unsigned)from->n_contours; ++i) to->contours[to->n_contours++] = (unsigned short)(base+from->contours[i]);
    to->n_points += from->n_points; return GTY_OK;
}
static gty_status replace_path(gty_svg_font *owner,vstr path) {
    owner->nodes[0] = (gty_svg_node){0}; owner->point_count = owner->contour_count = 0u; return gty_svg_path(owner,owner->nodes,path);
}
static void reference_vertex(FT_Outline *outline,gty_svg_matrix matrix,gty_svg_direction p) {
    double x = 256.+128.*p.x,y = -512.+128.*p.y;
    outline->points[outline->n_points] = (FT_Vector){(FT_Pos)llround(64.*(matrix.xx*x+matrix.xy*y+matrix.dx)),(FT_Pos)llround(-64.*(matrix.yx*x+matrix.yy*y+matrix.dy))}; outline->tags[outline->n_points++] = FT_CURVE_TAG_ON;
}
static double circle_integral(double radius,double x) { return .5*(x*sqrt(radius*radius-x*x)+radius*radius*asin(x/radius)); }
static double ellipse_perimeter(double rx,double ry) {
    double sum = 0.,step = .5*acos(-1.)/512.;
    for (unsigned i = 0; i <= 512u; ++i) { double angle = step*i,value = hypot(rx*sin(angle),ry*cos(angle)); sum += (i == 0u || i == 512u ? 1. : i&1u ? 4. : 2.)*value; }
    return 4.*step*sum/3.;
}
static gty_status arcs_font_create(hb_blob_t *blob,gty_font **out) {
    unsigned length; const char *bytes = hb_blob_get_data(blob,&length); const gty_font_options options = {16u,128u,128u,8u,true}; return gty_font_create(gty_heap_allocator(), vstr_from_buf(bytes,length),&options,out);
}
static unsigned arcs_planes(const gty_cell_text *cell,const gty_paint_instruction *ops) {
    if ((cell->flags&GTY_CELL_PAINT_GRAPH) == GTY_CELL_PAINT_GRAPH) return ops[cell->padding[0]+((unsigned)cell->padding[1]<<8u)].b;
    return cell->flags&GTY_CELL_LAYERED_COLOR ? (cell->flags&GTY_CELL_LAYER_COUNT_MASK)+1u : 1u;
}
suite("SVG arcs private geometry") {
    for (unsigned degree = 1u; degree <= 3u; ++degree) for (unsigned start = 0; start < 2u; ++start) for (unsigned rotation = 0; rotation < 3u; ++rotation) for (unsigned reflection = 0; reflection < 2u; ++reflection) for (unsigned scale = 0; scale < 3u; ++scale) {
    it("uses analytic endpoint derivatives degree=%u start=%u rotation=%u reflection=%u scale=%u",degree,start,rotation,reflection,scale) {
        static const gty_svg_point control[3][4] = {{{.x = 0., .y = 0.},{.x = 2., .y = 1.}},{{.x = 0., .y = 0.},{.x = 1., .y = 0.},{.x = 1., .y = 1.}},{{.x = 0., .y = 0.},{.x = 1., .y = 0.},{.x = 1., .y = 1.},{.x = 2., .y = 1.}}};
        static const double scales[] = {.25,1.,4.}; double size = scales[scale]; gty_svg_point p[4];
        for (unsigned i = 0; i <= degree; ++i) { gty_svg_direction d = {control[degree-1u][i].x*size,control[degree-1u][i].y*size}; d = map(d,rotation,reflection != 0u); p[i] = (gty_svg_point){.x = d.x+8., .y = d.y-16.}; }
        gty_svg_arcs_end result; check_equal(gty_svg_arcs_endpoint(p,degree,start != 0u,&result),GTY_OK); check_true(result.present);
        gty_svg_direction expected = degree == 1u ? (gty_svg_direction){2./sqrt(5.),1./sqrt(5.)} : degree == 2u && !start ? (gty_svg_direction){0.,1.} : (gty_svg_direction){1.,0.}; expected = map(expected,rotation,reflection != 0u);
        double curvature = degree == 1u ? 0. : degree == 2u ? .5 : start ? 2./3. : -2./3.; curvature *= (reflection ? -1. : 1.)/size;
        check_within(result.tangent.x,expected.x,2e-13); check_within(result.tangent.y,expected.y,2e-13); check_within(result.curvature,curvature,2e-12);
    }
    }
    for (unsigned start = 0; start < 2u; ++start) for (unsigned kind = 0; kind < 4u; ++kind) {
    it("distinguishes absent curves, collinear derivative limits and undefined curvature start=%u kind=%u",start,kind) {
        gty_svg_point p[4] = {{.x = 0., .y = 0.},{.x = 0., .y = 0.},{.x = 0., .y = 0.},{.x = 0., .y = 0.}};
        if (kind) { p[2].x = 2.; p[3].x = 4.; if (kind == 2u) p[3].y = 2.; if (kind == 3u) { p[1].x = 2.; p[2].x = 4.; p[3].x = 4.; } }
        if (!start) for (unsigned i = 0; i < 2u; ++i) { gty_svg_point swap = p[i]; p[i] = p[3u-i]; p[3u-i] = swap; }
        gty_svg_arcs_end result = {{.25,.75},12.,true},saved = result;
        check_equal(gty_svg_arcs_endpoint(p,3u,start != 0u,&result),kind == 2u ? GTY_INVALID_DATA : GTY_OK);
        if (kind == 2u) check_equal(&result,&saved,sizeof(result));
        else { check_equal(result.present,kind != 0u); check_equal(result.curvature,0.); if (kind) { check_equal(result.tangent.x,start ? 1. : -1.); check_equal(result.tangent.y,0.); } }
    }
    }
    for (unsigned shape = 0; shape < 7u; ++shape) for (unsigned rotation = 0; rotation < 3u; ++rotation) for (unsigned reflection = 0; reflection < 2u; ++reflection) for (unsigned reverse = 0; reverse < 2u; ++reverse) for (unsigned size = 0; size < 3u; ++size) for (unsigned clipped = 0; clipped < 2u; ++clipped) {
    it("matches analytic circle/line tangencies and arc-distance planes shape=%u rotation=%u reflection=%u reverse=%u size=%u clipped=%u",shape,rotation,reflection,reverse,size,clipped) {
        static const double radii[] = {.125,1.,8.}; double radius = radii[size],limit = clipped ? 1. : 4.,r2 = sqrt(2.);
        gty_svg_direction tip = {0},u = {1.,0.},v = {0.,1.},normal = {1./r2,-1./r2}; double k[2] = {0},outer[2] = {0},plane = 1.; bool expected_clip = clipped != 0u;
        if (shape == 0u) { k[0] = k[1] = .5; outer[0] = 1./3.; outer[1] = -1./3.; tip = (gty_svg_direction){sqrt(3.5)-1.,1.-sqrt(3.5)}; }
        else if (shape == 1u) { k[0] = k[1] = -.5; outer[0] = 1.-r2; outer[1] = r2-1.; tip = (gty_svg_direction){1.+1./r2,-1.-1./r2}; }
        else if (shape == 2u) { k[0] = -1./3.; outer[0] = -.5; tip = (gty_svg_direction){1.,-3.+sqrt(3.)}; }
        else if (shape == 3u) { k[0] = -.5; outer[0] = -1.; tip = (gty_svg_direction){1.,-2.}; }
        else if (shape == 4u) { k[0] = -.4; outer[0] = -1./3.; v = (gty_svg_direction){-.5,sqrt(3.)*.5}; normal = (gty_svg_direction){sqrt(3.)*.5,-.5}; tip = (gty_svg_direction){1.5*sqrt(3.),-2.5}; }
        else if (shape == 5u) {
            k[0] = 1./9.; k[1] = -.5; v = (gty_svg_direction){-.5,sqrt(3.)*.5}; normal = (gty_svg_direction){sqrt(3.)*.5,-.5};
            tip = (gty_svg_direction){27.*sqrt(3.)/14.,-5./14.}; outer[0] = 1./9.; outer[1] = .5;
        } else { tip = (gty_svg_direction){1.,-1.}; }
        /* The asymmetric cases' miter arc has R=|tip|^2/(2*normal_offset).
         * Its tangent plane at unit arc length is obtained directly on that
         * circle, independent of the side intersection solver. */
        if (shape >= 2u && shape <= 5u) {
            double signed_radius = (tip.x*tip.x+tip.y*tip.y)/(2.*(normal.x*tip.y-normal.y*tip.x)),angle = 1./signed_radius;
            plane = signed_radius*sin(angle); normal = rotate(normal,angle);
        }
        double sign = reflection ? -1. : 1.; gty_svg_arcs_end in = {map(u,rotation,reflection != 0u),sign*k[0]/radius,true},out = {map(v,rotation,reflection != 0u),sign*k[1]/radius,true};
        if (reverse) { gty_svg_arcs_end swap = in; in = out; out = swap; in.tangent = negate(in.tangent); out.tangent = negate(out.tangent); in.curvature = -in.curvature; out.curvature = -out.curvature; }
        gty_svg_arcs_plan result; check_equal(gty_svg_arcs_make(in,out,radius,limit,1e-9,&result),GTY_OK); check_false(result.empty); check_equal(result.clipped,expected_clip); check_equal(result.turn,(reflection == reverse) ? 1 : -1);
        tip = map(tip,rotation,reflection != 0u);
        for (unsigned i = 0; i < 2u; ++i) {
            unsigned original = reverse ? 1u-i : i; gty_svg_direction start = original ? (gty_svg_direction){v.y,-v.x} : (gty_svg_direction){u.y,-u.x}; start = map(start,rotation,reflection != 0u); double curvature = sign*outer[original];
            check_within(result.sides[i].start.x,start.x,1e-12); check_within(result.sides[i].start.y,start.y,1e-12); check_within(result.sides[i].curvature,curvature,1e-10);
            if (shape == 6u && clipped) { gty_svg_direction end = original ? (gty_svg_direction){1.,1.-r2} : (gty_svg_direction){r2-1.,-1.}; end = map(end,rotation,reflection != 0u); check_within(result.sides[i].end.x,end.x,1e-10); check_within(result.sides[i].end.y,end.y,1e-10); }
            else { check_within(result.sides[i].end.x,tip.x,1e-9); check_within(result.sides[i].end.y,tip.y,1e-9); }
            if (curvature != 0.) {
                check_true(result.sides[i].sweep*curvature >= 0.); check_less_equal(fabs(result.sides[i].sweep),2.*acos(-1.));
                gty_svg_direction tangent = result.sides[i].tangent; double angle = result.sides[i].sweep,along = sin(angle)/curvature,across = 2.*pow(sin(angle*.5),2.)/curvature;
                check_within(start.x+tangent.x*along-tangent.y*across,result.sides[i].end.x,1e-9); check_within(start.y+tangent.y*along+tangent.x*across,result.sides[i].end.y,1e-9);
            } else check_equal(result.sides[i].sweep,0.);
        }
        if (expected_clip) { normal = map(normal,rotation,reflection != 0u); check_within(result.clip_normal.x,normal.x,1e-9); check_within(result.clip_normal.y,normal.y,1e-9); check_within(result.clip_distance,plane,1e-9); }
    }
    }
    for (unsigned circle = 0; circle < 3u; ++circle) for (unsigned rotation = 0; rotation < 3u; ++rotation) {
    it("constructs the prescribed finite rectangle for parallel nonintersecting edges circle=%u rotation=%u",circle,rotation) {
        gty_svg_direction a = {1.,0.},b = {-1.,0.},normal = map(a,rotation,false); gty_svg_arcs_end in = {normal,circle ? -.5 : 0.,true},out = {map(b,rotation,false),circle == 1u ? -.5 : 0.,true}; gty_svg_arcs_plan plan;
        check_equal(gty_svg_arcs_make(in,out,1.,3.,1e-9,&plan),GTY_OK); check_false(plan.empty); check_true(plan.clipped); check_within(plan.clip_normal.x,normal.x,1e-12); check_within(plan.clip_normal.y,normal.y,1e-12); check_within(plan.clip_distance,3.,1e-12);
        for (unsigned i = 0; i < 2u; ++i) { check_equal(plan.sides[i].curvature,0.); check_equal(plan.sides[i].sweep,0.); check_within(product(plan.sides[i].end,normal),3.,1e-12); check_within(hypot(plan.sides[i].end.x,plan.sides[i].end.y),sqrt(10.),1e-12); }
    }
    }
    for (unsigned rotation = 0; rotation < 3u; ++rotation) for (unsigned clipped = 0; clipped < 2u; ++clipped) {
    it("breaks the equal-distance intersection tie toward the forward cusp rotation=%u clipped=%u",rotation,clipped) {
        gty_svg_direction a = {1.,0.},b = {-1.,0.},expected = {sqrt(5.),0.}; gty_svg_arcs_end in = {map(a,rotation,false),.5,true},out = {map(b,rotation,false),.5,true}; gty_svg_arcs_plan plan;
        check_equal(gty_svg_arcs_make(in,out,1.,clipped ? 1. : 4.,1e-9,&plan),GTY_OK); check_equal(plan.clipped,clipped != 0u); expected = map(expected,rotation,false);
        for (unsigned i = 0; i < 2u; ++i) { check_within(plan.sides[i].end.x,expected.x,1e-12); check_within(plan.sides[i].end.y,expected.y,1e-12); check_within(plan.sides[i].curvature,i ? -1./3. : 1./3.,1e-12); }
    }
    }
    for (unsigned exponent = 1u; exponent <= 12u; ++exponent) for (unsigned reflection = 0; reflection < 2u; ++reflection) {
    it("clips near-reversal straight joins before constructing an excessive sharp tip exponent=%u reflection=%u",exponent,reflection) {
        double angle = pow(.1,(double)exponent),sign = reflection ? -1. : 1.; gty_svg_arcs_end in = {{1.,0.},0.,true},out = {{-cos(angle),sign*sin(angle)},0.,true}; gty_svg_arcs_plan plan;
        check_equal(gty_svg_arcs_make(in,out,1.,2.,1e-9,&plan),GTY_OK); check_true(plan.clipped); check_false(plan.empty);
        for (unsigned i = 0; i < 2u; ++i) { check_within(product(plan.clip_normal,plan.sides[i].end),2.,1e-12); check_less(hypot(plan.sides[i].end.x,plan.sides[i].end.y),3.); }
    }
    }
    for (unsigned angle = 0; angle < 32u; ++angle) for (unsigned curvature = 0; curvature < 2u; ++curvature) {
    it("retains rotated symmetric cusp ties and admits high centerline curvature with valid edge curvature angle=%u curvature=%u",angle,curvature) {
        double radians = ((double)angle+.37)*acos(-1.)/16.,k = curvature ? 2. : .5,distance = sqrt(1.+2./k); gty_svg_direction direction = {cos(radians),sin(radians)}; gty_svg_arcs_end in = {direction,k,true},out = {negate(direction),k,true}; gty_svg_arcs_plan plan;
        check_equal(gty_svg_arcs_make(in,out,1.,4.,1e-9,&plan),GTY_OK); check_false(plan.clipped); check_false(plan.empty);
        for (unsigned i = 0; i < 2u; ++i) { check_within(plan.sides[i].end.x,distance*direction.x,1e-12); check_within(plan.sides[i].end.y,distance*direction.y,1e-12); check_within(plan.sides[i].curvature,(i ? -1. : 1.)*k/(1.+k),1e-12); }
    }
    }
    for (unsigned rotation = 0; rotation < 3u; ++rotation) {
    it("adjusts concentric unequal osculating circles to their internal tangency rotation=%u",rotation) {
        gty_svg_direction a = {1.,0.},b = {-1.,0.},tip = {0.,4.}; gty_svg_arcs_end in = {map(a,rotation,false),.5,true},out = {map(b,rotation,false),-.5,true}; gty_svg_arcs_plan plan;
        check_equal(gty_svg_arcs_make(in,out,1.,8.,1e-9,&plan),GTY_OK); check_false(plan.clipped); tip = map(tip,rotation,false);
        for (unsigned i = 0; i < 2u; ++i) { check_within(plan.sides[i].end.x,tip.x,1e-12); check_within(plan.sides[i].end.y,tip.y,1e-12); check_within(plan.sides[i].curvature,i ? 2./3. : .4,1e-12); check_within(plan.sides[i].sweep,acos(-1.),1e-12); }
    }
    }
    for (unsigned kind = 0; kind < 21u; ++kind) {
    it("rejects invalid or unresolvable joins without publishing output kind=%u",kind) {
        gty_svg_arcs_end in = {{1.,0.},.5,true},out = {{0.,1.},.5,true}; double radius = 1.,limit = 4.,tolerance = 1e-9; gty_status expected = GTY_INVALID_DATA;
        if (kind == 0u) radius = 0.; else if (kind == 1u) radius = -1.; else if (kind == 2u) radius = INFINITY; else if (kind == 3u) limit = .5; else if (kind == 4u) limit = 32768.; else if (kind == 5u) tolerance = 0.; else if (kind == 6u) tolerance = NAN; else if (kind == 7u) tolerance = 2.; else if (kind == 8u) in.curvature = NAN; else if (kind == 9u) in.tangent.x = NAN; else if (kind == 10u) out.tangent.y = 2.; else if (kind == 11u) in.curvature = -.5001; else if (kind == 12u) in.curvature = -1.;
        else { expected = GTY_CAPACITY_EXCEEDED; if (kind == 13u) in.curvature = 1e-13; else if (kind == 14u) in.curvature = -1e-13; else if (kind == 15u) { in.curvature = DBL_MAX; radius = 8.; } else if (kind == 16u) { in.curvature = DBL_MIN; radius = DBL_MIN; } else if (kind == 17u) out.curvature = DBL_MIN; else if (kind == 18u) tolerance = DBL_MIN; else if (kind == 19u) { in.tangent.x = INFINITY; expected = GTY_INVALID_DATA; } else { in.curvature = -1.01; expected = GTY_INVALID_DATA; } }
        gty_svg_arcs_plan result,saved; memset(&result,0x5a,sizeof(result)); memcpy(&saved,&result,sizeof(saved));
        check_equal(gty_svg_arcs_make(in,out,radius,limit,tolerance,&result),expected); check_equal(&result,&saved,sizeof(result));
    }
    }
    for (unsigned kind = 0; kind < 7u; ++kind) {
    it("rejects invalid curve endpoints atomically kind=%u",kind) {
        gty_svg_point points[4] = {{.x = 0., .y = 0.},{.x = 1., .y = 0.},{.x = 1., .y = 1.},{.x = 2., .y = 1.}}; unsigned degree = 3u; gty_status expected = GTY_CAPACITY_EXCEEDED;
        if (kind == 0u) { degree = 0u; expected = GTY_INVALID_DATA; } else if (kind == 1u) { degree = 4u; expected = GTY_INVALID_DATA; } else if (kind == 2u) points[1].x = NAN; else if (kind == 3u) points[3].y = INFINITY; else if (kind == 4u) points[0].x = 1e13; else if (kind == 5u) { points[1].x = DBL_MIN; points[2].x = DBL_MAX; } else { points[1].x = DBL_MIN*.01; points[2].x = 0.; points[2].y = DBL_MIN*.01; }
        gty_svg_arcs_end result,saved; memset(&result,0x5a,sizeof(result)); memcpy(&saved,&result,sizeof(saved)); check_equal(gty_svg_arcs_endpoint(points,degree,true,&result),expected); check_equal(&result,&saved,sizeof(result));
    }
    }
    it("omits point-like neighbors and equal forward tangents without an invented join") {
        gty_svg_arcs_end in = {{1.,0.},2.,true},out = {{1.,0.},-2.,true}; gty_svg_arcs_plan plan; check_equal(gty_svg_arcs_make(in,out,1.,4.,1e-9,&plan),GTY_OK); check_true(plan.empty); out.present = false; check_equal(gty_svg_arcs_make(in,out,1.,4.,1e-9,&plan),GTY_OK); check_true(plan.empty);
    }
}
suite("SVG arcs bounded polygon emission") {
    static FT_Vector points[GTY_SVG_POINTS]; static unsigned char tags[GTY_SVG_POINTS]; static unsigned short contours[GTY_SVG_CONTOURS];
    for (unsigned shape = 0; shape < 2u; ++shape) for (unsigned clipped = 0; clipped < 5u; ++clipped) for (unsigned rotation = 0; rotation < 3u; ++rotation) for (unsigned reflection = 0; reflection < 2u; ++reflection) {
    it("matches the analytic integral of a clipped circular join region shape=%u limit=%u rotation=%u reflection=%u",shape,clipped,rotation,reflection) {
        static const double limits[] = {1.,1.1,1.5,2.4,4.}; double limit = limits[clipped],r2 = sqrt(2.),a = 1./r2,radius = 65536.,area;
        gty_svg_arcs_end in = {{1.,0.},shape ? -.5 : .5,true},out = {{0.,1.},shape ? -.5 : .5,true}; gty_svg_arcs_plan plan; check_equal(gty_svg_arcs_make(in,out,1.,limit,1e-9,&plan),GTY_OK);
        /* Integrate widths in bisector coordinates: width=2*t until1/sqrt2,
         * then the appropriate known circle branch. No sampled contour or
         * production clipping/intersection calculation is used for this area. */
        double tip = shape ? 1.+r2 : r2*(sqrt(3.5)-1.),end = fmin(tip,limit);
        if (shape) { double r = 1.+r2; area = .5+2.*(r*(end-a)-circle_integral(r,end-r)+circle_integral(r,a-r)); }
        else area = .5+2.*(circle_integral(3.,end+r2)-circle_integral(3.,a+r2)-r2*(end-a));
        check_equal(plan.clipped,limit < tip);
        for (unsigned i = 0; i < 2u; ++i) { plan.sides[i].start = map(plan.sides[i].start,rotation,reflection != 0u); plan.sides[i].end = map(plan.sides[i].end,rotation,reflection != 0u); plan.sides[i].tangent = map(plan.sides[i].tangent,rotation,reflection != 0u); if (reflection) { plan.sides[i].curvature = -plan.sides[i].curvature; plan.sides[i].sweep = -plan.sides[i].sweep; } }
        plan.clip_normal = map(plan.clip_normal,rotation,reflection != 0u); if (reflection) plan.turn = -plan.turn;
        FT_Outline outline = {0,0,points,tags,contours,0}; gty_svg_direction center = {0}; unsigned visits; check_equal(gty_svg_arcs_emit(&plan,center,radius,1e-4,&outline,GTY_SVG_POINTS,GTY_SVG_CONTOURS,&visits),GTY_OK); check_equal(outline.n_contours,1u); check_within(-outline_area(&outline,0u)/(radius*radius),area,.001);
        for (unsigned i = 0; plan.clipped && i < (unsigned)outline.n_points; ++i) { gty_svg_direction p = {(double)points[i].x/radius,(double)points[i].y/radius}; check_less_equal(product(plan.clip_normal,p),limit+2./radius); }
    }
    }
    for (unsigned shape = 0; shape < 6u; ++shape) for (unsigned rotation = 0; rotation < 3u; ++rotation) for (unsigned reflection = 0; reflection < 2u; ++reflection) {
    it("preserves clockwise union winding and independent analytic area shape=%u rotation=%u reflection=%u",shape,rotation,reflection) {
        const double radius = 65536.,tolerance = 1e-4,pi = acos(-1.); gty_svg_direction center = {127.,-63.};
        gty_svg_arcs_end in = {{1.,0.},.5,true},out = {{0.,1.},.5,true}; double area,limit = 8.;
        if (shape == 0u) { double a = sqrt(3.5)-1.; area = a+9.*(asin(a/3.)-a/3.); }
        else if (shape == 1u) { in.curvature = out.curvature = -.5; double a = 1.+1./sqrt(2.),r = 1.+sqrt(2.); area = a-r*r*(pi/4.-1./sqrt(2.)); }
        else if (shape == 2u) { in.curvature = -.5; out.curvature = 0.; area = 2.-pi/4.; }
        else if (shape == 3u) { out.tangent.x = -1.; out.tangent.y = 0.; out.curvature = -.5; area = 2.*pi; }
        else if (shape == 4u) { in.curvature = out.curvature = 0.; limit = 1.; area = 1.-.5*pow(2.-sqrt(2.),2.); }
        else { in.curvature = out.curvature = -.5; out.tangent.x = -1.; out.tangent.y = 0.; limit = 3.; area = 6.; }
        gty_svg_arcs_plan plan; check_equal(gty_svg_arcs_make(in,out,1.,limit,1e-9,&plan),GTY_OK);
        for (unsigned i = 0; i < 2u; ++i) { plan.sides[i].start = map(plan.sides[i].start,rotation,reflection != 0u); plan.sides[i].end = map(plan.sides[i].end,rotation,reflection != 0u); plan.sides[i].tangent = map(plan.sides[i].tangent,rotation,reflection != 0u); if (reflection) { plan.sides[i].curvature = -plan.sides[i].curvature; plan.sides[i].sweep = -plan.sides[i].sweep; } }
        plan.clip_normal = map(plan.clip_normal,rotation,reflection != 0u); if (reflection) plan.turn = -plan.turn;
        points[0] = (FT_Vector){-100,-100}; points[1] = (FT_Vector){-100,100}; points[2] = (FT_Vector){100,100}; points[3] = (FT_Vector){100,-100}; for (unsigned i = 0; i < 4u; ++i) tags[i] = FT_CURVE_TAG_ON; contours[0] = 3;
        FT_Vector prefix[4]; memcpy(prefix,points,sizeof(prefix)); FT_Outline outline = {1,4,points,tags,contours,0}; unsigned visits;
        check_equal(gty_svg_arcs_emit(&plan,center,radius,tolerance,&outline,GTY_SVG_POINTS,GTY_SVG_CONTOURS,&visits),GTY_OK); check_equal(outline.n_contours,2); check_greater(outline.n_points,6); check_equal(points,prefix,sizeof(prefix)); check_equal(contours[0],3); check_equal(contours[1],outline.n_points-1); check_equal(FT_Outline_Check(&outline),0); check_equal(FT_Outline_Get_Orientation(&outline),FT_ORIENTATION_TRUETYPE); check_within(outline_area(&outline,4u)/(radius*radius),-area,.001);
        check_less_equal(visits,2u*GTY_SVG_POINTS+5u); check_greater_equal(visits,(unsigned)outline.n_points-4u);
        for (unsigned i = 4u; i < (unsigned)outline.n_points; ++i) { check_equal(tags[i],(char)FT_CURVE_TAG_ON); if (plan.clipped) { gty_svg_direction p = {((double)points[i].x-center.x)/radius,((double)points[i].y-center.y)/radius}; check_less_equal(product(plan.clip_normal,p),plan.clip_distance+2./radius); } }
    }
    }
    for (unsigned limit = 0; limit < 9u; ++limit) {
    it("restores published counts and the occupied prefix on capacity/precision failure case=%u",limit) {
        gty_svg_arcs_end in = {{1.,0.},.5,true},out = {{0.,1.},.5,true}; gty_svg_arcs_plan plan; check_equal(gty_svg_arcs_make(in,out,1.,4.,1e-9,&plan),GTY_OK);
        points[0] = (FT_Vector){123,456}; tags[0] = FT_CURVE_TAG_ON; contours[0] = 0; FT_Outline outline = {1,1,points,tags,contours,0}; unsigned visits = 1234u,point_limit = GTY_SVG_POINTS,contour_limit = GTY_SVG_CONTOURS; double radius = 65536.,tolerance = 1e-4; gty_svg_direction center = {0}; gty_status expected = GTY_CAPACITY_EXCEEDED;
        if (limit == 0u) point_limit = 1u; else if (limit == 1u) contour_limit = 1u; else if (limit == 2u) tolerance = DBL_MIN; else if (limit == 3u) center.x = (1<<24); else if (limit == 4u) { radius = 0.; expected = GTY_INVALID_DATA; } else if (limit == 5u) { tolerance = NAN; expected = GTY_INVALID_DATA; } else if (limit == 6u) { point_limit = GTY_SVG_POINTS+1u; expected = GTY_INVALID_DATA; } else if (limit == 7u) point_limit = 0u; else contour_limit = 0u;
        check_equal(gty_svg_arcs_emit(&plan,center,radius,tolerance,&outline,point_limit,contour_limit,&visits),expected); check_equal(outline.n_points,1); check_equal(outline.n_contours,1); check_equal(points[0].x,123L); check_equal(points[0].y,456L); check_equal(tags[0],(char)FT_CURVE_TAG_ON); check_equal(contours[0],0); check_equal(visits,1234u);
    }
    }
    it("uses the same winding as the already linked FreeType butt-stroked segments") {
        FT_Library library; check_equal(FT_Init_FreeType(&library),0); FT_Stroker stroker = NULL; FT_Error error = FT_Stroker_New(library,&stroker);
        check_equal(error,0); if (error) { FT_Done_FreeType(library); return; }
        FT_Stroker_Set(stroker,64,FT_STROKER_LINECAP_BUTT,FT_STROKER_LINEJOIN_BEVEL,65536); FT_Vector a = {0,0},b = {256,0}; check_equal(FT_Stroker_BeginSubPath(stroker,&a,1),0); check_equal(FT_Stroker_LineTo(stroker,&b),0); check_equal(FT_Stroker_EndSubPath(stroker),0);
        unsigned count,parts; check_equal(FT_Stroker_GetCounts(stroker,&count,&parts),0); check_less_equal(count,(unsigned)GTY_SVG_POINTS); check_less_equal(parts,(unsigned)GTY_SVG_CONTOURS); FT_Outline outline = {0,0,points,tags,contours,0}; FT_Stroker_Export(stroker,&outline); check_equal(FT_Outline_Get_Orientation(&outline),FT_ORIENTATION_TRUETYPE); check_less(outline_area(&outline,0u),0.); FT_Stroker_Done(stroker); check_equal(FT_Done_FreeType(library),0);
    }
}
suite("SVG arcs stroke assembly") {
    static gty_svg_font *owner; static FT_Library library; static FT_FaceRec face; static FT_GlyphSlotRec slot; static FT_SizeRec size; static tstr xml;
    before_each() {
        check_equal(FT_Init_FreeType(&library),0); owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = gty_heap_allocator();
        face = (FT_FaceRec){0}; slot = (FT_GlyphSlotRec){0}; size = (FT_SizeRec){0}; slot.library = library; face.glyph = &slot; face.size = &size; size.metrics.x_scale = size.metrics.y_scale = 65536; owner->face = &face; owner->glyph_work = owner->work_left = UINT64_MAX;
    }
    after_each() { tstr_free(xml); xml = NULL; free(owner); owner = NULL; check_equal(FT_Done_FreeType(library),0); library = NULL; }
    for (unsigned path = 0; path < 5u; ++path) for (unsigned cap = 0; cap < 3u; ++cap) for (unsigned dashed = 0; dashed < 2u; ++dashed) for (unsigned transform = 0; transform < 3u; ++transform) {
    it("assembles straight segments like miter-clip with retained caps/dashes/seams path=%u cap=%u dashed=%u transform=%u",path,cap,dashed,transform) {
        static const char *paths[] = {"M128 -512H512V-128","M512 -128V-512H128","M128 -512H512V-128Z","M128 -512H512L128 -512","M128 -512L128 -512H512L512 -512V-128"};
        check_equal(gty_svg_path(owner,&owner->nodes[0],vstr_from_cstr(paths[path])),GTY_OK); gty_svg_style style = {.stroke_width = 128.,.miter = 1.,.linecap = cap,.linejoin = GTY_SVG_JOIN_ARCS}; const gty_svg_dash dashes[] = {{.value = 512.},{.value = 128.}}; if (dashed) { style.dashes = dashes; style.dash_count = 2u; }
        static const gty_svg_matrix matrices[] = {{.0625,0.,0.,.0625,0.,0.},{.046875,.015625,0.,.0625,4.,0.},{-.0625,0.,0.,.0625,48.,0.}}; FT_Outline outline; uint8_t actual[64u*64u] = {0},expected[64u*64u] = {0}; FT_Bitmap bitmap = {.rows = 64u,.width = 64u,.pitch = 64,.buffer = actual,.num_grays = 256,.pixel_mode = FT_PIXEL_MODE_GRAY};
        check_equal(gty_svg_stroke_outline(owner,0u,style,matrices[transform],&outline),GTY_OK); check_equal(FT_Outline_Get_Bitmap(library,&outline,&bitmap),0);
        style.linejoin = GTY_SVG_JOIN_MITER_CLIP; bitmap.buffer = expected; check_equal(gty_svg_stroke_outline(owner,0u,style,matrices[transform],&outline),GTY_OK); check_equal(FT_Outline_Get_Bitmap(library,&outline,&bitmap),0);
        for (unsigned i = 0; i < sizeof(actual); ++i) check(abs((int)actual[i]-(int)expected[i]) <= 1,"pixel(%u,%u): actual=%u expected=%u",i%64u,i/64u,(unsigned)actual[i],(unsigned)expected[i]);
    }
    }
    for (unsigned shape = 0; shape < 3u; ++shape) for (unsigned transform = 0; transform < 3u; ++transform) {
    it("unions curved segment strokes with independently authored circular joins shape=%u transform=%u",shape,transform) {
        static const char *first[] = {"M0 -384Q128 -512 256 -512","M0 -640Q128 -512 256 -512","M0 -640Q128 -512 256 -512"};
        static const char *second[] = {"M256 -512Q256 -384 128 -256","M256 -512Q256 -384 384 -256","M256 -512V-256"};
        static const char *continuation[] = {"Q256 -384 128 -256","Q256 -384 384 -256","V-256"};
        static const gty_svg_matrix matrices[] = {{.0625,0.,0.,.0625,8.,0.},{.046875,.015625,0.,.0625,16.,0.},{-.0625,0.,0.,.0625,48.,0.}}; gty_svg_matrix matrix = matrices[transform];
        xml = tstr_format("{}{}",first[shape],continuation[shape]); check_not_null(xml); check_equal(replace_path(owner,tstr_to_v(xml)),GTY_OK); tstr_free(xml); xml = NULL;
        gty_svg_style style = {.stroke_width = 256.,.miter = 8.,.linejoin = GTY_SVG_JOIN_ARCS}; FT_Outline actual_outline; uint8_t actual[4096] = {0},expected[4096] = {0}; FT_Bitmap bitmap = {.rows = 64u,.width = 64u,.pitch = 64,.buffer = actual,.num_grays = 256,.pixel_mode = FT_PIXEL_MODE_GRAY};
        check_equal(gty_svg_stroke_outline(owner,0u,style,matrix,&actual_outline),GTY_OK); check_equal(FT_Outline_Get_Bitmap(library,&actual_outline,&bitmap),0);
        static FT_Vector expected_points[GTY_SVG_POINTS]; static unsigned char expected_tags[GTY_SVG_POINTS]; static unsigned short expected_contours[GTY_SVG_CONTOURS]; FT_Outline outline = {0,0,expected_points,expected_tags,expected_contours,0}; style.linejoin = GTY_SVG_JOIN_MITER;
        for (unsigned segment = 0; segment < 2u; ++segment) {
            check_equal(replace_path(owner,vstr_from_cstr(segment ? second[shape] : first[shape])),GTY_OK);
            if (owner->point_count == 3u) {
                gty_svg_point a = owner->points[0],b = owner->points[1],z = owner->points[2];
                xml = tstr_format("M{:.17g} {:.17g}C{:.17g} {:.17g} {:.17g} {:.17g} {:.17g} {:.17g}",a.x,a.y,a.x+2./3.*(b.x-a.x),a.y+2./3.*(b.y-a.y),z.x+2./3.*(b.x-z.x),z.y+2./3.*(b.y-z.y),z.x,z.y); check_not_null(xml); check_equal(replace_path(owner,tstr_to_v(xml)),GTY_OK); tstr_free(xml); xml = NULL;
            }
            FT_Outline part; check_equal(gty_svg_stroke_outline(owner,0u,style,matrix,&part),GTY_OK); check_equal(append_outline(&outline,&part),GTY_OK);
        }
        /* Fixed512-step samples of independently known centers/radii. No
         * radical axis, endpoint derivative or production adaptive subdivision
         * participates. Cubic fill rasterization has its own FT flatness and
         * is not an accurate pixel oracle for these circular boundaries. */
        double pi = acos(-1.),r0 = 1.,r1 = 0.,begin0 = pi*.5,end0 = 0.,begin1 = 0.,end1 = 0.; gty_svg_direction c0 = {0.,-2.},c1 = {0};
        if (shape == 0u) { double a = sqrt(3.5)-1.,angle = asin(a/3.); r0 = r1 = 3.; c0.y = 2.; c1.x = -2.; begin0 = -pi*.5; end0 = begin0+angle; begin1 = -angle; }
        else if (shape == 1u) { r0 = r1 = 1.+sqrt(2.); c0.y = -(2.+sqrt(2.)); c1.x = -c0.y; end0 = pi*.25; begin1 = pi*1.25; end1 = pi; }
        FT_Outline fill = {0,0,owner->raster_points,owner->raster_tags,owner->raster_contours,0}; gty_svg_direction zero = {0},p0 = {0.,-1.},p1 = {1.,0.}; reference_vertex(&fill,matrix,zero); reference_vertex(&fill,matrix,p0);
        for (unsigned i = 1u; i <= 512u; ++i) { double angle = begin0+(end0-begin0)*(double)i/512.; gty_svg_direction p = {c0.x+r0*cos(angle),c0.y+r0*sin(angle)}; reference_vertex(&fill,matrix,p); }
        if (r1 != 0.) for (unsigned i = 1u; i < 512u; ++i) { double angle = begin1+(end1-begin1)*(double)i/512.; gty_svg_direction p = {c1.x+r1*cos(angle),c1.y+r1*sin(angle)}; reference_vertex(&fill,matrix,p); }
        reference_vertex(&fill,matrix,p1); fill.n_contours = 1u; fill.contours[0] = (unsigned short)(fill.n_points-1u); FT_Outline_Reverse(&fill); check_equal(append_outline(&outline,&fill),GTY_OK); check_equal(FT_Outline_Check(&outline),0); bitmap.buffer = expected; check_equal(FT_Outline_Get_Bitmap(library,&outline,&bitmap),0);
        /* Independently normalized stems and differently sampled circular
         * polygons round to the FT26.6 grid at different vertices. The exact
         * circular pixel integral below also bounds actual quantization error;
         * retain the tighter one-byte bound for the straight specialization. */
        for (unsigned i = 0; i < sizeof(actual); ++i) check(abs((int)actual[i]-(int)expected[i]) <= 2,"pixel(%u,%u): actual=%u expected=%u",i%64u,i/64u,(unsigned)actual[i],(unsigned)expected[i]);
        if (shape == 0u && transform == 2u) { double area = circle_integral(24.,4.)-circle_integral(24.,3.)-23.; check_within((double)actual[24u*64u+28u],255.*area,2.); check_within((double)expected[24u*64u+28u],255.*area,1.); }
    }
    }
    for (unsigned kind = 0; kind < 3u; ++kind) {
    it("propagates unsupported curvature, unresolvable derivatives and exhausted work before publication kind=%u",kind) {
        const char *path = kind == 0u ? "M0 -640Q128 -512 256 -512V-128" : "M0 -384C0 -384 128 -512 256 -512V-128"; check_equal(gty_svg_path(owner,&owner->nodes[0],vstr_from_cstr(path)),GTY_OK);
        gty_svg_style style = {.stroke_width = kind ? 128. : 1024.,.miter = 4.,.linejoin = GTY_SVG_JOIN_ARCS}; FT_Outline outline; if (kind == 2u) owner->glyph_work = 0u;
        const gty_svg_matrix matrix = {.0625,0.,0.,.0625,0.,0.}; check_equal(gty_svg_stroke_outline(owner,0u,style,matrix,&outline),kind == 2u ? GTY_CAPACITY_EXCEEDED : GTY_INVALID_DATA); check_equal(outline.n_points,0); check_equal(outline.n_contours,0); check_null(outline.points);
    }
    }
    for (unsigned closed = 0; closed < 2u; ++closed) for (unsigned cap = 0; cap < 3u; ++cap) for (unsigned dashed = 0; dashed < 2u; ++dashed) for (unsigned limit = 0; limit < 2u; ++limit) for (unsigned transform = 0; transform < 3u; ++transform) {
    it("preserves curved regions under path reversal with finite calibrated dashes and closed seams closed=%u cap=%u dashed=%u limit=%u transform=%u",closed,cap,dashed,limit,transform) {
        static const char *paths[] = {"M64 -544Q160 -640 256 -640Q256 -544 160 -448","M64 -544Q160 -640 256 -640Q256 -544 160 -448Z"},*reverse[] = {"M160 -448Q256 -544 256 -640Q160 -640 64 -544","M64 -544L160 -448Q256 -544 256 -640Q160 -640 64 -544Z"};
        static const gty_svg_matrix matrices[] = {{.0625,0.,0.,.0625,0.,0.},{.046875,.015625,0.,.0625,8.,0.},{-.0625,0.,0.,.0625,40.,0.}}; const gty_svg_dash dashes[] = {{.value = 240.},{.value = 96.}};
        gty_svg_style style = {.stroke_width = 192.,.miter = limit ? 4. : 1.,.linejoin = GTY_SVG_JOIN_ARCS,.linecap = cap}; if (dashed) { style.dashes = dashes; style.dash_count = 2u; }
        uint8_t actual[4096] = {0},expected[4096] = {0}; FT_Bitmap bitmap = {.rows = 64u,.width = 64u,.pitch = 64,.buffer = actual,.num_grays = 256,.pixel_mode = FT_PIXEL_MODE_GRAY};
        for (unsigned direction = 0; direction < 2u; ++direction) {
            check_equal(replace_path(owner,vstr_from_cstr(direction ? reverse[closed] : paths[closed])),GTY_OK); owner->nodes[0].has_path_length = true; owner->nodes[0].path_length = 960.; style.dash_offset.value = direction ? 288. : 0.;
            FT_Outline outline; check_equal(gty_svg_stroke_outline(owner,0u,style,matrices[transform],&outline),GTY_OK); bitmap.buffer = direction ? expected : actual; check_equal(FT_Outline_Get_Bitmap(library,&outline,&bitmap),0);
        }
        for (unsigned i = 0; i < sizeof(actual); ++i) check(abs((int)actual[i]-(int)expected[i]) <= 2,"pixel(%u,%u): forward=%u reverse=%u",i%64u,i/64u,(unsigned)actual[i],(unsigned)expected[i]);
    }
    }
    for (unsigned transform = 0; transform < 3u; ++transform) {
    it("constructs non-scaling curved joins from the actual transformed host curves transform=%u",transform) {
        check_equal(replace_path(owner,vstr_from_cstr("M64 -544Q160 -640 256 -640Q256 -544 160 -448")),GTY_OK);
        static const gty_svg_matrix matrices[] = {{.0625,0.,0.,.03125,0.,0.},{.046875,.015625,0.,.0625,8.,0.},{-.0625,0.,0.,.0625,40.,0.}}; gty_svg_matrix matrix = matrices[transform]; gty_svg_style style = {.stroke_width = 192.,.miter = 1.,.linejoin = GTY_SVG_JOIN_ARCS,.vector_effect = GTY_SVG_VECTOR_STROKE}; uint8_t actual[4096] = {0},expected[4096] = {0}; FT_Bitmap bitmap = {.rows = 64u,.width = 64u,.pitch = 64,.buffer = actual,.num_grays = 256,.pixel_mode = FT_PIXEL_MODE_GRAY}; FT_Outline outline;
        check_equal(gty_svg_stroke_outline(owner,0u,style,matrix,&outline),GTY_OK); check_equal(FT_Outline_Get_Bitmap(library,&outline,&bitmap),0);
        for (unsigned i = 0; i < owner->point_count; ++i) { double x = owner->points[i].x,y = owner->points[i].y; owner->points[i].x = 64.*(matrix.xx*x+matrix.xy*y); owner->points[i].y = 64.*(matrix.yx*x+matrix.yy*y); }
        matrix.xx = matrix.yy = 1./64.; matrix.xy = matrix.yx = 0.; style.vector_effect = 0u; check_equal(gty_svg_stroke_outline(owner,0u,style,matrix,&outline),GTY_OK); bitmap.buffer = expected; check_equal(FT_Outline_Get_Bitmap(library,&outline,&bitmap),0);
        for (unsigned i = 0; i < sizeof(actual); ++i) check_within((double)actual[i],(double)expected[i],1.);
    }
    }
    for (unsigned face_budget = 0; face_budget < 2u; ++face_budget) for (unsigned cap = 0; cap < 2u; ++cap) {
    it("admits exact constructor work and rejects one unit less without an outline face=%u cap=%u",face_budget,cap) {
        check_equal(replace_path(owner,vstr_from_cstr("M64 -544Q160 -640 256 -640Q256 -544 160 -448Z")),GTY_OK); const gty_svg_style style = {.stroke_width = 192.,.miter = 1.,.linecap = cap,.linejoin = GTY_SVG_JOIN_ARCS}; const gty_svg_matrix matrix = {.0625,0.,0.,.0625,0.,0.}; FT_Outline outline;
        check_equal(gty_svg_stroke_outline(owner,0u,style,matrix,&outline),GTY_OK); uint64_t used = UINT64_MAX-(face_budget ? owner->work_left : owner->glyph_work); check_greater(used,UINT64_C(1));
        owner->glyph_work = face_budget ? UINT64_MAX : used; owner->work_left = face_budget ? used : UINT64_MAX; check_equal(gty_svg_stroke_outline(owner,0u,style,matrix,&outline),GTY_OK); check_equal(face_budget ? owner->work_left : owner->glyph_work,UINT64_C(0));
        owner->glyph_work = face_budget ? UINT64_MAX : used-1u; owner->work_left = face_budget ? used-1u : UINT64_MAX; check_equal(gty_svg_stroke_outline(owner,0u,style,matrix,&outline),GTY_CAPACITY_EXCEEDED); check_equal(outline.n_points,0u); check_equal(outline.n_contours,0u); check_null(outline.points);
    }
    }
    it("rejects joined-circle point saturation after admitting the ordinary stroke export") {
        xml = tstr_new(); check_not_null(xml); for (unsigned i = 0; i < 16u; ++i) { xml = tstr_cat(xml,"M64 -544Q160 -640 256 -640Q256 -544 160 -448 "); check_not_null(xml); } check_equal(replace_path(owner,tstr_to_v(xml)),GTY_OK);
        gty_svg_style style = {.stroke_width = 192.,.miter = 4.,.linejoin = GTY_SVG_JOIN_MITER_CLIP}; const gty_svg_matrix matrix = {4.,0.,0.,4.,0.,0.}; FT_Outline outline;
        check_equal(gty_svg_stroke_outline(owner,0u,style,matrix,&outline),GTY_OK); check_greater(outline.n_points,0u); check_less_equal(outline.n_points,(unsigned)GTY_SVG_POINTS);
        style.linejoin = GTY_SVG_JOIN_ARCS; check_equal(gty_svg_stroke_outline(owner,0u,style,matrix,&outline),GTY_CAPACITY_EXCEEDED); check_equal(outline.n_points,0u); check_equal(outline.n_contours,0u); check_null(outline.points);
    }
    it("rejects an unresolvable calibrated dash sliver without publishing an outline") {
        const double values[] = {304.,-640.,120.,120.}; check_equal(gty_svg_shape(owner,owner->nodes,GTY_SVG_CIRCLE,values,0u,vstr_from_cstr("")),GTY_OK); owner->nodes[0].has_path_length = true; owner->nodes[0].path_length = 960.; const gty_svg_dash dashes[] = {{.value = 120.},{.value = 120.}}; gty_svg_style style = {.stroke_width = 32.,.miter = 4.,.linejoin = GTY_SVG_JOIN_ARCS,.dashes = dashes,.dash_count = 2u};
        gty_svg_path_view source = {owner->points,owner->contours,owner->closed,NULL,owner->point_count,owner->contour_count},path; check_equal(gty_svg_dash_path(owner,0u,style,1./64.,source,&path),GTY_OK);
        double smallest = DBL_MAX; unsigned start = 0u;
        for (unsigned contour = 0; contour < path.contour_count; ++contour) { unsigned previous = start; for (unsigned i = start+1u; i <= path.contours[contour];) { unsigned degree = path.points[i].tag == FT_CURVE_TAG_ON ? 1u : path.points[i].tag == FT_CURVE_TAG_CONIC ? 2u : 3u; double span = 0.; for (unsigned j = 0; j < degree; ++j) span = fmax(span,hypot(path.points[i+j].x-path.points[previous].x,path.points[i+j].y-path.points[previous].y)); if (span > 0.) smallest = fmin(smallest,span); previous = i+degree-1u; i += degree; } start = path.contours[contour]+1u; }
        info("smallest calibrated curve span %.17g source units",smallest); check_greater(smallest,0.); check_less(smallest,1./64.); const gty_svg_matrix matrix = {1./64.,0.,0.,1./64.,0.,0.}; FT_Outline outline; check_equal(gty_svg_stroke_outline(owner,0u,style,matrix,&outline),GTY_CAPACITY_EXCEEDED); check_equal(outline.n_points,0u); check_null(outline.points);
    }
}
suite("SVG arcs complete fonts") {
    static gty_font *font; static hb_blob_t *blob; static tstr xml; static gty_terminal terminal; static gty_render_state state;
    before_each() { check_equal(gty_terminal_init(gty_heap_allocator(), &terminal,2u,8u),GTY_OK); check_equal(gty_render_state_init(gty_heap_allocator(), &state,2u,8u),GTY_OK); }
    after_each() { gty_font_destroy(font); font = NULL; if (blob) hb_blob_destroy(blob); blob = NULL; tstr_free(xml); xml = NULL; gty_render_state_destroy(&state); gty_terminal_destroy(&terminal); }
    for (unsigned shape = 0; shape < 5u; ++shape) for (unsigned transform = 0; transform < 3u; ++transform) for (unsigned paint = 0; paint < 3u; ++paint) for (unsigned clipped = 0; clipped < 2u; ++clipped) for (unsigned limit = 0; limit < 2u; ++limit) for (unsigned flags = 0; flags < 4u; ++flags) {
    it("retains degree-elevated curves with paint/clip/mask/opacity/styles and immutable color caches shape=%u transform=%u paint=%u clipped=%u limit=%u flags=%u",shape,transform,paint,clipped,limit,flags) {
        xml = test_svg_arcs_document(shape,transform,paint,clipped != 0u,limit ? 4u : 1u,flags); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3u,clipped ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(arcs_font_create(blob,&font),GTY_OK);
        const uint8_t *pixels = NULL; static uint8_t snapshot[128u*128u*4u]; size_t bytes = 0u; unsigned x = 0u,y = 0u;
        for (unsigned stage = 0; stage < 2u; ++stage) {
            terminal.screen.current.flags &= (uint8_t)~(GTY_CELL_FG_INDEXED|GTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0xff00ffcc) : UINT32_C(0x40c08080); gty_screen_carriage_return(&terminal.screen); check_equal(gty_screen_put(&terminal.screen,'A'),GTY_OK); check_equal(gty_screen_put(&terminal.screen,'M'),GTY_OK); size_t copied,count; gty_cell_text cells[8]; gty_font_atlas atlas; const gty_paint_instruction *ops; uint32_t total;
            check_equal(gty_render_state_sync(&state,&terminal.screen,&copied),GTY_OK); check_equal(gty_font_build_row(font,&state,0u,cells,8u,&count),GTY_OK); check_equal(count,(size_t)2u); check_equal(gty_font_get_atlas(font,&atlas),GTY_OK); check_equal(gty_font_get_paints(font,&ops,&total),GTY_OK); check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(cells[0].bearing_x,cells[1].bearing_x); check_equal(cells[0].bearing_y,cells[1].bearing_y); unsigned layers = arcs_planes(cells,ops); check_equal(layers,arcs_planes(cells+1u,ops));
            for (unsigned row = 0; row < cells[0].glyph_h*layers; ++row) { const uint8_t *a = atlas.pixels+((size_t)(cells[0].glyph_y+row)*atlas.width+cells[0].glyph_x)*4u,*b = atlas.pixels+((size_t)(cells[1].glyph_y+row)*atlas.width+cells[1].glyph_x)*4u; for (unsigned i = 0; i < cells[0].glyph_w*4u; ++i) check(abs((int)a[i]-(int)b[i]) <= 2,"atlas(%u,%u): Q=%u C=%u",i/4u,row,(unsigned)a[i],(unsigned)b[i]); }
            if (!stage) { pixels = atlas.pixels; bytes = (size_t)atlas.width*atlas.height*4u; check_less_equal(bytes,sizeof(snapshot)); memcpy(snapshot,pixels,bytes); x = cells[0].glyph_x; y = cells[0].glyph_y; }
            else { check_true(atlas.pixels == pixels); check_equal(cells[0].glyph_x,x); check_equal(cells[0].glyph_y,y); check_equal(atlas.pixels,snapshot,bytes); }
        }
    }
    }
    static const char *styles[] = {"stroke-linejoin='arcs'","style='stroke-linejoin:ARCS'","stroke-linejoin='round' style='stroke-linejoin:arcs'","stroke-linejoin='miter' style='stroke-linejoin:InHeRiT'","stroke-linejoin='inherit'"};
    for (unsigned i = 0; i < sizeof(styles)/sizeof(*styles); ++i) {
    it("inherits/overrides arcs CSS and retains the exact straight miter-clip area case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' stroke-linejoin='arcs'><path d='M128 -640V-768H256' fill='none' stroke='red' stroke-width='128' stroke-miterlimit='1' transform='translate(0 64)' {}/></g>" TEST_SVG_END,styles[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(arcs_font_create(blob,&font),GTY_OK); check_equal(gty_screen_put(&terminal.screen,'A'),GTY_OK);
        size_t copied,count; gty_cell_text cells[8]; gty_font_atlas atlas; check_equal(gty_render_state_sync(&state,&terminal.screen,&copied),GTY_OK); check_equal(gty_font_build_row(font,&state,0u,cells,8u,&count),GTY_OK); check_equal(count,(size_t)1u); check_equal(gty_font_get_atlas(font,&atlas),GTY_OK); check_equal(cells[0].glyph_w,3u); check_equal(cells[0].glyph_h,3u); const uint8_t *p = atlas.pixels+((size_t)cells[0].glyph_y*atlas.width+cells[0].glyph_x)*4u; check_within(p[3]/255.,1.-.5*pow(2.-sqrt(2.),2.),2./255.);
    }
    }
    static const char *bad[] = {"stroke-linecap='arcs'","stroke-linejoin='arcs arcs'","stroke-linejoin='arcs bevel'","stroke-linejoin='arcs' stroke-miterlimit='.5'"};
    for (unsigned i = 0; i < sizeof(bad)/sizeof(*bad); ++i) {
    it("rejects malformed arc styles atomically case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M128 -640H256V-512' stroke='red' {}/>" TEST_SVG_END,bad[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(arcs_font_create(blob,&font),GTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned kind = 0; kind < 3u; ++kind) {
    it("rejects excessive outer curvature or undefined endpoints without replacing the requested join kind=%u",kind) {
        const char *path = kind == 0u ? "M64 -736Q184 -640 304 -640V-400" : kind == 1u ? "M64 -520C64 -520 184 -640 304 -640V-400" : "M64 -520Q184 -640 304 -640V-400";
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='{}' fill='none' stroke='red' stroke-width='960' stroke-linejoin='arcs'/>" TEST_SVG_END,path); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(arcs_font_create(blob,&font),kind == 2u ? GTY_OK : GTY_INVALID_DATA); if (kind != 2u) check_null(font);
    }
    }
    for (unsigned shape = 0; shape < 6u; ++shape) for (unsigned transform = 0; transform < 2u; ++transform) for (unsigned host = 0; host < 2u; ++host) for (unsigned dashed = 0; dashed < 2u; ++dashed) {
    it("retains smooth ellipse subdivisions and matches analytic offset-band area shape=%u transform=%u host=%u dashed=%u",shape,transform,host,dashed) {
        static const char *geometry[] = {"<circle cx='304' cy='-640' r='120' pathLength='960' {}/>","<ellipse cx='304' cy='-640' rx='180' ry='96' pathLength='960' {}/>","<rect x='144' y='-768' width='320' height='256' rx='80' ry='64' pathLength='960' {}/>","<path d='M424 -640A120 120 0 0 1 304 -520A120 120 0 0 1 184 -640A120 120 0 0 1 304 -760A120 120 0 0 1 424 -640Z' pathLength='960' {}/>","<path d='M484 -640A180 96 0 0 1 304 -544A180 96 0 0 1 124 -640A180 96 0 0 1 304 -736A180 96 0 0 1 484 -640Z' pathLength='960' {}/>","<path d='M224 -768H384A80 64 0 0 1 464 -704V-576A80 64 0 0 1 384 -512H224A80 64 0 0 1 144 -576V-704A80 64 0 0 1 224 -768Z' pathLength='960' {}/>"};
        tstr element = tstr_format(geometry[shape],host ? "vector-effect='non-scaling-stroke'" : ""); check_not_null(element);
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' fill='none' stroke='red' stroke-width='32' stroke-linejoin='arcs' transform='{}' {}>{}</g>" TEST_SVG_END,transform ? "scale(2 1)" : "translate(0 0)",dashed ? "stroke-dasharray='120 120' stroke-dashoffset='17'" : "",element); tstr_free(element); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,2u,0u); check_not_null(blob); check_equal(arcs_font_create(blob,&font),GTY_OK); check_equal(gty_screen_put(&terminal.screen,'A'),GTY_OK);
        size_t copied,count; gty_cell_text cells[8]; gty_font_atlas atlas; check_equal(gty_render_state_sync(&state,&terminal.screen,&copied),GTY_OK); check_equal(gty_font_build_row(font,&state,0u,cells,8u,&count),GTY_OK); check_equal(count,(size_t)1u); check_equal(gty_font_get_atlas(font,&atlas),GTY_OK); double area = 0.;
        for (unsigned y = 0; y < cells[0].glyph_h; ++y) for (unsigned x = 0; x < cells[0].glyph_w; ++x) area += atlas.pixels[((size_t)(cells[0].glyph_y+y)*atlas.width+cells[0].glyph_x+x)*4u+3u]/255.;
        unsigned primitive = shape%3u; double xscale = transform && host ? 2. : 1.,perimeter = primitive == 0u ? ellipse_perimeter(xscale*120.,120.) : primitive == 1u ? ellipse_perimeter(xscale*180.,96.) : xscale*320.+256.+ellipse_perimeter(xscale*80.,64.);
        double expected = 32.*perimeter/(64.*64.); if (transform && !host) expected *= 2.; if (dashed) expected *= .5; check_within(area,expected,.15);
    }
    }
}
