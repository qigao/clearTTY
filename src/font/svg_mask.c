#include "svg_private.h"
#include <math.h>

gty_status gty_svg_mask_box(gty_svg_font *o,unsigned kind,bool clipping,unsigned subject,bool own,gty_svg_matrix reference,gty_svg_style style,unsigned *visits,gty_svg_box *out) {
    if (kind > GTY_SVG_BOX_NONE || (kind == GTY_SVG_BOX_NONE && !clipping)) return GTY_INVALID_DATA;
    if (kind == GTY_SVG_BOX_NONE) { *out = (gty_svg_box){0}; return GTY_OK; }
    if (kind == GTY_SVG_BOX_VIEW) {
        gty_status status = gty_svg_take_work(o,16u); if (status != GTY_OK) return status;
        const gty_svg_viewport *v = &o->viewport; double x = v->has_box ? v->box[0] : 0.,y = v->has_box ? v->box[1] : 0.,w = v->has_box ? v->box[2] : v->width,h = v->has_box ? v->box[3] : v->height;
        if (!isfinite(x) || !isfinite(y) || !isfinite(w) || !isfinite(h) || w < 0. || h < 0. || !isfinite(x+w) || !isfinite(y+h) || (w > 0. && x+w == x) || (h > 0. && y+h == y)) return GTY_CAPACITY_EXCEEDED;
        *out = (gty_svg_box){x,y,x+w,y+h,true}; return GTY_OK;
    }
    bool stroke = kind == GTY_SVG_BOX_STROKE || (clipping && kind == GTY_SVG_BOX_BORDER);
    return stroke ? gty_svg_stroke_bounds(o,subject,own,reference,style,visits,out) : gty_svg_geometry_bounds(o,subject,own,reference,style,visits,out);
}

gty_status gty_svg_mask_region(gty_svg_font *o,unsigned mask,unsigned subject,bool own,gty_svg_matrix parent,gty_svg_style inherited,unsigned *visits,gty_svg_mask_frame *out) {
    const gty_svg_node *n = &o->nodes[mask]; gty_svg_mask_frame frame = {.content = parent,.region = parent,.viewport = o->viewport};
    gty_svg_box box = {0}; gty_svg_matrix object = gty_svg_identity();
    if (n->mask_object || n->mask_content_object) {
        gty_status status = gty_svg_geometry_bounds(o,subject,own,parent,inherited,visits,&box); if (status != GTY_OK) return status;
        if (!box.present || box.right == box.left || box.bottom == box.top) { frame.ignored = true; *out = frame; return GTY_OK; }
        object = (gty_svg_matrix){box.right-box.left,0,0,box.bottom-box.top,box.left,box.top};
        if (n->mask_content_object) {
            status = gty_svg_multiply(parent,object,&frame.content); if (status != GTY_OK) return status;
            /* Object units establish a unit-square user viewport for percentages. */
            frame.viewport = (gty_svg_viewport){.width = 1.,.height = 1.,.align_x = .5,.align_y = .5};
        }
    }
    double values[4];
    for (unsigned i = 0; i < 4u; ++i) { gty_status status = gty_svg_frame_length(o,&n->frame,i,n->mask_object,&values[i]); if (status != GTY_OK) return status; }
    if (n->mask_object) {
        gty_status status = gty_svg_multiply(parent,object,&frame.region); if (status != GTY_OK) return status;
    }
    gty_svg_matrix position = gty_svg_identity(); position.dx = values[0]; position.dy = values[1];
    gty_status status = gty_svg_multiply(frame.region,position,&frame.region); if (status != GTY_OK) return status;
    frame.width = values[2]; frame.height = values[3];
    *out = frame; return GTY_OK;
}
