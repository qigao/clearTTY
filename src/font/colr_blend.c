#include "colr_blend_internal.h"
#include <ft2build.h>
#include FT_COLOR_H
#include <math.h>
#include <stdlib.h>

static double gty_colr_lum(const double c[3]) { return .3*c[0]+.59*c[1]+.11*c[2]; }
static double gty_colr_sat(const double c[3]) { return fmax(c[0],fmax(c[1],c[2]))-fmin(c[0],fmin(c[1],c[2])); }
static void gty_colr_set_lum(double c[3], double lum) {
    double delta = lum-gty_colr_lum(c);
    for (unsigned i = 0u; i < 3u; ++i) c[i] += delta;
    double minimum = fmin(c[0],fmin(c[1],c[2])), maximum = fmax(c[0],fmax(c[1],c[2]));
    /* ClipColor preserves luminosity; each input channel range is <=1. */
    if (minimum < 0.) for (unsigned i = 0u; i < 3u; ++i) c[i] = lum+(c[i]-lum)*lum/(lum-minimum);
    if (maximum > 1.) for (unsigned i = 0u; i < 3u; ++i) c[i] = lum+(c[i]-lum)*(1.-lum)/(maximum-lum);
}
static void gty_colr_set_sat(double c[3], double sat) {
    unsigned order[] = {0u,1u,2u};
    /* Fixed three-channel ordering, preserving equal-channel positions. */
    for (unsigned i = 1u; i < 3u; ++i) for (unsigned j = i; j != 0u && c[order[j]] < c[order[j-1u]]; --j) {
        unsigned temporary = order[j]; order[j] = order[j-1u]; order[j-1u] = temporary;
    }
    unsigned low = order[0], mid = order[1], high = order[2];
    if (c[high] > c[low]) {
        c[mid] = (c[mid]-c[low])*sat/(c[high]-c[low]); c[high] = sat;
    } else c[mid] = c[high] = 0.;
    c[low] = 0.;
}
static double gty_colr_separable(unsigned mode, double s, double b) {
    switch (mode) {
    case FT_COLR_COMPOSITE_SCREEN: return b+s-b*s;
    case FT_COLR_COMPOSITE_OVERLAY: return b <= .5 ? 2.*b*s : 1.-2.*(1.-b)*(1.-s);
    case FT_COLR_COMPOSITE_DARKEN: return fmin(b,s);
    case FT_COLR_COMPOSITE_LIGHTEN: return fmax(b,s);
    case FT_COLR_COMPOSITE_COLOR_DODGE: return b == 0. ? 0. : s == 1. ? 1. : fmin(1.,b/(1.-s));
    case FT_COLR_COMPOSITE_COLOR_BURN: return b == 1. ? 1. : s == 0. ? 0. : 1.-fmin(1.,(1.-b)/s);
    case FT_COLR_COMPOSITE_HARD_LIGHT: return s <= .5 ? 2.*b*s : 1.-2.*(1.-b)*(1.-s);
    case FT_COLR_COMPOSITE_SOFT_LIGHT: {
        double d = b <= .25 ? ((16.*b-12.)*b+4.)*b : sqrt(b);
        return s <= .5 ? b-(1.-2.*s)*b*(1.-b) : b+(2.*s-1.)*(d-b);
    }
    case FT_COLR_COMPOSITE_DIFFERENCE: return fabs(b-s);
    case FT_COLR_COMPOSITE_EXCLUSION: return b+s-2.*b*s;
    case FT_COLR_COMPOSITE_MULTIPLY: return b*s;
    default: abort(); /* Owning graph admits only the listed separable modes. */
    }
}
void gty_colr_blend(unsigned mode, const double source[4], const double backdrop[4], double out[4]) {
    if (mode == FT_COLR_COMPOSITE_PLUS) {
        for (unsigned c = 0u; c < 4u; ++c) out[c] = fmin(1.,source[c]+backdrop[c]);
        return;
    }
    double s[3],b[3],blend[3];
    for (unsigned c = 0u; c < 3u; ++c) {
        s[c] = source[3] == 0. ? 0. : source[c]/source[3];
        b[c] = backdrop[3] == 0. ? 0. : backdrop[c]/backdrop[3];
        blend[c] = mode == FT_COLR_COMPOSITE_HSL_SATURATION || mode == FT_COLR_COMPOSITE_HSL_LUMINOSITY ? b[c] : s[c];
    }
    if (mode < FT_COLR_COMPOSITE_HSL_HUE) {
        for (unsigned c = 0u; c < 3u; ++c) blend[c] = gty_colr_separable(mode,s[c],b[c]);
    } else {
        if (mode == FT_COLR_COMPOSITE_HSL_HUE) gty_colr_set_sat(blend,gty_colr_sat(b));
        if (mode == FT_COLR_COMPOSITE_HSL_SATURATION) gty_colr_set_sat(blend,gty_colr_sat(s));
        gty_colr_set_lum(blend,mode == FT_COLR_COMPOSITE_HSL_LUMINOSITY ? gty_colr_lum(s) : gty_colr_lum(b));
    }
    for (unsigned c = 0u; c < 3u; ++c)
        out[c] = source[c]*(1.-backdrop[3])+backdrop[c]*(1.-source[3])+source[3]*backdrop[3]*blend[c];
    out[3] = source[3]+backdrop[3]*(1.-source[3]);
}
