#include "svg_private.h"
#include <math.h>
#include <string.h>

cleartty_status svg_parse_palette_color(const svg_font *o,vstr text,svg_paint *out) {
    svg_paint p; cleartty_status status = svg_parse_color(text,&p); if (status != CLEARTTY_OK) return status;
    if (p.kind == SVG_PALETTE) { if (p.reference >= o->palette_entries) return CLEARTTY_INVALID_DATA; FT_Color c = o->palette[p.reference]; p = (svg_paint){.kind = SVG_FIXED,.rgb = {c.red/255.,c.green/255.,c.blue/255.},.alpha = c.alpha/255.}; }
    *out = p; return CLEARTTY_OK;
}

static bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f'; }
static vstr trim(vstr s) {
    while (s.len && space(*s.data)) { ++s.data; --s.len; }
    while (s.len && space(s.data[s.len-1u])) --s.len;
    return s;
}
static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c+('a'-'A')) : c; }
bool svg_color_keyword(vstr s,const char *keyword) {
    size_t length = strlen(keyword); if (s.len != length) return false;
    for (size_t i = 0; i < length; ++i) if (lower(s.data[i]) != keyword[i]) return false;
    return true;
}
static double unit(double value) { return fmin(1.,fmax(0.,value)); }
static int hex(char c) { c = lower(c); return c >= '0' && c <= '9' ? c-'0' : c >= 'a' && c <= 'f' ? c-'a'+10 : -1; }
static bool digit(char c) { return c >= '0' && c <= '9'; }
/* CSS numbers cannot consume a trailing dot or SVG's implicit signed separator.
 * Conversion and finite/token/magnitude admission still belong to the SVG reader. */
static cleartty_status number(vstr *rest,double *out) {
    vstr s = *rest; size_t p = 0u,digits = 0u;
    if (p < s.len && (s.data[p] == '+' || s.data[p] == '-')) ++p;
    while (p < s.len && digit(s.data[p])) { ++p; ++digits; }
    if (p < s.len && s.data[p] == '.') {
        ++p; size_t start = p; while (p < s.len && digit(s.data[p])) { ++p; ++digits; }
        if (p == start) return CLEARTTY_INVALID_DATA;
    }
    if (!digits) return CLEARTTY_INVALID_DATA;
    if (p < s.len && (s.data[p] == 'e' || s.data[p] == 'E')) {
        ++p; if (p < s.len && (s.data[p] == '+' || s.data[p] == '-')) ++p;
        size_t start = p; while (p < s.len && digit(s.data[p])) ++p;
        if (p == start) return CLEARTTY_INVALID_DATA;
    }
    svg_numbers n = {vstr_from_buf(s.data,p),false,CLEARTTY_OK};
    if (!svg_parse_number(&n,out)) return n.status == CLEARTTY_OK ? CLEARTTY_INVALID_DATA : n.status;
    *rest = vstr_from_buf(s.data+p,s.len-p); return CLEARTTY_OK;
}
static bool percentage(vstr *s) {
    if (!s->len || *s->data != '%') return false;
    ++s->data; --s->len; return true;
}
static cleartty_status hue(vstr *s,double *out) {
    double value; cleartty_status status = number(s,&value); if (status != CLEARTTY_OK) return status;
    size_t length = 0u; while (length < s->len && ((lower(s->data[length]) >= 'a' && lower(s->data[length]) <= 'z'))) ++length;
    vstr suffix = vstr_from_buf(s->data,length); double turns;
    if (!length || svg_color_keyword(suffix,"deg")) turns = value/360.;
    else if (svg_color_keyword(suffix,"grad")) turns = value/400.;
    else if (svg_color_keyword(suffix,"rad")) turns = value/(2.*acos(-1.));
    else if (svg_color_keyword(suffix,"turn")) turns = value;
    else return CLEARTTY_INVALID_DATA;
    s->data += length; s->len -= length; turns = fmod(turns,1.); if (turns < 0.) turns += 1.;
    if (turns == 1.) turns = 0.; /* Rounded periodic upper endpoint is zero hue. */
    *out = turns; return CLEARTTY_OK;
}
static void hsl_color(double h,double s,double l,double *rgb) {
    double chroma = (1.-fabs(2.*l-1.))*s,sector = h*6.;
    double secondary = chroma*(1.-fabs(fmod(sector,2.)-1.)),base = l-chroma*.5;
    unsigned part = (unsigned)sector;
    rgb[0] = base+(part == 0u || part == 5u ? chroma : part == 1u || part == 4u ? secondary : 0.);
    rgb[1] = base+(part == 1u || part == 2u ? chroma : part == 0u || part == 3u ? secondary : 0.);
    rgb[2] = base+(part == 3u || part == 4u ? chroma : part == 2u || part == 5u ? secondary : 0.);
}
static cleartty_status functional(vstr s,bool hsl,svg_paint *out) {
    double values[3]; bool percent[3] = {false,false,false},legacy = false;
    s = trim(s);
    for (unsigned i = 0; i < 3u; ++i) {
        cleartty_status status = hsl && i == 0u ? hue(&s,&values[i]) : number(&s,&values[i]);
        if (status != CLEARTTY_OK) return status;
        if (!hsl || i != 0u) percent[i] = percentage(&s);
        vstr tail = trim(s);
        if (i == 0u) legacy = tail.len && *tail.data == ',';
        if (i < 2u) {
            if (legacy) {
                if (!tail.len || *tail.data != ',') return CLEARTTY_INVALID_DATA;
                ++tail.data; --tail.len; tail = trim(tail);
            } else if (tail.len == s.len) return CLEARTTY_INVALID_DATA;
        }
        s = tail;
    }
    if (legacy && (hsl ? !percent[1] || !percent[2] : percent[0] != percent[1] || percent[1] != percent[2])) return CLEARTTY_INVALID_DATA;
    if (s.len) {
        if (*s.data != (legacy ? ',' : '/')) return CLEARTTY_INVALID_DATA;
        ++s.data; --s.len; s = trim(s); double alpha;
        cleartty_status status = number(&s,&alpha); if (status != CLEARTTY_OK) return status;
        bool percent_alpha = percentage(&s); out->alpha = unit(alpha/(percent_alpha ? 100. : 1.));
        if (trim(s).len) return CLEARTTY_INVALID_DATA;
    }
    if (hsl) hsl_color(values[0],unit(values[1]/100.),unit(values[2]/100.),out->rgb);
    else for (unsigned i = 0; i < 3u; ++i) out->rgb[i] = unit(values[i]/(percent[i] ? 100. : 255.));
    return CLEARTTY_OK;
}

typedef struct svg_named_color { const char *name; uint32_t rgb; } svg_named_color;
/* Standard RGB facts: https://www.w3.org/TR/css-color-4/#named-colors */
static const svg_named_color named[] = {
    {"aliceblue",0xf0f8ff},{"antiquewhite",0xfaebd7},{"aqua",0x00ffff},{"aquamarine",0x7fffd4},
    {"azure",0xf0ffff},{"beige",0xf5f5dc},{"bisque",0xffe4c4},{"black",0x000000},
    {"blanchedalmond",0xffebcd},{"blue",0x0000ff},{"blueviolet",0x8a2be2},{"brown",0xa52a2a},
    {"burlywood",0xdeb887},{"cadetblue",0x5f9ea0},{"chartreuse",0x7fff00},{"chocolate",0xd2691e},
    {"coral",0xff7f50},{"cornflowerblue",0x6495ed},{"cornsilk",0xfff8dc},{"crimson",0xdc143c},
    {"cyan",0x00ffff},{"darkblue",0x00008b},{"darkcyan",0x008b8b},{"darkgoldenrod",0xb8860b},
    {"darkgray",0xa9a9a9},{"darkgreen",0x006400},{"darkgrey",0xa9a9a9},{"darkkhaki",0xbdb76b},
    {"darkmagenta",0x8b008b},{"darkolivegreen",0x556b2f},{"darkorange",0xff8c00},{"darkorchid",0x9932cc},
    {"darkred",0x8b0000},{"darksalmon",0xe9967a},{"darkseagreen",0x8fbc8f},{"darkslateblue",0x483d8b},
    {"darkslategray",0x2f4f4f},{"darkslategrey",0x2f4f4f},{"darkturquoise",0x00ced1},{"darkviolet",0x9400d3},
    {"deeppink",0xff1493},{"deepskyblue",0x00bfff},{"dimgray",0x696969},{"dimgrey",0x696969},
    {"dodgerblue",0x1e90ff},{"firebrick",0xb22222},{"floralwhite",0xfffaf0},{"forestgreen",0x228b22},
    {"fuchsia",0xff00ff},{"gainsboro",0xdcdcdc},{"ghostwhite",0xf8f8ff},{"gold",0xffd700},
    {"goldenrod",0xdaa520},{"gray",0x808080},{"green",0x008000},{"greenyellow",0xadff2f},
    {"grey",0x808080},{"honeydew",0xf0fff0},{"hotpink",0xff69b4},{"indianred",0xcd5c5c},
    {"indigo",0x4b0082},{"ivory",0xfffff0},{"khaki",0xf0e68c},{"lavender",0xe6e6fa},
    {"lavenderblush",0xfff0f5},{"lawngreen",0x7cfc00},{"lemonchiffon",0xfffacd},{"lightblue",0xadd8e6},
    {"lightcoral",0xf08080},{"lightcyan",0xe0ffff},{"lightgoldenrodyellow",0xfafad2},{"lightgray",0xd3d3d3},
    {"lightgreen",0x90ee90},{"lightgrey",0xd3d3d3},{"lightpink",0xffb6c1},{"lightsalmon",0xffa07a},
    {"lightseagreen",0x20b2aa},{"lightskyblue",0x87cefa},{"lightslategray",0x778899},{"lightslategrey",0x778899},
    {"lightsteelblue",0xb0c4de},{"lightyellow",0xffffe0},{"lime",0x00ff00},{"limegreen",0x32cd32},
    {"linen",0xfaf0e6},{"magenta",0xff00ff},{"maroon",0x800000},{"mediumaquamarine",0x66cdaa},
    {"mediumblue",0x0000cd},{"mediumorchid",0xba55d3},{"mediumpurple",0x9370db},{"mediumseagreen",0x3cb371},
    {"mediumslateblue",0x7b68ee},{"mediumspringgreen",0x00fa9a},{"mediumturquoise",0x48d1cc},{"mediumvioletred",0xc71585},
    {"midnightblue",0x191970},{"mintcream",0xf5fffa},{"mistyrose",0xffe4e1},{"moccasin",0xffe4b5},
    {"navajowhite",0xffdead},{"navy",0x000080},{"oldlace",0xfdf5e6},{"olive",0x808000},
    {"olivedrab",0x6b8e23},{"orange",0xffa500},{"orangered",0xff4500},{"orchid",0xda70d6},
    {"palegoldenrod",0xeee8aa},{"palegreen",0x98fb98},{"paleturquoise",0xafeeee},{"palevioletred",0xdb7093},
    {"papayawhip",0xffefd5},{"peachpuff",0xffdab9},{"peru",0xcd853f},{"pink",0xffc0cb},
    {"plum",0xdda0dd},{"powderblue",0xb0e0e6},{"purple",0x800080},{"rebeccapurple",0x663399},
    {"red",0xff0000},{"rosybrown",0xbc8f8f},{"royalblue",0x4169e1},{"saddlebrown",0x8b4513},
    {"salmon",0xfa8072},{"sandybrown",0xf4a460},{"seagreen",0x2e8b57},{"seashell",0xfff5ee},
    {"sienna",0xa0522d},{"silver",0xc0c0c0},{"skyblue",0x87ceeb},{"slateblue",0x6a5acd},
    {"slategray",0x708090},{"slategrey",0x708090},{"snow",0xfffafa},{"springgreen",0x00ff7f},
    {"steelblue",0x4682b4},{"tan",0xd2b48c},{"teal",0x008080},{"thistle",0xd8bfd8},
    {"tomato",0xff6347},{"turquoise",0x40e0d0},{"violet",0xee82ee},{"wheat",0xf5deb3},
    {"white",0xffffff},{"whitesmoke",0xf5f5f5},{"yellow",0xffff00},{"yellowgreen",0x9acd32}
};

cleartty_status svg_parse_color(vstr text,svg_paint *out) {
    vstr s = trim(text); svg_paint p = {.kind = SVG_FIXED,.alpha = 1.};
    if (svg_color_keyword(s,"none")) p.kind = SVG_NONE;
    else if (svg_color_keyword(s,"currentcolor")) p.kind = SVG_CURRENT;
    else if (svg_color_keyword(s,"context-fill")) p.kind = SVG_CONTEXT_FILL;
    else if (svg_color_keyword(s,"context-stroke")) p.kind = SVG_CONTEXT_STROKE;
    else if (svg_color_keyword(s,"transparent")) p.alpha = 0.;
    else if (s.len && *s.data == '#') {
        size_t digits = s.len-1u; if (digits != 3u && digits != 4u && digits != 6u && digits != 8u) return CLEARTTY_INVALID_DATA;
        bool short_form = digits <= 4u; unsigned channels = digits == 4u || digits == 8u ? 4u : 3u;
        for (unsigned i = 0; i < channels; ++i) {
            unsigned position = 1u+i*(short_form ? 1u : 2u); int a = hex(s.data[position]),b = short_form ? a : hex(s.data[position+1u]);
            if (a < 0 || b < 0) return CLEARTTY_INVALID_DATA;
            double value = (a*16.+b)/255.; if (i == 3u) p.alpha = value; else p.rgb[i] = value;
        }
    } else {
        size_t bracket = 0u; while (bracket < s.len && s.data[bracket] != '(') ++bracket;
        if (bracket < s.len) {
            if (s.data[s.len-1u] != ')') return CLEARTTY_INVALID_DATA;
            vstr function = vstr_from_buf(s.data,bracket); bool hsl = svg_color_keyword(function,"hsl") || svg_color_keyword(function,"hsla");
            vstr arguments = trim(vstr_from_buf(s.data+bracket+1u,s.len-bracket-2u));
            if (svg_color_keyword(function,"var")) {
                /* OpenType supplies only canonical --colorN names. No fallback. */
                if (arguments.len < 8u || memcmp(arguments.data,"--color",7u) || memchr(arguments.data,',',arguments.len)) return CLEARTTY_INVALID_DATA;
                vstr digits = vstr_from_buf(arguments.data+7u,arguments.len-7u);
                if (digits.len > 1u && *digits.data == '0') return CLEARTTY_INVALID_DATA;
                for (size_t i = 0; i < digits.len; ++i) if (digits.data[i] < '0' || digits.data[i] > '9') return CLEARTTY_INVALID_DATA;
                if (digits.len > 5u) return CLEARTTY_CAPACITY_EXCEEDED;
                unsigned index = 0u; for (size_t i = 0; i < digits.len; ++i) index = index*10u+(unsigned)(digits.data[i]-'0');
                if (index > UINT16_MAX) return CLEARTTY_CAPACITY_EXCEEDED;
                p.kind = SVG_PALETTE; p.reference = index;
            } else {
                if (!hsl && !svg_color_keyword(function,"rgb") && !svg_color_keyword(function,"rgba")) return CLEARTTY_INVALID_DATA;
                cleartty_status status = functional(arguments,hsl,&p); if (status != CLEARTTY_OK) return status;
            }
        } else {
            unsigned i; for (i = 0; i < sizeof(named)/sizeof(*named); ++i) if (svg_color_keyword(s,named[i].name)) break;
            if (i == sizeof(named)/sizeof(*named)) return CLEARTTY_INVALID_DATA;
            for (unsigned c = 0; c < 3u; ++c) p.rgb[c] = ((named[i].rgb>>(16u-c*8u))&255u)/255.;
        }
    }
    *out = p; return CLEARTTY_OK;
}
