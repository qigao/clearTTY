#include <cleartty/terminal.h>
#include <cleartty/render_state.h>
#include <cleartty/hyperlink.h>
#include "../src/common/image_codec.h"
#include "allocation_fixture.h"
#include "raster_fixture.h"
#include <tinytest.h>

static cleartty_status media_feed(cleartty_terminal *terminal, const char *text) {
    return cleartty_terminal_feed(terminal, (const uint8_t *)text, strlen(text));
}
static const char media_red[] = "\x1b_Ga=T,i=1,C=1,q=2,f=32,s=1,v=1;/wAA/w==\x1b\\";
static const char media_frame[] = "\x1b_Ga=f,i=1,q=2,f=32,s=1,v=1;AP8A/w==\x1b\\";
static const char media_link[] = "\x1b]8;;https://selected.test/\x1b\\L\x1b]8;;\x1b\\";

typedef struct media_source_probe {
    stl_allocator seen, foreign;
    cleartty_status status;
    unsigned mode;
    size_t calls;
    bool name_selected;
} media_source_probe;
static cleartty_status media_source_read(stl_allocator allocator,void *context,
    const cleartty_image_source *source,cleartty_owned_bytes *out) {
    media_source_probe *probe=context;
    probe->seen=allocator; ++probe->calls;
    allocation_probe *memory=allocator.context;
    for (size_t i=0u;i<ALLOCATION_TEST_BLOCKS;++i)
        if (memory->blocks[i].data==source->name.data && memory->blocks[i].bytes==7u)
            probe->name_selected=true;
    if (!vstr_eq(source->name,vstr_from_cstr("/file"))) return CLEARTTY_INVALID_ARGUMENT;
    if (probe->mode==2u) return probe->status;
    if (probe->mode==3u) { out->allocator=allocator; return probe->status; }
    const uint8_t red[]={255u,0u,0u};
    /* Valid independent provider storage above the core's bound: the core must
     * reject before decoding, then release the actual length+1 extent. */
    static const char oversized[CLEARTTY_IMAGE_MAX_SOURCE_BYTES+1u]={0};
    vstr data=probe->mode==4u?vstr_from_buf(oversized,sizeof(oversized)):
        probe->mode==5u?vstr_from_cstr(""):vstr_from_buf((const char *)red,sizeof(red));
    cleartty_status status=cleartty_owned_bytes_copy(probe->mode==1u?probe->foreign:allocator,
        data,SIZE_MAX,out);
    return status==CLEARTTY_OK?probe->status:status;
}
static const char media_external[]="\x1b_Ga=q,i=2,q=2,t=f,f=24,s=1,v=1;L2ZpbGU=\x1b\\";
static const char media_pending[]="\x1b_Ga=T,i=77,C=1,f=32,s=1,v=1,m=1;/wAA\x1b\\";
typedef struct media_reply_probe { char bytes[128]; size_t length; } media_reply_probe;
static cleartty_status media_reply(void *context,const uint8_t *bytes,size_t length) {
    media_reply_probe *probe=context;
    if (length>=sizeof(probe->bytes)-probe->length) return CLEARTTY_CAPACITY_EXCEEDED;
    memcpy(probe->bytes+probe->length,bytes,length); probe->length+=length;
    probe->bytes[probe->length]=0; return CLEARTTY_OK;
}

suite("selected retained media allocation") {
    static allocation_probe memory, other;
    static cleartty_terminal terminal, destination;
    static cleartty_render_state snapshot;
    static cleartty_image_draw_list retained;
    static size_t baseline, baseline_live;
    static uint8_t *decoded;
    static uint32_t width, height;
    static tstr encoded;
    static media_source_probe source;
    static media_reply_probe reply;
    before_each() {
        memory = other = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        terminal = destination = (cleartty_terminal){0}; snapshot = (cleartty_render_state){0};
        retained = (cleartty_image_draw_list){0}; decoded = NULL; encoded = NULL; width = 7u; height = 9u;
        check_equal(cleartty_terminal_init_with_history(allocation_probe_allocator(&memory), &terminal, 3u, 8u, 3u), CLEARTTY_OK);
        terminal.screen.cell_width = 8u; terminal.screen.cell_height = 16u;
        baseline = memory.used; baseline_live = memory.live; memory.calls = 0u; memory.peak = baseline;
        source=(media_source_probe){.foreign=allocation_probe_allocator(&other)};
        reply=(media_reply_probe){0};
    }
    after_each() {
        if (decoded != NULL) {
            stl_allocator allocator = allocation_probe_allocator(&other);
            allocator.deallocate(allocator.context, decoded, (size_t)width*height*4u); decoded = NULL;
        }
        tstr_free(encoded); encoded = NULL;
        cleartty_image_draw_clear(&retained); cleartty_render_state_destroy(&snapshot);
        cleartty_terminal_destroy(&destination); cleartty_terminal_destroy(&terminal);
        check_equal(memory.used, (size_t)0u); check_equal(memory.live, (size_t)0u);
        check_equal(other.used, (size_t)0u); check_equal(other.live, (size_t)0u);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("preserves partial bytes and quiet policy when continuation growth refuses capacity=%u",capacity) {
        check_equal(cleartty_vt_parser_set_reply(&terminal.parser,&reply,media_reply),CLEARTTY_OK);
        check_equal(media_feed(&terminal,media_pending),CLEARTTY_OK);
        size_t held=memory.used,calls=memory.calls;
        memory.fail_at=calls+1u; memory.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(media_feed(&terminal,"\x1b_Gq=2,m=0;AAAA\x1b\\"),capacity?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_equal(memory.calls,calls+1u); check_equal(memory.used,held); check_equal(reply.length,(size_t)0u);
        /* Explicit later caller operation verifies rollback, without any
         * production retry/replay. Failed q=2 must not suppress the old reply. */
        memory.fail_at=0u;
        check_equal(media_feed(&terminal,"\x1b_Gm=0;/w==\x1b\\"),CLEARTTY_OK);
        check_equal(reply.bytes,"\x1b_Gi=77;OK\x1b\\");
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&snapshot,3u,8u),CLEARTTY_OK);
        size_t copied; check_equal(cleartty_render_state_sync(&snapshot,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(snapshot.images.count,(size_t)1u);
        uint32_t w,h; const uint8_t *pixels=cleartty_image_pixels_data(snapshot.images.draws[0].pixels,&w,&h);
        const uint8_t expected[]={255u,0u,0u,255u}; check_equal(pixels,expected,sizeof(expected));
    }
    }
    it("charges old and new staging together and rejects growth with no remaining selected capacity") {
        check_equal(media_feed(&terminal,media_pending),CLEARTTY_OK);
        size_t held=memory.used,calls=memory.calls;
        memory.limit=held;
        check_equal(media_feed(&terminal,"\x1b_Gm=1;AAAA\x1b\\"),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memory.used,held); check_equal(memory.calls,calls+1u);
        memory.limit=SIZE_MAX; memory.peak=held;
        check_equal(media_feed(&terminal,"\x1b_Gm=1;AAAA\x1b\\"),CLEARTTY_OK);
        check_greater(memory.used,held); check_greater(memory.peak,memory.used);
        check_equal(media_feed(&terminal,"\x1b_G\x18"),CLEARTTY_OK);
        check_equal(memory.live,baseline_live+2u); /* Only lazy store and budget. */
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    for (size_t point=1u;point<=3u;++point) {
    it("rolls back partial-transfer clone store owner and backing refusal capacity=%u point=%zu",capacity,point) {
        check_equal(media_feed(&terminal,media_pending),CLEARTTY_OK);
        check_equal(cleartty_terminal_init_with_history(allocation_probe_allocator(&other),&destination,3u,8u,3u),CLEARTTY_OK);
        check_equal(media_feed(&destination,"D"),CLEARTTY_OK);
        size_t original=memory.used,target=other.used; uint64_t generation=destination.screen.generation;
        other.calls=0u; other.fail_at=point; other.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(cleartty_screen_copy_resized(&terminal.screen,&destination.screen),capacity?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_equal(other.calls,point); check_equal(other.used,target); check_equal(memory.used,original);
        check_equal(destination.screen.generation,generation); check_equal(destination.screen.cells[0].codepoint,(uint32_t)'D');
        check_null(destination.screen.images);
        check_equal(media_feed(&terminal,"\x1b_Gm=0,q=2;/w==\x1b\\"),CLEARTTY_OK);
    }
    }
    }
    it("clones partial bytes independently and completes differently in each selected domain") {
        check_equal(media_feed(&terminal,media_pending),CLEARTTY_OK);
        check_equal(cleartty_terminal_init_with_history(allocation_probe_allocator(&other),&destination,3u,8u,3u),CLEARTTY_OK);
        size_t original=memory.used; other.calls=0u;
        check_equal(cleartty_screen_copy_resized(&terminal.screen,&destination.screen),CLEARTTY_OK);
        check_equal(other.calls,(size_t)3u); check_equal(memory.used,original);
        check_equal(media_feed(&destination,"\x1b_Gm=0,q=2;AA==\x1b\\"),CLEARTTY_OK);
        check_equal(media_feed(&terminal,"\x1b_Gm=0,q=2;/w==\x1b\\"),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&snapshot,3u,8u),CLEARTTY_OK);
        size_t copied; uint32_t w,h;
        check_equal(cleartty_render_state_sync(&snapshot,&terminal.screen,&copied),CLEARTTY_OK);
        const uint8_t *pixels=cleartty_image_pixels_data(snapshot.images.draws[0].pixels,&w,&h);
        check_equal(pixels[3],(uint8_t)255u);
        check_equal(cleartty_render_state_sync(&snapshot,&destination.screen,&copied),CLEARTTY_OK);
        pixels=cleartty_image_pixels_data(snapshot.images.draws[0].pixels,&w,&h); check_equal(pixels[3],(uint8_t)0u);
        cleartty_terminal_destroy(&terminal);
        check_equal(pixels[0],(uint8_t)255u); check_equal(pixels[3],(uint8_t)0u);
    }
    for (unsigned reset=0u;reset<2u;++reset) {
    it("releases selected partial staging on parser reset or CAN reset=%u",reset) {
        check_equal(media_feed(&terminal,"\x1b_Ga=q,q=2,f=24,s=1,v=1;/wAA\x1b\\"),CLEARTTY_OK);
        size_t metadata=memory.used;
        check_equal(media_feed(&terminal,media_pending),CLEARTTY_OK); check_greater(memory.used,metadata);
        if (reset) cleartty_vt_parser_reset(&terminal.parser);
        else check_equal(media_feed(&terminal,"\x1b_G\x18"),CLEARTTY_OK);
        check_equal(memory.used,metadata);
    }
    }
    it("admits exactly24MiB of staged payload then rejects another byte before allocating") {
        enum { chunk=4096, payload_max=24*1024*1024 };
        const char first[]="\x1b_Ga=q,i=9,q=2,f=32,s=1,v=1,m=1;",more[]="\x1b_Gm=1;";
        char packet[sizeof(first)+chunk+3u];
        memcpy(packet,first,sizeof(first)-1u); memset(packet+sizeof(first)-1u,'A',chunk);
        memcpy(packet+sizeof(first)-1u+chunk,"\x1b\\",3u);
        check_equal(media_feed(&terminal,packet),CLEARTTY_OK);
        memcpy(packet,more,sizeof(more)-1u); memset(packet+sizeof(more)-1u,'A',chunk);
        memcpy(packet+sizeof(more)-1u+chunk,"\x1b\\",3u);
        for (size_t i=1u;i<payload_max/chunk;++i) check_equal(media_feed(&terminal,packet),CLEARTTY_OK);
        size_t held=memory.used,calls=memory.calls;
        check_equal(media_feed(&terminal,"\x1b_Gm=0;A\x1b\\"),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memory.used,held); check_equal(memory.calls,calls);
        /* Empty final chunk admits the existing exact bound; its decoded raw
         * length then fails the authored1x1 dimensions, rather than staging. */
        check_equal(media_feed(&terminal,"\x1b_Gm=0;\x1b\\"),CLEARTTY_INVALID_DATA);
        check_equal(memory.live,baseline_live+2u);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    for (size_t point=1u;point<=4u;++point) {
    it("propagates selected external payload and decoded-pixel refusal without retaining candidates capacity=%u point=%zu",capacity,point) {
        /* Admit metadata first. The four points own encoded staging, decoded
         * name, reader data and RGBA respectively. */
        check_equal(media_feed(&terminal,"\x1b_Ga=q,q=2,f=24,s=1,v=1;/wAA\x1b\\"),CLEARTTY_OK);
        size_t retained_bytes=memory.used;
        memory.calls=0u; memory.fail_at=point;
        memory.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(cleartty_vt_parser_set_image_source(&terminal.parser,&source,media_source_read),CLEARTTY_OK);
        check_equal(media_feed(&terminal,media_external),capacity?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_equal(source.calls,point<=2u?(size_t)0u:(size_t)1u); check_equal(memory.calls,point);
        if (point>2u) { check_true(source.seen.context==&memory); check_true(source.name_selected); }
        check_equal(memory.used,retained_bytes); check_equal(other.calls,(size_t)0u);
    }
    }
    }
    for (unsigned foreign=0u;foreign<2u;++foreign) {
    for (unsigned error=0u;error<3u;++error) {
    it("releases actual partial external owner and preserves the original error foreign=%u error=%u",foreign,error) {
        const cleartty_status errors[]={CLEARTTY_IO_ERROR,CLEARTTY_OUT_OF_MEMORY,CLEARTTY_CAPACITY_EXCEEDED};
        source.mode=foreign; source.status=errors[error];
        check_equal(cleartty_vt_parser_set_image_source(&terminal.parser,&source,media_source_read),CLEARTTY_OK);
        check_equal(media_feed(&terminal,media_external),errors[error]);
        check_equal(source.calls,(size_t)1u); check_equal(other.used,(size_t)0u);
        cleartty_terminal_destroy(&terminal); check_equal(memory.used,(size_t)0u);
    }
    }
    }
    for (unsigned kind=1u;kind<=5u;++kind) {
    it("rejects foreign missing malformed oversized or empty external data before publishing pixels kind=%u",kind) {
        source.mode=kind;
        check_equal(cleartty_vt_parser_set_image_source(&terminal.parser,&source,media_source_read),CLEARTTY_OK);
        check_equal(media_feed(&terminal,media_external),kind==4u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_INVALID_DATA);
        check_equal(source.calls,(size_t)1u); check_equal(other.used,(size_t)0u);
        cleartty_terminal_destroy(&terminal); check_equal(memory.used,(size_t)0u);
    }
    }
    it("releases selected external source and query pixels after exact decoding") {
        check_equal(media_feed(&terminal,"\x1b_Ga=q,q=2,f=24,s=1,v=1;/wAA\x1b\\"),CLEARTTY_OK);
        size_t retained_bytes=memory.used; memory.calls=0u;
        check_equal(cleartty_vt_parser_set_image_source(&terminal.parser,&source,media_source_read),CLEARTTY_OK);
        check_equal(media_feed(&terminal,media_external),CLEARTTY_OK);
        check_equal(source.calls,(size_t)1u); check_equal(memory.calls,(size_t)4u);
        check_true(source.name_selected);
        check_true(source.seen.context==&memory); check_true(source.seen.allocate==allocation_probe_allocate);
        check_equal(memory.used,retained_bytes); check_equal(other.calls,(size_t)0u);
    }
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    for (size_t failure = 1u; failure <= 7u; ++failure) {
    it("propagates store budget staging payload or pixel-owner failure capacity=%u point=%zu", capacity, failure) {
        memory.fail_at = failure; memory.failure = capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY;
        check_equal(media_feed(&terminal, media_red), capacity != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
        check_equal(memory.calls, failure);
        cleartty_terminal_destroy(&terminal); check_equal(memory.used, (size_t)0u);
    }
    }
    }
    it("charges pixels once until the last independent draw releases after Screen and snapshot destruction") {
        check_equal(media_feed(&terminal, media_red), CLEARTTY_OK); check_equal(memory.calls, (size_t)7u);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &snapshot, 3u, 8u), CLEARTTY_OK);
        size_t copied; check_equal(cleartty_render_state_sync(&snapshot, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(snapshot.images.count, (size_t)1u);
        cleartty_image_draw draw = snapshot.images.draws[0];
        check_equal(cleartty_image_draw_append(&retained, &draw), CLEARTTY_OK);
        check_equal(cleartty_image_draw_append(&retained, &draw), CLEARTTY_OK);
        check_equal(memory.calls, (size_t)7u);
        cleartty_terminal_destroy(&terminal);
        check_equal(memory.live, (size_t)3u); size_t bytes = memory.used; check_greater(bytes, (size_t)4u);
        cleartty_render_state_destroy(&snapshot); check_equal(memory.used, bytes);
        uint32_t w, h; const uint8_t *pixels = cleartty_image_pixels_data(retained.draws[0].pixels, &w, &h);
        const uint8_t expected[] = {255u, 0u, 0u, 255u};
        check_equal(w, UINT32_C(1)); check_equal(h, UINT32_C(1)); check_equal(pixels, expected, sizeof(expected));
        cleartty_image_draw_clear(&retained); check_equal(memory.used, (size_t)0u);
    }
    it("retains original pixel and budget allocation while clone table metadata uses its own allocator") {
        check_equal(media_feed(&terminal, media_link), CLEARTTY_OK); check_equal(media_feed(&terminal, media_red), CLEARTTY_OK);
        check_equal(cleartty_terminal_init_with_history(allocation_probe_allocator(&other), &destination, 3u, 8u, 3u), CLEARTTY_OK);
        other.calls = 0u;
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &snapshot, 3u, 8u), CLEARTTY_OK);
        size_t copied; check_equal(cleartty_render_state_sync(&snapshot, &terminal.screen, &copied), CLEARTTY_OK);
        cleartty_image_pixels *original = snapshot.images.draws[0].pixels;
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &destination.screen), CLEARTTY_OK);
        check_equal(other.calls, (size_t)3u); /* Hyperlink table, selected URI and image store; no RGBA copy. */
        check_equal(cleartty_render_state_sync(&snapshot, &destination.screen, &copied), CLEARTTY_OK);
        check_true(snapshot.images.draws[0].pixels == original);
        cleartty_terminal_destroy(&terminal); check_equal(memory.live, (size_t)3u);
        char uri[64]; size_t length;
        check_equal(cleartty_screen_copy_hyperlink(&destination.screen, 0u, 0u, uri, sizeof(uri), &length), CLEARTTY_OK);
        check_equal(uri, "https://selected.test/");
        cleartty_terminal_destroy(&destination); check_equal(other.used, (size_t)0u);
        check_equal(memory.live, (size_t)3u);
        cleartty_render_state_destroy(&snapshot); check_equal(memory.used, (size_t)0u);
    }
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    /* Table, its selected URI, image store, then mutable animation metadata. */
    for (size_t failure = 1u; failure <= 4u; ++failure) {
    it("preserves both initialized Screens when link image or animation clone rejects capacity=%u point=%zu", capacity, failure) {
        check_equal(media_feed(&terminal, media_link), CLEARTTY_OK); check_equal(media_feed(&terminal, media_red), CLEARTTY_OK);
        check_equal(media_feed(&terminal, media_frame), CLEARTTY_OK);
        check_equal(cleartty_terminal_init_with_history(allocation_probe_allocator(&other), &destination, 3u, 8u, 3u), CLEARTTY_OK);
        check_equal(media_feed(&destination, "D"), CLEARTTY_OK);
        size_t source_bytes = memory.used, destination_bytes = other.used;
        other.calls = 0u; other.fail_at = failure;
        other.failure = capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY;
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &destination.screen),
            capacity != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
        check_equal(other.calls, failure); check_equal(other.used, destination_bytes); check_equal(memory.used, source_bytes);
        check_equal(destination.screen.cells[0].codepoint, (uint32_t)'D');
        check_null(destination.screen.hyperlinks); check_null(destination.screen.images);
    }
    }
    }
    it("clones mutable animation metadata independently while sharing immutable frame storage") {
        check_equal(media_feed(&terminal, media_red), CLEARTTY_OK); check_equal(media_feed(&terminal, media_frame), CLEARTTY_OK);
        check_equal(cleartty_terminal_init_with_history(allocation_probe_allocator(&other), &destination, 3u, 8u, 3u), CLEARTTY_OK);
        other.calls = 0u;
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &destination.screen), CLEARTTY_OK);
        check_equal(other.calls, (size_t)2u); /* Store and animation, no duplicate RGBA. */
        cleartty_terminal_destroy(&terminal); check_equal(memory.live, (size_t)5u); /* Budget plus two pixels/payloads. */
        cleartty_terminal_destroy(&destination); check_equal(other.used, (size_t)0u); check_equal(memory.used, (size_t)0u);
    }
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    for (size_t failure = 1u; failure <= 7u; ++failure) {
    it("releases failed frame candidates while keeping a retained earlier frame valid capacity=%u point=%zu", capacity, failure) {
        check_equal(media_feed(&terminal, media_red), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &snapshot, 3u, 8u), CLEARTTY_OK);
        size_t copied; check_equal(cleartty_render_state_sync(&snapshot, &terminal.screen, &copied), CLEARTTY_OK);
        size_t calls = memory.calls; memory.fail_at = calls+failure;
        memory.failure = capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY;
        check_equal(media_feed(&terminal, media_frame), capacity != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
        check_equal(memory.calls, calls+failure);
        cleartty_terminal_destroy(&terminal); check_equal(memory.live, (size_t)3u);
        uint32_t w, h; const uint8_t *pixels = cleartty_image_pixels_data(snapshot.images.draws[0].pixels, &w, &h);
        const uint8_t expected[] = {255u, 0u, 0u, 255u}; check_equal(pixels, expected, sizeof(expected));
    }
    }
    }
    it("releases query output immediately while retaining only lazy store metadata") {
        check_equal(media_feed(&terminal, "\x1b_Ga=q,i=1,q=2,f=32,s=1,v=1;/wAA/w==\x1b\\"), CLEARTTY_OK);
        check_equal(memory.calls, (size_t)6u); check_equal(memory.live, baseline_live+2u);
        check_greater(memory.used, baseline);
    }
    it("propagates hyperlink table rejection before publishing its handle") {
        memory.fail_at = 1u; memory.failure = STL_CAPACITY_EXCEEDED;
        check_equal(cleartty_screen_set_hyperlink(&terminal.screen, vstr_from_cstr("https://selected.test/")), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(terminal.screen.hyperlinks); check_equal(terminal.screen.active_hyperlink, (uint16_t)0u);
        check_equal(memory.used, baseline); check_equal(memory.calls, (size_t)1u);
    }
    it("requires explicit output allocators even for a valid raster") {
        stl_allocator invalid = {0};
        check_equal(raster_decode(invalid, vstr_from_buf((const char *)test_raster_png, sizeof(test_raster_png)),
            false, 16u, &decoded, &width, &height), CLEARTTY_INVALID_ARGUMENT);
        check_equal(image_decode(invalid, vstr_from_cstr("/wAA/w=="), 32u, 1u, 1u, false, 0u,
            &decoded, &width, &height), CLEARTTY_INVALID_ARGUMENT);
        check_equal(other.calls, (size_t)0u); check_null(decoded);
    }
    for (unsigned kind = 0u; kind < 3u; ++kind) {
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    it("propagates the first selected raw PNG or JPEG allocation failure with unchanged outputs kind=%u capacity=%u", kind, capacity) {
        stl_allocator allocator = allocation_probe_allocator(&other); other.fail_at = 1u;
        other.failure = capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY;
        cleartty_status status;
        if (kind == 0u) status = image_decode(allocator, vstr_from_cstr("/wAA/w=="), 32u, 1u, 1u,
            false, 0u, &decoded, &width, &height);
        else {
            vstr bytes = vstr_from_buf((const char *)test_raster_png, sizeof(test_raster_png));
            if (kind == 2u) { encoded = test_raster_jpeg(0u); check_not_null(encoded); bytes = tstr_to_v(encoded); }
            status = raster_decode(allocator, bytes, kind == 2u, 16u, &decoded, &width, &height);
        }
        check_equal(status, capacity != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
        check_null(decoded); check_equal(width, UINT32_C(7)); check_equal(height, UINT32_C(9));
        check_equal(other.calls, (size_t)1u); check_equal(other.used, (size_t)0u);
    }
    }
    it("retains exactly one authored RGBA output after releasing scratch kind=%u", kind) {
        stl_allocator allocator = allocation_probe_allocator(&other);
        if (kind == 0u) check_equal(image_decode(allocator, vstr_from_cstr("/wAA/w=="), 32u, 1u, 1u,
            false, 0u, &decoded, &width, &height), CLEARTTY_OK);
        else {
            vstr bytes = vstr_from_buf((const char *)test_raster_png, sizeof(test_raster_png));
            if (kind == 2u) { encoded = test_raster_jpeg(0u); check_not_null(encoded); bytes = tstr_to_v(encoded); }
            check_equal(raster_decode(allocator, bytes, kind == 2u, 16u, &decoded, &width, &height), CLEARTTY_OK);
        }
        if (kind == 0u) check_equal(other.calls, (size_t)2u);
        else check_greater(other.calls, (size_t)1u);
        check_equal(other.live, (size_t)1u);
        check_equal(other.used, (size_t)width*height*4u);
        const uint8_t red[] = {255u, 0u, 0u, 255u}, gray[] = {128u, 128u, 128u, 255u};
        check_equal(decoded, kind == 2u ? gray : red, (size_t)4u);
    }
    }
    for (unsigned jpeg = 0u; jpeg < 2u; ++jpeg) {
    it("frees allocated output when later codec validation fails jpeg=%u", jpeg) {
        encoded = jpeg != 0u ? test_raster_jpeg(0u) : test_raster_palette(true); check_not_null(encoded);
        vstr bytes = tstr_to_v(encoded); if (jpeg != 0u) bytes.len -= 2u;
        check_equal(raster_decode(allocation_probe_allocator(&other), bytes, jpeg != 0u, 16u,
            &decoded, &width, &height), CLEARTTY_INVALID_DATA);
        check_greater(other.calls, (size_t)1u); check_equal(other.used, (size_t)0u); check_null(decoded);
        check_equal(width, UINT32_C(7)); check_equal(height, UINT32_C(9));
    }
    }
}
