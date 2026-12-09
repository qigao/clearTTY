#include "svg_tiles.h"
#include "svg_css.h"
#include "svg_math.h"
#include <string.h>

static bool keyword(vstr s,const char *word) { return svg_color_keyword(s,word); }
static cleartty_status tokens(vstr text,vstr *out,unsigned limit,unsigned *count) {
    if (text.len > SVG_XML) return CLEARTTY_CAPACITY_EXCEEDED;
    text = svg_css_trim(text); if (!text.len) return CLEARTTY_INVALID_DATA;
    *count = 0u;
    for (;;) { if (*count == limit) return CLEARTTY_INVALID_DATA; bool more; cleartty_status status = svg_css_take(&text,' ',out+(*count)++,&more); if (status != CLEARTTY_OK) return status; if (!more) return CLEARTTY_OK; }
}
static cleartty_status length(svg_font *owner,vstr text,bool negative,svg_tile_length *out) {
    cleartty_status status = svg_math_length(owner,text,out); if (status != CLEARTTY_OK) return status;
    return !negative && out->unit != SVG_TILE_MATH && out->value < 0. ? CLEARTTY_INVALID_DATA : CLEARTTY_OK;
}
static cleartty_status parse_size(svg_font *owner,vstr value,svg_tile_size *out) {
    vstr parts[2]; unsigned count; cleartty_status status = tokens(value,parts,2u,&count); if (status != CLEARTTY_OK) return status; svg_tile_size result = {0};
    if (keyword(parts[0],"contain") || keyword(parts[0],"cover")) { if (count != 1u) return CLEARTTY_INVALID_DATA; result.sizing = keyword(parts[0],"contain") ? SVG_TILE_CONTAIN : SVG_TILE_COVER; }
    else for (unsigned i = 0; i < count; ++i) if (!keyword(parts[i],"auto")) { status = length(owner,parts[i],false,result.axis+i); if (status != CLEARTTY_OK) return status; }
    *out = result; return CLEARTTY_OK;
}
/* -1 is a length-percentage;0/1 are horizontal edges,2 is center,3/4 vertical. */
static int position_keyword(vstr text) {
    static const char *words[] = {"left","right","center","top","bottom"}; for (unsigned i = 0; i < 5u; ++i) if (keyword(text,words[i])) return (int)i; return -1;
}
static int axis(int k) { return k == 2 ? -1 : k < 2 ? 0 : 1; }
static svg_tile_position edge(int k) { return (svg_tile_position){.fraction = k == 2 ? .5 : k == 1 || k == 4 ? 1. : 0.}; }
static svg_tile_position offset(svg_tile_length n) { return (svg_tile_position){n.unit == SVG_TILE_PERCENT ? n.value : 0.,n.unit == SVG_TILE_LENGTH ? n.value : 0.,n.math,false}; }
static cleartty_status parse_position(svg_font *owner,vstr value,svg_tile_position out[2]) {
    vstr parts[4]; unsigned count; cleartty_status status = tokens(value,parts,4u,&count); if (status != CLEARTTY_OK) return status; svg_tile_position result[2] = {{.fraction = .5},{.fraction = .5}};
    if (count == 1u) { int k = position_keyword(parts[0]); if (k >= 0) result[k >= 3 ? 1u : 0u] = edge(k); else { svg_tile_length n; status = length(owner,parts[0],true,&n); if (status != CLEARTTY_OK) return status; result[0] = offset(n); } }
    else if (count == 2u) {
        int a = position_keyword(parts[0]),b = position_keyword(parts[1]);
        if (a >= 0 && b >= 0) { int ax = axis(a),bx = axis(b); if (ax < 0) ax = bx < 0 ? 0 : 1-bx; if (bx < 0) bx = 1-ax; if (ax == bx) return CLEARTTY_INVALID_DATA; result[ax] = edge(a); result[bx] = edge(b); }
        else for (unsigned i = 0; i < 2u; ++i) { int k = i ? b : a; if (k >= 0) { if (axis(k) >= 0 && axis(k) != (int)i) return CLEARTTY_INVALID_DATA; result[i] = edge(k); } else { svg_tile_length n; status = length(owner,parts[i],true,&n); if (status != CLEARTTY_OK) return status; result[i] = offset(n); } }
    } else {
        svg_tile_position positions[2]; int axes[2]; unsigned used = 0u;
        for (unsigned i = 0u; i < count;) {
            if (used == 2u) return CLEARTTY_INVALID_DATA; int k = position_keyword(parts[i++]); if (k < 0) return CLEARTTY_INVALID_DATA; axes[used] = axis(k); positions[used] = edge(k);
            if (i < count && position_keyword(parts[i]) < 0) {
                if (k == 2) return CLEARTTY_INVALID_DATA; svg_tile_length n; status = length(owner,parts[i++],true,&n); if (status != CLEARTTY_OK) return status;
                bool end = k == 1 || k == 4;
                if (n.unit == SVG_TILE_MATH) { positions[used].math = n.math; positions[used].end = end; }
                else if (n.unit == SVG_TILE_PERCENT) { positions[used].fraction = end ? 1.-n.value : n.value; if (end && n.value != 0. && positions[used].fraction == 1.) return CLEARTTY_CAPACITY_EXCEEDED; }
                else positions[used].length = end ? -n.value : n.value;
            }
            ++used;
        }
        if (used != 2u) return CLEARTTY_INVALID_DATA; if (axes[0] < 0) axes[0] = axes[1] < 0 ? 0 : 1-axes[1]; if (axes[1] < 0) axes[1] = 1-axes[0]; if (axes[0] == axes[1]) return CLEARTTY_INVALID_DATA; result[axes[0]] = positions[0]; result[axes[1]] = positions[1];
    }
    memcpy(out,result,sizeof(result)); return CLEARTTY_OK;
}
cleartty_status svg_tile_parse_size(svg_font *o,vstr value,svg_tile_size *out) { unsigned checkpoint = o->math_count; cleartty_status status = parse_size(o,value,out); if (status != CLEARTTY_OK) o->math_count = checkpoint; return status; }
cleartty_status svg_tile_parse_position(svg_font *o,vstr value,svg_tile_position out[2]) { unsigned checkpoint = o->math_count; cleartty_status status = parse_position(o,value,out); if (status != CLEARTTY_OK) o->math_count = checkpoint; return status; }
static unsigned repeat(vstr text) { static const char *words[] = {"no-repeat","repeat","space","round"}; for (unsigned i = 0; i < 4u; ++i) if (keyword(text,words[i])) return i; return UINT_MAX; }
cleartty_status svg_tile_parse_repeat(vstr value,unsigned out[2]) {
    vstr parts[2]; unsigned count; cleartty_status status = tokens(value,parts,2u,&count); if (status != CLEARTTY_OK) return status; unsigned result[2];
    if (count == 1u && (keyword(parts[0],"repeat-x") || keyword(parts[0],"repeat-y"))) { result[0] = keyword(parts[0],"repeat-x") ? SVG_TILE_REPEAT : SVG_TILE_NONE; result[1] = result[0] == SVG_TILE_REPEAT ? SVG_TILE_NONE : SVG_TILE_REPEAT; }
    else { result[0] = repeat(parts[0]); result[1] = count == 1u ? result[0] : repeat(parts[1]); if (result[0] == UINT_MAX || result[1] == UINT_MAX) return CLEARTTY_INVALID_DATA; }
    memcpy(out,result,sizeof(result)); return CLEARTTY_OK;
}
cleartty_status svg_tile_parse_box(vstr value,bool clipping,unsigned *out) {
    if (value.len > SVG_XML) return CLEARTTY_CAPACITY_EXCEEDED;
    static const char *words[] = {"content-box","padding-box","border-box","fill-box","stroke-box","view-box","no-clip"}; value = svg_css_trim(value);
    for (unsigned i = 0; i < (clipping ? 7u : 6u); ++i) if (keyword(value,words[i])) { *out = i; return CLEARTTY_OK; }
    return CLEARTTY_INVALID_DATA;
}
