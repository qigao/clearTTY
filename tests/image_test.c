#include <cleartty/terminal.h>
#include <cleartty/text_navigation.h>
#include <cleartty/render_state.h>
#include <cleartty/render.h>
#include <tinytest.h>
#include <core/fmt.h>
#include <string.h>
#include "image_quota_fixture.h"
#define IMAGE_PH "\xf4\x8e\xbb\xae"
#define IMAGE_ROW0 "\xcc\x85"
#define IMAGE_ROW1 "\xcc\x8d"
#define IMAGE_ROW2 "\xcc\x8e"

typedef struct image_reply_probe { char bytes[1024]; size_t count; } image_reply_probe;
typedef struct image_source_probe {
    uint32_t medium, offset, size, expected_size;
    size_t calls;
    cleartty_status status;
    vstr data;
    char name[CLEARTTY_IMAGE_MAX_NAME_BYTES + 1u];
} image_source_probe;
static cleartty_status image_source_read(stl_allocator allocator, void *context, const cleartty_image_source *source, cleartty_owned_bytes *out) {
    image_source_probe *probe = context;
    ++probe->calls; probe->medium = source->medium; probe->offset = source->offset;
    probe->size = source->size; probe->expected_size = source->expected_size;
    if (source->name.len > CLEARTTY_IMAGE_MAX_NAME_BYTES) return CLEARTTY_INVALID_ARGUMENT;
    memcpy(probe->name, source->name.data, source->name.len); probe->name[source->name.len] = 0;
    if (probe->status != CLEARTTY_OK) return probe->status;
    return cleartty_owned_bytes_copy(allocator,probe->data,CLEARTTY_IMAGE_MAX_SOURCE_BYTES,out);
}
static cleartty_status image_reply(void *context, const uint8_t *bytes, size_t length) {
    image_reply_probe *probe = context;
    if (length >= sizeof(probe->bytes) - probe->count) return CLEARTTY_CAPACITY_EXCEEDED;
    memcpy(probe->bytes + probe->count, bytes, length); probe->count += length;
    probe->bytes[probe->count] = 0; return CLEARTTY_OK;
}
static cleartty_status image_feed(cleartty_terminal *terminal, const char *text) {
    for (size_t i = 0u; text[i] != 0; ++i) {
        cleartty_status status = cleartty_terminal_feed(terminal, (const uint8_t *)text + i, 1u);
        if (status != CLEARTTY_OK) return status;
    }
    return CLEARTTY_OK;
}
static cleartty_status image_quota_upload(cleartty_terminal *terminal, unsigned id) {
    size_t chunks = sizeof(image_quota_encoded)/sizeof(*image_quota_encoded);
    size_t offset = 0u, total = (chunks-1u)*IMAGE_QUOTA_CHUNK_BYTES+strlen(image_quota_encoded[chunks-1u]);
    char packet[4300];
    while (offset < total) {
        size_t available = IMAGE_QUOTA_CHUNK_BYTES-offset%IMAGE_QUOTA_CHUNK_BYTES;
        size_t count = total-offset < available ? total-offset : available;
        unsigned more = offset + count < total ? 1u : 0u;
        int length = offset == 0u ? fmt(packet, sizeof(packet),
            "\x1b_Ga=T,i={},C=1,c=1,r=1,q=2,f=32,s=2048,v=2048,o=z,m={};", id, more) :
            fmt(packet, sizeof(packet), "\x1b_Gm={};", more);
        if (length <= 0 || (size_t)length + count + 3u > sizeof(packet)) return CLEARTTY_CAPACITY_EXCEEDED;
        memcpy(packet + length, image_quota_encoded[offset/IMAGE_QUOTA_CHUNK_BYTES] + offset%IMAGE_QUOTA_CHUNK_BYTES, count);
        memcpy(packet + length + count, "\x1b\\", 3u);
        cleartty_status status = image_feed(terminal, packet);
        if (status != CLEARTTY_OK) return status;
        offset += count;
    }
    return CLEARTTY_OK;
}
suite("Kitty static image protocol") {
    static cleartty_terminal terminal, next;
    static cleartty_render_state state, old;
    static image_reply_probe probe;
    static image_source_probe reader;
    before_each() {
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 4u, 8u, 4u), CLEARTTY_OK);
        terminal.screen.cell_width = 8u; terminal.screen.cell_height = 16u;
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 4u, 8u), CLEARTTY_OK);
        probe = (image_reply_probe){0};
        reader = (image_source_probe){0};
        check_equal(cleartty_vt_parser_set_reply(&terminal.parser, &probe, image_reply), CLEARTTY_OK);
    }
    after_each() {
        cleartty_terminal_destroy(&next); cleartty_terminal_destroy(&terminal);
        cleartty_render_state_destroy(&old); cleartty_render_state_destroy(&state);
    }
    it("cancels an OSC Kitty upload and accepts a later packet without replying") {
        size_t copied;
        check_equal(image_feed(&terminal,"\x1b]5555;Ga=T,f=24,s=2,v=1,m=1;/wAA\x07"
            "\x1b]5555;Gm=0;\x18"),CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(state.images.count,(size_t)0u);
        check_equal(image_feed(&terminal,"\x1b]5555;Ga=T,i=7,f=24,s=1,v=1;AP8A\x1b\\"),CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(state.images.count,(size_t)1u);
        check_equal(state.images.draws[0].image_id,7u);
        check_equal(probe.count,(size_t)0u);
    }
    it("routes local media through an explicit reader and preserves its binding across reset") {
        size_t copied; uint32_t w, h;
        const uint8_t red[] = {255u, 0u, 0u}; reader.data = vstr_from_buf((const char *)red, sizeof(red));
        check_equal(cleartty_vt_parser_set_image_source(&terminal.parser, &reader, image_source_read), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=1,t=f,f=24,s=1,v=1,S=3,O=4,N=1,C=1;L2ltYWdlLnJhdw==\x1b\\"), CLEARTTY_OK);
        check_equal(reader.calls, (size_t)1u); check_equal(reader.name, "/image.raw");
        check_equal(reader.medium, (uint32_t)'f'); check_equal(reader.size, 3u);
        check_equal(reader.offset, 4u); check_equal(reader.expected_size, 3u);
        cleartty_vt_parser_reset(&terminal.parser);
        check_equal(image_feed(&terminal, "\x1b_Ga=f,i=1,t=s,f=24,s=1,v=1,N=1;L21hcHBpbmc=\x1b\\"
            "\x1b_Ga=a,i=1,c=2\x1b\\"), CLEARTTY_OK);
        check_equal(reader.calls, (size_t)2u); check_equal(reader.name, "/mapping");
        check_equal(reader.medium, (uint32_t)'s');
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        const uint8_t *p = cleartty_image_pixels_data(state.images.draws[0].pixels, &w, &h);
        check_equal(p[0], (uint8_t)255u);
        check_equal(image_feed(&terminal, "\x1b_Ga=q,i=1,t=t,f=24,s=1,v=1;L3RlbXA=\x1b\\"), CLEARTTY_OK);
        check_equal(reader.medium, (uint32_t)'t'); check_equal(reader.calls, (size_t)3u);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u);
    }
    it("uses one wire error for external read failures and still propagates the real status") {
        const cleartty_status errors[] = {CLEARTTY_IO_ERROR, CLEARTTY_INVALID_DATA, CLEARTTY_CAPACITY_EXCEEDED, CLEARTTY_OUT_OF_MEMORY};
        check_equal(cleartty_vt_parser_set_image_source(&terminal.parser, &reader, image_source_read), CLEARTTY_OK);
        for (size_t i = 0u; i < sizeof(errors) / sizeof(errors[0]); ++i) {
            reader.status = errors[i]; probe = (image_reply_probe){0};
            check_equal(image_feed(&terminal, "\x1b_Ga=q,i=7,t=f,f=24,s=1,v=1;L2ZpbGU=\x1b\\"), errors[i]);
            check_equal(probe.bytes, "\x1b_Gi=7;EBADF:Failed to read image file\x1b\\");
        }
        check_equal(cleartty_vt_parser_set_image_source(&terminal.parser, NULL, NULL), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b_Ga=q,i=7,q=2,t=f,f=24,s=1,v=1;L2ZpbGU=\x1b\\"), CLEARTTY_DEPENDENCY_ERROR);
    }
    it("rejects chunked names and malformed names before invoking an external reader") {
        check_equal(cleartty_vt_parser_set_image_source(&terminal.parser, &reader, image_source_read), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b_Ga=q,t=f,f=24,s=1,v=1,m=1;L2ZpbGU=\x1b\\"), CLEARTTY_INVALID_DATA);
        check_equal(image_feed(&terminal, "\x1b_Ga=q,t=f,f=24,s=1,v=1;YQBi\x1b\\"), CLEARTTY_INVALID_DATA);
        check_equal(reader.calls, (size_t)0u);
        check_equal(image_feed(&terminal, "\x1b_Ga=q,f=24,s=1,v=1,N=2;AAAA\x1b\\"), CLEARTTY_INVALID_DATA);
        check_equal(image_feed(&terminal, "\x1b_Ga=q,f=24,s=1,v=1,N=1;AAAA\x1b\\"), CLEARTTY_OK);
    }
    it("uploads animation chunks and keeps published pixels immutable across edits") {
        size_t copied; uint32_t w, h, delay;
        check_equal(cleartty_terminal_advance_time(&terminal, 100u, &delay), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=1,C=1,f=24,s=1,v=1;/wAA\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &old, 4u, 8u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&old, &terminal.screen, &copied), CLEARTTY_OK);
        probe = (image_reply_probe){0};
        check_equal(image_feed(&terminal, "\x1b_Ga=f,i=1,f=32,s=1,v=1,m=1;AP8A\x1b\\"), CLEARTTY_OK);
        check_equal(probe.count, (size_t)0u);
        check_equal(image_feed(&terminal, "\x1b_Ga=f,m=0;/w==\x1b\\"), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b_Gi=1,r=2;OK\x1b\\");
        probe = (image_reply_probe){0};
        check_equal(image_feed(&terminal, "\x1b_Ga=a,i=1,c=2\x1b\\"), CLEARTTY_OK);
        check_equal(probe.count, (size_t)0u);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        const uint8_t *p = cleartty_image_pixels_data(state.images.draws[0].pixels, &w, &h);
        check_equal(p[1], (uint8_t)255u);
        check_equal(image_feed(&terminal, "\x1b_Ga=f,i=1,r=2,f=24,s=1,v=1;AAD/\x1b\\"), CLEARTTY_OK);
        check_equal(p[1], (uint8_t)255u);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        p = cleartty_image_pixels_data(state.images.draws[0].pixels, &w, &h);
        check_equal(p[2], (uint8_t)255u);
        p = cleartty_image_pixels_data(old.images.draws[0].pixels, &w, &h);
        check_equal(p[0], (uint8_t)255u);
    }
    it("advances finite loops exactly and disarms stopped playback") {
        size_t copied; uint32_t w, h, delay;
        check_equal(cleartty_terminal_advance_time(&terminal, 100u, &delay), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=1,C=1,f=24,s=1,v=1;/wAA\x1b\\"
            "\x1b_Ga=f,i=1,f=24,s=1,v=1;AP8A\x1b\\"
            "\x1b_Ga=f,i=1,z=20,f=24,s=1,v=1;AAD/\x1b\\"
            "\x1b_Ga=a,i=1,r=1,z=10,s=3,v=3\x1b\\"), CLEARTTY_OK);
        const uint64_t times[] = {100u, 110u, 150u, 170u, 239u, 240u};
        const uint32_t delays[] = {10u, 40u, 20u, 10u, 1u, UINT32_MAX};
        const unsigned channels[] = {0u, 1u, 2u, 0u, 2u, 2u};
        for (size_t i = 0u; i < sizeof(times) / sizeof(times[0]); ++i) {
            check_equal(cleartty_terminal_advance_time(&terminal, times[i], &delay), CLEARTTY_OK);
            check_equal(delay, delays[i]);
            check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
            const uint8_t *p = cleartty_image_pixels_data(state.images.draws[0].pixels, &w, &h);
            check_equal(p[channels[i]], (uint8_t)255u);
        }
        check_equal(image_feed(&terminal, "\x1b_Ga=a,i=1,c=1,s=3\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&terminal, 241u, &delay), CLEARTTY_OK);
        check_equal(delay, 9u);
        check_equal(image_feed(&terminal, "\x1b_Ga=a,i=1,s=1\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&terminal, 1000u, &delay), CLEARTTY_OK);
        check_equal(delay, UINT32_MAX);
        check_equal(cleartty_terminal_advance_time(&terminal, 999u, &delay), CLEARTTY_INVALID_ARGUMENT);
    }
    it("skips elapsed cycles in bounded time and skips gapless frames") {
        uint32_t delay, w, h; size_t copied;
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=1,C=1,f=24,s=1,v=1;/wAA\x1b\\"
            "\x1b_Ga=f,i=1,z=10,f=24,s=1,v=1;AP8A\x1b\\"
            "\x1b_Ga=f,i=1,z=20,f=24,s=1,v=1;AAD/\x1b\\"
            "\x1b_Ga=a,i=1,s=3,v=1\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&terminal, UINT64_C(30000000000015), &delay), CLEARTTY_OK);
        check_equal(delay, 15u);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        const uint8_t *p = cleartty_image_pixels_data(state.images.draws[0].pixels, &w, &h);
        check_equal(p[2], (uint8_t)255u);
        check_equal(cleartty_terminal_advance_time(&terminal, UINT64_MAX, &delay), CLEARTTY_CAPACITY_EXCEEDED);
    }
    it("parks loading playback and starts newly arrived frames at arrival time") {
        size_t copied; uint32_t delay, w, h;
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=1,C=1,f=24,s=1,v=1;/wAA\x1b\\"
            "\x1b_Ga=a,i=1,r=1,z=10,s=2\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&terminal, 100u, &delay), CLEARTTY_OK);
        check_equal(delay, UINT32_MAX);
        check_equal(cleartty_terminal_advance_time(&terminal, 1000u, &delay), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b_Ga=f,i=1,f=24,s=1,v=1;AP8A\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&terminal, 1000u, &delay), CLEARTTY_OK);
        check_equal(delay, 40u);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        const uint8_t *p = cleartty_image_pixels_data(state.images.draws[0].pixels, &w, &h);
        check_equal(p[1], (uint8_t)255u);
        check_equal(cleartty_terminal_advance_time(&terminal, 1040u, &delay), CLEARTTY_OK);
        check_equal(delay, UINT32_MAX);
    }
    it("composes background delta frames and validates bounds and self overlap") {
        size_t copied; uint32_t w, h;
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=1,C=1,f=24,s=2,v=1;/wAA/wAA\x1b\\"
            "\x1b_Ga=f,i=1,c=1,x=1,f=32,s=1,v=1;AAD/gA==\x1b\\"
            "\x1b_Ga=a,i=1,c=2\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        const uint8_t *p = cleartty_image_pixels_data(state.images.draws[0].pixels, &w, &h);
        check_equal(p[0], (uint8_t)255u); check_equal(p[4], (uint8_t)127u);
        check_equal(p[6], (uint8_t)128u); check_equal(p[7], (uint8_t)255u);
        check_equal(image_feed(&terminal, "\x1b_Ga=c,i=1,r=2,c=1,w=1,h=1,X=1,x=0,C=1\x1b\\"
            "\x1b_Ga=a,i=1,c=1\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        p = cleartty_image_pixels_data(state.images.draws[0].pixels, &w, &h);
        check_equal(p[0], (uint8_t)127u); check_equal(p[2], (uint8_t)128u);
        check_equal(image_feed(&terminal, "\x1b_Ga=c,i=1,r=1,c=1,w=1,h=1\x1b\\"), CLEARTTY_INVALID_DATA);
        check_equal(image_feed(&terminal, "\x1b_Ga=c,i=1,r=1,c=2,w=2,h=1,x=1\x1b\\"), CLEARTTY_INVALID_DATA);
        check_equal(image_feed(&terminal, "\x1b_Ga=c,i=1,r=9,c=1\x1b\\"), CLEARTTY_INVALID_DATA);
        check_not_null(strstr(probe.bytes, "ENOENT:frame not found"));
    }
    it("clips uploaded deltas and replaces transparent pixels without blending") {
        size_t copied; uint32_t w, h;
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=1,C=1,f=24,s=2,v=1;/wAA/wAA\x1b\\"
            "\x1b_Ga=f,i=1,Y=16711935,x=1,X=1,f=32,s=2,v=1;AAD/AAAA//8=\x1b\\"
            "\x1b_Ga=a,i=1,c=2\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        const uint8_t *p = cleartty_image_pixels_data(state.images.draws[0].pixels, &w, &h);
        check_equal(p[1], (uint8_t)255u); check_equal(p[3], (uint8_t)255u);
        check_equal(p[6], (uint8_t)255u); check_equal(p[7], (uint8_t)0u);
    }
    it("clones animation state independently and promotes deleted root frames") {
        size_t copied; uint32_t delay, w, h;
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=1,C=1,f=24,s=1,v=1;/wAA\x1b\\"
            "\x1b_Ga=f,i=1,f=24,s=1,v=1;AP8A\x1b\\"
            "\x1b_Ga=a,i=1,r=1,z=10,s=3\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&terminal, 5u, &delay), CLEARTTY_OK);
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &next, 4u, 4u, 4u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &next.screen), CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&next, 10u, &delay), CLEARTTY_OK);
        check_equal(delay, 40u);
        check_equal(cleartty_terminal_advance_time(&terminal, 6u, &delay), CLEARTTY_OK);
        check_equal(delay, 4u);
        check_equal(image_feed(&terminal, "\x1b_Ga=d,d=f,i=1,r=1\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        const uint8_t *p = cleartty_image_pixels_data(state.images.draws[0].pixels, &w, &h);
        check_equal(p[1], (uint8_t)255u);
        check_equal(image_feed(&terminal, "\x1b_Ga=d,d=F,i=1\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)0u);
    }
    it("bounds animation frame counts and rejects invalid control and chunks") {
        uint32_t delay;
        check_equal(image_feed(&terminal, "\x1b_Ga=t,i=1,f=24,s=1,v=1;/wAA\x1b\\"), CLEARTTY_OK);
        for (unsigned i = 2u; i <= 64u; ++i) {
            check_equal(image_feed(&terminal, "\x1b_Ga=f,i=1,q=2,z=-1,f=24,s=1,v=1;AP8A\x1b\\"), CLEARTTY_OK);
        }
        check_equal(image_feed(&terminal, "\x1b_Ga=f,i=1,q=2,f=24,s=1,v=1;AP8A\x1b\\"), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(image_feed(&terminal, "\x1b_Ga=a,i=1,s=3,c=65\x1b\\"), CLEARTTY_INVALID_DATA);
        check_equal(image_feed(&terminal, "\x1b_Ga=a,i=1,s=4\x1b\\"), CLEARTTY_INVALID_DATA);
        check_equal(image_feed(&terminal, "\x1b_Ga=a,i=1,s=3\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&terminal, 1000000u, &delay), CLEARTTY_OK);
        check_equal(delay, UINT32_MAX);
        check_equal(image_feed(&terminal, "\x1b_Ga=f,i=1,f=32,s=1,v=1,m=1;AP8A\x1b\\"), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b_Gm=0;/w==\x1b\\"), CLEARTTY_INVALID_DATA);
    }
    it("counts full animation canvases and retained edited versions against the shared quota") {
        size_t copied; uint32_t w, h;
        check_equal(image_quota_upload(&terminal, 1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &old, 4u, 8u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&old, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b_Ga=f,i=1,r=1,q=2,f=24,s=1,v=1;/wAA\x1b\\"), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b_Ga=f,i=1,q=2,f=24,s=1,v=1;AP8A\x1b\\"), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b_Ga=f,i=1,q=2,f=24,s=1,v=1;AAD/\x1b\\"), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b_Ga=f,i=1,r=1,q=2,f=24,s=1,v=1;AP8A\x1b\\"), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        const uint8_t *p = cleartty_image_pixels_data(state.images.draws[0].pixels, &w, &h);
        check_equal(p[0], (uint8_t)255u); check_equal(p[1], (uint8_t)0u);
        cleartty_render_state_destroy(&old);
        check_equal(image_feed(&terminal, "\x1b_Ga=f,i=1,q=2,f=24,s=1,v=1;AP8A\x1b\\"), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b_Ga=f,i=1,q=2,f=24,s=1,v=1;AP8A\x1b\\"), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(image_feed(&terminal, "\x1b_Ga=d,d=f,i=1,r=4\x1b\\"), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b_Ga=f,i=1,q=2,f=24,s=1,v=1;AP8A\x1b\\"), CLEARTTY_OK);
    }
    it("resolves image numbers for animation replies and isolates bank deadlines") {
        size_t copied; uint32_t delay, w, h;
        check_equal(image_feed(&terminal, "\x1b_Ga=T,I=7,C=1,f=24,s=1,v=1;/wAA\x1b\\"), CLEARTTY_OK);
        probe = (image_reply_probe){0};
        check_equal(image_feed(&terminal, "\x1b_Ga=f,I=7,f=24,s=1,v=1;AP8A\x1b\\"), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b_Gi=1,I=7,r=2;OK\x1b\\");
        check_equal(image_feed(&terminal, "\x1b_Ga=a,I=7,r=1,z=10,s=3\x1b\\\x1b[?1049h"), CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&terminal, 15u, &delay), CLEARTTY_OK);
        check_equal(delay, UINT32_MAX);
        check_equal(image_feed(&terminal, "\x1b_Ga=a,I=7,c=1\x1b\\"), CLEARTTY_INVALID_DATA);
        check_equal(image_feed(&terminal, "\x1b[?1049l"), CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&terminal, 20u, &delay), CLEARTTY_OK);
        check_equal(delay, 30u);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.frame_delay_ms, 30u);
        const uint8_t *p = cleartty_image_pixels_data(state.images.draws[0].pixels, &w, &h);
        check_equal(p[1], (uint8_t)255u);
        check_equal(image_feed(&terminal, "\x1b_Ga=d,d=I,i=1\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&terminal, 30u, &delay), CLEARTTY_OK);
        check_equal(delay, UINT32_MAX);
    }
    it("blends straight alpha canvases and permits nonoverlapping copies within one frame") {
        size_t copied; uint32_t w, h;
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=1,C=1,f=32,s=2,v=1;/wAAgP8AAIA=\x1b\\"
            "\x1b_Ga=f,i=1,c=1,f=32,s=1,v=1;AAD/gA==\x1b\\"
            "\x1b_Ga=c,i=1,r=2,c=2,w=1,h=1,x=1,C=1\x1b\\"
            "\x1b_Ga=a,i=1,c=2\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        const uint8_t *p = cleartty_image_pixels_data(state.images.draws[0].pixels, &w, &h);
        for (unsigned i = 0u; i < 2u; ++i) {
            check_equal(p[i * 4u], (uint8_t)85u); check_equal(p[i * 4u + 1u], (uint8_t)0u);
            check_equal(p[i * 4u + 2u], (uint8_t)170u); check_equal(p[i * 4u + 3u], (uint8_t)192u);
        }
        check_equal(image_feed(&terminal, "\x1b_Ga=c,i=1,r=1,c=2,w=0,h=0,C=1\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        p = cleartty_image_pixels_data(state.images.draws[0].pixels, &w, &h);
        check_equal(p[0], (uint8_t)255u); check_equal(p[3], (uint8_t)128u);
    }
    it("queries without storing data and replies before DA and pixel-size queries") {
        size_t copied;
        check_equal(image_feed(&terminal, "\x1b_Ga=q,i=9,f=24,s=1,v=1;/wAA\x1b\\\x1b[c\x1b[14t\x1b[16t"), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b_Gi=9;OK\x1b\\\x1b[?1;0c\x1b[4;64;64t\x1b[6;16;8t");
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)0u);
        check_equal(image_feed(&terminal, "\x1b_Ga=p,i=9\x1b\\"), CLEARTTY_INVALID_DATA);
        check_not_null(strstr(probe.bytes, "\x1b_Gi=9;ENOENT:image not found\x1b\\"));
    }
    it("publishes chunks only at completion and uses the final cursor position") {
        size_t copied; uint32_t width, height;
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=1,f=32,s=1,v=1,C=1,m=1;/wAA\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)0u); check_equal(probe.count, (size_t)0u);
        check_equal(image_feed(&terminal, "\x1b[2;3H\x1b_Gm=0;/w==\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u);
        check_equal(state.images.draws[0].x, 2.f); check_equal(state.images.draws[0].y, 1.f);
        const uint8_t *pixels = cleartty_image_pixels_data(state.images.draws[0].pixels, &width, &height);
        check_equal(width, 1u); check_equal(height, 1u);
        check_equal(pixels[0], (uint8_t)255u); check_equal(pixels[3], (uint8_t)255u);
    }
    it("decodes PNG and zlib RGBA with the shared strict codecs") {
        size_t copied; uint32_t width, height;
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=1,C=1,f=100;"
            "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR4nGP4z8DwHwAFAAH/iZk9HQAAAABJRU5ErkJggg==\x1b\\"), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=2,C=1,f=32,s=1,v=1,o=z;eJz7z8DwHwAE/wH/\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)2u);
        for (size_t i = 0u; i < state.images.count; ++i) {
            const uint8_t *p = cleartty_image_pixels_data(state.images.draws[i].pixels, &width, &height);
            check_equal(p[0], (uint8_t)255u); check_equal(p[1], (uint8_t)0u); check_equal(p[3], (uint8_t)255u);
        }
    }
    it("moves the cursor after a placement and wraps once at the right edge") {
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=1,c=2,r=2,f=24,s=1,v=1;/wAA\x1b\\"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_row, 1u); check_equal(terminal.screen.cursor_col, 2u);
        check_equal(image_feed(&terminal, "\x1b[H\x1b_Ga=p,i=1,c=8,r=1\x1b\\"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_row, 1u); check_equal(terminal.screen.cursor_col, 0u);
        check_equal(image_feed(&terminal, "\x1b[4;1H\x1b_Ga=p,i=1,c=8,r=1\x1b\\"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_row, 3u); check_equal(terminal.screen.cursor_col, 0u);
        check_equal(terminal.screen.history_count, 1u);
    }
    it("separates image storage from placements and retains replaced pixels in old snapshots") {
        size_t copied; uint32_t width, height;
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=7,p=3,C=1,f=32,s=1,v=1;/wAA/w==\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &old, 4u, 8u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&old, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b_Ga=t,i=7,f=32,s=1,v=1;AP8A/w==\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)0u);
        check_equal(image_feed(&terminal, "\x1b_Ga=p,i=7,p=3,C=1,c=2,r=1\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u);
        check_true(state.images.draws[0].pixels != old.images.draws[0].pixels);
        const uint8_t *p = cleartty_image_pixels_data(old.images.draws[0].pixels, &width, &height);
        check_equal(p[0], (uint8_t)255u);
        check_equal(image_feed(&terminal, "\x1b_Ga=d,d=I,i=7\x1b\\"), CLEARTTY_OK);
        cleartty_terminal_destroy(&terminal);
        p = cleartty_image_pixels_data(state.images.draws[0].pixels, &width, &height);
        check_equal(p[1], (uint8_t)255u);
    }
    it("scrolls placements into history and keeps primary and alternate namespaces separate") {
        size_t copied;
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=1,C=1,c=1,r=1,f=24,s=1,v=1;/wAA\x1b\\\x1b[4;1H\n"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)0u);
        check_true(cleartty_screen_scroll_view(&terminal.screen, 1));
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u); check_within((double)state.images.draws[0].y, 0.25, 0.000001);
        check_equal(image_feed(&terminal, "\x1b[?1049h\x1b_Ga=T,i=1,C=1,f=24,s=1,v=1;AP8A\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u);
        check_equal(image_feed(&terminal, "\x1b[?1049l"), CLEARTTY_OK);
        check_true(cleartty_screen_scroll_view(&terminal.screen, 1));
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u);
    }
    it("preserves independent image and browse anchors through width and height reflow") {
        size_t copied;
        check_equal(image_feed(&terminal, "abcdef\x1b_Ga=T,i=1,C=1,c=1,r=1,f=24,s=1,v=1;/wAA\x1b\\"), CLEARTTY_OK);
        cleartty_text_point anchor = {0u,1u}; cleartty_browse_cursor browse;
        check_equal(cleartty_screen_browse_set(&terminal.screen,true),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_seek(&terminal.screen,anchor),CLEARTTY_OK);
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &next, 4u, 4u, 4u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &next.screen), CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&next.screen,&browse),CLEARTTY_OK);
        check_true(browse.active); check_equal(browse.point.row,0u); check_equal(browse.point.col,1u);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &old, 4u, 4u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&old, &next.screen, &copied), CLEARTTY_OK);
        check_equal(old.images.count, (size_t)1u);
        check_equal(old.images.draws[0].x, 2.f); check_within((double)old.images.draws[0].y, 1.25, 0.000001);
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 2u, 4u, 4u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&next.screen, &terminal.screen), CLEARTTY_OK);
        check_equal(cleartty_screen_browse_get(&terminal.screen,&browse),CLEARTTY_OK);
        check_true(browse.active); check_equal(browse.point.row,0u); check_equal(browse.point.col,1u);
        cleartty_render_state_destroy(&state);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 4u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u);
    }
    it("clips images scrolling through margins and preserves images crossing the margin boundary") {
        size_t copied;
        check_equal(image_feed(&terminal, "\x1b[2;1H\x1b_Ga=T,i=1,C=1,c=2,r=2,f=24,s=1,v=1;/wAA\x1b\\"
            "\x1b[2;4r\x1b[S"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u);
        check_equal(state.images.draws[0].clip_y, 1.f);
        check_equal(image_feed(&terminal, "\x1b[S"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)0u);
        check_equal(image_feed(&terminal, "\x1b[H\x1b_Ga=T,i=2,C=1,c=2,r=2,f=24,s=1,v=1;/wAA\x1b\\\x1b[S"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u);
        check_equal(state.images.draws[0].clip_y, 0.f);
    }
    it("retains metrics before the first image and preserves offscreen history images on ED2") {
        size_t copied;
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &next, 3u, 8u, 4u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &next.screen), CLEARTTY_OK);
        check_equal(next.screen.cell_width, 8u); check_equal(next.screen.cell_height, 16u);
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=1,C=1,c=1,r=1,f=24,s=1,v=1;/wAA\x1b\\\x1b[4;1H\n\x1b[2J"), CLEARTTY_OK);
        check_true(cleartty_screen_scroll_view(&terminal.screen, 1));
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u);
    }
    it("clears visible images on ED2 and reset while ordinary text erasure preserves them") {
        size_t copied;
        check_equal(image_feed(&terminal, "\x1b_Ga=T,C=1,f=24,s=1,v=1;/wAA\x1b\\\x1b[K"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u);
        check_equal(image_feed(&terminal, "\x1b[2J"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)0u);
    }
    it("cancels a partial upload on deletion and resets the parser without retaining staging") {
        size_t copied;
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=1,C=1,f=32,s=1,v=1,m=1;/wAA\x1b\\\x1b_Ga=d\x1b\\"), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=2,C=1,f=24,s=1,v=1;/wAA\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u);
        check_equal(image_feed(&terminal, "\x1b_Ga=t,m=1;AAAA\x1b\\"), CLEARTTY_OK);
        cleartty_vt_parser_reset(&terminal.parser);
        check_equal(image_feed(&terminal, "\x1b_Ga=q,i=3,f=24,s=1,v=1;AAAA\x1b\\"), CLEARTTY_OK);
    }
    it("does not free unrelated unplaced images when deleting another image layer") {
        size_t copied;
        check_equal(image_feed(&terminal, "\x1b_Ga=t,i=1,f=24,s=1,v=1;/wAA\x1b\\"
            "\x1b_Ga=T,i=2,C=1,z=-1,f=24,s=1,v=1;AP8A\x1b\\"
            "\x1b_Ga=d,d=Z,z=-1\x1b\\\x1b_Ga=p,i=1,C=1\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u); check_equal(state.images.draws[0].image_id, 1u);
    }
    it("enforces image and placement counts without eviction or substitution") {
        char command[120];
        for (unsigned id = 1u; id <= CLEARTTY_IMAGE_MAX_IMAGES; ++id) {
            int length = fmt(command, sizeof(command), "\x1b_Ga=t,i={},q=2,f=24,s=1,v=1;/wAA\x1b\\", id);
            check_true(length > 0); check_equal(image_feed(&terminal, command), CLEARTTY_OK);
        }
        check_equal(image_feed(&terminal, "\x1b_Ga=t,i=65,q=2,f=24,s=1,v=1;/wAA\x1b\\"), CLEARTTY_CAPACITY_EXCEEDED);
        cleartty_vt_parser_reset(&terminal.parser);
        for (unsigned id = 1u; id <= CLEARTTY_IMAGE_MAX_PLACEMENTS; ++id) {
            int length = fmt(command, sizeof(command), "\x1b_Ga=p,i=1,p={},C=1,q=2\x1b\\", id);
            check_true(length > 0); check_equal(image_feed(&terminal, command), CLEARTTY_OK);
        }
        check_equal(image_feed(&terminal, "\x1b_Ga=p,i=1,p=129,C=1,q=2\x1b\\"), CLEARTTY_CAPACITY_EXCEEDED);
    }
    it("accepts the exact4096-byte chunk and preserves quiet mode across continuation packets") {
        char command[4300];
        const char *header = "\x1b_Ga=q,i=1,q=2,f=24,s=1024,v=1,m=1;";
        size_t length = strlen(header);
        memcpy(command, header, length); memset(command + length, 'A', 4096u);
        memcpy(command + length + 4096u, "\x1b\\", 3u);
        check_equal(image_feed(&terminal, command), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b_Gm=0;\x1b\\"), CLEARTTY_OK);
        check_equal(probe.count, (size_t)0u);
        header = "\x1b_Ga=q,i=2,q=2,f=24,s=1024,v=1;"; length = strlen(header);
        memcpy(command, header, length); memset(command + length, 'A', 4097u);
        memcpy(command + length + 4097u, "\x1b\\", 3u);
        check_equal(image_feed(&terminal, command), CLEARTTY_INVALID_DATA);
    }
    it("counts retained old pixel versions in the exact64MiB budget and releases their reservation") {
        size_t copied;
        check_equal(image_quota_upload(&terminal, 1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &old, 4u, 8u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&old, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(image_quota_upload(&terminal, 1u), CLEARTTY_OK);
        check_equal(image_quota_upload(&terminal, 2u), CLEARTTY_OK);
        check_equal(image_quota_upload(&terminal, 3u), CLEARTTY_OK);
        check_equal(image_quota_upload(&terminal, 4u), CLEARTTY_CAPACITY_EXCEEDED);
        cleartty_vt_parser_reset(&terminal.parser);
        cleartty_render_state_destroy(&old);
        check_equal(image_quota_upload(&terminal, 4u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)4u);
    }
    it("rejects malformed data and unsupported requests even when replies are silenced") {
        static const char *bad[] = {
            "a=q,q=2,f=24,s=1,v=1;!AAA", "a=q,q=2,f=24,s=2,v=1;AAAA",
            "a=q,q=2,f=100;AAAA", "a=q,q=2,f=32,s=1,v=1,o=z;AAAA",
            "a=q,q=2,f=24,s=4294967296,v=1;AAAA", "a=q,q=2,f=24,s=-1,v=1;AAAA",
            "a=q,q=2,t=s;AAAA", "a=q,q=2,f=24,s=1,v=1,U=2;AAAA", "a=a,i=1,q=2"
        };
        char command[180];
        for (size_t i = 0u; i < sizeof(bad) / sizeof(bad[0]); ++i) {
            int length = fmt(command, sizeof(command), "\x1b_G{}\x1b\\", bad[i]);
            check_true(length > 0); check_equal(image_feed(&terminal, command), CLEARTTY_INVALID_DATA);
            cleartty_vt_parser_reset(&terminal.parser);
        }
        check_equal(probe.count, (size_t)0u);
    }
    it("renders indexed Unicode placeholders and coalesces a complete2x2 rectangle") {
        size_t copied, length;
        char text[256];
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=42,p=7,U=1,q=2,c=2,r=2,f=24,s=1,v=2;/wAA/wAA\x1b\\"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, 0u); check_equal(terminal.screen.cursor_row, 0u);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)0u);
        check_equal(image_feed(&terminal, "\x1b[38;5;42;58;5;7m"
            IMAGE_PH IMAGE_ROW0 IMAGE_ROW0 IMAGE_PH IMAGE_ROW0 IMAGE_ROW1 "\r\n"
            IMAGE_PH IMAGE_ROW1 IMAGE_ROW0 IMAGE_PH IMAGE_ROW1 IMAGE_ROW1), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u);
        check_equal(state.images.draws[0].image_id, 42u);
        check_equal(state.images.draws[0].clip_width, 2.f); check_equal(state.images.draws[0].clip_height, 2.f);
        check_equal(state.images.draws[0].width, 2.f); check_equal(state.images.draws[0].height, 2.f);
        cleartty_grapheme_metadata metadata;
        check_equal(cleartty_grapheme_get_metadata(state.graphemes, &state.cells[0].codepoint, &metadata), CLEARTTY_OK);
        check_equal(metadata.foreground_index, 42u); check_equal(metadata.underline_index, 7u);
        check_equal(cleartty_screen_copy_text(&terminal.screen, text, sizeof(text), &length), CLEARTTY_OK);
        check_not_null(strstr(text, IMAGE_PH IMAGE_ROW0 IMAGE_ROW0));
        check_equal(image_feed(&terminal, "\x1b_Ga=d,d=Z,z=0\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u); /* Physical deletion does not delete the template. */
        check_equal(image_feed(&terminal, "\x1b_Ga=d,d=i,i=42,p=7\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)0u);
        check_equal(cleartty_screen_copy_text(&terminal.screen, text, sizeof(text), &length), CLEARTTY_OK);
        check_not_null(strstr(text, IMAGE_PH IMAGE_ROW0 IMAGE_ROW0));
    }
    it("inherits row column and high image bits only across compatible neighboring placeholders") {
        size_t copied;
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=33554474,p=7,U=1,q=2,c=3,r=1,f=24,s=1,v=1;/wAA\x1b\\"
            "\x1b[38;2;0;0;42;58;2;0;0;7m"
            IMAGE_PH IMAGE_ROW0 IMAGE_ROW0 IMAGE_ROW2 IMAGE_PH IMAGE_PH), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u);
        check_equal(state.images.draws[0].image_id, 33554474u); check_equal(state.images.draws[0].clip_width, 3.f);
        check_equal(image_feed(&terminal, "\x1b[H" IMAGE_PH IMAGE_ROW0 IMAGE_ROW0 IMAGE_ROW2
            "\x1b[38;5;42m" IMAGE_PH IMAGE_PH "\x1b[K"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u); check_equal(state.images.draws[0].clip_width, 1.f);
    }
    it("distinguishes default foreground from explicitly authored white image IDs") {
        size_t copied;
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=16777215,U=1,q=2,c=2,r=1,f=24,s=1,v=1;/wAA\x1b\\"
            IMAGE_PH "\x1b[38;2;255;255;255m" IMAGE_PH "\x1b[39m" IMAGE_PH), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u); check_equal(state.images.draws[0].clip_x, 1.f);
        check_equal(state.images.draws[0].clip_width, 1.f);
    }
    it("preserves placeholder metadata across snapshot import and reflow without adding glyph instances") {
        size_t copied, count;
        cleartty_cell_text instances[8];
        check_equal(image_feed(&terminal, "abcd\x1b_Ga=T,i=42,p=7,U=1,q=2,c=2,r=1,f=24,s=1,v=1;/wAA\x1b\\"
            "\x1b[38;5;42;58;5;7m" IMAGE_PH IMAGE_ROW0 IMAGE_ROW0 IMAGE_PH), CLEARTTY_OK);
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &next, 4u, 4u, 4u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &next.screen), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &old, 4u, 4u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&old, &next.screen, &copied), CLEARTTY_OK);
        check_equal(old.images.count, (size_t)1u); check_equal(old.images.draws[0].clip_y, 1.f);
        check_equal(cleartty_cell_builder_build_row(&old, 1u, instances, 8u, &count), CLEARTTY_OK); check_equal(count, (size_t)0u);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        uint32_t imported;
        check_equal(cleartty_grapheme_store_import(state.graphemes, state.cells, 32u,
            old.graphemes, old.cells[4].codepoint, &imported), CLEARTTY_OK);
        cleartty_grapheme_metadata metadata;
        check_equal(cleartty_grapheme_get_metadata(state.graphemes, &imported, &metadata), CLEARTTY_OK);
        check_equal(metadata.foreground_index, 42u); check_equal(metadata.underline_index, 7u);
    }
    it("rejects malformed diacritic data instead of guessing coordinates") {
        size_t copied;
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=42,U=1,q=2,c=2,r=1,f=24,s=1,v=1;/wAA\x1b\\"
            "\x1b[38;5;42m" IMAGE_PH "\xcc\x80"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_INVALID_DATA);
    }
    it("positions relative children from pins without moving the cursor and rejects cycles before commit") {
        size_t copied;
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=1,p=1,C=1,c=1,r=1,f=24,s=1,v=1;/wAA\x1b\\"
            "\x1b_Ga=T,i=2,p=2,P=1,Q=1,H=1,V=1,c=1,r=1,f=24,s=1,v=1;AP8A\x1b\\"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, 0u); check_equal(terminal.screen.cursor_row, 0u);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)2u); check_equal(state.images.draws[1].x, 1.f);
        check_equal(image_feed(&terminal, "\x1b_Ga=p,i=1,p=1,P=2,Q=2\x1b\\"), CLEARTTY_INVALID_DATA);
        check_not_null(strstr(probe.bytes, "ECYCLE:")); cleartty_vt_parser_reset(&terminal.parser);
        check_equal(image_feed(&terminal, "\x1b[2;2H\x1b_Ga=p,i=1,p=1,C=1,c=1,r=1\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.draws[1].x, 2.f); check_within((double)state.images.draws[1].y, 2.25, 0.000001);
        check_equal(image_feed(&terminal, "\x1b_Ga=d,d=i,i=1,p=1\x1b\\"), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b_Ga=p,i=2,C=1\x1b\\"), CLEARTTY_INVALID_DATA);
        check_not_null(strstr(probe.bytes, "ENOENT:"));
    }
    it("supports relative chains through depth16 and rejects the next edge and missing parents") {
        char command[160];
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=1,p=1,C=1,f=24,s=1,v=1;/wAA\x1b\\"), CLEARTTY_OK);
        for (unsigned p = 2u; p <= 17u; ++p) {
            int length = fmt(command, sizeof(command), "\x1b_Ga=p,i=1,p={},P=1,Q={}\x1b\\", p, p - 1u);
            check_true(length > 0); check_equal(image_feed(&terminal, command), CLEARTTY_OK);
        }
        check_equal(image_feed(&terminal, "\x1b_Ga=p,i=1,p=18,P=1,Q=17\x1b\\"), CLEARTTY_CAPACITY_EXCEEDED);
        check_not_null(strstr(probe.bytes, "ETOODEEP:")); cleartty_vt_parser_reset(&terminal.parser);
        check_equal(image_feed(&terminal, "\x1b_Ga=p,i=1,p=18,P=99,Q=1\x1b\\"), CLEARTTY_INVALID_DATA);
        check_not_null(strstr(probe.bytes, "ENOPARENT:"));
    }
    it("derives relative virtual-parent positions from text and removes dependencies with that template") {
        size_t copied;
        check_equal(image_feed(&terminal, "\x1b_Ga=T,i=42,p=7,U=1,q=2,c=1,r=1,f=24,s=1,v=1;/wAA\x1b\\"
            "\x1b_Ga=T,i=2,p=2,P=42,Q=7,H=-1,V=1,q=2,c=1,r=1,f=24,s=1,v=1;AP8A\x1b\\"
            "\x1b[2;4H\x1b[38;5;42;58;5;7m" IMAGE_PH IMAGE_ROW0 IMAGE_ROW0), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)2u); check_equal(state.images.draws[1].x, 2.f);
        check_within((double)state.images.draws[1].y, 2.25, 0.000001);
        check_equal(image_feed(&terminal, "\x1b[2;4H\x1b[K"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK); check_equal(state.images.count, (size_t)0u);
        check_equal(image_feed(&terminal, IMAGE_PH IMAGE_ROW0 IMAGE_ROW0), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK); check_equal(state.images.count, (size_t)2u);
        check_equal(image_feed(&terminal, "\x1b_Ga=d,d=i,i=42,p=7\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK); check_equal(state.images.count, (size_t)0u);
    }
    it("coalesces more than512 adjacent placeholder cells without exceeding the bounded draw list") {
        char packet[4300]; size_t copied;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &next, 1u, 1024u), CLEARTTY_OK);
        next.screen.cell_width = next.screen.cell_height = 1u;
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &old, 1u, 1024u), CLEARTTY_OK);
        const char *header = "\x1b_Ga=T,i=42,p=7,U=1,q=2,c=1024,r=1,f=24,s=1024,v=1;";
        size_t length = strlen(header);
        memcpy(packet, header, length); memset(packet + length, 'A', 4096u); memcpy(packet + length + 4096u, "\x1b\\", 3u);
        check_equal(image_feed(&next, packet), CLEARTTY_OK);
        check_equal(image_feed(&next, "\x1b[38;5;42;58;5;7m" IMAGE_PH IMAGE_ROW0 IMAGE_ROW0), CLEARTTY_OK);
        for (unsigned col = 1u; col < 1024u; ++col) check_equal(image_feed(&next, IMAGE_PH), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&old, &next.screen, &copied), CLEARTTY_OK);
        check_equal(old.images.count, (size_t)1u); check_equal(old.images.draws[0].clip_width, 1024.f);
    }
    it("fails explicitly when independent placeholder fragments exceed the512-draw budget") {
        size_t copied;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &next, 40u, 40u), CLEARTTY_OK);
        next.screen.cell_width = next.screen.cell_height = 1u;
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &old, 40u, 40u), CLEARTTY_OK);
        check_equal(image_feed(&next, "\x1b_Ga=T,i=42,p=7,U=1,q=2,c=40,r=40,f=24,s=1,v=1;/wAA\x1b\\"
            "\x1b[38;5;42;58;5;7m"), CLEARTTY_OK);
        for (unsigned row = 0u; row < 40u; ++row) {
            cleartty_screen_set_cursor(&next.screen, row, 0u);
            for (unsigned col = 0u; col < 20u; ++col)
                check_equal(image_feed(&next, IMAGE_PH IMAGE_ROW0 IMAGE_ROW0 " "), CLEARTTY_OK);
        }
        check_equal(cleartty_render_state_sync(&old, &next.screen, &copied), CLEARTTY_CAPACITY_EXCEEDED);
    }
    it("isolates relative graphs across alternate screen banks and retains dependencies through reflow") {
        size_t copied;
        check_equal(image_feed(&terminal, "abcdef\x1b_Ga=T,i=1,p=1,C=1,c=1,r=1,f=24,s=1,v=1;/wAA\x1b\\"
            "\x1b_Ga=p,i=1,p=2,P=1,Q=1,H=1,V=0,c=1,r=1\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &next, 4u, 4u, 4u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &next.screen), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &old, 4u, 4u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&old, &next.screen, &copied), CLEARTTY_OK);
        check_equal(old.images.count, (size_t)2u); check_equal(old.images.draws[1].x, 3.f);
        check_equal(image_feed(&terminal, "\x1b[?1049h\x1b_Ga=T,i=1,p=1,C=1,c=1,r=1,f=24,s=1,v=1;AP8A\x1b\\"
            "\x1b_Ga=p,i=1,p=2,P=1,Q=1,H=-1,V=0,c=1,r=1\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(image_feed(&terminal, "\x1b[?1049l"), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)2u);
    }
}
