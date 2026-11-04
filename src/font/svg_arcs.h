#ifndef CLEARTTY_SVG_ARCS_H
#define CLEARTTY_SVG_ARCS_H
#include "svg_private.h"

/* Private constructor geometry; svg_parse.c owns parser/style admission.
 * Outputs are by value and unchanged on failure. A point-like curve is absent. */
typedef struct gty_svg_arcs_end { gty_svg_direction tangent; double curvature; bool present; } gty_svg_arcs_end;
typedef struct gty_svg_arcs_side {
    gty_svg_direction start,end,tangent;
    double curvature,sweep; /* Directed outer-edge curvature and signed angle. */
} gty_svg_arcs_side;
typedef struct gty_svg_arcs_plan {
    gty_svg_arcs_side sides[2]; /* Each starts at its own outer edge toward the tip. */
    gty_svg_direction clip_normal;
    double clip_distance;
    int turn;
    bool empty,clipped;
} gty_svg_arcs_plan;
gty_status gty_svg_arcs_endpoint(const gty_svg_point *points,unsigned degree,bool start,gty_svg_arcs_end *out);
/* Coordinates are relative to the join, in stroke-radius units. The optional
 * half-plane keeps dot(normal,X)<=distance. Zero-curvature sides are straight. */
gty_status gty_svg_arcs_make(gty_svg_arcs_end incoming,gty_svg_arcs_end outgoing,double radius,double limit,double tolerance,gty_svg_arcs_plan *out);
/* Append a clockwise polygon with certified circular sagitta <=tolerance/2.
 * tolerance is in radius units; clipping is in the same normalized frame.
 * Caller-owned arrays survive the synchronous call. Counts and the previously
 * occupied prefix are unchanged on failure; unoccupied scratch is unspecified.
 * visits reports bounded sampling/clipping work only on success. */
gty_status gty_svg_arcs_emit(const gty_svg_arcs_plan *plan,gty_svg_direction center,double radius,double tolerance,FT_Outline *out,unsigned point_limit,unsigned contour_limit,unsigned *visits);
#endif
