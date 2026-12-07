#include "image_sender.h"
#include "image_codec.h"
#include "allocation_internal.h"
#include "kitty_osc.h"
#include <core/base64.h>
#include <core/fmt.h>
#include <string.h>

gty_status gty_image_send_kitty(stl_allocator allocator, vstr image,
    uint32_t columns, uint32_t rows, gty_image_carrier carrier,
    gty_image_write_fn write, void *context) {
    if (!gty_allocator_valid(allocator) || !vstr_is_valid(image) || write == NULL ||
        columns > 4096u || rows > 4096u ||
        (carrier != GTY_IMAGE_APC && carrier != GTY_IMAGE_OSC)) return GTY_INVALID_ARGUMENT;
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
    enum { RAW_CHUNK = 3072, BASE64_CHUNK = 4096,
           HEADER_BYTES = sizeof("\x1b]" GTY_KITTY_OSC_PREFIX "a=T,f=32,s=4294967295,v=4294967295,c=4096,r=4096,C=1,q=2,m=1;") };
    const char *start = carrier == GTY_IMAGE_OSC ? "\x1b]" GTY_KITTY_OSC_PREFIX : "\x1b_G";
    vstr end = vstr_from_cstr(carrier == GTY_IMAGE_OSC ? "\x07" : "\x1b\\");
    char packet[HEADER_BYTES + BASE64_CHUNK + 2u];
    for (size_t offset = 0u; offset < bytes;) {
        size_t count = bytes-offset;
        if (count > RAW_CHUNK) count = RAW_CHUNK;
        unsigned more = offset+count < bytes ? 1u : 0u;
        int header = offset == 0u ? fmt(packet,HEADER_BYTES,"{}a=T,f=32,s={},v={},c={},r={},C=1,q=2,m={};",
            start,width,height,columns,rows,more) : fmt(packet,HEADER_BYTES,"{}m={};",start,more);
        if (header <= 0 || header >= HEADER_BYTES) { status = GTY_INVALID_STATE; break; }
        if (tn_base64_encode_buf_ex(pixels+offset,count,packet+header,BASE64_CHUNK+1u) != TN_BASE64_OK) {
            status = GTY_DEPENDENCY_ERROR;
            break;
        }
        size_t length = (size_t)header + ((count+2u)/3u)*4u;
        memcpy(packet+length,end.data,end.len);
        status = write(context,vstr_from_buf(packet,length+end.len));
        if (status != GTY_OK) break;
        offset += count;
    }
    allocator.deallocate(allocator.context, pixels, bytes);
    return status;
}
