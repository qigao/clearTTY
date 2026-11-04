#ifndef CLEARTTY_COLR_BLEND_INTERNAL_H
#define CLEARTTY_COLR_BLEND_INTERNAL_H
/* Pure fixed-color blend. Admitted mode12..27 and finite linear premultiplied
 * source/backdrop RGBA in[0,1] required. Inputs borrow for this call; out is distinct. */
void gty_colr_blend(unsigned mode, const double source[4], const double backdrop[4], double out[4]);
#endif
