#ifndef CLEARTTY_SVG_CSS_H
#define CLEARTTY_SVG_CSS_H
#include "svg_private.h"

static inline bool gty_svg_css_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
static inline vstr gty_svg_css_trim(vstr s) {
    while (s.len && gty_svg_css_space(*s.data)) { ++s.data; --s.len; }
    while (s.len && gty_svg_css_space(s.data[s.len-1u])) --s.len;
    return s;
}
/* One CSS numeric prefix; SVG's trailing-decimal-point spelling is not a CSS
 * number token. Both outputs commit only after numeric admission succeeds. */
static inline gty_status gty_svg_css_number(vstr text,double *out,vstr *rest) {
    gty_svg_numbers n = {text,false,GTY_OK}; double value; if (!gty_svg_number(&n,&value)) return n.status == GTY_OK ? GTY_INVALID_DATA : n.status;
    size_t numeric = text.len-n.rest.len; for (size_t i = 0; i < numeric; ++i) if (text.data[i] == '.' && (i+1u == numeric || text.data[i+1u] < '0' || text.data[i+1u] > '9')) return GTY_INVALID_DATA;
    *out = value; *rest = n.rest; return GTY_OK;
}
/* Delimit only outside strings/functions. Slices borrow the current XML text. */
static inline gty_status gty_svg_css_take(vstr *text,char separator,vstr *out,bool *more) {
    unsigned depth = 0u; char quote = 0;
    for (size_t i = 0; i < text->len; ++i) {
        char c = text->data[i];
        if (quote) { if (c == '\\') { if (++i == text->len) return GTY_INVALID_DATA; } else if (c == quote) quote = 0; continue; }
        if (c == '\'' || c == '"') quote = c;
        else if (c == '(') { if (depth == GTY_SVG_DEPTH) return GTY_CAPACITY_EXCEEDED; ++depth; }
        else if (c == ')') { if (!depth) return GTY_INVALID_DATA; --depth; }
        else if (!depth && (separator == ' ' ? gty_svg_css_space(c) : c == separator)) { *out = gty_svg_css_trim(vstr_from_buf(text->data,i)); *text = gty_svg_css_trim(vstr_from_buf(text->data+i+1u,text->len-i-1u)); *more = true; return GTY_OK; }
    }
    if (quote || depth) return GTY_INVALID_DATA;
    *out = gty_svg_css_trim(*text); *text = (vstr){0}; *more = false; return GTY_OK;
}
/* One shorthand component; a top-level slash is returned as its own token.
 * Both scans use the same balanced-string/function rules as declarations. */
static inline gty_status gty_svg_css_component(vstr *text,vstr *out) {
    vstr input = gty_svg_css_trim(*text),rest = input,word,prefix,tail; bool more,slash;
    if (!input.len) return GTY_INVALID_DATA;
    gty_status status = gty_svg_css_take(&rest,' ',&word,&more); if (status != GTY_OK) return status;
    tail = word; status = gty_svg_css_take(&tail,'/',&prefix,&slash); if (status != GTY_OK) return status;
    if (!slash) { *text = rest; *out = word; }
    else { size_t used = prefix.len ? prefix.len : 1u; *out = prefix.len ? prefix : vstr_from_buf(input.data,1u); *text = gty_svg_css_trim(vstr_from_buf(input.data+used,input.len-used)); }
    return GTY_OK;
}
#endif
