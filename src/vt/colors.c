#include "colors_internal.h"
#include "../common/owned_bytes_internal.h"
#include <core/fmt.h>
#include <math.h>
#include <string.h>

enum { COLOR_OP_MAX = 256, COLOR_FOREGROUND = 256, COLOR_BACKGROUND, COLOR_CURSOR };
typedef struct color_op { unsigned index; uint32_t value; bool query; } color_op;
typedef struct color_name { const char *name; uint32_t rgba; } color_name;
static const color_name x11_colors[] = {
#include "x11_colors_generated.inc"
};
_Static_assert(sizeof(x11_colors)/sizeof(*x11_colors) == 782u,"Complete X.Org rgb1.1.1 catalog");

static unsigned char color_lower(unsigned char c) {
    return c >= 'A' && c <= 'Z' ? (unsigned char)(c+('a'-'A')) : c;
}
static bool color_prefix(vstr text, const char *prefix) {
    size_t n = strlen(prefix);
    if (text.len < n) return false;
    for (size_t i = 0u; i < n; ++i)
        if (color_lower((unsigned char)text.data[i]) != (unsigned char)prefix[i]) return false;
    return true;
}
static int color_name_compare(vstr text, const char *name) {
    size_t i = 0u;
    for (; i < text.len && name[i] != '\0'; ++i) {
        unsigned char c = color_lower((unsigned char)text.data[i]);
        if (c != (unsigned char)name[i]) return c < (unsigned char)name[i] ? -1 : 1;
    }
    return i < text.len ? 1 : name[i] != '\0' ? -1 : 0;
}
static cleartty_status color_named(vstr text, uint32_t *out) {
    if (text.len == 0u || text.len > 22u) return CLEARTTY_INVALID_DATA;
    size_t first = 0u, last = sizeof(x11_colors)/sizeof(*x11_colors);
    while (first < last) {
        size_t middle = first+(last-first)/2u;
        int order = color_name_compare(text,x11_colors[middle].name);
        if (order == 0) { *out = x11_colors[middle].rgba; return CLEARTTY_OK; }
        if (order < 0) last = middle; else first = middle+1u;
    }
    return CLEARTTY_INVALID_DATA;
}

/* Locale-independent bounded decimal grammar. Exact first/last nonzero digit
 * positions admit the mathematical domain before the rounded sRGB conversion.
 * Every digit participates; <=128 digits cannot overflow a double mantissa. */
static cleartty_status color_intensity(vstr text, unsigned *out) {
    if (text.len > 128u) return CLEARTTY_CAPACITY_EXCEEDED;
    if (text.len == 0u) return CLEARTTY_INVALID_DATA;
    size_t i = 0u; bool negative = false, point = false, digit = false;
    if (text.data[i] == '+' || text.data[i] == '-') { negative = text.data[i] == '-'; ++i; }
    double mantissa = 0.; int digits = 0, first = -1, last = -1, leading = 0;
    int fraction = 0, exponent = 0;
    for (; i < text.len; ++i) {
        unsigned char c = (unsigned char)text.data[i];
        if (c == '.' && !point) { point = true; continue; }
        if (c < '0' || c > '9') break;
        digit = true;
        if (point) ++fraction;
        if (c != '0') {
            if (first < 0) { first = digits; leading = c-'0'; }
            last = digits;
        }
        mantissa = mantissa*10.+(c-'0'); ++digits;
    }
    if (!digit) return CLEARTTY_INVALID_DATA;
    if (i < text.len && (text.data[i] == 'e' || text.data[i] == 'E')) {
        ++i; bool minus = false;
        if (i < text.len && (text.data[i] == '+' || text.data[i] == '-')) { minus = text.data[i] == '-'; ++i; }
        size_t start = i;
        for (; i < text.len && text.data[i] >= '0' && text.data[i] <= '9'; ++i) {
            if (exponent > 1000) return CLEARTTY_CAPACITY_EXCEEDED;
            exponent = exponent*10+(text.data[i]-'0');
        }
        if (start == i) return CLEARTTY_INVALID_DATA;
        if (minus) exponent = -exponent;
    }
    if (i != text.len) return CLEARTTY_INVALID_DATA;
    int scale = exponent-fraction;
    if (scale < -300 || scale > 300) return CLEARTTY_CAPACITY_EXCEEDED;
    if (first >= 0) {
        if (negative) return CLEARTTY_INVALID_DATA;
        int position = digits-fraction+exponent-first;
        if (position > 1 || (position == 1 && (leading != 1 || last != first))) return CLEARTTY_INVALID_DATA;
    }
    double linear = mantissa*pow(10.,(double)scale);
    double srgb = linear <= .0031308 ? 12.92*linear : 1.055*pow(linear,1./2.4)-.055;
    *out = (unsigned)(srgb*255.+.5); return CLEARTTY_OK;
}

static bool color_field(vstr *input, vstr *field) {
    if (input->data == NULL) return false;
    size_t n = 0u;
    while (n < input->len && input->data[n] != ';') ++n;
    *field = vstr_from_buf(input->data, n);
    *input = n == input->len ? (vstr){0} : vstr_from_buf(input->data+n+1u, input->len-n-1u);
    return true;
}
static bool color_number(vstr text, unsigned *out) {
    if (text.len == 0u || text.len > 3u) return false;
    unsigned value = 0u;
    for (size_t i = 0u; i < text.len; ++i) {
        if (text.data[i] < '0' || text.data[i] > '9') return false;
        value = value*10u+(unsigned)(text.data[i]-'0');
    }
    *out = value; return true;
}
static bool color_hex(vstr text, unsigned *out) {
    if (text.len == 0u || text.len > 4u) return false;
    unsigned value = 0u;
    for (size_t i = 0u; i < text.len; ++i) {
        unsigned char c = (unsigned char)text.data[i]; unsigned digit;
        if (c >= '0' && c <= '9') digit = c-'0';
        else if (c >= 'a' && c <= 'f') digit = c-'a'+10u;
        else if (c >= 'A' && c <= 'F') digit = c-'A'+10u;
        else return false;
        value = value*16u+digit;
    }
    *out = value; return true;
}
/* X11 #RGB uses the most significant bits; rgb:r/g/b scales each component.
 * Reduce to the renderer's8-bit channels only after parsing the full component. */
static cleartty_status color_spec(vstr text, uint32_t *out) {
    while (text.len != 0u && text.data[0] == ' ') { ++text.data; --text.len; }
    while (text.len != 0u && text.data[text.len-1u] == ' ') --text.len;
    uint32_t rgba = 255u;
    if (text.len >= 4u && text.data[0] == '#' && (text.len-1u)%3u == 0u) {
        size_t digits = (text.len-1u)/3u;
        if (digits > 4u) return CLEARTTY_INVALID_DATA;
        for (unsigned i = 0u; i < 3u; ++i) {
            unsigned value;
            if (!color_hex(vstr_from_buf(text.data+1u+i*digits,digits), &value)) return CLEARTTY_INVALID_DATA;
            value = (value << (unsigned)((4u-digits)*4u)) >> 8u;
            rgba |= value << (24u-i*8u);
        }
    } else if (color_prefix(text,"rgb:") || color_prefix(text,"rgbi:")) {
        bool intensity = color_prefix(text,"rgbi:");
        size_t start = intensity ? 5u : 4u;
        for (unsigned i = 0u; i < 3u; ++i) {
            size_t end = start;
            while (end < text.len && text.data[end] != '/') ++end;
            unsigned value;
            if (i < 2u ? end == text.len : end != text.len) return CLEARTTY_INVALID_DATA;
            vstr component = vstr_from_buf(text.data+start,end-start);
            if (intensity) {
                cleartty_status status = color_intensity(component,&value);
                if (status != CLEARTTY_OK) return status;
            } else {
                if (!color_hex(component,&value)) return CLEARTTY_INVALID_DATA;
                unsigned max = (1u << (unsigned)(component.len*4u))-1u;
                value = (value*65535u/max) >> 8u;
            }
            rgba |= value << (24u-i*8u); start = end+1u;
        }
    } else return color_named(text,out);
    *out = rgba; return CLEARTTY_OK;
}
static uint32_t color_value(const cleartty_dynamic_colors *colors, unsigned index) {
    return index < COLOR_FOREGROUND ? colors->palette[index] : index == COLOR_FOREGROUND ?
        colors->foreground : index == COLOR_BACKGROUND ? colors->background : colors->cursor;
}
static void color_set(cleartty_dynamic_colors *colors, unsigned index, uint32_t value, bool reset) {
    if (index < COLOR_FOREGROUND) {
        colors->palette[index] = value;
        uint64_t bit = UINT64_C(1) << (index % 64u);
        if (reset) colors->palette_overrides[index / 64u] &= ~bit;
        else colors->palette_overrides[index / 64u] |= bit;
    }
    else if (index == COLOR_FOREGROUND) { colors->foreground = value; colors->foreground_override = !reset; }
    else if (index == COLOR_BACKGROUND) { colors->background = value; colors->background_override = !reset; }
    else { colors->cursor = value; colors->cursor_override = !reset; }
}

enum {
    COLOR_REPLY_FRAME_BYTES=sizeof("\x1b]4;255;rgb:ffff/ffff/ffff\x1b\\")-1u,
    COLOR_REPLY_BYTES=COLOR_OP_MAX*COLOR_REPLY_FRAME_BYTES
};
static int color_reply_frame(char *output,size_t capacity,bool palette,bool bel,unsigned index,uint32_t color) {
    const char *end=bel?"\x07":"\x1b\\";
    if (palette) return fmt(output,capacity,"\x1b]4;{};rgb:{:04x}/{:04x}/{:04x}{}",index,
        (color>>24u)*257u,((color>>16u)&255u)*257u,((color>>8u)&255u)*257u,end);
    return fmt(output,capacity,"\x1b]{};rgb:{:04x}/{:04x}/{:04x}{}",index-COLOR_FOREGROUND+10u,
        (color>>24u)*257u,((color>>16u)&255u)*257u,((color>>8u)&255u)*257u,end);
}

cleartty_status osc_colors(cleartty_vt_parser *parser, vstr command, bool bel) {
    vstr field; unsigned code;
    if (!color_field(&command,&field) || !color_number(field,&code)) return CLEARTTY_OK;
    bool palette = code == 4u || code == 104u;
    bool reset = code == 104u || (code >= 110u && code <= 112u);
    if (!palette && !reset && (code < 10u || code > 12u)) return CLEARTTY_OK;
    color_op ops[COLOR_OP_MAX]; size_t count = 0u;
    const cleartty_terminal_colors *baseline = &parser->screen->colors;
    if (reset && !palette) {
        if (command.data != NULL && command.len != 0u) return CLEARTTY_OK;
        unsigned index = COLOR_FOREGROUND+code-110u;
        ops[count++] = (color_op){index, code == 110u ? baseline->foreground : code == 111u ? baseline->background : baseline->cursor, false};
    } else if (code == 104u && (command.data == NULL || command.len == 0u)) {
        for (unsigned i = 0u; i < CLEARTTY_PALETTE_SIZE; ++i)
            ops[count++] = (color_op){i,cleartty_terminal_initial_color(baseline,i),false};
    } else {
        unsigned dynamic = COLOR_FOREGROUND+code-10u;
        while (color_field(&command,&field)) {
            unsigned index = dynamic;
            if (palette) {
                if (!color_number(field,&index) || index >= CLEARTTY_PALETTE_SIZE) return CLEARTTY_OK;
                if (!reset && !color_field(&command,&field)) return CLEARTTY_OK;
            } else if (dynamic++ > COLOR_CURSOR) return CLEARTTY_OK;
            color_op op = {index,0u,false};
            if (reset) op.value = cleartty_terminal_initial_color(baseline,index);
            else if (field.len == 1u && field.data[0] == '?') op.query = true;
            else {
                cleartty_status status = color_spec(field,&op.value);
                if (status == CLEARTTY_INVALID_DATA) return CLEARTTY_OK;
                if (status != CLEARTTY_OK) return status;
            }
            if (count == COLOR_OP_MAX) return CLEARTTY_CAPACITY_EXCEEDED;
            ops[count++] = op;
        }
        if (count == 0u) return CLEARTTY_OK;
    }
    cleartty_dynamic_colors candidate=parser->screen->dynamic_colors;
    size_t length=0u;
    for (size_t i=0u;i<count;++i) {
        color_op op=ops[i];
        if (!op.query) { color_set(&candidate,op.index,op.value,reset); continue; }
        if (parser->reply==NULL) continue;
        char frame[COLOR_REPLY_FRAME_BYTES+1u];
        int written=color_reply_frame(frame,sizeof(frame),palette,bel,op.index,color_value(&candidate,op.index));
        if (written<=0 || written>COLOR_REPLY_FRAME_BYTES) return CLEARTTY_INVALID_STATE;
        if ((size_t)written>COLOR_REPLY_BYTES-length) return CLEARTTY_CAPACITY_EXCEEDED;
        length+=(size_t)written;
    }
    if (length!=0u) {
        cleartty_owned_bytes reply={0};
        cleartty_status status=owned_bytes_allocate(parser->screen->_allocator,length,COLOR_REPLY_BYTES,&reply);
        if (status!=CLEARTTY_OK) return status;
        candidate=parser->screen->dynamic_colors;
        size_t offset=0u;
        for (size_t i=0u;i<count;++i) {
            color_op op=ops[i];
            if (!op.query) { color_set(&candidate,op.index,op.value,reset); continue; }
            int written=color_reply_frame((char *)reply.bytes.data+offset,length-offset+1u,
                palette,bel,op.index,color_value(&candidate,op.index));
            if (written<=0 || (size_t)written>length-offset) { status=CLEARTTY_INVALID_STATE; break; }
            offset+=(size_t)written;
        }
        if (status==CLEARTTY_OK && offset!=length) status=CLEARTTY_INVALID_STATE;
        if (status==CLEARTTY_OK) status=parser->reply(parser->reply_context,(const uint8_t *)reply.bytes.data,length);
        cleartty_owned_bytes_destroy(&reply);
        if (status!=CLEARTTY_OK) return status;
    }
    const cleartty_dynamic_colors *old = &parser->screen->dynamic_colors;
    if (memcmp(old->palette,candidate.palette,sizeof(candidate.palette)) != 0 ||
        old->foreground != candidate.foreground || old->background != candidate.background ||
        old->cursor != candidate.cursor || old->background_override != candidate.background_override ||
        old->cursor_override != candidate.cursor_override) {
        cleartty_screen_mark_all_dirty(parser->screen);
    }
    /* Equal RGB is still an explicit assignment/reset. Commit provenance even
     * when there is no visual damage; queries copied it without modification. */
    parser->screen->dynamic_colors = candidate;
    return CLEARTTY_OK;
}

cleartty_status cleartty_screen_rebase_colors(cleartty_screen *screen, const cleartty_terminal_colors *colors) {
    if (screen == NULL || screen->cells == NULL || colors == NULL || !cleartty_terminal_colors_valid(*colors))
        return CLEARTTY_INVALID_ARGUMENT;
    cleartty_terminal_colors baseline = *colors; /* Also admits &screen->colors. */
    cleartty_dynamic_colors candidate = screen->dynamic_colors;
    for (unsigned i = 0u; i < CLEARTTY_PALETTE_SIZE; ++i)
        if ((candidate.palette_overrides[i / 64u] & (UINT64_C(1) << (i % 64u))) == 0u)
            candidate.palette[i] = cleartty_terminal_initial_color(&baseline, i);
    if (!candidate.foreground_override) candidate.foreground = baseline.foreground;
    if (!candidate.background_override) candidate.background = baseline.background;
    if (!candidate.cursor_override) candidate.cursor = baseline.cursor;
    /* No failing operations after complete admission. This presentation change
     * releases the hold without changing content versions or borrowed text. */
    screen->colors = baseline;
    screen->dynamic_colors = candidate;
    (void)cleartty_screen_set_synchronized_output(screen, false);
    cleartty_screen_mark_all_dirty(screen);
    return CLEARTTY_OK;
}
