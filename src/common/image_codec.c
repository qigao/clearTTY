#include "image_codec.h"
#include "allocation_internal.h"
#include "base64.h"
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <stdio.h>
#include <setjmp.h>
#include <jpeglib.h>
#include <jerror.h>
#include <zlib.h>
#include <png.h>

/* One synchronous owner per PNG/zlib operation. Library callbacks borrow this
 * explicit context; exact prefixed extents never escape the decode. */
typedef union codec_block {
    long double alignment;
    void *pointer;
    size_t bytes;
    uint64_t pad[2];
} codec_block;
typedef struct codec_memory {
    stl_allocator allocator;
    size_t bytes;
    cleartty_status status;
} codec_memory;
enum { CODEC_SCRATCH_BYTES = 48 * 1024 * 1024 };
static void *codec_alloc(codec_memory *memory, size_t bytes) {
    if (memory->status != CLEARTTY_OK) return NULL;
    if (bytes > CODEC_SCRATCH_BYTES-sizeof(codec_block) ||
        bytes+sizeof(codec_block) > CODEC_SCRATCH_BYTES-memory->bytes) {
        memory->status = CLEARTTY_CAPACITY_EXCEEDED; return NULL;
    }
    size_t extent = sizeof(codec_block)+bytes; void *storage = NULL;
    stl_status status = memory->allocator.allocate(memory->allocator.context, extent, &storage);
    if (status != STL_OK) { memory->status = status_from_allocation(status); return NULL; }
    if (storage == NULL) { memory->status = CLEARTTY_INVALID_DATA; return NULL; }
    codec_block *block = storage; block->bytes = extent; memory->bytes += extent;
    return block+1;
}
static void codec_free(codec_memory *memory, void *pointer) {
    if (pointer != NULL) {
        codec_block *block = (codec_block *)pointer-1;
        size_t bytes = block->bytes;
        if (bytes > memory->bytes) abort();
        memory->allocator.deallocate(memory->allocator.context, block, bytes);
        memory->bytes -= bytes;
    }
}
static voidpf codec_zalloc(voidpf user, uInt count, uInt bytes) {
    codec_memory *memory = user;
    if (bytes != 0u && count > SIZE_MAX/bytes) {
        if (memory->status == CLEARTTY_OK) memory->status = CLEARTTY_CAPACITY_EXCEEDED;
        return NULL;
    }
    return codec_alloc(memory, (size_t)count*bytes);
}
static void codec_zfree(voidpf user, voidpf pointer) { codec_free(user, pointer); }
static uint32_t png_u32(const uint8_t *p);

cleartty_status image_decode_bytes(stl_allocator allocator, vstr input, uint32_t format, uint32_t width,
    uint32_t height, bool compressed, uint32_t decompressed_size,
    uint8_t **pixels, uint32_t *out_width, uint32_t *out_height) {
    const uint8_t *raw = (const uint8_t *)input.data;
    uint8_t *expanded = NULL, *output = NULL;
    size_t length, bytes, expanded_bytes = 0u;
    codec_memory memory = {.allocator = allocator};
    cleartty_status status = CLEARTTY_INVALID_DATA;
    if (!allocator_valid(allocator)) return CLEARTTY_INVALID_ARGUMENT;
    if (!vstr_is_valid(input) || input.len == 0u) return CLEARTTY_INVALID_DATA;
    if (input.len > CLEARTTY_IMAGE_MAX_SOURCE_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    length = input.len;
    if (format != 100u && (width == 0u || height == 0u ||
        width > CLEARTTY_IMAGE_MAX_DIMENSION || height > CLEARTTY_IMAGE_MAX_DIMENSION ||
        (size_t)width * height > CLEARTTY_IMAGE_MAX_BYTES / 4u)) goto done;
    if (compressed) {
        bool exact = format != 100u || decompressed_size != 0u;
        size_t expected = format == 100u ? (exact ? decompressed_size : CLEARTTY_IMAGE_MAX_BYTES) :
            (size_t)width * height * (format == 24u ? 3u : 4u);
        if (expected == 0u || expected > CLEARTTY_IMAGE_MAX_BYTES || length > INT_MAX) goto done;
        void *storage = NULL;
        status = array_allocate(allocator, expected, 1u, &storage, &expanded_bytes);
        if (status != CLEARTTY_OK) goto done;
        expanded = storage; status = CLEARTTY_INVALID_DATA;
        z_stream stream = {0}; stream.zalloc = codec_zalloc; stream.zfree = codec_zfree; stream.opaque = &memory;
        if (inflateInit(&stream) != Z_OK) goto done;
        stream.next_in = (Bytef *)raw; stream.avail_in = (uInt)length; stream.next_out = expanded; stream.avail_out = (uInt)expected;
        int code = inflate(&stream,Z_FINISH); size_t count = stream.total_out;
        bool complete = code == Z_STREAM_END && stream.avail_in == 0u && count && (!exact || count == expected);
        (void)inflateEnd(&stream); if (!complete || memory.status != CLEARTTY_OK) goto done;
        raw = expanded; length = count;
    }
    if (format == 100u) {
        static const uint8_t signature[8] = {137,80,78,71,13,10,26,10};
        if (length < 24u || memcmp(raw,signature,8u) || memcmp(raw+12u,"IHDR",4u)) goto done;
        width = png_u32(raw+16u); height = png_u32(raw+20u);
        /* Preserve Kitty's existing invalid-dimension status contract. */
        if (!width || !height || width > CLEARTTY_IMAGE_MAX_DIMENSION || height > CLEARTTY_IMAGE_MAX_DIMENSION || (uint64_t)width*height*4u > CLEARTTY_IMAGE_MAX_BYTES) goto done;
        status = raster_decode(allocator, vstr_from_buf((const char *)raw,length),false,CLEARTTY_IMAGE_MAX_BYTES,&output,&width,&height);
        if (status == CLEARTTY_OK) { *pixels = output; *out_width = width; *out_height = height; }
        goto done;
    } else if (format != 24u && format != 32u) goto done;
    else if (length != (size_t)width * height * (format == 24u ? 3u : 4u)) goto done;
    bytes = (size_t)width * height * 4u;
    void *storage = NULL; size_t allocated;
    status = array_allocate(allocator, bytes, 1u, &storage, &allocated);
    if (status != CLEARTTY_OK) goto done;
    output = storage;
    for (size_t i = 0u; i < (size_t)width * height; ++i) {
        size_t source = i * (format == 24u ? 3u : 4u);
        memcpy(output + i * 4u, raw + source, 3u);
        output[i * 4u + 3u] = format == 24u ? 255u : raw[source + 3u];
    }
    *pixels = output; *out_width = width; *out_height = height; status = CLEARTTY_OK;
done:
    if (memory.status != CLEARTTY_OK) status = memory.status;
    if (memory.bytes != 0u) abort();
    if (expanded != NULL) allocator.deallocate(allocator.context, expanded, expanded_bytes);
    return status;
}

static uint32_t png_u32(const uint8_t *p) { return (uint32_t)p[0]*16777216u+(uint32_t)p[1]*65536u+(uint32_t)p[2]*256u+p[3]; }
static bool png_tag(const uint8_t *p,const char *tag) { return memcmp(p,tag,4u) == 0; }
static cleartty_status png_complete(vstr input,uint32_t *width,uint32_t *height) {
    static const uint8_t signature[] = {137,80,78,71,13,10,26,10};
    const uint8_t *p = (const uint8_t *)input.data; size_t at = 8u; unsigned color = 0u,palette_entries = 0u;
    bool header = false,palette = false,transparency = false,data = false,closed = false; uint64_t data_bytes = 0u;
    if (input.len < 8u || memcmp(p,signature,8u)) return CLEARTTY_INVALID_DATA;
    while (at < input.len) {
        if (input.len-at < 12u) return CLEARTTY_INVALID_DATA;
        uint32_t size = png_u32(p+at); const uint8_t *tag = p+at+4u,*body = tag+4u;
        if ((uint64_t)size+12u > input.len-at || size > INT_MAX) return CLEARTTY_INVALID_DATA;
        for (unsigned i = 0; i < 4u; ++i) if (!((tag[i] >= 'A' && tag[i] <= 'Z') || (tag[i] >= 'a' && tag[i] <= 'z'))) return CLEARTTY_INVALID_DATA;
        if (tag[2]&32u) return CLEARTTY_INVALID_DATA;
        uLong crc = crc32(0,tag,4u); crc = crc32(crc,body,size);
        if ((uint32_t)crc != png_u32(body+size)) return CLEARTTY_INVALID_DATA;
        if (!header && !png_tag(tag,"IHDR")) return CLEARTTY_INVALID_DATA;
        if (png_tag(tag,"IHDR")) {
            if (header || size != 13u) return CLEARTTY_INVALID_DATA;
            *width = png_u32(body); *height = png_u32(body+4u); color = body[9]; header = true;
        } else if (png_tag(tag,"PLTE")) {
            if (palette || transparency || data || !size || size > 768u || size%3u || color == 0u || color == 4u) return CLEARTTY_INVALID_DATA;
            palette = true; palette_entries = size/3u;
        } else if (png_tag(tag,"tRNS")) {
            if (transparency || data || (color == 0u ? size != 2u : color == 2u ? size != 6u : color == 3u ? !palette || !size || size > palette_entries : true)) return CLEARTTY_INVALID_DATA;
            transparency = true;
        } else if (png_tag(tag,"IDAT")) {
            if (closed || (color == 3u && !palette)) return CLEARTTY_INVALID_DATA;
            data = true; data_bytes += size;
        } else {
            if (data) closed = true;
            if (png_tag(tag,"IEND")) return size == 0u && data_bytes && at+12u == input.len ? CLEARTTY_OK : CLEARTTY_INVALID_DATA;
            if (!(tag[0]&32u) || png_tag(tag,"acTL") || png_tag(tag,"fcTL") || png_tag(tag,"fdAT")) return CLEARTTY_INVALID_DATA;
        }
        at += (size_t)size+12u;
    }
    return CLEARTTY_INVALID_DATA;
}
typedef struct jpeg_decode {
    struct jpeg_decompress_struct image;
    struct jpeg_error_mgr error;
    struct jpeg_progress_mgr progress;
    codec_memory memory;
    jmp_buf *jump;
    uint8_t *pixels;
    size_t pixel_bytes;
    cleartty_status status;
    bool created;
} jpeg_decode;
static void *jpeg_storage_allocate(void *context,size_t bytes) {
    return codec_alloc(context,bytes);
}
static void jpeg_storage_deallocate(void *context,void *storage,size_t bytes) {
    (void)bytes; /* The shared codec prefix owns the exact selected extent. */
    codec_free(context,storage);
}
static void jpeg_failure(j_common_ptr image) {
    jpeg_decode *o = image->client_data;
    if (o->error.msg_code == JERR_OUT_OF_MEMORY) o->status = CLEARTTY_OUT_OF_MEMORY;
    else if (o->error.msg_code == JERR_NO_BACKING_STORE) o->status = CLEARTTY_CAPACITY_EXCEEDED;
    longjmp(*o->jump,1);
}
static void jpeg_message(j_common_ptr image,int level) { if (level < 0) jpeg_failure(image); }
static void jpeg_progress(j_common_ptr image) {
    jpeg_decode *o = image->client_data;
    if (o->image.input_scan_number > 64) { o->status = CLEARTTY_CAPACITY_EXCEEDED; longjmp(*o->jump,1); }
}
static cleartty_status raster_size(uint32_t width,uint32_t height,size_t max_bytes) {
    if (!width || !height) return CLEARTTY_INVALID_DATA;
    if (width > CLEARTTY_IMAGE_MAX_DIMENSION || height > CLEARTTY_IMAGE_MAX_DIMENSION || (uint64_t)width*height*4u > CLEARTTY_IMAGE_MAX_BYTES || (uint64_t)width*height*4u > max_bytes) return CLEARTTY_CAPACITY_EXCEEDED;
    return CLEARTTY_OK;
}
static cleartty_status jpeg_raster(stl_allocator allocator,vstr input,size_t max_bytes,uint8_t **pixels,uint32_t *width,uint32_t *height) {
    void *owner = NULL; size_t owner_bytes;
    cleartty_status admission = array_allocate(allocator, 1u, sizeof(jpeg_decode), &owner, &owner_bytes);
    if (admission != CLEARTTY_OK) return admission;
    jpeg_decode *o = owner;
    void *jump = NULL; size_t jump_bytes;
    admission = array_allocate(allocator, 1u, sizeof(*o->jump), &jump, &jump_bytes);
    if (admission != CLEARTTY_OK) { allocator.deallocate(allocator.context, o, owner_bytes); return admission; }
    o->jump = jump;
    o->memory.allocator=allocator;
    o->status = CLEARTTY_INVALID_DATA; o->image.err = jpeg_std_error(&o->error); o->image.client_data = o;
    o->error.error_exit = jpeg_failure; o->error.emit_message = jpeg_message;
    if (setjmp(*o->jump)) goto cleanup;
    const struct jpeg_instance_allocator memory={&o->memory,jpeg_storage_allocate,jpeg_storage_deallocate};
    o->created = true;
    jpeg_CreateDecompressWithAllocator(&o->image,JPEG_LIB_VERSION,sizeof(o->image),&memory);
    o->image.mem->max_memory_to_use = CODEC_SCRATCH_BYTES;
    o->progress.progress_monitor = jpeg_progress; o->image.progress = &o->progress;
    jpeg_mem_src(&o->image,(const unsigned char *)input.data,(unsigned long)input.len);
    if (jpeg_read_header(&o->image,TRUE) != JPEG_HEADER_OK || o->image.data_precision != 8 ||
        (o->image.jpeg_color_space != JCS_GRAYSCALE && o->image.jpeg_color_space != JCS_RGB && o->image.jpeg_color_space != JCS_YCbCr)) goto cleanup;
    cleartty_status status = raster_size(o->image.image_width,o->image.image_height,max_bytes); if (status != CLEARTTY_OK) { o->status = status; goto cleanup; }
    o->image.out_color_space = JCS_EXT_RGBA;
    if (!jpeg_start_decompress(&o->image) || o->image.output_components != 4) goto cleanup;
    size_t stride = (size_t)o->image.output_width*4u; void *storage = NULL;
    status = array_allocate(allocator, stride, o->image.output_height, &storage, &o->pixel_bytes);
    if (status != CLEARTTY_OK) { o->status = status; goto cleanup; }
    o->pixels = storage;
    while (o->image.output_scanline < o->image.output_height) {
        JSAMPROW row = o->pixels+(size_t)o->image.output_scanline*stride;
        if (jpeg_read_scanlines(&o->image,&row,1u) != 1u) goto cleanup;
    }
    if (!jpeg_finish_decompress(&o->image) || o->image.src->bytes_in_buffer) goto cleanup;
    *pixels = o->pixels; *width = o->image.output_width; *height = o->image.output_height; o->pixels = NULL; o->status = CLEARTTY_OK;
cleanup:
    if (o->created) jpeg_destroy_decompress(&o->image);
    if (o->memory.bytes!=0u) abort();
    cleartty_status result = o->memory.status!=CLEARTTY_OK ? o->memory.status : o->status;
    if (o->pixels != NULL) allocator.deallocate(allocator.context, o->pixels, o->pixel_bytes);
    allocator.deallocate(allocator.context, o->jump, jump_bytes);
    allocator.deallocate(allocator.context, o, owner_bytes); return result;
}
typedef struct png_decode {
    png_structp image;
    png_infop info;
    codec_memory memory;
    cleartty_status status;
    vstr input;
    size_t offset, pixel_bytes;
    uint8_t *pixels, *indices;
    png_bytep *rows;
} png_decode;
static void png_failure(png_structp image,png_const_charp message) { (void)message; png_longjmp(image,1); }
static png_voidp png_allocate(png_structp image,png_alloc_size_t bytes) { return codec_alloc(png_get_mem_ptr(image), bytes); }
static void png_release(png_structp image,png_voidp pointer) { codec_free(png_get_mem_ptr(image), pointer); }
static void png_bytes(png_structp image,png_bytep out,png_size_t bytes) {
    png_decode *o = png_get_io_ptr(image);
    if (bytes > o->input.len-o->offset) png_error(image,"truncated memory PNG");
    memcpy(out,o->input.data+o->offset,bytes); o->offset += bytes;
}
static cleartty_status png_raster(stl_allocator allocator,vstr input,uint32_t width,uint32_t height,uint8_t **pixels) {
    void *owner = NULL; size_t owner_bytes;
    cleartty_status admission = array_allocate(allocator, 1u, sizeof(png_decode), &owner, &owner_bytes);
    if (admission != CLEARTTY_OK) return admission;
    png_decode *o = owner;
    o->input = input; o->status = CLEARTTY_INVALID_DATA; o->memory.allocator = allocator;
    o->image = png_create_read_struct_2(PNG_LIBPNG_VER_STRING,NULL,png_failure,png_failure,&o->memory,png_allocate,png_release);
    if (!o->image) { o->status = CLEARTTY_OUT_OF_MEMORY; goto cleanup; }
    if (setjmp(png_jmpbuf(o->image))) goto cleanup;
    o->info = png_create_info_struct(o->image); if (!o->info) { o->status = CLEARTTY_OUT_OF_MEMORY; goto cleanup; }
    png_set_read_fn(o->image,o,png_bytes); png_set_crc_action(o->image,PNG_CRC_ERROR_QUIT,PNG_CRC_ERROR_QUIT);
    png_set_user_limits(o->image,CLEARTTY_IMAGE_MAX_DIMENSION,CLEARTTY_IMAGE_MAX_DIMENSION); png_set_check_for_invalid_index(o->image,1);
    png_read_info(o->image,o->info);
    if (png_get_image_width(o->image,o->info) != width || png_get_image_height(o->image,o->info) != height) goto cleanup;
    int color = png_get_color_type(o->image,o->info),depth = png_get_bit_depth(o->image,o->info);
    bool indexed = color == PNG_COLOR_TYPE_PALETTE;
    if (indexed) png_set_packing(o->image);
    else {
        png_set_expand(o->image); if (depth == 16) png_set_strip_16(o->image);
        if (color == PNG_COLOR_TYPE_GRAY || color == PNG_COLOR_TYPE_GRAY_ALPHA) png_set_gray_to_rgb(o->image);
        if (!(color&PNG_COLOR_MASK_ALPHA) && !png_get_valid(o->image,o->info,PNG_INFO_tRNS)) png_set_add_alpha(o->image,255u,PNG_FILLER_AFTER);
    }
    (void)png_set_interlace_handling(o->image); png_read_update_info(o->image,o->info);
    if (png_get_rowbytes(o->image,o->info) != (size_t)width*(indexed ? 1u : 4u) || png_get_channels(o->image,o->info) != (indexed ? 1 : 4)) goto cleanup;
    void *storage = NULL;
    cleartty_status allocated = array_allocate(allocator, (size_t)width*height, 4u, &storage, &o->pixel_bytes);
    if (allocated != CLEARTTY_OK) { o->status = allocated; goto cleanup; }
    o->pixels = storage; o->rows = codec_alloc(&o->memory, (size_t)height*sizeof(*o->rows));
    if (!o->rows) { o->status = CLEARTTY_OUT_OF_MEMORY; goto cleanup; }
    if (indexed) { o->indices = codec_alloc(&o->memory, (size_t)width*height); if (!o->indices) { o->status = o->memory.status; goto cleanup; } }
    for (unsigned y = 0; y < height; ++y) o->rows[y] = indexed ? o->indices+(size_t)y*width : o->pixels+(size_t)y*width*4u;
    png_read_image(o->image,o->rows); png_read_end(o->image,o->info);
    if (o->offset != input.len) goto cleanup;
    if (indexed) {
        png_colorp palette = NULL; png_bytep alpha = NULL; int entries = 0,alphas = 0;
        if (!png_get_PLTE(o->image,o->info,&palette,&entries) || entries <= 0 || entries > (1<<depth)) goto cleanup;
        (void)png_get_tRNS(o->image,o->info,&alpha,&alphas,NULL);
        for (size_t i = 0; i < (size_t)width*height; ++i) {
            unsigned index = o->indices[i]; if (index >= (unsigned)entries) goto cleanup;
            o->pixels[i*4u] = palette[index].red; o->pixels[i*4u+1u] = palette[index].green; o->pixels[i*4u+2u] = palette[index].blue; o->pixels[i*4u+3u] = index < (unsigned)alphas ? alpha[index] : 255u;
        }
    }
    if (o->memory.status != CLEARTTY_OK) goto cleanup;
    *pixels = o->pixels; o->pixels = NULL; o->status = CLEARTTY_OK;
cleanup:
    png_destroy_read_struct(&o->image,&o->info,NULL);
    codec_free(&o->memory, o->rows); codec_free(&o->memory, o->indices);
    if (o->memory.bytes != 0u) abort();
    cleartty_status result = o->memory.status != CLEARTTY_OK ? o->memory.status : o->status;
    if (o->pixels != NULL) allocator.deallocate(allocator.context, o->pixels, o->pixel_bytes);
    allocator.deallocate(allocator.context, o, owner_bytes); return result;
}

cleartty_status raster_decode(stl_allocator allocator, vstr input,bool jpeg,size_t max_bytes,uint8_t **pixels,uint32_t *width,uint32_t *height) {
    if (!allocator_valid(allocator)) return CLEARTTY_INVALID_ARGUMENT;
    if (!vstr_is_valid(input) || !input.len) return CLEARTTY_INVALID_DATA;
    if (input.len > CLEARTTY_IMAGE_MAX_SOURCE_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (jpeg) return jpeg_raster(allocator,input,max_bytes,pixels,width,height);
    uint32_t w = 0u,h = 0u; cleartty_status status = png_complete(input,&w,&h); if (status != CLEARTTY_OK) return status;
    status = raster_size(w,h,max_bytes); if (status != CLEARTTY_OK) return status;
    uint8_t *decoded = NULL; status = png_raster(allocator,input,w,h,&decoded);
    if (status == CLEARTTY_OK) { *pixels = decoded; *width = w; *height = h; }
    return status;
}

cleartty_status image_decode(stl_allocator allocator, vstr encoded, uint32_t format, uint32_t width,
    uint32_t height, bool compressed, uint32_t decompressed_size,
    uint8_t **pixels, uint32_t *out_width, uint32_t *out_height) {
    if (!allocator_valid(allocator)) return CLEARTTY_INVALID_ARGUMENT;
    if (!vstr_is_valid(encoded) || encoded.len == 0u || memchr(encoded.data, 0, encoded.len) != NULL ||
        (format == 100u && compressed && decompressed_size == 0u)) return CLEARTTY_INVALID_DATA;
    base64_payload decoded={0};
    cleartty_status status=base64_decode(allocator,encoded,CLEARTTY_IMAGE_MAX_SOURCE_BYTES,&decoded);
    if (status!=CLEARTTY_OK) return status;
    status = image_decode_bytes(allocator, decoded.bytes,
        format, width, height, compressed, decompressed_size, pixels, out_width, out_height);
    base64_payload_destroy(&decoded); return status;
}
