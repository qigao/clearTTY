#include "svg_private.h"
#include <math.h>

cleartty_status svg_mask_box(svg_font *o,unsigned kind,bool clipping,unsigned subject,bool own,svg_matrix reference,svg_style style,unsigned *visits,svg_box *out) {
    if (kind > SVG_BOX_NONE || (kind == SVG_BOX_NONE && !clipping)) return CLEARTTY_INVALID_DATA;
    if (kind == SVG_BOX_NONE) { *out = (svg_box){0}; return CLEARTTY_OK; }
    if (kind == SVG_BOX_VIEW) {
        cleartty_status status = svg_take_work(o,16u); if (status != CLEARTTY_OK) return status;
        const svg_viewport *v = &o->viewport; double x = v->has_box ? v->box[0] : 0.,y = v->has_box ? v->box[1] : 0.,w = v->has_box ? v->box[2] : v->width,h = v->has_box ? v->box[3] : v->height;
        if (!isfinite(x) || !isfinite(y) || !isfinite(w) || !isfinite(h) || w < 0. || h < 0. || !isfinite(x+w) || !isfinite(y+h) || (w > 0. && x+w == x) || (h > 0. && y+h == y)) return CLEARTTY_CAPACITY_EXCEEDED;
        *out = (svg_box){x,y,x+w,y+h,true}; return CLEARTTY_OK;
    }
    bool stroke = kind == SVG_BOX_STROKE || (clipping && kind == SVG_BOX_BORDER);
    return stroke ? svg_stroke_bounds(o,subject,own,reference,style,visits,out) : svg_geometry_bounds(o,subject,own,reference,style,visits,out);
}

cleartty_status svg_mask_region(svg_font *o,unsigned mask,unsigned subject,bool own,svg_matrix parent,svg_style inherited,unsigned *visits,svg_mask_frame *out) {
    const svg_node *n = &o->nodes[mask]; svg_mask_frame frame = {.content = parent,.region = parent,.viewport = o->viewport};
    svg_box box = {0}; svg_matrix object = svg_identity();
    if (n->mask_object || n->mask_content_object) {
        cleartty_status status = svg_geometry_bounds(o,subject,own,parent,inherited,visits,&box); if (status != CLEARTTY_OK) return status;
        if (!box.present || box.right == box.left || box.bottom == box.top) { frame.ignored = true; *out = frame; return CLEARTTY_OK; }
        object = (svg_matrix){box.right-box.left,0,0,box.bottom-box.top,box.left,box.top};
        if (n->mask_content_object) {
            status = svg_multiply(parent,object,&frame.content); if (status != CLEARTTY_OK) return status;
            /* Object units establish a unit-square user viewport for percentages. */
            frame.viewport = (svg_viewport){.width = 1.,.height = 1.,.align_x = .5,.align_y = .5};
        }
    }
    double values[4];
    for (unsigned i = 0; i < 4u; ++i) { cleartty_status status = svg_frame_length(o,&n->frame,i,n->mask_object,&values[i]); if (status != CLEARTTY_OK) return status; }
    if (n->mask_object) {
        cleartty_status status = svg_multiply(parent,object,&frame.region); if (status != CLEARTTY_OK) return status;
    }
    svg_matrix position = svg_identity(); position.dx = values[0]; position.dy = values[1];
    cleartty_status status = svg_multiply(frame.region,position,&frame.region); if (status != CLEARTTY_OK) return status;
    frame.width = values[2]; frame.height = values[3];
    *out = frame; return CLEARTTY_OK;
}
