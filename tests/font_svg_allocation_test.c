#include "../src/font/svg_private.h"
#include "../src/font/svg_surface.h"
#include <cleartty/font.h>
#include <tinytest.h>
#include "svg_font_fixture.h"
#include "allocation_fixture.h"

static const char svg_allocation_document[] =
    "<svg xmlns='http://www.w3.org/2000/svg'>"
    "<defs><linearGradient id='p' gradientUnits='userSpaceOnUse' x1='64' y1='-768' x2='320' y2='-768'>"
    "<stop stop-color='red'/><stop offset='1' stop-color='currentColor'/></linearGradient>"
    "<clipPath id='clip'><rect x='64' y='-768' width='256' height='256'/></clipPath></defs>"
    "<g id='glyph2' clip-path='url(#clip)' opacity='.75'>"
    "<rect x='64' y='-768' width='256' height='256' fill='url(#p)'/>"
    "<path d='M64 -768L320 -512' fill='none' stroke='currentColor' stroke-width='32'/></g></svg>";
/* The authored2x2 PNG in raster_png_fixture.h, expressed as a data URI. */
static const char svg_allocation_image_document[] =
    "<svg xmlns='http://www.w3.org/2000/svg'><image id='glyph2' x='64' y='-768' width='128' height='128' "
    "href='data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAYAAABytg0kAAAAFklEQVR4nGP4z8DwHwgbGID0fyCHAQA+2AZ7jeAyjgAAAABJRU5ErkJggg=='/></svg>";
static const char svg_allocation_intrinsic_image_document[] =
    "<svg xmlns='http://www.w3.org/2000/svg'><image id='glyph2' transform='translate(64 -768) scale(64)' "
    "href='data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAYAAABytg0kAAAAFklEQVR4nGP4z8DwHwgbGID0fyCHAQA+2AZ7jeAyjgAAAABJRU5ErkJggg=='/></svg>";

suite("SVG selected allocation ownership") {
    static allocation_probe probe;
    static hb_blob_t *blob;
    static hb_face_t *source;
    static FT_Library library;
    static FT_Face face;
    static svg_font *owner;
    static svg_raster raster;
    static svg_allocator_state parser_memory,other_memory,*previous_memory;
    static void *parser_block;
    static bool parser_scope;
    static cleartty_font *font;
    before_each() {
        probe = (allocation_probe){.limit = SIZE_MAX,.failure = STL_OUT_OF_MEMORY};
        check_equal(FT_Init_FreeType(&library),0);
    }
    after_each() {
        if (parser_scope) {
            (void)svg_memory_enter(previous_memory); parser_scope = false;
            svg_free(parser_block); parser_block = NULL;
        }
        cleartty_font_destroy(font); font = NULL;
        svg_raster_destroy(&raster); svg_font_destroy(owner); owner = NULL;
        if (face) { check_equal(FT_Done_Face(face),0); face = NULL; }
        if (library) { check_equal(FT_Done_FreeType(library),0); library = NULL; }
        hb_face_destroy(source); source = NULL; hb_blob_destroy(blob); blob = NULL;
        check_equal(probe.used,(size_t)0u); check_equal(probe.live,(size_t)0u);
    }
    for (unsigned image = 0u; image < 3u; ++image) for (unsigned compressed = 0u; compressed < 2u; ++compressed) {
    it("releases every constructor and raster fault without changing empty output image=%u compressed=%u",image,compressed) {
        const char *documents[] = {svg_allocation_document,svg_allocation_image_document,svg_allocation_intrinsic_image_document};
        blob = test_svg_font(vstr_from_cstr(documents[image]),compressed != 0u,2u,TEST_SVG_VALID);
        check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length);
        source = hb_face_create(blob,0u);
        check_equal(FT_New_Memory_Face(library,(const FT_Byte *)data,(FT_Long)length,0,&face),0);
        check_equal(FT_Set_Pixel_Sizes(face,0u,24u),0);
        check_equal(svg_font_create(allocation_probe_allocator(&probe),source,face,&owner),CLEARTTY_OK);
        check_not_null(owner);
        check_equal(svg_rasterize(owner,2u,128u,128u,&raster),CLEARTTY_OK);
        check_not_null(raster.pixels); check_true(raster.width > 0u); check_true(raster.pixel_bytes > 0u);
        const size_t calls = probe.calls,peak = probe.peak;
        svg_raster_destroy(&raster); svg_font_destroy(owner); owner = NULL;
        check_equal(probe.used,(size_t)0u); check_true(calls > 10u);
        for (unsigned failure = 0u; failure < 2u; ++failure) {
            const stl_status error = failure ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY;
            const cleartty_status expected = failure ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY;
            for (size_t point = 1u; point <= calls; ++point) {
                probe = (allocation_probe){.limit = SIZE_MAX,.fail_at = point,.failure = error};
                cleartty_status status = svg_font_create(allocation_probe_allocator(&probe),source,face,&owner);
                if (status == CLEARTTY_OK) status = svg_rasterize(owner,2u,128u,128u,&raster);
                info("image=%u compressed=%u failure=%u point=%zu/%zu",image,compressed,failure,point,calls);
                check_equal(status,expected); check_null(raster.pixels);
                svg_font_destroy(owner); owner = NULL;
                check_equal(probe.used,(size_t)0u); check_equal(probe.live,(size_t)0u);
            }
        }
        for (unsigned below = 0u; below < 2u; ++below) {
            probe = (allocation_probe){.limit = peak-below,.failure = STL_OUT_OF_MEMORY};
            cleartty_status status = svg_font_create(allocation_probe_allocator(&probe),source,face,&owner);
            if (status == CLEARTTY_OK) status = svg_rasterize(owner,2u,128u,128u,&raster);
            check_equal(status,below ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK);
            svg_raster_destroy(&raster); svg_font_destroy(owner); owner = NULL;
            check_equal(probe.used,(size_t)0u);
        }
    }
    }
    it("keeps transferred RGBA alive after its SVG owner and input descriptor retire") {
        blob = test_svg_font(vstr_from_cstr(svg_allocation_document),false,2u,TEST_SVG_VALID);
        check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length);
        source = hb_face_create(blob,0u);
        check_equal(FT_New_Memory_Face(library,(const FT_Byte *)data,(FT_Long)length,0,&face),0);
        check_equal(FT_Set_Pixel_Sizes(face,0u,24u),0);
        stl_allocator selected = allocation_probe_allocator(&probe);
        check_equal(svg_font_create(selected,source,face,&owner),CLEARTTY_OK);
        selected = (stl_allocator){0};
        check_equal(svg_rasterize(owner,2u,128u,128u,&raster),CLEARTTY_OK);
        check_not_null(raster.pixels); size_t extent = raster.pixel_bytes;
        uint8_t first = raster.pixels[0];
        svg_font_destroy(owner); owner = NULL;
        check_equal(probe.used,extent); check_equal(probe.live,(size_t)1u);
        check_equal(raster.pixels[0],first);
        svg_raster_destroy(&raster); check_equal(probe.used,(size_t)0u);
        svg_raster_destroy(&raster); check_equal(probe.used,(size_t)0u);
    }
    it("forwards the parent font allocator and preserves its first failure through SVG construction") {
        blob = test_svg_font(vstr_from_cstr(svg_allocation_document),true,2u,TEST_SVG_VALID);
        check_not_null(blob); unsigned length; const char *data = hb_blob_get_data(blob,&length);
        const cleartty_font_options options = {16u,128u,128u,8u,true};
        check_equal(cleartty_font_create(allocation_probe_allocator(&probe),vstr_from_buf(data,length),&options,&font),CLEARTTY_OK);
        const size_t calls = probe.calls;
        cleartty_font_destroy(font); font = NULL; check_equal(probe.used,(size_t)0u);
        for (unsigned failure = 0u; failure < 2u; ++failure) for (size_t point = 1u; point <= calls; ++point) {
            probe = (allocation_probe){.limit = SIZE_MAX,.fail_at = point,
                .failure = failure ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY};
            info("parent font failure=%u point=%zu/%zu",failure,point,calls);
            check_equal(cleartty_font_create(allocation_probe_allocator(&probe),vstr_from_buf(data,length),&options,&font),
                failure ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
            check_null(font); check_equal(probe.used,(size_t)0u); check_equal(probe.live,(size_t)0u);
        }
    }
    it("preserves parser reallocation input and its original allocator on failure") {
        parser_memory = (svg_allocator_state){.allocator = allocation_probe_allocator(&probe)};
        previous_memory = svg_memory_enter(&parser_memory); parser_scope = true;
        parser_block = svg_alloc(32u); char *bytes = parser_block; check_not_null(bytes); memset(bytes,0x55,32u);
        size_t used = probe.used;
        probe.fail_at = probe.calls+1u; probe.failure = STL_CAPACITY_EXCEEDED;
        check_null(svg_realloc(bytes,64u)); check_equal(parser_memory.failure,CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(probe.used,used); check_equal(parser_memory.bytes,used);
        for (unsigned i = 0u; i < 32u; ++i) check_equal((unsigned char)bytes[i],(unsigned char)0x55u);
        /* Free uses the block header, even with another active allocation scope. */
        other_memory = (svg_allocator_state){.allocator = cleartty_heap_allocator()};
        (void)svg_memory_enter(&other_memory); svg_free(parser_block); parser_block = NULL;
        (void)svg_memory_enter(previous_memory); parser_scope = false;
        check_equal(probe.used,(size_t)0u); check_equal(parser_memory.bytes,(size_t)0u);
    }
    it("charges simultaneous old and candidate parser storage during growth") {
        parser_memory = (svg_allocator_state){.allocator = allocation_probe_allocator(&probe)};
        previous_memory = svg_memory_enter(&parser_memory); parser_scope = true;
        parser_block = svg_alloc(64u); char *bytes = parser_block; check_not_null(bytes); memset(bytes,0x33,64u);
        const size_t old = probe.used;
        char *grown = svg_realloc(bytes,128u); if (grown) parser_block = grown; check_not_null(grown);
        check_equal(probe.peak,old+probe.used);
        for (unsigned i = 0u; i < 64u; ++i) check_equal((unsigned char)grown[i],(unsigned char)0x33u);
        svg_free(parser_block); parser_block = NULL; (void)svg_memory_enter(previous_memory); parser_scope = false;
        check_equal(parser_memory.bytes,(size_t)0u);
    }
    it("rejects parser-domain overlap before requesting upstream storage") {
        parser_memory = (svg_allocator_state){.allocator = allocation_probe_allocator(&probe)};
        previous_memory = svg_memory_enter(&parser_memory); parser_scope = true;
        parser_block = svg_alloc(SVG_PARSER_BYTES/2u); check_not_null(parser_block);
        size_t used = probe.used,calls = probe.calls;
        check_null(svg_realloc(parser_block,SVG_PARSER_BYTES/2u));
        check_equal(parser_memory.failure,CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(probe.used,used); check_equal(probe.calls,calls);
        check_null(svg_alloc(1u)); check_equal(probe.calls,calls);
    }
    it("rejects missing allocator before touching font handles or output") {
        const stl_allocator absent = {0};
        check_equal(svg_font_create(absent,NULL,NULL,&owner),CLEARTTY_INVALID_ARGUMENT);
        check_null(owner); check_equal(probe.calls,(size_t)0u);
    }
}
