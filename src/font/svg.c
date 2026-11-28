#include "svg_private.h"
#include <core/fmt.h>
#include <zlib.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* Expat/zlib allocate scalar/pointer structures, with no over-aligned types. */
typedef union svg_allocation { struct { size_t bytes; gty_svg_memory *owner; } h; long double alignment; void *pointer; } svg_allocation;
static _Thread_local gty_svg_memory *svg_memory;
gty_svg_memory *gty_svg_memory_enter(gty_svg_memory *owner) { gty_svg_memory *old = svg_memory; svg_memory = owner; return old; }
static void *parser_allocate(gty_svg_memory *o,size_t bytes) {
    if (o->failure != GTY_OK) return NULL;
    if (bytes > GTY_SVG_PARSER_BYTES-sizeof(svg_allocation) || bytes+sizeof(svg_allocation) > GTY_SVG_PARSER_BYTES-o->bytes) { o->failure = GTY_CAPACITY_EXCEEDED; return NULL; }
    size_t charged = sizeof(svg_allocation)+bytes,extent = 0u; void *storage = NULL;
    gty_status status = gty_array_allocate(o->allocator,1u,charged,&storage,&extent);
    if (status != GTY_OK) { o->failure = status; return NULL; }
    svg_allocation *p = storage;
    p->h.bytes = charged; p->h.owner = o; o->bytes += charged; return p+1;
}
void *gty_svg_alloc(size_t bytes) { return parser_allocate(svg_memory,bytes); }
void gty_svg_free(void *pointer) { if (pointer) { svg_allocation *p = (svg_allocation *)pointer-1; gty_svg_memory *o = p->h.owner; size_t bytes = p->h.bytes; o->bytes -= bytes; o->allocator.deallocate(o->allocator.context,p,bytes); } }
void *gty_svg_realloc(void *pointer,size_t bytes) {
    if (!pointer) return gty_svg_alloc(bytes);
    if (!bytes) { gty_svg_free(pointer); return NULL; }
    svg_allocation *p = (svg_allocation *)pointer-1; gty_svg_memory *o = p->h.owner; size_t old = p->h.bytes;
    void *candidate = parser_allocate(o,bytes); if (!candidate) return NULL;
    size_t previous = old-sizeof(svg_allocation);
    memcpy(candidate,pointer,previous < bytes ? previous : bytes);
    gty_svg_free(pointer); return candidate;
}
static voidpf zalloc_svg(voidpf user,uInt count,uInt bytes) {
    gty_svg_memory *owner = user;
    if (bytes && count > SIZE_MAX/bytes) { if (owner->failure == GTY_OK) owner->failure = GTY_CAPACITY_EXCEEDED; return NULL; }
    return parser_allocate(owner,(size_t)count*bytes);
}
static void zfree_svg(voidpf user,voidpf p) { (void)user; gty_svg_free(p); }
static uint32_t u16(const uint8_t *p) { return (uint32_t)p[0]*256u+p[1]; }
static uint32_t u32(const uint8_t *p) { return u16(p)*65536u+u16(p+2u); }
static bool table_declared(hb_face_t *face,hb_tag_t tag) {
    unsigned total = hb_face_get_table_tags(face,0,NULL,NULL);
    for (unsigned i = 0; i < total; i += 16u) {
        hb_tag_t tags[16]; unsigned count = 16u; (void)hb_face_get_table_tags(face,i,&count,tags);
        for (unsigned j = 0; j < count; ++j) if (tags[j] == tag) return true;
    }
    return false;
}
static gty_status palette_load(gty_svg_font *o,hb_face_t *source) {
    const hb_tag_t tag = HB_TAG('C','P','A','L'); hb_blob_t *blob = hb_face_reference_table(source,tag); unsigned size;
    const uint8_t *p = (const uint8_t *)hb_blob_get_data(blob,&size); gty_status status = GTY_INVALID_DATA;
    if (!size) { status = table_declared(source,tag) ? GTY_INVALID_DATA : GTY_OK; goto cleanup; }
    if (size < 12u || u16(p) > 1u) goto cleanup;
    unsigned entries = u16(p+2u),palettes = u16(p+4u),records = u16(p+6u),offset = u32(p+8u);
    unsigned header = 12u+2u*palettes+(u16(p) ? 12u : 0u);
    if (!entries || !palettes || !records || header > size || offset < header || (uint64_t)offset+4u*records > size) goto cleanup;
    for (unsigned i = 0; i < palettes; ++i) if (u16(p+12u+2u*i)+entries > records) goto cleanup;
    if (u16(p)) {
        for (unsigned i = 0; i < 3u; ++i) {
            unsigned array = u32(p+12u+2u*palettes+4u*i),count = i == 2u ? entries : palettes,bytes = i ? 2u : 4u;
            if (!array) continue;
            if (array < header || (uint64_t)array+bytes*count > size) goto cleanup;
            if (!i) for (unsigned j = 0; j < count; ++j) if (u32(p+array+4u*j)&~UINT32_C(3)) goto cleanup;
        }
    }
    FT_Palette_Data data; FT_Color *selected = NULL;
    FT_Error error = FT_Palette_Data_Get(o->face,&data);
    if (error) { status = error == FT_Err_Out_Of_Memory ? GTY_OUT_OF_MEMORY : GTY_INVALID_DATA; goto cleanup; }
    if (data.num_palettes != palettes || data.num_palette_entries != entries) goto cleanup;
    error = FT_Palette_Select(o->face,0,&selected);
    if (error) { status = error == FT_Err_Out_Of_Memory ? GTY_OUT_OF_MEMORY : GTY_INVALID_DATA; goto cleanup; }
    if (!selected) goto cleanup;
    const uint8_t *colors = p+offset+4u*u16(p+12u);
    for (unsigned i = 0; i < entries; ++i) {
        const uint8_t *c = colors+4u*i;
        if (selected[i].blue != c[0] || selected[i].green != c[1] || selected[i].red != c[2] || selected[i].alpha != c[3]) goto cleanup;
    }
    size_t bytes = (size_t)entries*sizeof(*selected);
    if (bytes > GTY_SVG_TEMP_BYTES-o->temp_bytes) { status = GTY_CAPACITY_EXCEEDED; goto cleanup; }
    FT_Color *copy = gty_svg_storage(o,bytes,&status); if (!copy) goto cleanup;
    memcpy(copy,selected,bytes); o->palette = copy; o->palette_entries = entries; o->temp_bytes += bytes; status = GTY_OK;
cleanup:
    hb_blob_destroy(blob); return status;
}
static const uint8_t *record(const gty_svg_font *o,unsigned i) { return o->table+o->list+2u+i*12u; }
gty_status gty_svg_take_work(gty_svg_font *o,uint64_t count) {
    if (count > o->glyph_work || count > o->work_left) return GTY_CAPACITY_EXCEEDED;
    o->glyph_work -= count; o->work_left -= count; return GTY_OK;
}
static int compare(const void *a,const void *b,void *user) {
    (void)user; const vstr *x = a,*y = b; size_t n = x->len < y->len ? x->len : y->len; int c = memcmp(x->data,y->data,n);
    return c ? c : (x->len > y->len)-(x->len < y->len);
}
void gty_svg_document_clear(gty_svg_font *o) {
    if (o->ids_initialized) map_clear(&o->ids);
    for (unsigned i = 0; i < o->node_count; ++i) {
        if (o->nodes[i].image_pixels) {
            size_t bytes = (size_t)o->nodes[i].image_width*o->nodes[i].image_height*4u;
            o->temp_bytes -= bytes;
            gty_svg_storage_release(o,o->nodes[i].image_pixels,bytes);
        }
        tstr_free(o->nodes[i].id); tstr_free(o->nodes[i].reference_name); tstr_free(o->nodes[i].style.clip_name); tstr_free(o->nodes[i].style.fill_name); tstr_free(o->nodes[i].style.stroke_name);
        for (unsigned j = 0; j < 3u; ++j) tstr_free(o->nodes[i].style.marker_names[j]);
    }
    for (unsigned i = 0; i < o->mask_source_count; ++i) {
        gty_svg_mask_source *s = o->mask_sources+i;
        if (s->kind == GTY_SVG_SOURCE_RASTER && s->name) o->temp_bytes -= tstr_len(s->name)+1u;
        if (s->pixels) { size_t bytes = (size_t)s->width*s->height*4u; o->temp_bytes -= bytes; gty_svg_storage_release(o,s->pixels,bytes); }
        tstr_freep(&s->name); *s = (gty_svg_mask_source){0};
    }
    o->mask_source_count = o->mask_value_count = o->mask_layout_count = o->math_count = 0u;
    o->css_linear_count = o->css_stop_count = 0u;
    o->stop_count = o->dash_count = o->vertex_count = 0u;
    memset(o->nodes,0,sizeof(o->nodes)); o->node_count = o->point_count = o->contour_count = o->depth = 0;
    o->cached = false; o->status = GTY_OK; o->memory.failure = GTY_OK;
    o->cached_record = UINT_MAX;
    o->viewport = (gty_svg_viewport){0}; o->viewport.width = o->viewport.height = o->face->units_per_EM; o->viewport.align_x = o->viewport.align_y = .5;
}
void gty_svg_font_destroy(gty_svg_font *o) {
    if (!o) return;
    gty_svg_document_clear(o); if (o->ids_initialized) map_destroy(&o->ids);
    gty_svg_storage_release(o,o->palette,(size_t)o->palette_entries*sizeof(*o->palette));
    hb_blob_destroy(o->blob); stl_allocator allocator = o->memory.allocator;
    allocator.deallocate(allocator.context,o,sizeof(*o));
}
static unsigned find(const gty_svg_font *o,uint32_t glyph) {
    unsigned lo = 0,hi = o ? o->records : 0;
    while (lo < hi) { unsigned m = lo+(hi-lo)/2u; const uint8_t *r = record(o,m); if (glyph < u16(r)) hi = m; else if (glyph > u16(r+2u)) lo = m+1u; else return m; }
    return UINT_MAX;
}
bool gty_svg_font_has(const gty_svg_font *o,uint32_t glyph) { return find(o,glyph) != UINT_MAX; }
gty_status gty_svg_font_create(stl_allocator allocator,hb_face_t *source,FT_Face face,gty_svg_font **out) {
    if (!gty_allocator_valid(allocator) || !source || !face || !out || *out) return GTY_INVALID_ARGUMENT;
    hb_blob_t *blob = hb_face_reference_table(source,HB_TAG('S','V','G',' ')); unsigned size;
    const uint8_t *data = (const uint8_t *)hb_blob_get_data(blob,&size);
    if (!size) {
        bool declared = table_declared(source,HB_TAG('S','V','G',' '));
        hb_blob_destroy(blob); return declared ? GTY_INVALID_DATA : GTY_OK;
    }
    gty_status status = GTY_INVALID_DATA;
    if (size < 12u || u16(data) || u32(data+6u) || !FT_HAS_SVG(face) || !FT_IS_SCALABLE(face) || FT_HAS_SBIX(face)) { hb_blob_destroy(blob); return status; }
    uint32_t list = u32(data+2u);
    if (list < 10u || list > size-2u) { hb_blob_destroy(blob); return status; }
    unsigned count = u16(data+list);
    if (count > GTY_SVG_NODES) { hb_blob_destroy(blob); return GTY_CAPACITY_EXCEEDED; }
    if (!count || (uint64_t)list+2u+count*12u > size) { hb_blob_destroy(blob); return status; }
    void *storage = NULL; size_t extent = 0u;
    status = gty_array_allocate(allocator,1u,sizeof(gty_svg_font),&storage,&extent);
    if (status != GTY_OK) { hb_blob_destroy(blob); return status; }
    gty_svg_font *o = storage; o->memory.allocator = allocator;
    o->blob = blob; o->table = data; o->length = size; o->list = list; o->records = count; o->face = face;
    o->xml_left = GTY_SVG_XML_TOTAL; o->work_left = GTY_SVG_FACE_WORK;
    status = GTY_INVALID_DATA;
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t *r = record(o,i); uint32_t start = u16(r),end = u16(r+2u),offset = u32(r+4u),length = u32(r+8u);
        if (start > end || end >= (uint32_t)face->num_glyphs || (i && start <= u16(record(o,i-1u)+2u)) || offset < 2u+count*12u || !length || (uint64_t)list+offset+length > size) goto cleanup;
        for (unsigned j = 0; j < i; ++j) {
            const uint8_t *p = record(o,j); uint32_t a = u32(p+4u),n = u32(p+8u);
            if ((uint64_t)offset < (uint64_t)a+n && (uint64_t)a < (uint64_t)offset+length && (offset != a || length != n)) goto cleanup;
        }
    }
    stl_status m = map_init_bytes(&o->ids,sizeof(vstr),_Alignof(vstr),sizeof(unsigned),_Alignof(unsigned),GTY_SVG_NODES,compare,NULL);
    if (m != STL_OK) { status = m == STL_OUT_OF_MEMORY ? GTY_OUT_OF_MEMORY : GTY_DEPENDENCY_ERROR; goto cleanup; }
    o->ids_initialized = true; status = palette_load(o,source); if (status != GTY_OK) goto cleanup;
    *out = o; return GTY_OK;
cleanup:
    gty_svg_font_destroy(o); return status;
}
static gty_status document(gty_svg_font *o,const uint8_t *r) {
    uint32_t offset = u32(r+4u),length = u32(r+8u);
    if (o->cached && o->cached_offset == offset && o->cached_length == length) return GTY_OK;
    gty_svg_document_clear(o); vstr text = vstr_from_buf((const char *)o->table+o->list+offset,length); uint8_t *decoded = NULL;
    gty_status status = GTY_OK;
    if (length >= 2u && (uint8_t)text.data[0] == 31u && (uint8_t)text.data[1] == 139u) {
        if (GTY_SVG_XML+1u > GTY_SVG_TEMP_BYTES-o->temp_bytes) return GTY_CAPACITY_EXCEEDED;
        decoded = gty_svg_storage(o,GTY_SVG_XML+1u,&status); if (!decoded) return status;
        o->temp_bytes += GTY_SVG_XML+1u;
        z_stream z = {0}; z.zalloc = zalloc_svg; z.zfree = zfree_svg; z.opaque = &o->memory;
        int code = inflateInit2(&z,15+16);
        if (code == Z_OK) {
            z.next_in = (Bytef *)text.data; z.avail_in = length; z.next_out = (Bytef *)decoded; z.avail_out = GTY_SVG_XML+1u;
            code = inflate(&z,Z_FINISH);
            if (z.total_out > GTY_SVG_XML || (code == Z_BUF_ERROR && z.avail_out == 0u)) status = GTY_CAPACITY_EXCEEDED;
            else if (code != Z_STREAM_END || z.avail_in != 0u) status = o->memory.failure != GTY_OK ? o->memory.failure : GTY_INVALID_DATA;
            text = vstr_from_buf((const char *)decoded,z.total_out);
            int end_status = inflateEnd(&z);
            if (status == GTY_OK && end_status != Z_OK) status = GTY_DEPENDENCY_ERROR;
        } else status = o->memory.failure != GTY_OK ? o->memory.failure : GTY_INVALID_DATA;
    }
    if (status == GTY_OK) {
        if (text.len > GTY_SVG_XML || text.len > o->xml_left) status = GTY_CAPACITY_EXCEEDED;
        else { o->xml_left -= text.len; status = gty_svg_parse_document(o,text); }
    }
    if (decoded) { o->temp_bytes -= GTY_SVG_XML+1u; gty_svg_storage_release(o,decoded,GTY_SVG_XML+1u); }
    if (status == GTY_OK) { o->cached = true; o->cached_offset = offset; o->cached_length = length; }
    return status;
}
gty_status gty_svg_rasterize(gty_svg_font *o,uint32_t glyph,uint32_t max_width,uint32_t max_height,gty_svg_raster *out) {
    unsigned i = find(o,glyph); if (i == UINT_MAX) return GTY_INVALID_DATA;
    const uint8_t *r = record(o,i); gty_status status = document(o,r); if (status != GTY_OK) return status;
    unsigned selected = UINT_MAX;
    /* Check every declared ID even when several records share one document. */
    uint32_t first = o->cached_record == i ? glyph : u16(r),last = o->cached_record == i ? glyph : u16(r+2u);
    for (uint32_t gid = first; gid <= last; ++gid) {
        tstr name = tstr_format("glyph{}",gid); if (!name) return GTY_OUT_OF_MEMORY;
        vstr key = tstr_to_v(name); const unsigned *node = map_get_const(&o->ids,&key); tstr_free(name);
        if (!node || (o->nodes[*node].type != GTY_SVG_SHAPE && o->nodes[*node].type != GTY_SVG_GROUP && o->nodes[*node].type != GTY_SVG_USE && o->nodes[*node].type != GTY_SVG_ROOT && o->nodes[*node].type != GTY_SVG_VIEWPORT && o->nodes[*node].type != GTY_SVG_SYMBOL && o->nodes[*node].type != GTY_SVG_IMAGE)) return GTY_INVALID_DATA;
        if (gid == glyph) selected = *node;
    }
    o->cached_record = i;
    return gty_svg_render_document(o,selected,max_width,max_height,out);
}
void gty_svg_raster_destroy(gty_svg_raster *raster) {
    if (!raster) return;
    if (raster->pixels) raster->allocator.deallocate(raster->allocator.context,raster->pixels,raster->pixel_bytes);
    *raster = (gty_svg_raster){0};
}
