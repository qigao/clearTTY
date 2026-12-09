#include <cleartty/nerd_font.h>
#include "constraint_internal.h"
#include <stddef.h>

static double lesser_scale(double left, double right) { return left < right ? left : right; }

cleartty_nf_transform nf_transform_for_height(const cleartty_nf_constraint *constraint,
    double glyph_width, double glyph_height, double cell_width, double cell_height,
    unsigned constraint_width, double icon_height_scale) {
    cleartty_nf_transform transform = {1.0, 1.0, 0.0, 0.0};
    double target_width;
    double target_height;
    double align_height;
    double sx;
    double sy;
    double group_width;
    double group_height;
    double left;
    double top;
    double pad[4];
    unsigned index;
    if (constraint == NULL || glyph_width <= 0.0 || glyph_height <= 0.0 ||
        cell_width <= 0.0 || cell_height <= 0.0 || constraint_width == 0u) return transform;
    if (constraint_width > constraint->max_width) constraint_width = constraint->max_width;
    if (constraint_width == 0u || constraint->rel_w <= 0.0f || constraint->rel_h <= 0.0f)
        return transform;
    group_width = glyph_width / constraint->rel_w;
    group_height = glyph_height / constraint->rel_h;
    for (index = 0u; index < 4u; ++index) {
        pad[index] = constraint->pad[index];
        if (constraint->size == CLEARTTY_NF_SIZE_STRETCH && pad[index] < 0.0) pad[index] = 0.0;
    }
    target_width = cell_width *
        ((double)constraint_width - pad[0] - pad[1]);
    align_height = cell_height *
        (1.0 - pad[2] - pad[3]);
    target_height = align_height * (constraint->height == 1u ? icon_height_scale : 1.0);
    if (target_width < 0.0) target_width = 0.0;
    if (target_height < 0.0) target_height = 0.0;
    if (align_height < 0.0) align_height = 0.0;
    sx = target_width / group_width;
    sy = target_height / group_height;
    if (constraint->size == CLEARTTY_NF_SIZE_FIT) sx = sy = lesser_scale(1.0, lesser_scale(sx, sy));
    else if (constraint->size == CLEARTTY_NF_SIZE_COVER) sx = sy = lesser_scale(sx, sy);
    else if (constraint->size == CLEARTTY_NF_SIZE_FIT_COVER1) {
        sy = lesser_scale(sx, sy);
        if (constraint_width > 1u && sy > 1.0) {
            double single_width = cell_width *
                (1.0 - pad[0] - pad[1]);
            double single_scale = lesser_scale(single_width / group_width,
                                           target_height / group_height);
            sy = single_scale > 1.0 ? single_scale : 1.0;
        }
        sx = sy;
    }
    else if (constraint->size == CLEARTTY_NF_SIZE_NONE) sx = sy = 1.0;
    if (constraint->max_xy_ratio > 0.0f &&
        group_width * sx > group_height * sy * constraint->max_xy_ratio)
        sx = group_height * sy * constraint->max_xy_ratio / group_width;
    transform.scale_x = sx;
    transform.scale_y = sy;
    left = pad[0] * cell_width;
    top = pad[2] * cell_height;
    if (constraint->align_h == CLEARTTY_NF_ALIGN_CENTER)
        transform.translate_x = left + (target_width - group_width * sx) * 0.5;
    else if (constraint->align_h == CLEARTTY_NF_ALIGN_CENTER1)
        transform.translate_x = lesser_scale(cell_width, cell_width * (double)constraint_width) * 0.5 -
            group_width * sx * 0.5;
    else if (constraint->align_h == CLEARTTY_NF_ALIGN_END)
        transform.translate_x = left + target_width - group_width * sx;
    else transform.translate_x = left;
    if (transform.translate_x < left) transform.translate_x = left;
    if (constraint->align_v == CLEARTTY_NF_ALIGN_CENTER || constraint->align_v == CLEARTTY_NF_ALIGN_CENTER1)
        transform.translate_y = top + (align_height - group_height * sy) * 0.5;
    else if (constraint->align_v == CLEARTTY_NF_ALIGN_END)
        transform.translate_y = top + align_height - group_height * sy;
    else transform.translate_y = top;
    transform.translate_x += group_width * sx * constraint->rel_x;
    transform.translate_y += group_height * sy * constraint->rel_y;
    return transform;
}

cleartty_nf_transform cleartty_nf_transform_for(const cleartty_nf_constraint *constraint,
    double glyph_width, double glyph_height, double cell_width, double cell_height,
    unsigned constraint_width) {
    return nf_transform_for_height(constraint, glyph_width, glyph_height,
        cell_width, cell_height, constraint_width, 1.0);
}
