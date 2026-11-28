#ifndef CLEARTTY_SVG_PRIVATE_H
#define CLEARTTY_SVG_PRIVATE_H
#include "svg_internal.h"
#include "../common/allocation_internal.h"
#include <cstl/map.h>
#include <core/tstr.h>
#include <expat.h>
#include FT_COLOR_H
#include "svg_tile_types.h"

enum { GTY_SVG_NODES = 1024, GTY_SVG_POINTS = 16384, GTY_SVG_CONTOURS = 8192,
       GTY_SVG_DEPTH = 32, GTY_SVG_CLIPS = 16, GTY_SVG_ID = 64, GTY_SVG_XML = 1024*1024,
       GTY_SVG_XML_TOTAL = 64*1024*1024, GTY_SVG_PARSER_BYTES = 8*1024*1024,
       GTY_SVG_TEMP_BYTES = 64*1024*1024, GTY_SVG_GLYPH_WORK = 64*1024*1024,
       GTY_SVG_FACE_WORK = 256*1024*1024, GTY_SVG_STOPS = 64, GTY_SVG_LINEAR_WORK = 32,GTY_SVG_RADIAL_WORK = 64,
       GTY_SVG_DASHES = 64,GTY_SVG_DASH_VALUES = 4096,GTY_SVG_VERTICES = GTY_SVG_POINTS+GTY_SVG_CONTOURS,GTY_SVG_CLIP_SHAPES = 64,
       GTY_SVG_ARC_SEGMENTS = 16,GTY_SVG_PRIMITIVE_POINTS = 1+4*(1+3*GTY_SVG_ARC_SEGMENTS),GTY_SVG_PRIMITIVE_VERTICES = 10,
       GTY_SVG_PRIMITIVE_WORK = (GTY_SVG_PRIMITIVE_POINTS+GTY_SVG_PRIMITIVE_VERTICES)*64,
       GTY_SVG_MASK_LAYERS = 16,GTY_SVG_MASK_SOURCES = 4096,GTY_SVG_MASK_VALUES = 8192,
       GTY_SVG_CSS_GRADIENTS = 4096,GTY_SVG_CSS_STOPS = 4096 };
typedef struct gty_svg_matrix { double xx,xy,yx,yy,dx,dy; } gty_svg_matrix;
typedef struct gty_svg_viewport { double width,height,box[4],align_x,align_y; bool has_box,none,slice; } gty_svg_viewport;
typedef struct gty_svg_frame { gty_svg_viewport viewport; double x,y; unsigned percent,specified,autos; gty_svg_math_view math[4]; } gty_svg_frame;
typedef struct gty_svg_numbers { vstr rest; bool comma; gty_status status; } gty_svg_numbers;
typedef struct gty_svg_point { double x,y; char tag; bool vertex,continuous; } gty_svg_point;
enum { GTY_SVG_MARK_START = 1,GTY_SVG_MARK_MID = 2,GTY_SVG_MARK_END = 4 };
enum { GTY_SVG_VERTEX_IN = 1,GTY_SVG_VERTEX_OUT = 2,GTY_SVG_VERTEX_IN_RESOLVED = 4,GTY_SVG_VERTEX_OUT_RESOLVED = 8,GTY_SVG_VERTEX_CLOSED = 16,GTY_SVG_SUBPATH_START = 32,GTY_SVG_SUBPATH_END = 64 };
typedef struct gty_svg_direction { double x,y; } gty_svg_direction;
typedef struct gty_svg_vertex { double x,y; gty_svg_direction incoming,outgoing; unsigned roles,flags; } gty_svg_vertex;
enum { GTY_SVG_ROOT,GTY_SVG_GROUP,GTY_SVG_DEFS,GTY_SVG_SHAPE,GTY_SVG_META,GTY_SVG_USE,GTY_SVG_CLIP,GTY_SVG_LINEAR,GTY_SVG_STOP,GTY_SVG_RADIAL,GTY_SVG_MARKER,GTY_SVG_VIEWPORT,GTY_SVG_SYMBOL,GTY_SVG_IMAGE,GTY_SVG_MASK };
enum { GTY_SVG_PATH,GTY_SVG_RECT,GTY_SVG_CIRCLE,GTY_SVG_ELLIPSE,GTY_SVG_POLYGON,GTY_SVG_POLYLINE,GTY_SVG_LINE };
enum { GTY_SVG_NONE = 1,GTY_SVG_FIXED,GTY_SVG_CURRENT,GTY_SVG_GRADIENT,GTY_SVG_CONTEXT_FILL,GTY_SVG_CONTEXT_STROKE,GTY_SVG_MIXED,GTY_SVG_PALETTE };
enum { GTY_SVG_VECTOR_STROKE = 1,GTY_SVG_VECTOR_SIZE = 2,GTY_SVG_VECTOR_ROTATION = 4,GTY_SVG_VECTOR_POSITION = 8 };
enum { GTY_SVG_JOIN_MITER,GTY_SVG_JOIN_ROUND,GTY_SVG_JOIN_BEVEL,GTY_SVG_JOIN_MITER_CLIP,GTY_SVG_JOIN_ARCS };
enum { GTY_SVG_GRADIENT_UNITS = 64,GTY_SVG_GRADIENT_TRANSFORM = 128,GTY_SVG_GRADIENT_SPREAD = 256 };
enum { GTY_SVG_FILL = 1,GTY_SVG_COLOR = 2,GTY_SVG_FILL_OPACITY = 4,GTY_SVG_RULE = 8,GTY_SVG_OPACITY_INHERIT = 16,
       GTY_SVG_CLIP_RULE = 32,GTY_SVG_CLIP_INHERIT = 64,GTY_SVG_STOP_COLOR_INHERIT = 128,GTY_SVG_STOP_OPACITY_INHERIT = 256,
       GTY_SVG_STROKE = 512,GTY_SVG_STROKE_WIDTH = 1024,GTY_SVG_STROKE_OPACITY = 2048,GTY_SVG_LINECAP = 4096,GTY_SVG_LINEJOIN = 8192,GTY_SVG_MITER = 16384,
       GTY_SVG_DASH_ARRAY = 32768,GTY_SVG_DASH_OFFSET = 65536,GTY_SVG_PAINT_ORDER = 131072,GTY_SVG_VECTOR_INHERIT = 262144,
       GTY_SVG_MARKER_START = 524288,GTY_SVG_MARKER_MID = 1048576,GTY_SVG_MARKER_END = 2097152,GTY_SVG_OVERFLOW_INHERIT = 4194304,GTY_SVG_IMAGE_RENDERING = 8388608,GTY_SVG_MASK_INHERIT = 16777216,GTY_SVG_MASK_TYPE_INHERIT = 33554432,
       GTY_SVG_MASK_MODE_INHERIT = 67108864,GTY_SVG_MASK_COMPOSITE_INHERIT = 134217728 };
enum { GTY_SVG_MASK_MATCH,GTY_SVG_MASK_ALPHA,GTY_SVG_MASK_LUMINANCE };
enum { GTY_SVG_MASK_ADD,GTY_SVG_MASK_SUBTRACT,GTY_SVG_MASK_INTERSECT,GTY_SVG_MASK_EXCLUDE };
enum { GTY_SVG_SOURCE_NONE,GTY_SVG_SOURCE_LOCAL,GTY_SVG_SOURCE_RASTER,GTY_SVG_SOURCE_LINEAR };
typedef struct gty_svg_mask_source {
    tstr name; unsigned reference;
    unsigned kind; /* reference is a node or CSS gradient index according to kind. */
    uint8_t *pixels; unsigned width,height; /* Document-owned decoded RGBA. */
} gty_svg_mask_source;
enum { GTY_SVG_BOX_CONTENT,GTY_SVG_BOX_PADDING,GTY_SVG_BOX_BORDER,GTY_SVG_BOX_FILL,GTY_SVG_BOX_STROKE,GTY_SVG_BOX_VIEW,GTY_SVG_BOX_NONE };
enum { GTY_SVG_OP_FILL,GTY_SVG_OP_STROKE,GTY_SVG_OP_MARKERS,GTY_SVG_ORDER_NORMAL = (GTY_SVG_OP_STROKE<<2)|(GTY_SVG_OP_MARKERS<<4) };
typedef struct gty_svg_paint { unsigned kind; uint32_t reference; double rgb[3],alpha; } gty_svg_paint;
typedef struct gty_svg_css_stop { gty_svg_paint color; gty_svg_tile_length position; bool specified,hint; } gty_svg_css_stop;
typedef struct gty_svg_css_linear { double angle; int corner_x,corner_y; unsigned first,count; bool repeat; } gty_svg_css_linear;
typedef struct gty_svg_dash { double value; bool percent; gty_svg_math_view math; } gty_svg_dash;
typedef struct gty_svg_cap_directions { double start,end; } gty_svg_cap_directions;
typedef struct gty_svg_dash_span { double start,end; } gty_svg_dash_span;
typedef struct gty_svg_path_view {
    const gty_svg_point *points;
    const unsigned short *contours;
    const bool *closed;
    const gty_svg_cap_directions *caps;
    unsigned point_count,contour_count;
} gty_svg_path_view;
/* Synchronous caller storage; another materialization invalidates its borrows. */
typedef struct gty_svg_primitive_storage {
    gty_svg_point points[GTY_SVG_PRIMITIVE_POINTS];
    unsigned short contours[1]; bool closed[1];
    gty_svg_vertex vertices[GTY_SVG_PRIMITIVE_VERTICES];
} gty_svg_primitive_storage;
typedef struct gty_svg_geometry {
    gty_svg_path_view path;
    const gty_svg_vertex *vertices; unsigned vertex_count;
    bool paint_empty,fill_empty;
} gty_svg_geometry;
enum { GTY_SVG_GEOM_X,GTY_SVG_GEOM_Y,GTY_SVG_GEOM_WIDTH,GTY_SVG_GEOM_HEIGHT,GTY_SVG_GEOM_CX,GTY_SVG_GEOM_CY,GTY_SVG_GEOM_R,GTY_SVG_GEOM_RX,GTY_SVG_GEOM_RY,GTY_SVG_GEOM_COUNT };
typedef struct gty_svg_style {
    gty_svg_tile_length geometry[GTY_SVG_GEOM_COUNT];
    unsigned geometry_inherit,geometry_important;
    unsigned mask;
    gty_svg_paint fill,color,stroke;
    double fill_opacity,opacity;
    bool evenodd,clip_evenodd;
    tstr clip_name,fill_name,stroke_name; /* Node owns; computed style copies only borrow. */
    unsigned clip;
    const gty_svg_mask_source *mask_sources; /* Document pool owns; computed styles borrow. */
    unsigned mask_count;
    const uint8_t *mask_modes,*mask_composites;
    unsigned mask_mode_count,mask_composite_count;
    gty_svg_layout_list mask_layout[GTY_SVG_LAYOUT_COUNT];
    tstr marker_names[3]; /* Node owns declarations; computed styles only borrow. */
    unsigned markers[3],paint_order;
    gty_svg_paint stop_color;
    double stop_opacity;
    double stroke_width,stroke_opacity,miter;
    gty_svg_math_view stroke_math; /* Nonempty view is the width declaration; document owns. */
    unsigned linecap,linejoin;
    unsigned vector_effect;
    bool stroke_percent,overflow_visible;
    bool image_nearest,mask_alpha;
    const gty_svg_dash *dashes;
    unsigned dash_count;
    gty_svg_dash dash_offset;
} gty_svg_style;
static inline bool gty_svg_stroke_zero(gty_svg_style style) { return !style.stroke_math.count && style.stroke_width == 0.; }
/* Straight sRGB affine color: rgb + foreground*terminal RGB, with separate alpha. */
typedef struct gty_svg_color { double rgb[3],foreground,alpha; } gty_svg_color;
typedef struct gty_svg_stop { double offset; gty_svg_color color; } gty_svg_stop;
typedef struct gty_svg_gradient {
    double vector[6],offset;
    gty_svg_math_view math[6];
    unsigned percent,specified,spread,first,count,mode;
    bool object;
} gty_svg_gradient;
typedef struct gty_svg_marker {
    gty_svg_viewport viewport;
    double ref[2],angle;
    gty_svg_math_view math[4];
    unsigned percent,orient;
    bool stroke_units;
} gty_svg_marker;
typedef struct gty_svg_marker_frame { gty_svg_viewport viewport; double ref[2],units; bool empty; } gty_svg_marker_frame;
typedef struct gty_svg_primitive { double values[6]; gty_svg_math_view math[6]; unsigned kind,specified,percent,autos; bool cached; } gty_svg_primitive;
typedef struct gty_svg_node {
    unsigned type,parent,child,last,next;
    uint32_t point_start,points,contour_start,contours;
    uint32_t vertex_start,vertices;
    gty_svg_matrix matrix;
    gty_svg_style style;
    tstr id,reference_name;
    unsigned reference;
    unsigned clip_child,clip_children;
    bool clip_object,paint_empty,fill_empty;
    bool has_path_length;
    double path_length;
    gty_svg_gradient gradient;
    gty_svg_marker marker;
    gty_svg_frame frame;
    gty_svg_primitive primitive; /* kind0/cached borrow the derived document path. */
    unsigned geometry_style; /* Properties selected from computed style. */
    uint8_t *image_pixels; /* Node-owned straight RGBA; charged until document clear. */
    unsigned image_width,image_height;
    bool mask_object,mask_content_object;
} gty_svg_node;
typedef struct gty_svg_memory { stl_allocator allocator; size_t bytes; gty_status failure; } gty_svg_memory;
struct gty_svg_font {
    hb_blob_t *blob;
    const uint8_t *table;
    uint32_t length,list,records;
    FT_Face face; /* Borrowed only while constructing the font. */
    FT_Color *palette; /* Owned palette0 copy; survives document cache replacement. */
    unsigned palette_entries;
    map_t ids;
    bool ids_initialized,cached;
    uint32_t cached_offset,cached_length,cached_record;
    gty_svg_node nodes[GTY_SVG_NODES];
    gty_svg_point points[GTY_SVG_POINTS];
    unsigned short contours[GTY_SVG_CONTOURS];
    bool closed[GTY_SVG_CONTOURS];
    gty_svg_vertex vertices[GTY_SVG_VERTICES];
    unsigned vertex_count;
    FT_Vector raster_points[GTY_SVG_POINTS];
    unsigned char raster_tags[GTY_SVG_POINTS];
    unsigned short raster_contours[GTY_SVG_CONTOURS];
    unsigned node_count,point_count,contour_count,depth,stack[GTY_SVG_DEPTH];
    gty_svg_viewport viewport;
    XML_Parser parser;
    gty_svg_memory memory;
    gty_status status;
    size_t temp_bytes;
    uint64_t xml_left,work_left,glyph_work;
    unsigned paint_mode;
    gty_svg_stop stops[GTY_SVG_NODES];
    unsigned stop_count;
    gty_svg_dash dashes[GTY_SVG_DASH_VALUES];
    unsigned dash_count;
    gty_svg_mask_source mask_sources[GTY_SVG_MASK_SOURCES];
    uint8_t mask_values[GTY_SVG_MASK_VALUES];
    unsigned mask_source_count,mask_value_count;
    gty_svg_layout_value mask_layout_values[GTY_SVG_MASK_VALUES];
    unsigned mask_layout_count;
    gty_svg_math_op math_ops[GTY_SVG_MATH_DOCUMENT_OPS];
    unsigned math_count;
    gty_svg_css_linear css_linear[GTY_SVG_CSS_GRADIENTS];
    gty_svg_css_stop css_stops[GTY_SVG_CSS_STOPS];
    unsigned css_linear_count,css_stop_count;
    gty_svg_point stroke_points[GTY_SVG_POINTS];
    gty_svg_point dash_points[GTY_SVG_POINTS];
    unsigned short dash_contours[GTY_SVG_CONTOURS];
    bool dash_closed[GTY_SVG_CONTOURS];
    gty_svg_cap_directions dash_caps[GTY_SVG_CONTOURS];
    gty_svg_dash_span dash_spans[GTY_SVG_CONTOURS];
    double dash_lengths[GTY_SVG_POINTS],dash_close_lengths[GTY_SVG_CONTOURS],dash_contour_lengths[GTY_SVG_CONTOURS];
};
typedef struct gty_svg_brush {
    unsigned kind,count,spread;
    bool constant,radial;
    gty_svg_color color,average;
    double tx,ty,origin_x,origin_y,length;
    double radial_xx,radial_xy,radial_yx,radial_yy,radial_dx,radial_dy,radial_fr,radial_dr,quadratic;
    bool radial_edge;
    const gty_svg_stop *stops;
    const uint8_t *image_pixels; /* Synchronous borrow of node pixels. */
    unsigned image_width,image_height;
    bool image_nearest;
    gty_svg_matrix image_inverse;
} gty_svg_brush;
gty_svg_style gty_svg_initial_style(void);
bool gty_svg_color_keyword(vstr text,const char *keyword);
gty_status gty_svg_parse_color(vstr text,gty_svg_paint *out);
gty_status gty_svg_parse_palette_color(const gty_svg_font *owner,vstr text,gty_svg_paint *out);
gty_svg_style gty_svg_merge_style(gty_svg_style parent,gty_svg_style local);
gty_svg_style gty_svg_definition_style(const gty_svg_font *owner,unsigned node);
gty_svg_matrix gty_svg_view_matrix(const gty_svg_font *owner);
gty_svg_matrix gty_svg_viewport_matrix(const gty_svg_viewport *viewport);
/* Frame views borrow immutable document math. Resolve only at the current used
 * viewport; unit_square selects object mask coordinates with reference1.
 * axis0/1 are positions,2/3 are nonnegative sizes. Outputs commit on success. */
gty_status gty_svg_frame_length(gty_svg_font *owner,const gty_svg_frame *frame,unsigned axis,bool unit_square,double *out);
gty_status gty_svg_frame_position(gty_svg_font *owner,const gty_svg_frame *frame,gty_svg_matrix parent,gty_svg_matrix *out);
gty_status gty_svg_position(gty_svg_font *owner,const gty_svg_node *node,gty_svg_style style,gty_svg_matrix parent,gty_svg_matrix *out);
gty_status gty_svg_frame_view(gty_svg_font *owner,const gty_svg_node *node,gty_svg_style style,const gty_svg_node *use,const gty_svg_style *use_style,gty_svg_viewport *out,bool *empty);
gty_svg_frame gty_svg_frame_style(const gty_svg_node *node,gty_svg_style style);
typedef struct gty_svg_mask_frame { gty_svg_matrix content,region; gty_svg_viewport viewport; double width,height; bool ignored; } gty_svg_mask_frame;
gty_status gty_svg_mask_region(gty_svg_font *owner,unsigned mask,unsigned subject,bool own,gty_svg_matrix parent,gty_svg_style inherited,unsigned *visits,gty_svg_mask_frame *out);
gty_status gty_svg_compile_gradients(gty_svg_font *owner);
/* Resolve immutable gradient declarations in the current paint-source viewport.
 * Publishes four linear or six radial doubles only on success; consumes work. */
gty_status gty_svg_gradient_coordinates(gty_svg_font *owner,const gty_svg_node *node,double *out);
/* Resolve sizes, then any stroke-width scale, then refs in the marker viewport.
 * Empty layouts skip ref evaluation. Output commits atomically; owner viewport is unchanged. */
gty_status gty_svg_marker_layout(gty_svg_font *owner,const gty_svg_marker *marker,gty_svg_style style,gty_svg_marker_frame *out);
gty_status gty_svg_prepare_brush(gty_svg_font *owner,unsigned node,gty_svg_paint paint,gty_svg_matrix matrix,gty_svg_style style,const FT_BBox *bounds,unsigned *visits,gty_svg_brush *out);
gty_status gty_svg_sample_brush(const gty_svg_brush *brush,double x,double y,gty_svg_color *out);
gty_status gty_svg_image_load(gty_svg_font *owner,gty_svg_node *node,vstr uri);
gty_status gty_svg_image_frame(gty_svg_font *owner,const gty_svg_node *node,gty_svg_style style,gty_svg_matrix parent,gty_svg_matrix *frame,gty_svg_viewport *viewport);
gty_status gty_svg_image_prepare(gty_svg_font *owner,const gty_svg_node *node,gty_svg_matrix matrix,gty_svg_style style,gty_svg_brush *brush,double quad[8],bool *empty);
gty_status gty_svg_image_sample(const gty_svg_brush *brush,double x,double y,gty_svg_color *out);

gty_svg_matrix gty_svg_identity(void);
gty_status gty_svg_multiply(gty_svg_matrix a,gty_svg_matrix b,gty_svg_matrix *out);
gty_status gty_svg_determinant(gty_svg_matrix matrix,double *out);
gty_status gty_svg_stroke_width(gty_svg_font *owner,gty_svg_style style,double *out);
/* Uncalibrated used dash distance. A view supersedes the scalar; percentages
 * use the current normalized diagonal. Output commits only on success. */
gty_status gty_svg_dash_length(gty_svg_font *owner,gty_svg_dash declaration,double *out);
gty_status gty_svg_viewport_diagonal(const gty_svg_font *owner,double *out);
gty_status gty_svg_viewport_dimension(const gty_svg_font *owner,bool y,double *out);
bool gty_svg_number(gty_svg_numbers *numbers,double *out);
bool gty_svg_numbers_end(gty_svg_numbers *numbers);
/* Absolute SVG user-unit length/number, including bounded constant mathematics.
 * Preserves SVG bare-number syntax; percentages require a separate used context
 * and fail here, even inside a cancelling expression. Charges document parse work,
 * retains no bytecode and publishes only finite results within the existing1e7
 * geometry bound. Invalid type/domain/syntax returns INVALID_DATA, limits CAPACITY. */
gty_status gty_svg_length(gty_svg_font *owner,vstr text,double *out);
gty_status gty_svg_transform(vstr text,gty_svg_matrix *out);
gty_status gty_svg_path(gty_svg_font *owner,gty_svg_node *node,vstr data);
gty_status gty_svg_compile_vertices(gty_svg_font *owner,gty_svg_node *node);
/* Cached paths borrow document storage; dynamic paths borrow storage until its
 * next use (including a failed call). out commits only on success. */
gty_status gty_svg_geometry_get(gty_svg_font *owner,const gty_svg_node *node,gty_svg_style style,gty_svg_primitive_storage *storage,gty_svg_geometry *out);
/* values: rect x/y/w/h/rx/ry; circle cx/cy/r; ellipse cx/cy/rx/ry. */
gty_status gty_svg_shape(gty_svg_font *owner,gty_svg_node *node,unsigned shape,const double *values,unsigned specified,vstr points);
/* Uses constructor scratch until its next geometry operation; no retained FT object. */
gty_status gty_svg_stroke_outline(gty_svg_font *owner,unsigned node,gty_svg_style style,gty_svg_matrix matrix,FT_Outline *out);
/* Source or dash-scratch borrow; valid until the next stroke operation. */
gty_status gty_svg_dash_path(gty_svg_font *owner,unsigned node,gty_svg_style style,double pixel_scale,gty_svg_path_view source,gty_svg_path_view *out);
gty_status gty_svg_parse_document(gty_svg_font *owner,vstr text);
typedef struct gty_svg_box { double left,top,right,bottom; bool present; } gty_svg_box;
gty_status gty_svg_take_work(gty_svg_font *owner,uint64_t count);
/* Reference maps the requested output user coordinates to the device. For an
 * included node transform, inherited is its parent's computed style; otherwise
 * it is this node's computed style and reference already includes its transform. */
gty_status gty_svg_geometry_bounds(gty_svg_font *owner,unsigned node,bool include_transform,gty_svg_matrix reference,gty_svg_style inherited,unsigned *visits,gty_svg_box *out);
/* Stroke box includes raw fill plus the undashed stroke, ignoring opacity,
 * clipping and markers. Outputs commit only after complete traversal. */
gty_status gty_svg_stroke_bounds(gty_svg_font *owner,unsigned node,bool include_transform,gty_svg_matrix reference,gty_svg_style inherited,unsigned *visits,gty_svg_box *out);
/* Private mask-image geometry-box resolution in the current subject user space.
 * For SVG: origin content/padding/border=>fill; clip content/padding=>fill and
 * border=>stroke. View uses the caller's active viewport; no-clip is clip-only.
 * No-clip commits an absent box; an empty subject also has an absent box, so the
 * caller must retain the selected kind to distinguish the two meanings. */
gty_status gty_svg_mask_box(gty_svg_font *owner,unsigned kind,bool clipping,unsigned node,bool include_transform,gty_svg_matrix reference,gty_svg_style inherited,unsigned *visits,gty_svg_box *out);
/* Constructor-local borrow in double y-down DEVICE coordinates before final
 * FT1/64px rounding. Valid until the next stroke operation/document destruction.
 * Success commits *out, including an empty path; failure leaves it unchanged. */
gty_status gty_svg_stroke_geometry(gty_svg_font *owner,unsigned node,gty_svg_style style,gty_svg_matrix matrix,gty_svg_path_view *out);
bool gty_svg_vector_coordinates(const gty_svg_node *node,gty_svg_style style);
bool gty_svg_vector_stroke(gty_svg_style style);
gty_status gty_svg_vector_host(gty_svg_matrix matrix,gty_svg_matrix local,unsigned effects,gty_svg_matrix *out);
gty_status gty_svg_vector_device(gty_svg_font *owner,const gty_svg_node *node,gty_svg_style style,gty_svg_matrix matrix,gty_svg_matrix *out);
gty_status gty_svg_inverse(gty_svg_matrix matrix,gty_svg_matrix *out);
void *gty_svg_alloc(size_t bytes);
/* Selected fixed storage only. Callers retain their domain's temp-byte charge.
 * This helper delegates size/error/zeroing to the shared array allocator. */
static inline void *gty_svg_storage(gty_svg_font *owner,size_t bytes,gty_status *status) {
    void *storage = NULL; size_t extent = 0u;
    *status = gty_array_allocate(owner->memory.allocator,1u,bytes,&storage,&extent);
    return storage;
}
static inline void gty_svg_storage_release(gty_svg_font *owner,void *storage,size_t bytes) {
    if (storage != NULL) owner->memory.allocator.deallocate(owner->memory.allocator.context,storage,bytes);
}
void *gty_svg_realloc(void *pointer,size_t bytes);
void gty_svg_free(void *pointer);
gty_svg_memory *gty_svg_memory_enter(gty_svg_memory *owner);
void gty_svg_document_clear(gty_svg_font *owner);
gty_status gty_svg_render_document(gty_svg_font *owner,unsigned node,uint32_t max_width,uint32_t max_height,gty_svg_raster *out);
#endif
