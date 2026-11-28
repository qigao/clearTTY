#ifndef CLEARTTY_RASTER_FIXTURE_H
#define CLEARTTY_RASTER_FIXTURE_H
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <setjmp.h>
#include <jpeglib.h>
#include <zlib.h>
#include <core/base64.h>
#include <core/fmt.h>

/* Authored2x2 straight RGBA: opaque red, half green, opaque blue, transparent red.
 * Same independent known bytes as the existing bitmap-font fixture. */
#include "raster_png_fixture.h"
typedef struct test_jpeg_error { struct jpeg_error_mgr error; jmp_buf *jump; } test_jpeg_error;
static inline void test_jpeg_fail(j_common_ptr image) { test_jpeg_error *error = (test_jpeg_error *)image->err; longjmp(*error->jump,1); }
/* Encode known constant-gray128 input, never use decoder output as an oracle. */
static inline tstr test_raster_jpeg(unsigned progressive) {
    struct jpeg_compress_struct *image = calloc(1,sizeof(*image)); test_jpeg_error *error = calloc(1,sizeof(*error));
    unsigned char * volatile data = NULL; unsigned long length = 0u; tstr result = NULL; jmp_buf jump; jpeg_scan_info scans[128] = {{0}};
    if (!image || !error) goto cleanup;
    image->err = jpeg_std_error(&error->error); error->error.error_exit = test_jpeg_fail; error->jump = &jump;
    if (setjmp(jump)) goto cleanup;
    jpeg_create_compress(image); jpeg_mem_dest(image,(unsigned char **)&data,&length);
    image->image_width = image->image_height = 2u; image->input_components = 1; image->in_color_space = JCS_GRAYSCALE;
    jpeg_set_defaults(image); jpeg_set_quality(image,100,TRUE);
    if (progressive == 1u) jpeg_simple_progression(image);
    else if (progressive >= 2u) {
        for (unsigned i = 0; i < 128u; ++i) { scans[i].comps_in_scan = 1; scans[i].Ss = scans[i].Se = (int)(i%64u); scans[i].Ah = i >= 64u ? 1 : 0; scans[i].Al = i < 64u ? 1 : 0; }
        image->scan_info = scans; image->num_scans = progressive == 3u ? 64 : progressive == 4u ? 65 : 128;
    }
    jpeg_start_compress(image,TRUE); unsigned char gray[] = {128,128};
    while (image->next_scanline < image->image_height) { JSAMPROW row = gray; if (jpeg_write_scanlines(image,&row,1u) != 1u) goto cleanup; }
    jpeg_finish_compress(image); result = tstr_new_len((const char *)data,length);
cleanup:
    if (image && image->mem) jpeg_destroy_compress(image); free((void *)data); free(error); free(image); return result;
}
static inline tstr test_raster_uri(vstr data,bool jpeg,bool percent) {
    if (!percent) {
        tn_base64_string_result_t encoded = tn_base64_encode_ex((const uint8_t *)data.data,data.len); if (!encoded.ok) return NULL;
        tstr result = tstr_format("data:image/{};base64,{}",jpeg ? "jpeg" : "png",encoded.value); free(encoded.value); return result;
    }
    const char *prefix = jpeg ? "data:image/jpeg," : "data:image/png,"; size_t length = strlen(prefix);
    tstr result = tstr_new_len(NULL,length+data.len*3u); if (!result) return NULL; memcpy(result,prefix,length);
    static const char digits[] = "0123456789ABCDEF";
    for (size_t i = 0; i < data.len; ++i) { uint8_t c = (uint8_t)data.data[i]; result[length+3u*i] = '%'; result[length+3u*i+1u] = digits[c>>4u]; result[length+3u*i+2u] = digits[c&15u]; }
    return result;
}
static inline void test_raster_u32(uint8_t *p,uint32_t v) { p[0] = (uint8_t)(v>>24u); p[1] = (uint8_t)(v>>16u); p[2] = (uint8_t)(v>>8u); p[3] = (uint8_t)v; }
static inline void test_raster_crc(uint8_t *tag,unsigned length) { test_raster_u32(tag+4u+length,(uint32_t)crc32(0,tag,4u+length)); }
static inline tstr test_raster_palette(bool invalid) {
    uint8_t compressed[32],raw[] = {0,invalid ? 1 : 0}; uLongf count = sizeof(compressed);
    if (compress2(compressed,&count,raw,sizeof(raw),9) != Z_OK) return NULL;
    tstr result = tstr_new_len(NULL,72u+count); if (!result) return NULL; uint8_t *p = (uint8_t *)result; memset(p,0,72u+count); memcpy(p,test_raster_png,8u);
    test_raster_u32(p+8u,13u); memcpy(p+12u,"IHDR",4u); test_raster_u32(p+16u,1u); test_raster_u32(p+20u,1u); p[24] = 8u; p[25] = 3u; test_raster_crc(p+12u,13u);
    test_raster_u32(p+33u,3u); memcpy(p+37u,"PLTE",4u); p[41] = 255u; test_raster_crc(p+37u,3u);
    test_raster_u32(p+48u,(uint32_t)count); memcpy(p+52u,"IDAT",4u); memcpy(p+56u,compressed,count); test_raster_crc(p+52u,(unsigned)count);
    memcpy(p+64u+count,"IEND",4u); test_raster_crc(p+64u+count,0u); return result;
}
static inline tstr test_raster_black_png(void) {
    enum { WIDTH = 512,HEIGHT = 512 }; size_t raw_bytes = (WIDTH+1u)*HEIGHT;
    tstr raw = tstr_new_len(NULL,raw_bytes),compressed = NULL,result = NULL; if (!raw) goto cleanup;
    memset(raw,0,raw_bytes); uLongf count = compressBound((uLong)raw_bytes); compressed = tstr_new_len(NULL,count); if (!compressed) goto cleanup;
    if (compress2((Bytef *)compressed,&count,(const Bytef *)raw,(uLong)raw_bytes,9) != Z_OK) goto cleanup;
    result = tstr_new_len(NULL,57u+count); if (!result) goto cleanup; uint8_t *p = (uint8_t *)result; memset(p,0,57u+count); memcpy(p,test_raster_png,8u);
    test_raster_u32(p+8u,13u); memcpy(p+12u,"IHDR",4u); test_raster_u32(p+16u,WIDTH); test_raster_u32(p+20u,HEIGHT); p[24] = 8u; test_raster_crc(p+12u,13u);
    test_raster_u32(p+33u,(uint32_t)count); memcpy(p+37u,"IDAT",4u); memcpy(p+41u,compressed,count); test_raster_crc(p+37u,(unsigned)count); memcpy(p+49u+count,"IEND",4u); test_raster_crc(p+49u+count,0u);
cleanup:
    tstr_free(raw); tstr_free(compressed); return result;
}
static inline tstr test_svg_raster_document(unsigned kind,bool reference) {
    tstr data = kind == 2u ? test_raster_jpeg(1u) : tstr_new_len(test_raster_png,sizeof(test_raster_png)),uri = NULL,body = NULL,result = NULL;
    if (!data) goto cleanup; uri = test_raster_uri(tstr_to_v(data),kind == 2u,false); if (!uri) goto cleanup;
    if (kind == 1u) body = tstr_format("<svg x='64' y='-768' width='128' height='128' viewBox='0 0 64 64'><image width='64' height='64' href='{}'/></svg>",uri);
    else if (kind == 3u) body = tstr_format("<g opacity='.5'><rect x='64' y='-768' width='128' height='128' fill='currentColor' opacity='.5'/><image x='64' y='-768' width='128' height='128' href='{}' opacity='.5'/></g>",uri);
    else body = tstr_format("<image x='64' y='-768' width='128' height='128' href='{}'/>",uri);
    if (!body) goto cleanup;
    result = reference ? tstr_format("<svg xmlns='http://www.w3.org/2000/svg'><use id='glyph2' href='#piece'/><defs><g id='piece'>{}</g></defs></svg>",body) : tstr_format("<svg xmlns='http://www.w3.org/2000/svg'><g id='glyph2'>{}</g></svg>",body);
cleanup:
    tstr_free(body); tstr_free(uri); tstr_free(data); return result;
}
#endif
