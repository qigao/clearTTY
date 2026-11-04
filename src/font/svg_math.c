#include "svg_math.h"
#include "svg_css.h"
#include <math.h>
#include <string.h>

enum { MATH_NUMBER = 1,MATH_DIMENSION,MATH_PERCENT,MATH_ADD,MATH_SUBTRACT,MATH_MULTIPLY,MATH_DIVIDE,MATH_MIN,MATH_MAX,MATH_ABS,MATH_SIGN,MATH_HYPOT,MATH_MOD,MATH_REM,MATH_ROUND_NEAREST,MATH_ROUND_UP,MATH_ROUND_DOWN,MATH_ROUND_ZERO,MATH_POW,MATH_LOG_BASE,MATH_SQRT,MATH_LOG,MATH_EXP,MATH_SIN,MATH_COS,MATH_TAN,MATH_SIN_ANGLE,MATH_COS_ANGLE,MATH_TAN_ANGLE,MATH_ASIN,MATH_ACOS,MATH_ATAN,MATH_ATAN2 };
enum { FUNCTION_CALC = 1,FUNCTION_MIN,FUNCTION_MAX,FUNCTION_CLAMP,FUNCTION_ABS,FUNCTION_SIGN,FUNCTION_HYPOT,FUNCTION_ROUND,FUNCTION_MOD,FUNCTION_REM,FUNCTION_POW,FUNCTION_SQRT,FUNCTION_LOG,FUNCTION_EXP,FUNCTION_SIN,FUNCTION_COS,FUNCTION_TAN,FUNCTION_ASIN,FUNCTION_ACOS,FUNCTION_ATAN,FUNCTION_ATAN2,MATH_EVAL_WORK = 8 };
enum { TYPE_NUMBER,TYPE_LENGTH,TYPE_ANGLE,TYPE_PERCENT };
static const double math_pi = 3.14159265358979323846;
typedef struct math_dimension { int length,angle,percent; } math_dimension;
typedef struct math_type { math_dimension type; bool known; double value; } math_type;
typedef struct math_parser { vstr rest; gty_svg_math_op ops[GTY_SVG_MATH_EXPRESSION_OPS]; unsigned count; bool angle,absolute,svg_literal,number,fixed_reference; double reference; } math_parser;
static bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static bool magnitude(double n) { return isfinite(n) && fabs(n) <= 1e12; }
static math_dimension dimension(unsigned primitive) { return (math_dimension){primitive == TYPE_LENGTH,primitive == TYPE_ANGLE,primitive == TYPE_PERCENT}; }
static bool same_dimension(math_dimension a,math_dimension b) { return a.length == b.length && a.angle == b.angle && a.percent == b.percent; }
static bool is_dimension(math_dimension type,unsigned primitive) { return same_dimension(type,dimension(primitive)); }
static math_dimension hinted_dimension(const math_parser *p,math_dimension type) {
    if (!p->angle) { type.length += type.percent; type.percent = 0; } return type;
}
static bool has_dimension(const math_parser *p,math_dimension type,unsigned primitive) { return is_dimension(hinted_dimension(p,type),primitive); }
static bool keyword(vstr s,const char *word) { return gty_svg_color_keyword(s,word); }
static bool spaces(math_parser *p) { size_t before = p->rest.len; while (p->rest.len && gty_svg_css_space(p->rest.data[0])) { ++p->rest.data; --p->rest.len; } return p->rest.len != before; }
static void consume(math_parser *p) { ++p->rest.data; --p->rest.len; }
static unsigned function(vstr text,size_t *length) {
    size_t n = 0; while (n < text.len && (letter(text.data[n]) || (text.data[n] >= '0' && text.data[n] <= '9'))) ++n; if (n == text.len || text.data[n] != '(') return 0u;
    static const char *words[] = {"calc","min","max","clamp","abs","sign","hypot","round","mod","rem","pow","sqrt","log","exp","sin","cos","tan","asin","acos","atan","atan2"}; for (unsigned i = 0; i < sizeof(words)/sizeof(*words); ++i) if (keyword(vstr_from_buf(text.data,n),words[i])) { *length = n+1u; return i+1u; } return 0u;
}
bool gty_svg_math_function(vstr text) { size_t length; return function(text,&length) != 0u; }
static gty_status emit(math_parser *p,unsigned kind,double value) {
    if (p->count == GTY_SVG_MATH_EXPRESSION_OPS) return GTY_CAPACITY_EXCEEDED;
    p->ops[p->count++] = (gty_svg_math_op){value,kind}; return GTY_OK;
}
static gty_status stepped(unsigned kind,double a,double b,double *out) {
    if (b == 0.) return GTY_INVALID_DATA;
    /* fmod avoids forming an overflowing quotient or subtracting large nearly
     * equal multiples. A mod result must stay strictly inside the step interval. */
    double remainder = fmod(a,b),result;
    if (kind == MATH_MOD) {
        result = remainder == 0. ? copysign(0.,b) : signbit(remainder) != signbit(b) ? remainder+b : remainder;
        if (result == b) return GTY_CAPACITY_EXCEEDED;
    } else if (kind == MATH_REM) result = remainder;
    else if (remainder == 0.) result = a;
    else {
        double step = fabs(b),lower,upper,distance;
        if (a < 0.) { upper = a-remainder; lower = upper-step; distance = step-fabs(remainder); }
        else { lower = a-remainder; upper = lower+step; distance = remainder; }
        if (lower == 0.) lower = 0.; if (upper == 0.) upper = -0.;
        result = kind == MATH_ROUND_UP ? upper : kind == MATH_ROUND_DOWN ? lower : kind == MATH_ROUND_ZERO ? a < 0. ? upper : lower : distance < step-distance ? lower : upper;
    }
    if (!magnitude(result)) return GTY_CAPACITY_EXCEEDED; *out = result; return GTY_OK;
}
static gty_status arithmetic(unsigned kind,double a,double b,double *out) {
    double result;
    if (kind == MATH_ADD) result = a+b;
    else if (kind == MATH_SUBTRACT) result = a-b;
    else if (kind == MATH_MULTIPLY) result = a*b;
    else if (kind == MATH_DIVIDE) { if (b == 0.) return GTY_INVALID_DATA; result = a/b; }
    else if (kind >= MATH_MOD && kind <= MATH_ROUND_ZERO) return stepped(kind,a,b,out);
    else if (kind == MATH_POW) {
        if ((a < 0. && trunc(b) != b) || (a == 0. && b < 0.)) return GTY_INVALID_DATA;
        result = pow(a,b); if (result == 0. && a != 0.) return GTY_CAPACITY_EXCEEDED;
    } else if (kind == MATH_LOG_BASE) {
        if (a <= 0. || b <= 0. || b == 1.) return GTY_INVALID_DATA;
        result = log(a)/log(b); if (result == 0. && a != 1.) return GTY_CAPACITY_EXCEEDED;
    } else if (kind == MATH_ATAN2) {
        if (a == 0.) result = copysign(signbit(b) ? 180. : 0.,a);
        else if (b == 0.) result = copysign(90.,a);
        else { result = atan2(a,b)*(180./math_pi); if (result == -180.) result = 180.; if (result == 0.) return GTY_CAPACITY_EXCEEDED; }
    }
    else if (kind == MATH_HYPOT) { result = hypot(a,b); if (result == 0. && (a != 0. || b != 0.)) return GTY_CAPACITY_EXCEEDED; }
    else if (a == 0. && b == 0.) result = copysign(0.,kind == MATH_MIN ? signbit(a) || signbit(b) ? -1. : 1. : signbit(a) && signbit(b) ? -1. : 1.);
    else result = kind == MATH_MIN ? fmin(a,b) : fmax(a,b);
    if (!magnitude(result) || (result == 0. && (kind == MATH_MULTIPLY ? a != 0. && b != 0. : kind == MATH_DIVIDE && a != 0.))) return GTY_CAPACITY_EXCEEDED;
    *out = result; return GTY_OK;
}
static gty_status combine(math_parser *p,unsigned kind,math_type a,math_type b,math_type *out) {
    math_dimension type;
    /* At most128 emitted operations bound the primitive leaves and powers;
     * even the next rejected operation cannot approach int overflow. */
    if (kind == MATH_MULTIPLY) type = (math_dimension){a.type.length+b.type.length,a.type.angle+b.type.angle,a.type.percent+b.type.percent};
    else if (kind == MATH_DIVIDE) {
        if (b.known && b.value == 0.) return GTY_INVALID_DATA;
        type = (math_dimension){a.type.length-b.type.length,a.type.angle-b.type.angle,a.type.percent-b.type.percent};
    }
    else if (kind == MATH_POW || kind == MATH_LOG_BASE) {
        if (!has_dimension(p,a.type,TYPE_NUMBER) || !has_dimension(p,b.type,TYPE_NUMBER) || (kind == MATH_LOG_BASE && ((a.known && a.value <= 0.) || (b.known && (b.value <= 0. || b.value == 1.))))) return GTY_INVALID_DATA;
        type = dimension(TYPE_NUMBER);
    } else {
        if (!same_dimension(hinted_dimension(p,a.type),hinted_dimension(p,b.type)) || (kind >= MATH_MOD && kind <= MATH_ROUND_ZERO && b.known && b.value == 0.)) return GTY_INVALID_DATA;
        type = kind == MATH_ATAN2 ? dimension(TYPE_ANGLE) : same_dimension(a.type,b.type) ? a.type : hinted_dimension(p,a.type);
    }
    math_type result = {type,a.known && b.known,0.};
    if (result.known) { gty_status status = arithmetic(kind,a.value,b.value,&result.value); if (status != GTY_OK) return status; }
    gty_status status = emit(p,kind,0.); if (status == GTY_OK) *out = result; return status;
}
static gty_status scalar(math_parser *p,math_type *out) {
    if (!p->svg_literal && p->rest.len && letter(p->rest.data[0])) {
        size_t n = 0u; while (n < p->rest.len && letter(p->rest.data[n])) ++n; vstr word = vstr_from_buf(p->rest.data,n); double constant;
        if (keyword(word,"pi")) constant = math_pi; else if (keyword(word,"e")) constant = 2.71828182845904523536; else return GTY_INVALID_DATA;
        p->rest.data += n; p->rest.len -= n; gty_status status = emit(p,MATH_NUMBER,constant); if (status == GTY_OK) *out = (math_type){dimension(TYPE_NUMBER),true,constant}; return status;
    }
    double value; vstr rest; gty_status status;
    if (p->svg_literal) {
        gty_svg_numbers number = {p->rest,false,GTY_OK}; if (!gty_svg_number(&number,&value)) return number.status == GTY_OK ? GTY_INVALID_DATA : number.status;
        rest = number.rest;
    } else { status = gty_svg_css_number(p->rest,&value,&rest); if (status != GTY_OK) return status; }
    if (value == 0.) value = 0.; /* CSS literal -0 is unsigned; computed -0 is retained inside math. */
    unsigned kind = MATH_NUMBER,type = TYPE_NUMBER; size_t unit_length = 0u; double factor = 1.;
    if (rest.len && rest.data[0] == '%') { if (p->absolute) return GTY_INVALID_DATA; kind = MATH_PERCENT; type = TYPE_PERCENT; unit_length = 1u; factor = .01; }
    else if (rest.len && letter(rest.data[0])) {
        while (unit_length < rest.len && letter(rest.data[unit_length])) ++unit_length;
        static const char *length_units[] = {"px","in","cm","mm","q","pt","pc"},*angle_units[] = {"deg","grad","rad","turn"};
        static const double length_factors[] = {1.,96.,96./2.54,96./25.4,96./101.6,96./72.,16.},angle_factors[] = {1.,.9,180./3.14159265358979323846,360.};
        for (unsigned i = 0; i < 7u; ++i) if (keyword(vstr_from_buf(rest.data,unit_length),length_units[i])) { factor = length_factors[i]; type = TYPE_LENGTH; break; }
        if (type == TYPE_NUMBER) for (unsigned i = 0; i < 4u; ++i) if (keyword(vstr_from_buf(rest.data,unit_length),angle_units[i])) { factor = angle_factors[i]; type = TYPE_ANGLE; break; }
        if (type == TYPE_NUMBER) return GTY_INVALID_DATA; kind = MATH_DIMENSION;
    }
    double converted = kind == MATH_PERCENT ? value/100. : value*factor; if (!magnitude(converted) || (value != 0. && converted == 0.)) return GTY_CAPACITY_EXCEEDED;
    double known = converted;
    if (kind == MATH_PERCENT && p->fixed_reference) { known *= p->reference; if (!magnitude(known) || (converted != 0. && p->reference != 0. && known == 0.)) return GTY_CAPACITY_EXCEEDED; }
    p->rest = vstr_from_buf(rest.data+unit_length,rest.len-unit_length); status = emit(p,kind,converted);
    if (status == GTY_OK) *out = (math_type){dimension(type),kind != MATH_PERCENT || p->angle || p->fixed_reference || converted == 0.,known}; return status;
}
static gty_status sum(math_parser *p,unsigned depth,math_type *out);
static bool none(math_parser *p) {
    if (p->rest.len < 4u || !keyword(vstr_from_buf(p->rest.data,4u),"none")) return false;
    if (p->rest.len > 4u && (letter(p->rest.data[4]) || (p->rest.data[4] >= '0' && p->rest.data[4] <= '9') || p->rest.data[4] == '-' || p->rest.data[4] == '_')) return false;
    p->rest.data += 4u; p->rest.len -= 4u; return true;
}
static gty_status delimiter(math_parser *p,char expected) { (void)spaces(p); if (!p->rest.len || p->rest.data[0] != expected) return GTY_INVALID_DATA; consume(p); if (expected != ')') (void)spaces(p); return GTY_OK; }
static gty_status angle_trig(unsigned kind,double value,double *out) {
    double degrees = fmod(value,360.),result;
    if (kind == MATH_SIN_ANGLE) {
        if (degrees == 0.) result = value == 0. ? value : 0.; else if (degrees == 180. || degrees == -180.) result = 0.;
        else if (degrees == 90. || degrees == -270.) result = 1.; else if (degrees == -90. || degrees == 270.) result = -1.;
        else { double radians = degrees*(math_pi/180.); if (radians == 0.) return GTY_CAPACITY_EXCEEDED; result = sin(radians); if (result == 0.) return GTY_CAPACITY_EXCEEDED; }
    } else if (kind == MATH_COS_ANGLE) {
        if (degrees == 0.) result = 1.; else if (fabs(degrees) == 90. || fabs(degrees) == 270.) result = 0.;
        else if (fabs(degrees) == 180.) result = -1.; else result = cos(degrees*(math_pi/180.));
    } else {
        degrees = fmod(degrees,180.); if (fabs(degrees) == 90.) return GTY_INVALID_DATA;
        if (degrees == 0.) result = value == 0. ? value : 0.; else { double radians = degrees*(math_pi/180.); if (radians == 0.) return GTY_CAPACITY_EXCEEDED; result = tan(radians); if (result == 0.) return GTY_CAPACITY_EXCEEDED; }
    }
    if (!magnitude(result)) return GTY_CAPACITY_EXCEEDED; *out = result; return GTY_OK;
}
static gty_status unary(unsigned kind,double value,double *out) {
    double result;
    if (kind == MATH_ABS) result = fabs(value);
    else if (kind == MATH_SIGN) result = value == 0. ? value : value < 0. ? -1. : 1.;
    else if (kind == MATH_SQRT) { if (value < 0.) return GTY_INVALID_DATA; result = sqrt(value); if (result == 0. && value != 0.) return GTY_CAPACITY_EXCEEDED; }
    else if (kind == MATH_LOG) { if (value <= 0.) return GTY_INVALID_DATA; result = log(value); if (result == 0. && value != 1.) return GTY_CAPACITY_EXCEEDED; }
    else if (kind == MATH_EXP) { result = exp(value); if (result == 0.) return GTY_CAPACITY_EXCEEDED; }
    else if (kind >= MATH_SIN_ANGLE && kind <= MATH_TAN_ANGLE) return angle_trig(kind,value,out);
    else if (kind >= MATH_SIN && kind <= MATH_TAN) { result = kind == MATH_SIN ? sin(value) : kind == MATH_COS ? cos(value) : tan(value); if (kind != MATH_COS && result == 0. && value != 0.) return GTY_CAPACITY_EXCEEDED; }
    else if (kind == MATH_ASIN) { if (fabs(value) > 1.) return GTY_INVALID_DATA; result = fabs(value) == 1. ? value*90. : asin(value)*(180./math_pi); }
    else if (kind == MATH_ACOS) { if (fabs(value) > 1.) return GTY_INVALID_DATA; result = value == 1. ? 0. : value == -1. ? 180. : value == 0. ? 90. : acos(value)*(180./math_pi); }
    else result = atan(value)*(180./math_pi);
    if (!magnitude(result)) return GTY_CAPACITY_EXCEEDED; *out = result; return GTY_OK;
}
static unsigned round_strategy(math_parser *p) {
    size_t n = 0u; while (n < p->rest.len && (letter(p->rest.data[n]) || p->rest.data[n] == '-')) ++n;
    static const char *words[] = {"nearest","up","down","to-zero"}; for (unsigned i = 0u; i < sizeof(words)/sizeof(*words); ++i) if (keyword(vstr_from_buf(p->rest.data,n),words[i])) { p->rest.data += n; p->rest.len -= n; return MATH_ROUND_NEAREST+i; } return 0u;
}
static gty_status call(math_parser *p,unsigned kind,unsigned depth,math_type *out) {
    (void)spaces(p); math_type a = {0},b,c; gty_status status;
    if (kind == FUNCTION_ROUND || kind == FUNCTION_MOD || kind == FUNCTION_REM) {
        unsigned opcode = kind == FUNCTION_ROUND ? round_strategy(p) : kind == FUNCTION_MOD ? MATH_MOD : MATH_REM;
        if (kind == FUNCTION_ROUND) { if (opcode) { status = delimiter(p,','); if (status != GTY_OK) return status; } else opcode = MATH_ROUND_NEAREST; }
        status = sum(p,depth,&a); if (status != GTY_OK) return status;
        if (p->rest.len && p->rest.data[0] == ',') { consume(p); status = sum(p,depth,&b); if (status != GTY_OK) return status; }
        else { if (kind != FUNCTION_ROUND || !has_dimension(p,a.type,TYPE_NUMBER)) return GTY_INVALID_DATA; b = (math_type){dimension(TYPE_NUMBER),true,1.}; status = emit(p,MATH_NUMBER,1.); if (status != GTY_OK) return status; }
        status = delimiter(p,')'); if (status != GTY_OK) return status; return combine(p,opcode,a,b,out);
    }
    if (kind == FUNCTION_CLAMP) {
        bool lower = !none(p); if (lower) { status = sum(p,depth,&a); if (status != GTY_OK) return status; }
        status = delimiter(p,','); if (status != GTY_OK) return status;
        status = sum(p,depth,&b); if (status != GTY_OK) return status;
        status = delimiter(p,','); if (status != GTY_OK) return status;
        bool upper = !none(p); if (upper) { status = sum(p,depth,&c); if (status != GTY_OK) return status; status = combine(p,MATH_MIN,b,c,&b); if (status != GTY_OK) return status; }
        if (lower) { status = combine(p,MATH_MAX,a,b,&b); if (status != GTY_OK) return status; }
        status = delimiter(p,')'); if (status == GTY_OK) *out = b; return status;
    }
    status = sum(p,depth,&a); if (status != GTY_OK) return status;
    if (kind == FUNCTION_POW || kind == FUNCTION_ATAN2 || (kind == FUNCTION_LOG && p->rest.len && p->rest.data[0] == ',')) {
        status = delimiter(p,','); if (status != GTY_OK) return status; status = sum(p,depth,&b); if (status != GTY_OK) return status;
        status = delimiter(p,')'); if (status != GTY_OK) return status; return combine(p,kind == FUNCTION_POW ? MATH_POW : kind == FUNCTION_ATAN2 ? MATH_ATAN2 : MATH_LOG_BASE,a,b,out);
    }
    if (kind == FUNCTION_HYPOT) { if (a.known) a.value = fabs(a.value); status = emit(p,MATH_ABS,0.); if (status != GTY_OK) return status; }
    if (kind == FUNCTION_ABS || kind == FUNCTION_SIGN || kind == FUNCTION_SQRT || kind == FUNCTION_LOG || kind == FUNCTION_EXP || (kind >= FUNCTION_SIN && kind <= FUNCTION_ATAN)) {
        status = delimiter(p,')'); if (status != GTY_OK) return status;
        unsigned opcode = kind == FUNCTION_ABS ? MATH_ABS : kind == FUNCTION_SIGN ? MATH_SIGN : kind == FUNCTION_SQRT ? MATH_SQRT : kind == FUNCTION_LOG ? MATH_LOG : MATH_EXP; math_dimension type = a.type;
        if (kind >= FUNCTION_SIN && kind <= FUNCTION_TAN) {
            if (!has_dimension(p,a.type,TYPE_NUMBER) && !has_dimension(p,a.type,TYPE_ANGLE)) return GTY_INVALID_DATA;
            opcode = (has_dimension(p,a.type,TYPE_ANGLE) ? MATH_SIN_ANGLE : MATH_SIN)+(kind-FUNCTION_SIN); type = dimension(TYPE_NUMBER);
        } else if (kind >= FUNCTION_ASIN && kind <= FUNCTION_ATAN) { if (!has_dimension(p,a.type,TYPE_NUMBER)) return GTY_INVALID_DATA; opcode = MATH_ASIN+(kind-FUNCTION_ASIN); type = dimension(TYPE_ANGLE); }
        else if (kind == FUNCTION_SIGN) type = dimension(TYPE_NUMBER);
        else if (kind != FUNCTION_ABS) { if (!has_dimension(p,a.type,TYPE_NUMBER)) return GTY_INVALID_DATA; type = dimension(TYPE_NUMBER); }
        if (a.known) { status = unary(opcode,a.value,&a.value); if (status != GTY_OK) return status; } a.type = type;
        status = emit(p,opcode,0.); if (status == GTY_OK) *out = a; return status;
    }
    while (p->rest.len && p->rest.data[0] == ',') {
        if (kind == FUNCTION_CALC) return GTY_INVALID_DATA; consume(p); (void)spaces(p); status = sum(p,depth,&b); if (status != GTY_OK) return status;
        status = combine(p,kind == FUNCTION_MIN ? MATH_MIN : kind == FUNCTION_HYPOT ? MATH_HYPOT : MATH_MAX,a,b,&a); if (status != GTY_OK) return status;
    }
    status = delimiter(p,')'); if (status == GTY_OK) *out = a; return status;
}
static gty_status atom(math_parser *p,unsigned depth,math_type *out) {
    (void)spaces(p); if (!p->rest.len) return GTY_INVALID_DATA; size_t length; unsigned kind = function(p->rest,&length);
    if (p->rest.data[0] == '(' || kind) {
        if (depth == GTY_SVG_DEPTH) return GTY_CAPACITY_EXCEEDED;
        if (kind) { p->rest.data += length; p->rest.len -= length; return call(p,kind,depth+1u,out); }
        consume(p); gty_status status = sum(p,depth+1u,out); if (status != GTY_OK) return status; return delimiter(p,')');
    }
    return scalar(p,out);
}
static gty_status product(math_parser *p,unsigned depth,math_type *out) {
    math_type a,b; gty_status status = atom(p,depth,&a); if (status != GTY_OK) return status;
    for (;;) {
        vstr before = p->rest; (void)spaces(p); if (!p->rest.len || (p->rest.data[0] != '*' && p->rest.data[0] != '/')) { p->rest = before; *out = a; return GTY_OK; }
        unsigned kind = p->rest.data[0] == '*' ? MATH_MULTIPLY : MATH_DIVIDE; consume(p); status = atom(p,depth,&b); if (status != GTY_OK) return status;
        status = combine(p,kind,a,b,&a); if (status != GTY_OK) return status;
    }
}
static gty_status sum(math_parser *p,unsigned depth,math_type *out) {
    math_type a,b; gty_status status = product(p,depth,&a); if (status != GTY_OK) return status;
    for (;;) {
        bool separated = spaces(p); if (!p->rest.len || (p->rest.data[0] != '+' && p->rest.data[0] != '-')) { *out = a; return GTY_OK; }
        unsigned kind = p->rest.data[0] == '+' ? MATH_ADD : MATH_SUBTRACT; consume(p); if (!separated || !spaces(p)) return GTY_INVALID_DATA;
        status = product(p,depth,&b); if (status != GTY_OK) return status; status = combine(p,kind,a,b,&a); if (status != GTY_OK) return status;
    }
}
static gty_status compile(gty_svg_font *o,vstr text,math_parser *parser,math_type *type,bool *expression) {
    if (text.len > GTY_SVG_XML) return GTY_CAPACITY_EXCEEDED; if (text.len > o->work_left) return GTY_CAPACITY_EXCEEDED; o->work_left -= text.len;
    parser->rest = gty_svg_css_trim(text); *expression = gty_svg_math_function(parser->rest);
    parser->svg_literal = (parser->absolute || parser->number) && !*expression;
    gty_status status = *expression ? atom(parser,0u,type) : scalar(parser,type); if (status != GTY_OK) return status; (void)spaces(parser); if (parser->rest.len) return GTY_INVALID_DATA;
    unsigned required = parser->angle ? TYPE_ANGLE : TYPE_LENGTH;
    if (!has_dimension(parser,type->type,required) && !((parser->absolute || parser->number) && has_dimension(parser,type->type,TYPE_NUMBER)) && (*expression || !has_dimension(parser,type->type,TYPE_NUMBER) || type->value != 0.)) return GTY_INVALID_DATA; return GTY_OK;
}
gty_status gty_svg_length(gty_svg_font *o,vstr text,double *out) {
    math_parser parser = {.absolute = true}; math_type type; bool expression;
    gty_status status = compile(o,text,&parser,&type,&expression); if (status != GTY_OK) return status;
    if (fabs(type.value) > 1e7) return GTY_CAPACITY_EXCEEDED;
    *out = type.value == 0. ? 0. : type.value; return GTY_OK;
}
gty_status gty_svg_math_resolved_length(gty_svg_font *o,vstr text,double reference,double *out) {
    if (!magnitude(reference)) return GTY_INVALID_DATA;
    math_parser parser = {.number = true,.fixed_reference = true,.reference = reference}; math_type type; bool expression;
    gty_status status = compile(o,text,&parser,&type,&expression); if (status != GTY_OK) return status;
    if (fabs(type.value) > 1e7) return GTY_CAPACITY_EXCEEDED; *out = type.value == 0. ? 0. : type.value; return GTY_OK;
}
gty_status gty_svg_math_angle(gty_svg_font *o,vstr text,double *out) {
    math_parser parser = {.angle = true}; math_type type; bool expression;
    gty_status status = compile(o,text,&parser,&type,&expression); if (status == GTY_OK) *out = type.value == 0. ? 0. : type.value; return status;
}
gty_status gty_svg_math_orientation(gty_svg_font *o,vstr text,double *out) {
    math_parser parser = {.angle = true,.number = true}; math_type type; bool expression;
    gty_status status = compile(o,text,&parser,&type,&expression); if (status != GTY_OK) return status;
    if (!expression) return GTY_INVALID_DATA;
    double degrees = remainder(type.value,360.),radians = degrees*(math_pi/180.);
    if (degrees != 0. && radians == 0.) return GTY_CAPACITY_EXCEEDED;
    *out = radians == 0. ? 0. : radians; return GTY_OK;
}
static gty_status retain_length(gty_svg_font *o,const math_parser *parser,gty_svg_tile_length *out) {
    if (parser->count > GTY_SVG_MATH_DOCUMENT_OPS-o->math_count) return GTY_CAPACITY_EXCEEDED;
    gty_svg_tile_length result = {.unit = GTY_SVG_TILE_MATH,.math = {(uint16_t)o->math_count,(uint16_t)parser->count}};
    memcpy(o->math_ops+o->math_count,parser->ops,parser->count*sizeof(*parser->ops)); o->math_count += parser->count; *out = result; return GTY_OK;
}
static gty_status used_length(gty_svg_font *o,vstr text,bool preserve_percent,bool svg_number,gty_svg_tile_length *out) {
    math_parser parser = {.number = svg_number}; math_type type; bool expression; gty_status status = compile(o,text,&parser,&type,&expression); if (status != GTY_OK) return status;
    if (expression && !type.known) {
        gty_svg_tile_length result; status = retain_length(o,&parser,&result); if (status != GTY_OK) return status;
        if (preserve_percent && is_dimension(type.type,TYPE_PERCENT)) result.unit = GTY_SVG_TILE_PERCENT;
        *out = result; return GTY_OK;
    }
    gty_svg_tile_length result = {.value = type.value,.unit = !expression && parser.ops[0].kind == MATH_PERCENT ? GTY_SVG_TILE_PERCENT : GTY_SVG_TILE_LENGTH};
    if (preserve_percent && is_dimension(type.type,TYPE_PERCENT)) result.unit = GTY_SVG_TILE_PERCENT;
    if (fabs(result.value) > 1e7) return GTY_CAPACITY_EXCEEDED; *out = result; return GTY_OK;
}
gty_status gty_svg_math_used_length(gty_svg_font *o,vstr text,gty_svg_tile_length *out) { return used_length(o,text,false,true,out); }
gty_status gty_svg_math_dash_length(gty_svg_font *o,vstr text,gty_svg_tile_length *out) { return used_length(o,text,true,true,out); }
gty_status gty_svg_math_length(gty_svg_font *o,vstr text,gty_svg_tile_length *out) {
    math_parser parser = {0}; math_type type; bool expression; gty_status status = compile(o,text,&parser,&type,&expression); if (status != GTY_OK) return status;
    gty_svg_tile_length result = {0};
    if (!expression) { result.value = parser.ops[0].value; result.unit = parser.ops[0].kind == MATH_PERCENT ? GTY_SVG_TILE_PERCENT : GTY_SVG_TILE_LENGTH; }
    else return retain_length(o,&parser,out);
    *out = result; return GTY_OK;
}
static gty_status evaluate(gty_svg_font *o,gty_svg_math_view view,double reference,bool glyph,double *out) {
    if (!magnitude(reference) || !view.count || view.count > GTY_SVG_MATH_EXPRESSION_OPS || (unsigned)view.first+view.count > o->math_count) return GTY_INVALID_DATA;
    uint64_t charge = (uint64_t)view.count*MATH_EVAL_WORK; gty_status status;
    if (glyph) { status = gty_svg_take_work(o,charge); if (status != GTY_OK) return status; }
    else { if (charge > o->work_left) return GTY_CAPACITY_EXCEEDED; o->work_left -= charge; }
    double values[GTY_SVG_MATH_EXPRESSION_OPS]; unsigned count = 0u;
    for (unsigned i = 0; i < view.count; ++i) {
        gty_svg_math_op op = o->math_ops[view.first+i];
        if (op.kind <= MATH_PERCENT) { double value = op.value; if (op.kind == MATH_PERCENT) { value *= reference; if (!magnitude(value) || (op.value != 0. && reference != 0. && value == 0.)) return GTY_CAPACITY_EXCEEDED; } values[count++] = value; }
        else if (op.kind == MATH_ABS || op.kind == MATH_SIGN || (op.kind >= MATH_SQRT && op.kind <= MATH_ATAN)) { status = unary(op.kind,values[count-1u],values+count-1u); if (status != GTY_OK) return status; }
        else { double b = values[--count]; status = arithmetic(op.kind,values[count-1u],b,values+count-1u); if (status != GTY_OK) return status; }
    }
    *out = values[0] == 0. ? 0. : values[0]; return GTY_OK;
}

gty_status gty_svg_math_evaluate(gty_svg_font *o,gty_svg_math_view view,double reference,double *out) { return evaluate(o,view,reference,true,out); }
gty_status gty_svg_math_evaluate_parse(gty_svg_font *o,gty_svg_math_view view,double reference,double *out) { return evaluate(o,view,reference,false,out); }

gty_status gty_svg_math_used_css_length(gty_svg_font *o,vstr text,gty_svg_tile_length *out) { return used_length(o,text,false,false,out); }
