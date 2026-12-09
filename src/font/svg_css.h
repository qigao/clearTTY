#ifndef CLEARTTY_SVG_CSS_H
#define CLEARTTY_SVG_CSS_H
#include "svg_private.h"

static inline bool svg_css_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
static inline vstr svg_css_trim(vstr s) {
    while (s.len && svg_css_space(*s.data)) { ++s.data; --s.len; }
    while (s.len && svg_css_space(s.data[s.len-1u])) --s.len;
    return s;
}
/* One CSS numeric prefix; SVG's trailing-decimal-point spelling is not a CSS
 * number token. Both outputs commit only after numeric admission succeeds. */
static inline cleartty_status svg_css_number(vstr text,double *out,vstr *rest) {
    svg_numbers n = {text,false,CLEARTTY_OK}; double value; if (!svg_parse_number(&n,&value)) return n.status == CLEARTTY_OK ? CLEARTTY_INVALID_DATA : n.status;
    size_t numeric = text.len-n.rest.len; for (size_t i = 0; i < numeric; ++i) if (text.data[i] == '.' && (i+1u == numeric || text.data[i+1u] < '0' || text.data[i+1u] > '9')) return CLEARTTY_INVALID_DATA;
    *out = value; *rest = n.rest; return CLEARTTY_OK;
}
/* Delimit only outside strings/functions. Slices borrow the current XML text. */
static inline cleartty_status svg_css_take(vstr *text,char separator,vstr *out,bool *more) {
    unsigned depth = 0u; char quote = 0;
    for (size_t i = 0; i < text->len; ++i) {
        char c = text->data[i];
        if (quote) { if (c == '\\') { if (++i == text->len) return CLEARTTY_INVALID_DATA; } else if (c == quote) quote = 0; continue; }
        if (c == '\'' || c == '"') quote = c;
        else if (c == '(') { if (depth == SVG_DEPTH) return CLEARTTY_CAPACITY_EXCEEDED; ++depth; }
        else if (c == ')') { if (!depth) return CLEARTTY_INVALID_DATA; --depth; }
        else if (!depth && (separator == ' ' ? svg_css_space(c) : c == separator)) { *out = svg_css_trim(vstr_from_buf(text->data,i)); *text = svg_css_trim(vstr_from_buf(text->data+i+1u,text->len-i-1u)); *more = true; return CLEARTTY_OK; }
    }
    if (quote || depth) return CLEARTTY_INVALID_DATA;
    *out = svg_css_trim(*text); *text = (vstr){0}; *more = false; return CLEARTTY_OK;
}
/* One shorthand component; a top-level slash is returned as its own token.
 * Both scans use the same balanced-string/function rules as declarations. */
static inline cleartty_status svg_css_component(vstr *text,vstr *out) {
    vstr input = svg_css_trim(*text),rest = input,word,prefix,tail; bool more,slash;
    if (!input.len) return CLEARTTY_INVALID_DATA;
    cleartty_status status = svg_css_take(&rest,' ',&word,&more); if (status != CLEARTTY_OK) return status;
    tail = word; status = svg_css_take(&tail,'/',&prefix,&slash); if (status != CLEARTTY_OK) return status;
    if (!slash) { *text = rest; *out = word; }
    else { size_t used = prefix.len ? prefix.len : 1u; *out = prefix.len ? prefix : vstr_from_buf(input.data,1u); *text = svg_css_trim(vstr_from_buf(input.data+used,input.len-used)); }
    return CLEARTTY_OK;
}
#endif
