#include "svg_private.h"
#include <math.h>

bool gty_svg_vector_coordinates(const gty_svg_node *n,gty_svg_style s) {
    return (s.vector_effect&(GTY_SVG_VECTOR_SIZE|GTY_SVG_VECTOR_ROTATION|GTY_SVG_VECTOR_POSITION)) &&
        (n->type == GTY_SVG_ROOT || n->type == GTY_SVG_GROUP || n->type == GTY_SVG_SHAPE || n->type == GTY_SVG_USE || n->type == GTY_SVG_VIEWPORT || n->type == GTY_SVG_SYMBOL || n->type == GTY_SVG_IMAGE);
}
bool gty_svg_vector_stroke(gty_svg_style s) { return (s.vector_effect&(GTY_SVG_VECTOR_STROKE|GTY_SVG_VECTOR_SIZE)) != 0u; }

gty_status gty_svg_vector_host(gty_svg_matrix m,gty_svg_matrix local,unsigned effects,gty_svg_matrix *out) {
    if (effects&(GTY_SVG_VECTOR_SIZE|GTY_SVG_VECTOR_ROTATION)) {
        double det; gty_status status = gty_svg_determinant(m,&det); if (status != GTY_OK) return status;
        double scale = sqrt(fabs(det));
        /* The draft's singular-to-none substitution conflicts with strict failure. */
        if ((effects&GTY_SVG_VECTOR_SIZE) && scale == 0.) return GTY_INVALID_DATA;
        if (effects&GTY_SVG_VECTOR_ROTATION) {
            m.xx = m.yy = effects&GTY_SVG_VECTOR_SIZE ? 1. : scale; m.xy = m.yx = 0.;
        } else {
            const double before[] = {m.xx,m.xy,m.yx,m.yy};
            m.xx /= scale; m.xy /= scale; m.yx /= scale; m.yy /= scale;
            const double after[] = {m.xx,m.xy,m.yx,m.yy};
            for (unsigned i = 0; i < 4u; ++i) if (!isfinite(after[i]) || (before[i] != 0. && after[i] == 0.)) return GTY_CAPACITY_EXCEEDED;
        }
    }
    if (effects&GTY_SVG_VECTOR_POSITION) { m.dx = local.dx; m.dy = local.dy; }
    return gty_svg_multiply(gty_svg_identity(),m,out);
}
static gty_status scale_rows(gty_svg_matrix m,double x,double y,gty_svg_matrix *out) {
    gty_svg_matrix scaled = {m.xx*x,m.xy*x,m.yx*y,m.yy*y,m.dx*x,m.dy*y};
    const double before[] = {m.xx,m.xy,m.yx,m.yy,m.dx,m.dy},after[] = {scaled.xx,scaled.xy,scaled.yx,scaled.yy,scaled.dx,scaled.dy};
    for (unsigned i = 0; i < 6u; ++i) if (!isfinite(after[i]) || (before[i] != 0. && after[i] == 0.)) return GTY_CAPACITY_EXCEEDED;
    *out = scaled; return GTY_OK;
}
gty_status gty_svg_vector_device(gty_svg_font *o,const gty_svg_node *n,gty_svg_style s,gty_svg_matrix m,gty_svg_matrix *out) {
    if (!gty_svg_vector_coordinates(n,s)) { *out = m; return GTY_OK; }
    gty_status status = gty_svg_take_work(o,32u); if (status != GTY_OK) return status;
    double sx = (double)o->face->size->metrics.x_scale/(65536.*64.),sy = (double)o->face->size->metrics.y_scale/(65536.*64.);
    if (!isfinite(sx) || !isfinite(sy) || sx <= 0. || sy <= 0.) return GTY_CAPACITY_EXCEEDED;
    gty_svg_matrix host,device; status = scale_rows(m,1./sx,1./sy,&host); if (status != GTY_OK) return status;
    status = gty_svg_vector_host(host,n->matrix,s.vector_effect,&host); if (status != GTY_OK) return status;
    status = scale_rows(host,sx,sy,&device); if (status != GTY_OK) return status;
    return gty_svg_multiply(gty_svg_identity(),device,out);
}
gty_status gty_svg_inverse(gty_svg_matrix m,gty_svg_matrix *out) {
    double det; gty_status status = gty_svg_determinant(m,&det); if (status != GTY_OK) return status;
    if (det == 0.) return GTY_INVALID_DATA;
    gty_svg_matrix inverse = {m.yy/det,-m.xy/det,-m.yx/det,m.xx/det,0,0};
    inverse.dx = -fma(inverse.xx,m.dx,inverse.xy*m.dy); inverse.dy = -fma(inverse.yx,m.dx,inverse.yy*m.dy);
    const double before[] = {m.yy,m.xy,m.yx,m.xx},after[] = {inverse.xx,inverse.xy,inverse.yx,inverse.yy};
    for (unsigned i = 0; i < 4u; ++i) if (before[i] != 0. && after[i] == 0.) return GTY_CAPACITY_EXCEEDED;
    if ((m.dx != 0. || m.dy != 0.) && inverse.dx == 0. && inverse.dy == 0.) return GTY_CAPACITY_EXCEEDED;
    return gty_svg_multiply(gty_svg_identity(),inverse,out);
}
