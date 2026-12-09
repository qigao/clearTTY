#ifndef CLEARTTY_SVG_TILE_TYPES_H
#define CLEARTTY_SVG_TILE_TYPES_H
#include <stdbool.h>
#include <stdint.h>
enum { SVG_TILE_AUTO,SVG_TILE_LENGTH,SVG_TILE_PERCENT,SVG_TILE_MATH };
enum { SVG_MATH_EXPRESSION_OPS = 128,SVG_MATH_DOCUMENT_OPS = 32768 };
typedef struct svg_math_op { double value; unsigned kind; } svg_math_op;
/* Document-owned immutable bytecode indices; count0 is a scalar, not bytecode.
 * A view expires at document clear/destruction and is used only by its owner. */
typedef struct svg_math_view { uint16_t first,count; } svg_math_view;
enum { SVG_TILE_EXPLICIT,SVG_TILE_CONTAIN,SVG_TILE_COVER };
enum { SVG_TILE_NONE,SVG_TILE_REPEAT,SVG_TILE_SPACE,SVG_TILE_ROUND };
typedef struct svg_tile_length { double value; unsigned unit; svg_math_view math; } svg_tile_length;
typedef struct svg_tile_position { double fraction,length; svg_math_view math; bool end; } svg_tile_position;
typedef struct svg_tile_size { svg_tile_length axis[2]; unsigned sizing; } svg_tile_size;
typedef struct svg_tile_style {
    svg_tile_length size[2];
    svg_tile_position position[2];
    unsigned sizing,repeat[2];
} svg_tile_style;
/* Computed declarations borrow immutable document pool slices. Keep excess
 * items for independent inheritance; cycle only when selecting a used layer. */
enum { SVG_LAYOUT_POSITION,SVG_LAYOUT_SIZE,SVG_LAYOUT_REPEAT,SVG_LAYOUT_ORIGIN,SVG_LAYOUT_CLIP,SVG_LAYOUT_COUNT };
typedef union svg_layout_value { svg_tile_size size; svg_tile_position position[2]; unsigned repeat[2],box; } svg_layout_value;
typedef struct svg_layout_list { const svg_layout_value *values; unsigned count; bool inherit; } svg_layout_list;
#endif
