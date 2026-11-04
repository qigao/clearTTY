#ifndef CLEARTTY_SVG_TILE_TYPES_H
#define CLEARTTY_SVG_TILE_TYPES_H
#include <stdbool.h>
#include <stdint.h>
enum { GTY_SVG_TILE_AUTO,GTY_SVG_TILE_LENGTH,GTY_SVG_TILE_PERCENT,GTY_SVG_TILE_MATH };
enum { GTY_SVG_MATH_EXPRESSION_OPS = 128,GTY_SVG_MATH_DOCUMENT_OPS = 32768 };
typedef struct gty_svg_math_op { double value; unsigned kind; } gty_svg_math_op;
/* Document-owned immutable bytecode indices; count0 is a scalar, not bytecode.
 * A view expires at document clear/destruction and is used only by its owner. */
typedef struct gty_svg_math_view { uint16_t first,count; } gty_svg_math_view;
enum { GTY_SVG_TILE_EXPLICIT,GTY_SVG_TILE_CONTAIN,GTY_SVG_TILE_COVER };
enum { GTY_SVG_TILE_NONE,GTY_SVG_TILE_REPEAT,GTY_SVG_TILE_SPACE,GTY_SVG_TILE_ROUND };
typedef struct gty_svg_tile_length { double value; unsigned unit; gty_svg_math_view math; } gty_svg_tile_length;
typedef struct gty_svg_tile_position { double fraction,length; gty_svg_math_view math; bool end; } gty_svg_tile_position;
typedef struct gty_svg_tile_size { gty_svg_tile_length axis[2]; unsigned sizing; } gty_svg_tile_size;
typedef struct gty_svg_tile_style {
    gty_svg_tile_length size[2];
    gty_svg_tile_position position[2];
    unsigned sizing,repeat[2];
} gty_svg_tile_style;
/* Computed declarations borrow immutable document pool slices. Keep excess
 * items for independent inheritance; cycle only when selecting a used layer. */
enum { GTY_SVG_LAYOUT_POSITION,GTY_SVG_LAYOUT_SIZE,GTY_SVG_LAYOUT_REPEAT,GTY_SVG_LAYOUT_ORIGIN,GTY_SVG_LAYOUT_CLIP,GTY_SVG_LAYOUT_COUNT };
typedef union gty_svg_layout_value { gty_svg_tile_size size; gty_svg_tile_position position[2]; unsigned repeat[2],box; } gty_svg_layout_value;
typedef struct gty_svg_layout_list { const gty_svg_layout_value *values; unsigned count; bool inherit; } gty_svg_layout_list;
#endif
