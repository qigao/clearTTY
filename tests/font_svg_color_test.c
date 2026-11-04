#include "../src/font/svg_private.h"
#include <tinytest.h>
#include <limits.h>

/* Independent CSS named-color facts from the W3C numeric table. */
static const struct { const char *name; uint32_t value; } css_names[] = {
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
suite("SVG CSS sRGB color values") {
    static tstr text;
    after_each() { tstr_free(text); text = NULL; }
    for (unsigned i = 0; i < sizeof(css_names)/sizeof(*css_names); ++i) for (unsigned mixed_case = 0; mixed_case < 2u; ++mixed_case) {
    it("maps the complete named-color catalog with ASCII case independence color=%s mixed=%u",css_names[i].name,mixed_case) {
        text = tstr_dup(css_names[i].name); check_not_null(text);
        if (mixed_case) for (size_t j = 0; j < tstr_len(text); j += 2u) text[j] = (char)(text[j]-('a'-'A'));
        gty_svg_paint color; check_equal(gty_svg_parse_color(tstr_to_v(text),&color),GTY_OK); check_equal(color.kind,(unsigned)GTY_SVG_FIXED); check_equal(color.alpha,1.);
        for (unsigned c = 0; c < 3u; ++c) check_within(color.rgb[c],((css_names[i].value>>(16u-c*8u))&255u)/255.,1e-15);
    }
    }
    static const struct { const char *source; double rgb[3],alpha; } colors[] = {
        {"#0f08",{0,1,0},8./15.},{"#12345678",{18./255.,52./255.,86./255.},120./255.},
        {"#aBcD",{10./15.,11./15.,12./15.},13./15.},{"#AbCdEf",{171./255.,205./255.,239./255.},1},
        {"rgba(255,0,127.5,.5)",{1,0,.5},.5},{"rgb(100%,0%,50%,25%)",{1,0,.5},.25},
        {"RGBA(1e2 25% 127.5/.5)",{100./255.,.25,.5},.5},{"rgb(-1 300 -10% / 150%)",{0,1,0},1},
        {"rgba(1 2 3/-1)",{1./255.,2./255.,3./255.},0},{"rgb(1.25 2.5 3.75)",{1.25/255.,2.5/255.,3.75/255.},1},
        {"hsl(0,100%,50%)",{1,0,0},1},{"hsl(60 100% 50%)",{1,1,0},1},
        {"hsl(120 100% 50%)",{0,1,0},1},{"hsl(180 100% 50%)",{0,1,1},1},
        {"hsl(240 100% 50%)",{0,0,1},1},{"hsl(300 100% 50%)",{1,0,1},1},
        {"hsl(360 100% 50%)",{1,0,0},1},{"hsl(-60 100% 50%)",{1,0,1},1},
        {"hsl(720 100 50/.5)",{1,0,0},.5},{"hsla(400grad,100%,50%,25%)",{1,0,0},.25},
        {"HSLA(120GRAD 100% 50% /50%)",{.2,1,0},.5},{"hsl(90deg 100% 50%)",{.5,1,0},1},
        {"hsl(.5turn 100% 50%)",{0,1,1},1},{"hsl(3.141592653589793rad 100% 50%)",{0,1,1},1},
        {"hsl(17 0% 50%)",{.5,.5,.5},1},{"hsl(0 100% 25%)",{.5,0,0},1},
        {"hsl(120 -20 200)",{1,1,1},1},{"hsl(-1e-300 100% 50%)",{1,0,0},1},
        {" TrAnSpArEnT ",{0,0,0},0},{" rgba( 255 , 0 , 0 , 50% ) ",{1,0,0},.5}
    };
    for (unsigned i = 0; i < sizeof(colors)/sizeof(*colors); ++i) {
    it("retains precise CSS functional/hex/alpha values and specified range normalization case=%u",i) {
        gty_svg_paint color; check_equal(gty_svg_parse_color(vstr_from_cstr(colors[i].source),&color),GTY_OK); check_equal(color.kind,(unsigned)GTY_SVG_FIXED); check_within(color.alpha,colors[i].alpha,1e-14);
        for (unsigned c = 0; c < 3u; ++c) check_within(color.rgb[c],colors[i].rgb[c],1e-13);
    }
    }
    static const char *bad[] = {
        "","#","#1","#12","#12345","#1234567","#123456789","#ggg","#12345zff","red blue","light blue","reddish",
        "rgb()","rgb(1,2)","rgb(1,2,3,4,5)","rgb(1,2%,3)","rgb(1 2,3)","rgb(1,2 3)","rgb(1,,2,3)",
        "rgb(1 2 3,.5)","rgb(1,2,3/.5)","rgb(1 2 3 .5)","rgb(1 2 3/)","rgb(1 2 3",
        "rgb(1+2+3)","rgb(1. 2 3)","rgb(. 2 3)","rgb(1e 2 3)","rgb(1e+ 2 3)","rgb(1 2 3)red",
        "rgb (1 2 3)","rgb(1 2 3 / 50 %)","rgb(1 2 3 / .5,) ","rgb(1px 2 3)","rgb(1 2 3,)",
        "hsl(0,100,50)","hsl(0,100%,50)","hsl(0 100)","hsl(0% 100% 50%)","hsl(0px 100% 50%)",
        "hsl(0degree 100% 50%)","hsl(0 100% 50% .5)","hsl(0,100%,50%/.5)","hsla(0,100%,50%,)",
        "rgba(NaN,0,0,.5)","rgba(infinity 0 0)","rgb(none 0 0)","hsl(none 0 0)","rgb(from red r g b)",
        "var(--color)","var(--Color0)","var(--color00)","var(--color01)","var(--color+1)","var(--color-1)",
        "var(--color1.0)","var(--color1e0)","var(--color 1)","var('--color1')","var(--color1,red)",
        "var(--color1,)","var(--color999999,red)","var(--custom)","var(var(--color0))","var (--color0)",
        "var(--color1) blue","var(--color1x)","color(srgb 1 0 0)","hwb(0 0% 0%)","lab(50% 0 0)","CanvasText","red/*comment*/"
    };
    for (unsigned i = 0; i < sizeof(bad)/sizeof(*bad); ++i) {
    it("rejects malformed or unimplemented color syntax without changing output case=%u",i) {
        const gty_svg_paint sentinel = {.kind = UINT_MAX,.reference = 37u,.rgb = {.1,.2,.3},.alpha = .4}; gty_svg_paint color = sentinel;
        check_equal(gty_svg_parse_color(vstr_from_cstr(bad[i]),&color),GTY_INVALID_DATA); check_equal(&color,&sentinel,sizeof(color));
    }
    }
    static const struct { const char *source; unsigned index; } variables[] = {
        {"var(--color0)",0u},{"var(--color1)",1u},{" VaR( --color12345 ) ",12345u},{"VAR(--color65535)",65535u}
    };
    for (unsigned i = 0; i < sizeof(variables)/sizeof(*variables); ++i) {
    it("recognizes only canonical OpenType host palette names case=%u",i) {
        gty_svg_paint color; check_equal(gty_svg_parse_color(vstr_from_cstr(variables[i].source),&color),GTY_OK); check_equal(color.kind,(unsigned)GTY_SVG_PALETTE); check_equal(color.reference,variables[i].index);
    }
    }
    static const char *large[] = {"rgb(1e8 0 0)","rgba(0 0 0 / 1e8)","hsl(1e8 100% 50%)","rgb(1e-301 0 0)","var(--color65536)","var(--color100000)"};
    for (unsigned i = 0; i < sizeof(large)/sizeof(*large); ++i) {
    it("propagates the shared numeric resource admission case=%u",i) {
        gty_svg_paint color; check_equal(gty_svg_parse_color(vstr_from_cstr(large[i]),&color),GTY_CAPACITY_EXCEEDED);
    }
    }
    it("bounds color numeric tokens rather than truncating significant input") {
        text = tstr_dup("rgb("); check_not_null(text); for (unsigned i = 0; i < 129u; ++i) { text = tstr_cat(text,"0"); check_not_null(text); } text = tstr_cat(text," 0 0)"); check_not_null(text);
        gty_svg_paint color; check_equal(gty_svg_parse_color(tstr_to_v(text),&color),GTY_CAPACITY_EXCEEDED);
    }
}
