#include "svg_private.h"
#include "../common/image_codec.h"
#include <core/base64.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static int hex(char c) { return c >= '0' && c <= '9' ? c-'0' : c >= 'a' && c <= 'f' ? c-'a'+10 : c >= 'A' && c <= 'F' ? c-'A'+10 : -1; }
static int sextet(char c) { return c >= 'A' && c <= 'Z' ? c-'A' : c >= 'a' && c <= 'z' ? c-'a'+26 : c >= '0' && c <= '9' ? c-'0'+52 : c == '+' ? 62 : c == '/' ? 63 : -1; }
static bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
cleartty_status svg_image_load(svg_font *o,svg_node *n,vstr uri) {
    size_t comma = 0u; while (comma < uri.len && uri.data[comma] != ',') ++comma;
    if (comma == uri.len) return CLEARTTY_INVALID_DATA;
    vstr header = vstr_from_buf(uri.data,comma),payload = vstr_from_buf(uri.data+comma+1u,uri.len-comma-1u);
    bool base64 = header.len >= 7u && svg_color_keyword(vstr_from_buf(header.data+header.len-7u,7u),";base64");
    if (base64) header.len -= 7u;
    bool jpeg = svg_color_keyword(header,"data:image/jpeg");
    if (!jpeg && !svg_color_keyword(header,"data:image/png")) return CLEARTTY_INVALID_DATA;
    if (!payload.len) return CLEARTTY_INVALID_DATA;
    if (payload.len > o->work_left) return CLEARTTY_CAPACITY_EXCEEDED;
    o->work_left -= payload.len;
    if (payload.len > SVG_TEMP_BYTES-o->temp_bytes) return CLEARTTY_CAPACITY_EXCEEDED;
    tstr normalized = tstr_new_len(NULL,payload.len); if (!normalized) return CLEARTTY_OUT_OF_MEMORY;
    size_t scratch = payload.len; o->temp_bytes += scratch;
    cleartty_status status = CLEARTTY_INVALID_DATA; size_t length = 0u; uint8_t *decoded = NULL,*pixels = NULL; unsigned width = 0u,height = 0u;
    for (size_t i = 0; i < payload.len; ++i) {
        unsigned char c = (unsigned char)payload.data[i];
        if (c == '%') {
            if (payload.len-i < 3u) goto cleanup;
            int a = hex(payload.data[i+1u]),b = hex(payload.data[i+2u]); if (a < 0 || b < 0) goto cleanup;
            c = (unsigned char)(a*16+b); i += 2u;
        } else if (!base64 && (c <= 32u || c >= 127u || c == '#')) goto cleanup;
        if (base64 && space((char)c)) continue; /* XML-normalized wrapped data URI. */
        if (base64 && c != '=' && sextet((char)c) < 0) goto cleanup;
        normalized[length++] = (char)c;
    }
    normalized[length] = 0;
    vstr bytes = vstr_from_buf(normalized,length);
    if (base64) {
        if (!length || length%4u) goto cleanup;
        unsigned pad = normalized[length-1u] == '=' ? normalized[length-2u] == '=' ? 2u : 1u : 0u;
        for (size_t i = 0; i < length-pad; ++i) if (normalized[i] == '=') goto cleanup;
        if ((pad == 1u && (sextet(normalized[length-2u])&3)) || (pad == 2u && (sextet(normalized[length-3u])&15))) goto cleanup;
        size_t expected = length/4u*3u-pad;
        if (expected > SVG_TEMP_BYTES-o->temp_bytes) { status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup; }
        tn_base64_bytes_result_t result = tn_base64_decode_ex(normalized);
        if (!result.ok) { status = result.error == TN_BASE64_ERR_NO_MEMORY ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_INVALID_DATA; goto cleanup; }
        decoded = result.value.data; if (result.value.len != expected) goto cleanup;
        o->temp_bytes += result.value.len; scratch += result.value.len; bytes = vstr_from_buf((const char *)decoded,result.value.len);
    }
    size_t available = SVG_TEMP_BYTES-o->temp_bytes; uint64_t work_bytes = (o->work_left/64u)*4u;
    if (work_bytes < available) available = (size_t)work_bytes;
    status = raster_decode(o->memory.allocator, bytes,jpeg,available,&pixels,&width,&height); if (status != CLEARTTY_OK) goto cleanup;
    n->image_pixels = pixels; pixels = NULL; n->image_width = width; n->image_height = height;
    o->temp_bytes += (size_t)width*height*4u; o->work_left -= (uint64_t)width*height*64u;
    n->frame.viewport.has_box = true; n->frame.viewport.box[2] = width; n->frame.viewport.box[3] = height;
cleanup:
    if (pixels != NULL) {
        svg_storage_release(o,pixels,(size_t)width*height*4u);
    }
    o->temp_bytes -= scratch; free(decoded); tstr_free(normalized); return status;
}
cleartty_status svg_image_frame(svg_font *o,const svg_node *n,svg_style style,svg_matrix parent,svg_matrix *frame,svg_viewport *viewport) {
    svg_viewport value; svg_matrix position; bool empty; cleartty_status status = svg_frame_view(o,n,style,NULL,NULL,&value,&empty); if (status != CLEARTTY_OK) return status;
    svg_frame declaration = svg_frame_style(n,style); status = svg_frame_position(o,&declaration,parent,&position); if (status != CLEARTTY_OK) return status;
    *frame = position; *viewport = value; return CLEARTTY_OK;
}
cleartty_status svg_image_prepare(svg_font *o,const svg_node *n,svg_matrix matrix,svg_style style,svg_brush *brush,double quad[8],bool *empty) {
    svg_matrix frame; svg_viewport v; cleartty_status status = svg_image_frame(o,n,style,matrix,&frame,&v); if (status != CLEARTTY_OK) return status;
    *empty = v.width == 0. || v.height == 0.; if (*empty) return CLEARTTY_OK;
    svg_matrix view = svg_viewport_matrix(&v),content; status = svg_multiply(frame,view,&content); if (status != CLEARTTY_OK) return status;
    double determinant; status = svg_determinant(content,&determinant); if (status != CLEARTTY_OK) return status;
    if (determinant == 0.) { *empty = true; return CLEARTTY_OK; }
    svg_matrix inverse = {content.yy/determinant,-content.xy/determinant,-content.yx/determinant,content.xx/determinant,0,0};
    inverse.dx = -fma(inverse.xx,content.dx,inverse.xy*content.dy); inverse.dy = -fma(inverse.yx,content.dx,inverse.yy*content.dy);
    status = svg_multiply(inverse,svg_identity(),&inverse); if (status != CLEARTTY_OK) return status;
    double left = view.dx,top = view.dy,right = left+view.xx*n->image_width,bottom = top+view.yy*n->image_height;
    if (!style.overflow_visible) { left = fmax(0.,left); top = fmax(0.,top); right = fmin(v.width,right); bottom = fmin(v.height,bottom); }
    *empty = right <= left || bottom <= top; if (*empty) return CLEARTTY_OK;
    for (unsigned i = 0; i < 4u; ++i) { double x = i == 1u || i == 2u ? right : left,y = i >= 2u ? bottom : top; quad[i*2u] = fma(frame.xx,x,fma(frame.xy,y,frame.dx)); quad[i*2u+1u] = fma(frame.yx,x,fma(frame.yy,y,frame.dy)); }
    *brush = (svg_brush){.kind = SVG_FIXED,.image_pixels = n->image_pixels,.image_width = n->image_width,.image_height = n->image_height,.image_nearest = style.image_nearest,.image_inverse = inverse}; return CLEARTTY_OK;
}
cleartty_status svg_image_sample(const svg_brush *b,double x,double y,svg_color *out) {
    double sx = fma(b->image_inverse.xx,x,fma(b->image_inverse.xy,y,b->image_inverse.dx)),sy = fma(b->image_inverse.yx,x,fma(b->image_inverse.yy,y,b->image_inverse.dy));
    if (!isfinite(sx) || !isfinite(sy)) return CLEARTTY_CAPACITY_EXCEEDED;
    sx = fmin((double)b->image_width-1.,fmax(0.,sx-.5)); sy = fmin((double)b->image_height-1.,fmax(0.,sy-.5));
    unsigned ix = (unsigned)floor(sx),iy = (unsigned)floor(sy); double fx = sx-ix,fy = sy-iy;
    if (b->image_nearest) { ix = (unsigned)floor(sx+.5); iy = (unsigned)floor(sy+.5); fx = fy = 0.; }
    double rgba[4] = {0};
    for (unsigned i = 0; i < 4u; ++i) {
        unsigned px = ix+((i&1u) && ix+1u < b->image_width ? 1u : 0u),py = iy+((i&2u) && iy+1u < b->image_height ? 1u : 0u);
        const uint8_t *p = b->image_pixels+((size_t)py*b->image_width+px)*4u;
        double weight = (i&1u ? fx : 1.-fx)*(i&2u ? fy : 1.-fy),alpha = p[3]/255.;
        for (unsigned c = 0; c < 3u; ++c) rgba[c] += weight*alpha*p[c]/255.; rgba[3] += weight*alpha;
    }
    svg_color color = {.alpha = rgba[3]}; if (color.alpha > 0.) for (unsigned c = 0; c < 3u; ++c) color.rgb[c] = rgba[c]/color.alpha;
    *out = color; return CLEARTTY_OK;
}
