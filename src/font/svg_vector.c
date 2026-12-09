#include "svg_private.h"
#include <math.h>

bool svg_vector_coordinates(const svg_node *n,svg_style s) {
    return (s.vector_effect&(SVG_VECTOR_SIZE|SVG_VECTOR_ROTATION|SVG_VECTOR_POSITION)) &&
        (n->type == SVG_ROOT || n->type == SVG_GROUP || n->type == SVG_SHAPE || n->type == SVG_USE || n->type == SVG_VIEWPORT || n->type == SVG_SYMBOL || n->type == SVG_IMAGE);
}
bool svg_vector_stroke(svg_style s) { return (s.vector_effect&(SVG_VECTOR_STROKE|SVG_VECTOR_SIZE)) != 0u; }

cleartty_status svg_vector_host(svg_matrix m,svg_matrix local,unsigned effects,svg_matrix *out) {
    if (effects&(SVG_VECTOR_SIZE|SVG_VECTOR_ROTATION)) {
        double det; cleartty_status status = svg_determinant(m,&det); if (status != CLEARTTY_OK) return status;
        double scale = sqrt(fabs(det));
        /* The draft's singular-to-none substitution conflicts with strict failure. */
        if ((effects&SVG_VECTOR_SIZE) && scale == 0.) return CLEARTTY_INVALID_DATA;
        if (effects&SVG_VECTOR_ROTATION) {
            m.xx = m.yy = effects&SVG_VECTOR_SIZE ? 1. : scale; m.xy = m.yx = 0.;
        } else {
            const double before[] = {m.xx,m.xy,m.yx,m.yy};
            m.xx /= scale; m.xy /= scale; m.yx /= scale; m.yy /= scale;
            const double after[] = {m.xx,m.xy,m.yx,m.yy};
            for (unsigned i = 0; i < 4u; ++i) if (!isfinite(after[i]) || (before[i] != 0. && after[i] == 0.)) return CLEARTTY_CAPACITY_EXCEEDED;
        }
    }
    if (effects&SVG_VECTOR_POSITION) { m.dx = local.dx; m.dy = local.dy; }
    return svg_multiply(svg_identity(),m,out);
}
static cleartty_status scale_rows(svg_matrix m,double x,double y,svg_matrix *out) {
    svg_matrix scaled = {m.xx*x,m.xy*x,m.yx*y,m.yy*y,m.dx*x,m.dy*y};
    const double before[] = {m.xx,m.xy,m.yx,m.yy,m.dx,m.dy},after[] = {scaled.xx,scaled.xy,scaled.yx,scaled.yy,scaled.dx,scaled.dy};
    for (unsigned i = 0; i < 6u; ++i) if (!isfinite(after[i]) || (before[i] != 0. && after[i] == 0.)) return CLEARTTY_CAPACITY_EXCEEDED;
    *out = scaled; return CLEARTTY_OK;
}
cleartty_status svg_vector_device(svg_font *o,const svg_node *n,svg_style s,svg_matrix m,svg_matrix *out) {
    if (!svg_vector_coordinates(n,s)) { *out = m; return CLEARTTY_OK; }
    cleartty_status status = svg_take_work(o,32u); if (status != CLEARTTY_OK) return status;
    double sx = (double)o->face->size->metrics.x_scale/(65536.*64.),sy = (double)o->face->size->metrics.y_scale/(65536.*64.);
    if (!isfinite(sx) || !isfinite(sy) || sx <= 0. || sy <= 0.) return CLEARTTY_CAPACITY_EXCEEDED;
    svg_matrix host,device; status = scale_rows(m,1./sx,1./sy,&host); if (status != CLEARTTY_OK) return status;
    status = svg_vector_host(host,n->matrix,s.vector_effect,&host); if (status != CLEARTTY_OK) return status;
    status = scale_rows(host,sx,sy,&device); if (status != CLEARTTY_OK) return status;
    return svg_multiply(svg_identity(),device,out);
}
cleartty_status svg_inverse(svg_matrix m,svg_matrix *out) {
    double det; cleartty_status status = svg_determinant(m,&det); if (status != CLEARTTY_OK) return status;
    if (det == 0.) return CLEARTTY_INVALID_DATA;
    svg_matrix inverse = {m.yy/det,-m.xy/det,-m.yx/det,m.xx/det,0,0};
    inverse.dx = -fma(inverse.xx,m.dx,inverse.xy*m.dy); inverse.dy = -fma(inverse.yx,m.dx,inverse.yy*m.dy);
    const double before[] = {m.yy,m.xy,m.yx,m.xx},after[] = {inverse.xx,inverse.xy,inverse.yx,inverse.yy};
    for (unsigned i = 0; i < 4u; ++i) if (before[i] != 0. && after[i] == 0.) return CLEARTTY_CAPACITY_EXCEEDED;
    if ((m.dx != 0. || m.dy != 0.) && inverse.dx == 0. && inverse.dy == 0.) return CLEARTTY_CAPACITY_EXCEEDED;
    return svg_multiply(svg_identity(),inverse,out);
}
