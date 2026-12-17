#include "legacy_internal.h"
#include "../common/allocation_internal.h"
#include <cstl/vec_alloc.h>
#include <limits.h>
#include <core/fmt.h>

enum { BDF_BYTES = 64*1024*1024,BDF_PIXELS = 256*1024*1024 };

static vstr bdf_word(vstr *line) {
    *line = vstr_trim_left(*line," \t"); size_t n = 0u;
    while (n < line->len && line->data[n] != ' ' && line->data[n] != '\t') ++n;
    vstr word = vstr_from_buf(line->data,n);
    if (n != 0u) line->data += n;
    line->len -= n; return word;
}
static bool bdf_numbers(vstr line, int32_t *values, unsigned count) {
    for (unsigned j = 0u; j < count; ++j) {
        vstr word = bdf_word(&line); size_t i = 0u; uint32_t value = 0u;
        bool negative = word.len != 0u && word.data[0] == '-';
        if (negative) ++i;
        if (i == word.len) return false;
        uint32_t limit = (uint32_t)INT32_MAX+(negative ? 1u : 0u);
        for (; i < word.len; ++i) {
            unsigned digit = (unsigned char)word.data[i] - (unsigned)'0';
            if (digit > 9u || value > (limit-digit)/10u) return false;
            value = value*10u+digit;
        }
        values[j] = negative ? value == (uint32_t)INT32_MAX+1u ? INT32_MIN : -(int32_t)value : (int32_t)value;
    }
    return bdf_word(&line).len == 0u;
}
static bool bdf_key(vstr word, const char *text) { return vstr_eq(word,vstr_from_cstr(text)) != 0; }
/* The backend accepts integer scalable coordinates. Quantize the source Number
 * exactly at that boundary: binary floating-point must not turn .4999... into
 * a half tie, or erase a forbidden nonzero horizontal component. */
static bool bdf_scalable(vstr line,int32_t values[2],bool horizontal) {
    int32_t pending[2];
    for (unsigned component = 0u; component < 2u; ++component) {
        vstr word = bdf_word(&line); size_t at = 0u; bool negative = false,decimal = false,any = false,nonzero = false,fraction = false;
        unsigned first_fraction = 0u; uint32_t whole = 0u;
        if (word.len && (word.data[0] == '-' || word.data[0] == '+')) { negative = word.data[0] == '-'; ++at; }
        uint32_t limit = (uint32_t)INT32_MAX+(negative ? 1u : 0u);
        for (; at < word.len; ++at) {
            char byte = word.data[at]; if (byte == '.' && !decimal) { decimal = true; continue; }
            unsigned digit = (unsigned char)byte-(unsigned)'0'; if (digit > 9u) return false;
            any = true; nonzero |= digit != 0u;
            if (!decimal) { if (whole > (limit-digit)/10u) return false; whole = whole*10u+digit; }
            else { if (!fraction) first_fraction = digit; fraction = true; if (whole == limit && digit != 0u) return false; }
        }
        if (!any || (horizontal && nonzero && (component == 1u || negative))) return false;
        if (first_fraction >= 5u) { if (whole == limit) return false; ++whole; }
        pending[component] = negative ? whole == (uint32_t)INT32_MAX+1u ? INT32_MIN : -(int32_t)whole : (int32_t)whole;
    }
    if (bdf_word(&line).len) return false;
    memcpy(values,pending,sizeof(pending)); return true;
}
static unsigned bdf_vertical_key(vstr word) {
    return bdf_key(word,"SWIDTH1") ? 1u : bdf_key(word,"DWIDTH1") ? 2u : bdf_key(word,"VVECTOR") ? 4u : 0u;
}
static bool bdf_pixel_vector(const int32_t value[2]) {
    return value[0] >= -4096 && value[0] <= 4096 && value[1] >= -4096 && value[1] <= 4096;
}
static bool bdf_vertical_metrics(const int32_t scalable[2],const int32_t device[2],const int32_t size[4]) {
    for (unsigned i = 0u; i < 2u; ++i) {
        int64_t numerator = (int64_t)device[i]*72000,denominator = (int64_t)size[0]*size[i+1u];
        int64_t expected = numerator < 0 ? -((-numerator+denominator/2)/denominator) : (numerator+denominator/2)/denominator;
        if (scalable[i] != expected) return false;
    }
    return true;
}
typedef struct bdf_property { vstr name,value; } bdf_property;
static const vstr *bdf_property_find(const vec_alloc_t *properties,vstr name) {
    const vec_t *view=vec_alloc_view(properties);
    for (size_t i=0u;i<vec_size(view);++i) {
        const bdf_property *property=vec_at_const(view,i);
        if (vstr_eq(property->name,name)) return &property->value;
    }
    return NULL;
}
static bool bdf_number_property(const vec_alloc_t *properties, const char *name, int32_t *value) {
    const vstr *text = bdf_property_find(properties,vstr_from_cstr(name));
    return text != NULL && bdf_numbers(*text,value,1u);
}
static int bdf_hex(char byte) {
    if (byte >= '0' && byte <= '9') return byte-'0';
    if (byte >= 'a' && byte <= 'f') return byte-'a'+10;
    if (byte >= 'A' && byte <= 'F') return byte-'A'+10;
    return -1;
}

/* One FreeType backend record emitter. NULL data measures; publication only
 * follows a complete second scan into that exact immutable decoder buffer. */
typedef struct bdf_emission {
    char *data;
    size_t length,limit;
    uint32_t weight, pixels;
} bdf_emission;
static cleartty_status bdf_append(bdf_emission *out,vstr line) {
    if (!out) return CLEARTTY_OK;
    if (line.len >= out->limit || out->length > out->limit-line.len-1u) return CLEARTTY_CAPACITY_EXCEEDED;
    if (out->data != NULL) {
        memcpy(out->data+out->length,line.data,line.len);
        out->data[out->length+line.len]='\n';
    }
    out->length+=line.len+1u; return CLEARTTY_OK;
}
/* One scanner owns the source contract. Preparation validates both declared
 * writing modes and lowers explicit horizontal metrics to the backend glyph
 * representation; admission compares the
 * original declarations with decoded glyphs, detecting FreeType's repairs.
 * Property views borrow source bytes and never outlive this bounded call. */
static cleartty_status bdf_scan(stl_allocator allocator,vstr bytes,FT_Face face,bdf_emission *out) {
    enum { HEADER, PROPERTIES, BETWEEN, GLYPH, BITMAP, FINISHED } state = HEADER;
    vec_alloc_t *properties = NULL;
    stl_status mapped = vec_alloc_new_bytes(sizeof(bdf_property),_Alignof(bdf_property),256u,&allocator,&properties);
    if (mapped != STL_OK) return status_from_allocation(mapped);
    cleartty_status status = CLEARTTY_INVALID_DATA;
    vstr rest = bytes;
    int32_t size[4] = {0,0,0,1},bounds[4] = {0},box[4] = {0},advance[2] = {0},swidth[2] = {0};
    int32_t global_advance[2] = {0},global_swidth[2] = {0};
    int32_t vertical[3][2] = {{0}},global_vertical[3][2] = {{0}};
    int32_t encoding = 0,property_count = 0,chars = 0;
    unsigned header = 0u,fields = 0u,defaults = 0u,seen = 0u,rows = 0u,version = 0u;
    unsigned metrics_mode = 0u,vertical_fields = 0u,vertical_defaults = 0u;
    uint64_t pixels = 0u;
    if (memchr(bytes.data,0,bytes.len) != NULL) goto cleanup;
    while (rest.len != 0u) {
        vstr line = vstr_trim(vstr_split_next(&rest,vstr_from_cstr("\n"))," \t\r");
        vstr tail = line,word = bdf_word(&tail);
        if (word.len == 0u || bdf_key(word,"COMMENT")) continue;
        unsigned vertical_key = bdf_vertical_key(word);
        bool lowered = (state == HEADER && (vertical_key || bdf_key(word,"CONTENTVERSION") || bdf_key(word,"METRICSSET") || bdf_key(word,"SWIDTH") || bdf_key(word,"DWIDTH"))) ||
            (state == GLYPH && (vertical_key || bdf_key(word,"SWIDTH") || bdf_key(word,"DWIDTH") || bdf_key(word,"BBX") || bdf_key(word,"BITMAP")));
        if (!lowered) { cleartty_status appended = bdf_append(out,line); if (appended != CLEARTTY_OK) { status = appended; goto cleanup; } }
        if (!version) {
            vstr value = vstr_trim(tail," \t");
            if (!bdf_key(word,"STARTFONT")) goto cleanup;
            version = bdf_key(value,"2.1") ? 21u : bdf_key(value,"2.2") ? 22u : bdf_key(value,"2.3") ? 23u : 0u;
            if (!version) goto cleanup;
            continue;
        }
        if (state == PROPERTIES) {
            if (bdf_key(word,"ENDPROPERTIES")) {
                if (property_count != 0 || bdf_word(&tail).len != 0u) goto cleanup;
                static const char *const required[] = {"FONT_ASCENT","FONT_DESCENT","PIXEL_SIZE","POINT_SIZE",
                    "RESOLUTION_X","RESOLUTION_Y","WEIGHT_NAME","FAMILY_NAME","CHARSET_REGISTRY","CHARSET_ENCODING"};
                for (unsigned i = 0u; i < sizeof(required)/sizeof(required[0]); ++i) {
                    if (bdf_property_find(properties,vstr_from_cstr(required[i])) == NULL) goto cleanup;
                }
                int32_t ascent,descent,pixel,point,res_x,res_y;
                if ((header&7u) != 7u || !bdf_number_property(properties,"FONT_ASCENT",&ascent) ||
                    !bdf_number_property(properties,"FONT_DESCENT",&descent) ||
                    !bdf_number_property(properties,"PIXEL_SIZE",&pixel) ||
                    !bdf_number_property(properties,"POINT_SIZE",&point) ||
                    !bdf_number_property(properties,"RESOLUTION_X",&res_x) ||
                    !bdf_number_property(properties,"RESOLUTION_Y",&res_y) ||
                    ascent < 0 || ascent > 4096 || descent < 0 || descent > 4096 || ascent+descent > 4096 ||
                    pixel != (size[0]*size[2]+36)/72 || point != size[0]*10 || res_x != size[1] || res_y != size[2] ||
                    bounds[3] < -descent || bounds[3]+bounds[1] > ascent) goto cleanup;
                if (face && (face->size->metrics.ascender != ascent*64 || face->size->metrics.descender != -descent*64 ||
                    face->size->metrics.height != (ascent+descent)*64 || pixel != face->size->metrics.y_ppem)) goto cleanup;
                if (out) {
                    const vstr weight = *bdf_property_find(properties, vstr_from_cstr("WEIGHT_NAME"));
                    out->weight = bdf_key(weight, "\"Bold\"") ? 700u :
                        (bdf_key(weight, "\"Regular\"") || bdf_key(weight, "\"Medium\"")) ? 400u : 0u;
                    out->pixels = (uint32_t)pixel;
                }
                vstr depth_key = vstr_from_cstr("BITS_PER_PIXEL");
                if (bdf_property_find(properties,depth_key) != NULL) { int32_t depth; if (!bdf_number_property(properties,"BITS_PER_PIXEL",&depth) || depth != size[3]) goto cleanup; }
                state = HEADER; continue;
            }
            if (property_count <= 0 || vstr_trim(tail," \t").len == 0u || bdf_property_find(properties,word) != NULL) goto cleanup;
            const bdf_property property = {word,vstr_trim(tail," \t")}; mapped = vec_alloc_push(properties,&property);
            if (mapped != STL_OK) { status = status_from_allocation(mapped); goto cleanup; }
            --property_count; continue;
        }
        if (state == HEADER) {
            unsigned bit = 0u;
            if (bdf_key(word,"FONT")) { bit = 1u; if (vstr_trim(tail," \t").len == 0u) goto cleanup; }
            else if (bdf_key(word,"SIZE")) {
                bit = 2u; vstr remaining = tail;
                for (unsigned i = 0u; i < 3u; ++i) if (!bdf_numbers(bdf_word(&remaining),size+i,1u)) goto cleanup;
                size[3] = 1;
                if (vstr_trim(remaining," \t").len && !bdf_numbers(remaining,size+3u,1u)) goto cleanup;
                if ((size[3] != 1 && size[3] != 2 && size[3] != 4 && size[3] != 8) || size[0] <= 0 || size[0] > 4096 ||
                    size[1] <= 0 || size[1] > 4096 || size[2] <= 0 || size[2] > 4096) goto cleanup;
            } else if (bdf_key(word,"FONTBOUNDINGBOX")) {
                bit = 4u; if (!bdf_numbers(tail,bounds,4u) || bounds[0] < 0 || bounds[0] > 4096 ||
                    bounds[1] <= 0 || bounds[1] > 4096 || bounds[2] < -4096 || bounds[2] > 4096 ||
                    bounds[3] < -4096 || bounds[3] > 4096) goto cleanup;
            } else if (bdf_key(word,"STARTPROPERTIES")) {
                bit = 8u; if (!bdf_numbers(tail,&property_count,1u) || property_count <= 0 || property_count > 256) goto cleanup;
                state = PROPERTIES;
            } else if (bdf_key(word,"CONTENTVERSION") || bdf_key(word,"METRICSSET")) {
                bool metrics = bdf_key(word,"METRICSSET"); int32_t value;
                bit = metrics ? 32u : 16u;
                if (version < 22u || !bdf_numbers(tail,&value,1u) || (metrics && value != 0 && value != 2)) goto cleanup;
                if (metrics) metrics_mode = (unsigned)value;
            } else if (bdf_key(word,"SWIDTH") || bdf_key(word,"DWIDTH")) {
                bool device = bdf_key(word,"DWIDTH"); bit = device ? 128u : 64u;
                int32_t *value = device ? global_advance : global_swidth;
                if (version < 22u || !(device ? bdf_numbers(tail,value,2u) : bdf_scalable(tail,value,true)) || value[0] < 0 || value[1] != 0 || (device && value[0] > 4096)) goto cleanup;
                defaults |= device ? 4u : 2u;
            } else if (vertical_key) {
                bit = vertical_key*256u; unsigned which = vertical_key == 1u ? 0u : vertical_key == 2u ? 1u : 2u;
                if (version < 22u || !(which ? bdf_numbers(tail,global_vertical[which],2u) : bdf_scalable(tail,global_vertical[which],false)) || (which && !bdf_pixel_vector(global_vertical[which]))) goto cleanup;
                vertical_defaults |= vertical_key;
            } else if (bdf_key(word,"CHARS")) {
                if ((header&15u) != 15u || !bdf_numbers(tail,&chars,1u) || chars <= 0 || chars > 65535 ||
                    (face && face->num_glyphs != (FT_Long)chars+1)) goto cleanup;
                if (!metrics_mode && vertical_defaults) goto cleanup;
                state = BETWEEN; continue;
            } else goto cleanup;
            if ((header&bit) != 0u) goto cleanup;
            header |= bit; continue;
        }
        if (state == BETWEEN) {
            if (bdf_key(word,"ENDFONT")) {
                if (seen != (unsigned)chars || bdf_word(&tail).len != 0u) goto cleanup;
                state = FINISHED; continue;
            }
            if (!bdf_key(word,"STARTCHAR") || seen >= (unsigned)chars || bdf_word(&tail).len == 0u) goto cleanup;
            fields = rows = vertical_fields = 0u; memcpy(advance,global_advance,sizeof(advance)); memcpy(swidth,global_swidth,sizeof(swidth)); memcpy(vertical,global_vertical,sizeof(vertical)); state = GLYPH; continue;
        }
        if (state == GLYPH) {
            unsigned bit = 0u;
            if (bdf_key(word,"ENCODING")) {
                bit = 1u; if (fields || !bdf_numbers(tail,&encoding,1u) || encoding < 0 || encoding > 0x10ffff ||
                    (encoding >= 0xd800 && encoding <= 0xdfff)) goto cleanup;
            } else if (bdf_key(word,"SWIDTH")) { bit = 2u; if (!(fields&1u) || (fields&12u) || !bdf_scalable(tail,swidth,true)) goto cleanup; }
            else if (bdf_key(word,"DWIDTH")) { bit = 4u; if (!(fields&1u) || !((fields|defaults)&2u) || (fields&8u) || !bdf_numbers(tail,advance,2u)) goto cleanup; }
            else if (vertical_key) {
                unsigned which = vertical_key == 1u ? 0u : vertical_key == 2u ? 1u : 2u;
                if (metrics_mode != 2u || !(fields&1u) || (fields&8u) || (vertical_fields&vertical_key) ||
                    (vertical_key == 2u && !((vertical_fields|vertical_defaults)&1u)) ||
                    !(which ? bdf_numbers(tail,vertical[which],2u) : bdf_scalable(tail,vertical[which],false)) || (which && !bdf_pixel_vector(vertical[which]))) goto cleanup;
                vertical_fields |= vertical_key; continue;
            }
            else if (bdf_key(word,"BBX")) { bit = 8u; if (((fields|defaults)&7u) != 7u || !bdf_numbers(tail,box,4u)) goto cleanup; }
            else if (bdf_key(word,"BITMAP")) {
                if ((fields|defaults) != 15u || bdf_word(&tail).len != 0u || advance[0] < 0 || advance[0] > 4096 || advance[1] != 0 ||
                    swidth[1] != 0 || swidth[0] != ((int64_t)advance[0]*72000+(int64_t)size[0]*size[1]/2)/((int64_t)size[0]*size[1]) ||
                    box[0] < 0 || box[1] < 0 || box[0] > 4096 || box[1] > 4096 ||
                    box[2] < bounds[2] || box[3] < bounds[3] ||
                    (int64_t)box[2]+box[0] > (int64_t)bounds[2]+bounds[0] ||
                    (int64_t)box[3]+box[1] > (int64_t)bounds[3]+bounds[1]) goto cleanup;
                if (metrics_mode == 2u && ((vertical_fields|vertical_defaults) != 7u || !bdf_vertical_metrics(vertical[0],vertical[1],size))) goto cleanup;
                pixels += (uint64_t)(unsigned)box[0]*(unsigned)box[1];
                if (pixels > BDF_PIXELS) { status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup; }
                if (face) {
                    FT_UInt gid = FT_Get_Char_Index(face,(FT_ULong)encoding);
                    unsigned mode = size[3] == 1 ? FT_PIXEL_MODE_MONO : size[3] == 2 ? FT_PIXEL_MODE_GRAY2 : size[3] == 4 ? FT_PIXEL_MODE_GRAY4 : FT_PIXEL_MODE_GRAY;
                    if (gid == 0u || FT_Load_Glyph(face,gid,FT_LOAD_SBITS_ONLY) != 0 ||
                        face->glyph->format != FT_GLYPH_FORMAT_BITMAP || face->glyph->advance.x != advance[0]*64 ||
                        face->glyph->bitmap.width != (unsigned)box[0] || face->glyph->bitmap.rows != (unsigned)box[1]) goto cleanup;
                    if (box[0] != 0 && box[1] != 0 && (face->glyph->bitmap_left != box[2] ||
                        face->glyph->bitmap_top != box[3]+box[1] || face->glyph->bitmap.pixel_mode != mode ||
                        (size[3] == 8 && face->glyph->bitmap.num_grays != 256u) ||
                        face->glyph->bitmap.buffer == NULL || face->glyph->bitmap.pitch < (box[0]*size[3]+7)/8)) goto cleanup;
                }
                if (out) {
                    /* Eight int32 fields need at most11 bytes each; the fixed
                     * record literal includes every separating space/newline. */
                    char metrics[sizeof("SWIDTH  \nDWIDTH  \nBBX    \nBITMAP")+8u*11u];
                    int length = fmt(metrics,sizeof(metrics),"SWIDTH {} {}\nDWIDTH {} {}\nBBX {} {} {} {}\nBITMAP",swidth[0],swidth[1],advance[0],advance[1],box[0],box[1],box[2],box[3]);
                    if (length <= 0 || (size_t)length >= sizeof(metrics)) { status = CLEARTTY_DEPENDENCY_ERROR; goto cleanup; }
                    cleartty_status appended = bdf_append(out,vstr_from_buf(metrics,(size_t)length));
                    if (appended != CLEARTTY_OK) { status = appended; goto cleanup; }
                }
                state = BITMAP; continue;
            } else goto cleanup;
            if ((fields&bit) != 0u) goto cleanup;
            fields |= bit; continue;
        }
        if (state == BITMAP) {
            if (bdf_key(word,"ENDCHAR")) {
                if (rows != (unsigned)box[1] || bdf_word(&tail).len != 0u) goto cleanup;
                ++seen; state = BETWEEN; continue;
            }
            unsigned bits = (unsigned)box[0]*(unsigned)size[3],width = (bits+7u)/8u;
            if (rows >= (unsigned)box[1] || line.len != width*2u) goto cleanup;
            const FT_Bitmap *bitmap = face ? &face->glyph->bitmap : NULL;
            for (unsigned i = 0u; i < width; ++i) {
                int high = bdf_hex(line.data[i*2u]),low = bdf_hex(line.data[i*2u+1u]);
                if (high < 0 || low < 0) goto cleanup;
                unsigned value = (unsigned)high*16u+(unsigned)low;
                if (i+1u == width && bits%8u != 0u && (value&((1u<<(8u-bits%8u))-1u)) != 0u) goto cleanup;
                if (bitmap && bitmap->buffer[(size_t)rows*(size_t)bitmap->pitch+i] != value) goto cleanup;
            }
            ++rows; continue;
        }
        goto cleanup;
    }
    if (state == FINISHED) status = CLEARTTY_OK;
cleanup:
    vec_alloc_destroy(properties); return status;
}

cleartty_status font_admit_bdf(stl_allocator allocator,vstr bytes,FT_Face face) {
    if (!allocator_valid(allocator) || !vstr_is_valid(bytes) || bytes.len == 0u || face == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (bytes.len > BDF_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    return bdf_scan(allocator,bytes,face,NULL);
}

static bool is_bdf(vstr bytes) {
    vstr rest = bytes;
    while (rest.len) {
        vstr line = vstr_trim(vstr_split_next(&rest,vstr_from_cstr("\n"))," \t\r"),word = bdf_word(&line);
        if (!word.len || bdf_key(word,"COMMENT")) continue;
        return bdf_key(word,"STARTFONT");
    }
    return false;
}

/* A BDF has one physical face. Select from the validated properties without
 * constructing a second FreeType decoder during discovery. */
cleartty_status font_select_bdf(stl_allocator allocator, vstr bytes, uint32_t weight,
    uint32_t pixels, bool *matched) {
    *matched = is_bdf(bytes);
    if (!*matched) return CLEARTTY_OK;
    if (bytes.len > BDF_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    bdf_emission measured = {.limit = BDF_BYTES};
    cleartty_status status = bdf_scan(allocator, bytes, NULL, &measured);
    if (status != CLEARTTY_OK) return status;
    return weight == measured.weight && (!pixels || pixels == measured.pixels)
        ? CLEARTTY_OK : CLEARTTY_INVALID_DATA;
}

cleartty_status font_prepare_bdf(stl_allocator allocator,vstr bytes,font_decoded *out) {
    if (!allocator_valid(allocator) || !vstr_is_valid(bytes) || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (bytes.len > BDF_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (is_bdf(bytes)) {
        bdf_emission measured = {.limit=BDF_BYTES};
        cleartty_status status = bdf_scan(allocator,bytes,NULL,&measured);
        if (status != CLEARTTY_OK) return status;
        void *storage = NULL; size_t allocated = 0u;
        status = array_allocate(allocator,measured.length+1u,1u,&storage,&allocated);
        if (status != CLEARTTY_OK) return status;
        bdf_emission materialized = {.data=storage,.limit=measured.length};
        status = bdf_scan(allocator,bytes,NULL,&materialized);
        if (status == CLEARTTY_OK && materialized.length != measured.length) status = CLEARTTY_INVALID_DATA;
        if (status != CLEARTTY_OK) { allocator.deallocate(allocator.context,storage,allocated); return status; }
        *out = (font_decoded){vstr_from_buf(storage,measured.length),allocator}; return CLEARTTY_OK;
    }
    *out = (font_decoded){0}; return CLEARTTY_OK;
}
