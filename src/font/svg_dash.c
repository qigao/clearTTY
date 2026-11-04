#include "svg_private.h"
#include FT_OUTLINE_H
#include <limits.h>
#include <float.h>
#include <math.h>

enum { DASH_WORK = 64,DASH_DEPTH = 24,DASH_BISECTIONS = 64 };
typedef struct dash_xy { double x,y; } dash_xy;
typedef struct dash_curve { dash_xy p[4]; unsigned degree; } dash_curve;
typedef struct dash_iterator { unsigned start,end,next,previous; bool closing; } dash_iterator;
typedef struct dash_builder { gty_svg_font *o; gty_svg_path_view source; double tolerance; unsigned points,contours; } dash_builder;
/* a*K+b, with K the common positive calibration factor tending to infinity.
 * Both finite-mode components have a=0. No IEEE infinity reaches geometry. */
typedef struct dash_distance { double scaled,finite; } dash_distance;
static int compare_distance(dash_distance a,dash_distance b) {
    return a.scaled < b.scaled ? -1 : a.scaled > b.scaled ? 1 : a.finite < b.finite ? -1 : a.finite > b.finite ? 1 : 0;
}
static gty_status subtract_distance(dash_distance a,dash_distance b,double uncertainty,dash_distance *out) {
    dash_distance r = {a.scaled-b.scaled,a.finite-b.finite};
    if (!isfinite(r.scaled) || !isfinite(r.finite) || fabs(r.scaled) > 1e12 || fabs(r.finite) > 1e12 ||
        (r.scaled != 0. && fabs(r.scaled) <= uncertainty) ||
        (b.scaled != 0. && r.scaled == a.scaled) || (b.finite != 0. && r.finite == a.finite)) return GTY_CAPACITY_EXCEEDED;
    *out = r; return GTY_OK;
}
static gty_status distance_phase(dash_distance offset,dash_distance period,double uncertainty,dash_distance *out) {
    if (period.scaled == 0.) {
        if (offset.scaled != 0.) return GTY_CAPACITY_EXCEEDED; /* Infinite modulo finite has no limit. */
        double phase = fmod(offset.finite,period.finite); if (phase < 0.) phase += period.finite;
        if (phase >= period.finite) return GTY_CAPACITY_EXCEEDED;
        *out = (dash_distance){0.,phase}; return GTY_OK;
    }
    dash_distance phase = {fmod(offset.scaled,period.scaled),offset.finite};
    double leading = fabs(phase.scaled);
    if (leading != 0. && (leading <= uncertainty || period.scaled-leading <= uncertainty)) return GTY_CAPACITY_EXCEEDED;
    if (period.finite != 0. && offset.scaled != 0.) {
        /* Whole numeric cycles also move the finite percentage boundary. Require
         * an exact integer cycle count before applying that residual correction. */
        double quotient = trunc(offset.scaled/period.scaled);
        if (!isfinite(quotient) || fabs(quotient) > 9007199254740992. || fma(-quotient,period.scaled,offset.scaled) != phase.scaled) return GTY_CAPACITY_EXCEEDED;
        phase.finite = fma(-quotient,period.finite,offset.finite);
    }
    if (phase.scaled < 0.) {
        phase.scaled += period.scaled; phase.finite += period.finite;
        if (phase.scaled >= period.scaled) return GTY_CAPACITY_EXCEEDED;
    }
    /* An exact leading boundary approached from below belongs to the prior cycle. */
    if (phase.scaled == 0. && phase.finite < 0.) { phase.scaled = period.scaled; phase.finite += period.finite; }
    if (!isfinite(phase.finite) || fabs(phase.finite) > 1e12 || compare_distance(phase,(dash_distance){0}) < 0 || compare_distance(phase,period) >= 0) return GTY_CAPACITY_EXCEEDED;
    *out = phase; return GTY_OK;
}
static double distance(dash_xy a,dash_xy b) { return hypot(a.x-b.x,a.y-b.y); }
static void split(dash_curve p,double t,dash_curve *left,dash_curve *right) {
    *left = *right = p;
    for (unsigned level = 1; level <= p.degree; ++level) {
        for (unsigned i = 0; i <= p.degree-level; ++i) p.p[i] = (dash_xy){(1.-t)*p.p[i].x+t*p.p[i+1u].x,(1.-t)*p.p[i].y+t*p.p[i+1u].y};
        left->p[level] = p.p[0]; right->p[p.degree-level] = p.p[p.degree-level];
    }
}
static gty_status curve_length(gty_svg_font *o,dash_curve c,double tolerance,unsigned depth,double *out) {
    gty_status status = gty_svg_take_work(o,DASH_WORK); if (status != GTY_OK) return status;
    double lower = distance(c.p[0],c.p[c.degree]),upper = 0.;
    for (unsigned i = 0; i < c.degree; ++i) upper += distance(c.p[i],c.p[i+1u]);
    if (!isfinite(upper) || upper < lower) return GTY_CAPACITY_EXCEEDED;
    if (upper-lower <= tolerance) { *out = .5*(upper+lower); return GTY_OK; }
    if (depth == DASH_DEPTH || tolerance*.5 == 0.) return GTY_CAPACITY_EXCEEDED;
    dash_curve left,right; split(c,.5,&left,&right); double a,b;
    status = curve_length(o,left,tolerance*.5,depth+1u,&a); if (status != GTY_OK) return status;
    status = curve_length(o,right,tolerance*.5,depth+1u,&b); if (status != GTY_OK) return status;
    *out = a+b; return isfinite(*out) ? GTY_OK : GTY_CAPACITY_EXCEEDED;
}
static dash_iterator iterator(gty_svg_path_view p,unsigned contour) {
    unsigned start = contour ? p.contours[contour-1u]+1u : 0u;
    return (dash_iterator){start,p.contours[contour],start+1u,start,p.closed[contour]};
}
static bool next_curve(gty_svg_path_view p,dash_iterator *it,dash_curve *out,unsigned *key) {
    unsigned indices[4]; indices[0] = it->previous;
    if (it->next <= it->end) {
        unsigned degree = p.points[it->next].tag == FT_CURVE_TAG_ON ? 1u : p.points[it->next].tag == FT_CURVE_TAG_CONIC ? 2u : 3u;
        for (unsigned i = 1; i <= degree; ++i) indices[i] = it->next+i-1u;
        it->next += degree; it->previous = indices[degree]; *key = it->previous; out->degree = degree;
    } else if (it->closing) {
        it->closing = false; indices[1] = it->start; out->degree = 1u; *key = UINT_MAX;
    } else return false;
    for (unsigned i = 0; i <= out->degree; ++i) out->p[i] = (dash_xy){p.points[indices[i]].x,p.points[indices[i]].y};
    return true;
}
static gty_status add_length(double *total,double value) {
    double sum = *total+value;
    if (!isfinite(sum) || (value > 0. && sum == *total)) return GTY_CAPACITY_EXCEEDED;
    *total = sum; return GTY_OK;
}
static gty_status measure(dash_builder *b,double *total) {
    *total = 0.;
    for (unsigned c = 0; c < b->source.contour_count; ++c) {
        dash_iterator it = iterator(b->source,c); dash_curve curve; unsigned key; double sum = 0.;
        b->o->dash_close_lengths[c] = 0.;
        while (next_curve(b->source,&it,&curve,&key)) {
            double length; gty_status status = curve_length(b->o,curve,b->tolerance,0u,&length); if (status != GTY_OK) return status;
            if (key == UINT_MAX) b->o->dash_close_lengths[c] = length; else b->o->dash_lengths[key] = length;
            status = add_length(&sum,length); if (status != GTY_OK) return status;
        }
        b->o->dash_contour_lengths[c] = sum; gty_status status = add_length(total,sum); if (status != GTY_OK) return status;
    }
    return GTY_OK;
}
static gty_status parameter(dash_builder *b,dash_curve curve,double length,double at,double *out) {
    if (at == 0.) { *out = 0.; return GTY_OK; }
    if (at == length) { *out = 1.; return GTY_OK; }
    if (at < 0. || at > length) return GTY_CAPACITY_EXCEEDED;
    if (curve.degree == 1u) { *out = at/length; return GTY_OK; }
    double low = 0.,high = 1.;
    for (unsigned i = 0; i < DASH_BISECTIONS; ++i) {
        double t = .5*(low+high); if (t == low || t == high) return GTY_CAPACITY_EXCEEDED;
        dash_curve left,right; split(curve,t,&left,&right); double prefix;
        gty_status status = curve_length(b->o,left,b->tolerance,0u,&prefix); if (status != GTY_OK) return status;
        if (fabs(prefix-at) <= b->tolerance) { *out = t; return GTY_OK; }
        if (prefix < at) low = t; else high = t;
    }
    return GTY_CAPACITY_EXCEEDED;
}
static gty_status append(dash_builder *b,dash_xy p,unsigned char tag,bool vertex,bool continuous) {
    if (b->points == GTY_SVG_POINTS) return GTY_CAPACITY_EXCEEDED;
    gty_status status = gty_svg_take_work(b->o,1u); if (status != GTY_OK) return status;
    if (!isfinite(p.x) || !isfinite(p.y)) return GTY_CAPACITY_EXCEEDED;
    b->o->dash_points[b->points++] = (gty_svg_point){p.x,p.y,(char)tag,vertex,continuous}; return GTY_OK;
}
static gty_status range(dash_builder *b,unsigned contour,double begin,double end,bool *started) {
    dash_iterator it = iterator(b->source,contour); dash_curve curve; unsigned key; double position = 0.;
    while (next_curve(b->source,&it,&curve,&key)) {
        gty_status status = gty_svg_take_work(b->o,DASH_WORK); if (status != GTY_OK) return status;
        double length = key == UINT_MAX ? b->o->dash_close_lengths[contour] : b->o->dash_lengths[key],next = position+length;
        if (length > 0. && next > begin && position < end) {
            double a = fmax(begin,position),z = fmin(end,next),t0 = 0.,t1 = 1.;
            if (a != position) { status = parameter(b,curve,length,a-position,&t0); if (status != GTY_OK) return status; }
            if (z != next) { status = parameter(b,curve,length,z-position,&t1); if (status != GTY_OK) return status; }
            if (t0 >= t1) return GTY_CAPACITY_EXCEEDED;
            dash_curve left,right;
            if (t1 != 1.) { split(curve,t1,&left,&right); curve = left; }
            if (t0 != 0.) { split(curve,t0/t1,&left,&right); curve = right; }
            bool distinct = false;
            for (unsigned i = 1; i <= curve.degree; ++i) distinct |= curve.p[i].x != curve.p[0].x || curve.p[i].y != curve.p[0].y;
            if (!distinct) return GTY_CAPACITY_EXCEEDED;
            if (!*started) { unsigned source_start = key == UINT_MAX ? it.end : key-curve.degree; status = append(b,curve.p[0],FT_CURVE_TAG_ON,t0 == 0. && b->source.points[source_start].vertex,t0 == 0. && b->source.points[source_start].continuous); if (status != GTY_OK) return status; *started = true; }
            for (unsigned i = 1; i <= curve.degree; ++i) {
                bool endpoint = i == curve.degree && t1 == 1.; unsigned source_end = key == UINT_MAX ? it.start : key;
                status = append(b,curve.p[i],i == curve.degree ? FT_CURVE_TAG_ON : curve.degree == 2u ? FT_CURVE_TAG_CONIC : FT_CURVE_TAG_CUBIC,endpoint && b->source.points[source_end].vertex,endpoint && b->source.points[source_end].continuous); if (status != GTY_OK) return status;
            }
        }
        position = next;
    }
    return GTY_OK;
}
static gty_status tangent(dash_curve c,bool after,double *out) {
    if (after) for (unsigned i = 1; i <= c.degree; ++i) if (distance(c.p[0],c.p[i]) != 0.) { *out = atan2(c.p[i].y-c.p[0].y,c.p[i].x-c.p[0].x); return GTY_OK; }
    if (!after) for (unsigned i = c.degree; i; --i) if (distance(c.p[i-1u],c.p[c.degree]) != 0.) { *out = atan2(c.p[c.degree].y-c.p[i-1u].y,c.p[c.degree].x-c.p[i-1u].x); return GTY_OK; }
    return GTY_CAPACITY_EXCEEDED; /* A positive-length curve lost its direction. */
}
static gty_status point_at(dash_builder *b,unsigned contour,double at,bool after,dash_xy *p,double *angle) {
    double total = b->o->dash_contour_lengths[contour];
    if (b->source.closed[contour]) { if (at == 0. && !after) at = total; else if (at == total && after) at = 0.; }
    dash_iterator it = iterator(b->source,contour); dash_curve curve; unsigned key; double position = 0.;
    while (next_curve(b->source,&it,&curve,&key)) {
        gty_status status = gty_svg_take_work(b->o,DASH_WORK); if (status != GTY_OK) return status;
        double length = key == UINT_MAX ? b->o->dash_close_lengths[contour] : b->o->dash_lengths[key],next = position+length;
        if (length > 0. && (after ? at < next || next == total : at <= next && (at > position || position == 0.))) {
            double t = 0.; status = parameter(b,curve,length,at-position,&t); if (status != GTY_OK) return status;
            dash_curve left,right; split(curve,t,&left,&right); *p = left.p[curve.degree];
            return t == 0. ? tangent(curve,true,angle) : t == 1. ? tangent(curve,false,angle) : tangent(after ? right : left,after,angle);
        }
        position = next;
    }
    if (total != 0.) return GTY_INVALID_DATA;
    unsigned first = contour ? b->source.contours[contour-1u]+1u : 0u;
    /* The entire subpath is genuinely zero-length: SVG defines positive-x direction. */
    *p = (dash_xy){b->source.points[first].x,b->source.points[first].y}; *angle = 0.; return GTY_OK;
}
static gty_status emit(dash_builder *b,unsigned contour,double a,double z,bool wrap,double first_end,bool closed,unsigned cap) {
    if (a == z && !cap) return GTY_OK;
    if (b->contours == GTY_SVG_CONTOURS) return GTY_CAPACITY_EXCEEDED;
    bool started = false; gty_status status;
    if (a == z) {
        dash_xy p,other; gty_svg_cap_directions *directions = &b->o->dash_caps[b->contours];
        status = point_at(b,contour,a,true,&p,&directions->start); if (status != GTY_OK) return status;
        status = point_at(b,contour,a,false,&other,&directions->end); if (status != GTY_OK) return status;
        status = append(b,p,FT_CURVE_TAG_ON,false,false); if (status != GTY_OK) return status;
        status = append(b,p,FT_CURVE_TAG_ON,false,false); if (status != GTY_OK) return status;
    } else {
        status = range(b,contour,a,z,&started); if (status != GTY_OK) return status;
        if (wrap) { status = range(b,contour,0.,first_end,&started); if (status != GTY_OK) return status; }
        if (!started) return GTY_CAPACITY_EXCEEDED;
    }
    b->o->dash_contours[b->contours] = (unsigned short)(b->points-1u); b->o->dash_closed[b->contours++] = closed; return GTY_OK;
}
static gty_status spans(dash_builder *b,unsigned contour,const dash_distance *pattern,unsigned count,dash_distance phase,double uncertainty,unsigned cap) {
    double length = b->o->dash_contour_lengths[contour]; dash_distance offset = phase; unsigned index = 0u,used = 0u;
    while (index < count && compare_distance(offset,pattern[index]) > 0) {
        gty_status status = subtract_distance(offset,pattern[index],uncertainty,&offset); if (status != GTY_OK) return status; ++index;
    }
    if (index == count) return GTY_CAPACITY_EXCEEDED;
    dash_distance remaining; gty_status status = subtract_distance(pattern[index],offset,uncertainty,&remaining); if (status != GTY_OK) return status;
    double position = 0.;
    for (;;) {
        status = gty_svg_take_work(b->o,DASH_WORK); if (status != GTY_OK) return status;
        if (compare_distance(remaining,(dash_distance){0}) < 0) return GTY_CAPACITY_EXCEEDED;
        double step = remaining.scaled > 0. ? length-position : fmin(remaining.finite,length-position),next = position+step;
        if (step > 0. && next == position) return GTY_CAPACITY_EXCEEDED;
        if (!(index&1u)) { if (used == GTY_SVG_CONTOURS) return GTY_CAPACITY_EXCEEDED; b->o->dash_spans[used++] = (gty_svg_dash_span){position,next}; }
        position = next; if (position == length) break;
        index = (index+1u)%count; remaining = pattern[index];
    }
    bool closed = b->source.closed[contour],wrap = closed && used > 1u && b->o->dash_spans[0].start == 0. && b->o->dash_spans[0].end > 0. && b->o->dash_spans[used-1u].end == length && b->o->dash_spans[used-1u].start < length;
    for (unsigned i = wrap ? 1u : 0u; i < used; ++i) {
        gty_svg_dash_span s = b->o->dash_spans[i]; bool last = wrap && i+1u == used;
        status = emit(b,contour,s.start,s.end,last,last ? b->o->dash_spans[0].end : 0.,closed && used == 1u && s.start == 0. && s.end == length,cap); if (status != GTY_OK) return status;
    }
    return GTY_OK;
}
gty_status gty_svg_dash_path(gty_svg_font *o,unsigned node,gty_svg_style style,double pixel_scale,gty_svg_path_view source,gty_svg_path_view *out) {
    const gty_svg_node *n = &o->nodes[node];
    if (!style.dash_count) { *out = source; return GTY_OK; }
    double values[GTY_SVG_DASHES]; bool nonzero = false;
    for (unsigned i = 0u; i < style.dash_count; ++i) {
        gty_status status = gty_svg_dash_length(o,style.dashes[i],values+i); if (status != GTY_OK) return status;
        if (values[i] < 0.) return GTY_INVALID_DATA; nonzero |= values[i] != 0.;
    }
    if (!nonzero) { *out = source; return GTY_OK; } /* Specified all-zero solid. */
    double tolerance = 1./(65536.*pixel_scale*(source.point_count+1u)); if (!isfinite(tolerance) || tolerance <= 0.) return GTY_CAPACITY_EXCEEDED;
    dash_builder b = {o,source,tolerance,0u,0u}; double total;
    gty_status status = measure(&b,&total); if (status != GTY_OK) return status;
    double factor = n->has_path_length && n->path_length != 0. ? total/n->path_length : 1.;
    bool infinite = n->has_path_length && n->path_length == 0.;
    dash_distance pattern[GTY_SVG_DASHES*2u],sum = {0}; unsigned count = style.dash_count*(style.dash_count&1u ? 2u : 1u);
    for (unsigned i = 0; i < count; ++i) {
        unsigned item = i%style.dash_count; double value = values[item]; bool percent = style.dashes[item].percent;
        pattern[i].scaled = infinite && !percent ? value : 0.;
        pattern[i].finite = value == 0. || (infinite && !percent) ? 0. : value*(percent ? 1. : factor);
        if (!isfinite(pattern[i].finite) || pattern[i].finite > 1e12 || (value > 0. && compare_distance(pattern[i],(dash_distance){0}) == 0 && total != 0.)) return GTY_CAPACITY_EXCEEDED;
        status = add_length(&sum.scaled,pattern[i].scaled); if (status != GTY_OK) return status;
        status = add_length(&sum.finite,pattern[i].finite); if (status != GTY_OK) return status;
    }
    if (compare_distance(sum,(dash_distance){0}) == 0) { *out = source; return GTY_OK; }
    if (sum.scaled > 1e12 || sum.finite > 1e12) return GTY_CAPACITY_EXCEEDED;
    gty_svg_dash offset = style.dash_offset;
    double offset_value; status = gty_svg_dash_length(o,offset,&offset_value); if (status != GTY_OK) return status;
    dash_distance resolved = {infinite && !offset.percent ? offset_value : 0.,offset_value == 0. || (infinite && !offset.percent) ? 0. : offset_value*(offset.percent ? 1. : factor)},phase;
    if (!isfinite(resolved.scaled) || fabs(resolved.scaled) > 1e12 || !isfinite(resolved.finite) || fabs(resolved.finite) > 1e12 || (offset_value != 0. && compare_distance(resolved,(dash_distance){0}) == 0 && total != 0.)) return GTY_CAPACITY_EXCEEDED;
    /* Reserve roundoff for the maximum doubled-list sum and phase scan. A
     * nonzero leading residual within this bound has no reliable infinite sign;
     * reject it rather than rounding it to zero or painting an infinite span. */
    double uncertainty = infinite ? (4.*(double)GTY_SVG_DASHES+4.)*DBL_EPSILON*fmax(fabs(resolved.scaled),sum.scaled) : 0.;
    status = distance_phase(resolved,sum,uncertainty,&phase); if (status != GTY_OK) return status;
    for (unsigned c = 0; c < source.contour_count; ++c) {
        unsigned start = c ? source.contours[c-1u]+1u : 0u;
        if (start == source.contours[c] && !source.closed[c]) continue;
        status = spans(&b,c,pattern,count,phase,uncertainty,style.linecap); if (status != GTY_OK) return status;
    }
    *out = (gty_svg_path_view){o->dash_points,o->dash_contours,o->dash_closed,o->dash_caps,b.points,b.contours}; return GTY_OK;
}
