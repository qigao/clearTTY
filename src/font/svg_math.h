#ifndef CLEARTTY_SVG_MATH_H
#define CLEARTTY_SVG_MATH_H
#include "svg_private.h"
/* Internal finite typed arithmetic, comparisons, abs/sign, hypot and stepped
 * round/mod/rem (nearest/up/down/to-zero; optional number step1). Clamp bounds
 * may be omitted; pow/sqrt/log/exp admit numeric arguments (log's base is optional).
 * pi/e and typed sin/cos/tan/asin/acos/atan/atan2 are admitted. Inner expressions
 * retain exponents of Length/Angle/Percentage; Number has no dimensions.
 * Products add exponents and quotients subtract them; the root must match the
 * property, even for zero-valued results. No unit cancellation erases runtime
 * division domains or intermediate numeric limits.
 * Length percentages use the supplied reference; pure percentages inside angle
 * expressions retain their own type without a guessed reference. Length compilation charges
 * face work and atomically publishes a document-owned immutable bytecode slice;
 * literal values retain no slice. Unsupported syntax/types/zero division return
 * INVALID_DATA; numeric/depth/storage/work limits return CAPACITY_EXCEEDED.
 * Evaluation consumes the slice synchronously with the property's percentage
 * reference and charges both glyph/face work. All outputs commit only on success. */
bool gty_svg_math_function(vstr text);
gty_status gty_svg_math_length(gty_svg_font *owner,vstr text,gty_svg_tile_length *out);
/* SVG Number/Length roots with length-hinted percentages. Known math folds to
 * a scalar within1e7; unknown math publishes the same bounded immutable document
 * view as mask math. Literal percentages retain their fraction representation.
 * Consumers resolve with their actual reference, check the used property's
 * range and propagate failures. Output/pool publish atomically on success. */
gty_status gty_svg_math_used_length(gty_svg_font *owner,vstr text,gty_svg_tile_length *out);
/* CSS geometry: the same folding/views, but Number roots and nonzero unitless
 * lengths are rejected. Literal unitless0 remains valid. */
gty_status gty_svg_math_used_css_length(gty_svg_font *owner,vstr text,gty_svg_tile_length *out);
/* Same admission, preserving computed pure Percentage roots for dash calibration.
 * Percent+view means evaluate to an absolute used distance; percent without a
 * view remains a literal fraction. No other used-length representation changes. */
gty_status gty_svg_math_dash_length(gty_svg_font *owner,vstr text,gty_svg_tile_length *out);
/* Fold SVG Number/Length values with a caller-supplied finite reference whose
 * magnitude is<=1e12. Percentage leaves resolve before typed/domain arithmetic.
 * Charges document parse work only; no retained source/view or glyph work.
 * Result magnitude<=1e7; property sign rules belong to the consumer. Invalid
 * input/domain/type returns INVALID_DATA, numeric/resource limits CAPACITY.
 * Output and document pool commit only on success (the pool is never appended). */
gty_status gty_svg_math_resolved_length(gty_svg_font *owner,vstr text,double reference,double *out);
/* Gradient direction angles: literal0 or an angle; deg/grad/rad/turn and the
 * same bounded typed math. Reduces context-independent units into degrees,
 * retaining no bytecode or text. Inner typed functions may consume length or
 * percentage operands, but root results must be angles (or literal0). Charges
 * face work; output and document pool stay unchanged on failure. */
gty_status gty_svg_math_angle(gty_svg_font *owner,vstr text,double *out);
/* SVG orient mathematical Number/Angle expressions, reduced to radians.
 * Number roots mean degrees; percentages keep their own inner type. Literals
 * and auto keywords belong to the existing SVG parser. No pool/glyph work is
 * consumed. Type/domain/nonexpression errors are INVALID_DATA, limits and actual
 * radians underflow CAPACITY; output and document pool commit only on success. */
gty_status gty_svg_math_orientation(gty_svg_font *owner,vstr text,double *out);
gty_status gty_svg_math_evaluate(gty_svg_font *owner,gty_svg_math_view view,double reference,double *out);
/* Same interpreter/atomic output, charged only to document work for root layout. */
gty_status gty_svg_math_evaluate_parse(gty_svg_font *owner,gty_svg_math_view view,double reference,double *out);
#endif
