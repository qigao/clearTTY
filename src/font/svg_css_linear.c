#include "svg_linear.h"
#include "svg_css.h"
#include "svg_math.h"
#include <math.h>
#include <string.h>

enum { LINEAR_PREPARE_WORK = 64 };
static bool keyword(vstr s,const char *word) { return svg_color_keyword(s,word); }
static bool magnitude(double n) { return isfinite(n) && fabs(n) <= 1e12; }
static bool numeric(vstr s) { return s.len && ((s.data[0] >= '0' && s.data[0] <= '9') || s.data[0] == '+' || s.data[0] == '-' || s.data[0] == '.'); }
static unsigned function(vstr text) {
    static const char *names[] = {"linear-gradient(","repeating-linear-gradient("};
    for (unsigned i = 0; i < 2u; ++i) { size_t n = strlen(names[i]); if (text.len >= n && keyword(vstr_from_buf(text.data,n),names[i])) return i+1u; } return 0u;
}
bool svg_css_linear_function(vstr text) { return function(text) != 0u; }
static cleartty_status words(vstr text,vstr out[3],unsigned *count) {
    *count = 0u; for (;;) { if (*count == 3u) return CLEARTTY_INVALID_DATA; bool more; cleartty_status status = svg_css_take(&text,' ',out+(*count)++,&more); if (status != CLEARTTY_OK) return status; if (!more) return CLEARTTY_OK; }
}
static cleartty_status direction(svg_font *o,vstr text,svg_css_linear *g) {
    vstr parts[3]; unsigned count; cleartty_status status = words(text,parts,&count); if (status != CLEARTTY_OK) return status;
    if (!keyword(parts[0],"to")) return count == 1u ? svg_math_angle(o,parts[0],&g->angle) : CLEARTTY_INVALID_DATA;
    if (count < 2u) return CLEARTTY_INVALID_DATA; int x = 0,y = 0;
    for (unsigned i = 1; i < count; ++i) {
        if (keyword(parts[i],"left") || keyword(parts[i],"right")) { if (x) return CLEARTTY_INVALID_DATA; x = keyword(parts[i],"left") ? -1 : 1; }
        else if (keyword(parts[i],"top") || keyword(parts[i],"bottom")) { if (y) return CLEARTTY_INVALID_DATA; y = keyword(parts[i],"top") ? -1 : 1; }
        else return CLEARTTY_INVALID_DATA;
    }
    if (x && y) { g->corner_x = x; g->corner_y = y; }
    else g->angle = x ? x > 0 ? 90. : 270. : y > 0 ? 180. : 0.;
    return CLEARTTY_OK;
}
static cleartty_status stop(svg_font *o,vstr text,svg_css_stop scratch[SVG_STOPS],unsigned *count) {
    vstr parts[3]; unsigned n; cleartty_status status = words(text,parts,&n); if (status != CLEARTTY_OK) return status;
    svg_css_stop s = {0}; status = svg_parse_palette_color(o,parts[0],&s.color); if (status != CLEARTTY_OK) return status;
    if (s.color.kind != SVG_FIXED && s.color.kind != SVG_CURRENT) return CLEARTTY_INVALID_DATA;
    unsigned needed = n == 3u ? 2u : 1u; if (needed > SVG_STOPS-*count) return CLEARTTY_CAPACITY_EXCEEDED;
    for (unsigned i = 0; i < needed; ++i) { s.specified = n > 1u; if (s.specified) { status = svg_math_length(o,parts[i+1u],&s.position); if (status != CLEARTTY_OK) return status; } scratch[(*count)++] = s; }
    return CLEARTTY_OK;
}
static cleartty_status hint(svg_font *o,vstr text,svg_css_stop scratch[SVG_STOPS],unsigned *count) {
    if (!*count || scratch[*count-1u].hint) return CLEARTTY_INVALID_DATA;
    if (*count == SVG_STOPS) return CLEARTTY_CAPACITY_EXCEEDED;
    svg_css_stop s = {.specified = true,.hint = true}; cleartty_status status = svg_math_length(o,text,&s.position); if (status != CLEARTTY_OK) return status;
    scratch[(*count)++] = s; return CLEARTTY_OK;
}
static cleartty_status parse(svg_font *o,vstr text,unsigned *index) {
    if (text.len > SVG_XML || text.len > o->work_left) return CLEARTTY_CAPACITY_EXCEEDED; o->work_left -= text.len;
    text = svg_css_trim(text); unsigned kind = function(text); if (!kind || text.data[text.len-1u] != ')') return CLEARTTY_INVALID_DATA;
    size_t prefix = kind == 1u ? sizeof("linear-gradient(")-1u : sizeof("repeating-linear-gradient(")-1u;
    vstr body = svg_css_trim(vstr_from_buf(text.data+prefix,text.len-prefix-1u)),item; bool more;
    cleartty_status status = svg_css_take(&body,',',&item,&more); if (status != CLEARTTY_OK || !item.len) return status != CLEARTTY_OK ? status : CLEARTTY_INVALID_DATA;
    svg_css_linear g = {.angle = 180.,.repeat = kind == 2u}; svg_css_stop scratch[SVG_STOPS]; unsigned colors = 0u;
    vstr initial = item,first; bool following; status = svg_css_take(&initial,' ',&first,&following); if (status != CLEARTTY_OK) return status;
    if (keyword(first,"to") || numeric(first) || svg_math_function(first)) { status = direction(o,item,&g); if (status != CLEARTTY_OK) return status; if (!more) return CLEARTTY_INVALID_DATA; }
    else { status = stop(o,item,scratch,&g.count); if (status != CLEARTTY_OK) return status; ++colors; }
    while (more) {
        status = svg_css_take(&body,',',&item,&more); if (status != CLEARTTY_OK || !item.len) return status != CLEARTTY_OK ? status : CLEARTTY_INVALID_DATA;
        if (numeric(item) || svg_math_function(item)) status = hint(o,item,scratch,&g.count);
        else { status = stop(o,item,scratch,&g.count); ++colors; }
        if (status != CLEARTTY_OK) return status;
    }
    if (colors < 2u || scratch[g.count-1u].hint) return CLEARTTY_INVALID_DATA;
    if (o->css_linear_count == SVG_CSS_GRADIENTS || g.count > SVG_CSS_STOPS-o->css_stop_count) return CLEARTTY_CAPACITY_EXCEEDED;
    g.first = o->css_stop_count; memcpy(o->css_stops+g.first,scratch,g.count*sizeof(*scratch)); o->css_stop_count += g.count; *index = o->css_linear_count; o->css_linear[o->css_linear_count++] = g; return CLEARTTY_OK;
}
cleartty_status svg_css_linear_parse(svg_font *o,vstr text,unsigned *index) { unsigned checkpoint = o->math_count; cleartty_status status = parse(o,text,index); if (status != CLEARTTY_OK) o->math_count = checkpoint; return status; }
cleartty_status svg_css_linear_prepare(svg_font *o,unsigned index,double width,double height,svg_paint current,svg_linear_stop scratch[SVG_STOPS],svg_linear *out) {
    if (index >= o->css_linear_count || width <= 0. || height <= 0. || (current.kind != SVG_FIXED && current.kind != SVG_CURRENT)) return CLEARTTY_INVALID_DATA;
    if (!magnitude(width) || !magnitude(height)) return CLEARTTY_CAPACITY_EXCEEDED;
    const svg_css_linear *g = o->css_linear+index; cleartty_status status = svg_take_work(o,(uint64_t)g->count*LINEAR_PREPARE_WORK); if (status != CLEARTTY_OK) return status;
    double x,y;
    if (g->corner_x) { double diagonal = hypot(width,height); x = g->corner_x*height/diagonal; y = g->corner_y*width/diagonal; }
    else {
        double degrees = fmod(g->angle,360.);
        if (degrees == 0.) { x = 0.; y = -1.; } else if (degrees == 90. || degrees == -270.) { x = 1.; y = 0.; } else if (degrees == 180. || degrees == -180.) { x = 0.; y = 1.; } else if (degrees == 270. || degrees == -90.) { x = -1.; y = 0.; }
        else { double radians = degrees*(3.14159265358979323846/180.); if (radians == 0.) return CLEARTTY_CAPACITY_EXCEEDED; x = sin(radians); y = -cos(radians); }
    }
    double a = fabs(width*x),b = fabs(height*y),length = a+b;
    if (!magnitude(length) || length <= 0. || (x != 0. && a == 0.) || (y != 0. && b == 0.)) return CLEARTTY_CAPACITY_EXCEEDED;
    bool specified[SVG_STOPS];
    for (unsigned i = 0; i < g->count; ++i) {
        const svg_css_stop *s = o->css_stops+g->first+i; svg_paint p = s->color.kind == SVG_CURRENT ? current : s->color;
        svg_color color = {.foreground = p.kind == SVG_CURRENT ? 1. : 0.,.alpha = p.alpha}; if (p.kind == SVG_FIXED) memcpy(color.rgb,p.rgb,sizeof(color.rgb));
        double offset = 0.; specified[i] = s->specified;
        if (s->specified) {
            double value = s->position.value; if (s->position.unit == SVG_TILE_MATH) { status = svg_math_evaluate(o,s->position.math,length,&value); if (status != CLEARTTY_OK) return status; }
            offset = s->position.unit == SVG_TILE_PERCENT ? value : value/length; if (!magnitude(offset) || (value != 0. && offset == 0.)) return CLEARTTY_CAPACITY_EXCEEDED;
        }
        scratch[i] = (svg_linear_stop){.offset = offset, .color = color};
    }
    if (!specified[0]) { scratch[0].offset = 0.; specified[0] = true; } if (!specified[g->count-1u]) { scratch[g->count-1u].offset = 1.; specified[g->count-1u] = true; }
    double largest = scratch[0].offset; for (unsigned i = 1; i < g->count; ++i) if (specified[i]) { if (scratch[i].offset < largest) scratch[i].offset = largest; else largest = scratch[i].offset; }
    unsigned begin = 0u;
    for (unsigned i = 1; i < g->count; ++i) if (specified[i]) {
        double lo = scratch[begin].offset,hi = scratch[i].offset;
        for (unsigned j = begin+1u; j < i; ++j) { double value = fma((double)(j-begin)/(i-begin),hi-lo,lo); if (hi > lo && !(value > scratch[j-1u].offset && value < hi)) return CLEARTTY_CAPACITY_EXCEEDED; scratch[j].offset = value; }
        begin = i;
    }
    unsigned count = 0u;
    for (unsigned i = 0; i < g->count; ++i) {
        if (o->css_stops[g->first+i].hint) {
            double lo = scratch[count-1u].offset,hi = scratch[i+1u].offset,at = scratch[i].offset,power = 1.;
            if (hi > lo) {
                if (at == lo) power = 0.; else if (at == hi) power = -1.;
                else { double h = (at-lo)/(hi-lo); if (!(h > 0. && h < 1.)) return CLEARTTY_CAPACITY_EXCEEDED; power = log(.5)/log(h); if (!isfinite(power) || power <= 0.) return CLEARTTY_CAPACITY_EXCEEDED; }
            }
            scratch[count-1u].hinted = true; scratch[count-1u].power = power;
        } else scratch[count++] = scratch[i];
    }
    *out = (svg_linear){x,y,scratch,count,g->repeat}; return CLEARTTY_OK;
}
