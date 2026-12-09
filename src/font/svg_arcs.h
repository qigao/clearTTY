#ifndef CLEARTTY_SVG_ARCS_H
#define CLEARTTY_SVG_ARCS_H
#include "svg_private.h"

/* Private constructor geometry; svg_parse.c owns parser/style admission.
 * Outputs are by value and unchanged on failure. A point-like curve is absent. */
typedef struct svg_arcs_end { svg_direction tangent; double curvature; bool present; } svg_arcs_end;
typedef struct svg_arcs_side {
    svg_direction start,end,tangent;
    double curvature,sweep; /* Directed outer-edge curvature and signed angle. */
} svg_arcs_side;
typedef struct svg_arcs_plan {
    svg_arcs_side sides[2]; /* Each starts at its own outer edge toward the tip. */
    svg_direction clip_normal;
    double clip_distance;
    int turn;
    bool empty,clipped;
} svg_arcs_plan;
cleartty_status svg_arcs_endpoint(const svg_point *points,unsigned degree,bool start,svg_arcs_end *out);
/* Coordinates are relative to the join, in stroke-radius units. The optional
 * half-plane keeps dot(normal,X)<=distance. Zero-curvature sides are straight. */
cleartty_status svg_arcs_make(svg_arcs_end incoming,svg_arcs_end outgoing,double radius,double limit,double tolerance,svg_arcs_plan *out);
/* Append a clockwise polygon with certified circular sagitta <=tolerance/2.
 * tolerance is in radius units; clipping is in the same normalized frame.
 * Caller-owned arrays survive the synchronous call. Counts and the previously
 * occupied prefix are unchanged on failure; unoccupied scratch is unspecified.
 * visits reports bounded sampling/clipping work only on success. */
cleartty_status svg_arcs_emit(const svg_arcs_plan *plan,svg_direction center,double radius,double tolerance,FT_Outline *out,unsigned point_limit,unsigned contour_limit,unsigned *visits);
#endif
