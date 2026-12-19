#include "../src/common/image_sender.h"
#include "raster_fixture.h"
#include "allocation_fixture.h"
#include <cleartty/terminal.h>
#include <cleartty/render_state.h>
#include <tinytest.h>

typedef struct sender_output {
    tstr bytes; size_t calls,fail_at;
    allocation_probe *memory;
    cleartty_status failure;
    bool charged;
} sender_output;
static cleartty_status sender_write(void *context, vstr bytes) {
    sender_output *output = context;
    ++output->calls;
    output->charged=output->charged && output->memory->used!=0u && output->memory->live==1u;
    if (output->calls==output->fail_at) return output->failure;
    tstr next = tstr_cat_len(output->bytes, bytes.data, bytes.len);
    if (next == NULL) return CLEARTTY_OUT_OF_MEMORY;
    output->bytes = next; return CLEARTTY_OK;
}
suite("Kitty image sender") {
    static sender_output output;
    static allocation_probe memory;
    static tstr source;
    static cleartty_terminal terminal;
    static cleartty_render_state state;
    before_each() {
        memory = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        output = (sender_output){.bytes=tstr_new_len(NULL,0u),.memory=&memory,.failure=CLEARTTY_IO_ERROR,.charged=true}; check_not_null(output.bytes);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 64u, 64u), CLEARTTY_OK);
        terminal.screen.cell_width = 8u; terminal.screen.cell_height = 16u;
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 64u, 64u), CLEARTTY_OK);
    }
    after_each() {
        cleartty_render_state_destroy(&state); cleartty_terminal_destroy(&terminal);
        check_true(output.charged); tstr_free(output.bytes); output = (sender_output){0}; tstr_free(source); source = NULL;
        check_equal(memory.used, (size_t)0u); check_equal(memory.live, (size_t)0u);
    }
    for (unsigned jpeg = 0u; jpeg < 2u; ++jpeg) {
    it("round-trips authored PNG or JPEG pixels through actual Kitty parsing jpeg=%u", jpeg) {
        source = jpeg != 0u ? test_raster_jpeg(0u) : tstr_new_len(test_raster_png,sizeof(test_raster_png)); check_not_null(source);
        check_equal(image_send_kitty(allocation_probe_allocator(&memory), tstr_to_v(source), 2u, 3u,
            IMAGE_APC,false,sender_write, &output), CLEARTTY_OK);
        check_equal(memory.used, (size_t)0u); check_equal(output.calls, (size_t)1u);
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)output.bytes, tstr_len(output.bytes)), CLEARTTY_OK);
        size_t copied; check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u);
        uint32_t width, height;
        const uint8_t *pixels = cleartty_image_pixels_data(state.images.draws[0].pixels, &width, &height);
        check_equal(width, 2u); check_equal(height, 2u);
        const uint8_t expected[] = {255,0,0,255,0,255,0,128,0,0,255,255,255,0,0,0};
        const uint8_t gray[] = {128,128,128,255};
        for (size_t i = 0u; i < 16u; ++i) check_equal(pixels[i], jpeg != 0u ? gray[i%4u] : expected[i]);
        /* Kitty fits the square image inside the2x3-cell box, preserving aspect. */
        check_equal(state.images.draws[0].width, 2.f); check_equal(state.images.draws[0].height, 1.f);
        check_equal(state.images.draws[0].y, 1.f);
    }
    }
    for (unsigned osc = 0u; osc < 2u; ++osc) {
    it("streams full Base64 chunks into one retained image osc=%u",osc) {
        source = test_raster_black_png(); check_not_null(source);
        check_equal(image_send_kitty(allocation_probe_allocator(&memory), tstr_to_v(source), 0u, 0u,
            osc != 0u ? IMAGE_OSC : IMAGE_APC,true,sender_write, &output), CLEARTTY_OK);
        check_greater(output.calls, (size_t)3u);
        check_starts_with(output.bytes,osc != 0u ? "\x1b]5555;G" : "\x1b_G");
        for (size_t offset = 0u; offset < tstr_len(output.bytes);) {
            size_t length = tstr_len(output.bytes)-offset;
            if (length > 1021u) length = 1021u;
            check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)output.bytes+offset,length),CLEARTTY_OK);
            offset += length;
        }
        size_t copied; check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u);
        check_equal(state.images.draws[0].z, (int32_t)-1);
        uint32_t width, height;
        const uint8_t *pixels = cleartty_image_pixels_data(state.images.draws[0].pixels, &width, &height);
        check_equal(width, 512u); check_equal(height, 512u);
        for (size_t i = 0u; i < (size_t)width*height; ++i) {
            check_equal(pixels[i*4u], (uint8_t)0u); check_equal(pixels[i*4u+3u], (uint8_t)255u);
        }
    }
    }
    for (size_t failure = 1u; failure <= 3u; ++failure) {
    it("stops at the first output rejection and retires all pixel scratch failure=%zu", failure) {
        output.fail_at = failure;
        source = test_raster_black_png(); check_not_null(source);
        check_equal(image_send_kitty(allocation_probe_allocator(&memory),
            tstr_to_v(source),0u,0u,IMAGE_OSC,false,sender_write,&output), CLEARTTY_IO_ERROR);
        check_equal(output.calls, failure); check_equal(memory.used, (size_t)0u);
    }
    }
    for (unsigned jpeg=0u;jpeg<2u;++jpeg) {
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    it("propagates every selected decode allocation failure before any output jpeg=%u capacity=%u",jpeg,capacity) {
        source=jpeg?test_raster_jpeg(0u):tstr_new_len(test_raster_png,sizeof(test_raster_png)); check_not_null(source);
        vstr image=tstr_to_v(source);
        check_equal(image_send_kitty(allocation_probe_allocator(&memory), image, 0u,0u,IMAGE_APC,false,sender_write,&output), CLEARTTY_OK);
        size_t calls = memory.calls;
        for (size_t point = 1u; point <= calls; ++point) {
            memory = (allocation_probe){.limit=SIZE_MAX,.fail_at=point,
                .failure=capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY};
            output.calls = 0u;
            check_equal(image_send_kitty(allocation_probe_allocator(&memory), image,0u,0u,IMAGE_APC,false,sender_write,&output),
                capacity != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
            check_equal(output.calls,(size_t)0u); check_equal(memory.used,(size_t)0u);
        }
    }
    }
    }
    for (unsigned explicit_cells=0u;explicit_cells<2u;++explicit_cells) {
    it("formats exact intrinsic or maximum cell control fields before transmitting explicit=%u",explicit_cells) {
        check_equal(image_send_kitty(allocation_probe_allocator(&memory),
            vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),explicit_cells?4096u:0u,explicit_cells?4096u:0u,
            IMAGE_APC,false,sender_write,&output),CLEARTTY_OK);
        check_starts_with(output.bytes,explicit_cells?"\x1b_Ga=T,f=32,s=2,v=2,c=4096,r=4096,C=1,q=2,m=0;":
            "\x1b_Ga=T,f=32,s=2,v=2,c=0,r=0,C=1,q=2,m=0;");
        check_true(output.charged); check_equal(memory.used,(size_t)0u);
    }
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates admission errors from the first header sink with decoded pixels still owned capacity=%u",capacity) {
        output.fail_at=1u; output.failure=capacity?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY;
        check_equal(image_send_kitty(allocation_probe_allocator(&memory),
            vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),0u,0u,IMAGE_APC,false,sender_write,&output),output.failure);
        check_equal(output.calls,(size_t)1u); check_true(output.charged); check_equal(memory.used,(size_t)0u);
    }
    }
    it("rejects unsupported or corrupt input without publishing protocol bytes") {
        check_equal(image_send_kitty(allocation_probe_allocator(&memory),vstr_from_cstr("not an image"),0u,0u,
            IMAGE_APC,false,sender_write,&output),CLEARTTY_INVALID_DATA);
        check_equal(image_send_kitty(allocation_probe_allocator(&memory),
            vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)-1u),0u,0u,IMAGE_APC,false,sender_write,&output),CLEARTTY_INVALID_DATA);
        check_equal(output.calls,(size_t)0u); check_equal(tstr_len(output.bytes),(size_t)0u);
    }
}
