#include "legacy_internal.h"
#include <cstl/map.h>

typedef struct gty_pcf_table { const uint8_t *p; uint32_t size,format; } gty_pcf_table;
typedef struct gty_pcf_metrics { gty_pcf_table table; uint32_t count,start,stride; } gty_pcf_metrics;
typedef struct gty_pcf_metric { int32_t left,right,advance,ascent,descent; } gty_pcf_metric;
typedef struct gty_pcf_property { bool atom; vstr text; int32_t number; } gty_pcf_property;
gty_status gty_font_pcf_charset(stl_allocator allocator,FT_Face face,gty_font_charset *out) {
    const char *registry = NULL,*encoding = NULL;
    if (FT_Get_BDF_Charset_ID(face,&encoding,&registry) != 0 || !registry || !encoding) return GTY_INVALID_DATA;
    gty_font_charset result = {0}; gty_status status = gty_font_charset_open(allocator,vstr_from_cstr(registry),vstr_from_cstr(encoding),&result); if (status != GTY_OK) return status;
    /* PCF maps always expose raw codes. FreeType's Unicode/NONE annotation
     * depends on metadata spelling (e.g. IRV vs irv); explicit charset and raw
     * table admission, rather than that annotation, define Unicode semantics. */
    if (face->num_charmaps != 1 || !face->charmaps[0] ||
        (face->charmaps[0]->encoding != FT_ENCODING_UNICODE && face->charmaps[0]->encoding != FT_ENCODING_NONE) ||
        FT_Set_Charmap(face,face->charmaps[0]) != 0) { (void)gty_font_charset_close(&result); return GTY_INVALID_DATA; }
    *out = result; return GTY_OK;
}
enum { GTY_PCF_MAX_PROPERTIES = 256, GTY_PCF_MAX_GLYPHS = 65534,
       GTY_PCF_MAX_PIXELS = 256 * 1024 * 1024 };

static uint32_t gty_pcf_u16(const uint8_t *p, bool big) {
    return big ? (uint32_t)p[0]*256u+p[1] : (uint32_t)p[1]*256u+p[0];
}
static uint32_t gty_pcf_u32(const uint8_t *p, bool big) {
    return big ? gty_pcf_u16(p,true)*65536u+gty_pcf_u16(p+2u,true) :
        gty_pcf_u16(p+2u,false)*65536u+gty_pcf_u16(p,false);
}
static int32_t gty_pcf_i32(uint32_t value) { return (int32_t)(value <= INT32_MAX ? (int64_t)value : (int64_t)value-INT64_C(4294967296)); }
static int32_t gty_pcf_i16(uint32_t value) { return value <= INT16_MAX ? (int32_t)value : (int32_t)value-65536; }
static bool gty_pcf_big(gty_pcf_table t) { return (t.format&4u) != 0u; }
static bool gty_pcf_end(gty_pcf_table t, uint64_t end) {
    if (end > t.size || t.size-end > 3u) return false;
    for (uint64_t i = end; i < t.size; ++i) if (t.p[i] != 0u) return false;
    return true;
}
static bool gty_pcf_string(const uint8_t *p, uint32_t length, uint32_t offset, vstr *out) {
    if (offset >= length) return false;
    const uint8_t *end = memchr(p+offset,0,length-offset);
    if (end == NULL || (size_t)(end-p-offset) > 65535u) return false;
    *out = vstr_from_buf((const char *)p+offset,(size_t)(end-p-offset)); return true;
}
static int gty_pcf_property_compare(const void *a, const void *b, void *context) {
    (void)context; vstr left = *(const vstr *)a,right = *(const vstr *)b;
    size_t n = left.len < right.len ? left.len : right.len;
    int compared = memcmp(left.data,right.data,n);
    return compared != 0 ? compared : (left.len > right.len)-(left.len < right.len);
}
static bool gty_pcf_number(const map_t *properties, const char *name, int32_t *out) {
    vstr key = vstr_from_cstr(name); const gty_pcf_property *value = map_get_const(properties,&key);
    if (value == NULL || value->atom) return false;
    *out = value->number; return true;
}
static gty_status gty_pcf_properties(gty_pcf_table t, map_t *properties) {
    if (t.size < 12u || (t.format&~63u) != 0u) return GTY_INVALID_DATA;
    bool big = gty_pcf_big(t); uint32_t count = gty_pcf_u32(t.p+4u,big);
    if (count > GTY_PCF_MAX_PROPERTIES) return GTY_CAPACITY_EXCEEDED;
    uint64_t string_pos = 8u+(uint64_t)count*9u+((4u-count%4u)%4u);
    if (count == 0u || string_pos+4u > t.size) return GTY_INVALID_DATA;
    uint32_t length = gty_pcf_u32(t.p+string_pos,big); const uint8_t *strings = t.p+string_pos+4u;
    if (!gty_pcf_end(t,string_pos+4u+length)) return GTY_INVALID_DATA;
    for (uint32_t i = 0u; i < count; ++i) {
        const uint8_t *p = t.p+8u+i*9u; vstr key; gty_pcf_property value = {0};
        if (p[4] > 1u || !gty_pcf_string(strings,length,gty_pcf_u32(p,big),&key) ||
            key.len == 0u || map_contains(properties,&key)) return GTY_INVALID_DATA;
        value.atom = p[4] != 0u;
        if (value.atom) {
            if (!gty_pcf_string(strings,length,gty_pcf_u32(p+5u,big),&value.text)) return GTY_INVALID_DATA;
        } else value.number = gty_pcf_i32(gty_pcf_u32(p+5u,big));
        stl_status mapped = map_put(properties,&key,&value);
        if (mapped != STL_OK) return mapped == STL_OUT_OF_MEMORY ? GTY_OUT_OF_MEMORY :
            mapped == STL_CAPACITY_EXCEEDED ? GTY_CAPACITY_EXCEEDED : GTY_DEPENDENCY_ERROR;
    }
    static const char *const atoms[] = {"FAMILY_NAME","WEIGHT_NAME","CHARSET_REGISTRY","CHARSET_ENCODING"};
    for (unsigned i = 0u; i < sizeof(atoms)/sizeof(atoms[0]); ++i) {
        vstr key = vstr_from_cstr(atoms[i]); const gty_pcf_property *value = map_get_const(properties,&key);
        if (value == NULL || !value->atom || value->text.len == 0u) return GTY_INVALID_DATA;
    }
    return GTY_OK;
}
static gty_status gty_pcf_metrics_init(gty_pcf_table t, gty_pcf_metrics *out) {
    bool compressed = (t.format&256u) != 0u;
    uint32_t start = compressed ? 6u : 8u,stride = compressed ? 5u : 12u;
    if (t.size < start || (t.format&~319u) != 0u) return GTY_INVALID_DATA;
    uint32_t count = compressed ? gty_pcf_u16(t.p+4u,gty_pcf_big(t)) : gty_pcf_u32(t.p+4u,gty_pcf_big(t));
    if (count > GTY_PCF_MAX_GLYPHS) return GTY_CAPACITY_EXCEEDED;
    if (count == 0u || !gty_pcf_end(t,start+(uint64_t)count*stride)) return GTY_INVALID_DATA;
    *out = (gty_pcf_metrics){t,count,start,stride}; return GTY_OK;
}
static gty_pcf_metric gty_pcf_read_metric(const uint8_t *p, bool big, bool compressed) {
    int32_t fields[5];
    for (unsigned i = 0u; i < 5u; ++i) fields[i] = compressed ? (int32_t)p[i]-128 : gty_pcf_i16(gty_pcf_u16(p+i*2u,big));
    return (gty_pcf_metric){fields[0],fields[1],fields[2],fields[3],fields[4]};
}
static gty_pcf_metric gty_pcf_metric_at(gty_pcf_metrics t, uint32_t index) {
    return gty_pcf_read_metric(t.table.p+t.start+index*t.stride,gty_pcf_big(t.table),t.stride == 5u);
}
static bool gty_pcf_metric_valid(gty_pcf_metric m) {
    return m.left >= -4096 && m.left <= 4096 && m.right >= m.left && m.right <= 4096 &&
        m.advance >= 0 && m.advance <= 4096 && m.ascent >= -4096 && m.ascent <= 4096 &&
        m.descent >= -4096 && m.descent <= 4096 && m.ascent+m.descent >= 0 && m.ascent+m.descent <= 4096;
}
static bool gty_pcf_accelerator(gty_pcf_table t, FT_Face face, int32_t ascent, int32_t descent) {
    uint32_t end = (t.format&256u) != 0u ? 72u : 48u;
    if ((t.format&~319u) != 0u || t.size < end || !gty_pcf_end(t,end)) return false;
    for (unsigned i = 4u; i < 11u; ++i) if (t.p[i] > 1u) return false;
    bool big = gty_pcf_big(t);
    int32_t overlap = gty_pcf_i32(gty_pcf_u32(t.p+20u,big));
    if (gty_pcf_i32(gty_pcf_u32(t.p+12u,big)) != ascent ||
        gty_pcf_i32(gty_pcf_u32(t.p+16u,big)) != descent || overlap < -4096 || overlap > 4096 ||
        face->size->metrics.ascender != ascent*64 || face->size->metrics.descender != -descent*64 ||
        face->size->metrics.height != (ascent+descent)*64) return false;
    for (uint32_t pair = 24u; pair < end; pair += 24u) for (unsigned field = 0u; field < 5u; ++field) {
        int32_t low = gty_pcf_i16(gty_pcf_u16(t.p+pair+field*2u,big));
        int32_t high = gty_pcf_i16(gty_pcf_u16(t.p+pair+12u+field*2u,big));
        if (low < -4096 || high > 4096 || low > high || (field == 2u && low < 0)) return false;
    }
    return true;
}

/* All views are bounded borrows of the constructor's input. FreeType alone
 * decodes/rasterizes; admission rejects its documented repairs before publish. */
gty_status gty_font_admit_pcf(vstr bytes,FT_Face face,gty_font_charset *charset) {
    const uint8_t *p = (const uint8_t *)bytes.data;
    gty_pcf_table tables[9] = {{0}}; uint32_t ranges[9][2],types = 0u;
    if (bytes.len < 8u || memcmp(p,"\1fcp",4u) != 0) return GTY_INVALID_DATA;
    uint32_t table_count = gty_pcf_u32(p+4u,false);
    if (table_count > 9u) return GTY_CAPACITY_EXCEEDED;
    if (table_count < 5u || 8u+(uint64_t)table_count*16u > bytes.len) return GTY_INVALID_DATA;
    for (uint32_t i = 0u; i < table_count; ++i) {
        const uint8_t *entry = p+8u+i*16u;
        uint32_t type = gty_pcf_u32(entry,false),format = gty_pcf_u32(entry+4u,false);
        uint32_t size = gty_pcf_u32(entry+8u,false),offset = gty_pcf_u32(entry+12u,false);
        if (type == 0u || type > 256u || (type&(type-1u)) != 0u || (types&type) != 0u ||
            offset%4u != 0u || offset < 8u+table_count*16u || size < 4u ||
            offset > bytes.len || size > bytes.len-offset || gty_pcf_u32(p+offset,false) != format) return GTY_INVALID_DATA;
        for (uint32_t j = 0u; j < i; ++j)
            if ((uint64_t)offset+size > ranges[j][0] && (uint64_t)ranges[j][0]+ranges[j][1] > offset) return GTY_INVALID_DATA;
        ranges[i][0] = offset; ranges[i][1] = size; types |= type;
        unsigned slot = 0u; for (uint32_t t = type; t > 1u; t >>= 1u) ++slot;
        tables[slot] = (gty_pcf_table){p+offset,size,format};
    }
    if ((types&45u) != 45u || (types&258u) == 0u) return GTY_INVALID_DATA;
    gty_pcf_metrics metrics = {0},ink = {0};
    gty_status status = gty_pcf_metrics_init(tables[2],&metrics); if (status != GTY_OK) return status;
    if (face->num_glyphs != (FT_Long)metrics.count+1) return GTY_INVALID_DATA;
    if (tables[4].p != NULL) {
        status = gty_pcf_metrics_init(tables[4],&ink); if (status != GTY_OK) return status;
        if (ink.count != metrics.count) return GTY_INVALID_DATA;
    }
    map_t properties = {0};
    stl_status mapped = map_init_bytes(&properties,sizeof(vstr),_Alignof(vstr),sizeof(gty_pcf_property),
        _Alignof(gty_pcf_property),GTY_PCF_MAX_PROPERTIES,gty_pcf_property_compare,NULL);
    if (mapped != STL_OK) return mapped == STL_OUT_OF_MEMORY ? GTY_OUT_OF_MEMORY : GTY_DEPENDENCY_ERROR;
    status = gty_pcf_properties(tables[0],&properties); if (status != GTY_OK) goto cleanup;
    status = GTY_INVALID_DATA;
    vstr registry_key = vstr_from_cstr("CHARSET_REGISTRY"),encoding_key = vstr_from_cstr("CHARSET_ENCODING");
    const gty_pcf_property *registry = map_get_const(&properties,&registry_key),*identity = map_get_const(&properties,&encoding_key);
    if (!gty_font_charset_matches(charset,registry->text,identity->text)) goto cleanup;
    int32_t ascent,descent,pixel,point,res_x,res_y;
    if (!gty_pcf_number(&properties,"FONT_ASCENT",&ascent) || !gty_pcf_number(&properties,"FONT_DESCENT",&descent) ||
        !gty_pcf_number(&properties,"PIXEL_SIZE",&pixel) || !gty_pcf_number(&properties,"POINT_SIZE",&point) ||
        !gty_pcf_number(&properties,"RESOLUTION_X",&res_x) || !gty_pcf_number(&properties,"RESOLUTION_Y",&res_y) ||
        ascent < 0 || ascent > 4096 || descent < 0 || descent > 4096 || ascent+descent <= 0 || ascent+descent > 4096 ||
        pixel != face->size->metrics.y_ppem || point <= 0 || point > 40960 || res_x <= 0 || res_x > 4096 || res_y <= 0 || res_y > 4096 ||
        pixel != ((int64_t)point*res_y+360)/720) goto cleanup;
    if ((tables[1].p != NULL && !gty_pcf_accelerator(tables[1],face,ascent,descent)) ||
        (tables[8].p != NULL && !gty_pcf_accelerator(tables[8],face,ascent,descent))) goto cleanup;
    gty_pcf_table bitmap = tables[3],encoding = tables[5];
    bool big = gty_pcf_big(bitmap),bit_big = (bitmap.format&8u) != 0u;
    uint32_t pad = 1u<<(bitmap.format&3u),unit = 1u<<((bitmap.format>>4u)&3u);
    uint64_t data_start = 8u+(uint64_t)metrics.count*4u+16u;
    if ((bitmap.format&~63u) != 0u || bitmap.size < data_start || gty_pcf_u32(bitmap.p+4u,big) != metrics.count ||
        (big != bit_big && unit == 8u)) goto cleanup;
    uint32_t data_size = gty_pcf_u32(bitmap.p+8u+metrics.count*4u+(bitmap.format&3u)*4u,big);
    if (!gty_pcf_end(bitmap,data_start+data_size)) goto cleanup;
    uint64_t totals[4] = {0},work = 0u;
    for (uint32_t i = 0u; i < metrics.count; ++i) {
        gty_pcf_metric m = gty_pcf_metric_at(metrics,i);
        if (!gty_pcf_metric_valid(m)) goto cleanup;
        uint32_t width = (uint32_t)(m.right-m.left),height = (uint32_t)(m.ascent+m.descent),pitch = ((width+7u)/8u+pad-1u)/pad*pad;
        work += (uint64_t)width*height;
        if (work > GTY_PCF_MAX_PIXELS) { status = GTY_CAPACITY_EXCEEDED; goto cleanup; }
        uint32_t offset = gty_pcf_u32(bitmap.p+8u+i*4u,big);
        uint64_t length = (uint64_t)pitch*height;
        if (offset%pad != 0u || offset > data_size || length > data_size-offset ||
            (big != bit_big && length%unit != 0u)) goto cleanup;
        for (unsigned padding = 0u; padding < 4u; ++padding) {
            uint32_t align = 1u<<padding; totals[padding] += ((width+7u)/8u+align-1u)/align*align*(uint64_t)height;
        }
        if (ink.table.p != NULL) {
            gty_pcf_metric k = gty_pcf_metric_at(ink,i);
            if (!gty_pcf_metric_valid(k) || k.advance != m.advance ||
                (k.right > k.left && k.ascent+k.descent > 0 &&
                 (k.left < m.left || k.right > m.right || k.ascent > m.ascent || k.descent > m.descent))) goto cleanup;
        }
        FT_Error error = FT_Load_Glyph(face,i+1u,FT_LOAD_SBITS_ONLY);
        if (error != 0) { status = error == FT_Err_Out_Of_Memory ? GTY_OUT_OF_MEMORY : GTY_INVALID_DATA; goto cleanup; }
        const FT_Bitmap *decoded = &face->glyph->bitmap;
        if (face->glyph->format != FT_GLYPH_FORMAT_BITMAP || face->glyph->advance.x != m.advance*64 ||
            face->glyph->bitmap_left != m.left || face->glyph->bitmap_top != m.ascent ||
            decoded->width != width || decoded->rows != height || decoded->pitch != (int)pitch ||
            (length != 0u && (decoded->buffer == NULL || decoded->pixel_mode != FT_PIXEL_MODE_MONO))) goto cleanup;
        const uint8_t *raw = bitmap.p+data_start+offset;
        for (uint32_t y = 0u; y < height; ++y) for (uint32_t x = 0u; x < width; ++x) {
            size_t byte = (size_t)y*pitch+x/8u; if (big != bit_big) byte ^= unit-1u;
            bool expected = ((raw[byte]>>(bit_big ? 7u-x%8u : x%8u))&1u) != 0u;
            bool actual = (decoded->buffer[(size_t)y*pitch+x/8u]&(0x80u>>(x%8u))) != 0u;
            if (actual != expected) goto cleanup;
        }
    }
    for (unsigned i = 0u; i < 4u; ++i)
        if (totals[i] != gty_pcf_u32(bitmap.p+8u+metrics.count*4u+i*4u,big)) goto cleanup;
    if (encoding.size < 14u || (encoding.format&~63u) != 0u) goto cleanup;
    bool enc_big = gty_pcf_big(encoding);
    uint32_t first = gty_pcf_u16(encoding.p+4u,enc_big),last = gty_pcf_u16(encoding.p+6u,enc_big);
    uint32_t row_first = gty_pcf_u16(encoding.p+8u,enc_big),row_last = gty_pcf_u16(encoding.p+10u,enc_big);
    uint32_t default_cp = gty_pcf_u16(encoding.p+12u,enc_big);
    if (first > last || last > 255u || row_first > row_last || row_last > 255u ||
        default_cp%256u < first || default_cp%256u > last || default_cp/256u < row_first || default_cp/256u > row_last) goto cleanup;
    uint32_t count = (last-first+1u)*(row_last-row_first+1u);
    if (!gty_pcf_end(encoding,14u+(uint64_t)count*2u)) goto cleanup;
    for (uint32_t i = 0u; i < count; ++i) {
        uint32_t cp = (row_first+i/(last-first+1u))*256u+first+i%(last-first+1u);
        uint32_t index = gty_pcf_u16(encoding.p+14u+i*2u,enc_big);
        if (index == 65535u) { if (cp == default_cp || FT_Get_Char_Index(face,cp) != 0u) goto cleanup; continue; }
        uint32_t scalar;
        if (index >= metrics.count || FT_Get_Char_Index(face,cp) != index+1u) goto cleanup;
        status = gty_font_charset_scalar(charset,cp,&scalar); if (status != GTY_OK) goto cleanup; status = GTY_INVALID_DATA;
    }
    for (unsigned slot = 6u; slot <= 7u; ++slot) {
        gty_pcf_table t = tables[slot]; if (t.p == NULL) continue;
        bool order = gty_pcf_big(t);
        uint64_t end = 8u+(uint64_t)metrics.count*4u;
        if (t.size < end || (t.format&~63u) != 0u || gty_pcf_u32(t.p+4u,order) != metrics.count) goto cleanup;
        if (slot == 6u) {
            if (!gty_pcf_end(t,end)) goto cleanup;
            for (uint32_t i = 0u; i < metrics.count; ++i) if (gty_pcf_i32(gty_pcf_u32(t.p+8u+i*4u,order)) < 0) goto cleanup;
        } else {
            if (end+4u > t.size) goto cleanup;
            uint32_t length = gty_pcf_u32(t.p+end,order);
            if (!gty_pcf_end(t,end+4u+length)) goto cleanup;
            for (uint32_t i = 0u; i < metrics.count; ++i) {
                vstr name; if (!gty_pcf_string(t.p+end+4u,length,gty_pcf_u32(t.p+8u+i*4u,order),&name) || name.len == 0u) goto cleanup;
            }
        }
    }
    status = GTY_OK;
cleanup:
    map_destroy(&properties); return status;
}
