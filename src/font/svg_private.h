#ifndef CLEARTTY_SVG_PRIVATE_H
#define CLEARTTY_SVG_PRIVATE_H
#include "svg_internal.h"
#include "../common/allocation_internal.h"
#include <cstl/map.h>
#include <core/tstr.h>
#include <expat.h>
#include FT_COLOR_H
#include "svg_tile_types.h"

enum { SVG_NODES = 1024, SVG_POINTS = 16384, SVG_CONTOURS = 8192,
       SVG_DEPTH = 32, SVG_CLIPS = 16, SVG_ID = 64, SVG_XML = 1024*1024,
       SVG_XML_TOTAL = 64*1024*1024, SVG_PARSER_BYTES = 8*1024*1024,
       SVG_TEMP_BYTES = 64*1024*1024, SVG_GLYPH_WORK = 64*1024*1024,
       SVG_FACE_WORK = 256*1024*1024, SVG_STOPS = 64, SVG_LINEAR_WORK = 32,SVG_RADIAL_WORK = 64,
       SVG_DASHES = 64,SVG_DASH_VALUES = 4096,SVG_VERTICES = SVG_POINTS+SVG_CONTOURS,SVG_CLIP_SHAPES = 64,
       SVG_ARC_SEGMENTS = 16,SVG_PRIMITIVE_POINTS = 1+4*(1+3*SVG_ARC_SEGMENTS),SVG_PRIMITIVE_VERTICES = 10,
       SVG_PRIMITIVE_WORK = (SVG_PRIMITIVE_POINTS+SVG_PRIMITIVE_VERTICES)*64,
       SVG_MASK_LAYERS = 16,SVG_MASK_SOURCES = 4096,SVG_MASK_VALUES = 8192,
       SVG_CSS_GRADIENTS = 4096,SVG_CSS_STOPS = 4096 };
typedef struct svg_matrix { double xx,xy,yx,yy,dx,dy; } svg_matrix;
typedef struct svg_viewport { double width,height,box[4],align_x,align_y; bool has_box,none,slice; } svg_viewport;
typedef struct svg_frame { svg_viewport viewport; double x,y; unsigned percent,specified,autos; svg_math_view math[4]; } svg_frame;
typedef struct svg_numbers { vstr rest; bool comma; cleartty_status status; } svg_numbers;
typedef struct svg_point { double x,y; char tag; bool vertex,continuous; } svg_point;
enum { SVG_MARK_START = 1,SVG_MARK_MID = 2,SVG_MARK_END = 4 };
enum { SVG_VERTEX_IN = 1,SVG_VERTEX_OUT = 2,SVG_VERTEX_IN_RESOLVED = 4,SVG_VERTEX_OUT_RESOLVED = 8,SVG_VERTEX_CLOSED = 16,SVG_SUBPATH_START = 32,SVG_SUBPATH_END = 64 };
typedef struct svg_direction { double x,y; } svg_direction;
typedef struct svg_vertex { double x,y; svg_direction incoming,outgoing; unsigned roles,flags; } svg_vertex;
enum { SVG_ROOT,SVG_GROUP,SVG_DEFS,SVG_SHAPE,SVG_META,SVG_USE,SVG_CLIP,SVG_LINEAR,SVG_STOP,SVG_RADIAL,SVG_MARKER,SVG_VIEWPORT,SVG_SYMBOL,SVG_IMAGE,SVG_MASK_NODE };
enum { SVG_PATH,SVG_RECT,SVG_CIRCLE,SVG_ELLIPSE,SVG_POLYGON,SVG_POLYLINE,SVG_LINE };
enum { SVG_NONE = 1,SVG_FIXED,SVG_CURRENT,SVG_GRADIENT,SVG_CONTEXT_FILL,SVG_CONTEXT_STROKE,SVG_MIXED,SVG_PALETTE };
enum { SVG_VECTOR_STROKE = 1,SVG_VECTOR_SIZE = 2,SVG_VECTOR_ROTATION = 4,SVG_VECTOR_POSITION = 8 };
enum { SVG_JOIN_MITER,SVG_JOIN_ROUND,SVG_JOIN_BEVEL,SVG_JOIN_MITER_CLIP,SVG_JOIN_ARCS };
enum { SVG_GRADIENT_UNITS = 64,SVG_GRADIENT_TRANSFORM = 128,SVG_GRADIENT_SPREAD = 256 };
enum { SVG_FILL = 1,SVG_COLOR = 2,SVG_FILL_OPACITY = 4,SVG_RULE = 8,SVG_OPACITY_INHERIT = 16,
       SVG_CLIP_RULE = 32,SVG_CLIP_INHERIT = 64,SVG_STOP_COLOR_INHERIT = 128,SVG_STOP_OPACITY_INHERIT = 256,
       SVG_STROKE = 512,SVG_STROKE_WIDTH = 1024,SVG_STROKE_OPACITY = 2048,SVG_LINECAP = 4096,SVG_LINEJOIN = 8192,SVG_MITER = 16384,
       SVG_DASH_ARRAY = 32768,SVG_DASH_OFFSET = 65536,SVG_PAINT_ORDER = 131072,SVG_VECTOR_INHERIT = 262144,
       SVG_MARKER_START = 524288,SVG_MARKER_MID = 1048576,SVG_MARKER_END = 2097152,SVG_OVERFLOW_INHERIT = 4194304,SVG_IMAGE_RENDERING = 8388608,SVG_MASK_INHERIT = 16777216,SVG_MASK_TYPE_INHERIT = 33554432,
       SVG_MASK_MODE_INHERIT = 67108864,SVG_MASK_COMPOSITE_INHERIT = 134217728 };
enum { SVG_MASK_MATCH,SVG_MASK_ALPHA,SVG_MASK_LUMINANCE };
enum { SVG_MASK_ADD,SVG_MASK_SUBTRACT,SVG_MASK_INTERSECT,SVG_MASK_EXCLUDE };
enum { SVG_SOURCE_NONE,SVG_SOURCE_LOCAL,SVG_SOURCE_RASTER,SVG_SOURCE_LINEAR };
typedef struct svg_mask_source {
    tstr name; unsigned reference;
    unsigned kind; /* reference is a node or CSS gradient index according to kind. */
    uint8_t *pixels; unsigned width,height; /* Document-owned decoded RGBA. */
} svg_mask_source;
enum { SVG_BOX_CONTENT,SVG_BOX_PADDING,SVG_BOX_BORDER,SVG_BOX_FILL,SVG_BOX_STROKE,SVG_BOX_VIEW,SVG_BOX_NONE };
enum { SVG_OP_FILL,SVG_OP_STROKE,SVG_OP_MARKERS,SVG_ORDER_NORMAL = (SVG_OP_STROKE<<2)|(SVG_OP_MARKERS<<4) };
typedef struct svg_paint { unsigned kind; uint32_t reference; double rgb[3],alpha; } svg_paint;
typedef struct svg_css_stop { svg_paint color; svg_tile_length position; bool specified,hint; } svg_css_stop;
typedef struct svg_css_linear { double angle; int corner_x,corner_y; unsigned first,count; bool repeat; } svg_css_linear;
typedef struct svg_dash { double value; bool percent; svg_math_view math; } svg_dash;
typedef struct svg_cap_directions { double start,end; } svg_cap_directions;
typedef struct svg_dash_span { double start,end; } svg_dash_span;
typedef struct svg_path_view {
    const svg_point *points;
    const unsigned short *contours;
    const bool *closed;
    const svg_cap_directions *caps;
    unsigned point_count,contour_count;
} svg_path_view;
/* Synchronous caller storage; another materialization invalidates its borrows. */
typedef struct svg_primitive_storage {
    svg_point points[SVG_PRIMITIVE_POINTS];
    unsigned short contours[1]; bool closed[1];
    svg_vertex vertices[SVG_PRIMITIVE_VERTICES];
} svg_primitive_storage;
typedef struct svg_geometry {
    svg_path_view path;
    const svg_vertex *vertices; unsigned vertex_count;
    bool paint_empty,fill_empty;
} svg_geometry;
enum { SVG_GEOM_X,SVG_GEOM_Y,SVG_GEOM_WIDTH,SVG_GEOM_HEIGHT,SVG_GEOM_CX,SVG_GEOM_CY,SVG_GEOM_R,SVG_GEOM_RX,SVG_GEOM_RY,SVG_GEOM_COUNT };
typedef struct svg_style {
    svg_tile_length geometry[SVG_GEOM_COUNT];
    unsigned geometry_inherit,geometry_important;
    unsigned mask;
    svg_paint fill,color,stroke;
    double fill_opacity,opacity;
    bool evenodd,clip_evenodd;
    tstr clip_name,fill_name,stroke_name; /* Node owns; computed style copies only borrow. */
    unsigned clip;
    const svg_mask_source *mask_sources; /* Document pool owns; computed styles borrow. */
    unsigned mask_count;
    const uint8_t *mask_modes,*mask_composites;
    unsigned mask_mode_count,mask_composite_count;
    svg_layout_list mask_layout[SVG_LAYOUT_COUNT];
    tstr marker_names[3]; /* Node owns declarations; computed styles only borrow. */
    unsigned markers[3],paint_order;
    svg_paint stop_color;
    double stop_opacity;
    double stroke_width,stroke_opacity,miter;
    svg_math_view stroke_math; /* Nonempty view is the width declaration; document owns. */
    unsigned linecap,linejoin;
    unsigned vector_effect;
    bool stroke_percent,overflow_visible;
    bool image_nearest,mask_alpha;
    const svg_dash *dashes;
    unsigned dash_count;
    svg_dash dash_offset;
} svg_style;
static inline bool svg_stroke_zero(svg_style style) { return !style.stroke_math.count && style.stroke_width == 0.; }
/* Straight sRGB affine color: rgb + foreground*terminal RGB, with separate alpha. */
typedef struct svg_color { double rgb[3],foreground,alpha; } svg_color;
typedef struct svg_stop { double offset; svg_color color; } svg_stop;
typedef struct svg_gradient {
    double vector[6],offset;
    svg_math_view math[6];
    unsigned percent,specified,spread,first,count,mode;
    bool object;
} svg_gradient;
typedef struct svg_marker {
    svg_viewport viewport;
    double ref[2],angle;
    svg_math_view math[4];
    unsigned percent,orient;
    bool stroke_units;
} svg_marker;
typedef struct svg_marker_frame { svg_viewport viewport; double ref[2],units; bool empty; } svg_marker_frame;
typedef struct svg_primitive { double values[6]; svg_math_view math[6]; unsigned kind,specified,percent,autos; bool cached; } svg_primitive;
typedef struct svg_node {
    unsigned type,parent,child,last,next;
    uint32_t point_start,points,contour_start,contours;
    uint32_t vertex_start,vertices;
    svg_matrix matrix;
    svg_style style;
    tstr id,reference_name;
    unsigned reference;
    unsigned clip_child,clip_children;
    bool clip_object,paint_empty,fill_empty;
    bool has_path_length;
    double path_length;
    svg_gradient gradient;
    svg_marker marker;
    svg_frame frame;
    svg_primitive primitive; /* kind0/cached borrow the derived document path. */
    unsigned geometry_style; /* Properties selected from computed style. */
    uint8_t *image_pixels; /* Node-owned straight RGBA; charged until document clear. */
    unsigned image_width,image_height;
    bool mask_object,mask_content_object;
} svg_node;
typedef struct svg_allocator_state { stl_allocator allocator; size_t bytes; cleartty_status failure; } svg_allocator_state;
struct svg_font {
    hb_blob_t *blob;
    const uint8_t *table;
    uint32_t length,list,records;
    FT_Face face; /* Borrowed only while constructing the font. */
    FT_Color *palette; /* Owned palette0 copy; survives document cache replacement. */
    unsigned palette_entries;
    map_t ids;
    bool ids_initialized,cached;
    uint32_t cached_offset,cached_length,cached_record;
    svg_node nodes[SVG_NODES];
    svg_point points[SVG_POINTS];
    unsigned short contours[SVG_CONTOURS];
    bool closed[SVG_CONTOURS];
    svg_vertex vertices[SVG_VERTICES];
    unsigned vertex_count;
    FT_Vector raster_points[SVG_POINTS];
    unsigned char raster_tags[SVG_POINTS];
    unsigned short raster_contours[SVG_CONTOURS];
    unsigned node_count,point_count,contour_count,depth,stack[SVG_DEPTH];
    svg_viewport viewport;
    XML_Parser parser;
    svg_allocator_state memory;
    cleartty_status status;
    size_t temp_bytes;
    uint64_t xml_left,work_left,glyph_work;
    unsigned paint_mode;
    svg_stop stops[SVG_NODES];
    unsigned stop_count;
    svg_dash dashes[SVG_DASH_VALUES];
    unsigned dash_count;
    svg_mask_source mask_sources[SVG_MASK_SOURCES];
    uint8_t mask_values[SVG_MASK_VALUES];
    unsigned mask_source_count,mask_value_count;
    svg_layout_value mask_layout_values[SVG_MASK_VALUES];
    unsigned mask_layout_count;
    svg_math_op math_ops[SVG_MATH_DOCUMENT_OPS];
    unsigned math_count;
    svg_css_linear css_linear[SVG_CSS_GRADIENTS];
    svg_css_stop css_stops[SVG_CSS_STOPS];
    unsigned css_linear_count,css_stop_count;
    svg_point stroke_points[SVG_POINTS];
    svg_point dash_points[SVG_POINTS];
    unsigned short dash_contours[SVG_CONTOURS];
    bool dash_closed[SVG_CONTOURS];
    svg_cap_directions dash_caps[SVG_CONTOURS];
    svg_dash_span dash_spans[SVG_CONTOURS];
    double dash_lengths[SVG_POINTS],dash_close_lengths[SVG_CONTOURS],dash_contour_lengths[SVG_CONTOURS];
};
typedef struct svg_brush {
    unsigned kind,count,spread;
    bool constant,radial;
    svg_color color,average;
    double tx,ty,origin_x,origin_y,length;
    double radial_xx,radial_xy,radial_yx,radial_yy,radial_dx,radial_dy,radial_fr,radial_dr,quadratic;
    bool radial_edge;
    const svg_stop *stops;
    const uint8_t *image_pixels; /* Synchronous borrow of node pixels. */
    unsigned image_width,image_height;
    bool image_nearest;
    svg_matrix image_inverse;
} svg_brush;
svg_style svg_initial_style(void);
bool svg_color_keyword(vstr text,const char *keyword);
cleartty_status svg_parse_color(vstr text,svg_paint *out);
cleartty_status svg_parse_palette_color(const svg_font *owner,vstr text,svg_paint *out);
svg_style svg_merge_style(svg_style parent,svg_style local);
svg_style svg_definition_style(const svg_font *owner,unsigned node);
svg_matrix svg_view_matrix(const svg_font *owner);
svg_matrix svg_viewport_matrix(const svg_viewport *viewport);
/* Frame views borrow immutable document math. Resolve only at the current used
 * viewport; unit_square selects object mask coordinates with reference1.
 * axis0/1 are positions,2/3 are nonnegative sizes. Outputs commit on success. */
cleartty_status svg_frame_length(svg_font *owner,const svg_frame *frame,unsigned axis,bool unit_square,double *out);
cleartty_status svg_frame_position(svg_font *owner,const svg_frame *frame,svg_matrix parent,svg_matrix *out);
cleartty_status svg_position(svg_font *owner,const svg_node *node,svg_style style,svg_matrix parent,svg_matrix *out);
cleartty_status svg_frame_view(svg_font *owner,const svg_node *node,svg_style style,const svg_node *use,const svg_style *use_style,svg_viewport *out,bool *empty);
svg_frame svg_frame_style(const svg_node *node,svg_style style);
typedef struct svg_mask_frame { svg_matrix content,region; svg_viewport viewport; double width,height; bool ignored; } svg_mask_frame;
cleartty_status svg_mask_region(svg_font *owner,unsigned mask,unsigned subject,bool own,svg_matrix parent,svg_style inherited,unsigned *visits,svg_mask_frame *out);
cleartty_status svg_compile_gradients(svg_font *owner);
/* Resolve immutable gradient declarations in the current paint-source viewport.
 * Publishes four linear or six radial doubles only on success; consumes work. */
cleartty_status svg_gradient_coordinates(svg_font *owner,const svg_node *node,double *out);
/* Resolve sizes, then any stroke-width scale, then refs in the marker viewport.
 * Empty layouts skip ref evaluation. Output commits atomically; owner viewport is unchanged. */
cleartty_status svg_marker_layout(svg_font *owner,const svg_marker *marker,svg_style style,svg_marker_frame *out);
cleartty_status svg_prepare_brush(svg_font *owner,unsigned node,svg_paint paint,svg_matrix matrix,svg_style style,const FT_BBox *bounds,unsigned *visits,svg_brush *out);
cleartty_status svg_sample_brush(const svg_brush *brush,double x,double y,svg_color *out);
cleartty_status svg_image_load(svg_font *owner,svg_node *node,vstr uri);
cleartty_status svg_image_frame(svg_font *owner,const svg_node *node,svg_style style,svg_matrix parent,svg_matrix *frame,svg_viewport *viewport);
cleartty_status svg_image_prepare(svg_font *owner,const svg_node *node,svg_matrix matrix,svg_style style,svg_brush *brush,double quad[8],bool *empty);
cleartty_status svg_image_sample(const svg_brush *brush,double x,double y,svg_color *out);

svg_matrix svg_identity(void);
cleartty_status svg_multiply(svg_matrix a,svg_matrix b,svg_matrix *out);
cleartty_status svg_determinant(svg_matrix matrix,double *out);
cleartty_status svg_stroke_width(svg_font *owner,svg_style style,double *out);
/* Uncalibrated used dash distance. A view supersedes the scalar; percentages
 * use the current normalized diagonal. Output commits only on success. */
cleartty_status svg_dash_length(svg_font *owner,svg_dash declaration,double *out);
cleartty_status svg_viewport_diagonal(const svg_font *owner,double *out);
cleartty_status svg_viewport_dimension(const svg_font *owner,bool y,double *out);
bool svg_parse_number(svg_numbers *numbers,double *out);
bool svg_numbers_end(svg_numbers *numbers);
/* Absolute SVG user-unit length/number, including bounded constant mathematics.
 * Preserves SVG bare-number syntax; percentages require a separate used context
 * and fail here, even inside a cancelling expression. Charges document parse work,
 * retains no bytecode and publishes only finite results within the existing1e7
 * geometry bound. Invalid type/domain/syntax returns INVALID_DATA, limits CAPACITY. */
cleartty_status svg_length(svg_font *owner,vstr text,double *out);
cleartty_status svg_transform(vstr text,svg_matrix *out);
cleartty_status svg_path(svg_font *owner,svg_node *node,vstr data);
cleartty_status svg_compile_vertices(svg_font *owner,svg_node *node);
/* Cached paths borrow document storage; dynamic paths borrow storage until its
 * next use (including a failed call). out commits only on success. */
cleartty_status svg_geometry_get(svg_font *owner,const svg_node *node,svg_style style,svg_primitive_storage *storage,svg_geometry *out);
/* values: rect x/y/w/h/rx/ry; circle cx/cy/r; ellipse cx/cy/rx/ry. */
cleartty_status svg_shape(svg_font *owner,svg_node *node,unsigned shape,const double *values,unsigned specified,vstr points);
/* Uses constructor scratch until its next geometry operation; no retained FT object. */
cleartty_status svg_stroke_outline(svg_font *owner,unsigned node,svg_style style,svg_matrix matrix,FT_Outline *out);
/* Source or dash-scratch borrow; valid until the next stroke operation. */
cleartty_status svg_dash_path(svg_font *owner,unsigned node,svg_style style,double pixel_scale,svg_path_view source,svg_path_view *out);
cleartty_status svg_parse_document(svg_font *owner,vstr text);
typedef struct svg_box { double left,top,right,bottom; bool present; } svg_box;
cleartty_status svg_take_work(svg_font *owner,uint64_t count);
/* Reference maps the requested output user coordinates to the device. For an
 * included node transform, inherited is its parent's computed style; otherwise
 * it is this node's computed style and reference already includes its transform. */
cleartty_status svg_geometry_bounds(svg_font *owner,unsigned node,bool include_transform,svg_matrix reference,svg_style inherited,unsigned *visits,svg_box *out);
/* Stroke box includes raw fill plus the undashed stroke, ignoring opacity,
 * clipping and markers. Outputs commit only after complete traversal. */
cleartty_status svg_stroke_bounds(svg_font *owner,unsigned node,bool include_transform,svg_matrix reference,svg_style inherited,unsigned *visits,svg_box *out);
/* Private mask-image geometry-box resolution in the current subject user space.
 * For SVG: origin content/padding/border=>fill; clip content/padding=>fill and
 * border=>stroke. View uses the caller's active viewport; no-clip is clip-only.
 * No-clip commits an absent box; an empty subject also has an absent box, so the
 * caller must retain the selected kind to distinguish the two meanings. */
cleartty_status svg_mask_box(svg_font *owner,unsigned kind,bool clipping,unsigned node,bool include_transform,svg_matrix reference,svg_style inherited,unsigned *visits,svg_box *out);
/* Constructor-local borrow in double y-down DEVICE coordinates before final
 * FT1/64px rounding. Valid until the next stroke operation/document destruction.
 * Success commits *out, including an empty path; failure leaves it unchanged. */
cleartty_status svg_stroke_geometry(svg_font *owner,unsigned node,svg_style style,svg_matrix matrix,svg_path_view *out);
bool svg_vector_coordinates(const svg_node *node,svg_style style);
bool svg_vector_stroke(svg_style style);
cleartty_status svg_vector_host(svg_matrix matrix,svg_matrix local,unsigned effects,svg_matrix *out);
cleartty_status svg_vector_device(svg_font *owner,const svg_node *node,svg_style style,svg_matrix matrix,svg_matrix *out);
cleartty_status svg_inverse(svg_matrix matrix,svg_matrix *out);
void *svg_alloc(size_t bytes);
/* Selected fixed storage only. Callers retain their domain's temp-byte charge.
 * This helper delegates size/error/zeroing to the shared array allocator. */
static inline void *svg_storage(svg_font *owner,size_t bytes,cleartty_status *status) {
    void *storage = NULL; size_t extent = 0u;
    *status = array_allocate(owner->memory.allocator,1u,bytes,&storage,&extent);
    return storage;
}
static inline void svg_storage_release(svg_font *owner,void *storage,size_t bytes) {
    if (storage != NULL) owner->memory.allocator.deallocate(owner->memory.allocator.context,storage,bytes);
}
void *svg_realloc(void *pointer,size_t bytes);
void svg_free(void *pointer);
svg_allocator_state *svg_memory_enter(svg_allocator_state *owner);
void svg_document_clear(svg_font *owner);
cleartty_status svg_render_document(svg_font *owner,unsigned node,uint32_t max_width,uint32_t max_height,svg_raster *out);
#endif
