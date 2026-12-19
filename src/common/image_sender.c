#include "image_sender.h"
#include "image_codec.h"
#include "allocation_internal.h"
#include "kitty_osc.h"
#include <core/base64.h>
#include <core/fmt.h>
#include <string.h>

cleartty_status image_send_kitty(stl_allocator allocator, vstr image,
    uint32_t columns, uint32_t rows, image_carrier carrier, bool behind_text,
    image_write_fn write, void *context) {
    if (!allocator_valid(allocator) || !vstr_is_valid(image) || write == NULL ||
        columns > 4096u || rows > 4096u ||
        (carrier != IMAGE_APC && carrier != IMAGE_OSC)) return CLEARTTY_INVALID_ARGUMENT;
    const unsigned char png[] = {137,80,78,71,13,10,26,10};
    bool jpeg = image.len >= 2u && (unsigned char)image.data[0] == 255u &&
        (unsigned char)image.data[1] == 216u;
    if (!jpeg && (image.len < sizeof(png) || memcmp(image.data, png, sizeof(png)) != 0))
        return CLEARTTY_INVALID_DATA;
    uint8_t *pixels = NULL; uint32_t width = 0u, height = 0u;
    cleartty_status status = raster_decode(allocator, image, jpeg, CLEARTTY_IMAGE_MAX_BYTES,
        &pixels, &width, &height);
    if (status != CLEARTTY_OK) return status;
    const size_t bytes = (size_t)width*height*4u;
    enum { RAW_CHUNK = 3072, BASE64_CHUNK = 4096,
           HEADER_BYTES = sizeof("\x1b]" KITTY_OSC_PREFIX "a=T,f=32,s=4294967295,v=4294967295,c=4096,r=4096,z=-1,C=1,q=2,m=1;") };
    const char *start = carrier == IMAGE_OSC ? "\x1b]" KITTY_OSC_PREFIX : "\x1b_G";
    vstr end = vstr_from_cstr(carrier == IMAGE_OSC ? "\x07" : "\x1b\\");
    char packet[HEADER_BYTES + BASE64_CHUNK + 2u];
    for (size_t offset = 0u; offset < bytes;) {
        size_t count = bytes-offset;
        if (count > RAW_CHUNK) count = RAW_CHUNK;
        unsigned more = offset+count < bytes ? 1u : 0u;
        int header = offset == 0u ? fmt(packet,HEADER_BYTES,"{}a=T,f=32,s={},v={},c={},r={},{}C=1,q=2,m={};",
            start,width,height,columns,rows,behind_text ? "z=-1," : "",more) : fmt(packet,HEADER_BYTES,"{}m={};",start,more);
        if (header <= 0 || header >= HEADER_BYTES) { status = CLEARTTY_INVALID_STATE; break; }
        if (tn_base64_encode_buf_ex(pixels+offset,count,packet+header,BASE64_CHUNK+1u) != TN_BASE64_OK) {
            status = CLEARTTY_DEPENDENCY_ERROR;
            break;
        }
        size_t length = (size_t)header + ((count+2u)/3u)*4u;
        memcpy(packet+length,end.data,end.len);
        status = write(context,vstr_from_buf(packet,length+end.len));
        if (status != CLEARTTY_OK) break;
        offset += count;
    }
    allocator.deallocate(allocator.context, pixels, bytes);
    return status;
}
