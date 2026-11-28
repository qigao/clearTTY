#include "svg_private.h"
#include "svg_math.h"
#include <limits.h>
#include <math.h>
#include <float.h>
#include <string.h>

gty_svg_style gty_svg_initial_style(void) {
    gty_svg_style s = {0}; s.fill = s.stop_color = (gty_svg_paint){.kind = GTY_SVG_FIXED,.alpha = 1.}; s.color = (gty_svg_paint){.kind = GTY_SVG_CURRENT,.alpha = 1.};
    s.stroke.kind = GTY_SVG_NONE; s.stroke_width = 1.; s.stroke_opacity = 1.; s.miter = 4.;
    s.clip = UINT_MAX; for (unsigned i = 0; i < 3u; ++i) s.markers[i] = UINT_MAX;
    s.paint_order = GTY_SVG_ORDER_NORMAL; s.overflow_visible = true;
    for (unsigned i = 0u; i < GTY_SVG_GEOM_COUNT; ++i) s.geometry[i].unit = i == GTY_SVG_GEOM_WIDTH || i == GTY_SVG_GEOM_HEIGHT || i == GTY_SVG_GEOM_RX || i == GTY_SVG_GEOM_RY ? GTY_SVG_TILE_AUTO : GTY_SVG_TILE_LENGTH;
    s.fill_opacity = s.opacity = s.stop_opacity = 1.; return s;
}
gty_svg_style gty_svg_merge_style(gty_svg_style parent,gty_svg_style local) {
    gty_svg_style s = parent;
    for (unsigned i = 0u; i < GTY_SVG_GEOM_COUNT; ++i) s.geometry[i] = local.geometry_inherit&(1u<<i) ? parent.geometry[i] : local.geometry[i];
    s.geometry_inherit = s.geometry_important = 0u;
    if (local.mask&GTY_SVG_FILL) { s.fill = local.fill; s.fill_name = local.fill_name; }
    if (local.mask&GTY_SVG_STROKE) { s.stroke = local.stroke; s.stroke_name = local.stroke_name; }
    if (local.mask&GTY_SVG_STROKE_WIDTH) { s.stroke_width = local.stroke_width; s.stroke_percent = local.stroke_percent; s.stroke_math = local.stroke_math; }
    if (local.mask&GTY_SVG_STROKE_OPACITY) s.stroke_opacity = local.stroke_opacity;
    if (local.mask&GTY_SVG_LINECAP) s.linecap = local.linecap;
    if (local.mask&GTY_SVG_LINEJOIN) s.linejoin = local.linejoin;
    if (local.mask&GTY_SVG_MITER) s.miter = local.miter;
    if (local.mask&GTY_SVG_DASH_ARRAY) { s.dashes = local.dashes; s.dash_count = local.dash_count; }
    if (local.mask&GTY_SVG_DASH_OFFSET) s.dash_offset = local.dash_offset;
    if (local.mask&GTY_SVG_PAINT_ORDER) s.paint_order = local.paint_order;
    if (local.mask&GTY_SVG_IMAGE_RENDERING) s.image_nearest = local.image_nearest;
    for (unsigned i = 0; i < 3u; ++i) if (local.mask&((unsigned)GTY_SVG_MARKER_START<<i)) { s.markers[i] = local.markers[i]; s.marker_names[i] = local.marker_names[i]; }
    if (local.mask&GTY_SVG_COLOR) s.color = local.color;
    if (local.mask&GTY_SVG_FILL_OPACITY) s.fill_opacity = local.fill_opacity;
    if (local.mask&GTY_SVG_RULE) s.evenodd = local.evenodd;
    if (local.mask&GTY_SVG_CLIP_RULE) s.clip_evenodd = local.clip_evenodd;
    s.clip = local.mask&GTY_SVG_CLIP_INHERIT ? parent.clip : local.clip;
    s.clip_name = local.mask&GTY_SVG_CLIP_INHERIT ? parent.clip_name : local.clip_name;
    s.mask_sources = local.mask&GTY_SVG_MASK_INHERIT ? parent.mask_sources : local.mask_sources;
    s.mask_count = local.mask&GTY_SVG_MASK_INHERIT ? parent.mask_count : local.mask_count;
    s.mask_modes = local.mask&GTY_SVG_MASK_MODE_INHERIT ? parent.mask_modes : local.mask_modes;
    s.mask_mode_count = local.mask&GTY_SVG_MASK_MODE_INHERIT ? parent.mask_mode_count : local.mask_mode_count;
    s.mask_composites = local.mask&GTY_SVG_MASK_COMPOSITE_INHERIT ? parent.mask_composites : local.mask_composites;
    s.mask_composite_count = local.mask&GTY_SVG_MASK_COMPOSITE_INHERIT ? parent.mask_composite_count : local.mask_composite_count;
    for (unsigned i = 0; i < GTY_SVG_LAYOUT_COUNT; ++i) s.mask_layout[i] = local.mask_layout[i].inherit ? parent.mask_layout[i] : local.mask_layout[i];
    s.mask_alpha = local.mask&GTY_SVG_MASK_TYPE_INHERIT ? parent.mask_alpha : local.mask_alpha;
    s.opacity = local.mask&GTY_SVG_OPACITY_INHERIT ? parent.opacity : local.opacity;
    s.vector_effect = local.mask&GTY_SVG_VECTOR_INHERIT ? parent.vector_effect : local.vector_effect;
    s.overflow_visible = local.mask&GTY_SVG_OVERFLOW_INHERIT ? parent.overflow_visible : local.overflow_visible;
    s.stop_color = local.mask&GTY_SVG_STOP_COLOR_INHERIT ? parent.stop_color : local.stop_color;
    if (!(local.mask&GTY_SVG_STOP_COLOR_INHERIT) && s.stop_color.kind == GTY_SVG_CURRENT) s.stop_color = s.color;
    s.stop_opacity = local.mask&GTY_SVG_STOP_OPACITY_INHERIT ? parent.stop_opacity : local.stop_opacity;
    return s;
}
gty_svg_matrix gty_svg_viewport_matrix(const gty_svg_viewport *v) {
    gty_svg_matrix view = gty_svg_identity();
    if (v->has_box) {
        double x = v->width/v->box[2],y = v->height/v->box[3];
        if (!v->none) x = y = v->slice ? fmax(x,y) : fmin(x,y);
        view = (gty_svg_matrix){x,0,0,y,-x*v->box[0]+(v->width-x*v->box[2])*v->align_x,-y*v->box[1]+(v->height-y*v->box[3])*v->align_y};
    }
    return view;
}
gty_svg_matrix gty_svg_view_matrix(const gty_svg_font *o) { return gty_svg_viewport_matrix(&o->viewport); }
static gty_status viewport_dimension(const gty_svg_viewport *v,bool y,double *out) {
    double value = v->has_box ? v->box[y ? 3u : 2u] : y ? v->height : v->width;
    if (!isfinite(value) || value < 0.) return GTY_CAPACITY_EXCEEDED; *out = value; return GTY_OK;
}
gty_status gty_svg_viewport_dimension(const gty_svg_font *o,bool y,double *out) { return viewport_dimension(&o->viewport,y,out); }
gty_status gty_svg_viewport_diagonal(const gty_svg_font *o,double *out) {
    double width,height; gty_status status = gty_svg_viewport_dimension(o,false,&width); if (status != GTY_OK) return status;
    status = gty_svg_viewport_dimension(o,true,&height); if (status != GTY_OK) return status;
    double result = hypot(width,height)/sqrt(2.); if (!isfinite(result) || (result == 0. && (width != 0. || height != 0.))) return GTY_CAPACITY_EXCEEDED;
    *out = result; return GTY_OK;
}
static gty_status resolve_length(gty_svg_font *o,double value,gty_svg_math_view math,bool percent,double reference,double *out) {
    if (math.count) {
        if (reference > 1e12) return GTY_CAPACITY_EXCEEDED;
        gty_status status = gty_svg_math_evaluate(o,math,reference,&value); if (status != GTY_OK) return status;
        if (fabs(value) > 1e7) return GTY_CAPACITY_EXCEEDED;
    } else if (percent) {
        double resolved = value*reference;
        if (!isfinite(resolved) || (value != 0. && reference != 0. && resolved == 0.)) return GTY_CAPACITY_EXCEEDED;
        value = resolved;
    }
    if (!isfinite(value)) return GTY_CAPACITY_EXCEEDED;
    *out = value; return GTY_OK;
}
gty_status gty_svg_dash_length(gty_svg_font *o,gty_svg_dash declaration,double *out) {
    double reference = 1.; gty_status status;
    if (declaration.math.count || declaration.percent) { status = gty_svg_viewport_diagonal(o,&reference); if (status != GTY_OK) return status; }
    return resolve_length(o,declaration.value,declaration.math,declaration.percent,reference,out);
}
gty_status gty_svg_frame_length(gty_svg_font *o,const gty_svg_frame *f,unsigned axis,bool unit_square,double *out) {
    if (axis >= 4u || (f->autos&(1u<<axis))) return GTY_INVALID_DATA;
    double value = axis == 0u ? f->x : axis == 1u ? f->y : axis == 2u ? f->viewport.width : f->viewport.height;
    bool percent = (f->percent&(1u<<axis)) != 0u;
    double dimension = 1.; gty_status status;
    if (!unit_square && (f->math[axis].count || percent)) { status = gty_svg_viewport_dimension(o,(axis&1u) != 0u,&dimension); if (status != GTY_OK) return status; }
    status = resolve_length(o,value,f->math[axis],percent,dimension,&value); if (status != GTY_OK) return status;
    if (axis >= 2u && value < 0.) return GTY_INVALID_DATA;
    *out = value; return GTY_OK;
}
gty_status gty_svg_frame_position(gty_svg_font *o,const gty_svg_frame *f,gty_svg_matrix parent,gty_svg_matrix *out) {
    gty_svg_matrix translation = gty_svg_identity();
    gty_status status = gty_svg_frame_length(o,f,0u,false,&translation.dx); if (status != GTY_OK) return status;
    status = gty_svg_frame_length(o,f,1u,false,&translation.dy); if (status != GTY_OK) return status;
    return gty_svg_multiply(parent,translation,out);
}
gty_svg_frame gty_svg_frame_style(const gty_svg_node *n,gty_svg_style style) {
    gty_svg_frame frame = n->frame;
    for (unsigned i = 0u; i < 4u; ++i) if (n->geometry_style&(1u<<i)) {
        gty_svg_tile_length value = style.geometry[i]; unsigned bit = 1u<<i;
        if (i == 0u) frame.x = value.value; else if (i == 1u) frame.y = value.value; else if (i == 2u) frame.viewport.width = value.value; else frame.viewport.height = value.value;
        frame.math[i] = value.math; frame.specified |= bit;
        frame.percent = (frame.percent&~bit)|(value.unit == GTY_SVG_TILE_PERCENT ? bit : 0u);
        frame.autos = (frame.autos&~bit)|(value.unit == GTY_SVG_TILE_AUTO ? bit : 0u);
    }
    return frame;
}
gty_status gty_svg_position(gty_svg_font *o,const gty_svg_node *n,gty_svg_style style,gty_svg_matrix parent,gty_svg_matrix *out) {
    gty_svg_matrix m; gty_status status = gty_svg_multiply(parent,n->matrix,&m); if (status != GTY_OK) return status;
    if (n->type == GTY_SVG_USE || n->type == GTY_SVG_VIEWPORT || n->type == GTY_SVG_SYMBOL) {
        gty_svg_frame frame = gty_svg_frame_style(n,style); status = gty_svg_frame_position(o,&frame,m,&m); if (status != GTY_OK) return status;
    }
    *out = m; return GTY_OK;
}
gty_status gty_svg_frame_view(gty_svg_font *o,const gty_svg_node *n,gty_svg_style style,const gty_svg_node *use,const gty_svg_style *use_style,gty_svg_viewport *out,bool *empty) {
    gty_svg_frame target = gty_svg_frame_style(n,style),instance = {0};
    if (use) instance = gty_svg_frame_style(use,*use_style);
    gty_svg_viewport v = target.viewport; unsigned autos = 0u;
    for (unsigned i = 0; i < 2u; ++i) {
        unsigned bit = 4u<<i; const gty_svg_frame *f = use && (instance.specified&bit) && !(instance.autos&bit) ? &instance : &target;
        double *destination = i ? &v.height : &v.width; gty_status status;
        if (f->autos&bit) {
            if (n->type == GTY_SVG_IMAGE) { autos |= bit; continue; }
            status = gty_svg_viewport_dimension(o,i != 0u,destination);
        } else status = gty_svg_frame_length(o,f,2u+i,false,destination);
        if (status != GTY_OK) return status;
    }
    if (autos) {
        if (!n->image_width || !n->image_height) return GTY_INVALID_DATA;
        if (autos == 12u) { v.width = n->image_width; v.height = n->image_height; }
        else {
            double base = autos&4u ? v.height : v.width,ratio = autos&4u ? (double)n->image_width/n->image_height : (double)n->image_height/n->image_width,used = base*ratio;
            if (!isfinite(used) || used > 1e7 || (base != 0. && used == 0.)) return GTY_CAPACITY_EXCEEDED;
            if (autos&4u) v.width = used; else v.height = used;
        }
    }
    *empty = v.width == 0. || v.height == 0. || (v.has_box && (v.box[2] == 0. || v.box[3] == 0.));
    *out = v; return GTY_OK;
}
gty_svg_style gty_svg_definition_style(const gty_svg_font *o,unsigned index) {
    unsigned stack[GTY_SVG_DEPTH],count = 0; gty_svg_style s = gty_svg_initial_style();
    while (index != UINT_MAX) { stack[count++] = index; index = o->nodes[index].parent; }
    while (count) s = gty_svg_merge_style(s,o->nodes[stack[--count]].style);
    return s;
}
gty_status gty_svg_gradient_coordinates(gty_svg_font *o,const gty_svg_node *n,double *out) {
    if (n->type != GTY_SVG_LINEAR && n->type != GTY_SVG_RADIAL) return GTY_INVALID_DATA;
    const gty_svg_gradient *g = &n->gradient; bool radial = n->type == GTY_SVG_RADIAL;
    unsigned count = radial ? 6u : 4u; double v[6]; memcpy(v,g->vector,count*sizeof(double));
    for (unsigned i = 0u; i < count; ++i) {
        if (g->math[i].count || (g->percent&(1u<<i))) {
            double reference = 1.; gty_status status = GTY_OK;
            if (!g->object) status = radial && (i == 2u || i == 5u) ? gty_svg_viewport_diagonal(o,&reference) : gty_svg_viewport_dimension(o,radial ? i == 1u || i == 4u : (i&1u) != 0u,&reference);
            if (status != GTY_OK) return status;
            status = resolve_length(o,v[i],g->math[i],(g->percent&(1u<<i)) != 0u,reference,&v[i]); if (status != GTY_OK) return status;
        }
        if (!isfinite(v[i])) return GTY_CAPACITY_EXCEEDED;
    }
    if (radial && (v[2] < 0. || v[5] < 0.)) return GTY_INVALID_DATA;
    memcpy(out,v,count*sizeof(double)); return GTY_OK;
}
gty_status gty_svg_marker_layout(gty_svg_font *o,const gty_svg_marker *m,gty_svg_style style,gty_svg_marker_frame *out) {
    gty_svg_marker_frame frame = {.viewport = m->viewport,.units = 1.};
    for (unsigned axis = 0u; axis < 2u; ++axis) {
        bool percent = (m->percent&(1u<<axis)) != 0u; double reference = 1.; gty_status status;
        if (m->math[axis].count || percent) { status = gty_svg_viewport_dimension(o,axis != 0u,&reference); if (status != GTY_OK) return status; }
        double *value = axis ? &frame.viewport.height : &frame.viewport.width;
        status = resolve_length(o,*value,m->math[axis],percent,reference,value); if (status != GTY_OK) return status;
        if (*value < 0.) return GTY_INVALID_DATA;
    }
    frame.empty = frame.viewport.width == 0. || frame.viewport.height == 0. || (frame.viewport.has_box && (frame.viewport.box[2] == 0. || frame.viewport.box[3] == 0.));
    if (!frame.empty && m->stroke_units) {
        gty_status status = gty_svg_stroke_width(o,style,&frame.units); if (status != GTY_OK) return status;
        frame.empty = frame.units == 0.;
    }
    if (!frame.empty) for (unsigned axis = 0u; axis < 2u; ++axis) {
        unsigned i = axis+2u; bool percent = (m->percent&(1u<<i)) != 0u; double reference = 1.; gty_status status;
        if (m->math[i].count || percent) { status = viewport_dimension(&frame.viewport,axis != 0u,&reference); if (status != GTY_OK) return status; }
        status = resolve_length(o,m->ref[axis],m->math[i],percent,reference,&frame.ref[axis]); if (status != GTY_OK) return status;
    }
    *out = frame; return GTY_OK;
}
static gty_status resolve_template(gty_svg_font *o,unsigned index,unsigned *stop_source) {
    gty_svg_node *n = &o->nodes[index]; gty_svg_gradient *g = &n->gradient;
    unsigned found = 0u,count = n->type == GTY_SVG_RADIAL ? 6u : 4u; *stop_source = UINT_MAX;
    for (unsigned next = index; next != UINT_MAX; next = o->nodes[next].reference) {
        /* Document compilation precedes the per-glyph raster budget. */
        if (!o->work_left) return GTY_CAPACITY_EXCEEDED;
        --o->work_left;
        const gty_svg_node *s = &o->nodes[next]; const gty_svg_gradient *source = &s->gradient;
        unsigned take = source->specified&~found;
        if (s->type != n->type) take &= GTY_SVG_GRADIENT_UNITS|GTY_SVG_GRADIENT_TRANSFORM|GTY_SVG_GRADIENT_SPREAD;
        for (unsigned c = 0u; c < count; ++c) if (take&(1u<<c)) {
            g->vector[c] = source->vector[c]; g->percent = (g->percent&~(1u<<c))|(source->percent&(1u<<c));
            g->math[c] = source->math[c];
        }
        if (take&GTY_SVG_GRADIENT_UNITS) g->object = source->object;
        if (take&GTY_SVG_GRADIENT_TRANSFORM) n->matrix = s->matrix;
        if (take&GTY_SVG_GRADIENT_SPREAD) g->spread = source->spread;
        found |= take;
        if (*stop_source == UINT_MAX) for (unsigned child = s->child; child != UINT_MAX; child = o->nodes[child].next) {
            if (o->nodes[child].type == GTY_SVG_STOP) { *stop_source = next; break; }
        }
    }
    /* Specified masks remain local: resolved values must not become declarations
     * when a later receiver walks the same chain. Defaults follow resolution. */
    if (n->type == GTY_SVG_RADIAL) for (unsigned c = 3u; c < 5u; ++c) if (!(found&(1u<<c))) {
        g->vector[c] = g->vector[c-3u]; g->percent = (g->percent&~(1u<<c))|((g->percent&(1u<<(c-3u)))<<3u);
        g->math[c] = g->math[c-3u];
    }
    return GTY_OK;
}

gty_status gty_svg_compile_gradients(gty_svg_font *o) {
    for (unsigned i = 0; i < o->node_count; ++i) if (o->nodes[i].type == GTY_SVG_LINEAR || o->nodes[i].type == GTY_SVG_RADIAL) {
        gty_svg_node *n = &o->nodes[i]; gty_svg_gradient *g = &n->gradient; g->first = o->stop_count;
        if (n->style.clip != UINT_MAX || (n->style.mask&GTY_SVG_CLIP_INHERIT)) return GTY_INVALID_DATA;
        unsigned source; gty_status status = resolve_template(o,i,&source); if (status != GTY_OK) return status;
        double previous = 0.; unsigned mode = 0;
        gty_svg_style parent = gty_svg_definition_style(o,i);
        for (unsigned child = source == UINT_MAX ? UINT_MAX : o->nodes[source].child; child != UINT_MAX; child = o->nodes[child].next) {
            const gty_svg_node *s = &o->nodes[child]; if (s->type == GTY_SVG_META) continue;
            if (g->count == GTY_SVG_STOPS || o->stop_count == GTY_SVG_NODES) return GTY_CAPACITY_EXCEEDED;
            gty_svg_style style = gty_svg_merge_style(parent,s->style); gty_svg_stop *stop = &o->stops[o->stop_count++];
            stop->offset = fmax(previous,fmin(1.,fmax(0.,s->gradient.offset))); previous = stop->offset;
            mode |= style.stop_color.kind == GTY_SVG_CURRENT ? 2u : 1u;
            for (unsigned c = 0; c < 3u; ++c) stop->color.rgb[c] = style.stop_color.kind == GTY_SVG_CURRENT ? 0. : style.stop_color.rgb[c];
            stop->color.foreground = style.stop_color.kind == GTY_SVG_CURRENT ? 1. : 0.;
            stop->color.alpha = style.stop_opacity*style.stop_color.alpha; ++g->count;
        }
        g->mode = mode;
    }
    return GTY_OK;
}
static void solid(gty_svg_brush *b,gty_svg_paint p) {
    b->kind = p.kind; b->constant = true;
    for (unsigned c = 0; c < 3u; ++c) b->color.rgb[c] = p.kind == GTY_SVG_CURRENT ? 0. : p.rgb[c];
    b->color.foreground = p.kind == GTY_SVG_CURRENT ? 1. : 0.; b->color.alpha = p.alpha;
}
static double parameter(const gty_svg_brush *b,double x,double y) {
    return fma(b->tx,x-b->origin_x,b->ty*(y-b->origin_y))/b->length;
}
/* Average emitted paint over a full stop period, including constant end ranges.
 * Integrate color*alpha before unpremultiplication: alpha may vary between stops. */
static double product_mean(double a,double z,double aa,double za) { return (2.*a*aa+a*za+z*aa+2.*z*za)/6.; }
static void radial_average(gty_svg_brush *b) {
    gty_svg_color total = {0}; double previous = 0.; const gty_svg_color *a = &b->stops[0].color;
    for (unsigned i = 0; i <= b->count; ++i) {
        const gty_svg_color *z = i == b->count ? a : &b->stops[i].color;
        double end = i == b->count ? 1. : b->stops[i].offset,width = end-previous;
        total.alpha += width*.5*(a->alpha+z->alpha);
        for (unsigned c = 0; c < 3u; ++c) total.rgb[c] += width*product_mean(a->rgb[c],z->rgb[c],a->alpha,z->alpha);
        total.foreground += width*product_mean(a->foreground,z->foreground,a->alpha,z->alpha);
        previous = end; a = z;
    }
    for (unsigned c = 0; c < 3u; ++c) b->average.rgb[c] = total.alpha > 0. ? total.rgb[c]/total.alpha : 0.;
    b->average.foreground = total.alpha > 0. ? total.foreground/total.alpha : 0.; b->average.alpha = total.alpha;
}
/* mode:0 is the specified unpainted cone exterior,1 finite parameter,2 the
 * infinite-parameter side of an on-edge point focus. No guessed/clamped roots. */
static gty_status radial_parameter(const gty_svg_brush *b,double x,double y,double *out,unsigned *mode) {
    *mode = 0u;
    double qx = fma(b->radial_xx,x-b->origin_x,b->radial_xy*(y-b->origin_y));
    double qy = fma(b->radial_yx,x-b->origin_x,b->radial_yy*(y-b->origin_y));
    if (!isfinite(qx) || !isfinite(qy) || fabs(qx) > 1e12 || fabs(qy) > 1e12) return GTY_CAPACITY_EXCEEDED;
    double distance = fma(qx,qx,qy*qy);
    if (distance == 0. && (qx != 0. || qy != 0.)) return GTY_CAPACITY_EXCEEDED;
    double c = fma(qx,qx,fma(qy,qy,-b->radial_fr*b->radial_fr));
    double linear = -2.*fma(qx,b->radial_dx,fma(qy,b->radial_dy,b->radial_fr*b->radial_dr));
    if (!isfinite(c) || !isfinite(linear)) return GTY_CAPACITY_EXCEEDED;
    if (b->radial_edge && linear >= 0.) { *mode = 2u; return GTY_OK; }
    if (distance == 0. && b->radial_fr == 0. && b->quadratic < 0.) { *out = 0.; *mode = 1u; return GTY_OK; }
    if (distance == 0. && b->radial_dx == 0. && b->radial_dy == 0.) {
        *out = -b->radial_fr/b->radial_dr;
        if (!isfinite(*out) || fabs(*out) > 1e12) return GTY_CAPACITY_EXCEEDED;
        *mode = 1u; return GTY_OK;
    }
    double roots[2]; unsigned count;
    if (b->quadratic == 0.) {
        if (linear == 0.) {
            if (c == 0.) {
                if (b->radial_dr > 0.) *mode = 2u;
                else { *out = -b->radial_fr/b->radial_dr; if (!isfinite(*out) || fabs(*out) > 1e12) return GTY_CAPACITY_EXCEEDED; *mode = 1u; }
            }
            return GTY_OK;
        }
        roots[0] = -c/linear; count = 1u;
    } else {
        double square = linear*linear,product = (4.*b->quadratic)*c;
        double discriminant = (square-product)+(fma(linear,linear,-square)-fma(4.*b->quadratic,c,-product));
        if (!isfinite(discriminant)) return GTY_CAPACITY_EXCEEDED;
        if (discriminant != 0. && fabs(discriminant) <= 16.*DBL_EPSILON*(fabs(square)+fabs(product))) return GTY_CAPACITY_EXCEEDED;
        if (discriminant < 0.) return GTY_OK;
        if (discriminant == 0.) { roots[0] = -linear/(2.*b->quadratic); count = 1u; }
        else {
            double q = -.5*(linear+copysign(sqrt(discriminant),linear));
            roots[0] = q/b->quadratic; roots[1] = c/q; count = 2u;
        }
    }
    for (unsigned i = 0; i < count; ++i) {
        double t = roots[i],radius = fma(t,b->radial_dr,b->radial_fr);
        if (!isfinite(t) || !isfinite(radius)) return GTY_CAPACITY_EXCEEDED;
        if (radius > 0. && (*mode == 0u || t > *out)) { *out = t; *mode = 1u; }
    }
    if (*mode == 1u && fabs(*out) > 1e12) return GTY_CAPACITY_EXCEEDED;
    return GTY_OK;
}
gty_status gty_svg_prepare_brush(gty_svg_font *o,unsigned index,gty_svg_paint paint,gty_svg_matrix matrix,gty_svg_style style,const FT_BBox *bounds,unsigned *visits,gty_svg_brush *out) {
    gty_svg_brush b = {0};
    if (paint.kind != GTY_SVG_GRADIENT) { solid(&b,paint); *out = b; return GTY_OK; }
    const gty_svg_node *n = &o->nodes[paint.reference]; const gty_svg_gradient *g = &n->gradient; b.radial = n->type == GTY_SVG_RADIAL;
    if (g->count+1u > GTY_SVG_NODES-*visits) return GTY_CAPACITY_EXCEEDED;
    *visits += g->count+1u; gty_status status = gty_svg_take_work(o,g->count+1u); if (status != GTY_OK) return status;
    b.kind = GTY_SVG_NONE;
    if (!g->count) { *out = b; return GTY_OK; }
    b.kind = g->mode == 3u ? GTY_SVG_MIXED : g->mode == 2u ? GTY_SVG_CURRENT : GTY_SVG_FIXED; b.stops = o->stops+g->first; b.count = g->count; b.spread = g->spread;
    double v[6]; status = gty_svg_gradient_coordinates(o,n,v); if (status != GTY_OK) return status;
    if (g->object) {
        gty_svg_box box = {0}; status = gty_svg_geometry_bounds(o,index,false,matrix,style,visits,&box); if (status != GTY_OK) return status;
        if (!box.present || box.left == box.right || box.top == box.bottom) { b.kind = GTY_SVG_NONE; *out = b; return GTY_OK; }
        gty_svg_matrix map = {box.right-box.left,0,0,box.bottom-box.top,box.left,box.top};
        status = gty_svg_multiply(matrix,map,&matrix); if (status != GTY_OK) return status;
    }
    status = gty_svg_multiply(matrix,n->matrix,&matrix); if (status != GTY_OK) return status;
    double determinant = fma(matrix.xx,matrix.yy,-matrix.xy*matrix.yx);
    if (!isfinite(determinant)) return GTY_CAPACITY_EXCEEDED;
    if (determinant == 0.) return GTY_INVALID_DATA;
    double dx = 0.,dy = 0.;
    if (b.radial) b.constant = g->count == 1u || (v[2] == 0. && v[5] == 0.);
    else {
        dx = v[2]-v[0]; dy = v[3]-v[1]; b.length = dx*dx+dy*dy;
        if (!isfinite(b.length) || (b.length == 0. && (dx != 0. || dy != 0.))) return GTY_CAPACITY_EXCEEDED;
        b.constant = g->count == 1u || b.length == 0.;
    }
    if (b.constant) { b.color = b.stops[b.count-1u].color; *out = b; return GTY_OK; }
    double xx = matrix.yy/determinant,xy = -matrix.xy/determinant,yx = -matrix.yx/determinant,yy = matrix.xx/determinant;
    if (b.radial) {
        double scale = fmax(v[2],v[5]);
        b.radial_xx = xx/scale; b.radial_xy = xy/scale; b.radial_yx = yx/scale; b.radial_yy = yy/scale;
        b.radial_dx = (v[0]-v[3])/scale; b.radial_dy = (v[1]-v[4])/scale;
        b.radial_fr = v[5]/scale; b.radial_dr = (v[2]-v[5])/scale;
        if ((v[5] != 0. && b.radial_fr*b.radial_fr == 0.) || (v[2] != v[5] && b.radial_dr == 0.)) return GTY_CAPACITY_EXCEEDED;
        const double coefficients[] = {b.radial_dx,b.radial_dy,b.radial_dr};
        for (unsigned i = 0; i < 3u; ++i) if (coefficients[i] != 0. && coefficients[i]*coefficients[i] == 0.) return GTY_CAPACITY_EXCEEDED;
        if (b.radial_dx == 0. && b.radial_dy == 0. && b.radial_dr == 0.) { b.kind = GTY_SVG_NONE; *out = b; return GTY_OK; }
        b.quadratic = fma(b.radial_dx,b.radial_dx,fma(b.radial_dy,b.radial_dy,-b.radial_dr*b.radial_dr));
        double domain = b.radial_dx*b.radial_dx+b.radial_dy*b.radial_dy+b.radial_dr*b.radial_dr;
        if (b.quadratic != 0. && fabs(b.quadratic) <= 16.*DBL_EPSILON*domain) return GTY_CAPACITY_EXCEEDED;
        b.radial_edge = b.radial_fr == 0. && b.quadratic == 0.; radial_average(&b);
        b.origin_x = matrix.xx*v[3]+matrix.xy*v[4]+matrix.dx; b.origin_y = matrix.yx*v[3]+matrix.yy*v[4]+matrix.dy;
        const double fields[] = {b.radial_xx,b.radial_xy,b.radial_yx,b.radial_yy,b.radial_dx,b.radial_dy,b.radial_fr,b.radial_dr,b.quadratic,b.origin_x,b.origin_y};
        for (unsigned j = 0; j < sizeof(fields)/sizeof(*fields); ++j) if (!isfinite(fields[j])) return GTY_CAPACITY_EXCEEDED;
    } else {
        b.tx = dx*xx+dy*yx; b.ty = dx*xy+dy*yy;
        /* Subtract the transformed origin before projection; a folded bias can
         * move an exact discontinuity sample across its duplicate stop. */
        b.origin_x = matrix.xx*v[0]+matrix.xy*v[1]+matrix.dx; b.origin_y = matrix.yx*v[0]+matrix.yy*v[1]+matrix.dy;
        if (!isfinite(b.tx) || !isfinite(b.ty) || !isfinite(b.origin_x) || !isfinite(b.origin_y)) return GTY_CAPACITY_EXCEEDED;
    }
    const double x[] = {(double)bounds->xMin/64.,(double)bounds->xMax/64.},y[] = {-(double)bounds->yMax/64.,-(double)bounds->yMin/64.};
    for (unsigned a = 0; a < 2u; ++a) for (unsigned c = 0; c < 2u; ++c) {
        double t;
        if (b.radial) { unsigned mode; status = radial_parameter(&b,x[a],y[c],&t,&mode); if (status != GTY_OK) return status; }
        else { t = parameter(&b,x[a],y[c]); if (!isfinite(t) || fabs(t) > 1e12) return GTY_CAPACITY_EXCEEDED; }
    }
    *out = b; return GTY_OK;
}
gty_status gty_svg_sample_brush(const gty_svg_brush *b,double x,double y,gty_svg_color *out) {
    if (b->image_pixels) return gty_svg_image_sample(b,x,y,out);
    if (b->constant) { *out = b->color; return GTY_OK; }
    double t;
    if (b->radial) {
        unsigned mode; gty_status status = radial_parameter(b,x,y,&t,&mode); if (status != GTY_OK) return status;
        if (mode == 0u) { *out = (gty_svg_color){0}; return GTY_OK; }
        if (mode == 2u) { *out = b->spread ? b->average : b->stops[b->count-1u].color; return GTY_OK; }
    }
    else t = parameter(b,x,y);
    if (!isfinite(t) || fabs(t) > 1e12) return GTY_CAPACITY_EXCEEDED;
    if (b->spread == 1u) { t = fmod(t,2.); if (t < 0.) t += 2.; if (t > 1.) t = 2.-t; }
    else if (b->spread == 2u) t -= floor(t);
    if (t < b->stops[0].offset) { *out = b->stops[0].color; return GTY_OK; }
    unsigned lo = 0u,hi = b->count;
    while (lo < hi) { unsigned mid = lo+(hi-lo)/2u; if (b->stops[mid].offset <= t) lo = mid+1u; else hi = mid; }
    const gty_svg_stop *a = &b->stops[lo-1u];
    if (lo == b->count) { *out = a->color; return GTY_OK; }
    const gty_svg_stop *z = &b->stops[lo]; double amount = (t-a->offset)/(z->offset-a->offset);
    for (unsigned c = 0; c < 3u; ++c) out->rgb[c] = (1.-amount)*a->color.rgb[c]+amount*z->color.rgb[c];
    out->foreground = (1.-amount)*a->color.foreground+amount*z->color.foreground;
    out->alpha = (1.-amount)*a->color.alpha+amount*z->color.alpha;
    return GTY_OK;
}
