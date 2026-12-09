#include "../src/common/image_codec.h"
#include "raster_fixture.h"
#include <tinytest.h>
#include <string.h>
#include "allocation_fixture.h"

suite("strict shared embedded raster codec") {
    static tstr encoded; static uint8_t *pixels; static uint32_t width, height;
    after_each() { tstr_free(encoded); encoded = NULL; if (pixels != NULL) { stl_allocator allocator = cleartty_heap_allocator(); allocator.deallocate(allocator.context, pixels, (size_t)width*height*4u); pixels = NULL; } }
    it("establishes authored PNG source scanlines independently of raster color conversion") {
        uint8_t bytes[18]; uLongf length = sizeof(bytes); check_equal(uncompress(bytes,&length,test_raster_png+41u,22u),Z_OK); check_equal(length,(uLongf)sizeof(bytes));
        const uint8_t expected[] = {0,255,0,0,255,0,255,0,128,0,0,0,255,255,255,0,0,0}; check_equal(bytes,expected,sizeof(expected));
    }
    for (unsigned fault = 0; fault < 4u; ++fault) {
    it("enforces zlib checksum and complete stream boundaries on Kitty raw data fault=%u",fault) {
        const uint8_t original[] = {20,40,60,128}; uint8_t compressed[64]; uLongf length = sizeof(compressed); check_equal(compress2(compressed,&length,original,sizeof(original),9),Z_OK);
        if (fault == 1u) compressed[length-1u] ^= 1u; else if (fault == 2u) compressed[length++] = 'x'; else if (fault == 3u) --length;
        width = 7u; height = 9u; check_equal(image_decode_bytes(cleartty_heap_allocator(), vstr_from_buf((const char *)compressed,length),32u,1u,1u,true,0u,&pixels,&width,&height),fault ? CLEARTTY_INVALID_DATA : CLEARTTY_OK);
        if (fault) { check_null(pixels); check_equal(width,7u); check_equal(height,9u); } else { check_equal(pixels,original,sizeof(original)); check_equal(width,1u); check_equal(height,1u); }
    }
    }
    for (unsigned corrupt = 0; corrupt < 2u; ++corrupt) {
    it("routes Kitty PNG through the same strict CRC boundary corrupt=%u",corrupt) {
        encoded = tstr_new_len(test_raster_png,sizeof(test_raster_png)); check_not_null(encoded); if (corrupt) encoded[29] ^= 1; width = 7u; height = 9u;
        check_equal(image_decode_bytes(cleartty_heap_allocator(), tstr_to_v(encoded),100u,0u,0u,false,0u,&pixels,&width,&height),corrupt ? CLEARTTY_INVALID_DATA : CLEARTTY_OK);
        if (corrupt) { check_null(pixels); check_equal(width,7u); check_equal(height,9u); } else { check_equal(width,2u); check_equal(height,2u); }
    }
    }
    for (unsigned channel = 0; channel < 16u; ++channel) {
    it("decodes authored PNG RGBA without premultiplying source channel=%u",channel) {
        width = 0u; height = 0u; check_equal(raster_decode(cleartty_heap_allocator(), vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,16u,&pixels,&width,&height),CLEARTTY_OK); check_equal(width,2u); check_equal(height,2u);
        const uint8_t expected[] = {255,0,0,255,0,255,0,128,0,0,255,255,255,0,0,0}; check_equal(pixels[channel],expected[channel]);
    }
    }
    for (unsigned progressive = 0; progressive < 2u; ++progressive) {
    it("decodes known constant-gray JPEG baseline/progressive with strict warnings progressive=%u",progressive) {
        encoded = test_raster_jpeg(progressive != 0u); check_not_null(encoded); width = 0u; height = 0u;
        check_equal(raster_decode(cleartty_heap_allocator(), tstr_to_v(encoded),true,16u,&pixels,&width,&height),CLEARTTY_OK); check_equal(width,2u); check_equal(height,2u); for (unsigned i = 0; i < 4u; ++i) { const uint8_t gray[] = {128,128,128,255}; check_equal(pixels+i*4u,gray,4u); }
    }
    }
    for (unsigned invalid = 0; invalid < 2u; ++invalid) {
    it("validates indexed PNG samples against their palette rather than emitting replacement colors invalid=%u",invalid) {
        encoded = test_raster_palette(invalid != 0u); check_not_null(encoded); width = 7u; height = 9u;
        check_equal(raster_decode(cleartty_heap_allocator(), tstr_to_v(encoded),false,16u,&pixels,&width,&height),invalid ? CLEARTTY_INVALID_DATA : CLEARTTY_OK);
        if (invalid) { check_null(pixels); check_equal(width,7u); check_equal(height,9u); } else { const uint8_t red[] = {255,0,0,255}; check_equal(width,1u); check_equal(height,1u); check_equal(pixels,red,4u); }
    }
    }
    it("rejects excessive PNG dimensions from a CRC-valid header before pixel allocation") {
        encoded = tstr_new_len(test_raster_png,sizeof(test_raster_png)); check_not_null(encoded); test_raster_u32((uint8_t *)encoded+16u,4097u); test_raster_crc((uint8_t *)encoded+12u,13u); width = 7u; height = 9u;
        check_equal(raster_decode(cleartty_heap_allocator(), tstr_to_v(encoded),false,SIZE_MAX,&pixels,&width,&height),CLEARTTY_CAPACITY_EXCEEDED); check_null(pixels); check_equal(width,7u); check_equal(height,9u);
    }
    for (unsigned jpeg = 0; jpeg < 2u; ++jpeg) {
    it("enforces caller ownership capacity before output publication jpeg=%u",jpeg) {
        encoded = jpeg ? test_raster_jpeg(false) : tstr_new_len(test_raster_png,sizeof(test_raster_png)); check_not_null(encoded); width = 7u; height = 9u;
        check_equal(raster_decode(cleartty_heap_allocator(), tstr_to_v(encoded),jpeg != 0u,15u,&pixels,&width,&height),CLEARTTY_CAPACITY_EXCEEDED); check_null(pixels); check_equal(width,7u); check_equal(height,9u);
    }
    }
    for (unsigned fault = 0; fault < 5u; ++fault) {
    it("rejects PNG CRC/truncation/trailing/order/animation without mutating outputs fault=%u",fault) {
        encoded = tstr_new_len(test_raster_png,sizeof(test_raster_png)); check_not_null(encoded); vstr input = tstr_to_v(encoded);
        if (fault == 0u) encoded[29] ^= 1; else if (fault == 1u) --input.len; else if (fault == 2u) { encoded = tstr_cat_len(encoded,"x",1u); check_not_null(encoded); input = tstr_to_v(encoded); }
        else if (fault == 3u) { encoded[12] = 'X'; test_raster_crc((uint8_t *)encoded+12u,13u); }
        else { const char chunk[20] = {0}; size_t old = tstr_len(encoded); encoded = tstr_cat_len(encoded,chunk,sizeof(chunk)); check_not_null(encoded); memmove(encoded+53u,encoded+33u,old-33u); uint8_t *p = (uint8_t *)encoded+33u; test_raster_u32(p,8u); memcpy(p+4u,"acTL",4u); test_raster_u32(p+8u,1u); test_raster_u32(p+12u,0u); test_raster_crc(p+4u,8u); input = tstr_to_v(encoded); }
        width = 7u; height = 9u; check_equal(raster_decode(cleartty_heap_allocator(), input,false,16u,&pixels,&width,&height),CLEARTTY_INVALID_DATA); check_null(pixels); check_equal(width,7u); check_equal(height,9u);
    }
    }
    for (unsigned fault = 0; fault < 3u; ++fault) {
    it("fails truncated/trailing/corrupt JPEG rather than returning partial pixels fault=%u",fault) {
        encoded = test_raster_jpeg(false); check_not_null(encoded); vstr input = tstr_to_v(encoded);
        if (fault == 0u) input.len -= 2u; else if (fault == 1u) { encoded = tstr_cat_len(encoded,"x",1u); check_not_null(encoded); input = tstr_to_v(encoded); } else encoded[0] = 0;
        width = 7u; height = 9u; check_equal(raster_decode(cleartty_heap_allocator(), input,true,16u,&pixels,&width,&height),CLEARTTY_INVALID_DATA); check_null(pixels); check_equal(width,7u); check_equal(height,9u);
    }
    }
    it("rejects a valid128-scan progressive JPEG at the64-scan work boundary") {
        encoded = test_raster_jpeg(2u); check_not_null(encoded); width = 7u; height = 9u; check_equal(raster_decode(cleartty_heap_allocator(), tstr_to_v(encoded),true,16u,&pixels,&width,&height),CLEARTTY_CAPACITY_EXCEEDED); check_null(pixels); check_equal(width,7u); check_equal(height,9u);
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("admits exactly64 JPEG scans and rejects scan65 without publication excess=%u",excess) {
        encoded = test_raster_jpeg(3u+excess); check_not_null(encoded); width = 7u; height = 9u; check_equal(raster_decode(cleartty_heap_allocator(), tstr_to_v(encoded),true,16u,&pixels,&width,&height),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK);
        if (excess) { check_null(pixels); check_equal(width,7u); check_equal(height,9u); } else { check_equal(width,2u); check_equal(height,2u); }
    }
    }
}

/* Inputs are authored independently of decode. Small compressed fixture bytes
 * are not product staging storage; only codec allocations use the probe. */
static tstr selected_codec_input(unsigned kind) {
    static const uint8_t red[] = {255u, 0u, 0u, 255u};
    if (kind == 0u) return tstr_new_len(red, sizeof(red));
    if (kind == 3u) return tstr_new_len(test_raster_png, sizeof(test_raster_png));
    if (kind == 4u) return test_raster_palette(false);
    if (kind >= 6u) return test_raster_jpeg(kind == 7u);
    const uint8_t *source = kind == 5u ? test_raster_png : red;
    size_t size = kind == 5u ? sizeof(test_raster_png) : kind == 1u ? 3u : sizeof(red);
    uint8_t compressed[256]; uLongf count = sizeof(compressed);
    if (compress2(compressed, &count, source, (uLong)size, 9) != Z_OK) return NULL;
    return tstr_new_len(compressed, count);
}
static cleartty_status selected_codec_decode(unsigned kind, stl_allocator allocator, vstr bytes,
    uint8_t **pixels, uint32_t *width, uint32_t *height) {
    if (kind >= 3u && kind != 5u)
        return raster_decode(allocator, bytes, kind >= 6u, 16u, pixels, width, height);
    uint32_t format = kind == 5u ? 100u : kind == 1u ? 24u : 32u;
    return image_decode_bytes(allocator, bytes, format, 1u, 1u, kind != 0u,
        kind == 5u ? (uint32_t)sizeof(test_raster_png) : 0u, pixels, width, height);
}

typedef struct nested_codec_probe {
    allocation_probe outer, inner;
    bool entered,jpeg;
    vstr jpeg_input;
    cleartty_status status;
    uint8_t *pixels, *outer_pixels;
    uint32_t width, height, outer_width, outer_height;
} nested_codec_probe;
static stl_status nested_codec_allocate(void *self, size_t bytes, void **out) {
    nested_codec_probe *probe = self;
    stl_status status = allocation_probe_allocate(&probe->outer, bytes, out);
    /* Nest while a real outer library block is admitted (PNG third, JPEG fourth). */
    if (status == STL_OK && probe->outer.calls == (probe->jpeg ? 4u : 3u) && !probe->entered) {
        probe->entered = true;
        probe->status = raster_decode(allocation_probe_allocator(&probe->inner),
            probe->jpeg ? probe->jpeg_input : vstr_from_buf((const char *)test_raster_png, sizeof(test_raster_png)), probe->jpeg, 16u,
            &probe->pixels, &probe->width, &probe->height);
    }
    return status;
}
static void nested_codec_deallocate(void *self, void *data, size_t bytes) {
    nested_codec_probe *probe = self; allocation_probe_deallocate(&probe->outer, data, bytes);
}

suite("selected codec scratch and output ownership") {
    static allocation_probe probe;
    static tstr input;
    static uint8_t *pixels;
    static uint32_t width, height;
    static nested_codec_probe nested;
    before_each() {
        probe = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        nested = (nested_codec_probe){0}; nested.outer = nested.inner = probe;
        width = 7u; height = 9u;
    }
    after_each() {
        if (nested.pixels != NULL) {
            stl_allocator allocator = allocation_probe_allocator(&nested.inner);
            allocator.deallocate(allocator.context, nested.pixels, (size_t)nested.width*nested.height*4u);
            nested.pixels = NULL;
        }
        if (nested.outer_pixels != NULL) {
            nested_codec_deallocate(&nested, nested.outer_pixels, (size_t)nested.outer_width*nested.outer_height*4u);
            nested.outer_pixels = NULL;
        }
        check_equal(nested.inner.used, (size_t)0u);
        check_equal(nested.outer.used, (size_t)0u);
        if (pixels != NULL) {
            stl_allocator allocator = allocation_probe_allocator(&probe);
            allocator.deallocate(allocator.context, pixels, (size_t)width*height*4u); pixels = NULL;
        }
        tstr_free(input); input = NULL;
        check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
    }
    for (unsigned rejected = 0u; rejected < 2u; ++rejected) {
    it("isolates nested PNG scratch and allocation errors while outer scratch is live rejected=%u", rejected) {
        if (rejected != 0u) { nested.inner.fail_at = 2u; nested.inner.failure = STL_CAPACITY_EXCEEDED; }
        stl_allocator allocator = {&nested, nested_codec_allocate, nested_codec_deallocate};
        check_equal(raster_decode(allocator,
            vstr_from_buf((const char *)test_raster_png, sizeof(test_raster_png)), false, 16u,
            &nested.outer_pixels, &nested.outer_width, &nested.outer_height), CLEARTTY_OK);
        check_true(nested.entered); check_equal(nested.status, rejected != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK);
        check_equal(nested.outer.live, (size_t)1u); check_equal(nested.outer.used, (size_t)16u);
        check_greater(nested.outer.peak, nested.outer.used);
        const uint8_t red[] = {255u,0u,0u,255u}; check_equal(nested.outer_pixels, red, sizeof(red));
        if (rejected != 0u) { check_null(nested.pixels); check_equal(nested.inner.used, (size_t)0u); }
        else { check_equal(nested.inner.live, (size_t)1u); check_equal(nested.inner.used, (size_t)16u); }
    }
    }
    for (unsigned rejected=0u;rejected<2u;++rejected) {
    it("isolates nested JPEG pool ownership and precise refusal while the outer pool is live rejected=%u",rejected) {
        input=test_raster_jpeg(0u); check_not_null(input);
        nested.jpeg=true; nested.jpeg_input=tstr_to_v(input);
        if (rejected) { nested.inner.fail_at=3u; nested.inner.failure=STL_CAPACITY_EXCEEDED; }
        stl_allocator allocator={&nested,nested_codec_allocate,nested_codec_deallocate};
        check_equal(raster_decode(allocator,tstr_to_v(input),true,16u,
            &nested.outer_pixels,&nested.outer_width,&nested.outer_height),CLEARTTY_OK);
        check_true(nested.entered); check_equal(nested.status,rejected?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OK);
        check_equal(nested.outer.live,(size_t)1u); check_equal(nested.outer.used,(size_t)16u);
        check_greater(nested.outer.calls,(size_t)4u); check_greater(nested.outer.peak,nested.outer.used);
        const uint8_t expected[]={128u,128u,128u,255u}; check_equal(nested.outer_pixels,expected,sizeof(expected));
        if (rejected) { check_null(nested.pixels); check_equal(nested.inner.calls,(size_t)3u); check_equal(nested.inner.used,(size_t)0u); }
        else { check_equal(nested.inner.live,(size_t)1u); check_equal(nested.inner.used,(size_t)16u); check_equal(nested.pixels,expected,sizeof(expected)); }
    }
    }
    for (unsigned fault = 0u; fault < 4u; ++fault) {
    it("frees selected scratch and candidate pixels on late malformed input fault=%u", fault) {
        input = fault == 0u ? tstr_new_len(test_raster_png, sizeof(test_raster_png)) :
            fault == 1u ? test_raster_jpeg(0u) : fault == 2u ? test_raster_palette(true) : selected_codec_input(2u);
        check_not_null(input); vstr bytes = tstr_to_v(input);
        if (fault == 0u) { input[60] ^= 1u; test_raster_crc((uint8_t *)input+37u, 22u); }
        else if (fault == 1u) bytes.len -= 2u;
        else if (fault == 3u) input[bytes.len-1u] ^= 1u;
        stl_allocator allocator = allocation_probe_allocator(&probe);
        cleartty_status status = fault == 3u ? selected_codec_decode(2u, allocator, bytes, &pixels, &width, &height) :
            raster_decode(allocator, bytes, fault == 1u, 16u, &pixels, &width, &height);
        check_equal(status, CLEARTTY_INVALID_DATA); check_null(pixels);
        check_equal(width, UINT32_C(7)); check_equal(height, UINT32_C(9));
        check_greater(probe.calls, (size_t)1u); check_equal(probe.used, (size_t)0u);
    }
    }
    for (unsigned kind = 0u; kind < 8u; ++kind) {
    it("releases every scratch block before transferring exact authored pixels kind=%u", kind) {
        input = selected_codec_input(kind); check_not_null(input);
        check_equal(selected_codec_decode(kind, allocation_probe_allocator(&probe), tstr_to_v(input), &pixels, &width, &height), CLEARTTY_OK);
        check_equal(probe.live, (size_t)1u); check_equal(probe.used, (size_t)width*height*4u);
        const uint8_t red[] = {255u,0u,0u,255u}, gray[] = {128u,128u,128u,255u};
        check_equal(pixels, kind >= 6u ? gray : red, sizeof(red));
        if (kind != 0u) { check_greater(probe.calls, (size_t)1u); check_greater(probe.peak, probe.used); }
    }
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    it("propagates each metadata scratch and output rejection without publication kind=%u capacity=%u", kind, capacity) {
        input = selected_codec_input(kind); check_not_null(input);
        stl_allocator allocator = allocation_probe_allocator(&probe);
        check_equal(selected_codec_decode(kind, allocator, tstr_to_v(input), &pixels, &width, &height), CLEARTTY_OK);
        size_t count = probe.calls;
        allocator.deallocate(allocator.context, pixels, (size_t)width*height*4u); pixels = NULL;
        for (size_t i = 1u; i <= count; ++i) {
            probe = (allocation_probe){.limit = SIZE_MAX, .fail_at = i,
                .failure = capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY};
            width = 7u; height = 9u;
            check_equal(selected_codec_decode(kind, allocator, tstr_to_v(input), &pixels, &width, &height),
                capacity != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
            check_equal(probe.calls, i); check_null(pixels);
            check_equal(width, UINT32_C(7)); check_equal(height, UINT32_C(9));
            check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
        }
    }
    }
    it("admits the exact measured peak and rejects one byte less kind=%u", kind) {
        input = selected_codec_input(kind); check_not_null(input);
        stl_allocator allocator = allocation_probe_allocator(&probe);
        check_equal(selected_codec_decode(kind, allocator, tstr_to_v(input), &pixels, &width, &height), CLEARTTY_OK);
        size_t peak = probe.peak;
        allocator.deallocate(allocator.context, pixels, (size_t)width*height*4u); pixels = NULL;
        probe = (allocation_probe){.limit = peak};
        check_equal(selected_codec_decode(kind, allocator, tstr_to_v(input), &pixels, &width, &height), CLEARTTY_OK);
        check_equal(probe.peak, peak);
        allocator.deallocate(allocator.context, pixels, (size_t)width*height*4u); pixels = NULL;
        probe = (allocation_probe){.limit = peak-1u}; width = 7u; height = 9u;
        check_equal(selected_codec_decode(kind, allocator, tstr_to_v(input), &pixels, &width, &height), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(pixels); check_equal(width, UINT32_C(7)); check_equal(height, UINT32_C(9));
        check_equal(probe.used, (size_t)0u);
    }
    }
}
