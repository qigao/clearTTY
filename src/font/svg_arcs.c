#include "svg_arcs.h"
#include <math.h>
#include <float.h>

static const double ARCS_COORDINATES = 1e12;
enum { ARCS_OUTLINE_COORDINATES = 1<<24 };
static gty_svg_direction add(gty_svg_direction a,gty_svg_direction b) { return (gty_svg_direction){a.x+b.x,a.y+b.y}; }
static gty_svg_direction sub(gty_svg_direction a,gty_svg_direction b) { return (gty_svg_direction){a.x-b.x,a.y-b.y}; }
static gty_svg_direction mul(gty_svg_direction a,double b) { return (gty_svg_direction){a.x*b,a.y*b}; }
static gty_svg_direction left(gty_svg_direction a) { return (gty_svg_direction){-a.y,a.x}; }
static double dot(gty_svg_direction a,gty_svg_direction b) { double product = a.y*b.y; return fma(a.x,b.x,product)+fma(a.y,b.y,-product); }
static double length(gty_svg_direction a) { return hypot(a.x,a.y); }
static gty_status cross(gty_svg_direction a,gty_svg_direction b,double *out) { return gty_svg_determinant((gty_svg_matrix){a.x,b.x,a.y,b.y,0,0},out); }
static bool bounded(gty_svg_direction a) { return isfinite(a.x) && isfinite(a.y) && fabs(a.x) <= ARCS_COORDINATES && fabs(a.y) <= ARCS_COORDINATES; }
static gty_svg_direction point(gty_svg_point p) { return (gty_svg_direction){p.x,p.y}; }
static gty_status unit(gty_svg_direction d,gty_svg_direction *out) {
    double n = length(d); if (!isfinite(n) || n == 0.) return GTY_INVALID_DATA;
    gty_svg_direction u = {d.x/n,d.y/n};
    if (!isfinite(u.x) || !isfinite(u.y) || (d.x != 0. && u.x == 0.) || (d.y != 0. && u.y == 0.)) return GTY_CAPACITY_EXCEEDED;
    *out = u; return GTY_OK;
}
gty_status gty_svg_arcs_endpoint(const gty_svg_point *p,unsigned degree,bool start,gty_svg_arcs_end *out) {
    if (degree < 1u || degree > 3u) return GTY_INVALID_DATA;
    for (unsigned i = 0; i <= degree; ++i) if (!bounded(point(p[i]))) return GTY_CAPACITY_EXCEEDED;
    gty_svg_arcs_end end = {0}; gty_svg_direction d = start ? sub(point(p[1]),point(p[0])) : sub(point(p[degree]),point(p[degree-1u]));
    if (d.x == 0. && d.y == 0.) {
        for (unsigned i = 1u; i <= degree; ++i) {
            d = start ? sub(point(p[i]),point(p[0])) : sub(point(p[degree]),point(p[degree-i]));
            if (d.x != 0. || d.y != 0.) break;
        }
        if (d.x == 0. && d.y == 0.) { *out = end; return GTY_OK; }
        for (unsigned i = 1u; i <= degree; ++i) {
            double c; gty_status status = cross(d,sub(point(p[i]),point(p[0])),&c); if (status != GTY_OK) return status;
            if (c != 0.) return GTY_INVALID_DATA;
        }
        gty_status status = unit(d,&end.tangent); if (status != GTY_OK) return status;
    } else {
        gty_status status = unit(d,&end.tangent); if (status != GTY_OK) return status;
        if (degree > 1u) {
            gty_svg_direction adjacent = start ? sub(point(p[2]),point(p[1])) : sub(point(p[degree-2u]),point(p[degree-1u])); double n = length(d);
            gty_svg_direction relative = {adjacent.x/n,adjacent.y/n};
            if (!isfinite(relative.x) || !isfinite(relative.y) || (adjacent.x != 0. && relative.x == 0.) || (adjacent.y != 0. && relative.y == 0.)) return GTY_CAPACITY_EXCEEDED;
            double c; status = cross(end.tangent,relative,&c); if (status != GTY_OK) return status;
            end.curvature = (degree == 2u ? .5 : 2./3.)*c/n;
            if (!isfinite(end.curvature) || (c != 0. && end.curvature == 0.)) return GTY_CAPACITY_EXCEEDED;
        }
    }
    end.present = true; *out = end; return GTY_OK;
}
static gty_status roots(double a,double b,double c,double out[2],unsigned *count) {
    double scale = fmax(fabs(a),fmax(fabs(b),fabs(c))); *count = 0u;
    if (!isfinite(scale)) return GTY_CAPACITY_EXCEEDED;
    if (scale == 0.) return GTY_INVALID_DATA;
    const double before[] = {a,b,c}; a /= scale; b /= scale; c /= scale; const double after[] = {a,b,c};
    for (unsigned i = 0; i < 3u; ++i) if (before[i] != 0. && after[i] == 0.) return GTY_CAPACITY_EXCEEDED;
    if (a == 0.) { if (b != 0.) { out[0] = -c/b; *count = 1u; } }
    else {
        double d = fma(-4.*a,c,b*b); if (!isfinite(d)) return GTY_CAPACITY_EXCEEDED;
        if (d == 0.) { out[0] = -.5*b/a; *count = 1u; }
        else if (d > 0.) {
            /* Exact symmetry must stay symmetric for the forward-tip tie rule.
             * q/a and c/q otherwise round to different absolute distances. */
            if (b == 0.) { out[0] = sqrt(fabs(c))/sqrt(fabs(a)); out[1] = -out[0]; }
            else { double q = -.5*(b+copysign(sqrt(d),b)); out[0] = q/a; out[1] = c/q; }
            *count = 2u;
        }
    }
    for (unsigned i = 0; i < *count; ++i) if (!isfinite(out[i])) return GTY_CAPACITY_EXCEEDED;
    return GTY_OK;
}
static bool residual(gty_svg_direction p,double k,int turn,gty_svg_direction x,double tolerance) {
    double value = fma(k,dot(x,x)-1.,2.*turn*(dot(p,x)-1.)),radius = fabs(turn+k),square = fma(k,value,radius*radius);
    /* Rationalized distance to the circle, not just a first-order residual.
     * k=0 gives the exact line distance without a separate numeric path. */
    return bounded(x) && isfinite(value) && isfinite(square) && square >= 0. && radius > 0. && fabs(value)/(sqrt(square)+radius) <= tolerance;
}
/* Radical-axis coordinates avoid subtracting large circle centers. */
static gty_status intersection(const gty_svg_direction p[2],const double k[2],int turn,gty_svg_direction bisector,bool tangent,double tolerance,gty_svg_direction *out,bool *found) {
    double scale = fmax(fabs(k[0]),fabs(k[1])); *found = false;
    gty_svg_direction n = sub(mul(p[0],k[1]/scale),mul(p[1],k[0]/scale)); double d = k[1]/scale-k[0]/scale,norm = length(n);
    if (!isfinite(norm)) return GTY_CAPACITY_EXCEEDED;
    if (norm == 0.) return d != 0. ? GTY_OK : GTY_INVALID_DATA; /* Concentric, unequal circles. */
    gty_svg_direction normal = mul(n,1./norm),base = mul(normal,d/norm),axis = left(normal); if (!bounded(base)) return GTY_CAPACITY_EXCEEDED;
    unsigned selected = k[0] != 0. ? 0u : 1u; double a = k[selected],b = 2.*turn*dot(p[selected],axis),c = fma(a,dot(base,base)-1.,2.*turn*(dot(p[selected],base)-1.));
    /* Opposing equal-curvature circles have exact reflection symmetry even
     * when normalizing their rotated radical axis rounds a component. */
    if (k[0] == k[1] && p[0].x == -p[1].x && p[0].y == -p[1].y) b = 0.;
    double values[2]; unsigned count;
    if (tangent) { values[0] = -.5*b/a; count = 1u; }
    else { gty_status status = roots(a,b,c,values,&count); if (status != GTY_OK) return status; }
    double best = 0.; gty_svg_direction candidate = {0};
    for (unsigned i = 0; i < count; ++i) {
        gty_svg_direction v = add(base,mul(axis,values[i])); double size = length(v);
        if (!isfinite(size)) return GTY_CAPACITY_EXCEEDED;
        if (i == 0u || size < best || (size == best && dot(v,bisector) > dot(candidate,bisector))) { best = size; candidate = v; }
    }
    if (!count) return GTY_OK;
    if (!residual(p[0],k[0],turn,candidate,tolerance) || !residual(p[1],k[1],turn,candidate,tolerance)) return GTY_CAPACITY_EXCEEDED;
    *out = candidate; *found = true; return GTY_OK;
}
/* Equal-radius adjustment is part of the arcs construction. No failed numeric
 * solve selects a different join: it propagates an error. */
static gty_status adjust(const gty_svg_direction p[2],double k[2],int turn,bool parallel,double tolerance,gty_svg_direction bisector,gty_svg_direction *tip,bool *rectangle) {
    *rectangle = false;
    if (k[0] == 0. || k[1] == 0.) {
        unsigned circle = k[0] != 0. ? 0u : 1u,line = 1u-circle; double q = -(double)turn/k[circle]-1.,r = fabs(q),sign = copysign(1.,q);
        double center_distance = (1.+q)*dot(p[line],p[circle])-1.,distance = fabs(center_distance),denominator = 1.-copysign(1.,center_distance)*sign*dot(p[line],p[circle]);
        if (distance <= r) return GTY_CAPACITY_EXCEEDED;
        if (denominator == 0.) { if (!parallel) return GTY_CAPACITY_EXCEEDED; *rectangle = true; return GTY_OK; }
        double change = (distance-r)/denominator,new_q = sign*(r+change);
        if (!isfinite(change) || change < 0. || !isfinite(new_q) || fabs(new_q) > ARCS_COORDINATES) return GTY_CAPACITY_EXCEEDED;
        k[circle] = -(double)turn/(new_q+1.);
    } else {
        double q[2] = {-(double)turn/k[0]-1.,-(double)turn/k[1]-1.},r[2] = {fabs(q[0]),fabs(q[1])},sign[2] = {copysign(1.,q[0]),copysign(1.,q[1])};
        gty_svg_direction centers[2] = {mul(p[0],1.+q[0]),mul(p[1],1.+q[1])},d = sub(centers[1],centers[0]); double distance = length(d),sum = r[0]+r[1],difference = fabs(r[0]-r[1]);
        bool internal = distance < difference;
        if (!internal && distance <= sum) return GTY_CAPACITY_EXCEEDED;
        /* With opposing tangents and separate circles, both centers recede at
         * exactly the radius growth rate: no finite tangency exists. */
        if (parallel && !internal) { *rectangle = true; return GTY_OK; }
        double direction[2] = {1.,1.},target = sum,rate = 2.;
        if (internal) { direction[r[0] > r[1] ? 0u : 1u] = -1.; target = difference; rate = -2.; }
        gty_svg_direction velocity = sub(mul(p[1],sign[1]*direction[1]),mul(p[0],sign[0]*direction[0]));
        double a = dot(velocity,velocity)-rate*rate,b = 2.*(dot(d,velocity)-target*rate),c = (distance-target)*(distance+target);
        if (a == 0. && b == 0.) { if (!parallel || internal) return GTY_CAPACITY_EXCEEDED; *rectangle = true; return GTY_OK; }
        double values[2],change = 0.; unsigned count; gty_status status = roots(a,b,c,values,&count); if (status != GTY_OK) return status; bool found = false;
        for (unsigned i = 0; i < count; ++i) if (values[i] >= 0. && (!internal || values[i] <= difference*.5) && (!found || values[i] < change)) { change = values[i]; found = true; }
        if (!found) return GTY_CAPACITY_EXCEEDED;
        for (unsigned i = 0; i < 2u; ++i) {
            double next = r[i]+direction[i]*change;
            if (!isfinite(next) || next <= 0. || next > ARCS_COORDINATES) return GTY_CAPACITY_EXCEEDED;
            k[i] = -(double)turn/(1.+sign[i]*next);
        }
    }
    bool found; gty_status status = intersection(p,k,turn,bisector,true,tolerance,tip,&found);
    if (status != GTY_OK) return status;
    return found ? GTY_OK : GTY_CAPACITY_EXCEEDED;
}
static gty_status side(gty_svg_direction start,gty_svg_direction end,gty_svg_direction tangent,double curvature,gty_svg_arcs_side *out) {
    gty_svg_arcs_side edge = {start,end,tangent,curvature,0.}; gty_svg_direction chord = sub(end,start);
    if (curvature != 0. && (chord.x != 0. || chord.y != 0.)) {
        double sine = curvature*dot(chord,tangent),cosine = 1.-curvature*dot(chord,left(tangent));
        edge.sweep = atan2(sine,cosine); if (edge.sweep == 0.) return GTY_CAPACITY_EXCEEDED;
        if ((edge.sweep < 0.) != (curvature < 0.)) edge.sweep += copysign(2.*acos(-1.),curvature);
        if (!isfinite(edge.sweep)) return GTY_CAPACITY_EXCEEDED;
    }
    *out = edge; return GTY_OK;
}
static double sinc(double x) { return x == 0. ? 1. : sin(x)/x; }
static void rectangle(gty_svg_arcs_plan *plan,const gty_svg_direction p[2],gty_svg_direction bisector,double limit) {
    plan->clipped = true; plan->clip_normal = bisector; plan->clip_distance = limit;
    plan->sides[0] = (gty_svg_arcs_side){p[0],add(p[0],mul(bisector,limit)),bisector,0.,0.};
    plan->sides[1] = (gty_svg_arcs_side){p[1],add(p[1],mul(bisector,limit)),bisector,0.,0.};
}
gty_status gty_svg_arcs_make(gty_svg_arcs_end in,gty_svg_arcs_end out,double radius,double limit,double tolerance,gty_svg_arcs_plan *result) {
    if (!isfinite(radius) || !isfinite(limit) || !isfinite(tolerance) || radius <= 0. || limit < 1. || limit > 32767. || tolerance <= 0. || tolerance > 1.) return GTY_INVALID_DATA;
    gty_svg_arcs_plan plan = {0}; if (!in.present || !out.present) { plan.empty = true; *result = plan; return GTY_OK; }
    double in_length = length(in.tangent),out_length = length(out.tangent);
    if (!isfinite(in.curvature) || !isfinite(out.curvature) || !isfinite(in_length) || !isfinite(out_length) || fabs(in_length-1.) > 32.*DBL_EPSILON || fabs(out_length-1.) > 32.*DBL_EPSILON) return GTY_INVALID_DATA;
    double turn; gty_status status = cross(in.tangent,out.tangent,&turn); if (status != GTY_OK) return status;
    if (turn == 0. && dot(in.tangent,out.tangent) > 0.) { plan.empty = true; *result = plan; return GTY_OK; }
    plan.turn = turn < 0. ? -1 : 1; bool parallel = turn == 0.;
    gty_svg_direction p[2] = {mul(left(in.tangent),-(double)plan.turn),mul(left(out.tangent),-(double)plan.turn)},bisector;
    status = unit(dot(in.tangent,out.tangent) < 0. ? sub(in.tangent,out.tangent) : add(p[0],p[1]),&bisector); if (status != GTY_OK) return status;
    double original[2] = {in.curvature,out.curvature},k[2] = {in.curvature*radius,out.curvature*radius};
    for (unsigned i = 0; i < 2u; ++i) {
        if (!isfinite(k[i]) || (original[i] != 0. && k[i] == 0.)) return GTY_CAPACITY_EXCEEDED;
        if (fabs(k[i]) > ARCS_COORDINATES) return GTY_CAPACITY_EXCEEDED;
        double divisor = 1.+plan.turn*k[i];
        if (divisor <= 0. || fabs(k[i]/divisor) > 1.) return GTY_INVALID_DATA;
        if (k[i] != 0. && fabs(k[i]) < 1./ARCS_COORDINATES) return GTY_CAPACITY_EXCEEDED;
    }
    if (k[0] == 0. && k[1] == 0.) {
        double projection = dot(p[0],bisector);
        if (limit*projection < 1.) {
            plan.clipped = true; plan.clip_normal = bisector; plan.clip_distance = limit;
            gty_svg_direction directions[2] = {in.tangent,mul(out.tangent,-1.)};
            for (unsigned i = 0; i < 2u; ++i) {
                double divisor = dot(bisector,directions[i]); if (divisor <= 0.) return GTY_CAPACITY_EXCEEDED;
                gty_svg_direction end = add(p[i],mul(directions[i],(limit-dot(bisector,p[i]))/divisor)); if (!bounded(end)) return GTY_CAPACITY_EXCEEDED;
                plan.sides[i] = (gty_svg_arcs_side){p[i],end,directions[i],0.,0.};
            }
        } else {
            gty_svg_direction tip = mul(bisector,1./projection); if (!bounded(tip)) return GTY_CAPACITY_EXCEEDED;
            plan.sides[0] = (gty_svg_arcs_side){p[0],tip,in.tangent,0.,0.}; plan.sides[1] = (gty_svg_arcs_side){p[1],tip,mul(out.tangent,-1.),0.,0.};
        }
        *result = plan; return GTY_OK;
    }
    gty_svg_direction tip; bool found,rect = false; status = intersection(p,k,plan.turn,bisector,false,tolerance,&tip,&found); if (status != GTY_OK) return status;
    if (!found) { status = adjust(p,k,plan.turn,parallel,tolerance,bisector,&tip,&rect); if (status != GTY_OK) return status; }
    if (rect) { rectangle(&plan,p,bisector,limit); *result = plan; return GTY_OK; }
    status = side(p[0],tip,in.tangent,k[0]/(1.+plan.turn*k[0]),&plan.sides[0]); if (status != GTY_OK) return status;
    status = side(p[1],tip,mul(out.tangent,-1.),-k[1]/(1.+plan.turn*k[1]),&plan.sides[1]); if (status != GTY_OK) return status;
    double along = dot(bisector,tip),normal = dot(left(bisector),tip),square = dot(tip,tip),curvature = 2.*normal/square,arc = 2.*atan2(normal,along),distance;
    if (normal == 0.) { if (along <= 0.) return GTY_INVALID_DATA; distance = along; }
    else { if (!isfinite(curvature) || curvature == 0.) return GTY_CAPACITY_EXCEEDED; distance = fabs(arc/curvature); }
    if (!isfinite(distance)) return GTY_CAPACITY_EXCEEDED;
    if (distance > limit) {
        double angle = curvature*limit; if (curvature != 0. && angle == 0.) return GTY_CAPACITY_EXCEEDED;
        gty_svg_direction n = left(bisector),position = add(mul(bisector,limit*sinc(angle)),mul(n,limit*sin(angle*.5)*sinc(angle*.5)));
        plan.clip_normal = add(mul(bisector,cos(angle)),mul(n,sin(angle))); plan.clip_distance = dot(plan.clip_normal,position);
        if (plan.clip_distance < 0.) { plan.clip_normal = mul(plan.clip_normal,-1.); plan.clip_distance = -plan.clip_distance; }
        if (!bounded(position) || !isfinite(plan.clip_distance)) return GTY_CAPACITY_EXCEEDED;
        plan.clipped = true;
    }
    *result = plan; return GTY_OK;
}
typedef struct arcs_sink {
    FT_Outline *outline;
    gty_svg_direction center,previous;
    double radius,distance;
    unsigned limit,begin,visits;
    const gty_svg_arcs_plan *plan;
} arcs_sink;
static gty_status vertex(arcs_sink *sink,gty_svg_direction p) {
    double x = fma(p.x,sink->radius,sink->center.x),y = fma(p.y,sink->radius,sink->center.y);
    if (!isfinite(x) || !isfinite(y) || fabs(x) > (double)ARCS_OUTLINE_COORDINATES || fabs(y) > (double)ARCS_OUTLINE_COORDINATES) return GTY_CAPACITY_EXCEEDED;
    FT_Vector v = {(FT_Pos)llround(x),(FT_Pos)llround(y)}; FT_Outline *out = sink->outline;
    if ((unsigned)out->n_points > sink->begin && out->points[out->n_points-1].x == v.x && out->points[out->n_points-1].y == v.y) return GTY_OK;
    if ((unsigned)out->n_points == sink->limit) return GTY_CAPACITY_EXCEEDED;
    out->points[out->n_points] = v; out->tags[out->n_points++] = FT_CURVE_TAG_ON; return GTY_OK;
}
static gty_status clipped_vertex(arcs_sink *sink,gty_svg_direction p) {
    ++sink->visits;
    if (!bounded(p)) return GTY_CAPACITY_EXCEEDED;
    if (!sink->plan->clipped) return vertex(sink,p);
    double distance = dot(sink->plan->clip_normal,p)-sink->plan->clip_distance; gty_status status;
    if (!isfinite(distance)) return GTY_CAPACITY_EXCEEDED;
    if ((distance > 0.) != (sink->distance > 0.)) {
        double t = sink->distance/(sink->distance-distance);
        gty_svg_direction crossing = add(sink->previous,mul(sub(p,sink->previous),t));
        status = vertex(sink,crossing); if (status != GTY_OK) return status;
    }
    if (distance <= 0.) { status = vertex(sink,p); if (status != GTY_OK) return status; }
    sink->previous = p; sink->distance = distance; return GTY_OK;
}
static gty_svg_direction arc_point(gty_svg_arcs_side edge,double angle) {
    double distance = angle/edge.curvature;
    return add(edge.start,add(mul(edge.tangent,distance*sinc(angle)),mul(left(edge.tangent),distance*sin(angle*.5)*sinc(angle*.5))));
}
gty_status gty_svg_arcs_emit(const gty_svg_arcs_plan *plan,gty_svg_direction center,double radius,double tolerance,FT_Outline *out,unsigned point_limit,unsigned contour_limit,unsigned *visits) {
    if (!isfinite(radius) || radius <= 0. || !isfinite(tolerance) || tolerance <= 0. || tolerance > 1. || point_limit > GTY_SVG_POINTS || contour_limit > GTY_SVG_CONTOURS) return GTY_INVALID_DATA;
    if ((unsigned)out->n_points > point_limit || (unsigned)out->n_contours > contour_limit) return GTY_CAPACITY_EXCEEDED;
    if (plan->empty) { *visits = 0u; return GTY_OK; }
    unsigned parts[2];
    for (unsigned i = 0; i < 2u; ++i) {
        gty_svg_arcs_side edge = plan->sides[i]; parts[i] = 1u;
        if (edge.curvature != 0. && edge.sweep != 0.) {
            /* Sagitta=2*sin(delta/4)^2/abs(k). This inverse avoids 1-cos
             * cancellation for nearly straight, very large osculating circles.
             * Restrict each chord to a quarter turn even with loose tolerance. */
            double argument = .25*tolerance*fabs(edge.curvature),angle = argument >= .1464466094067262378 ? .5*acos(-1.) : 4.*asin(sqrt(argument));
            if (!isfinite(angle) || angle == 0.) return GTY_CAPACITY_EXCEEDED;
            double count = ceil(fabs(edge.sweep)/angle); if (!isfinite(count) || count > point_limit) return GTY_CAPACITY_EXCEEDED;
            parts[i] = (unsigned)count;
            gty_svg_direction end = arc_point(edge,edge.sweep);
            if (!bounded(end) || length(sub(end,edge.end)) > tolerance*.5) return GTY_CAPACITY_EXCEEDED;
        }
    }
    FT_UShort before = out->n_points;
    arcs_sink sink = {out,center,{0},radius,-plan->clip_distance,point_limit,(unsigned)before,0u,plan};
    gty_status status = clipped_vertex(&sink,(gty_svg_direction){0}); if (status != GTY_OK) goto failed;
    status = clipped_vertex(&sink,plan->sides[0].start); if (status != GTY_OK) goto failed;
    for (unsigned i = 1; i <= parts[0]; ++i) {
        gty_svg_direction p = i == parts[0] ? plan->sides[0].end : arc_point(plan->sides[0],plan->sides[0].sweep*((double)i/parts[0]));
        status = clipped_vertex(&sink,p); if (status != GTY_OK) goto failed;
    }
    status = clipped_vertex(&sink,plan->sides[1].end); if (status != GTY_OK) goto failed;
    for (unsigned i = 1; i <= parts[1]; ++i) {
        gty_svg_direction p = i == parts[1] ? plan->sides[1].start : arc_point(plan->sides[1],plan->sides[1].sweep*(1.-(double)i/parts[1]));
        status = clipped_vertex(&sink,p); if (status != GTY_OK) goto failed;
    }
    status = clipped_vertex(&sink,(gty_svg_direction){0}); if (status != GTY_OK) goto failed;
    if ((unsigned)(out->n_points-before) > 1u && out->points[before].x == out->points[out->n_points-1].x && out->points[before].y == out->points[out->n_points-1].y) --out->n_points;
    if (out->n_points-before < 3) { out->n_points = before; *visits = sink.visits; return GTY_OK; }
    if ((unsigned)out->n_contours == contour_limit) { status = GTY_CAPACITY_EXCEEDED; goto failed; }
    if (plan->turn > 0) for (unsigned i = (unsigned)before,j = (unsigned)out->n_points-1u; i < j; ++i,--j) { FT_Vector swap = out->points[i]; out->points[i] = out->points[j]; out->points[j] = swap; }
    out->contours[out->n_contours++] = (unsigned short)(out->n_points-1u); *visits = sink.visits; return GTY_OK;
failed:
    out->n_points = before; return status;
}
