#include "image_sender.h"
#include "image_codec.h"
#include "allocation_internal.h"
#include <core/base64.h>
#include <core/fmt.h>
#include <string.h>

gty_status gty_image_send_kitty(stl_allocator allocator, vstr image,
    uint32_t columns, uint32_t rows, gty_image_write_fn write, void *context) {
    if (!gty_allocator_valid(allocator) || !vstr_is_valid(image) || write == NULL ||
        columns > 4096u || rows > 4096u) return GTY_INVALID_ARGUMENT;
    const unsigned char png[] = {137,80,78,71,13,10,26,10};
    bool jpeg = image.len >= 2u && (unsigned char)image.data[0] == 255u &&
        (unsigned char)image.data[1] == 216u;
    if (!jpeg && (image.len < sizeof(png) || memcmp(image.data, png, sizeof(png)) != 0))
        return GTY_INVALID_DATA;
    uint8_t *pixels = NULL; uint32_t width = 0u, height = 0u;
    gty_status status = gty_raster_decode(allocator, image, jpeg, GTY_IMAGE_MAX_BYTES,
        &pixels, &width, &height);
    if (status != GTY_OK) return status;
    const size_t bytes = (size_t)width*height*4u;
    enum { RAW_CHUNK = 3072, BASE64_CHUNK = 4096 };
    /* Exact worst-case uint32 pixel/cell control fields; borrowed by each
     * synchronous write, with no retained or heap-built header owner. */
    char header[sizeof("\x1b_Ga=T,f=32,s=4294967295,v=4294967295,c=4096,r=4096,C=1,q=2,m=1;")];
    int header_length=fmt(header,sizeof(header),"\x1b_Ga=T,f=32,s={},v={},c={},r={},C=1,q=2,m={};",
        width,height,columns,rows,bytes>RAW_CHUNK?1u:0u);
    if (header_length<=0 || (size_t)header_length>=sizeof(header)) { status=GTY_INVALID_STATE; goto done; }
    for (size_t offset = 0u; offset < bytes;) {
        size_t count = bytes-offset;
        if (count > RAW_CHUNK) count = RAW_CHUNK;
        /* A fixed-size vendor encode destination, not a string-building path. */
        char encoded[BASE64_CHUNK+1];
        tn_base64_error_t encoded_status = tn_base64_encode_buf_ex(pixels+offset, count,
            encoded, sizeof(encoded));
        if (encoded_status != TN_BASE64_OK) { status = GTY_DEPENDENCY_ERROR; break; }
        vstr prefix = offset == 0u ? vstr_from_buf(header,(size_t)header_length) :
            vstr_from_cstr(offset+count < bytes ? "\x1b_Gm=1;" : "\x1b_Gm=0;");
        status = write(context, prefix);
        if (status == GTY_OK) status = write(context, vstr_from_buf(encoded, ((count+2u)/3u)*4u));
        if (status == GTY_OK) status = write(context, vstr_from_cstr("\x1b\\"));
        if (status != GTY_OK) break;
        offset += count;
    }
done:
    allocator.deallocate(allocator.context, pixels, bytes);
    return status;
}
