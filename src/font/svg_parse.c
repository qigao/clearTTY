#include "svg_private.h"
#include "svg_css.h"
#include "svg_tiles.h"
#include "svg_math.h"
#include "svg_linear.h"
#include <string.h>
#include <limits.h>
#include <math.h>

static bool equal(vstr a,const char *b) { return vstr_eq(a,vstr_from_cstr(b)); }
static bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
static vstr trim(vstr s) {
    while (s.len && space(*s.data)) { ++s.data; --s.len; }
    while (s.len && space(s.data[s.len-1u])) --s.len;
    return s;
}
static cleartty_status identifier(vstr v) {
    if (v.len == 0u || v.len > SVG_ID) return v.len > SVG_ID ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA;
    for (size_t i = 0; i < v.len; ++i)
        if (!((v.data[i] >= 'A' && v.data[i] <= 'Z') || (v.data[i] >= 'a' && v.data[i] <= 'z') || v.data[i] == '_' ||
            (i && ((v.data[i] >= '0' && v.data[i] <= '9') || v.data[i] == '-' || v.data[i] == '.')))) return CLEARTTY_INVALID_DATA;
    return CLEARTTY_OK;
}
static void fail(svg_font *o,cleartty_status status) {
    if (o->status == CLEARTTY_OK) o->status = status;
    (void)XML_StopParser(o->parser,XML_FALSE);
}
static bool scalar(vstr s,double *v) {
    svg_numbers n = {s,false,CLEARTTY_OK};
    return svg_parse_number(&n,v) && svg_numbers_end(&n);
}
static cleartty_status fraction(vstr s,double *out,bool *percent) {
    s = trim(s); svg_numbers n = {s,false,CLEARTTY_OK};
    if (!svg_parse_number(&n,out)) return n.status == CLEARTTY_OK ? CLEARTTY_INVALID_DATA : n.status;
    *percent = equal(n.rest,"%"); if (*percent) { *out /= 100.; return CLEARTTY_OK; }
    return svg_numbers_end(&n) ? CLEARTTY_OK : CLEARTTY_INVALID_DATA;
}
static cleartty_status local_url(vstr value,vstr *out) {
    if (value.len < 7u || memcmp(value.data,"url(",4u) || value.data[value.len-1u] != ')') return CLEARTTY_INVALID_DATA;
    vstr target = trim(vstr_from_buf(value.data+4u,value.len-5u));
    if (target.len >= 2u && (target.data[0] == '\'' || target.data[0] == '"') && target.data[target.len-1u] == target.data[0]) { ++target.data; target.len -= 2u; }
    if (target.len < 2u || target.data[0] != '#') return CLEARTTY_INVALID_DATA;
    ++target.data; --target.len; cleartty_status status = identifier(target); if (status == CLEARTTY_OK) *out = target;
    return status;
}
static cleartty_status color_property(const svg_font *o,svg_style *s,vstr name,vstr value) {
    bool stop = equal(name,"stop-color");
    unsigned mask = equal(name,"fill") ? SVG_FILL : equal(name,"stroke") ? SVG_STROKE : SVG_COLOR;
    if (svg_color_keyword(value,"inherit") || (!stop && mask == SVG_COLOR && svg_color_keyword(value,"currentcolor"))) {
        if (stop) s->mask |= SVG_STOP_COLOR_INHERIT; else s->mask &= ~mask;
        return CLEARTTY_OK;
    }
    svg_paint p; cleartty_status status = svg_parse_palette_color(o,value,&p); if (status != CLEARTTY_OK) return status;
    if (stop) {
        if (p.kind != SVG_FIXED && p.kind != SVG_CURRENT) return CLEARTTY_INVALID_DATA;
        s->stop_color = p; s->mask &= ~(unsigned)SVG_STOP_COLOR_INHERIT;
    } else {
        if (mask == SVG_COLOR && p.kind != SVG_FIXED) return CLEARTTY_INVALID_DATA;
        if (mask == SVG_FILL) s->fill = p; else if (mask == SVG_STROKE) s->stroke = p; else s->color = p;
        s->mask |= mask;
    }
    return CLEARTTY_OK;
}
static bool paint_order(svg_style *s,vstr value) {
    if (equal(value,"inherit")) { s->mask &= ~(unsigned)SVG_PAINT_ORDER; return true; }
    unsigned order = SVG_ORDER_NORMAL;
    if (!equal(value,"normal")) {
        unsigned rank[3] = {UINT_MAX,UINT_MAX,UINT_MAX},count = 0u;
        if (!value.len) return false;
        while (value.len) {
            size_t length = 0u; while (length < value.len && !space(value.data[length])) ++length;
            vstr word = vstr_from_buf(value.data,length);
            unsigned kind = equal(word,"fill") ? 0u : equal(word,"stroke") ? 1u : equal(word,"markers") ? 2u : UINT_MAX;
            if (kind == UINT_MAX || rank[kind] != UINT_MAX) return false;
            rank[kind] = count++; value = trim(vstr_from_buf(value.data+length,value.len-length));
        }
        for (unsigned i = 0; i < 3u; ++i) if (rank[i] == UINT_MAX) rank[i] = count++;
        order = 0u; for (unsigned i = 0; i < 3u; ++i) order |= i<<(rank[i]*2u);
    }
    s->paint_order = order; s->mask |= SVG_PAINT_ORDER; return true;
}
/* Returns false for unknown as well as unsupported declarations. Inheritance
 * clears a previously specified presentation attribute when inline CSS wins. */
static bool paint_property(svg_style *s,vstr name,vstr value) {
    name = trim(name); value = trim(value); bool inherit = equal(value,"inherit");
    if (equal(name,"fill-opacity") || equal(name,"opacity")) {
        bool local = equal(name,"opacity"); unsigned mask = local ? SVG_OPACITY_INHERIT : SVG_FILL_OPACITY;
        if (inherit) { if (local) s->mask |= mask; else s->mask &= ~mask; return true; }
        double v; if (!scalar(value,&v) || v < 0. || v > 1.) return false;
        if (local) { s->opacity = v; s->mask &= ~mask; } else { s->fill_opacity = v; s->mask |= mask; }
        return true;
    }
    if (equal(name,"fill-rule") || equal(name,"clip-rule")) {
        unsigned mask = equal(name,"fill-rule") ? SVG_RULE : SVG_CLIP_RULE;
        if (inherit) { s->mask &= ~mask; return true; }
        if (!equal(value,"evenodd") && !equal(value,"nonzero")) return false;
        if (mask == SVG_RULE) s->evenodd = equal(value,"evenodd"); else s->clip_evenodd = equal(value,"evenodd");
        s->mask |= mask; return true;
    }
    if (equal(name,"stroke-linecap") || equal(name,"stroke-linejoin")) {
        bool cap = equal(name,"stroke-linecap"); unsigned mask = cap ? SVG_LINECAP : SVG_LINEJOIN;
        if (svg_color_keyword(value,"inherit")) { s->mask &= ~mask; return true; }
        unsigned kind = svg_color_keyword(value,cap ? "butt" : "miter") ? 0u : svg_color_keyword(value,"round") ? 1u : svg_color_keyword(value,cap ? "square" : "bevel") ? 2u : !cap && svg_color_keyword(value,"miter-clip") ? SVG_JOIN_MITER_CLIP : !cap && svg_color_keyword(value,"arcs") ? SVG_JOIN_ARCS : UINT_MAX;
        if (kind == UINT_MAX) return false;
        if (cap) s->linecap = kind; else s->linejoin = kind;
        s->mask |= mask; return true;
    }
    if (equal(name,"vector-effect")) {
        if (svg_color_keyword(value,"inherit")) { s->mask |= SVG_VECTOR_INHERIT; return true; }
        unsigned effects = 0u;
        if (!svg_color_keyword(value,"none")) {
            vstr rest = value;
            while (rest.len) {
                size_t length = 0u; while (length < rest.len && !space(rest.data[length])) ++length;
                vstr token = vstr_from_buf(rest.data,length);
                unsigned bit = svg_color_keyword(token,"non-scaling-stroke") ? SVG_VECTOR_STROKE : svg_color_keyword(token,"non-scaling-size") ? SVG_VECTOR_SIZE : svg_color_keyword(token,"non-rotation") ? SVG_VECTOR_ROTATION : svg_color_keyword(token,"fixed-position") ? SVG_VECTOR_POSITION : 0u;
                if (!bit || (effects&bit)) return false;
                effects |= bit; rest = trim(vstr_from_buf(rest.data+length,rest.len-length));
            }
            if (!effects) return false;
        }
        s->vector_effect = effects; s->mask &= ~(unsigned)SVG_VECTOR_INHERIT; return true;
    }
    if (equal(name,"paint-order")) return paint_order(s,value);
    if (equal(name,"color-interpolation")) return equal(value,"sRGB") || inherit;
    return false;
}
static cleartty_status dash_items(svg_font *o,vstr value,svg_dash *items,unsigned *count) {
    vstr rest = value; bool groups;
    do {
        vstr group; cleartty_status status = svg_css_take(&rest,',',&group,&groups); if (status != CLEARTTY_OK) return status; if (!group.len) return CLEARTTY_INVALID_DATA;
        bool words;
        do {
            vstr word; status = svg_css_take(&group,' ',&word,&words); if (status != CLEARTTY_OK) return status;
            if (*count == SVG_DASHES || *count == SVG_DASH_VALUES-o->dash_count) return CLEARTTY_CAPACITY_EXCEEDED;
            svg_tile_length length; status = svg_math_dash_length(o,word,&length);
            if (status != CLEARTTY_OK) return status; if (length.value < 0.) return CLEARTTY_INVALID_DATA;
            items[(*count)++] = (svg_dash){length.value,length.unit == SVG_TILE_PERCENT,length.math};
        } while (words);
    } while (groups);
    return *count ? CLEARTTY_OK : CLEARTTY_INVALID_DATA;
}
static cleartty_status dash_array(svg_font *o,svg_style *s,vstr value) {
    if (equal(value,"inherit")) { s->mask &= ~(unsigned)SVG_DASH_ARRAY; s->dashes = NULL; s->dash_count = 0u; return CLEARTTY_OK; }
    if (equal(value,"none")) { s->mask |= SVG_DASH_ARRAY; s->dashes = NULL; s->dash_count = 0u; return CLEARTTY_OK; }
    unsigned first = o->dash_count,checkpoint = o->math_count,count = 0u; svg_dash items[SVG_DASHES];
    cleartty_status status = dash_items(o,value,items,&count);
    if (status != CLEARTTY_OK) { o->math_count = checkpoint; return status; }
    memcpy(o->dashes+first,items,count*sizeof(*items)); o->dash_count += count;
    s->mask |= SVG_DASH_ARRAY; s->dashes = o->dashes+first; s->dash_count = count; return CLEARTTY_OK;
}
static cleartty_status marker_reference(svg_style *s,vstr name,vstr value) {
    bool shorthand = equal(name,"marker"),inherit = equal(value,"inherit"),none = equal(value,"none");
    unsigned first = shorthand || equal(name,"marker-start") ? 0u : equal(name,"marker-mid") ? 1u : 2u,last = shorthand ? 3u : first+1u;
    vstr key = {0}; if (!inherit && !none) { cleartty_status status = local_url(value,&key); if (status != CLEARTTY_OK) return status; }
    tstr names[3] = {0};
    for (unsigned i = first; i < last; ++i) if (!inherit && !none) {
        names[i] = tstr_from_v(key);
        if (!names[i]) { for (unsigned j = first; j < last; ++j) tstr_free(names[j]); return CLEARTTY_OUT_OF_MEMORY; }
    }
    for (unsigned i = first; i < last; ++i) {
        tstr_free(s->marker_names[i]); s->marker_names[i] = names[i]; s->markers[i] = UINT_MAX;
        if (inherit) s->mask &= ~((unsigned)SVG_MARKER_START<<i); else s->mask |= (unsigned)SVG_MARKER_START<<i;
    }
    return CLEARTTY_OK;
}
static unsigned mask_keyword(vstr value,bool mode) {
    static const char *modes[] = {"match-source","alpha","luminance"},*ops[] = {"add","subtract","intersect","exclude"};
    for (unsigned i = 0; i < (mode ? 3u : 4u); ++i) if (svg_color_keyword(value,mode ? modes[i] : ops[i])) return i;
    return UINT_MAX;
}
static cleartty_status mask_layout(svg_font *o,svg_style *s,unsigned kind,vstr value) {
    svg_layout_list result = {0};
    if (svg_color_keyword(value,"inherit") || svg_color_keyword(value,"initial") || svg_color_keyword(value,"unset")) {
        result.inherit = svg_color_keyword(value,"inherit"); s->mask_layout[kind] = result; return CLEARTTY_OK;
    }
    unsigned start = o->mask_layout_count;
    for (;;) {
        if (result.count == SVG_MASK_LAYERS || o->mask_layout_count == SVG_MASK_VALUES) return CLEARTTY_CAPACITY_EXCEEDED;
        vstr item; bool more; cleartty_status status = svg_css_take(&value,',',&item,&more); if (status != CLEARTTY_OK) return status; if (!item.len || (more && !value.len)) return CLEARTTY_INVALID_DATA;
        svg_layout_value parsed = {0};
        if (kind == SVG_LAYOUT_POSITION) status = svg_tile_parse_position(o,item,parsed.position);
        else if (kind == SVG_LAYOUT_SIZE) status = svg_tile_parse_size(o,item,&parsed.size);
        else if (kind == SVG_LAYOUT_REPEAT) status = svg_tile_parse_repeat(item,parsed.repeat);
        else status = svg_tile_parse_box(item,kind == SVG_LAYOUT_CLIP,&parsed.box);
        if (status != CLEARTTY_OK) return status; o->mask_layout_values[o->mask_layout_count++] = parsed; ++result.count; if (!more) break;
    }
    result.values = o->mask_layout_values+start; s->mask_layout[kind] = result; return CLEARTTY_OK;
}
static cleartty_status mask_source(svg_font *o,svg_mask_source *source,vstr value) {
    if (svg_color_keyword(value,"none")) return CLEARTTY_OK;
    if (svg_css_linear_function(value)) { unsigned index; cleartty_status status = svg_css_linear_parse(o,value,&index); if (status == CLEARTTY_OK) { source->kind = SVG_SOURCE_LINEAR; source->reference = index; } return status; }
    if (value.len < 6u || !svg_color_keyword(vstr_from_buf(value.data,4u),"url(") || value.data[value.len-1u] != ')') return CLEARTTY_INVALID_DATA;
    vstr key = svg_css_trim(vstr_from_buf(value.data+4u,value.len-5u));
    bool quoted = key.len >= 2u && (key.data[0] == '\'' || key.data[0] == '"') && key.data[key.len-1u] == key.data[0]; if (quoted) { ++key.data; key.len -= 2u; }
    if (key.len && key.data[0] == '#') { cleartty_status status = local_url(value,&key); if (status != CLEARTTY_OK) return status; source->name = tstr_from_v(key); if (!source->name) return CLEARTTY_OUT_OF_MEMORY; source->kind = SVG_SOURCE_LOCAL; return CLEARTTY_OK; }
    if (key.len < 5u || !svg_color_keyword(vstr_from_buf(key.data,5u),"data:")) return CLEARTTY_INVALID_DATA;
    for (size_t i = 0; i < key.len; ++i) if (key.data[i] == '\\' || key.data[i] == '\'' || key.data[i] == '"' || (!quoted && (svg_css_space(key.data[i]) || key.data[i] == '(' || key.data[i] == ')'))) return CLEARTTY_INVALID_DATA;
    if (key.len+1u > SVG_TEMP_BYTES-o->temp_bytes) return CLEARTTY_CAPACITY_EXCEEDED;
    source->name = tstr_from_v(key); if (!source->name) return CLEARTTY_OUT_OF_MEMORY; source->kind = SVG_SOURCE_RASTER; o->temp_bytes += key.len+1u; return CLEARTTY_OK;
}
static unsigned mask_repeat_word(vstr value) {
    static const char *words[] = {"no-repeat","repeat","space","round","repeat-x","repeat-y"}; for (unsigned i = 0; i < 6u; ++i) if (svg_color_keyword(value,words[i])) return i; return UINT_MAX;
}
static bool mask_number_word(vstr value) { return svg_math_function(value) || (value.len && ((value.data[0] >= '0' && value.data[0] <= '9') || value.data[0] == '.' || value.data[0] == '+' || value.data[0] == '-')); }
static bool mask_position_word(vstr value) {
    static const char *words[] = {"left","right","top","bottom","center"}; if (mask_number_word(value)) return true; for (unsigned i = 0; i < 5u; ++i) if (svg_color_keyword(value,words[i])) return true; return false;
}
static bool mask_size_word(vstr value) { return mask_number_word(value) || svg_color_keyword(value,"auto") || svg_color_keyword(value,"contain") || svg_color_keyword(value,"cover"); }
static vstr mask_span(const vstr *parts,unsigned first,unsigned end) { return vstr_from_buf(parts[first].data,(size_t)(parts[end-1u].data+parts[end-1u].len-parts[first].data)); }
static cleartty_status mask_shorthand(svg_font *o,svg_mask_source *source,vstr value,uint8_t *mode,uint8_t *op,svg_layout_value layout[SVG_LAYOUT_COUNT]) {
    enum { COMPONENT_LIMIT = 16 }; vstr parts[COMPONENT_LIMIT]; unsigned count = 0u;
    while (value.len) { if (count == COMPONENT_LIMIT) return CLEARTTY_CAPACITY_EXCEEDED; cleartty_status status = svg_css_component(&value,parts+count++); if (status != CLEARTTY_OK) return status; }
    layout[SVG_LAYOUT_REPEAT].repeat[0] = layout[SVG_LAYOUT_REPEAT].repeat[1] = SVG_TILE_REPEAT; layout[SVG_LAYOUT_ORIGIN].box = layout[SVG_LAYOUT_CLIP].box = SVG_BOX_BORDER;
    bool seen_source = false,seen_mode = false,seen_op = false,seen_repeat = false,seen_position = false,no_clip = false; unsigned boxes = 0u;
    for (unsigned i = 0; i < count;) {
        vstr word = parts[i]; unsigned m = mask_keyword(word,true),operation = mask_keyword(word,false),repeat = mask_repeat_word(word),box; cleartty_status status;
        if (m != UINT_MAX) { if (seen_mode) return CLEARTTY_INVALID_DATA; seen_mode = true; *mode = (uint8_t)m; ++i; }
        else if (operation != UINT_MAX) { if (seen_op) return CLEARTTY_INVALID_DATA; seen_op = true; *op = (uint8_t)operation; ++i; }
        else if (repeat != UINT_MAX) {
            if (seen_repeat) return CLEARTTY_INVALID_DATA; seen_repeat = true; unsigned first = i++; if (repeat < 4u && i < count && mask_repeat_word(parts[i]) < 4u) ++i;
            status = svg_tile_parse_repeat(mask_span(parts,first,i),layout[SVG_LAYOUT_REPEAT].repeat); if (status != CLEARTTY_OK) return status;
        } else if (svg_tile_parse_box(word,true,&box) == CLEARTTY_OK) {
            if (box == SVG_BOX_NONE) { if (no_clip || boxes > 1u) return CLEARTTY_INVALID_DATA; no_clip = true; layout[SVG_LAYOUT_CLIP].box = box; }
            else { if (boxes == 2u || (boxes && no_clip)) return CLEARTTY_INVALID_DATA; if (!boxes) layout[SVG_LAYOUT_ORIGIN].box = box; if (!no_clip) layout[SVG_LAYOUT_CLIP].box = box; ++boxes; } ++i;
        } else if (mask_position_word(word)) {
            if (seen_position) return CLEARTTY_INVALID_DATA; seen_position = true; unsigned first = i++; while (i < count && mask_position_word(parts[i])) ++i;
            status = svg_tile_parse_position(o,mask_span(parts,first,i),layout[SVG_LAYOUT_POSITION].position); if (status != CLEARTTY_OK) return status;
            if (i < count && equal(parts[i],"/")) { first = ++i; while (i < count && mask_size_word(parts[i])) ++i; if (i == first) return CLEARTTY_INVALID_DATA; status = svg_tile_parse_size(o,mask_span(parts,first,i),&layout[SVG_LAYOUT_SIZE].size); if (status != CLEARTTY_OK) return status; }
        } else {
            if (seen_source) return CLEARTTY_INVALID_DATA; seen_source = true; status = mask_source(o,source,word); if (status != CLEARTTY_OK) return status; ++i;
        }
    }
    return count ? CLEARTTY_OK : CLEARTTY_INVALID_DATA;
}
static cleartty_status mask_property(svg_font *o,svg_style *s,vstr name,vstr value) {
    bool shorthand = equal(name,"mask"),image = shorthand || equal(name,"mask-image"),mode = equal(name,"mask-mode");
    unsigned flags = image ? SVG_MASK_INHERIT : mode ? SVG_MASK_MODE_INHERIT : SVG_MASK_COMPOSITE_INHERIT;
    if (shorthand) flags |= SVG_MASK_MODE_INHERIT|SVG_MASK_COMPOSITE_INHERIT;
    bool inherit = svg_color_keyword(value,"inherit");
    if (inherit || svg_color_keyword(value,"initial") || svg_color_keyword(value,"unset")) {
        if (image) { s->mask_sources = NULL; s->mask_count = 0u; }
        if (!image || shorthand) {
            if (mode || shorthand) { s->mask_modes = NULL; s->mask_mode_count = 0u; }
            if (!mode || shorthand) { s->mask_composites = NULL; s->mask_composite_count = 0u; }
        }
        if (shorthand) for (unsigned i = 0; i < SVG_LAYOUT_COUNT; ++i) s->mask_layout[i] = (svg_layout_list){.inherit = inherit};
        if (inherit) s->mask |= flags; else s->mask &= ~flags; return CLEARTTY_OK;
    }
    unsigned start = o->mask_source_count,values = o->mask_value_count,count = 0u; uint8_t modes[SVG_MASK_LAYERS],ops[SVG_MASK_LAYERS];
    svg_layout_value layout[SVG_LAYOUT_COUNT][SVG_MASK_LAYERS] = {0};
    for (;;) {
        if (count == SVG_MASK_LAYERS) return CLEARTTY_CAPACITY_EXCEEDED;
        vstr item; bool more; cleartty_status status = svg_css_take(&value,',',&item,&more); if (status != CLEARTTY_OK) return status; if (!item.len || (more && !value.len)) return CLEARTTY_INVALID_DATA;
        if (!image) { unsigned k = mask_keyword(item,mode); if (k == UINT_MAX) return CLEARTTY_INVALID_DATA; modes[count] = (uint8_t)k; }
        else {
            if (o->mask_source_count == SVG_MASK_SOURCES) return CLEARTTY_CAPACITY_EXCEEDED;
            svg_mask_source *source = &o->mask_sources[o->mask_source_count++]; *source = (svg_mask_source){.reference = UINT_MAX}; modes[count] = SVG_MASK_MATCH; ops[count] = SVG_MASK_ADD;
            if (shorthand) { svg_layout_value parsed[SVG_LAYOUT_COUNT] = {0}; status = mask_shorthand(o,source,item,modes+count,ops+count,parsed); if (status != CLEARTTY_OK) return status; for (unsigned i = 0; i < SVG_LAYOUT_COUNT; ++i) layout[i][count] = parsed[i]; }
            else { status = mask_source(o,source,item); if (status != CLEARTTY_OK) return status; }
        }
        ++count; if (!more) break;
    }
    unsigned needed = image ? shorthand ? count*2u : 0u : count;
    if (needed > SVG_MASK_VALUES-o->mask_value_count) return CLEARTTY_CAPACITY_EXCEEDED;
    if (needed) { memcpy(o->mask_values+values,modes,count); if (shorthand) memcpy(o->mask_values+values+count,ops,count); o->mask_value_count += needed; }
    if (image) { s->mask_sources = o->mask_sources+start; s->mask_count = count; }
    if (!image || shorthand) {
        if (mode || shorthand) { s->mask_modes = o->mask_values+values; s->mask_mode_count = count; }
        if (!mode || shorthand) { s->mask_composites = o->mask_values+values+(shorthand ? count : 0u); s->mask_composite_count = count; }
    }
    if (shorthand) {
        if (count*SVG_LAYOUT_COUNT > SVG_MASK_VALUES-o->mask_layout_count) return CLEARTTY_CAPACITY_EXCEEDED;
        for (unsigned i = 0; i < SVG_LAYOUT_COUNT; ++i) { s->mask_layout[i] = (svg_layout_list){o->mask_layout_values+o->mask_layout_count,count,false}; memcpy(o->mask_layout_values+o->mask_layout_count,layout[i],count*sizeof(*layout[i])); o->mask_layout_count += count; }
    }
    s->mask &= ~flags; return CLEARTTY_OK;
}
static unsigned geometry_property_index(vstr name) {
    static const char *names[] = {"x","y","width","height","cx","cy","r","rx","ry"};
    for (unsigned i = 0u; i < SVG_GEOM_COUNT; ++i) if (svg_color_keyword(name,names[i])) return i;
    return SVG_GEOM_COUNT;
}
static cleartty_status root_length(svg_font *o,svg_tile_length declaration,double *out) {
    double reference = o->face->units_per_EM,value = declaration.value;
    if (declaration.unit == SVG_TILE_AUTO) value = reference;
    else if (declaration.math.count) { cleartty_status status = svg_math_evaluate_parse(o,declaration.math,reference,&value); if (status != CLEARTTY_OK) return status; }
    else if (declaration.unit == SVG_TILE_PERCENT) {
        value *= reference; if (declaration.value != 0. && reference != 0. && value == 0.) return CLEARTTY_CAPACITY_EXCEEDED;
    }
    if (!isfinite(value) || fabs(value) > 1e7) return CLEARTTY_CAPACITY_EXCEEDED;
    if (value <= 0.) return CLEARTTY_INVALID_DATA;
    *out = value; return CLEARTTY_OK;
}
/* Stage before selecting precedence: malformed losing declarations still fail
 * this terminal's strict SVG profile; only their newly appended ops roll back. */
static cleartty_status geometry_property(svg_font *o,svg_node *node,unsigned index,vstr value,bool css,svg_tile_length *out,double *root_used) {
    value = trim(value); bool important = false;
    if (css) {
        vstr tail = value,content; bool more; cleartty_status status = svg_css_take(&tail,'!',&content,&more); if (status != CLEARTTY_OK) return status;
        if (more) { if (!svg_color_keyword(tail,"important")) return CLEARTTY_INVALID_DATA; important = true; value = content; }
    }
    bool automatic = index == SVG_GEOM_WIDTH || index == SVG_GEOM_HEIGHT || index == SVG_GEOM_RX || index == SVG_GEOM_RY;
    svg_tile_length pending = {.unit = automatic ? SVG_TILE_AUTO : SVG_TILE_LENGTH};
    bool inherit = svg_color_keyword(value,"inherit"),initial = svg_color_keyword(value,"initial") || svg_color_keyword(value,"unset");
    unsigned checkpoint = o->math_count,bit = 1u<<index; cleartty_status status = CLEARTTY_OK; double root_value = 0.;
    if (!inherit && !initial) {
        if (svg_color_keyword(value,"auto")) { if (!automatic) return CLEARTTY_INVALID_DATA; }
        else { status = css ? svg_math_used_css_length(o,value,&pending) : svg_math_used_length(o,value,&pending); if (status == CLEARTTY_OK && index != SVG_GEOM_X && index != SVG_GEOM_Y && index != SVG_GEOM_CX && index != SVG_GEOM_CY && pending.value < 0.) status = CLEARTTY_INVALID_DATA; }
    }
    if (status == CLEARTTY_OK && node->type == SVG_ROOT && (index == SVG_GEOM_WIDTH || index == SVG_GEOM_HEIGHT)) { status = root_length(o,pending,&root_value); }
    if (status != CLEARTTY_OK) { o->math_count = checkpoint; return status; }
    if (css && !important && (node->style.geometry_important&bit)) { o->math_count = checkpoint; return CLEARTTY_OK; }
    node->style.geometry[index] = pending;
    node->style.geometry_inherit = (node->style.geometry_inherit&~bit)|(inherit ? bit : 0u);
    node->style.geometry_important = (node->style.geometry_important&~bit)|(important ? bit : 0u);
    if (css || inherit || initial) node->geometry_style |= bit;
    if (out) *out = pending;
    if (root_used) *root_used = root_value;
    return CLEARTTY_OK;
}
static cleartty_status property(svg_font *o,svg_node *node,vstr name,vstr value) {
    svg_style *s = &node->style;
    name = trim(name); value = trim(value);
    static const char *layout_names[] = {"mask-position","mask-size","mask-repeat","mask-origin","mask-clip"};
    for (unsigned i = 0; i < SVG_LAYOUT_COUNT; ++i) if (equal(name,layout_names[i])) return mask_layout(o,s,i,value);
    if (equal(name,"marker") || equal(name,"marker-start") || equal(name,"marker-mid") || equal(name,"marker-end")) return marker_reference(s,name,value);
    if (equal(name,"mask-type")) {
        if (equal(value,"inherit")) s->mask |= SVG_MASK_TYPE_INHERIT;
        else { if (!equal(value,"alpha") && !equal(value,"luminance")) return CLEARTTY_INVALID_DATA; s->mask_alpha = equal(value,"alpha"); s->mask &= ~(unsigned)SVG_MASK_TYPE_INHERIT; }
        return CLEARTTY_OK;
    }
    if (equal(name,"mask") || equal(name,"mask-image") || equal(name,"mask-mode") || equal(name,"mask-composite")) return mask_property(o,s,name,value);
    if (equal(name,"image-rendering")) {
        if (svg_color_keyword(value,"inherit")) s->mask &= ~(unsigned)SVG_IMAGE_RENDERING;
        else {
            bool nearest = svg_color_keyword(value,"optimizespeed");
            if (!nearest && !svg_color_keyword(value,"auto") && !svg_color_keyword(value,"optimizequality")) return CLEARTTY_INVALID_DATA;
            s->image_nearest = nearest; s->mask |= SVG_IMAGE_RENDERING;
        }
        return CLEARTTY_OK;
    }
    if (equal(name,"overflow")) {
        if (node->type != SVG_MARKER && node->type != SVG_VIEWPORT && node->type != SVG_SYMBOL && node->type != SVG_IMAGE) return CLEARTTY_INVALID_DATA;
        if (equal(value,"inherit")) s->mask |= SVG_OVERFLOW_INHERIT;
        else { if (!equal(value,"hidden") && !equal(value,"visible")) return CLEARTTY_INVALID_DATA; s->overflow_visible = equal(value,"visible"); s->mask &= ~(unsigned)SVG_OVERFLOW_INHERIT; }
        return CLEARTTY_OK;
    }
    if (equal(name,"stroke-dasharray")) return dash_array(o,s,value);
    if (equal(name,"stroke-width") || equal(name,"stroke-opacity") || equal(name,"stroke-miterlimit") || equal(name,"stroke-dashoffset")) {
        unsigned mask = equal(name,"stroke-width") ? SVG_STROKE_WIDTH : equal(name,"stroke-opacity") ? SVG_STROKE_OPACITY : equal(name,"stroke-miterlimit") ? SVG_MITER : SVG_DASH_OFFSET;
        if (equal(value,"inherit")) { s->mask &= ~mask; return CLEARTTY_OK; }
        double v = 0.; bool percent = value.len && value.data[value.len-1u] == '%'; cleartty_status status;
        svg_math_view math = {0};
        if ((mask == SVG_STROKE_WIDTH && svg_math_function(value)) || mask == SVG_DASH_OFFSET) {
            svg_tile_length width; status = mask == SVG_DASH_OFFSET ? svg_math_dash_length(o,value,&width) : svg_math_used_length(o,value,&width); if (status != CLEARTTY_OK) return status; v = width.value; math = width.math; percent = width.unit == SVG_TILE_PERCENT;
        } else if (mask == SVG_STROKE_WIDTH || mask == SVG_DASH_OFFSET) status = percent ? fraction(value,&v,&percent) : svg_length(o,value,&v);
        else if (mask == SVG_STROKE_OPACITY) status = fraction(value,&v,&percent);
        else {
            svg_numbers numbers = {value,false,CLEARTTY_OK};
            status = !svg_parse_number(&numbers,&v) ? numbers.status == CLEARTTY_OK ? CLEARTTY_INVALID_DATA : numbers.status : svg_numbers_end(&numbers) ? CLEARTTY_OK : CLEARTTY_INVALID_DATA;
        }
        if (status != CLEARTTY_OK) return status;
        if (mask == SVG_STROKE_WIDTH) { if (v < 0.) return CLEARTTY_INVALID_DATA; s->stroke_width = v; s->stroke_percent = percent; s->stroke_math = math; }
        else if (mask == SVG_STROKE_OPACITY) s->stroke_opacity = fmin(1.,fmax(0.,v));
        else if (mask == SVG_MITER) { if (v < 1.) return CLEARTTY_INVALID_DATA; s->miter = v; }
        else s->dash_offset = (svg_dash){v,percent,math};
        s->mask |= mask; return CLEARTTY_OK;
    }
    if (equal(name,"stop-opacity")) {
        if (equal(value,"inherit")) { s->mask |= SVG_STOP_OPACITY_INHERIT; return CLEARTTY_OK; }
        double v; bool percent; cleartty_status status = fraction(value,&v,&percent); if (status != CLEARTTY_OK) return status;
        s->stop_opacity = fmin(1.,fmax(0.,v)); s->mask &= ~(unsigned)SVG_STOP_OPACITY_INHERIT; return CLEARTTY_OK;
    }
    if ((equal(name,"fill") || equal(name,"stroke")) && value.len >= 4u && memcmp(value.data,"url(",4u) == 0) {
        vstr key; cleartty_status status = local_url(value,&key); if (status != CLEARTTY_OK) return status;
        tstr owned = tstr_from_v(key); if (!owned) return CLEARTTY_OUT_OF_MEMORY;
        if (equal(name,"fill")) { tstr_free(s->fill_name); s->fill_name = owned; s->fill = (svg_paint){.kind = SVG_GRADIENT, .reference = UINT_MAX}; s->mask |= SVG_FILL; }
        else { tstr_free(s->stroke_name); s->stroke_name = owned; s->stroke = (svg_paint){.kind = SVG_GRADIENT, .reference = UINT_MAX}; s->mask |= SVG_STROKE; }
        return CLEARTTY_OK;
    }
    if (!equal(name,"clip-path")) {
        if (equal(name,"fill") || equal(name,"color") || equal(name,"stroke") || equal(name,"stop-color")) {
            cleartty_status status = color_property(o,s,name,value); if (status != CLEARTTY_OK) return status;
        } else if (!paint_property(s,name,value)) return CLEARTTY_INVALID_DATA;
        if (equal(name,"fill")) {
            tstr_freep(&s->fill_name);
            if (!(s->mask&SVG_FILL)) s->fill = (svg_paint){.kind = SVG_FIXED,.alpha = 1.};
        }
        if (equal(name,"stroke")) { tstr_freep(&s->stroke_name); if (!(s->mask&SVG_STROKE)) s->stroke = (svg_paint){.kind = SVG_NONE}; }
        return CLEARTTY_OK;
    }
    if (equal(value,"none") || equal(value,"inherit")) {
        tstr_freep(&s->clip_name); s->clip = UINT_MAX;
        if (equal(value,"inherit")) s->mask |= SVG_CLIP_INHERIT; else s->mask &= ~(unsigned)SVG_CLIP_INHERIT;
        return CLEARTTY_OK;
    }
    vstr target; cleartty_status status = local_url(value,&target); if (status != CLEARTTY_OK) return status;
    tstr owned = tstr_from_v(target); if (!owned) return CLEARTTY_OUT_OF_MEMORY;
    tstr_free(s->clip_name); s->clip_name = owned; s->clip = UINT_MAX; s->mask &= ~(unsigned)SVG_CLIP_INHERIT; return CLEARTTY_OK;
}
static cleartty_status inline_style(svg_font *o,svg_node *node,vstr text) {
    while ((text = trim(text)).len) {
        vstr declaration,name; bool more; cleartty_status status = svg_css_take(&text,';',&declaration,&more); if (status != CLEARTTY_OK) return status;
        status = svg_css_take(&declaration,':',&name,&more); if (status != CLEARTTY_OK || !more) return status != CLEARTTY_OK ? status : CLEARTTY_INVALID_DATA;
        unsigned geometry = geometry_property_index(trim(name));
        status = geometry < SVG_GEOM_COUNT ? geometry_property(o,node,geometry,declaration,true,NULL,NULL) : property(o,node,name,declaration); if (status != CLEARTTY_OK) return status;
    }
    return CLEARTTY_OK;
}
static bool aspect(svg_viewport *viewport,vstr v) {
    v = trim(v); if (equal(v,"none")) { viewport->none = true; return true; }
    if (v.len < 8u || memcmp(v.data,"x",1u) != 0 || v.data[4] != 'Y') return false;
    vstr x = vstr_from_buf(v.data+1u,3u),y = vstr_from_buf(v.data+5u,3u);
    viewport->align_x = equal(x,"Min") ? 0. : equal(x,"Mid") ? .5 : equal(x,"Max") ? 1. : -1.;
    viewport->align_y = equal(y,"Min") ? 0. : equal(y,"Mid") ? .5 : equal(y,"Max") ? 1. : -1.;
    if (viewport->align_x < 0. || viewport->align_y < 0.) return false;
    v = trim(vstr_from_buf(v.data+8u,v.len-8u));
    if (v.len && !equal(v,"meet") && !equal(v,"slice")) return false;
    viewport->slice = equal(v,"slice"); return true;
}
static void XMLCALL start(void *user,const XML_Char *name,const XML_Char **attrs) {
    svg_font *o = user; if (o->status != CLEARTTY_OK) return;
    static const char prefix[] = "http://www.w3.org/2000/svg|";
    if (strncmp(name,prefix,sizeof(prefix)-1u) != 0) { fail(o,CLEARTTY_INVALID_DATA); return; }
    name += sizeof(prefix)-1u;
    if (o->depth == SVG_DEPTH || o->node_count == SVG_NODES) { fail(o,CLEARTTY_CAPACITY_EXCEEDED); return; }
    unsigned index = o->node_count++,shape = UINT_MAX; svg_node *n = &o->nodes[index];
    n->parent = o->depth ? o->stack[o->depth-1u] : UINT_MAX; n->child = n->last = n->next = UINT_MAX;
    n->reference = n->clip_child = UINT_MAX; n->style = svg_initial_style();
    n->matrix = svg_identity(); n->point_start = o->point_count; n->contour_start = o->contour_count;
    n->gradient.object = true; n->gradient.vector[2] = 1.; n->gradient.percent = 4u;
    if (!strcmp(name,"svg") && index == 0u) n->type = SVG_ROOT;
    else if (!strcmp(name,"svg")) n->type = SVG_VIEWPORT;
    else if (!strcmp(name,"symbol")) n->type = SVG_SYMBOL;
    else if (!strcmp(name,"image")) n->type = SVG_IMAGE;
    else if (!strcmp(name,"g")) n->type = SVG_GROUP;
    else if (!strcmp(name,"defs")) n->type = SVG_DEFS;
    else if (!strcmp(name,"use")) n->type = SVG_USE;
    else if (!strcmp(name,"clipPath")) n->type = SVG_CLIP;
    else if (!strcmp(name,"mask")) n->type = SVG_MASK_NODE;
    else if (!strcmp(name,"marker")) n->type = SVG_MARKER;
    else if (!strcmp(name,"linearGradient")) n->type = SVG_LINEAR;
    else if (!strcmp(name,"radialGradient")) {
        n->type = SVG_RADIAL; n->gradient.percent = 63u;
        for (unsigned i = 0; i < 5u; ++i) n->gradient.vector[i] = .5;
    }
    else if (!strcmp(name,"stop")) n->type = SVG_STOP;
    else if (!strcmp(name,"title") || !strcmp(name,"desc") || !strcmp(name,"metadata")) n->type = SVG_META;
    else {
        static const char *names[] = {"path","rect","circle","ellipse","polygon","polyline","line"};
        for (shape = 0u; shape < 7u && strcmp(name,names[shape]); ++shape) { }
        if (shape == 7u) { fail(o,CLEARTTY_INVALID_DATA); return; }
        n->type = SVG_SHAPE;
    }
    if (n->type == SVG_MARKER) {
        n->marker.viewport.width = n->marker.viewport.height = 3.; n->marker.viewport.align_x = n->marker.viewport.align_y = .5;
        n->marker.stroke_units = true; n->style.overflow_visible = false;
    }
    if (n->type == SVG_VIEWPORT || n->type == SVG_SYMBOL || n->type == SVG_USE || n->type == SVG_IMAGE) {
        n->frame.viewport.width = n->frame.viewport.height = 1.; n->frame.percent = 12u;
        if (n->type == SVG_IMAGE) { n->frame.autos = 12u; n->frame.percent = 0u; }
        n->frame.viewport.align_x = n->frame.viewport.align_y = .5;
        if (n->type != SVG_USE) n->style.overflow_visible = false;
    }
    if (n->type == SVG_MASK_NODE) {
        n->mask_object = true; n->frame.x = n->frame.y = -.1;
        n->frame.viewport.width = n->frame.viewport.height = 1.2; n->frame.percent = 15u;
    }
    if ((index == 0u && n->type != SVG_ROOT) || (n->parent != UINT_MAX && (o->nodes[n->parent].type == SVG_SHAPE || o->nodes[n->parent].type == SVG_META))) { fail(o,CLEARTTY_INVALID_DATA); return; }
    if (n->parent != UINT_MAX && (o->nodes[n->parent].type == SVG_USE || o->nodes[n->parent].type == SVG_IMAGE) && n->type != SVG_META) { fail(o,CLEARTTY_INVALID_DATA); return; }
    if (n->parent != UINT_MAX && o->nodes[n->parent].type == SVG_CLIP && n->type != SVG_META && n->type != SVG_SHAPE && n->type != SVG_USE) { fail(o,CLEARTTY_INVALID_DATA); return; }
    if ((n->type == SVG_STOP && (n->parent == UINT_MAX || (o->nodes[n->parent].type != SVG_LINEAR && o->nodes[n->parent].type != SVG_RADIAL))) ||
        (n->parent != UINT_MAX && (o->nodes[n->parent].type == SVG_STOP || ((o->nodes[n->parent].type == SVG_LINEAR || o->nodes[n->parent].type == SVG_RADIAL) && n->type != SVG_STOP && n->type != SVG_META)))) { fail(o,CLEARTTY_INVALID_DATA); return; }
    if (n->parent != UINT_MAX) { svg_node *p = &o->nodes[n->parent]; if (p->last != UINT_MAX) o->nodes[p->last].next = index; else p->child = index; p->last = index; }
    o->stack[o->depth++] = index;
    double values[6] = {0}; svg_math_view geometry_math[6] = {{0}}; unsigned geometry_percent = 0u,geometry_autos = 0u,specified = 0u; vstr path = {0},points = {0},css = {0},href = {0},xlink = {0};
    svg_viewport root_viewport = o->viewport;
    for (unsigned a = 0u; attrs[a*2u] != NULL; ++a) {
        if (a == 64u) { fail(o,CLEARTTY_CAPACITY_EXCEEDED); return; }
        vstr key = vstr_from_cstr(attrs[a*2u]),v = vstr_from_cstr(attrs[a*2u+1u]); cleartty_status status = CLEARTTY_OK;
        if (equal(key,"id")) {
            status = identifier(v); if (status != CLEARTTY_OK) { fail(o,status); return; }
            if (map_contains(&o->ids,&v)) { fail(o,CLEARTTY_INVALID_DATA); return; }
            n->id = tstr_new_len(v.data,v.len); if (n->id == NULL) { fail(o,CLEARTTY_OUT_OF_MEMORY); return; }
            vstr retained = vstr_from_buf(n->id,v.len); stl_status m = map_put(&o->ids,&retained,&index);
            if (m != STL_OK) { fail(o,m == STL_OUT_OF_MEMORY ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_CAPACITY_EXCEEDED); return; }
        } else if (equal(key,"transform")) status = n->type == SVG_LINEAR || n->type == SVG_RADIAL || n->type == SVG_STOP || n->type == SVG_MARKER || n->type == SVG_MASK_NODE ? CLEARTTY_INVALID_DATA : svg_transform(v,&n->matrix);
        else if ((n->type == SVG_LINEAR || n->type == SVG_RADIAL) && equal(key,"gradientTransform")) {
            status = svg_transform(v,&n->matrix); n->gradient.specified |= SVG_GRADIENT_TRANSFORM;
        }
        else if ((n->type == SVG_LINEAR || n->type == SVG_RADIAL) && equal(key,"gradientUnits")) {
            if (!equal(v,"objectBoundingBox") && !equal(v,"userSpaceOnUse")) status = CLEARTTY_INVALID_DATA;
            n->gradient.object = equal(v,"objectBoundingBox");
            n->gradient.specified |= SVG_GRADIENT_UNITS;
        } else if ((n->type == SVG_LINEAR || n->type == SVG_RADIAL) && equal(key,"spreadMethod")) {
            if (!equal(v,"pad") && !equal(v,"reflect") && !equal(v,"repeat")) status = CLEARTTY_INVALID_DATA;
            n->gradient.spread = equal(v,"reflect") ? 1u : equal(v,"repeat") ? 2u : 0u;
            n->gradient.specified |= SVG_GRADIENT_SPREAD;
        } else if (n->type == SVG_LINEAR && (equal(key,"x1") || equal(key,"y1") || equal(key,"x2") || equal(key,"y2"))) {
            unsigned i = (equal(key,"x2") || equal(key,"y2") ? 2u : 0u)+(equal(key,"y1") || equal(key,"y2") ? 1u : 0u);
            svg_tile_length value; status = svg_math_used_length(o,v,&value); if (status != CLEARTTY_OK) { fail(o,status); return; }
            bool percent = value.unit == SVG_TILE_PERCENT; n->gradient.vector[i] = value.value; n->gradient.math[i] = value.math;
            if (percent) n->gradient.percent |= 1u<<i; else n->gradient.percent &= ~(1u<<i);
            n->gradient.specified |= 1u<<i;
        } else if (n->type == SVG_RADIAL && (equal(key,"cx") || equal(key,"cy") || equal(key,"r") || equal(key,"fx") || equal(key,"fy") || equal(key,"fr"))) {
            unsigned i = equal(key,"cx") ? 0u : equal(key,"cy") ? 1u : equal(key,"r") ? 2u : equal(key,"fx") ? 3u : equal(key,"fy") ? 4u : 5u;
            svg_tile_length value; status = svg_math_used_length(o,v,&value); if (status != CLEARTTY_OK) { fail(o,status); return; }
            bool percent = value.unit == SVG_TILE_PERCENT; n->gradient.vector[i] = value.value; n->gradient.math[i] = value.math;
            if (percent) n->gradient.percent |= 1u<<i; else n->gradient.percent &= ~(1u<<i);
            n->gradient.specified |= 1u<<i;
        } else if (n->type == SVG_SHAPE && equal(key,"pathLength")) {
            svg_numbers nums = {v,false,CLEARTTY_OK};
            status = !svg_parse_number(&nums,&n->path_length) ? nums.status == CLEARTTY_OK ? CLEARTTY_INVALID_DATA : nums.status : svg_numbers_end(&nums) && n->path_length >= 0. ? CLEARTTY_OK : CLEARTTY_INVALID_DATA;
            n->has_path_length = true;
        } else if (n->type == SVG_STOP && equal(key,"offset")) { bool percent; status = fraction(v,&n->gradient.offset,&percent); }
        else if (equal(key,"style")) css = v;
        else if ((n->type == SVG_USE || n->type == SVG_IMAGE || n->type == SVG_LINEAR || n->type == SVG_RADIAL) && equal(key,"href")) href = v;
        else if ((n->type == SVG_USE || n->type == SVG_IMAGE || n->type == SVG_LINEAR || n->type == SVG_RADIAL) && equal(key,"http://www.w3.org/1999/xlink|href")) xlink = v;
        else if ((n->type == SVG_USE || n->type == SVG_VIEWPORT || n->type == SVG_SYMBOL || n->type == SVG_IMAGE || n->type == SVG_MASK_NODE) && (equal(key,"x") || equal(key,"y") || equal(key,"width") || equal(key,"height"))) {
            unsigned i = equal(key,"x") ? 0u : equal(key,"y") ? 1u : equal(key,"width") ? 2u : 3u,bit = 1u<<i;
            double *destination = i == 0u ? &n->frame.x : i == 1u ? &n->frame.y : i == 2u ? &n->frame.viewport.width : &n->frame.viewport.height;
            svg_tile_length value;
            status = n->type == SVG_MASK_NODE ? svg_math_used_length(o,v,&value) : geometry_property(o,n,i,v,false,&value,NULL); if (status != CLEARTTY_OK) { fail(o,status); return; }
            n->frame.autos = (n->frame.autos&~bit)|(value.unit == SVG_TILE_AUTO ? bit : 0u);
            bool percent = value.unit == SVG_TILE_PERCENT; *destination = value.value; n->frame.math[i] = value.math;
            if (status == CLEARTTY_OK && i >= 2u && *destination < 0.) status = CLEARTTY_INVALID_DATA;
            if (percent) n->frame.percent |= bit; else n->frame.percent &= ~bit;
            n->frame.specified |= bit;
        }
        else if (n->type == SVG_CLIP && equal(key,"clipPathUnits")) {
            if (!equal(v,"userSpaceOnUse") && !equal(v,"objectBoundingBox")) status = CLEARTTY_INVALID_DATA;
            n->clip_object = equal(v,"objectBoundingBox");
        }
        else if (n->type == SVG_MASK_NODE && (equal(key,"maskUnits") || equal(key,"maskContentUnits"))) {
            if (!equal(v,"userSpaceOnUse") && !equal(v,"objectBoundingBox")) status = CLEARTTY_INVALID_DATA;
            if (equal(key,"maskUnits")) n->mask_object = equal(v,"objectBoundingBox"); else n->mask_content_object = equal(v,"objectBoundingBox");
        }
        else if (equal(key,"http://www.w3.org/XML/1998/namespace|space")) { if (!equal(v,"default") && !equal(v,"preserve")) status = CLEARTTY_INVALID_DATA; }
        else if (n->type == SVG_ROOT && (equal(key,"width") || equal(key,"height"))) {
            unsigned i = equal(key,"width") ? SVG_GEOM_WIDTH : SVG_GEOM_HEIGHT; svg_tile_length value;
            status = geometry_property(o,n,i,v,false,&value,i == SVG_GEOM_WIDTH ? &root_viewport.width : &root_viewport.height);
        }
        else if ((n->type == SVG_ROOT || n->type == SVG_VIEWPORT) && equal(key,"version")) { if (!equal(v,"1.1")) status = CLEARTTY_INVALID_DATA; }
        else if (n->type == SVG_MARKER && equal(key,"markerUnits")) {
            v = trim(v);
            if (!equal(v,"strokeWidth") && !equal(v,"userSpaceOnUse")) status = CLEARTTY_INVALID_DATA;
            n->marker.stroke_units = equal(v,"strokeWidth");
        } else if (n->type == SVG_MARKER && (equal(key,"markerWidth") || equal(key,"markerHeight") || equal(key,"refX") || equal(key,"refY"))) {
            v = trim(v);
            unsigned i = equal(key,"markerWidth") ? 0u : equal(key,"markerHeight") ? 1u : equal(key,"refX") ? 2u : 3u;
            double *destination = i == 0u ? &n->marker.viewport.width : i == 1u ? &n->marker.viewport.height : &n->marker.ref[i-2u];
            bool percent = false;
            if (i >= 2u && (equal(v,"center") || equal(v,i == 2u ? "left" : "top") || equal(v,i == 2u ? "right" : "bottom"))) {
                percent = true; *destination = equal(v,"center") ? .5 : equal(v,i == 2u ? "left" : "top") ? 0. : 1.;
            } else {
                svg_tile_length value; status = svg_math_used_length(o,v,&value); if (status != CLEARTTY_OK) { fail(o,status); return; }
                *destination = value.value; n->marker.math[i] = value.math; percent = value.unit == SVG_TILE_PERCENT;
            }
            if (status == CLEARTTY_OK && i < 2u && *destination < 0.) status = CLEARTTY_INVALID_DATA;
            if (percent) n->marker.percent |= 1u<<i; else n->marker.percent &= ~(1u<<i);
        } else if (n->type == SVG_MARKER && equal(key,"orient")) {
            v = trim(v);
            if (equal(v,"auto") || equal(v,"auto-start-reverse")) n->marker.orient = equal(v,"auto") ? 1u : 2u;
            else if (svg_math_function(v)) {
                double angle; status = svg_math_orientation(o,v,&angle);
                if (status == CLEARTTY_OK) { n->marker.orient = 0u; n->marker.angle = angle; }
            }
            else {
                svg_numbers numbers = {v,false,CLEARTTY_OK}; double angle;
                if (!svg_parse_number(&numbers,&angle)) status = numbers.status == CLEARTTY_OK ? CLEARTTY_INVALID_DATA : numbers.status;
                else {
                    vstr unit = trim(numbers.rest); double pi = acos(-1.);
                    double factor = !unit.len || equal(unit,"deg") ? pi/180. : equal(unit,"rad") ? 1. : equal(unit,"grad") ? pi/200. : equal(unit,"turn") ? 2.*pi : 0.;
                    if (factor == 0.) status = CLEARTTY_INVALID_DATA; else { n->marker.orient = 0u; n->marker.angle = remainder(angle*factor,2.*pi); }
                }
            }
        } else if ((n->type == SVG_ROOT || n->type == SVG_MARKER || n->type == SVG_VIEWPORT || n->type == SVG_SYMBOL) && equal(key,"viewBox")) {
            svg_viewport *viewport = n->type == SVG_ROOT ? &root_viewport : n->type == SVG_MARKER ? &n->marker.viewport : &n->frame.viewport;
            svg_numbers nums = {v,false,CLEARTTY_OK};
            for (unsigned i = 0u; i < 4u; ++i) if (!svg_parse_number(&nums,&viewport->box[i])) status = nums.status == CLEARTTY_OK ? CLEARTTY_INVALID_DATA : nums.status;
            if (!svg_numbers_end(&nums) || viewport->box[2] < 0. || viewport->box[3] < 0. || (n->type == SVG_ROOT && (viewport->box[2] == 0. || viewport->box[3] == 0.))) status = CLEARTTY_INVALID_DATA;
            viewport->has_box = true;
        } else if ((n->type == SVG_ROOT || n->type == SVG_MARKER || n->type == SVG_VIEWPORT || n->type == SVG_SYMBOL || n->type == SVG_IMAGE) && equal(key,"preserveAspectRatio")) { if (!aspect(n->type == SVG_ROOT ? &root_viewport : n->type == SVG_MARKER ? &n->marker.viewport : &n->frame.viewport,v)) status = CLEARTTY_INVALID_DATA; }
        else if (shape == SVG_PATH && equal(key,"d")) path = v;
        else if ((shape == SVG_POLYGON || shape == SVG_POLYLINE) && equal(key,"points")) points = v;
        else {
            static const char *rect[] = {"x","y","width","height","rx","ry"},*ellipse[] = {"cx","cy","rx","ry"},*circle[] = {"cx","cy","r"},*line[] = {"x1","y1","x2","y2"};
            const char **names = shape == SVG_RECT ? rect : shape == SVG_CIRCLE ? circle : shape == SVG_LINE ? line : ellipse;
            unsigned count = shape == SVG_RECT ? 6u : shape == SVG_CIRCLE ? 3u : shape == SVG_ELLIPSE || shape == SVG_LINE ? 4u : 0u,i;
            for (i = 0; i < count && !equal(key,names[i]); ++i) { }
            if (i < count) {
                svg_tile_length value;
                status = shape == SVG_LINE ? svg_math_used_length(o,v,&value) : geometry_property(o,n,geometry_property_index(key),v,false,&value,NULL);
                if (status == CLEARTTY_OK) {
                    values[i] = value.value; geometry_math[i] = value.math; specified |= 1u<<i;
                    if (value.unit == SVG_TILE_AUTO) geometry_autos |= 1u<<i;
                    if (value.unit == SVG_TILE_PERCENT) geometry_percent |= 1u<<i;
                    if (shape != SVG_LINE && i >= 2u && value.value < 0.) status = CLEARTTY_INVALID_DATA;
                }
            }
            else status = property(o,n,key,v);
        }
        if (status != CLEARTTY_OK) { fail(o,status); return; }
    }
    if (css.len) { cleartty_status status = inline_style(o,n,css); if (status != CLEARTTY_OK) { fail(o,status); return; } }
    if (n->type == SVG_RADIAL) {
        if (n->gradient.vector[2] < 0. || n->gradient.vector[5] < 0.) { fail(o,CLEARTTY_INVALID_DATA); return; }
    }
    if (n->type == SVG_IMAGE) {
        cleartty_status status = svg_image_load(o,n,href.data != NULL ? href : xlink); if (status != CLEARTTY_OK) { fail(o,status); return; }
    } else if (n->type == SVG_USE || href.data != NULL || xlink.data != NULL) {
        /* SVG attribute selection precedes validation. A malformed preferred
         * href is an error even if the unselected legacy attribute is valid. */
        vstr target = href.data != NULL ? href : xlink;
        if (target.len < 2u || target.data[0] != '#') { fail(o,CLEARTTY_INVALID_DATA); return; }
        ++target.data; --target.len; cleartty_status status = identifier(target);
        if (status != CLEARTTY_OK) { fail(o,status); return; }
        n->reference_name = tstr_from_v(target); if (!n->reference_name) { fail(o,CLEARTTY_OUT_OF_MEMORY); return; }
    }
    if (n->type == SVG_SHAPE) {
        /* SVG2 omitted radii are auto, resolved after the other radius's used
         * viewport-dependent value; do not cache an empty SVG1-style path. */
        if (shape == SVG_ELLIPSE) geometry_autos |= 12u&~specified;
        bool used = (geometry_percent|geometry_autos) != 0u;
        for (unsigned i = 0u; i < 6u; ++i) used |= geometry_math[i].count != 0u;
        if (shape == SVG_RECT || shape == SVG_CIRCLE || shape == SVG_ELLIPSE || shape == SVG_LINE) {
            n->primitive.kind = shape; n->primitive.specified = specified; n->primitive.percent = geometry_percent; n->primitive.autos = geometry_autos; n->primitive.cached = !used;
            memcpy(n->primitive.values,values,sizeof(values)); memcpy(n->primitive.math,geometry_math,sizeof(geometry_math));
        }
        if (!used) {
            cleartty_status status = shape == SVG_PATH ? svg_path(o,n,path) : svg_shape(o,n,shape,values,specified,points);
            if (status == CLEARTTY_OK) status = svg_compile_vertices(o,n);
            if (status != CLEARTTY_OK) fail(o,status);
        }
    }
    if (n->type == SVG_ROOT) {
        svg_style computed = svg_merge_style(svg_initial_style(),n->style);
        for (unsigned i = SVG_GEOM_WIDTH; i <= SVG_GEOM_HEIGHT; ++i) if (n->geometry_style&(1u<<i)) {
            cleartty_status status = root_length(o,computed.geometry[i],i == SVG_GEOM_WIDTH ? &root_viewport.width : &root_viewport.height); if (status != CLEARTTY_OK) { fail(o,status); return; }
        }
        o->viewport = root_viewport;
    }
}
static void XMLCALL end(void *user,const XML_Char *name) { (void)name; svg_font *o = user; if (o->status == CLEARTTY_OK && o->depth) --o->depth; }
static void XMLCALL text(void *user,const XML_Char *data,int length) {
    svg_font *o = user; if (o->status != CLEARTTY_OK || (o->depth && o->nodes[o->stack[o->depth-1u]].type == SVG_META)) return;
    for (int i = 0; i < length; ++i) if (!space(data[i])) { fail(o,CLEARTTY_INVALID_DATA); return; }
}
static void XMLCALL doctype(void *user,const XML_Char *name,const XML_Char *sys,const XML_Char *pub,int internal) { (void)name; (void)sys; (void)pub; (void)internal; fail(user,CLEARTTY_INVALID_DATA); }
static void XMLCALL instruction(void *user,const XML_Char *target,const XML_Char *data) { (void)target; (void)data; fail(user,CLEARTTY_INVALID_DATA); }
static void XMLCALL declaration(void *user,const XML_Char *version,const XML_Char *encoding,int standalone) {
    (void)standalone; if ((version && strcmp(version,"1.0")) || (encoding && strcmp(encoding,"UTF-8") && strcmp(encoding,"utf-8"))) fail(user,CLEARTTY_INVALID_DATA);
}
static void XMLCALL namespace_start(void *user,const XML_Char *prefix,const XML_Char *uri) {
    svg_font *o = user;
    if (uri == NULL || (prefix == NULL ? strcmp(uri,"http://www.w3.org/2000/svg") != 0 : strcmp(prefix,"xlink") || strcmp(uri,"http://www.w3.org/1999/xlink"))) fail(o,CLEARTTY_INVALID_DATA);
}
static cleartty_status reference_walk(svg_font *o,unsigned index,unsigned depth,uint8_t *colors,uint8_t *heights) {
    if (colors[index] == 1u) return CLEARTTY_INVALID_DATA;
    if (depth >= SVG_DEPTH || (colors[index] == 2u && heights[index] > SVG_DEPTH-depth)) return CLEARTTY_CAPACITY_EXCEEDED;
    if (colors[index] == 2u) return CLEARTTY_OK;
    colors[index] = 1u; unsigned height = 1u; const svg_node *n = &o->nodes[index];
    for (unsigned child = n->child; child != UINT_MAX; child = o->nodes[child].next) {
        cleartty_status status = reference_walk(o,child,depth+1u,colors,heights); if (status != CLEARTTY_OK) return status;
        if (height < 1u+heights[child]) height = 1u+heights[child];
    }
    if (n->reference != UINT_MAX) {
        cleartty_status status = reference_walk(o,n->reference,depth+1u,colors,heights); if (status != CLEARTTY_OK) return status;
        if (height < 1u+heights[n->reference]) height = 1u+heights[n->reference];
    }
    if (n->style.clip != UINT_MAX) {
        cleartty_status status = reference_walk(o,n->style.clip,depth+1u,colors,heights); if (status != CLEARTTY_OK) return status;
        if (height < 1u+heights[n->style.clip]) height = 1u+heights[n->style.clip];
    }
    for (unsigned i = 0; i < n->style.mask_count; ++i) { if (n->style.mask_sources[i].kind != SVG_SOURCE_LOCAL) continue; unsigned target = n->style.mask_sources[i].reference;
        cleartty_status status = reference_walk(o,target,depth+1u,colors,heights); if (status != CLEARTTY_OK) return status;
        if (height < 1u+heights[target]) height = 1u+heights[target];
    }
    if ((n->style.mask&SVG_FILL) && n->style.fill.kind == SVG_GRADIENT) {
        cleartty_status status = reference_walk(o,n->style.fill.reference,depth+1u,colors,heights); if (status != CLEARTTY_OK) return status;
        if (height < 1u+heights[n->style.fill.reference]) height = 1u+heights[n->style.fill.reference];
    }
    if ((n->style.mask&SVG_STROKE) && n->style.stroke.kind == SVG_GRADIENT) {
        cleartty_status status = reference_walk(o,n->style.stroke.reference,depth+1u,colors,heights); if (status != CLEARTTY_OK) return status;
        if (height < 1u+heights[n->style.stroke.reference]) height = 1u+heights[n->style.stroke.reference];
    }
    for (unsigned i = 0; i < 3u; ++i) if (n->style.markers[i] != UINT_MAX) {
        cleartty_status status = reference_walk(o,n->style.markers[i],depth+1u,colors,heights); if (status != CLEARTTY_OK) return status;
        if (height < 1u+heights[n->style.markers[i]]) height = 1u+heights[n->style.markers[i]];
    }
    heights[index] = (uint8_t)height; colors[index] = 2u; return CLEARTTY_OK;
}
static cleartty_status compile_clip(svg_font *o,svg_node *n) {
    unsigned graphic = UINT_MAX;
    for (unsigned child = n->child; child != UINT_MAX; child = o->nodes[child].next) if (o->nodes[child].type != SVG_META) {
        if (graphic == UINT_MAX) graphic = child;
        ++n->clip_children;
        if (n->clip_children > SVG_CLIP_SHAPES) return CLEARTTY_CAPACITY_EXCEEDED;
        const svg_node *g = &o->nodes[child];
        if (g->type == SVG_USE) { g = &o->nodes[g->reference]; if (g->type != SVG_SHAPE) return CLEARTTY_INVALID_DATA; }
    }
    n->clip_child = graphic;
    return CLEARTTY_OK;
}
static cleartty_status references(svg_font *o) {
    for (unsigned i = 0; i < o->node_count; ++i) for (unsigned j = 0; j < o->nodes[i].style.mask_count; ++j) {
        svg_mask_source *source = o->mask_sources+(o->nodes[i].style.mask_sources-o->mask_sources)+j; if (!source->name) continue;
        if (source->kind == SVG_SOURCE_RASTER) {
            if (!source->pixels) { svg_node image = {0}; cleartty_status status = svg_image_load(o,&image,tstr_to_v(source->name)); if (status != CLEARTTY_OK) return status; source->pixels = image.image_pixels; source->width = image.image_width; source->height = image.image_height; }
            continue;
        }
        vstr key = tstr_to_v(source->name); const unsigned *target = map_get_const(&o->ids,&key);
        if (!target || o->nodes[*target].type != SVG_MASK_NODE) return CLEARTTY_INVALID_DATA;
        source->reference = *target;
    }
    for (unsigned i = 0; i < o->node_count; ++i) for (unsigned j = 0; j < 3u; ++j) if (o->nodes[i].style.marker_names[j]) {
        svg_style *s = &o->nodes[i].style; vstr key = tstr_to_v(s->marker_names[j]); const unsigned *target = map_get_const(&o->ids,&key);
        if (!target || o->nodes[*target].type != SVG_MARKER) return CLEARTTY_INVALID_DATA;
        s->markers[j] = *target;
    }
    for (unsigned i = 0; i < o->node_count; ++i) if (o->nodes[i].reference_name != NULL) {
        svg_node *n = &o->nodes[i]; vstr key = tstr_to_v(n->reference_name);
        const unsigned *target = map_get_const(&o->ids,&key);
        if (!target) return CLEARTTY_INVALID_DATA;
        unsigned type = o->nodes[*target].type;
        if (n->type == SVG_USE ? type != SVG_SHAPE && type != SVG_GROUP && type != SVG_USE && type != SVG_VIEWPORT && type != SVG_SYMBOL && type != SVG_IMAGE : type != SVG_LINEAR && type != SVG_RADIAL) return CLEARTTY_INVALID_DATA;
        n->reference = *target;
    }
    for (unsigned i = 0; i < o->node_count; ++i) if (o->nodes[i].style.clip_name != NULL) {
        svg_style *s = &o->nodes[i].style; vstr key = tstr_to_v(s->clip_name); const unsigned *target = map_get_const(&o->ids,&key);
        if (!target || o->nodes[*target].type != SVG_CLIP) return CLEARTTY_INVALID_DATA;
        s->clip = *target;
    }
    for (unsigned i = 0; i < o->node_count; ++i) if (o->nodes[i].style.fill_name != NULL) {
        svg_style *s = &o->nodes[i].style; vstr key = tstr_to_v(s->fill_name); const unsigned *target = map_get_const(&o->ids,&key);
        if (!target || (o->nodes[*target].type != SVG_LINEAR && o->nodes[*target].type != SVG_RADIAL)) return CLEARTTY_INVALID_DATA;
        s->fill.reference = *target;
    }
    for (unsigned i = 0; i < o->node_count; ++i) if (o->nodes[i].style.stroke_name != NULL) {
        svg_style *s = &o->nodes[i].style; vstr key = tstr_to_v(s->stroke_name); const unsigned *target = map_get_const(&o->ids,&key);
        if (!target || (o->nodes[*target].type != SVG_LINEAR && o->nodes[*target].type != SVG_RADIAL)) return CLEARTTY_INVALID_DATA;
        s->stroke.reference = *target;
    }
    for (unsigned i = 0; i < o->node_count; ++i) if (o->nodes[i].type == SVG_CLIP) {
        cleartty_status status = compile_clip(o,&o->nodes[i]); if (status != CLEARTTY_OK) return status;
    }
    uint8_t colors[SVG_NODES] = {0},heights[SVG_NODES] = {0};
    cleartty_status status = reference_walk(o,0u,0u,colors,heights); if (status != CLEARTTY_OK) return status;
    return svg_compile_gradients(o);
}
cleartty_status svg_parse_document(svg_font *o,vstr data) {
    if (data.len > SVG_XML) return CLEARTTY_CAPACITY_EXCEEDED;
    /* XML is required to be UTF-8; don't admit Expat's UTF-16 auto-detection. */
    if (memchr(data.data,0,data.len) != NULL) return CLEARTTY_INVALID_DATA;
    svg_allocator_state *previous = svg_memory_enter(&o->memory);
    const XML_Memory_Handling_Suite memory = {svg_alloc,svg_realloc,svg_free};
    o->parser = XML_ParserCreate_MM("UTF-8",&memory,"|");
    if (o->parser == NULL) { svg_memory_enter(previous); return o->memory.failure == CLEARTTY_OK ? CLEARTTY_OUT_OF_MEMORY : o->memory.failure; }
    XML_SetUserData(o->parser,o); XML_SetElementHandler(o->parser,start,end); XML_SetCharacterDataHandler(o->parser,text);
    XML_SetStartDoctypeDeclHandler(o->parser,doctype); XML_SetProcessingInstructionHandler(o->parser,instruction);
    XML_SetXmlDeclHandler(o->parser,declaration); XML_SetStartNamespaceDeclHandler(o->parser,namespace_start);
    (void)XML_SetParamEntityParsing(o->parser,XML_PARAM_ENTITY_PARSING_NEVER);
    enum XML_Status parsed = XML_Parse(o->parser,data.data,(int)data.len,XML_TRUE);
    cleartty_status status = o->status;
    if (status == CLEARTTY_OK && parsed != XML_STATUS_OK) status = o->memory.failure != CLEARTTY_OK ? o->memory.failure : XML_GetErrorCode(o->parser) == XML_ERROR_NO_MEMORY ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_INVALID_DATA;
    XML_ParserFree(o->parser); o->parser = NULL; svg_memory_enter(previous);
    if (status == CLEARTTY_OK && (!o->node_count || o->depth)) status = CLEARTTY_INVALID_DATA;
    if (status == CLEARTTY_OK) status = references(o);
    return status;
}
