#include "colr_internal.h"
#include "colr_blend_internal.h"
#include "../common/allocation_internal.h"
#include <cleartty/render.h>
#include FT_COLOR_H
#include FT_OUTLINE_H
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <limits.h>

enum { GTY_COLR_DEPTH = 32, GTY_COLR_VISITS = 1024, GTY_COLR_CLIPS = 16,
       GTY_COLR_MASKS = GTY_COLR_CLIPS * GTY_CELL_MAX_COLOR_LAYERS,
       GTY_COLR_MASK_BYTES = 64 * 1024 * 1024, GTY_COLR_GLYPH_WORK = 64 * 1024 * 1024,
       GTY_COLR_STOPS = 64, GTY_COLR_SOLID = 0, GTY_COLR_CLIP = 1,
       GTY_COLR_COMPOSITE = 2, GTY_COLR_GRADIENT = 3,
       GTY_COLR_LINEAR = 0, GTY_COLR_RADIAL = 1, GTY_COLR_SWEEP = 2 };
typedef struct gty_colr_transform { double xx, xy, yx, yy, dx, dy; } gty_colr_transform;
typedef struct gty_colr_bounds { int left, bottom, right, top; bool ink, infinite; } gty_colr_bounds;
typedef struct gty_colr_mask {
    bool box;
    uint32_t glyph;
    gty_colr_transform transform;
    FT_Vector corners[4];
    gty_colr_bounds bounds;
} gty_colr_mask;
typedef struct gty_colr_value { double v[5]; } gty_colr_value; /* fixed premul RGB/alpha, foreground weight */
typedef struct gty_colr_stop { double offset; gty_colr_value color; } gty_colr_stop;
typedef struct gty_colr_gradient {
    double x, y, offset; /* Parameter at pixel center: x*px+y*py+offset. */
    gty_colr_transform inverse;
    double cx, cy, dx, dy, radius, dr, quadratic;
    double start_angle, angle_span;
    unsigned geometry;
    unsigned count;
    FT_PaintExtend extend;
    bool empty, foreground;
    gty_colr_stop stops[GTY_COLR_STOPS];
} gty_colr_gradient;
typedef struct gty_colr_node {
    unsigned kind, source, backdrop, mask;
    FT_Composite_Mode mode;
    gty_colr_value color;
    gty_colr_bounds bounds;
    bool foreground, runtime;
} gty_colr_node;
typedef struct gty_colr_plan {
    FT_Face face;
    const gty_colr_directory *directory;
    FT_Color *palette;
    unsigned palette_entries, count, mask_count, leaves, visits, gradient_count, gradient_work, blend_work;
    bool fixed, foreground;
    double sx, sy;
    FT_OpaquePaint active[GTY_COLR_DEPTH];
    gty_colr_mask masks[GTY_COLR_MASKS];
    gty_colr_node nodes[GTY_COLR_VISITS];
    gty_colr_gradient gradients[GTY_CELL_MAX_COLOR_LAYERS];
} gty_colr_plan;

static double gty_colr_linearize(unsigned value) {
    double c = value/255.; return c <= .04045 ? c/12.92 : pow((c+.055)/1.055,2.4);
}
static gty_status gty_colr_color(gty_colr_plan *plan, FT_ColorIndex index, bool quantize, gty_colr_value *out) {
    if (index.alpha < 0 || index.alpha > 16384 || (index.palette_index != 0xffffu && index.palette_index >= plan->palette_entries))
        return GTY_INVALID_DATA;
    bool foreground = index.palette_index == 0xffffu;
    FT_Color color = foreground ? (FT_Color){255u,255u,255u,255u} : plan->palette[index.palette_index];
    double alpha = color.alpha/255.*index.alpha/16384.;
    if (quantize) alpha = round(alpha*255.)/255.;
    *out = (gty_colr_value){{0}};
    if (foreground) { out->v[4] = alpha; plan->foreground = true; }
    else {
        *out = (gty_colr_value){{gty_colr_linearize(color.red)*alpha,gty_colr_linearize(color.green)*alpha,
            gty_colr_linearize(color.blue)*alpha,alpha,0.}};
        plan->fixed = true;
    }
    return GTY_OK;
}

static gty_colr_transform gty_colr_identity(void) { return (gty_colr_transform){1.,0.,0.,1.,0.,0.}; }
static gty_status gty_colr_multiply(gty_colr_transform a, gty_colr_transform b, gty_colr_transform *out) {
    *out = (gty_colr_transform){a.xx*b.xx+a.xy*b.yx,a.xx*b.xy+a.xy*b.yy,
        a.yx*b.xx+a.yy*b.yx,a.yx*b.xy+a.yy*b.yy,a.xx*b.dx+a.xy*b.dy+a.dx,a.yx*b.dx+a.yy*b.dy+a.dy};
    return isfinite(out->xx) && isfinite(out->xy) && isfinite(out->yx) && isfinite(out->yy) &&
        isfinite(out->dx) && isfinite(out->dy) ? GTY_OK : GTY_CAPACITY_EXCEEDED;
}
static void gty_colr_center(gty_colr_transform *m, double x, double y) {
    m->dx = x-m->xx*x-m->xy*y; m->dy = y-m->yx*x-m->yy*y;
}
static gty_status gty_colr_point(const gty_colr_plan *plan, gty_colr_transform m, FT_Vector *point) {
    double x = m.xx*(double)point->x+m.xy*(double)point->y*plan->sx/plan->sy+m.dx*plan->sx;
    double y = m.yx*(double)point->x*plan->sy/plan->sx+m.yy*(double)point->y+m.dy*plan->sy;
    if (!isfinite(x) || !isfinite(y) || x < INT16_MIN*64. || x > INT16_MAX*64. || y < INT16_MIN*64. || y > INT16_MAX*64.)
        return GTY_CAPACITY_EXCEEDED;
    point->x = (FT_Pos)round(x); point->y = (FT_Pos)round(y); return GTY_OK;
}
static gty_status gty_colr_node_add(gty_colr_plan *plan, gty_colr_node node, unsigned *out) {
    if (plan->count == GTY_COLR_VISITS) return GTY_CAPACITY_EXCEEDED;
    if (node.kind == GTY_COLR_GRADIENT) node.foreground = plan->gradients[node.source].foreground;
    if (node.kind == GTY_COLR_CLIP) { node.foreground = plan->nodes[node.source].foreground; node.runtime = plan->nodes[node.source].runtime; }
    if (node.kind == GTY_COLR_COMPOSITE) {
        node.foreground = plan->nodes[node.source].foreground || plan->nodes[node.backdrop].foreground;
        node.runtime = plan->nodes[node.source].runtime || plan->nodes[node.backdrop].runtime || (node.mode > FT_COLR_COMPOSITE_XOR && node.foreground);
    }
    *out = plan->count; plan->nodes[plan->count++] = node; return GTY_OK;
}
static gty_status gty_colr_mask_add(gty_colr_plan *plan, gty_colr_mask mask, unsigned *out) {
    if (plan->mask_count == GTY_COLR_MASKS) return GTY_CAPACITY_EXCEEDED;
    *out = plan->mask_count; plan->masks[plan->mask_count++] = mask; return GTY_OK;
}
static gty_status gty_colr_colorline_add(gty_colr_plan *plan, FT_ColorLine line, unsigned *out) {
    if (++plan->leaves > GTY_CELL_MAX_COLOR_LAYERS) return GTY_CAPACITY_EXCEEDED;
    FT_ColorStopIterator iterator = line.color_stop_iterator;
    if ((unsigned)line.extend > FT_COLR_PAINT_EXTEND_REFLECT) return GTY_INVALID_DATA;
    if (iterator.num_color_stops > GTY_COLR_STOPS) return GTY_CAPACITY_EXCEEDED;
    *out = plan->gradient_count++;
    gty_colr_gradient *gradient = &plan->gradients[*out];
    gradient->count = iterator.num_color_stops; gradient->extend = line.extend; plan->gradient_work += 7u;
    for (unsigned i = 0u; i < gradient->count; ++i) {
        FT_ColorStop stop; gty_colr_stop entry;
        if (!FT_Get_Colorline_Stops(plan->face,&stop,&iterator)) return GTY_INVALID_DATA;
        entry.offset = (double)stop.stop_offset/65536.;
        gty_status status = gty_colr_color(plan,stop.color,false,&entry.color); if (status != GTY_OK) return status;
        if (stop.color.palette_index == 0xffffu) gradient->foreground = true;
        /* Stable insertion keeps the specified first/last color at duplicate offsets. */
        unsigned position = i;
        while (position != 0u && gradient->stops[position-1u].offset > entry.offset) {
            gradient->stops[position] = gradient->stops[position-1u]; --position;
        }
        gradient->stops[position] = entry;
    }
    gradient->empty = gradient->count == 0u ||
        (gradient->count > 1u && gradient->extend != FT_COLR_PAINT_EXTEND_PAD &&
         gradient->stops[0].offset == gradient->stops[gradient->count-1u].offset);
    return GTY_OK;
}
static gty_status gty_colr_linear_add(gty_colr_plan *plan, FT_PaintLinearGradient paint, gty_colr_transform m, unsigned *out) {
    gty_status status = gty_colr_colorline_add(plan,paint.colorline,out); if (status != GTY_OK) return status;
    gty_colr_gradient *gradient = &plan->gradients[*out];
    FT_Vector points[] = {paint.p0,paint.p1,paint.p2}; double x[3],y[3];
    for (unsigned i = 0u; i < 3u; ++i) {
        double px = (double)points[i].x/65536., py = (double)points[i].y/65536.;
        x[i] = (m.xx*px+m.xy*py+m.dx)*plan->sx/64.;
        y[i] = (m.yx*px+m.yy*py+m.dy)*plan->sy/64.;
        if (!isfinite(x[i]) || !isfinite(y[i]) || x[i] < INT16_MIN || x[i] > INT16_MAX || y[i] < INT16_MIN || y[i] > INT16_MAX)
            return GTY_CAPACITY_EXCEEDED;
    }
    double ux = x[1]-x[0], uy = y[1]-y[0], vx = x[2]-x[0], vy = y[2]-y[0];
    double determinant = ux*vy-uy*vx;
    /* COLR permits an implementation-defined near-parallel threshold. */
    gradient->empty = gradient->empty || fabs(determinant) <= 1e-12*hypot(ux,uy)*hypot(vx,vy);
    if (!gradient->empty) {
        gradient->x = vy/determinant; gradient->y = -vx/determinant;
        gradient->offset = -gradient->x*x[0]-gradient->y*y[0];
    }
    return GTY_OK;
}
static gty_status gty_colr_inverse(const gty_colr_transform *device, gty_colr_transform *inverse, bool *singular) {
    double scale = fmax(fmax(fabs(device->xx),fabs(device->xy)),fmax(fabs(device->yx),fabs(device->yy)));
    if (!isfinite(scale) || !isfinite(device->dx) || !isfinite(device->dy)) return GTY_CAPACITY_EXCEEDED;
    if (scale == 0.) { *singular = true; return GTY_OK; }
    double a = device->xx/scale, b = device->xy/scale, c = device->yx/scale, d = device->yy/scale;
    double determinant = a*d-b*c;
    *singular = fabs(determinant) <= 1e-12*hypot(a,b)*hypot(c,d);
    if (*singular) return GTY_OK;
    *inverse = (gty_colr_transform){d/determinant/scale,-b/determinant/scale,-c/determinant/scale,a/determinant/scale,0.,0.};
    inverse->dx = -inverse->xx*device->dx-inverse->xy*device->dy;
    inverse->dy = -inverse->yx*device->dx-inverse->yy*device->dy;
    return isfinite(inverse->xx) && isfinite(inverse->xy) && isfinite(inverse->yx) &&
        isfinite(inverse->yy) && isfinite(inverse->dx) && isfinite(inverse->dy) ? GTY_OK : GTY_CAPACITY_EXCEEDED;
}
static gty_status gty_colr_radial_add(gty_colr_plan *plan, FT_PaintRadialGradient paint, gty_colr_transform m, unsigned *out) {
    gty_status status = gty_colr_colorline_add(plan,paint.colorline,out); if (status != GTY_OK) return status;
    gty_colr_gradient *gradient = &plan->gradients[*out];
    gradient->geometry = GTY_COLR_RADIAL; plan->gradient_work += 16u;
    gradient->cx = (double)paint.c0.x/65536.; gradient->cy = (double)paint.c0.y/65536.;
    gradient->dx = (double)paint.c1.x/65536.-gradient->cx; gradient->dy = (double)paint.c1.y/65536.-gradient->cy;
    gradient->radius = (double)paint.r0/65536.; gradient->dr = (double)paint.r1/65536.-gradient->radius;
    gradient->quadratic = gradient->dx*gradient->dx+gradient->dy*gradient->dy-gradient->dr*gradient->dr;
    gty_colr_transform device = {m.xx*plan->sx/64.,m.xy*plan->sx/64.,m.yx*plan->sy/64.,m.yy*plan->sy/64.,m.dx*plan->sx/64.,m.dy*plan->sy/64.};
    for (unsigned i = 0u; i < 2u; ++i) {
        double cx = gradient->cx+(i == 0u ? 0. : gradient->dx), cy = gradient->cy+(i == 0u ? 0. : gradient->dy);
        double radius = fabs(gradient->radius+(i == 0u ? 0. : gradient->dr));
        double x = device.xx*cx+device.xy*cy+device.dx, y = device.yx*cx+device.yy*cy+device.dy;
        double rx = hypot(device.xx,device.xy)*radius, ry = hypot(device.yx,device.yy)*radius;
        if (!isfinite(x) || !isfinite(y) || !isfinite(rx) || !isfinite(ry) ||
            x-rx < INT16_MIN || x+rx > INT16_MAX || y-ry < INT16_MIN || y+ry > INT16_MAX) return GTY_CAPACITY_EXCEEDED;
    }
    bool singular;
    status = gty_colr_inverse(&device,&gradient->inverse,&singular); if (status != GTY_OK) return status;
    gradient->empty = gradient->empty ||
        (gradient->dx == 0. && gradient->dy == 0. && gradient->dr == 0.) ||
        (gradient->dr == 0. && gradient->radius <= 0.) ||
        singular;
    if (!gradient->empty) {
        gty_colr_transform *inverse = &gradient->inverse;
        /* Admit the existing signed16-bit pixel domain only if the quadratic's
         * coefficient/discriminant arithmetic stays finite throughout it.
         * Extremely small invertible transforms must fail before evaluation. */
        double qx = (fabs(inverse->xx)+fabs(inverse->xy))*32768.+fabs(inverse->dx-gradient->cx);
        double qy = (fabs(inverse->yx)+fabs(inverse->yy))*32768.+fabs(inverse->dy-gradient->cy);
        double b = 2.*(qx*fabs(gradient->dx)+qy*fabs(gradient->dy)+fabs(gradient->radius*gradient->dr));
        double c = qx*qx+qy*qy+gradient->radius*gradient->radius;
        if (!isfinite(b*b+4.*fabs(gradient->quadratic)*c)) return GTY_CAPACITY_EXCEEDED;
    }
    return GTY_OK;
}
static gty_status gty_colr_sweep_add(gty_colr_plan *plan, FT_PaintSweepGradient paint, gty_colr_transform m, unsigned *out) {
    gty_status status = gty_colr_colorline_add(plan,paint.colorline,out); if (status != GTY_OK) return status;
    gty_colr_gradient *gradient = &plan->gradients[*out];
    gradient->geometry = GTY_COLR_SWEEP; plan->gradient_work += 16u;
    gradient->cx = (double)paint.center.x/65536.; gradient->cy = (double)paint.center.y/65536.;
    /* The matching FT decoder preserves COLR's +1 half-turn encoding bias. */
    const double pi = 3.14159265358979323846;
    gradient->start_angle = ((double)paint.start_angle/65536.+1.)*pi;
    gradient->angle_span = ((double)paint.end_angle/65536.-(double)paint.start_angle/65536.)*pi;
    gty_colr_transform device = {m.xx*plan->sx/64.,m.xy*plan->sx/64.,m.yx*plan->sy/64.,m.yy*plan->sy/64.,m.dx*plan->sx/64.,m.dy*plan->sy/64.};
    double x = device.xx*gradient->cx+device.xy*gradient->cy+device.dx;
    double y = device.yx*gradient->cx+device.yy*gradient->cy+device.dy;
    if (!isfinite(x) || !isfinite(y) || x < INT16_MIN || x > INT16_MAX || y < INT16_MIN || y > INT16_MAX) return GTY_CAPACITY_EXCEEDED;
    bool singular;
    status = gty_colr_inverse(&device,&gradient->inverse,&singular); if (status != GTY_OK) return status;
    gradient->empty = gradient->empty || singular || (gradient->angle_span == 0. && gradient->extend != FT_COLR_PAINT_EXTEND_PAD);
    if (!gradient->empty) {
        const gty_colr_transform *inverse = &gradient->inverse;
        double qx = (fabs(inverse->xx)+fabs(inverse->xy))*32768.+fabs(inverse->dx-gradient->cx);
        double qy = (fabs(inverse->yx)+fabs(inverse->yy))*32768.+fabs(inverse->dy-gradient->cy);
        if (!isfinite(qx) || !isfinite(qy)) return GTY_CAPACITY_EXCEEDED;
    }
    return GTY_OK;
}
static gty_status gty_colr_walk(gty_colr_plan *, FT_OpaquePaint, gty_colr_transform, unsigned, unsigned, unsigned *);
static gty_status gty_colr_glyph(gty_colr_plan *plan, uint32_t glyph, gty_colr_transform m,
    unsigned depth, unsigned clip_depth, unsigned *out) {
    FT_OpaquePaint root = {0}; FT_ClipBox box;
    if (glyph >= (uint32_t)plan->face->num_glyphs || !gty_colr_directory_has(plan->directory,glyph) ||
        !FT_Get_Color_Glyph_Paint(plan->face,glyph,FT_COLOR_NO_ROOT_TRANSFORM,&root)) return GTY_INVALID_DATA;
    FT_Set_Transform(plan->face,NULL,NULL);
    bool has_box = FT_Get_Color_Glyph_ClipBox(plan->face,glyph,&box) != 0;
    if (has_box != gty_colr_directory_has_clip(plan->directory,glyph)) return GTY_INVALID_DATA;
    unsigned mask = 0u;
    if (has_box) {
        if (clip_depth == GTY_COLR_CLIPS) return GTY_CAPACITY_EXCEEDED;
        gty_colr_mask clip = {0}; clip.box = true;
        clip.corners[0] = box.bottom_left; clip.corners[1] = box.bottom_right;
        clip.corners[2] = box.top_right; clip.corners[3] = box.top_left;
        for (unsigned i = 0u; i < 4u; ++i) {
            gty_status status = gty_colr_point(plan,m,&clip.corners[i]); if (status != GTY_OK) return status;
        }
        gty_status status = gty_colr_mask_add(plan,clip,&mask); if (status != GTY_OK) return status;
    }
    unsigned child;
    gty_status status = gty_colr_walk(plan,root,m,depth,clip_depth+(has_box ? 1u : 0u),&child);
    if (status != GTY_OK) return status;
    if (!has_box) { *out = child; return GTY_OK; }
    gty_colr_node node = {0}; node.kind = GTY_COLR_CLIP; node.source = child; node.mask = mask;
    return gty_colr_node_add(plan,node,out);
}
static gty_status gty_colr_walk(gty_colr_plan *plan, FT_OpaquePaint opaque, gty_colr_transform m,
    unsigned depth, unsigned clip_depth, unsigned *out) {
    FT_COLR_Paint paint;
    if (opaque.p == NULL) return GTY_INVALID_DATA;
    if (depth == GTY_COLR_DEPTH || ++plan->visits > GTY_COLR_VISITS) return GTY_CAPACITY_EXCEEDED;
    for (unsigned i = 0u; i < depth; ++i)
        if (plan->active[i].p == opaque.p && plan->active[i].insert_root_transform == opaque.insert_root_transform) return GTY_INVALID_DATA;
    plan->active[depth] = opaque;
    if (!FT_Get_Paint(plan->face,opaque,&paint)) return GTY_INVALID_DATA;
    gty_colr_node node = {0};
    if (paint.format == FT_COLR_PAINTFORMAT_SOLID) {
        if (++plan->leaves > GTY_CELL_MAX_COLOR_LAYERS) return GTY_CAPACITY_EXCEEDED;
        gty_status status = gty_colr_color(plan,paint.u.solid.color,true,&node.color); if (status != GTY_OK) return status;
        node.foreground = paint.u.solid.color.palette_index == 0xffffu;
        return gty_colr_node_add(plan,node,out);
    }
    if (paint.format == FT_COLR_PAINTFORMAT_LINEAR_GRADIENT) {
        node.kind = GTY_COLR_GRADIENT;
        gty_status status = gty_colr_linear_add(plan,paint.u.linear_gradient,m,&node.source);
        return status == GTY_OK ? gty_colr_node_add(plan,node,out) : status;
    }
    if (paint.format == FT_COLR_PAINTFORMAT_RADIAL_GRADIENT) {
        node.kind = GTY_COLR_GRADIENT;
        gty_status status = gty_colr_radial_add(plan,paint.u.radial_gradient,m,&node.source);
        return status == GTY_OK ? gty_colr_node_add(plan,node,out) : status;
    }
    if (paint.format == FT_COLR_PAINTFORMAT_SWEEP_GRADIENT) {
        node.kind = GTY_COLR_GRADIENT;
        gty_status status = gty_colr_sweep_add(plan,paint.u.sweep_gradient,m,&node.source);
        return status == GTY_OK ? gty_colr_node_add(plan,node,out) : status;
    }
    if (paint.format == FT_COLR_PAINTFORMAT_COLR_LAYERS) {
        FT_LayerIterator iterator = paint.u.colr_layers.layer_iterator;
        if (iterator.num_layers == 0u) return GTY_INVALID_DATA;
        if (iterator.num_layers > GTY_COLR_VISITS) return GTY_CAPACITY_EXCEEDED;
        unsigned combined = 0u;
        for (FT_UInt i = 0u, count = iterator.num_layers; i < count; ++i) {
            FT_OpaquePaint child = {0}; unsigned current;
            if (!FT_Get_Paint_Layers(plan->face,&iterator,&child)) return GTY_INVALID_DATA;
            gty_status status = gty_colr_walk(plan,child,m,depth+1u,clip_depth,&current); if (status != GTY_OK) return status;
            if (i == 0u) combined = current;
            else {
                node.kind = GTY_COLR_COMPOSITE; node.mode = FT_COLR_COMPOSITE_SRC_OVER; node.source = current; node.backdrop = combined;
                status = gty_colr_node_add(plan,node,&combined); if (status != GTY_OK) return status;
            }
        }
        *out = combined; return GTY_OK;
    }
    if (paint.format == FT_COLR_PAINTFORMAT_GLYPH) {
        if (paint.u.glyph.glyphID >= (FT_UInt)plan->face->num_glyphs) return GTY_INVALID_DATA;
        if (clip_depth == GTY_COLR_CLIPS) return GTY_CAPACITY_EXCEEDED;
        gty_colr_mask clip = {0}; clip.glyph = paint.u.glyph.glyphID; clip.transform = m;
        unsigned mask, child;
        gty_status status = gty_colr_mask_add(plan,clip,&mask);
        if (status != GTY_OK) return status;
        status = gty_colr_walk(plan,paint.u.glyph.paint,m,depth+1u,clip_depth+1u,&child);
        if (status != GTY_OK) return status;
        node.kind = GTY_COLR_CLIP; node.source = child; node.mask = mask; return gty_colr_node_add(plan,node,out);
    }
    if (paint.format == FT_COLR_PAINTFORMAT_COLR_GLYPH)
        return gty_colr_glyph(plan,paint.u.colr_glyph.glyphID,m,depth+1u,clip_depth,out);
    if (paint.format == FT_COLR_PAINTFORMAT_COMPOSITE) {
        FT_PaintComposite composite = paint.u.composite;
        if ((unsigned)composite.composite_mode >= FT_COLR_COMPOSITE_MAX) return GTY_INVALID_DATA;
        node.kind = GTY_COLR_COMPOSITE; node.mode = composite.composite_mode;
        gty_status status = gty_colr_walk(plan,composite.source_paint,m,depth+1u,clip_depth,&node.source);
        if (status == GTY_OK) status = gty_colr_walk(plan,composite.backdrop_paint,m,depth+1u,clip_depth,&node.backdrop);
        if (status != GTY_OK) return status;
        if (node.mode > FT_COLR_COMPOSITE_XOR) {
            plan->blend_work += 64u;
        }
        return gty_colr_node_add(plan,node,out);
    }
    gty_colr_transform local = gty_colr_identity(), next; FT_OpaquePaint child;
    if (paint.format == FT_COLR_PAINTFORMAT_TRANSFORM) {
        FT_Affine23 a = paint.u.transform.affine;
        local = (gty_colr_transform){(double)a.xx/65536.,(double)a.xy/65536.,(double)a.yx/65536.,(double)a.yy/65536.,(double)a.dx/65536.,(double)a.dy/65536.}; child = paint.u.transform.paint;
    } else if (paint.format == FT_COLR_PAINTFORMAT_TRANSLATE) {
        local.dx = (double)paint.u.translate.dx/65536.; local.dy = (double)paint.u.translate.dy/65536.; child = paint.u.translate.paint;
    } else if (paint.format == FT_COLR_PAINTFORMAT_SCALE) {
        local.xx = (double)paint.u.scale.scale_x/65536.; local.yy = (double)paint.u.scale.scale_y/65536.;
        gty_colr_center(&local,(double)paint.u.scale.center_x/65536.,(double)paint.u.scale.center_y/65536.); child = paint.u.scale.paint;
    } else if (paint.format == FT_COLR_PAINTFORMAT_ROTATE) {
        double angle = (double)paint.u.rotate.angle/65536.*3.14159265358979323846;
        local.xx = local.yy = cos(angle); local.xy = -sin(angle); local.yx = sin(angle);
        gty_colr_center(&local,(double)paint.u.rotate.center_x/65536.,(double)paint.u.rotate.center_y/65536.); child = paint.u.rotate.paint;
    } else if (paint.format == FT_COLR_PAINTFORMAT_SKEW) {
        local.xy = -tan((double)paint.u.skew.x_skew_angle/65536.*3.14159265358979323846);
        local.yx = tan((double)paint.u.skew.y_skew_angle/65536.*3.14159265358979323846);
        gty_colr_center(&local,(double)paint.u.skew.center_x/65536.,(double)paint.u.skew.center_y/65536.); child = paint.u.skew.paint;
    } else return GTY_INVALID_DATA;
    gty_status status = gty_colr_multiply(m,local,&next);
    return status == GTY_OK ? gty_colr_walk(plan,child,next,depth+1u,clip_depth,out) : status;
}
static gty_status gty_colr_outline(gty_colr_plan *plan, const gty_colr_mask *clip,
    FT_Outline *out, FT_Vector *points, FT_Byte *tags, FT_UShort *contour) {
    if (clip->box) {
        memcpy(points,clip->corners,4u*sizeof(points[0]));
        for (unsigned i = 0u; i < 4u; ++i) tags[i] = FT_CURVE_TAG_ON;
        *contour = 3; *out = (FT_Outline){1,4,points,tags,contour,0}; return GTY_OK;
    }
    FT_Set_Transform(plan->face,NULL,NULL);
    FT_Error error = FT_Load_Glyph(plan->face,clip->glyph,FT_LOAD_NO_BITMAP|FT_LOAD_NO_HINTING|FT_LOAD_IGNORE_TRANSFORM);
    if (error != 0) return error == FT_Err_Out_Of_Memory ? GTY_OUT_OF_MEMORY : GTY_INVALID_DATA;
    if (plan->face->glyph->format != FT_GLYPH_FORMAT_OUTLINE) return GTY_INVALID_DATA;
    *out = plan->face->glyph->outline;
    for (int i = 0; i < out->n_points; ++i) { gty_status status = gty_colr_point(plan,clip->transform,&out->points[i]); if (status != GTY_OK) return status; }
    return GTY_OK;
}
static gty_colr_bounds gty_colr_outline_bounds(const FT_Outline *outline) {
    FT_BBox box; if (outline->n_points == 0) return (gty_colr_bounds){0};
    FT_Outline_Get_CBox(outline,&box);
    gty_colr_bounds bounds = {(int)floor((double)box.xMin/64.),(int)floor((double)box.yMin/64.),(int)ceil((double)box.xMax/64.),(int)ceil((double)box.yMax/64.),true,false};
    bounds.ink = bounds.left < bounds.right && bounds.bottom < bounds.top; return bounds;
}
static gty_colr_bounds gty_colr_intersect(gty_colr_bounds a, gty_colr_bounds b) {
    if (!a.ink || !b.ink) return (gty_colr_bounds){0};
    if (a.infinite) return b;
    if (b.infinite) return a;
    if (b.left > a.left) a.left = b.left;
    if (b.bottom > a.bottom) a.bottom = b.bottom;
    if (b.right < a.right) a.right = b.right;
    if (b.top < a.top) a.top = b.top;
    a.ink = a.left < a.right && a.bottom < a.top; return a;
}
static gty_colr_bounds gty_colr_union(gty_colr_bounds a, gty_colr_bounds b) {
    if (!a.ink) return b;
    if (!b.ink) return a;
    if (a.infinite || b.infinite) return (gty_colr_bounds){0,0,0,0,true,true};
    if (b.left < a.left) a.left = b.left;
    if (b.bottom < a.bottom) a.bottom = b.bottom;
    if (b.right > a.right) a.right = b.right;
    if (b.top > a.top) a.top = b.top;
    return a;
}
typedef struct gty_colr_spans { uint8_t *mask; uint32_t width,height; int left,top; gty_status status; } gty_colr_spans;
static void gty_colr_span(int y, int count, const FT_Span *spans, void *context) {
    gty_colr_spans *out = context; if (out->status != GTY_OK) return;
    int row = out->top-1-y;
    if (row < 0 || (uint32_t)row >= out->height) { out->status = GTY_INVALID_STATE; return; }
    for (int i = 0; i < count; ++i) {
        int x = spans[i].x-out->left;
        if (x < 0 || (uint32_t)x > out->width || spans[i].len > out->width-(uint32_t)x) { out->status = GTY_INVALID_STATE; return; }
        memset(out->mask+(size_t)row*out->width+(uint32_t)x,spans[i].coverage,spans[i].len);
    }
}
static gty_colr_value gty_colr_colorline_sample(const gty_colr_gradient *gradient, double t) {
    const gty_colr_stop *stops = gradient->stops;
    if (gradient->count == 1u) return stops[0].color;
    double first = stops[0].offset, last = stops[gradient->count-1u].offset;
    if (gradient->extend != FT_COLR_PAINT_EXTEND_PAD && (t < first || t > last)) {
        double span = last-first;
        if (gradient->extend == FT_COLR_PAINT_EXTEND_REFLECT) {
            double position = fmod(t-first,2.*span); if (position < 0.) position += 2.*span;
            t = first+(position <= span ? position : 2.*span-position);
        } else if (t > last) {
            double position = fmod(t-last,span); t = position == 0. ? last : first+position;
        } else {
            double position = fmod(first-t,span); t = position == 0. ? first : last-position;
        }
    }
    if (t < first) return stops[0].color;
    if (t >= last) return stops[gradient->count-1u].color;
    unsigned left = 0u, right = gradient->count;
    while (left < right) {
        unsigned mid = left+(right-left)/2u;
        if (stops[mid].offset <= t) left = mid+1u; else right = mid;
    }
    const gty_colr_stop *a = &stops[left-1u], *b = &stops[left];
    double weight = (t-a->offset)/(b->offset-a->offset); gty_colr_value result;
    for (unsigned c = 0u; c < 5u; ++c) result.v[c] = a->color.v[c]*(1.-weight)+b->color.v[c]*weight;
    return result;
}
static gty_status gty_colr_radial_parameter(const gty_colr_gradient *gradient, double x, double y, double *out, bool *covered) {
    *covered = false;
    const gty_colr_transform *inverse = &gradient->inverse;
    double qx = inverse->xx*x+inverse->xy*y+inverse->dx-gradient->cx;
    double qy = inverse->yx*x+inverse->yy*y+inverse->dy-gradient->cy;
    double a = gradient->quadratic, b = -2.*(qx*gradient->dx+qy*gradient->dy+gradient->radius*gradient->dr);
    double c = qx*qx+qy*qy-gradient->radius*gradient->radius;
    double roots[2]; unsigned count;
    if (a == 0.) {
        if (b == 0.) return GTY_OK; /* No intersection, or the zero-area shared cone tip. */
        roots[0] = -c/b; count = 1u;
    } else {
        double discriminant = fma(-4.*a,c,b*b);
        if (discriminant < 0.) return GTY_OK;
        if (discriminant == 0.) { roots[0] = -.5*b/a; count = 1u; }
        else {
            /* Avoid subtracting nearly equal values; product of roots is c/a. */
            double q = -.5*(b+copysign(sqrt(discriminant),b));
            roots[0] = q/a; roots[1] = c/q; count = 2u;
        }
    }
    for (unsigned i = 0u; i < count; ++i) {
        double radius = fma(gradient->dr,roots[i],gradient->radius);
        if (!isfinite(roots[i]) || !isfinite(radius)) return GTY_CAPACITY_EXCEEDED;
        if (radius > 0. && (!*covered || roots[i] > *out)) {
            *out = roots[i]; *covered = true;
        }
    }
    return GTY_OK;
}
static gty_status gty_colr_gradient_sample(const gty_colr_gradient *gradient, double x, double y, gty_colr_value *out) {
    if (gradient->empty) { *out = (gty_colr_value){{0}}; return GTY_OK; }
    double parameter;
    if (gradient->geometry == GTY_COLR_RADIAL) {
        bool covered;
        gty_status status = gty_colr_radial_parameter(gradient,x,y,&parameter,&covered); if (status != GTY_OK) return status;
        if (!covered) { *out = (gty_colr_value){{0}}; return GTY_OK; }
    } else if (gradient->geometry == GTY_COLR_SWEEP) {
        const gty_colr_transform *inverse = &gradient->inverse;
        double qx = inverse->xx*x+inverse->xy*y+inverse->dx-gradient->cx;
        double qy = inverse->yx*x+inverse->yy*y+inverse->dy-gradient->cy;
        if (!isfinite(qx) || !isfinite(qy)) return GTY_CAPACITY_EXCEEDED;
        if (qx == 0. && qy == 0.) { *out = (gty_colr_value){{0}}; return GTY_OK; }
        double angle = atan2(qy,qx); if (angle < 0.) angle += 6.28318530717958647692;
        if (gradient->angle_span == 0.) {
            *out = gradient->stops[angle < gradient->start_angle ? 0u : gradient->count-1u].color; return GTY_OK;
        }
        parameter = (angle-gradient->start_angle)/gradient->angle_span;
    } else parameter = gradient->x*x+gradient->y*y+gradient->offset;
    if (!isfinite(parameter)) return GTY_CAPACITY_EXCEEDED;
    *out = gty_colr_colorline_sample(gradient,parameter); return GTY_OK;
}
static gty_status gty_colr_evaluate(const gty_colr_plan *plan, unsigned id, const uint8_t *masks, size_t area, size_t pixel, double x, double y, gty_colr_value *out) {
    const gty_colr_node *node = &plan->nodes[id];
    if (node->kind == GTY_COLR_SOLID) { *out = node->color; return GTY_OK; }
    if (node->kind == GTY_COLR_GRADIENT) return gty_colr_gradient_sample(&plan->gradients[node->source],x,y,out);
    gty_colr_value source,backdrop;
    gty_status status = gty_colr_evaluate(plan,node->source,masks,area,pixel,x,y,&source); if (status != GTY_OK) return status;
    if (node->kind == GTY_COLR_CLIP) {
        double coverage = masks[area*node->mask+pixel]/255.;
        for (unsigned c = 0u; c < 5u; ++c) source.v[c] *= coverage;
        *out = source; return GTY_OK;
    }
    status = gty_colr_evaluate(plan,node->backdrop,masks,area,pixel,x,y,&backdrop); if (status != GTY_OK) return status;
    if (node->mode > FT_COLR_COMPOSITE_XOR) {
        gty_colr_blend((unsigned)node->mode,source.v,backdrop.v,out->v); out->v[4] = 0.; return GTY_OK;
    }
    double sa = source.v[3]+source.v[4], da = backdrop.v[3]+backdrop.v[4];
    const double factors[] = {0.,1.,sa,da,1.-sa,1.-da};
    /* Porter-Duff factors: zero,one,src-alpha,dst-alpha,1-src,1-dst. */
    static const unsigned factor_indices[12][2] = {{0,0},{1,0},{0,1},{1,4},{5,1},{3,0},{0,2},{5,0},{0,4},{3,4},{5,2},{5,4}};
    for (unsigned c = 0u; c < 5u; ++c)
        out->v[c] = source.v[c]*factors[factor_indices[node->mode][0]]+backdrop.v[c]*factors[factor_indices[node->mode][1]];
    return GTY_OK;
}
static gty_status gty_colr_byte(double value, uint8_t *out) {
    double encoded = round(value*255.);
    if (!isfinite(encoded) || encoded < 0. || encoded > 255.) return GTY_INVALID_DATA;
    *out = (uint8_t)encoded; return GTY_OK;
}
typedef struct gty_colr_program {
    uint32_t count,planes,work;
    gty_paint_instruction ops[GTY_PAINT_MAX_OPS+1u];
    unsigned nodes[GTY_PAINT_MAX_OPS];
} gty_colr_program;
static gty_status gty_colr_compile(const gty_colr_plan *plan, unsigned id, gty_colr_program *program, unsigned *out) {
    const gty_colr_node *node = &plan->nodes[id]; gty_paint_instruction op = {0};
    gty_status status;
    if (!node->runtime) {
        unsigned planes = node->foreground ? 2u : 1u;
        if (planes > GTY_PAINT_MAX_PLANES-program->planes) return GTY_CAPACITY_EXCEEDED;
        op.kind = GTY_PAINT_SAMPLE; op.a = program->planes; op.b = node->foreground ? program->planes+1u : UINT32_MAX;
        program->planes += planes;
    } else if (node->kind == GTY_COLR_CLIP) {
        op.kind = GTY_PAINT_CLIP;
        status = gty_colr_compile(plan,node->source,program,&op.a); if (status != GTY_OK) return status;
        if (program->planes == GTY_PAINT_MAX_PLANES) return GTY_CAPACITY_EXCEEDED;
        op.b = program->planes++;
    } else {
        op.kind = GTY_PAINT_COMPOSITE; op.c = (unsigned)node->mode;
        status = gty_colr_compile(plan,node->source,program,&op.a); if (status != GTY_OK) return status;
        status = gty_colr_compile(plan,node->backdrop,program,&op.b); if (status != GTY_OK) return status;
    }
    if (program->count == GTY_PAINT_MAX_OPS) return GTY_CAPACITY_EXCEEDED;
    *out = program->count; program->nodes[program->count] = id; program->ops[++program->count] = op;
    program->work += op.kind == GTY_PAINT_COMPOSITE && op.c > FT_COLR_COMPOSITE_XOR ? 65u : 1u;
    return GTY_OK;
}
static gty_status gty_colr_store(gty_colr_value value, uint8_t *pixels, size_t area, size_t pixel, uint32_t fixed, uint32_t weight) {
    uint8_t foreground = 0u; gty_status status;
    if (weight != UINT32_MAX) {
        status = gty_colr_byte(value.v[4],&foreground); if (status != GTY_OK) return status;
        uint8_t *mask = pixels+((size_t)weight*area+pixel)*4u;
        mask[0] = mask[1] = mask[2] = mask[3] = foreground;
    }
    if (fixed == UINT32_MAX || foreground == 255u) return GTY_OK;
    double divisor = weight == UINT32_MAX ? 1. : 1.-value.v[4];
    uint8_t *color = pixels+((size_t)fixed*area+pixel)*4u;
    for (unsigned c = 0u; c < 4u; ++c) {
        status = gty_colr_byte(value.v[c]/divisor,&color[c]); if (status != GTY_OK) return status;
    }
    return color[0] <= color[3] && color[1] <= color[3] && color[2] <= color[3] ? GTY_OK : GTY_INVALID_DATA;
}
gty_status gty_colr_rasterize(stl_allocator allocator, FT_Face face, const gty_colr_directory *directory, uint32_t glyph,
    uint32_t max_width, uint32_t max_height, uint64_t *work_left, gty_colr_raster *out) {
    if (!gty_allocator_valid(allocator) || face == NULL || directory == NULL ||
        work_left == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    void *storage = NULL;
    size_t plan_bytes = 0u, pixel_bytes = 0u, mask_bytes = 0u;
    gty_status status = gty_array_allocate(allocator, 1u, sizeof(gty_colr_plan), &storage, &plan_bytes);
    if (status != GTY_OK) return status;
    gty_colr_plan *plan = storage; uint8_t *pixels = NULL, *masks = NULL;
    plan->face = face; plan->directory = directory; plan->sx = (double)face->size->metrics.x_scale/65536.; plan->sy = (double)face->size->metrics.y_scale/65536.;
    FT_Palette_Data palette; status = GTY_INVALID_DATA;
    if (plan->sx <= 0. || plan->sy <= 0. || FT_Palette_Data_Get(face,&palette) != 0 || palette.num_palettes == 0u ||
        FT_Palette_Select(face,0u,&plan->palette) != 0 || (palette.num_palette_entries != 0u && plan->palette == NULL)) goto cleanup;
    plan->palette_entries = palette.num_palette_entries;
    unsigned root;
    status = gty_colr_glyph(plan,glyph,gty_colr_identity(),0u,0u,&root); if (status != GTY_OK) goto cleanup;
    for (unsigned i = 0u; i < plan->mask_count; ++i) {
        FT_Outline outline; FT_Vector corners[4]; FT_Byte tags[4]; FT_UShort contour;
        status = gty_colr_outline(plan,&plan->masks[i],&outline,corners,tags,&contour); if (status != GTY_OK) goto cleanup;
        plan->masks[i].bounds = gty_colr_outline_bounds(&outline);
    }
    /* Nodes are committed after their children, allowing bounded postorder bounds. */
    static const unsigned bound_modes[12] = {0,1,2,3,3,4,4,1,2,2,1,3};
    for (unsigned i = 0u; i < plan->count; ++i) {
        gty_colr_node *node = &plan->nodes[i];
        if (node->kind == GTY_COLR_SOLID) node->bounds = (gty_colr_bounds){0,0,0,0,true,true};
        else if (node->kind == GTY_COLR_GRADIENT) node->bounds = (gty_colr_bounds){0,0,0,0,!plan->gradients[node->source].empty,!plan->gradients[node->source].empty};
        else if (node->kind == GTY_COLR_CLIP) node->bounds = gty_colr_intersect(plan->nodes[node->source].bounds,plan->masks[node->mask].bounds);
        else {
            gty_colr_bounds source = plan->nodes[node->source].bounds, back = plan->nodes[node->backdrop].bounds;
            unsigned mode = node->mode <= FT_COLR_COMPOSITE_XOR ? bound_modes[node->mode] : 3u;
            node->bounds = mode == 0u ? (gty_colr_bounds){0} : mode == 1u ? source : mode == 2u ? back :
                mode == 3u ? gty_colr_union(source,back) : gty_colr_intersect(source,back);
        }
    }
    gty_colr_bounds bounds = plan->nodes[root].bounds;
    if (bounds.infinite) { status = GTY_INVALID_DATA; goto cleanup; }
    if (!bounds.ink) { status = GTY_OK; goto cleanup; }
    uint32_t width = (uint32_t)(bounds.right-bounds.left), height = (uint32_t)(bounds.top-bounds.bottom);
    unsigned planes = plan->foreground && plan->fixed ? 2u : 1u;
    gty_colr_program program = {0};
    bool runtime = plan->nodes[root].runtime;
    if (runtime) {
        unsigned result;
        status = gty_colr_compile(plan,root,&program,&result); if (status != GTY_OK) goto cleanup;
        program.ops[0] = (gty_paint_instruction){GTY_PAINT_HEADER,program.count,program.planes,program.work};
        planes = program.planes;
    }
    if (max_width <= 2u || max_height <= 2u || width > max_width-2u || height > (max_height-2u)/planes) { status = GTY_CAPACITY_EXCEEDED; goto cleanup; }
    size_t area = (size_t)width*height;
    uint64_t work = (uint64_t)area*(plan->count+plan->gradient_work+plan->blend_work);
    if (area > GTY_COLR_MASK_BYTES/plan->mask_count || work > GTY_COLR_GLYPH_WORK || work > *work_left) { status = GTY_CAPACITY_EXCEEDED; goto cleanup; }
    *work_left -= work;
    storage = NULL;
    status = gty_array_allocate(allocator, area, (size_t)planes*4u, &storage, &pixel_bytes);
    if (status != GTY_OK) goto cleanup;
    pixels = storage; storage = NULL;
    status = gty_array_allocate(allocator, area, plan->mask_count, &storage, &mask_bytes);
    if (status != GTY_OK) goto cleanup;
    masks = storage;
    for (unsigned i = 0u; i < plan->mask_count; ++i) {
        FT_Outline outline; FT_Vector corners[4]; FT_Byte tags[4]; FT_UShort contour;
        status = gty_colr_outline(plan,&plan->masks[i],&outline,corners,tags,&contour); if (status != GTY_OK) goto cleanup;
        gty_colr_spans spans = {masks+area*i,width,height,bounds.left,bounds.top,GTY_OK};
        FT_Raster_Params params = {0}; params.source = &outline;
        params.flags = FT_RASTER_FLAG_AA|FT_RASTER_FLAG_DIRECT|FT_RASTER_FLAG_CLIP; params.gray_spans = gty_colr_span; params.user = &spans;
        params.clip_box = (FT_BBox){bounds.left,bounds.bottom,bounds.right,bounds.top};
        FT_Error error = FT_Outline_Render(face->glyph->library,&outline,&params);
        if (error != 0) { status = error == FT_Err_Out_Of_Memory ? GTY_OUT_OF_MEMORY : GTY_INVALID_DATA; goto cleanup; }
        if (spans.status != GTY_OK) { status = spans.status; goto cleanup; }
    }
    for (unsigned op = 0u; op < (runtime ? program.count : 1u); ++op) for (size_t p = 0u; p < area; ++p) {
        unsigned id = runtime ? program.nodes[op] : root;
        gty_paint_instruction instruction = runtime ? program.ops[op+1u] :
            (gty_paint_instruction){GTY_PAINT_SAMPLE,plan->foreground && planes == 1u ? UINT32_MAX : 0u,plan->foreground ? planes-1u : UINT32_MAX,0u};
        if (instruction.kind == GTY_PAINT_COMPOSITE) break;
        if (instruction.kind == GTY_PAINT_CLIP) {
            uint8_t coverage = masks[area*plan->nodes[id].mask+p];
            uint8_t *mask = pixels+((size_t)instruction.b*area+p)*4u;
            mask[0] = mask[1] = mask[2] = mask[3] = coverage; continue;
        }
        gty_colr_value value;
        status = gty_colr_evaluate(plan,id,masks,area,p,bounds.left+(double)(p%width)+.5,bounds.top-(double)(p/width)-.5,&value);
        if (status != GTY_OK) goto cleanup;
        status = gty_colr_store(value,pixels,area,p,instruction.a,instruction.b); if (status != GTY_OK) goto cleanup;
    }
    out->pixels = pixels; out->allocator = allocator; out->pixel_bytes = pixel_bytes;
    out->width = width; out->height = height; out->left = (int16_t)bounds.left; out->top = (int16_t)bounds.top;
    out->layers = (uint8_t)planes; out->foreground = !runtime && plan->foreground ? (uint16_t)(1u<<(planes-1u)) : 0u;
    if (runtime) { out->instruction_count = program.count+1u; memcpy(out->instructions,program.ops,out->instruction_count*sizeof(program.ops[0])); }
    pixels = NULL; status = GTY_OK;
cleanup:
    FT_Set_Transform(face,NULL,NULL);
    if (masks != NULL) allocator.deallocate(allocator.context, masks, mask_bytes);
    if (pixels != NULL) allocator.deallocate(allocator.context, pixels, pixel_bytes);
    allocator.deallocate(allocator.context, plan, plan_bytes); return status;
}

void gty_colr_raster_destroy(gty_colr_raster *raster) {
    if (raster->pixels != NULL)
        raster->allocator.deallocate(raster->allocator.context, raster->pixels, raster->pixel_bytes);
    *raster = (gty_colr_raster){0};
}
