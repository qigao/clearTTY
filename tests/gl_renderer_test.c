#include "font_queries_fixture.h"
#include <cleartty/gl_renderer.h>
#include <tinytest.h>
#include <windows.h>
#include <glad/glad.h>
#include <cleartty/terminal.h>
#include "font_fixture.h"
#include "color_layers_fixture.h"
#include "bitmap_font_fixture.h"
#include "sbix_overlay_fixture.h"
#include "svg_font_fixture.h"
#include "svg_length_fixture.h"
#include "svg_initial_size_fixture.h"
#include "raster_fixture.h"
#include "svg_mask_fixture.h"
#include "svg_image_mask_fixture.h"
#include "svg_linear_mask_fixture.h"
#include "svg_vector_fixture.h"
#include "svg_join_fixture.h"
#include "svg_arcs_fixture.h"
#include "svg_clip_fixture.h"
#include "bdf_font_fixture.h"
#include "font_style_fixture.h"
#include "pcf_font_fixture.h"
#include "winfont_fixture.h"
#include "pe_font_fixture.h"
#include "font_compression_fixture.h"
#include "font_charset_fixture.h"
#include "fnt_charset_fixture.h"
#include "colr_font_fixture.h"
#include "../src/font/colr_blend_internal.h"
#include <string.h>
#include <math.h>
static cleartty_gpu_budget test_gpu_budget;

static cleartty_status make_raw_renderer_options(HWND window, float min_contrast,
                                            bool linear_correction, cleartty_gl_renderer **out) {
    static const uint8_t atlas[] = {255u, 128u, 0u, 255u};
    cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)};
    config.native_window = window;
    config.rows = config.cols = 2u;
    config.cell_width = config.cell_height = 16u;
    config.atlas_width = config.atlas_height = 2u;
    config.atlas_pixels = atlas;
    config.atlas_length = sizeof(atlas);
    config.min_contrast = min_contrast;
    config.linear_correction = linear_correction;
    return cleartty_gl_renderer_create(&config, out);
}

static cleartty_status make_raw_renderer(HWND window, float min_contrast, cleartty_gl_renderer **out) {
    return make_raw_renderer_options(window, min_contrast, false, out);
}

static double encode_luminance(double linear) {
    return linear <= 0.0031308 ? linear * 12.92 : 1.055 * pow(linear, 1.0 / 2.4) - 0.055;
}

static double decode_luminance(double encoded) {
    return encoded <= 0.04045 ? encoded / 12.92 : pow((encoded + 0.055) / 1.055, 2.4);
}

static double pixel_luminance(const uint8_t pixel[4]) {
    static const double weights[] = {0.2126, 0.7152, 0.0722};
    double result = 0.0;
    size_t index;
    for (index = 0u; index < 3u; ++index) {
        double value = pixel[index] / 255.0;
        result += weights[index] * (value <= 0.04045 ? value / 12.92 : pow((value + 0.055) / 1.055, 2.4));
    }
    return result;
}

static double pixel_contrast(const uint8_t a[4], const uint8_t b[4]) {
    double first = pixel_luminance(a), second = pixel_luminance(b);
    return first >= second ? (first + 0.05) / (second + 0.05) : (second + 0.05) / (first + 0.05);
}

static HWND make_gl_window(void) {
    WNDCLASSW cls = {0};
    cls.style = CS_OWNDC;
    cls.lpfnWndProc = DefWindowProcW;
    cls.hInstance = GetModuleHandleW(NULL);
    cls.lpszClassName = L"ClearTTY_GL_Test";
    if (!RegisterClassW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return NULL;
    return CreateWindowExW(0, cls.lpszClassName, L"ClearTTY GPU test",
        WS_POPUP, 0, 0, 64, 64, NULL, NULL, cls.hInstance, NULL);
}

suite("WGL OpenGL renderer") {
    static HWND window;
    static cleartty_gl_renderer *renderer;
    static cleartty_gl_renderer *candidate;
    static cleartty_render_thread_backend backend;
    static bool entered;
    static cleartty_termio *termio;
    static cleartty_render_thread *render_thread;
    static cleartty_font *font;
    static cleartty_font *next_font;
    static fs_buf_t source;
    static fs_buf_t cjk_source;
    static fs_buf_t symbols_source;
    static cleartty_terminal terminal;
    static cleartty_render_state state;
    static hb_blob_t *layer_font_blob;
    static tstr raster_xml;
    static cleartty_cell_text *paint_cells;
    static hb_blob_t *style_faces[5];
    static cleartty_font *style_font;

    before_each() {
        check_equal(cleartty_gpu_budget_init(&test_gpu_budget,UINT64_C(1073741824)),CLEARTTY_OK);
        window = make_gl_window();
        check_not_null(window);
        check_equal(make_raw_renderer(window, 0.0f, &renderer), CLEARTTY_OK);
        check_not_null(renderer);
        backend = cleartty_gl_renderer_backend(renderer);
        check_equal(backend.thread_enter(renderer), CLEARTTY_OK);
        entered = wglGetCurrentContext() != NULL;
        check_true(entered);
    }

    after_each() {
        free(paint_cells); paint_cells = NULL;
        if (render_thread != NULL) {
            cleartty_render_thread_destroy(render_thread);
            render_thread = NULL;
        }
        if (termio != NULL) {
            cleartty_termio_destroy(termio);
            termio = NULL;
        }
        if (entered) backend.thread_exit(renderer);
        cleartty_gl_renderer_destroy(renderer);
        renderer = NULL;
        cleartty_font_destroy(style_font); style_font = NULL;
        for (size_t i = 0u; i < 5u; ++i) { hb_blob_destroy(style_faces[i]); style_faces[i] = NULL; }
        cleartty_gl_renderer_destroy(candidate);
        candidate = NULL;
        cleartty_font_destroy(font);
        font = NULL;
        cleartty_font_destroy(next_font);
        next_font = NULL;
        if (layer_font_blob != NULL) hb_blob_destroy(layer_font_blob);
        layer_font_blob = NULL;
        tstr_free(raster_xml); raster_xml = NULL;
        fs_buf_free(&source);
        fs_buf_free(&cjk_source);
        fs_buf_free(&symbols_source);
        cleartty_render_state_destroy(&state);
        cleartty_terminal_destroy(&terminal);
        entered = false;
        if (window != NULL) (void)DestroyWindow(window);
        window = NULL;
        check_equal(cleartty_gpu_budget_destroy(&test_gpu_budget),CLEARTTY_OK);
    }
    for (unsigned timeout = 0u; timeout < 2u; ++timeout) {
    it("retains synchronized output pixels on redraw until end or timeout variant=%u",timeout) {
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(),&terminal,2u,2u),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&state,2u,2u),CLEARTTY_OK);
        static const char initial[] = "\x1b]11;red\x07";
        static const char held[] = "\x1b[?2026h\x1b]11;blue\x07";
        static const char ended[] = "\x1b[?2026l";
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)initial,sizeof(initial)-1u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            if (stage == 1u) check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)held,sizeof(held)-1u),CLEARTTY_OK);
            if (stage == 2u) {
                uint32_t delay;
                check_equal(timeout ? cleartty_terminal_advance_time(&terminal,1000u,&delay) :
                    cleartty_terminal_feed(&terminal,(const uint8_t *)ended,sizeof(ended)-1u),CLEARTTY_OK);
            }
            size_t copied; uint8_t pixel[4]; cleartty_pass pass;
            check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false;
            if (stage == 1u) check_equal(copied,(size_t)0u);
            check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK);
            check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),0u),CLEARTTY_OK);
            check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_read_pixels(renderer,5u,58u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
            check_equal(pixel[0],stage < 2u ? (uint8_t)255u : (uint8_t)0u);
            check_equal(pixel[2],stage < 2u ? (uint8_t)0u : (uint8_t)255u);
            check_equal(cleartty_gl_renderer_read_pixels(renderer,40u,40u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
            check_equal(pixel[0],stage < 2u ? (uint8_t)255u : (uint8_t)0u);
            check_equal(pixel[2],stage < 2u ? (uint8_t)0u : (uint8_t)255u);
            cleartty_render_state_mark_clean(&state);
        }
    }
    }
    it("renders live configured theme palette defaults and margins while preserving explicit OSC and direct RGB") {
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(),&terminal,2u,2u),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&state,2u,2u),CLEARTTY_OK);
        static const char text[] = "\x1b[41m \x1b[48;2;0;0;255m \x1b[0m";
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,sizeof(text)-1u),CLEARTTY_OK);
        cleartty_terminal_colors theme = terminal.screen.colors;
        static const uint32_t indexed[] = {0xcd3131ffu,0x00ff00ffu,0x00ff00ffu,0xff0000ffu};
        static const uint32_t backgrounds[] = {0x000000ffu,0x112233ffu,0x112233ffu,0x445566ffu};
        for (unsigned stage = 0u; stage < 4u; ++stage) {
            if (stage == 1u || stage == 2u) {
                if (stage == 2u) {
                    static const char same[] = "\x1b]4;1;#00ff00\x07\x1b]11;#112233\x07";
                    check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)same,sizeof(same)-1u),CLEARTTY_OK);
                }
                theme.palette.color1 = stage == 1u ? UINT32_C(0x00ff00ff) : UINT32_C(0xff0000ff);
                theme.background = stage == 1u ? UINT32_C(0x112233ff) : UINT32_C(0x445566ff);
                check_equal(cleartty_screen_rebase_colors(&terminal.screen,&theme),CLEARTTY_OK);
            } else if (stage == 3u) {
                static const char reset[] = "\x1b]104;1\x07\x1b]111\x07";
                check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)reset,sizeof(reset)-1u),CLEARTTY_OK);
            }
            size_t copied; cleartty_pass pass; uint8_t pixel[4];
            check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false;
            check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK);
            check_equal(cleartty_frame_build(&pass,theme.background,0u),CLEARTTY_OK);
            check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            const uint32_t xs[] = {5u,21u,5u,40u}, ys[] = {58u,58u,42u,40u};
            const uint32_t expected[] = {indexed[stage],UINT32_C(0x0000ffff),backgrounds[stage],backgrounds[stage]};
            for (size_t point = 0u; point < 4u; ++point) {
                check_equal(cleartty_gl_renderer_read_pixels(renderer,xs[point],ys[point],1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
                for (unsigned c = 0u; c < 4u; ++c)
                    check_within((double)pixel[c],(double)((expected[point] >> (24u-8u*c))&255u),1.);
            }
            cleartty_render_state_mark_clean(&state);
        }
    }
    it("renders live configured theme cursor fill and cursor text after resource replacement") {
        uint8_t atlas[256]; memset(atlas,255,sizeof(atlas));
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget,.native_window = window,
            .rows = 2u,.cols = 2u,.cell_width = 16u,.cell_height = 16u,.atlas_width = 16u,.atlas_height = 16u,
            .atlas_pixels = atlas,.atlas_length = sizeof(atlas),.show_cursor = true,
            .cursor_color = UINT32_C(0xff4000ff),.cursor_text_color = UINT32_C(0x0020ffff)};
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(),&terminal,2u,2u),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&state,2u,2u),CLEARTTY_OK);
        static const char block[] = "\x1b[2 q";
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)block,sizeof(block)-1u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 2u; ++stage) {
            if (stage != 0u) { config.cursor_color = UINT32_C(0x00ff00ff); config.cursor_text_color = UINT32_C(0xff00ffff); }
            check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK);
            check_equal(backend.update(renderer,candidate,2u,2u),CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
            cleartty_terminal_colors theme = terminal.screen.colors;
            theme.cursor = config.cursor_color; theme.cursor_text = config.cursor_text_color;
            check_equal(cleartty_screen_rebase_colors(&terminal.screen,&theme),CLEARTTY_OK);
            size_t copied; cleartty_pass pass; uint8_t pixel[4];
            check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
            check_false(state.cursor_override);
            check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK);
            cleartty_cell_text cell = {.glyph_w = 8u,.glyph_h = 8u,.color = {255u,255u,255u,255u}};
            check_equal(backend.upload_cells(renderer,&cell,1u),CLEARTTY_OK);
            check_equal(cleartty_frame_build(&pass,theme.background,1u),CLEARTTY_OK);
            check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            for (unsigned point = 0u; point < 2u; ++point) {
                uint32_t expected = point == 0u ? config.cursor_text_color : config.cursor_color;
                check_equal(cleartty_gl_renderer_read_pixels(renderer,point == 0u ? 5u : 12u,58u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
                for (unsigned c = 0u; c < 4u; ++c) {
                    unsigned channel = (expected >> (24u-8u*c))&255u;
                    if (fabs((double)pixel[c]-(double)channel) > 1.)
                        info("stage=%u point=%u channel=%u actual=%u expected=%u",stage,point,c,(unsigned)pixel[c],channel);
                    check_within((double)pixel[c],(double)((expected >> (24u-8u*c))&255u),1.);
                }
            }
        }
    }
    it("renders dynamic OSC palette and background changes including window margins and resets") {
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(),&terminal,2u,2u),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&state,2u,2u),CLEARTTY_OK);
        const char text[] = "\x1b[41m \x1b[48;2;0;0;255m \x1b[0m\r\n  \x1b]4;1;red\x07\x1b]11;rgbi:0/1/0\x07";
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,sizeof(text)-1u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            if (stage == 1u) {
                const char reset[] = "\x1b]104;1\x07\x1b]111\x07";
                check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)reset,sizeof(reset)-1u),CLEARTTY_OK);
            }
            if (stage == 2u) {
                const char set[] = "\x1b]11;RGBI:5e-1/0/-0\x07";
                check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)set,sizeof(set)-1u),CLEARTTY_OK);
            }
            size_t copied; cleartty_pass pass; uint8_t pixel[4];
            check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false;
            check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK);
            check_equal(cleartty_frame_build(&pass,stage == 2u ? UINT32_C(0x00000080) : UINT32_C(0x000000ff),0u),CLEARTTY_OK);
            check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_read_pixels(renderer,5u,58u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
            check_within((double)pixel[0],stage == 0u ? 255. : 205.,1.);
            check_within((double)pixel[1],stage == 0u ? 0. : 49.,1.);
            check_equal(cleartty_gl_renderer_read_pixels(renderer,21u,58u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
            check_equal(pixel[0],(uint8_t)0u); check_equal(pixel[1],(uint8_t)0u); check_equal(pixel[2],(uint8_t)255u);
            check_equal(cleartty_gl_renderer_read_pixels(renderer,5u,42u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
            check_equal(pixel[0],stage == 2u ? (uint8_t)188u : (uint8_t)0u);
            check_equal(pixel[1],stage == 0u ? (uint8_t)255u : (uint8_t)0u);
            check_equal(cleartty_gl_renderer_read_pixels(renderer,40u,40u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
            check_within((double)pixel[0],stage == 2u ? 255.*encode_luminance(decode_luminance(188./255.)*128./255.) : 0.,1.);
            check_equal(pixel[1],stage == 0u ? (uint8_t)255u : (uint8_t)0u);
            check_equal(pixel[3],stage == 2u ? (uint8_t)128u : (uint8_t)255u);
            cleartty_render_state_mark_clean(&state);
        }
    }
    it("renders dynamic OSC cursor override and restores the configured cursor after reset") {
        static const uint8_t atlas[] = {255u,128u,0u,255u};
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .native_window = window,
            .rows = 2u,.cols = 2u,.cell_width = 16u,.cell_height = 16u,.atlas_width = 2u,.atlas_height = 2u,
            .atlas_pixels = atlas,.atlas_length = sizeof(atlas),.show_cursor = true,
            .cursor_color = UINT32_C(0xff4000ff),.cursor_text_color = UINT32_C(0x000000ff)};
        check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK);
        check_equal(backend.update(renderer,candidate,2u,2u),CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(),&terminal,2u,2u),CLEARTTY_OK);
        terminal.screen.colors.cursor = config.cursor_color; cleartty_screen_reset(&terminal.screen);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&state,2u,2u),CLEARTTY_OK);
        const char command[] = "\x1b[2 q\x1b]12;#00ff00\x07";
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)command,sizeof(command)-1u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 2u; ++stage) {
            if (stage != 0u) {
                const char reset[] = "\x1b]112\x07";
                check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)reset,sizeof(reset)-1u),CLEARTTY_OK);
            }
            size_t copied; cleartty_pass pass; uint8_t pixel[4];
            check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
            check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK);
            check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),0u),CLEARTTY_OK);
            check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_read_pixels(renderer,5u,58u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
            check_equal(pixel[0],stage == 0u ? (uint8_t)0u : (uint8_t)255u);
            check_within((double)pixel[1],stage == 0u ? 255. : 64.,1.);
            check_equal(pixel[2],(uint8_t)0u);
        }
    }
    for (unsigned variant = 1u; variant <= 5u; ++variant) {
    it("renders extended SGR underline geometry and independent strike color variant=%u", variant) {
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u),CLEARTTY_OK);
        char input[96]; int length = fmt(input,sizeof(input),"\x1b[38;2;255;0;0;48;2;0;0;0;58;2;0;255;0m\x1b[9;4:{}m\xe4\xb8\x80",variant);
        check_true(length > 0 && (size_t)length < sizeof(input));
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)input,(size_t)length),CLEARTTY_OK);
        size_t copied; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false;
        check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK);
        cleartty_pass pass; check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),0u),CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
        uint8_t pixel[4];
        for (uint32_t x = 0u; x < 32u; ++x) {
            for (uint32_t y = 11u; y < 16u; ++y) {
                double local_y = y+.5, phase = x+.5;
                bool expected = local_y >= 14.;
                if (variant == 2u) expected = local_y >= 15. || (local_y >= 12. && local_y < 13.);
                else if (variant == 3u) expected = fabs(local_y-(14.+sin(phase*1.57079632679))) < .75;
                else if (variant == 4u) expected = expected && fmod(phase,4.) < 2.;
                else if (variant == 5u) expected = expected && fmod(phase,8.) < 5.;
                check_equal(cleartty_gl_renderer_read_pixels(renderer,x,63u-y,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
                check_equal(pixel[0],(uint8_t)0u); check_equal(pixel[1],expected ? (uint8_t)255u : (uint8_t)0u);
            }
        }
        check_equal(cleartty_gl_renderer_read_pixels(renderer,3u,55u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
        check_equal(pixel[0],(uint8_t)255u); check_equal(pixel[1],(uint8_t)0u);
    }
    }
    it("renders extended SGR faint text and decorations without dimming the background") {
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u),CLEARTTY_OK);
        const char input[] = "\x1b[38;2;255;255;255;48;2;0;0;255;2;9;4mA";
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)input,sizeof(input)-1u),CLEARTTY_OK);
        size_t copied; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false;
        check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK);
        cleartty_cell_text ink = {.glyph_w=1u,.glyph_h=1u,.color={255u,255u,255u,255u},.flags=CLEARTTY_CELL_SCALED,.padding={8u,8u}};
        check_equal(backend.upload_cells(renderer,&ink,1u),CLEARTTY_OK);
        cleartty_pass pass; check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),1u),CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
        uint8_t pixel[4]; double half = 255.*encode_luminance(.5);
        check_equal(cleartty_gl_renderer_read_pixels(renderer,1u,62u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
        check_within((double)pixel[0],half,1.); check_equal(pixel[2],(uint8_t)255u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer,11u,53u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
        check_equal(pixel[0],(uint8_t)0u); check_equal(pixel[2],(uint8_t)255u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer,11u,49u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
        check_within((double)pixel[0],half,1.); check_equal(pixel[2],(uint8_t)255u);
    }
    it("renders extended SGR four physical styles from atlas slots8 through10") {
        style_faces[0] = test_style_font(0u,false); style_faces[1] = test_bdf_font(TEST_BDF_MISSING_M);
        for (size_t i = 2u; i < 5u; ++i) style_faces[i] = test_style_font((unsigned)i-1u,false);
        cleartty_font_source sources[CLEARTTY_FONT_CHAIN_MAX]; cleartty_font_style_source styles[3];
        for (size_t i = 0u; i < 5u; ++i) check_not_null(style_faces[i]);
        for (size_t i = 0u; i < CLEARTTY_FONT_CHAIN_MAX; ++i) {
            unsigned length; const char *bytes = hb_blob_get_data(style_faces[i == 0u ? 0u : 1u],&length);
            sources[i] = (cleartty_font_source){vstr_from_buf(bytes,length),0u};
        }
        for (size_t i = 0u; i < 3u; ++i) {
            unsigned length; const char *bytes = hb_blob_get_data(style_faces[i+2u],&length);
            styles[i] = (cleartty_font_style_source){{vstr_from_buf(bytes,length),0u},i == 1u ? 400u : 700u};
        }
        const cleartty_font_options options = {16u,128u,128u,4u,true}; const cleartty_font_axes axes = {0};
        check_equal(cleartty_font_create_styled_chain(cleartty_heap_allocator(),sources,CLEARTTY_FONT_CHAIN_MAX,styles,&options,1.f,&axes,400u,&style_font),CLEARTTY_OK);
        cleartty_font_metrics metrics; check_equal(cleartty_font_get_metrics(style_font,&metrics),CLEARTTY_OK);
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget=&test_gpu_budget,.native_window=window,.font=style_font,
            .cursor_color=UINT32_C(0xffffffff),.cursor_text_color=UINT32_C(0x000000ff),
            .rows=1u,.cols=4u,.cell_width=metrics.cell_width,.cell_height=metrics.cell_height,.atlas_width=128u,.atlas_height=128u};
        check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK);
        backend.thread_exit(renderer); entered = false; cleartty_gl_renderer_destroy(renderer); renderer = candidate; candidate = NULL;
        backend = cleartty_gl_renderer_backend(renderer); check_equal(backend.thread_enter(renderer),CLEARTTY_OK); entered = true;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(),&terminal,1u,4u),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&state,1u,4u),CLEARTTY_OK);
        const char input[] = "\x1b[38;2;255;255;255mA\x1b[1mA\x1b[22;3mA\x1b[1mA";
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)input,sizeof(input)-1u),CLEARTTY_OK);
        size_t copied,count; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false;
        cleartty_cell_text ink[8]; check_equal(cleartty_font_build_row(style_font,&state,0u,ink,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)4u);
        check_equal(ink[1].atlas,(uint8_t)8u); check_equal(ink[2].atlas,(uint8_t)9u); check_equal(ink[3].atlas,(uint8_t)10u);
        check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,ink,count),CLEARTTY_OK);
        cleartty_pass pass; check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),(uint32_t)count),CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
        for (uint32_t col = 0u; col < 4u; ++col) {
            bool painted = false;
            for (uint32_t y = 0u; y < metrics.cell_height; ++y) for (uint32_t x = 0u; x < metrics.cell_width; ++x) {
                uint8_t pixel[4]; check_equal(cleartty_gl_renderer_read_pixels(renderer,col*metrics.cell_width+x,63u-y,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
                if (pixel[0] == 255u && pixel[1] == 255u && pixel[2] == 255u) painted = true;
            }
            check_true(painted);
        }
    }

    for (unsigned faint = 0u; faint < 2u; ++faint) {
    it("renders extended SGR strike above intrinsic color ink and dims each layer once faint=%u",faint) {
        static const uint8_t blue[] = {0u,0u,255u,255u};
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget=&test_gpu_budget,.native_window=window,
            .rows=2u,.cols=2u,.cell_width=16u,.cell_height=16u,.atlas_width=1u,.atlas_height=1u,
            .atlas_pixels=blue,.atlas_length=sizeof(blue),.atlas_format=CLEARTTY_ATLAS_RGBA8,
            .cursor_color=UINT32_C(0xffffffff),.cursor_text_color=UINT32_C(0x000000ff)};
        check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK);
        backend.thread_exit(renderer); entered = false; cleartty_gl_renderer_destroy(renderer); renderer = candidate; candidate = NULL;
        backend = cleartty_gl_renderer_backend(renderer); check_equal(backend.thread_enter(renderer),CLEARTTY_OK); entered = true;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(),&terminal,2u,2u),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&state,2u,2u),CLEARTTY_OK);
        char input[80]; int length = fmt(input,sizeof(input),"\x1b[38;2;255;0;0;48;2;0;0;0;9;{}mA",faint ? 2u : 22u);
        check_true(length > 0 && (size_t)length < sizeof(input));
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)input,(size_t)length),CLEARTTY_OK);
        size_t copied; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false;
        check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK);
        cleartty_cell_text ink = {.glyph_w=1u,.glyph_h=1u,.color={255u,255u,255u,255u},
            .flags=CLEARTTY_CELL_SCALED|CLEARTTY_CELL_COLOR_GLYPH,.padding={16u,16u}};
        check_equal(backend.upload_cells(renderer,&ink,1u),CLEARTTY_OK);
        cleartty_pass pass; check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),1u),CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
        uint8_t pixel[4];
        check_equal(cleartty_gl_renderer_read_pixels(renderer,3u,60u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
        check_equal(pixel[0],(uint8_t)0u); check_within((double)pixel[2],255.*encode_luminance(faint ? .5 : 1.),1.);
        /* The destination was quantized to the8-bit sRGB frame between draws. */
        double destination_blue = decode_luminance(pixel[2]/255.);
        check_equal(cleartty_gl_renderer_read_pixels(renderer,3u,55u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
        check_within((double)pixel[0],255.*encode_luminance(faint ? .5 : 1.),1.);
        check_within((double)pixel[2],255.*encode_luminance(destination_blue*(faint ? .5 : 0.)),1.);
    }
    }

    it("draws colored underlines on spaces and clears decoration on public background uploads") {
        uint8_t pixel[4]; size_t copied; cleartty_pass pass;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        state.cursor_visible = false;
        state.cells[0].foreground = UINT32_C(0x00ff00ff); state.cells[0].background = UINT32_C(0x0000ffff);
        state.cells[0].attrs = CLEARTTY_ATTR_UNDERLINE;
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 0u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 5u, 49u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[1], (uint8_t)255u); check_equal(pixel[2], (uint8_t)0u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 5u, 52u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[1], (uint8_t)0u); check_equal(pixel[2], (uint8_t)255u);
        state.cells[0].foreground = UINT32_C(0x00ff0080);
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 5u, 49u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_within((double)pixel[1], 255.0 * encode_luminance(128.0 / 255.0), 1.0);
        check_within((double)pixel[2], 255.0 * encode_luminance(127.0 / 255.0), 1.0);
        const uint32_t backgrounds[] = {UINT32_C(0x0000ffff),0u,0u,0u};
        check_equal(cleartty_gl_renderer_upload_backgrounds(renderer, backgrounds, 4u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 5u, 49u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[1], (uint8_t)0u); check_equal(pixel[2], (uint8_t)255u);
    }
    it("draws Kitty image layers around explicit backgrounds and text with pane clipping") {
        cleartty_pass pass; size_t copied; uint8_t pixel[4];
        cleartty_cell_text glyph = {0};
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u), CLEARTTY_OK);
        terminal.screen.cell_width = terminal.screen.cell_height = 16u;
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u), CLEARTTY_OK);
        const char *command = "\x1b_Ga=T,i=1,p=1,C=1,c=2,r=1,z=-1073741825,f=24,s=2,v=1;/wAA/wAA\x1b\\";
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)command, strlen(command)), CLEARTTY_OK);
        terminal.screen.cells[1].attrs |= CLEARTTY_ATTR_BACKGROUND_SET;
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 0u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 3u, 60u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)255u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 20u, 60u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)0u);
        glyph.glyph_w = glyph.glyph_h = 1u; glyph.bearing_x = 3; glyph.bearing_y = 3;
        glyph.color[1] = glyph.color[3] = 255u;
        check_equal(backend.upload_cells(renderer, &glyph, 1u), CLEARTTY_OK);
        pass.steps[2].count = 1u;
        state.images.draws[0].z = -1;
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 3u, 60u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[1], (uint8_t)255u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 20u, 60u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)255u);
        state.images.draws[0].z = 0; state.images.draws[0].clip_width = 1.f;
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 3u, 60u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)255u); check_equal(pixel[1], (uint8_t)0u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 20u, 60u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)0u);
    }
    it("uploads prepared animation frame versions and preserves GPU color across playback and edits") {
        cleartty_pass pass; size_t copied; uint32_t delay; uint8_t pixel[4];
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u), CLEARTTY_OK);
        terminal.screen.cell_width = terminal.screen.cell_height = 16u;
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u), CLEARTTY_OK);
        const char *command = "\x1b_Ga=T,i=1,C=1,c=1,r=1,f=24,s=1,v=1;/wAA\x1b\\"
            "\x1b_Ga=f,i=1,z=20,f=24,s=1,v=1;AP8A\x1b\\"
            "\x1b_Ga=a,i=1,r=1,z=10,s=3\x1b\\";
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)command, strlen(command)), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 0u), CLEARTTY_OK);
        for (unsigned frame = 0u; frame < 4u; ++frame) {
            const uint64_t times[] = {0u, 10u, 30u, 40u};
            check_equal(cleartty_terminal_advance_time(&terminal, times[frame], &delay), CLEARTTY_OK);
            check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
            check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
            check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_read_pixels(renderer, 5u, 60u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
            check_equal(pixel[0], (uint8_t)(frame % 2u == 0u ? 255u : 0u));
            check_equal(pixel[1], (uint8_t)(frame % 2u == 0u ? 0u : 255u));
        }
        command = "\x1b_Ga=f,i=1,r=2,X=1,f=32,s=1,v=1;AAD/gA==\x1b\\";
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)command, strlen(command)), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 5u, 60u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[1], (uint8_t)0u);
        check_within((double)pixel[2], 255.0 * encode_luminance(128.0 / 255.0), 1.0);
    }
    it("alpha blends Kitty pixels in linear light and removes deleted textures from subsequent frames") {
        cleartty_pass pass; size_t copied; uint8_t pixel[4];
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u), CLEARTTY_OK);
        terminal.screen.cell_width = terminal.screen.cell_height = 16u;
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u), CLEARTTY_OK);
        const char *command = "\x1b_Ga=T,i=1,C=1,c=1,r=1,z=-1,f=32,s=1,v=1;/wAAgA==\x1b\\";
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)command, strlen(command)), CLEARTTY_OK);
        terminal.screen.cells[0].background = UINT32_C(0x0000ffff);
        terminal.screen.cells[0].flags &= (uint8_t)~(CLEARTTY_CELL_BG_DEFAULT|CLEARTTY_CELL_BG_INDEXED);
        terminal.screen.cells[0].attrs |= CLEARTTY_ATTR_BACKGROUND_SET;
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 0u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 5u, 60u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_within((double)pixel[0], 255.0 * encode_luminance(128.0 / 255.0), 1.0);
        check_within((double)pixel[2], 255.0 * encode_luminance(127.0 / 255.0), 1.0);
        command = "\x1b_Ga=d,d=I,i=1\x1b\\";
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)command, strlen(command)), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 5u, 60u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)0u); check_equal(pixel[2], (uint8_t)255u);
    }
    it("draws Unicode image placeholders without requiring a font glyph and keeps their original text") {
        size_t copied, count; uint8_t pixel[4]; cleartty_cell_text cells[2]; cleartty_pass pass;
        const char *text = "\x1b_Ga=T,i=42,p=7,U=1,q=2,c=2,r=1,f=24,s=2,v=1;/wAAAP8A\x1b\\"
            "\x1b[38;5;42;58;5;7m\xf4\x8e\xbb\xae\xcc\x85\xcc\x85\xf4\x8e\xbb\xae";
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u), CLEARTTY_OK);
        terminal.screen.cell_width = terminal.screen.cell_height = 16u;
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)text, strlen(text)), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u);
        cleartty_font_options options = {18u, 2048u, 2048u, 80u, true};
        check_equal(test_read_font(&source), 0);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(source.base, source.len), &options, &font), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 2u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)0u);
        check_equal(cleartty_cell_builder_build_row(&state, 0u, cells, 2u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)0u);
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 0u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 2u, 55u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)255u); check_equal(pixel[1], (uint8_t)0u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 29u, 55u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)0u); check_equal(pixel[1], (uint8_t)255u);
        const char *remove = "\x1b_Ga=d,d=i,i=42,p=7\x1b\\";
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)remove, strlen(remove)), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 2u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)0u); check_equal(state.images.count, (size_t)0u);
    }
    it("uses SGR58 underline color for metadata-bearing spaces and resets with SGR59") {
        size_t copied; uint8_t pixel[4]; cleartty_pass pass;
        const char *text = "\x1b[4;31;58;2;0;255;0m \x1b[59m ";
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)text, strlen(text)), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 0u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 3u, 49u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)0u); check_equal(pixel[1], (uint8_t)255u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 20u, 49u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)205u); check_equal(pixel[1], (uint8_t)49u);
    }
    for (unsigned correction = 0u; correction < 2u; ++correction) {
    it("renders configured cursor strokes text and corrected coverage correction=%u", correction) {
        uint8_t atlas[256], pixel[4]; size_t copied; cleartty_pass pass;
        memset(atlas, 255, sizeof(atlas));
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xff4000ff), .cursor_text_color = UINT32_C(0x0020ffff)};
        config.native_window = window; config.rows = config.cols = 2u;
        config.cell_width = config.cell_height = 16u;
        config.atlas_width = config.atlas_height = 16u; config.atlas_pixels = atlas; config.atlas_length = sizeof(atlas);
        config.show_cursor = true; config.linear_correction = correction != 0u; config.min_contrast = 21.f;
        cleartty_gl_renderer_config invalid = config;
        cleartty_gl_renderer *unchanged = renderer;
        invalid.cursor_color = 0u;
        check_equal(cleartty_gl_renderer_create(&invalid, &unchanged), CLEARTTY_INVALID_ARGUMENT); check_true(unchanged == renderer);
        invalid = config; invalid.cursor_text_color &= UINT32_C(0xffffff00);
        check_equal(cleartty_gl_renderer_create(&invalid, &unchanged), CLEARTTY_INVALID_ARGUMENT); check_true(unchanged == renderer);
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 0u), CLEARTTY_OK);
        for (unsigned style = 2u; style <= 6u; style += 2u) {
            state.cursor_style = (cleartty_cursor_style)style;
            check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
            check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
            uint32_t x = style == 6u ? 0u : 5u, y = style == 4u ? 49u : 58u;
            check_equal(cleartty_gl_renderer_read_pixels(renderer, x, y, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
            check_equal(pixel[0], (uint8_t)255u); check_within((double)pixel[1], 64.0, 1.0); check_equal(pixel[2], (uint8_t)0u);
        }
        state.cursor_style = CLEARTTY_CURSOR_STEADY_BLOCK;
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        cleartty_cell_text cell = {.glyph_w = 16u, .glyph_h = 16u, .color = {255u,255u,255u,255u}};
        check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 1u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 5u, 58u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)0u); check_within((double)pixel[1], 32.0, 1.0); check_equal(pixel[2], (uint8_t)255u);
        /* Resource replacement keeps the context while changing ink/coverage. */
        memset(atlas, 128, sizeof(atlas));
        config.cursor_color = UINT32_C(0xcc6600ff); config.cursor_text_color = UINT32_C(0x0044ffff);
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 5u, 58u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        const double bg[] = {204.0/255.0,102.0/255.0,0.0}, fg[] = {0.0,68.0/255.0,1.0};
        const double weights[] = {.2126,.7152,.0722}; double bg_y = 0.0, fg_y = 0.0, coverage = 128.0/255.0;
        for (unsigned channel = 0u; channel < 3u; ++channel) {
            bg_y += decode_luminance(bg[channel]) * weights[channel]; fg_y += decode_luminance(fg[channel]) * weights[channel];
        }
        if (correction != 0u) {
            double target = decode_luminance(encode_luminance(bg_y) * (1.0-coverage) + encode_luminance(fg_y) * coverage);
            coverage = (target-bg_y)/(fg_y-bg_y);
        }
        for (unsigned channel = 0u; channel < 3u; ++channel) {
            double linear = decode_luminance(bg[channel]) * (1.0-coverage) + decode_luminance(fg[channel]) * coverage;
            check_within((double)pixel[channel], 255.0 * encode_luminance(linear), 1.5);
        }
    }}

    it("renders block underline and bar cursors and hides them without a timer") {
        const uint8_t atlas = 255u;
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)};
        cleartty_pass pass;
        uint8_t pixel[4];
        unsigned style;
        size_t copied;
        config.native_window = window; config.rows = config.cols = 2u;
        config.cell_width = config.cell_height = 16u;
        config.atlas_width = config.atlas_height = 1u;
        config.atlas_pixels = &atlas; config.atlas_length = 1u;
        config.show_cursor = true; config.cursor_blink_interval_ms = 30u;
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 0u), CLEARTTY_OK);
        for (style = 2u; style <= 6u; style += 2u) {
            state.cursor_style = (cleartty_cursor_style)style;
            check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
            check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_read_pixels(renderer, 5u, 58u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
            check_equal(pixel[0], (uint8_t)(style == 2u ? 255u : 0u));
            check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 58u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
            check_equal(pixel[0], (uint8_t)(style != 4u ? 255u : 0u));
            check_equal(cleartty_gl_renderer_read_pixels(renderer, 5u, 49u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
            check_equal(pixel[0], (uint8_t)(style != 6u ? 255u : 0u));
            check_equal(backend.next_frame_delay(renderer), UINT32_MAX);
        }
        state.cursor_visible = false;
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 58u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)0u);
        check_equal(backend.next_frame_delay(renderer), UINT32_MAX);
    }

    it("blinks on render deadlines and honors a disabled blink interval") {
        const uint8_t atlas = 255u;
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)};
        cleartty_pass pass;
        uint8_t pixel[4];
        size_t copied;
        ULONGLONG deadline;
        bool lit = false, dark = false;
        config.native_window = window; config.rows = config.cols = 2u;
        config.cell_width = config.cell_height = 16u;
        config.atlas_width = config.atlas_height = 1u;
        config.atlas_pixels = &atlas; config.atlas_length = 1u;
        config.show_cursor = true; config.cursor_blink_interval_ms = 30u;
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        state.cursor_style = CLEARTTY_CURSOR_BLINK_BLOCK;
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_true(backend.next_frame_delay(renderer) > 0u && backend.next_frame_delay(renderer) <= 30u);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 0u), CLEARTTY_OK);
        deadline = GetTickCount64() + 3000u;
        do {
            check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_read_pixels(renderer, 5u, 58u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
            lit = lit || pixel[0] == 255u; dark = dark || pixel[0] == 0u;
            if (!lit || !dark) Sleep(5u);
        } while ((!lit || !dark) && GetTickCount64() < deadline);
        check_true(lit && dark);
        config.cursor_blink_interval_ms = 0u;
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(backend.next_frame_delay(renderer), UINT32_MAX);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 5u, 58u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)255u);
    }

    it("inverts overlapping glyph ink under a block and covers both halves of a wide cell") {
        const uint8_t atlas = 255u;
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)};
        cleartty_pass pass;
        cleartty_cell_text cell = {0};
        uint8_t pixel[4];
        size_t copied;
        config.native_window = window; config.rows = config.cols = 2u;
        config.cell_width = config.cell_height = 16u;
        config.atlas_width = config.atlas_height = 1u;
        config.atlas_pixels = &atlas; config.atlas_length = 1u; config.show_cursor = true;
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        state.cursor_style = CLEARTTY_CURSOR_STEADY_BLOCK; state.cursor_col = 1u;
        cell.glyph_w = cell.glyph_h = 1u; cell.bearing_x = 20; cell.bearing_y = 3;
        memset(cell.color, 255, sizeof(cell.color));
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 1u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 20u, 60u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)0u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 21u, 60u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)255u);
        cleartty_screen_put(&terminal.screen, UINT32_C(0x4e2d));
        cleartty_screen_set_cursor(&terminal.screen, 0u, 1u);
        terminal.screen.cursor_style = CLEARTTY_CURSOR_STEADY_BLOCK;
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 3u, 60u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)255u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 30u, 60u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)255u);
    }

    it("draws the three passes and decodes packed glyph positions and alpha") {
        const uint32_t backgrounds[] = {
            UINT32_C(0x00ff00ff), 0u, 0u, 0u
        };
        cleartty_cell_text cell = {0};
        uint8_t pixel[4] = {0};
        cleartty_pass pass;
        cell.glyph_x = 1u;
        cell.glyph_w = 1u;
        cell.glyph_h = 1u;
        cell.grid_x = 1u;
        cell.bearing_x = 2;
        cell.bearing_y = 3;
        cell.color[0] = 255u;
        cell.color[3] = 255u;
        check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_upload_backgrounds(renderer, backgrounds, 4u),
                    CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 1u), CLEARTTY_OK);
        check_true(backend.frame.begin_frame(renderer));
        backend.frame.submit(renderer, &pass);
        check_equal(cleartty_gl_renderer_last_status(renderer), CLEARTTY_OK);

        check_equal(cleartty_gl_renderer_read_pixels(renderer, 1u, 62u, 1u, 1u,
                                                pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)0u);
        check_equal(pixel[1], (uint8_t)255u);
        check_equal(pixel[2], (uint8_t)0u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 18u, 60u, 1u, 1u,
                                                pixel, sizeof(pixel)), CLEARTTY_OK);
        check_true(pixel[0] >= 187u && pixel[0] <= 189u);
        check_equal(pixel[1], (uint8_t)0u);
        check_equal(pixel[2], (uint8_t)0u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 48u, 20u, 1u, 1u,
                                                pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)0u);
        check_equal(pixel[1], (uint8_t)0u);
        check_equal(pixel[2], (uint8_t)0u);
        cell.flags = CLEARTTY_CELL_SCALED;
        cell.padding[0] = 5u;
        cell.padding[1] = 3u;
        check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
        check_true(backend.frame.begin_frame(renderer));
        backend.frame.submit(renderer, &pass);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 22u, 58u, 1u, 1u,
                                                pixel, sizeof(pixel)), CLEARTTY_OK);
        check_true(pixel[0] >= 187u && pixel[0] <= 189u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 23u, 58u, 1u, 1u,
                                                pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)0u);
        backend.frame.present(renderer);
        check_equal(cleartty_gl_renderer_last_status(renderer), CLEARTTY_OK);
    }

    it("blends intrinsic premultiplied color independently of foreground contrast and edge correction") {
        const uint8_t atlas[] = {128u, 0u, 0u, 128u, 0u, 0u, 0u, 0u};
        const uint32_t backgrounds[4] = {0};
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)};
        cleartty_cell_text cell = {0}; cleartty_pass pass; uint8_t pixel[4];
        config.native_window = window; config.rows = config.cols = 2u;
        config.cell_width = config.cell_height = 16u;
        config.atlas_width = 2u; config.atlas_height = 1u;
        config.atlas_pixels = atlas; config.atlas_length = sizeof(atlas);
        config.atlas_format = CLEARTTY_ATLAS_RGBA8;
        config.min_contrast = 21.0f; config.linear_correction = true;
        config.show_cursor = true;
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        cell.glyph_w = cell.glyph_h = 1u;
        cell.flags = CLEARTTY_CELL_COLOR_GLYPH;
        cell.color[2] = 255u;
        check_equal(cleartty_gl_renderer_upload_backgrounds(renderer, backgrounds, 4u), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 1u), CLEARTTY_OK);
        for (unsigned opacity = 0u; opacity < 3u; ++opacity) {
            cell.color[3] = opacity == 0u ? 255u : opacity == 1u ? 128u : 0u;
            check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
            check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 63u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
            double expected = 255.0 * encode_luminance((128.0 / 255.0) * cell.color[3] / 255.0);
            check_true(fabs(pixel[0] - expected) <= 1.0);
            check_equal(pixel[1], (uint8_t)0u); check_equal(pixel[2], (uint8_t)0u);
        }
        cell.glyph_x = 1u; cell.color[3] = 255u;
        check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 63u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)0u); check_equal(pixel[1], (uint8_t)0u); check_equal(pixel[2], (uint8_t)0u);
        size_t copied;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        state.cursor_style = CLEARTTY_CURSOR_STEADY_BLOCK;
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        cell.glyph_x = 0u;
        check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 63u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)255u);
        check_true(pixel[1] >= 186u && pixel[1] <= 188u);
        check_true(pixel[2] >= 186u && pixel[2] <= 188u);
    }

    it("composites fixed and foreground color tiles in order with one cell opacity") {
        const uint8_t atlas[] = {128u, 0u, 0u, 128u, 128u, 128u, 128u, 128u, 0u, 0u, 64u, 64u};
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; cleartty_cell_text cell = {0}; cleartty_pass pass;
        config.native_window = window; config.rows = config.cols = 2u;
        config.cell_width = config.cell_height = 16u;
        config.atlas_width = 1u; config.atlas_height = 3u;
        config.atlas_pixels = atlas; config.atlas_length = sizeof(atlas); config.atlas_format = CLEARTTY_ATLAS_RGBA8;
        config.min_contrast = 21.0f; config.linear_correction = true; config.show_cursor = true;
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        cell.glyph_w = cell.glyph_h = 1u;
        cell.flags = CLEARTTY_CELL_COLOR_GLYPH | CLEARTTY_CELL_LAYERED_COLOR | 2u; cell.padding[0] = 2u;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 1u), CLEARTTY_OK);
        for (unsigned cursor = 0u; cursor < 2u; ++cursor) {
        static const char hidden[] = "\x1b[2 q\x1b[?25l", visible[] = "\x1b[?25h";
        const char *visibility = cursor == 0u ? hidden : visible;
        size_t copied;
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)visibility, strlen(visibility)), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(state.cursor_style, CLEARTTY_CURSOR_STEADY_BLOCK);
        check_equal(state.cursor_visible, cursor != 0u);
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        for (unsigned ink = 0u; ink < 2u; ++ink) for (unsigned opacity = 0u; opacity < 3u; ++opacity) {
            cell.color[0] = ink == 0u ? 0u : 255u; cell.color[1] = 255u; cell.color[2] = 0u;
            cell.color[3] = opacity == 0u ? 255u : opacity == 1u ? 128u : 0u;
            check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
            check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
            uint8_t pixel[4];
            check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 63u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
            unsigned composite[4] = {0};
            for (unsigned layer = 0u; layer < 3u; ++layer) {
                unsigned alpha = atlas[4u * layer + 3u];
                for (unsigned c = 0u; c < 3u; ++c) {
                    unsigned value = layer == 1u ? cell.color[c] * alpha / 255u : atlas[4u * layer + c];
                    composite[c] = value + composite[c] * (255u - alpha) / 255u;
                }
                composite[3] = alpha + composite[3] * (255u - alpha) / 255u;
            }
            for (unsigned c = 0u; c < 3u; ++c) {
                double linear = decode_luminance((double)composite[c] / composite[3]) * composite[3] / 255.0 * cell.color[3] / 255.0;
                if (cursor != 0u) linear += 1.0 - composite[3] / 255.0 * cell.color[3] / 255.0;
                check_within((double)pixel[c], 255.0 * encode_luminance(linear), 2.0);
            }
        }
        }
        for (unsigned invalid = 0u; invalid < 5u; ++invalid) {
            cleartty_cell_text bad = cell;
            if (invalid == 0u) bad.flags &= (uint8_t)~CLEARTTY_CELL_COLOR_GLYPH;
            else if (invalid == 1u) bad.flags |= CLEARTTY_CELL_SCALED;
            else if (invalid == 2u) bad.padding[0] = 0u;
            else if (invalid == 3u) bad.padding[0] = 8u;
            else bad.glyph_y = 1u;
            check_equal(backend.upload_cells(renderer, &bad, 1u), CLEARTTY_INVALID_DATA);
        }
        uint8_t maximum[16u * 4u] = {0};
        memset(maximum + 15u * 4u, 255, 4u);
        config.atlas_pixels = maximum; config.atlas_length = sizeof(maximum); config.atlas_height = 16u;
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        cell.flags = CLEARTTY_CELL_COLOR_GLYPH | CLEARTTY_CELL_LAYERED_COLOR | 15u;
        cell.padding[0] = 0u; cell.padding[1] = 128u;
        cell.color[0] = cell.color[1] = 0u; cell.color[2] = cell.color[3] = 255u;
        check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        uint8_t pixel[4];
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 63u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)0u); check_equal(pixel[1], (uint8_t)0u); check_equal(pixel[2], (uint8_t)255u);
    }

    for (unsigned bitmap_kind = TEST_BITMAP_SBIX; bitmap_kind <= TEST_BITMAP_GRAY8; ++bitmap_kind) {
    it("renders authored fixed-strike color and coverage pixels on the GPU kind=%u", bitmap_kind) {
        layer_font_blob = test_bitmap_font(bitmap_kind, false, false); check_not_null(layer_font_blob);
        unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob, &length);
        const cleartty_font_options options = {16u, 128u, 128u, 2u, true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes, length), &options, &font), CLEARTTY_OK);
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window;
        config.rows = config.cols = 2u; config.font = font; config.linear_correction = false;
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
        backend = cleartty_gl_renderer_backend(renderer);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u), CLEARTTY_OK);
        terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = UINT32_C(0xffff00ff);
        check_equal(cleartty_screen_put(&terminal.screen, 'A'), CLEARTTY_OK);
        size_t copied, count; cleartty_cell_text cells[2]; cleartty_pass pass;
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(backend.build_row(renderer, &state, 0u, cells, 2u, &count), CLEARTTY_OK);
        check_true(count > 0u); check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(backend.upload_cells(renderer, cells, count), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), (uint32_t)count), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        bool colored = bitmap_kind <= TEST_BITMAP_CBDT;
        static const unsigned rgba[] = {255,0,0,255,0,255,0,128,0,0,255,255,0,0,0,0};
        static const unsigned gray[][8] = {{255,0,255,0,0,255,0,255}, {0,85,170,255,255,170,85,0},
            {0,85,170,255,255,170,85,0}, {0,85,170,255,255,170,85,0}};
        for (unsigned y = 0u; y < 2u; ++y) for (unsigned x = 0u; x < (colored ? 2u : 4u); ++x) {
            uint8_t pixel[4]; int sx = cells[0].bearing_x + (int)x, sy = cells[0].bearing_y + (int)y;
            check_true(sx >= 0 && sy >= 0 && sx < 64 && sy < 64);
            check_equal(cleartty_gl_renderer_read_pixels(renderer, (unsigned)sx, (unsigned)(63 - sy), 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
            for (unsigned channel = 0u; channel < 3u; ++channel) {
                unsigned coverage = colored ? rgba[(y * 2u + x) * 4u + 3u] : gray[bitmap_kind - TEST_BITMAP_MONO][y * 4u + x];
                unsigned value = colored ? rgba[(y * 2u + x) * 4u + channel] : channel < 2u ? 255u : 0u;
                double expected = 255.0 * encode_luminance(decode_luminance(value / 255.0) * coverage / 255.0);
                check_within((double)pixel[channel], expected, 1.0);
            }
        }
        check_equal(cleartty_gl_renderer_last_status(renderer), CLEARTTY_OK);
    }
    }
    for (unsigned case_index = 0u; case_index < 70u; ++case_index) {
    it("renders authored COLRv1 groups and dynamic foreground through GPU pixels case=%u", case_index) {
        static const unsigned kinds[] = {TEST_COLR_SOLID, TEST_COLR_FOREGROUND, TEST_COLR_LAYERS,
            TEST_COLR_AFFINE, TEST_COLR_REFERENCE, TEST_COLR_NESTED_CLIP, TEST_COLR_CLIPBOX,
            TEST_COLR_SRC_OVER, TEST_COLR_DEST_OVER, TEST_COLR_GROUP_BOX, TEST_COLR_GROUP_GLYPH, TEST_COLR_FOREGROUND_BACK, TEST_COLR_MIDTONE,
            TEST_COLR_GRADIENT, TEST_COLR_LINEAR_PAD, TEST_COLR_LINEAR_REPEAT, TEST_COLR_LINEAR_REFLECT,
            TEST_COLR_LINEAR_OFFSETS, TEST_COLR_LINEAR_DUPLICATES, TEST_COLR_LINEAR_SAME_PAD, TEST_COLR_LINEAR_SHIFT,
            TEST_COLR_LINEAR_OBLIQUE, TEST_COLR_LINEAR_FOREGROUND, TEST_COLR_LINEAR_TRANSPARENT,
            TEST_COLR_RADIAL, TEST_COLR_RADIAL_REPEAT, TEST_COLR_RADIAL_REFLECT, TEST_COLR_RADIAL_CONTAINED,
            TEST_COLR_RADIAL_SHRINK, TEST_COLR_RADIAL_STRIP, TEST_COLR_RADIAL_CONE, TEST_COLR_RADIAL_REVERSE_CONE,
            TEST_COLR_RADIAL_TANGENT, TEST_COLR_RADIAL_ELLIPSE, TEST_COLR_RADIAL_FOREGROUND, TEST_COLR_RADIAL_TRANSPARENT,
            TEST_COLR_SWEEP, TEST_COLR_SWEEP_PAD, TEST_COLR_SWEEP_REVERSE, TEST_COLR_SWEEP_REPEAT,
            TEST_COLR_SWEEP_REFLECT, TEST_COLR_SWEEP_WIDE, TEST_COLR_SWEEP_EQUAL_PAD, TEST_COLR_SWEEP_ROTATE,
            TEST_COLR_SWEEP_MIRROR, TEST_COLR_SWEEP_ELLIPSE, TEST_COLR_SWEEP_SHEAR, TEST_COLR_SWEEP_FOREGROUND,
            TEST_COLR_SWEEP_TRANSPARENT, TEST_COLR_SWEEP_SINGLE,
            TEST_COLR_FIXED_BLEND_FIRST, TEST_COLR_FIXED_BLEND_FIRST+1u, TEST_COLR_FIXED_BLEND_FIRST+2u,
            TEST_COLR_FIXED_BLEND_FIRST+3u, TEST_COLR_FIXED_BLEND_FIRST+4u, TEST_COLR_FIXED_BLEND_FIRST+5u,
            TEST_COLR_FIXED_BLEND_FIRST+6u, TEST_COLR_FIXED_BLEND_FIRST+7u, TEST_COLR_FIXED_BLEND_FIRST+8u,
            TEST_COLR_FIXED_BLEND_FIRST+9u, TEST_COLR_FIXED_BLEND_FIRST+10u, TEST_COLR_FIXED_BLEND_FIRST+11u,
            TEST_COLR_FIXED_BLEND_FIRST+12u, TEST_COLR_FIXED_BLEND_FIRST+13u, TEST_COLR_FIXED_BLEND_FIRST+14u,
            TEST_COLR_FIXED_BLEND_LAST, TEST_COLR_BLEND_FOREGROUND_AFTER, TEST_COLR_BLEND_FOREGROUND_BEFORE,
            TEST_COLR_BLEND_CLIP, TEST_COLR_BLEND_GRADIENT};
        unsigned kind = kinds[case_index];
        layer_font_blob = test_colr_font(kind); check_not_null(layer_font_blob);
        unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob, &length);
        const cleartty_font_options options = {16u,128u,128u,4u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length), &options, &font), CLEARTTY_OK);
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window;
        config.rows = 2u; config.cols = 4u; config.font = font;
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 4u, 2u), CLEARTTY_OK);
        backend = cleartty_gl_renderer_backend(renderer);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 4u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 4u), CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 4u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen);
            terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xffff00ff) : stage == 1u ? UINT32_C(0xff00ff80) : stage == 2u ? UINT32_C(0x000000ff) : UINT32_C(0x8040c0ff);
            terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff);
            terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u;
            check_equal(cleartty_screen_put(&terminal.screen, 'A'), CLEARTTY_OK);
            size_t copied, count; cleartty_cell_text cells[4]; cleartty_pass pass;
            check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK); state.cursor_visible = false;
            check_equal(backend.build_row(renderer, &state, 0u, cells, 4u, &count), CLEARTTY_OK); check_equal(count, (size_t)1u);
            check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
            check_equal(backend.upload_cells(renderer, cells, count), CLEARTTY_OK);
            check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), (uint32_t)count), CLEARTTY_OK);
            check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
            /* Independent premultiplied linear-light oracle. */
            double rgba[4] = {128.,0.,0.,128.};
            const double foregrounds[4][3] = {{255.,255.,0.},{255.,0.,255.},{0.,255.,255.},{128.,64.,192.}};
            if (kind == TEST_COLR_REFERENCE || kind == TEST_COLR_NESTED_CLIP || kind == TEST_COLR_SRC_OVER) {
                rgba[0] = 0.; rgba[2] = rgba[3] = 255.;
            } else if (kind == TEST_COLR_DEST_OVER) { rgba[2] = 127.; rgba[3] = 255.; }
            else if (kind == TEST_COLR_GROUP_BOX || kind == TEST_COLR_GROUP_GLYPH) {
                rgba[0] = 64.; rgba[2] = 128.; rgba[3] = 192.;
            } else if (kind == TEST_COLR_FOREGROUND || kind == TEST_COLR_LAYERS || kind == TEST_COLR_FOREGROUND_BACK) {
                double weight = kind == TEST_COLR_FOREGROUND_BACK ? 64. : 128.;
                double fixed = kind == TEST_COLR_FOREGROUND ? 0. : kind == TEST_COLR_LAYERS ? 64. : 128.;
                for (unsigned c = 0u; c < 3u; ++c) rgba[c] = decode_luminance(foregrounds[stage][c]/255.)*weight + (c == 0u ? fixed : 0.);
                rgba[3] = kind == TEST_COLR_FOREGROUND ? 128. : 192.;
            }
            if (kind == TEST_COLR_MIDTONE) { rgba[0] = 28.; rgba[1] = 7.; rgba[2] = 67.; }
            unsigned local_x = kind == TEST_COLR_LAYERS || kind == TEST_COLR_SRC_OVER || kind == TEST_COLR_DEST_OVER ? 5u : 2u;
            unsigned local_y = 5u;
            bool gradient = case_index >= 13u;
            if (gradient && case_index < 24u) {
                static const double weights[][4] = {
                    {1./16.,15./16.,7./16.,5./16.},{0.,1.,.375,.125},{.625,.375,.375,.125},{.375,.625,.375,.125},
                    {.28125,.71875,.46875,.40625},{1./7.,1.,0.,5./7.},{0.,1.,1.,0.},{0.,.6875,.1875,.0625},
                    {0.,19./48.,0.,0.},{1./16.,15./16.,7./16.,5./16.},{1./16.,15./16.,7./16.,5./16.}};
                const unsigned samples[] = {0u,7u,3u,2u}; local_x = samples[stage];
                double weight = weights[case_index-13u][stage];
                rgba[0] = 128.*(1.-weight); rgba[1] = 0.; rgba[2] = 255.*weight;
                if (kind == TEST_COLR_LINEAR_TRANSPARENT) rgba[2] = 0.;
                rgba[3] = rgba[0]+rgba[2];
                if (kind == TEST_COLR_LINEAR_FOREGROUND) {
                    rgba[2] = 0.; rgba[3] = rgba[0]+127.5*weight;
                    for (unsigned c = 0u; c < 3u; ++c) rgba[c] += decode_luminance(foregrounds[stage][c]/255.)*127.5*weight;
                }
            }
            if (case_index >= 24u && case_index < 36u) {
                static const double weights[][4] = {{.625,.375,.5,.125},{.5,.5,1.,.5},{.5,.5,0.,.5},
                    {.75,.25,.5,0.},{.25,.75,.5,1.},{-1.,-1.,1.,1.},{-1.,-1.,1.,1.},{-1.,-1.,0.,.5},
                    {-1.,1.,1.,.75},{0.,0.,0.,0.},{.625,.375,.5,.125},{.625,.375,.5,.125}};
                const unsigned xs[] = {0u,3u,7u,4u}, ys[] = {9u,8u,5u,5u};
                local_x = xs[stage]; local_y = ys[stage]; double weight = weights[case_index-24u][stage];
                if (kind == TEST_COLR_RADIAL_ELLIPSE) {
                    weight = hypot((local_x+.5)/2.-3.5,2.*(11.5-local_y)-6.5)/8.; if (weight > 1.) weight = 1.;
                }
                rgba[0] = weight < 0. ? 0. : 128.*(1.-weight); rgba[1] = 0.; rgba[2] = weight < 0. ? 0. : 255.*weight;
                if (kind == TEST_COLR_RADIAL_TRANSPARENT) rgba[2] = 0.;
                rgba[3] = rgba[0]+rgba[2];
                if (kind == TEST_COLR_RADIAL_FOREGROUND) {
                    rgba[2] = 0.; rgba[3] = rgba[0]+127.5*weight;
                    for (unsigned c = 0u; c < 3u; ++c) rgba[c] += decode_luminance(foregrounds[stage][c]/255.)*127.5*weight;
                }
            }
            if (case_index >= 36u && case_index < 50u) {
                static const double weights[][4] = {{0.,.25,.875,.625},{0.,0.,1.,.75},{1.,1.,0.,.25},
                    {0.,0.,.5,.5},{1.,0.,.5,.5},{1./6.,1./3.,.75,7./12.},{0.,0.,1.,1.},
                    {.75,0.,.625,.375},{.5,.25,.625,.875},{0.,.25,0.,0.},{0.,0.,0.,0.},
                    {0.,.25,.875,.625},{0.,.25,.875,.625},{1.,1.,1.,1.}};
                const unsigned xs[] = {5u,3u,5u,1u}, ys[] = {5u,3u,7u,7u};
                local_x = xs[stage]; local_y = ys[stage]; double weight = weights[case_index-36u][stage];
                if (kind == TEST_COLR_SWEEP_ELLIPSE && stage >= 2u) {
                    double a = atan(4.)/6.28318530717958647692; weight = stage == 2u ? 1.-a : .5+a;
                }
                if (kind == TEST_COLR_SWEEP_SHEAR) {
                    double a = atan(2.)/6.28318530717958647692, b = atan(2./3.)/6.28318530717958647692;
                    weight = stage == 0u ? 0. : stage == 1u ? .5-a : stage == 2u ? 1.-b : .5+a;
                }
                rgba[0] = 128.*(1.-weight); rgba[1] = 0.; rgba[2] = 255.*weight;
                if (kind == TEST_COLR_SWEEP_TRANSPARENT) rgba[2] = 0.;
                rgba[3] = rgba[0]+rgba[2];
                if (kind == TEST_COLR_SWEEP_FOREGROUND) {
                    rgba[2] = 0.; rgba[3] = rgba[0]+127.5*weight;
                    for (unsigned c = 0u; c < 3u; ++c) rgba[c] += decode_luminance(foregrounds[stage][c]/255.)*127.5*weight;
                }
            }
            if (case_index >= 50u) {
                static const double blended[][4] = {{128,0,128,255},{128,0,128,192},{128,0,64,192},{64,0,64,192},
                    {128,0,128,192},{128,0,64,192},{128,0,64,192},{64,0,128,192},{128,0,64,192},{128,0,128,192},
                    {128,0,128,192},{64,0,64,192},{77,14,128,192},{128,0,64,192},{77,14,128,192},{87,0,64,192}};
                if (case_index < 66u) memcpy(rgba,blended[case_index-50u],sizeof(rgba));
                else if (kind == TEST_COLR_BLEND_FOREGROUND_AFTER || kind == TEST_COLR_BLEND_FOREGROUND_BEFORE) {
                    double weight = kind == TEST_COLR_BLEND_FOREGROUND_AFTER ? 128. : 32.;
                    double fixed = kind == TEST_COLR_BLEND_FOREGROUND_AFTER ? 32. : 64.;
                    for (unsigned c = 0u; c < 3u; ++c)
                        rgba[c] = decode_luminance(foregrounds[stage][c]/255.)*weight + (c == 1u ? 0. : fixed);
                    rgba[3] = 224.;
                } else if (kind == TEST_COLR_BLEND_CLIP) { rgba[0] = rgba[2] = 128.; rgba[1] = 0.; rgba[3] = 192.; }
                else { local_x = 3u; rgba[0] = 96.; rgba[1] = 0.; rgba[2] = 64.; rgba[3] = 223.; }
            }
            int sx = cells[0].bearing_x + (int)local_x, sy = cells[0].bearing_y + (int)local_y;
            check_true(sx >= 0 && sy >= 0 && sx < 64 && sy < 64);
            uint8_t pixel[4];
            check_equal(cleartty_gl_renderer_read_pixels(renderer, (unsigned)sx, (unsigned)(63-sy), 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
            double opacity = stage == 1u ? 128./255. : 1.;
            for (unsigned c = 0u; c < 3u; ++c) {
                double expected = 255.*encode_luminance(rgba[c]/255.*opacity);
                if (gradient) check_within(decode_luminance(pixel[c]/255.), rgba[c]/255.*opacity, 2./255.);
                else check_within((double)pixel[c], expected, 2.);
            }
            if (kind == TEST_COLR_GROUP_BOX || kind == TEST_COLR_GROUP_GLYPH || kind == TEST_COLR_BLEND_CLIP) {
                check_equal(cleartty_gl_renderer_read_pixels(renderer, (unsigned)cells[0].bearing_x, (unsigned)(63-sy), 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
                const double edge[3] = {kind == TEST_COLR_BLEND_CLIP ? 64. : 32.,0.,64.};
                for (unsigned c = 0u; c < 3u; ++c) {
                    double expected = 255.*encode_luminance(edge[c]/255.*opacity);
                    check_within((double)pixel[c], expected, 2.);
                }
            }
            check_equal(cleartty_gl_renderer_last_status(renderer), CLEARTTY_OK);
        }
    }
    }
    for (unsigned variant = 0u; variant < 21u; ++variant) {
    it("executes nonlinear foreground paint programs on GPU with independent CPU blend reference variant=%u",variant) {
        unsigned kind = variant < 16u ? TEST_COLR_DYNAMIC_BLEND_FIRST+variant : variant == 16u ? TEST_COLR_BLEND_FOREGROUND_GRADIENT :
            variant == 17u ? TEST_COLR_BLEND_FOREGROUND_REFERENCE : variant == 18u ? TEST_COLR_BLEND_NESTED_FOREGROUND :
            variant == 19u ? TEST_COLR_BLEND_FOREGROUND : TEST_COLR_DYNAMIC_CLIP;
        layer_font_blob = test_colr_font(kind); check_not_null(layer_font_blob);
        unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length);
        const cleartty_font_options options = {16u,128u,128u,4u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 4u; config.font = font;
        check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK);
        check_equal(backend.update(renderer,candidate,4u,2u),CLEARTTY_OK); backend = cleartty_gl_renderer_backend(renderer);
        check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,4u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,4u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 6u; ++stage) {
            const uint32_t inks[] = {UINT32_C(0xffff00ff),UINT32_C(0xff00ff80),UINT32_C(0x000000ff),
                UINT32_C(0x8040c0ff),UINT32_C(0xffffffff),UINT32_C(0x000000ff)};
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = inks[stage];
            terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff);
            terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u;
            check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[4]; cleartty_pass pass;
            check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false;
            check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u);
            check_equal(cells[0].flags & CLEARTTY_CELL_PAINT_GRAPH,CLEARTTY_CELL_PAINT_GRAPH);
            check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK);
            check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),1u),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            double paint_source[4],backdrop[] = {128./255.,0.,0.,128./255.}, expected[4];
            double alpha = variant == 19u ? 1. : 128./255.;
            for (unsigned c = 0u; c < 3u; ++c) paint_source[c] = decode_luminance(cells[0].color[c]/255.)*alpha;
            paint_source[3] = alpha;
            if (variant == 16u) {
                for (unsigned c = 0u; c < 3u; ++c) paint_source[c] = decode_luminance(cells[0].color[c]/255.)*.25+(c == 0u ? 64./255. : 0.);
                paint_source[3] = 64./255.+.25;
            }
            if (variant == 18u) { paint_source[2] += 128./255.*(1.-alpha); paint_source[3] += 128./255.*(1.-alpha); }
            colr_blend(variant < 16u ? 12u+variant : 23u,paint_source,backdrop,expected);
            unsigned x = (unsigned)cells[0].bearing_x+(variant == 19u ? 5u : 3u), y = (unsigned)cells[0].bearing_y+5u;
            uint8_t pixel[4]; check_equal(cleartty_gl_renderer_read_pixels(renderer,x,63u-y,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
            for (unsigned c = 0u; c < 3u; ++c) check_within(decode_luminance(pixel[c]/255.),expected[c]*cells[0].color[3]/255.,2./255.);
            if (variant == 20u) {
                check_equal(cleartty_gl_renderer_read_pixels(renderer,(unsigned)cells[0].bearing_x,63u-y,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
                for (unsigned c = 0u; c < 3u; ++c) check_within(decode_luminance(pixel[c]/255.),.5*expected[c]*cells[0].color[3]/255.,2./255.);
            }
            check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    it("replaces immutable paint tapes on the retained context and rejects invalid indices or frame work") {
        const cleartty_font_options options = {16u,128u,128u,4u,true};
        for (unsigned i = 0u; i < 2u; ++i) {
            if (layer_font_blob != NULL) hb_blob_destroy(layer_font_blob);
            layer_font_blob = test_colr_font(TEST_COLR_DYNAMIC_BLEND_FIRST+(i == 0u ? 11u : 1u)); check_not_null(layer_font_blob);
            unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length);
            check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,i == 0u ? &font : &next_font),CLEARTTY_OK);
        }
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,4u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,4u),CLEARTTY_OK);
        terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = UINT32_C(0x00ff00ff); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[4]; cleartty_pass pass; HGLRC context = wglGetCurrentContext();
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false;
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 4u; config.font = stage == 1u ? next_font : font;
            check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,4u,2u),CLEARTTY_OK);
            backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
            check_true(wglGetCurrentContext() == context);
            check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK);
            check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK);
            check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),(uint32_t)count),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            uint8_t pixel[4]; check_equal(cleartty_gl_renderer_read_pixels(renderer,3u,58u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
            check_within(decode_luminance(pixel[0]/255.),(stage == 1u ? 128. : 64.)/255.,2./255.);
        }
        for (unsigned invalid = 0u; invalid < 3u; ++invalid) {
            cleartty_cell_text bad = cells[0];
            if (invalid == 0u) bad.padding[0] = 1u;
            if (invalid == 1u) bad.padding[0] = bad.padding[1] = 255u;
            if (invalid == 2u) bad.glyph_h = 43u;
            check_equal(backend.upload_cells(renderer,&bad,1u),CLEARTTY_INVALID_DATA);
        }
        const cleartty_paint_instruction *ops; uint32_t n; check_equal(cleartty_font_get_paints(font,&ops,&n),CLEARTTY_OK);
        unsigned first = cells[0].padding[0]+((unsigned)cells[0].padding[1]<<8u);
        uint64_t work = (uint64_t)cells[0].glyph_w*cells[0].glyph_h*ops[first].c;
        size_t excessive = (size_t)((UINT64_C(256)*1024u*1024u)/work)+1u; check_true(excessive <= 65536u);
        paint_cells = malloc(excessive*sizeof(*paint_cells)); check_not_null(paint_cells);
        for (size_t i = 0u; i < excessive; ++i) paint_cells[i] = cells[0];
        check_equal(backend.resize(renderer,256u,256u),CLEARTTY_OK);
        check_equal(backend.upload_cells(renderer,paint_cells,excessive),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(backend.resize(renderer,4u,2u),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        size_t half = excessive/2u+1u;
        check_equal(backend.resize(renderer,256u,256u),CLEARTTY_OK);
        check_equal(backend.upload_cells(renderer,paint_cells,half),CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),(uint32_t)half),CLEARTTY_OK);
        pass.steps[3] = pass.steps[2]; pass.step_count = 4u;
        check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_CAPACITY_EXCEEDED);
    }
    for (unsigned transport = 0u; transport < 10u; ++transport) for (unsigned kind = 0u; kind < 88u; ++kind) {
    it("renders authored non-SFNT bitmap coverage with foreground inverse and opacity kind=%u transport=%u",kind,transport) {
        const unsigned formats[] = {0u,4u,8u,12u,25u,38u,51u,63u};
        bool winfont = (kind >= 12u && kind < 20u) || (kind >= 24u && kind < 32u) || (kind >= 40u && kind < 62u),gray = (kind >= 20u && kind < 24u) || kind >= 62u;
        unsigned dual_layout = kind >= 62u ? (kind-62u)/2u : 0u,gray_depth = kind >= 80u ? (kind-80u)%4u : kind >= 62u ? dual_layout%4u : gray ? kind-20u : 0u;
        static const unsigned charset_choices[] = {3u,6u,15u,17u,32u,33u,44u,45u}; const test_charset_case *charset_entry = kind >= 32u && kind < 40u ? &test_charsets[charset_choices[kind-32u]] : NULL;
        const test_fnt_charset_case *fnt_entry = kind >= 40u && kind < 62u ? &test_fnt_charsets[(kind-40u)/2u] : NULL; unsigned fnt_form = fnt_entry ? ((kind-40u)/2u)%4u : 0u;
        /* The Vietnamese GPU probe is O-with-horn; the CPU matrix separately
         * checks the combining grave after a base with no precomposed form. */
        unsigned fnt_probe = fnt_entry ? (fnt_entry->scalar == 0x300u ? 0xd5u : fnt_entry->probe) : 0u;
        uint32_t fnt_scalar = fnt_entry ? (fnt_entry->scalar == 0x300u ? 0x1a0u : fnt_entry->scalar) : 0u;
        bool fnt_version = fnt_form ? (kind&1u) == 0u : (kind&1u) != 0u;
        layer_font_blob = kind >= 80u ? test_bdf_decimal_font(1u<<gray_depth,kind < 84u ? 4u : 5u,kind%4u) : kind >= 62u ? test_bdf_dual_font(1u<<gray_depth,kind&1u ? 3u : 2u,dual_layout,TEST_BDF_DUAL_GOOD) : fnt_entry ? (!fnt_form ? test_fnt_font_charset(fnt_version,TEST_FNT_REGULAR,fnt_entry->id,fnt_probe) : fnt_form == 1u ? test_fon_font_charset(fnt_version,TEST_FON_REGULAR,fnt_entry->id,fnt_probe) : test_pe_font_charset(fnt_form == 3u,fnt_version,7u,TEST_PE_MULTILINGUAL,fnt_entry->id,fnt_probe)) :
            charset_entry ? test_pcf_font_charset(kind&1u ? 63u : 0u,true,true,TEST_PCF_REGULAR,charset_entry->registry,charset_entry->encoding,charset_entry->raw,0x7eu) :
            kind >= 24u ? test_pe_font(kind >= 28u,((kind&1u) != 0u) != ((kind&2u) != 0u),kind >= 28u ? 7u : 3u,kind >= 28u ? TEST_PE_SHARED : TEST_PE_MULTILINGUAL) :
            kind >= 20u ? test_bdf_depth_font(1u<<(kind-20u),kind&1u ? 3u : 2u,kind-20u,TEST_BDF_DEPTH_GOOD) :
            kind >= 18u ? test_fon_font(kind == 19u,TEST_FON_REGULAR) :
            kind >= 12u ? test_fnt_font((kind&1u) != 0u,kind < 14u ? TEST_FNT_REGULAR : kind < 16u ? TEST_FNT_BOLD : TEST_FNT_LEADING) :
            kind < 2u ? test_bdf_font(kind) : kind >= 10u ? test_pcf_font(kind == 10u ? 24u : 40u,false,true,TEST_PCF_CROSS_ROW) :
            test_pcf_font(formats[kind-2u],(kind&1u) != 0u,kind%3u != 0u,(kind&1u) != 0u ? TEST_PCF_BOLD : TEST_PCF_REGULAR);
        check_not_null(layer_font_blob);
        unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length);
        const cleartty_font_options options = {16u,kind >= 12u ? 256u : 128u,kind >= 12u ? 256u : 128u,4u,true};
        if (transport) { raster_xml = test_font_transport(vstr_from_buf(bytes,length),transport-1u,kind%3u); check_not_null(raster_xml); }
        vstr source_bytes = transport ? tstr_to_v(raster_xml) : vstr_from_buf(bytes,length);
        if (kind >= 24u && kind < 32u) { cleartty_font_source font_source = {source_bytes,kind&2u ? 2u : 0u}; const cleartty_font_axes axes = {0}; check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), font_source,&options,1.f,&axes,0u,&font),CLEARTTY_OK); }
        else if (fnt_entry && fnt_form) { cleartty_font_source font_source = {source_bytes,fnt_form == 1u ? 1u : 2u}; const cleartty_font_axes axes = {0}; check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), font_source,&options,1.f,&axes,0u,&font),CLEARTTY_OK); }
        else check_equal(cleartty_font_create(cleartty_heap_allocator(), source_bytes,&options,&font),CLEARTTY_OK);
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 4u; config.font = font;
        check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,4u,2u),CLEARTTY_OK);
        backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,4u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,4u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen);
            terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xffff00ff) : stage == 1u ? UINT32_C(0x8040c080) : UINT32_C(0x000000ff);
            terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff);
            terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u;
            check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[4]; cleartty_pass pass;
            check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false;
            check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK); check_equal(count,(size_t)(winfont ? 4u : 1u));
            check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK);
            check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),(uint32_t)count),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            const uint8_t rows[] = {0x70,0x88,0x88,0xf8,0x88};
            const uint8_t samples[4][15] = {{0,255,0,255,255,255,0,255,0,0,255,255,0,0,255},{0,85,170,255,85,255,170,85,0,170,85,0,255,170,255},{0,17,119,255,238,255,136,51,0,34,17,238,255,153,68},{0,1,127,255,254,255,128,3,0,2,1,254,255,129,4}};
            for (unsigned y = 0u; y < (gray ? 3u : 5u); ++y) for (unsigned x = 0u; x < 5u; ++x) {
                uint8_t pixel[4]; check_equal(cleartty_gl_renderer_read_pixels(renderer,gray ? (unsigned)cells[0].bearing_x+x : 1u+x,gray ? 63u-(unsigned)cells[0].bearing_y-y : 60u-y,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
                double coverage = gray ? samples[gray_depth][y*5u+x]/255. : (kind < 10u || kind >= 12u || y < 4u) && (rows[y] & (0x80u>>x)) != 0u ? 1. : 0.;
                for (unsigned c = 0u; c < 3u; ++c) {
                    double expected = decode_luminance(cells[0].color[c]/255.)*cells[0].color[3]/255.*coverage;
                    check_within(decode_luminance(pixel[c]/255.),expected,2./255.);
                }
            }
            if (charset_entry) {
                cleartty_screen_carriage_return(&terminal.screen); check_equal(cleartty_screen_put(&terminal.screen,charset_entry->scalar),CLEARTTY_OK); check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false;
                check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(cells[0].glyph_w,9u); check_equal(cells[0].glyph_h,2u); check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK);
                check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),(uint32_t)count),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
                for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 9u; ++x) {
                    uint8_t pixel[4]; check_equal(cleartty_gl_renderer_read_pixels(renderer,(unsigned)cells[0].bearing_x+x,63u-(unsigned)cells[0].bearing_y-y,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
                    for (unsigned channel = 0; channel < 3u; ++channel) { double expected = decode_luminance(cells[0].color[channel]/255.)*cells[0].color[3]/255.; check_within(decode_luminance(pixel[channel]/255.),expected,2./255.); }
                }
            }
            if (winfont) {
                cleartty_screen_carriage_return(&terminal.screen); check_equal(cleartty_screen_put(&terminal.screen,fnt_entry ? fnt_scalar : 0x20acu),CLEARTTY_OK);
                check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false;
                check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK); check_equal(count,(size_t)4u);
                check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK);
                check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),(uint32_t)count),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
                for (unsigned x = 0u; x < 9u; ++x) {
                    uint8_t pixel[4]; check_equal(cleartty_gl_renderer_read_pixels(renderer,x,60u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
                    bool ink = (x >= 1u && x <= 6u) || (x == 8u && (kind&1u) != 0u);
                    for (unsigned c = 0u; c < 3u; ++c) {
                        double expected = ink ? decode_luminance(cells[0].color[c]/255.)*cells[0].color[3]/255. : 0.;
                        check_within(decode_luminance(pixel[c]/255.),expected,2./255.);
                    }
                }
            }
            check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    for (unsigned limit = 0u; limit < 4u; ++limit) for (unsigned paint = 1u; paint < 3u; ++paint) {
    it("renders clipped miters against authored polygon glyphs across SGR limit=%u paint=%u",limit,paint) {
        raster_xml = test_svg_join_document(limit,0u,paint,false); check_not_null(raster_xml); layer_font_blob = test_svg_font(tstr_to_v(raster_xml),true,3u,TEST_SVG_SHARED); check_not_null(layer_font_blob); unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length); const cleartty_font_options options = {16u,128u,128u,4u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        cleartty_font_metrics metrics; check_equal(cleartty_font_get_metrics(font,&metrics),CLEARTTY_OK); cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 4u; config.font = font; check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,4u,2u),CLEARTTY_OK); backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,4u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,4u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xff00ffff) : stage == 1u ? UINT32_C(0x40c08080) : UINT32_C(0x000000ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[4]; cleartty_pass pass; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false; check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK); check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),2u),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            for (unsigned y = 0; y < cells[0].glyph_h; ++y) for (unsigned x = 0; x < cells[0].glyph_w; ++x) {
                uint8_t pixel[2][4]; for (unsigned i = 0; i < 2u; ++i) check_equal(cleartty_gl_renderer_read_pixels(renderer,(unsigned)((int)(cells[i].grid_x*metrics.cell_width)+(int)cells[i].bearing_x)+x,63u-(unsigned)cells[i].bearing_y-y,1u,1u,pixel[i],sizeof(pixel[i])),CLEARTTY_OK); for (unsigned c = 0; c < 4u; ++c) check_within((double)pixel[0][c],(double)pixel[1][c],2.);
            }
            check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    for (unsigned variant = 0; variant < 26u; ++variant) for (unsigned paint = 1u; paint < 3u; ++paint) {
    it("renders SVG arcs curve pairs across SGR/inverse/alpha variant=%u paint=%u",variant,paint) {
        unsigned shape = variant < 20u ? variant/4u : (variant-20u)%2u ? 3u : 0u,limit = variant < 20u && variant%4u >= 2u ? 4u : 1u,flags = variant < 20u ? 0u : 1u+(variant-20u)/2u,transform = variant < 20u ? 0u : 2u; bool clipped = variant < 20u && (variant&1u);
        raster_xml = test_svg_arcs_document(shape,transform,paint,clipped,limit,flags); check_not_null(raster_xml); layer_font_blob = test_svg_font(tstr_to_v(raster_xml),true,3u,TEST_SVG_SHARED); check_not_null(layer_font_blob); unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length); const cleartty_font_options options = {16u,128u,128u,8u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        cleartty_font_metrics metrics; check_equal(cleartty_font_get_metrics(font,&metrics),CLEARTTY_OK); cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 8u; config.font = font; check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,8u,2u),CLEARTTY_OK); backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,8u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,8u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xff00ffff) : stage == 1u ? UINT32_C(0x40c08080) : UINT32_C(0x000000ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; cleartty_screen_set_cursor(&terminal.screen,1u,1u); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); cleartty_screen_set_cursor(&terminal.screen,1u,5u); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[8]; cleartty_pass pass; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false; check_equal(backend.build_row(renderer,&state,1u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK); check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),2u),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            for (unsigned y = 0; y < cells[0].glyph_h; ++y) for (unsigned x = 0; x < cells[0].glyph_w; ++x) {
                uint8_t pixel[2][4]; for (unsigned i = 0; i < 2u; ++i) { unsigned px = (unsigned)((int)(cells[i].grid_x*metrics.cell_width)+(int)cells[i].bearing_x)+x,py = (unsigned)(63-(int)(cells[i].grid_y*metrics.cell_height)-(int)cells[i].bearing_y-(int)y); cleartty_status read = cleartty_gl_renderer_read_pixels(renderer,px,py,1u,1u,pixel[i],sizeof(pixel[i])); check(read == CLEARTTY_OK,"read glyph=%u x=%u y=%u cellwidth=%u status=%d",i,px,py,metrics.cell_width,(int)read); } for (unsigned c = 0; c < 4u; ++c) check_within((double)pixel[0][c],(double)pixel[1][c],2.);
            }
            check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    for (unsigned kind = 0u; kind < TEST_SVG_CLIP_CASES; ++kind) for (unsigned masked = 0u; masked < 2u; ++masked) {
    it("renders geometric clip unions across SGR/inverse/alpha kind=%u masked=%u",kind,masked) {
        /* Use the same area grid for the independent authored outline: a1-byte
         * FT coverage difference can become3 sRGB bytes at a dark AA edge. Core
         * tests retain the FT comparison and independent analytic pixel areas. */
        raster_xml = test_svg_union_document(kind,1u,2u,masked != 0u,true); check_not_null(raster_xml); layer_font_blob = test_svg_font(tstr_to_v(raster_xml),true,3u,masked ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(layer_font_blob); unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length); const cleartty_font_options options = {16u,128u,128u,8u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        cleartty_font_metrics metrics; check_equal(cleartty_font_get_metrics(font,&metrics),CLEARTTY_OK); cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 8u; config.font = font; check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,8u,2u),CLEARTTY_OK); backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,8u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,8u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xff00ffff) : stage == 1u ? UINT32_C(0x40c08080) : UINT32_C(0x000000ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; cleartty_screen_set_cursor(&terminal.screen,1u,1u); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); cleartty_screen_set_cursor(&terminal.screen,1u,5u); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[8]; cleartty_pass pass; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false; check_equal(backend.build_row(renderer,&state,1u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK); check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),2u),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            for (unsigned y = 0; y < cells[0].glyph_h; ++y) for (unsigned x = 0; x < cells[0].glyph_w; ++x) {
                uint8_t pixel[2][4]; for (unsigned i = 0; i < 2u; ++i) { unsigned px = (unsigned)((int)(cells[i].grid_x*metrics.cell_width)+(int)cells[i].bearing_x)+x,py = (unsigned)(63-(int)(cells[i].grid_y*metrics.cell_height)-(int)cells[i].bearing_y-(int)y); check_equal(cleartty_gl_renderer_read_pixels(renderer,px,py,1u,1u,pixel[i],sizeof(pixel[i])),CLEARTTY_OK); } for (unsigned c = 0; c < 4u; ++c) check_within((double)pixel[0][c],(double)pixel[1][c],2.);
            }
            check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    for (unsigned used = 0u; used < 12u; ++used) for (unsigned kind = 0u; kind < (unsigned)(used == 11u ? TEST_SVG_INITIAL_SIZE_CASES : used == 10u ? TEST_SVG_CSS_GEOMETRY_CASES : used == 9u ? TEST_SVG_GEOMETRY_MATH_CASES : used == 8u ? TEST_SVG_DASH_MATH_CASES : used == 7u ? TEST_SVG_DIMENSION_MATH_CASES : used == 6u ? TEST_SVG_ORIENTATION_MATH_CASES : used == 5u ? TEST_SVG_MARKER_MATH_CASES : used == 4u ? TEST_SVG_GRADIENT_MATH_CASES : used == 3u ? TEST_SVG_ROOT_MATH_CASES : used == 2u ? TEST_SVG_FRAME_MATH_CASES : used ? TEST_SVG_USED_STROKE_CASES : TEST_SVG_LENGTH_CASES); ++kind) {
    it("renders SVG constant and used length math like numeric geometry through GPU pixels and SGR used=%u kind=%u",used,kind) {
        if (used == 10u && kind >= TEST_SVG_CSS_GEOMETRY_ROOT_FIRST) layer_font_blob = test_svg_css_geometry_root_font(kind,true);
        else if (used == 3u) layer_font_blob = test_svg_root_math_font(kind,true,(kind&1u) != 0u);
        else if (used == 7u && kind >= 12u) layer_font_blob = test_svg_dimension_root_math_font(kind,true);
        else { raster_xml = used == 11u ? test_svg_initial_size_document(kind) : used == 10u ? test_svg_css_geometry_document(kind) : used == 9u ? test_svg_geometry_math_document(kind) : used == 8u ? test_svg_dash_math_document(kind) : used == 7u ? test_svg_dimension_math_document(kind) : used == 6u ? test_svg_orientation_math_document(kind) : used == 5u ? test_svg_marker_math_document(kind) : used == 4u ? test_svg_gradient_math_document(kind) : used == 2u ? test_svg_frame_math_document(kind) : used ? test_svg_used_stroke_document(kind) : test_svg_length_document(kind); check_not_null(raster_xml); layer_font_blob = test_svg_font(tstr_to_v(raster_xml),true,3u,TEST_SVG_SHARED); }
        check_not_null(layer_font_blob); unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length); const cleartty_font_options options = {16u,128u,128u,4u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        cleartty_font_metrics metrics; check_equal(cleartty_font_get_metrics(font,&metrics),CLEARTTY_OK); cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 4u; config.font = font; check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,4u,2u),CLEARTTY_OK); backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,4u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,4u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xff00ffff) : stage == 1u ? UINT32_C(0x40c08080) : UINT32_C(0x000000ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[4]; cleartty_pass pass; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false; check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK); check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),2u),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            if (used >= 9u) for (unsigned i = 0u; i < 2u; ++i) { check_greater_equal((int)cells[i].bearing_y,0); check_less_equal((unsigned)cells[i].bearing_y+cells[i].glyph_h,64u); }
            if (used == 6u || used >= 9u) {
                int right = (int)(cells[0].grid_x*metrics.cell_width)+(int)cells[0].bearing_x+(int)cells[0].glyph_w,left = (int)(cells[1].grid_x*metrics.cell_width)+(int)cells[1].bearing_x;
                check_less_equal(right,left);
            }
            for (unsigned y = 0u; y < cells[0].glyph_h; ++y) for (unsigned x = 0u; x < cells[0].glyph_w; ++x) {
                uint8_t pixel[2][4]; for (unsigned i = 0u; i < 2u; ++i) check_equal(cleartty_gl_renderer_read_pixels(renderer,(unsigned)((int)(cells[i].grid_x*metrics.cell_width)+(int)cells[i].bearing_x)+x,63u-(unsigned)cells[i].bearing_y-y,1u,1u,pixel[i],sizeof(pixel[i])),CLEARTTY_OK); check_equal(pixel[0],pixel[1],sizeof(pixel[0]));
            }
            check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    for (unsigned effect = 0u; effect < 7u; ++effect) for (unsigned scope = 0u; scope < 2u; ++scope) {
    it("renders constrained SVG coordinates like independently authored geometry across SGR effect=%u scope=%u",effect,scope) {
        raster_xml = test_svg_constrained_document(effect,scope,2u,false,true); check_not_null(raster_xml); layer_font_blob = test_svg_font(tstr_to_v(raster_xml),true,3u,TEST_SVG_SHARED); check_not_null(layer_font_blob); unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length); const cleartty_font_options options = {16u,128u,128u,4u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        cleartty_font_metrics metrics; check_equal(cleartty_font_get_metrics(font,&metrics),CLEARTTY_OK); cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 4u; config.font = font; check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,4u,2u),CLEARTTY_OK); backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,4u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,4u),CLEARTTY_OK);
        for (unsigned stage = 0; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xff00ffff) : stage == 1u ? UINT32_C(0x40c08080) : UINT32_C(0x000000ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[4]; cleartty_pass pass; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false; check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cells[0].glyph_w,cells[1].glyph_w); check_equal(cells[0].glyph_h,cells[1].glyph_h); check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK); check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),2u),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            for (unsigned y = 0; y < cells[0].glyph_h; ++y) for (unsigned x = 0; x < cells[0].glyph_w; ++x) {
                uint8_t pixel[2][4]; for (unsigned i = 0; i < 2u; ++i) check_equal(cleartty_gl_renderer_read_pixels(renderer,(unsigned)((int)(cells[i].grid_x*metrics.cell_width)+(int)cells[i].bearing_x)+(unsigned)x,63u-(unsigned)cells[i].bearing_y-y,1u,1u,pixel[i],sizeof(pixel[i])),CLEARTTY_OK); check_equal(pixel[0],pixel[1],sizeof(pixel[0]));
            }
            check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    for (unsigned kind = 0u; kind < 12u; ++kind) for (unsigned reference = 0u; reference < 2u; ++reference) {
    it("renders dynamic SVG luminance/alpha masks and ordered nested groups across SGR kind=%u reference=%u",kind,reference) {
        raster_xml = test_svg_mask_document(kind,reference != 0u); check_not_null(raster_xml); layer_font_blob = test_svg_font(tstr_to_v(raster_xml),true,2u,0u); check_not_null(layer_font_blob); unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length); const cleartty_font_options options = {16u,128u,128u,4u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 4u; config.font = font; check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,4u,2u),CLEARTTY_OK); backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,4u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,4u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xff00ffff) : stage == 1u ? UINT32_C(0x40c08080) : UINT32_C(0x000000ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[4]; cleartty_pass pass; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false; check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK); check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),1u),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) {
                uint8_t pixel[4]; double rgb[3],alpha; test_svg_mask_expected(kind,x,cells[0].color,rgb,&alpha); check_equal(cleartty_gl_renderer_read_pixels(renderer,(unsigned)cells[0].bearing_x+x,63u-(unsigned)cells[0].bearing_y-y,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
                for (unsigned c = 0; c < 3u; ++c) check_within(decode_luminance(pixel[c]/255.),decode_luminance(rgb[c])*alpha*cells[0].color[3]/255.,3./255.);
            }
            check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    for (unsigned variant = 0u; variant < 3u; ++variant) for (unsigned kind = 0u; kind < (variant == 0u ? TEST_LINEAR_MASK_CASES : variant == 1u ? 6u : 16u); ++kind) for (unsigned mode = 0u; mode < (variant == 2u ? 1u : 3u); ++mode) {
    it("renders CSS linear/repeating gradients and mixed mask sources on GPU variant=%u kind=%u mode=%u",variant,kind,mode) {
        unsigned actual = variant == 1u ? 9u : kind,context = variant == 1u ? kind+1u : 0u;
        raster_xml = variant == 2u ? test_svg_linear_mask_layers_document(kind/4u,2u,kind%4u,kind%2u != 0u) : test_svg_linear_mask_document(actual,mode,kind%3u,context); check_not_null(raster_xml); layer_font_blob = test_svg_font(tstr_to_v(raster_xml),true,2u,0u); check_not_null(layer_font_blob); unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length); const cleartty_font_options options = {16u,128u,128u,4u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 4u; config.font = font; check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,4u,2u),CLEARTTY_OK); backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL; check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,4u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,4u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xff00ffff) : stage == 1u ? UINT32_C(0x40c08080) : UINT32_C(0x000000ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); uint32_t ink = stage == 2u ? cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.current) : cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current); const uint8_t color[] = {(uint8_t)(ink>>24u),(uint8_t)(ink>>16u),(uint8_t)(ink>>8u),(uint8_t)ink};
            size_t copied,count; cleartty_cell_text cells[4]; cleartty_pass pass; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false; check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK); check_less_equal(count,(size_t)1u); check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK); check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),1u),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) {
                double expected = (variant == 2u ? test_svg_linear_mask_layers_expected(kind/4u,2u,kind%4u,color,x,y) : test_svg_linear_mask_expected(actual,mode,context,color,x,y))*color[3]/255.;
                /* No glyph emission is checked here and in the CPU atlas test.
                 * Empty-draw framebuffer readback remains a separate tracked
                 * observation; this matrix checks visible gradient pixels. */
                if (!count) check_equal(expected,0.);
                else { uint8_t pixel[4]; check_equal(cleartty_gl_renderer_read_pixels(renderer,1u+x,63u-y,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK); check_within(decode_luminance(pixel[0]/255.),expected,5./255.); check_equal(pixel[1],0u); check_equal(pixel[2],0u); }
            } check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    for (unsigned operation = 0u; operation < 4u; ++operation) for (unsigned order = 0u; order < 2u; ++order) {
    it("composes inline raster and dynamic luminance SVG masks on the GPU op=%u order=%u",operation,order) {
        raster_xml = test_svg_image_mask_layers_document(operation,3u,order,order != 0u); check_not_null(raster_xml); layer_font_blob = test_svg_font(tstr_to_v(raster_xml),true,2u,0u); check_not_null(layer_font_blob); unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length); const cleartty_font_options options = {16u,128u,128u,4u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 4u; config.font = font; check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,4u,2u),CLEARTTY_OK); backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL; check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,4u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,4u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xff00ffff) : stage == 1u ? UINT32_C(0x40c08080) : UINT32_C(0x000000ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); uint32_t ink = stage == 2u ? cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.current) : cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current); const uint8_t color[] = {(uint8_t)(ink>>24u),(uint8_t)(ink>>16u),(uint8_t)(ink>>8u),(uint8_t)ink};
            size_t copied,count; cleartty_cell_text cells[4]; cleartty_pass pass; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false; check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK); check_less_equal(count,(size_t)1u); check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK); check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),1u),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { double expected = test_svg_image_mask_layers_expected(operation,3u,order,color,x,y)*color[3]/255.; uint8_t pixel[4]; check_equal(cleartty_gl_renderer_read_pixels(renderer,1u+x,63u-y,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK); check_within(decode_luminance(pixel[0]/255.),expected,3./255.); check_equal(pixel[1],0u); check_equal(pixel[2],0u); } check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    for (unsigned kind = 0u; kind < 5u; ++kind) for (unsigned mode = 0u; mode < 3u; ++mode) for (unsigned math = 0u; math < 2u; ++math) {
    it("renders inline raster mask layout/mode/shorthand/math through actual GPU SGR/inverse/alpha kind=%u mode=%u math=%u",kind,mode,math) {
        raster_xml = math ? test_svg_image_mask_math_document(kind,mode,kind%3u) : mode == 1u ? test_svg_image_mask_shorthand(kind,mode,kind%3u) : test_svg_image_mask_document(kind,mode,0u,false,false); check_not_null(raster_xml); layer_font_blob = test_svg_font(tstr_to_v(raster_xml),true,2u,0u); check_not_null(layer_font_blob); unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length); const cleartty_font_options options = {16u,128u,128u,4u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 4u; config.font = font; check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,4u,2u),CLEARTTY_OK); backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL; check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,4u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,4u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xff00ffff) : stage == 1u ? UINT32_C(0x40c08080) : UINT32_C(0x000000ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[4]; cleartty_pass pass; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false; check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK); check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),1u),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { double expected = test_svg_image_mask_expected(kind,mode,0u,x,y)*cells[0].color[3]/255.; uint8_t pixel[4]; check_equal(cleartty_gl_renderer_read_pixels(renderer,(unsigned)cells[0].bearing_x+x,63u-(unsigned)cells[0].bearing_y-y,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK); check_within(decode_luminance(pixel[0]/255.),expected,3./255.); check_equal(pixel[1],0u); check_equal(pixel[2],0u); } check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    for (unsigned operation = 0u; operation < 6u; ++operation) for (unsigned syntax = 0u; syntax < 2u; ++syntax) {
    it("renders CSS mask layer Porter-Duff operators and interpretation across SGR/inverse/alpha op=%u syntax=%u",operation,syntax) {
        raster_xml = test_svg_mask_layers_document(operation,syntax ? 3u : 0u,1u,syntax); check_not_null(raster_xml); layer_font_blob = test_svg_font(tstr_to_v(raster_xml),true,2u,0u); check_not_null(layer_font_blob); unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length); const cleartty_font_options options = {16u,128u,128u,4u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 4u; config.font = font; check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,4u,2u),CLEARTTY_OK); backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL; check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,4u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,4u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xff00ffff) : stage == 1u ? UINT32_C(0x40c08080) : UINT32_C(0x000000ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[4]; cleartty_pass pass; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false; check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK); check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),1u),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            double alpha = test_svg_mask_layers_expected(operation,syntax ? 3u : 0u,1u,cells[0].color)*cells[0].color[3]/255.; for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { uint8_t pixel[4]; check_equal(cleartty_gl_renderer_read_pixels(renderer,(unsigned)cells[0].bearing_x+x,63u-(unsigned)cells[0].bearing_y-y,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK); check_within(decode_luminance(pixel[0]/255.),alpha,3./255.); check_equal(pixel[1],0u); check_equal(pixel[2],0u); } check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    for (unsigned kind = 0u; kind < 4u; ++kind) for (unsigned reference = 0u; reference < 2u; ++reference) {
    it("renders SVG PNG/JPEG and ordered mixed image/foreground pixels across SGR kind=%u reference=%u",kind,reference) {
        raster_xml = test_svg_raster_document(kind,reference != 0u); check_not_null(raster_xml); layer_font_blob = test_svg_font(tstr_to_v(raster_xml),true,2u,0u); check_not_null(layer_font_blob); unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length); const cleartty_font_options options = {16u,128u,128u,4u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 4u; config.font = font; check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,4u,2u),CLEARTTY_OK); backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,4u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,4u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xff00ffff) : stage == 1u ? UINT32_C(0x40c08080) : UINT32_C(0x000000ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[4]; cleartty_pass pass; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false; check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK); check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),1u),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) {
                uint8_t pixel[4]; check_equal(cleartty_gl_renderer_read_pixels(renderer,(unsigned)cells[0].bearing_x+x,63u-(unsigned)cells[0].bearing_y-y,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
                unsigned p = y*2u+x; const double source_alpha[] = {1.,128./255.,1.,0.}; double a = kind == 2u ? 1. : source_alpha[p],alpha = kind == 3u ? .5*(a*.5+.5*(1.-a*.5)) : a;
                for (unsigned c = 0; c < 3u; ++c) { double color = kind == 2u ? 128./255. : p == c ? 1. : 0.; if (kind == 3u) color = (color*a*.5+cells[0].color[c]/255.*.5*(1.-a*.5))/(alpha*2.); check_within(decode_luminance(pixel[c]/255.),decode_luminance(color)*alpha*cells[0].color[3]/255.,2./255.); }
            }
            check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    for (unsigned kind = 0u; kind < 4u; ++kind) for (unsigned reference = 0u; reference < 2u; ++reference) {
    it("renders nested/svg/symbol viewports with CPAL/context/mixed/rotated foreground paints kind=%u reference=%u",kind,reference) {
        layer_font_blob = test_svg_palette_font(vstr_from_cstr(test_svg_frame_document(kind,reference != 0u)),true,2u,0u,TEST_SVG_CPAL_V1); check_not_null(layer_font_blob); unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length); const cleartty_font_options options = {16u,128u,128u,4u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 4u; config.font = font; check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,4u,2u),CLEARTTY_OK); backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,4u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,4u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xff00ffff) : stage == 1u ? UINT32_C(0x40c08080) : UINT32_C(0x000000ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[4]; cleartty_pass pass; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false; check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(cells[0].bearing_x,(int16_t)1); check_equal(cells[0].bearing_y,(int16_t)0); check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK); check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),1u),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) {
                uint8_t pixel[4]; check_equal(cleartty_gl_renderer_read_pixels(renderer,(unsigned)cells[0].bearing_x+x,63u-(unsigned)cells[0].bearing_y-y,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK); double t = (x+.5)/2.,alpha = kind ? .5 : 64./255.;
                for (unsigned c = 0; c < 3u; ++c) { const double orange[] = {1.,128./255.,0.}; double ink = cells[0].color[c]/255.,srgb = kind == 0u ? orange[c] : kind == 3u ? ink : (c == 0u ? 1.-t : 0.)+t*ink; check_within(decode_luminance(pixel[c]/255.),decode_luminance(srgb)*alpha*cells[0].color[3]/255.,2./255.); }
            }
            check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    for (unsigned version = 0u; version < 2u; ++version) for (unsigned kind = 0u; kind < 3u; ++kind) for (unsigned reference = 0u; reference < 2u; ++reference) {
    it("renders CPAL variable alpha and fixed/mixed gradients across terminal colors version=%u kind=%u reference=%u",version,kind,reference) {
        layer_font_blob = test_svg_palette_font(vstr_from_cstr(test_svg_palette_document(kind,reference != 0u)),true,2u,0u,version); check_not_null(layer_font_blob); unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length); const cleartty_font_options options = {16u,128u,128u,4u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 4u; config.font = font; check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,4u,2u),CLEARTTY_OK); backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,4u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,4u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xff00ffff) : stage == 1u ? UINT32_C(0x40c08080) : UINT32_C(0x000000ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[4]; cleartty_pass pass; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false; check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK); check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),1u),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) {
                uint8_t pixel[4]; check_equal(cleartty_gl_renderer_read_pixels(renderer,(unsigned)cells[0].bearing_x+x,63u-(unsigned)cells[0].bearing_y-y,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK); double t = (x+.5)/2.,alpha = .5*(128./255.*(kind ? 1.-t : 1.)+(kind == 1u ? t : 0.));
                for (unsigned c = 0; c < 3u; ++c) { const double orange[] = {1.,128./255.,0.}; double srgb = kind ? orange[c]*(1.-t)+(kind == 1u ? t*cells[0].color[c]/255. : 0.) : orange[c]; check_within(decode_luminance(pixel[c]/255.),decode_luminance(srgb)*alpha*cells[0].color[3]/255.,2./255.); }
            }
            check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    for (unsigned kind = 0u; kind < 6u; ++kind) for (unsigned reference = 0u; reference < 2u; ++reference) {
    it("renders CSS rgba/hsl/named/transparent paints with independent alpha and mixed sRGB kind=%u reference=%u",kind,reference) {
        layer_font_blob = test_svg_font(vstr_from_cstr(test_svg_css_document(kind,reference != 0u)),true,2,0); check_not_null(layer_font_blob); unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length); const cleartty_font_options options = {16u,128u,128u,4u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 4u; config.font = font; check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,4u,2u),CLEARTTY_OK); backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,4u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,4u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xff00ffff) : stage == 1u ? UINT32_C(0x40c08080) : UINT32_C(0x000000ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[4]; cleartty_pass pass; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false; check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK); check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),1u),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) {
                uint8_t pixel[4]; check_equal(cleartty_gl_renderer_read_pixels(renderer,(unsigned)cells[0].bearing_x+x,63u-(unsigned)cells[0].bearing_y-y,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK); double t = (x+.5)/2.;
                double alpha = kind == 1u ? .125 : kind == 2u ? .125*(1.-t) : kind == 3u ? .5*((1.-t)*8./15.+t*.5) : .25;
                for (unsigned c = 0; c < 3u; ++c) {
                    const double orange[] = {1.,128./255.,0.},purple[] = {.4,.2,.6},hsl[] = {1.,.5,0.};
                    double srgb = kind == 0u ? orange[c] : kind == 1u ? c == 1u ? 1. : 0. : kind == 2u ? c == 0u ? 1.-t : 0. : kind == 3u ? (c == 0u ? 1.-t : 0.)+t*cells[0].color[c]/255. : kind == 4u ? purple[c] : hsl[c];
                    check_within(decode_luminance(pixel[c]/255.),decode_luminance(srgb)*alpha*cells[0].color[3]/255.,2./255.);
                }
            }
            check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    for (unsigned kind = 0u; kind < 5u; ++kind) for (unsigned reference = 0u; reference < 2u; ++reference) {
    it("reconstructs ordered mixed SVG in sRGB before linear framebuffer blending kind=%u reference=%u",kind,reference) {
        layer_font_blob = test_svg_font(vstr_from_cstr(test_svg_mixed_document(kind,reference != 0u)),true,2,0); check_not_null(layer_font_blob);
        unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length); const cleartty_font_options options = {16u,128u,128u,4u,true}; check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 4u; config.font = font; config.min_contrast = 21.f; config.linear_correction = true;
        check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,4u,2u),CLEARTTY_OK); backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,4u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,4u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 6u; ++stage) {
            const uint32_t inks[] = {UINT32_C(0xffff00ff),UINT32_C(0xff00ff80),UINT32_C(0x000000ff),UINT32_C(0x8040c0ff),UINT32_C(0xffffffff),UINT32_C(0x000000ff)};
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = inks[stage]; terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[4]; cleartty_pass pass; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false; check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(cells[0].flags&CLEARTTY_CELL_PAINT_GRAPH,CLEARTTY_CELL_PAINT_GRAPH);
            check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK); check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),1u),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            for (unsigned y = 0u; y < 2u; ++y) for (unsigned x = 0u; x < 2u; ++x) {
                uint8_t pixel[4]; check_equal(cleartty_gl_renderer_read_pixels(renderer,(unsigned)cells[0].bearing_x+x,63u-(unsigned)cells[0].bearing_y-y,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
                double t = kind == 4u ? fmax(0.,(hypot((double)x,(double)y)-.5)/1.5) : (x+.5)/2.,alpha = kind >= 3u ? 1.-.5*t : kind == 2u ? .8125 : .75,factor = x ? .25 : .5;
                for (unsigned c = 0u; c < 3u; ++c) {
                    double fg = cells[0].color[c]/255.,red = c == 0u ? 1. : 0.,blue = c == 2u ? 1. : 0.;
                    double srgb = kind == 0u ? (red*.25+fg*.5)/.75 : kind == 1u ? (red*.5+fg*.25)/.75 : kind == 2u ? (red*.1875+blue*.25+fg*.375)/.8125 : (1.-t)*red+t*fg;
                    double expected = decode_luminance(srgb)*alpha*factor*cells[0].color[3]/255.; check_within(decode_luminance(pixel[c]/255.),expected,2./255.);
                }
            }
            if (stage == 0u) {
                cleartty_cell_text bad = cells[0]; unsigned index = bad.padding[0]+((unsigned)bad.padding[1]<<8u); ++index; bad.padding[0] = (uint8_t)index; bad.padding[1] = (uint8_t)(index>>8u); check_equal(backend.upload_cells(renderer,&bad,1u),CLEARTTY_INVALID_DATA);
                cleartty_font_atlas atlas; check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); bad = cells[0]; bad.glyph_h = (atlas.height-bad.glyph_y)/2u+1u; check_equal(backend.upload_cells(renderer,&bad,1u),CLEARTTY_INVALID_DATA);
            }
            check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    for (unsigned clipped = 0u; clipped < 26u; ++clipped) for (unsigned reference = 0u; reference < 2u; ++reference) for (unsigned foreground = 0u; foreground < 2u; ++foreground) {
    it("draws SVG sRGB or dynamic foreground with inverse and opacity clipped=%u reference=%u foreground=%u",clipped,reference,foreground) {
        const char *svg = reference ? foreground ?
            "<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink'><use id='glyph2' xlink:href='#piece' x='32' y='-384' transform='scale(2)' fill='currentColor' opacity='.5'/><defs><g id='piece'><rect width='64' height='64'/><rect width='64' height='64'/></g></defs></svg>" :
            TEST_SVG_BEGIN "<use id='glyph2' href='#piece' x='32' y='-384' transform='scale(2)' fill='#804020' opacity='.5'/><defs><g id='piece'><rect width='64' height='64'/><rect width='64' height='64'/></g></defs>" TEST_SVG_END :
            foreground ? TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='currentColor' opacity='.5'/>" TEST_SVG_END :
            TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='#804020' opacity='.5'/>" TEST_SVG_END;
        if (clipped) svg = test_svg_clip_document(foreground != 0u,reference != 0u);
        if (clipped == 2u) svg = test_svg_box_document(foreground != 0u,reference != 0u);
        if (clipped == 3u) svg = test_svg_linear_document(foreground != 0u,reference != 0u);
        if (clipped == 4u) svg = test_svg_radial_document(foreground != 0u,reference != 0u);
        if (clipped == 5u || clipped == 6u) svg = test_svg_template_document(clipped == 6u,foreground != 0u,reference != 0u);
        if (clipped == 7u || clipped == 8u) svg = test_svg_nested_clip_document(clipped == 8u,foreground != 0u,reference != 0u);
        if (clipped == 9u || clipped == 10u) svg = test_svg_stroke_document(clipped == 10u,foreground != 0u,reference != 0u);
        if (clipped >= 11u) svg = test_svg_dash_document(clipped == 12u,foreground != 0u,reference != 0u);
        if (clipped >= 13u) svg = test_svg_zero_dash_document(clipped == 14u,foreground != 0u,reference != 0u);
        if (clipped >= 15u) svg = test_svg_order_document(clipped == 16u,foreground != 0u,reference != 0u);
        if (clipped >= 17u) svg = test_svg_vector_document(clipped == 18u,foreground != 0u,reference != 0u);
        if (clipped >= 19u) svg = test_svg_marker_document(clipped == 20u,foreground != 0u,reference != 0u);
        if (clipped >= 21u) svg = test_svg_context_document(clipped == 22u,foreground != 0u,reference != 0u);
        if (clipped >= 23u) svg = test_svg_circle_document(clipped-23u,foreground != 0u,reference != 0u);
        layer_font_blob = test_svg_font(vstr_from_cstr(svg),foreground != 0u,2,0); check_not_null(layer_font_blob);
        unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length); const cleartty_font_options options = {16,128,128,4,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2; config.cols = 4; config.font = font;
        check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,4,2),CLEARTTY_OK);
        backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2,4),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2,4),CLEARTTY_OK);
        for (unsigned stage = 0; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? 0xff00ffffu : stage == 1u ? 0x40c08080u : 0x000000ffu;
            terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? 0x00ffffffu : 0x000000ffu; terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u;
            check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[4]; cleartty_pass pass;
            check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false;
            check_equal(backend.build_row(renderer,&state,0,cells,4,&count),CLEARTTY_OK); check_equal(count,(size_t)1);
            check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK);
            check_equal(cleartty_frame_build(&pass,0x000000ffu,(uint32_t)count),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            bool paint_order_case = clipped == 15u || clipped == 16u;
            for (unsigned y = 0; y < (paint_order_case ? 4u : 2u); ++y) for (unsigned x = 0; x < (paint_order_case ? 4u : clipped >= 11u ? 3u : 2u); ++x) {
                uint8_t pixel[4]; check_equal(cleartty_gl_renderer_read_pixels(renderer,(unsigned)cells[0].bearing_x+x,63u-(unsigned)cells[0].bearing_y-y,1,1,pixel,sizeof(pixel)),CLEARTTY_OK);
                for (unsigned c = 0; c < 3u; ++c) {
                    const double fixed[] = {128./255.,64./255.,32./255.};
                    double ink = foreground ? cells[0].color[c]/255. : clipped ? (c == 0u ? 1. : 0.) : fixed[c];
                    double alpha = clipped && x == 1u ? 64. : 128.;
                    if (clipped == 3u || clipped == 5u) {
                        if (foreground) alpha = x == 0u ? 32. : 96.;
                        else { ink = c == 1u ? 0. : c == x*2u ? .75 : .25; alpha = 128.; }
                    }
                    if (clipped == 4u || clipped == 6u) {
                        double t = hypot((double)x,(double)y)/2.;
                        if (foreground) alpha = floor(t*127.5+.5);
                        else { ink = c == 1u ? 0. : floor((c == 0u ? 1.-t : t)*127.5+.5)/128.; alpha = 128.; }
                    }
                    if (clipped == 10u) {
                        if (foreground) alpha = x == 0u ? 32. : 48.;
                        else ink = c == 1u ? 0. : c == x*2u ? .75 : .25;
                    }
                    if (clipped >= 11u) {
                        alpha = x == 1u ? 0. : 128.;
                        if (clipped == 12u || clipped == 14u || clipped == 18u) {
                            double t = (x+.5)/4.;
                            if (foreground) alpha = x == 1u ? 0. : x == 0u ? 16. : 80.;
                            else ink = c == 1u ? 0. : c == 0u ? 1.-t : t;
                        }
                    }
                    if (paint_order_case) {
                        bool inside = x > 0u && x < 3u && y > 0u && y < 3u;
                        alpha = inside ? 80. : 32.;
                        if (!foreground) {
                            const double ordered[2][3] = {{48./80.,0.,32./80.},{64./80.,0.,16./80.}};
                            ink = inside ? ordered[clipped == 16u ? 1u : 0u][c] : c == 2u ? 1. : 0.;
                        }
                    }
                    if (clipped == 20u) {
                        if (foreground) alpha = x == 1u ? 0. : 64.;
                        else ink = c == 1u ? 0. : .5;
                    }
                    if (clipped == 22u) {
                        if (foreground) alpha = x == 1u ? 0. : x == 0u ? 32. : 128.;
                        else ink = c == 1u ? 0. : x == 0u ? c == 0u ? .75 : .25 : c == 2u ? 1. : 0.;
                    }
                    if (clipped >= 23u) {
                        double t = clipped == 23u ? fmax(0.,fmin(1.,(hypot((double)x,(double)y)-.5)/1.5)) : clipped == 24u ? x == 2u ? .5 : ((2.-x)*(2.-x)+y*y)/(4.*(2.-x)) : 1.;
                        bool painted = clipped != 25u || (x == 0u || (x == 1u && y == 0u));
                        alpha = !painted ? 0. : foreground ? floor(t*127.5+.5) : 128.;
                        if (!foreground) ink = c == 1u ? 0. : floor((c == 0u ? 1.-t : t)*127.5+.5)/128.;
                    }
                    double expected = decode_luminance(ink)*(alpha/255.)*cells[0].color[3]/255.;
                    check_within(decode_luminance(pixel[c]/255.),expected,2./255.);
                }
            }
            check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    for (unsigned kind = TEST_SBIX_OVERLAY; kind <= TEST_SBIX_NO_OVERLAY; ++kind) {
    it("draws sbix outline overlays above bitmap color in linear light with dynamic foreground kind=%u",kind) {
        layer_font_blob = test_sbix_overlay_font(kind); check_not_null(layer_font_blob);
        unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob,&length);
        const cleartty_font_options options = {16u,128u,128u,4u,true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window; config.rows = 2u; config.cols = 4u; config.font = font;
        check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK); check_equal(backend.update(renderer,candidate,4u,2u),CLEARTTY_OK);
        backend = cleartty_gl_renderer_backend(renderer); check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,4u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,4u),CLEARTTY_OK);
        for (unsigned stage = 0u; stage < 6u; ++stage) {
            const uint32_t inks[] = {UINT32_C(0xffff00ff),UINT32_C(0xff00ff80),UINT32_C(0x000000ff),
                UINT32_C(0x8040c0ff),UINT32_C(0xffffffff),UINT32_C(0x000000ff)};
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = inks[stage];
            terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = stage == 2u ? UINT32_C(0x00ffffff) : UINT32_C(0x000000ff);
            terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u;
            check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[4]; cleartty_pass pass;
            check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false;
            check_equal(backend.build_row(renderer,&state,0u,cells,4u,&count),CLEARTTY_OK); check_equal(count,(size_t)4u);
            check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK);
            check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),(uint32_t)count),CLEARTTY_OK); check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            const unsigned xs[] = {0u,1u,2u,0u,0u,4u,1u},ys[] = {0u,0u,1u,1u,2u,2u,1u};
            static const double png[][4] = {{255,0,0,255},{0,255,0,128},{0,0,255,255},{0,0,0,0}};
            for (unsigned sample = 0u; sample < 7u; ++sample) {
                unsigned x = xs[sample],y = ys[sample];
                double coverage = kind == TEST_SBIX_OVERLAY ? (x == 0u ? 0. : x == 1u || x == 4u ? .5 : 1.) : 0.;
                uint8_t pixel[4]; check_equal(cleartty_gl_renderer_read_pixels(renderer,(unsigned)cells[0].bearing_x+x,63u-(unsigned)cells[0].bearing_y-y,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
                for (unsigned c = 0u; c < 3u; ++c) {
                    double base_color = x < 2u && y < 2u ? decode_luminance(png[y*2u+x][c]/255.)*png[y*2u+x][3]/255. : 0.;
                    double expected = (decode_luminance(cells[0].color[c]/255.)*coverage+base_color*(1.-coverage))*cells[0].color[3]/255.;
                    check_within(decode_luminance(pixel[c]/255.),expected,2./255.);
                }
            }
            check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_OK);
        }
    }
    }
    it("draws authored foreground COLR fonts through shaping and retained-resource size changes") {
        check_equal(test_read_color_font(&source), 0);
        const uint32_t outlines[] = {'A', 'B', 'A'}; const uint16_t palettes[] = {0u, 0xffffu, 1u};
        layer_font_blob = test_color_layers_font(vstr_from_buf(source.base, source.len), outlines, palettes, 3u);
        check_not_null(layer_font_blob);
        unsigned length; const char *bytes = hb_blob_get_data(layer_font_blob, &length);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 4u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 4u), CLEARTTY_OK);
        HGLRC context = wglGetCurrentContext();
        for (unsigned stage = 0u; stage < 2u; ++stage) {
            cleartty_font_options options = {stage == 0u ? 18u : 24u, 4096u, 4096u, 4u, true};
            cleartty_font **target = stage == 0u ? &font : &next_font;
            check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes, length), &options, target), CLEARTTY_OK);
            cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; config.native_window = window;
            config.rows = 2u; config.cols = 4u; config.font = *target;
            config.min_contrast = 21.0f; config.linear_correction = true;
            check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
            check_equal(backend.update(renderer, candidate, 4u, 2u), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
            backend = cleartty_gl_renderer_backend(renderer);
            check_true(wglGetCurrentContext() == context);
            for (unsigned ink = 0u; ink < 2u; ++ink) {
                static const char first[] = "\x1b[H\x1b[?25l\x1b[38;2;17;199;72m\xf0\x9f\x98\x80\xf0\x9f\x98\x80";
                static const char second[] = "\x1b[H\x1b[38;2;230;40;180m\xf0\x9f\x98\x80\xf0\x9f\x98\x80";
                const char *text = ink == 0u ? first : second;
                check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)text, strlen(text)), CLEARTTY_OK);
                size_t copied, count; cleartty_cell_text cells[4]; cleartty_pass pass;
                check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
                check_equal(backend.build_row(renderer, &state, 0u, cells, 4u, &count), CLEARTTY_OK);
                check_equal(count, (size_t)2u); check_true((cells[0].flags & CLEARTTY_CELL_LAYERED_COLOR) != 0u);
                check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
                check_equal(backend.upload_cells(renderer, cells, count), CLEARTTY_OK);
                check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), (uint32_t)count), CLEARTTY_OK);
                check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
                uint8_t pixels[64u * 64u * 4u]; unsigned checked = 0u;
                check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 0u, 64u, 64u, pixels, sizeof(pixels)), CLEARTTY_OK);
                cleartty_font_atlas atlas = test_font_atlas(*target); const cleartty_cell_text *record = &cells[0];
                for (uint32_t y = 0u; y < record->glyph_h; ++y) for (uint32_t x = 0u; x < record->glyph_w; ++x) {
                    int sx = record->bearing_x + (int)x, sy = record->bearing_y + (int)y;
                    if (sx < 0 || sx >= 64 || sy < 0 || sy >= 64) continue;
                    unsigned composite[4] = {0};
                    for (unsigned layer = 0u; layer < 3u; ++layer) {
                        const uint8_t *tile = atlas.pixels + ((size_t)(record->glyph_y + layer * record->glyph_h + y) *
                            atlas.width + record->glyph_x + x) * 4u;
                        unsigned alpha = tile[3];
                        for (unsigned c = 0u; c < 3u; ++c)
                            composite[c] = (layer == 1u ? record->color[c] * alpha / 255u : tile[c]) + composite[c] * (255u - alpha) / 255u;
                        composite[3] = alpha + composite[3] * (255u - alpha) / 255u;
                    }
                    if (composite[3] == 0u) continue;
                    const uint8_t *actual = pixels + ((size_t)(63 - sy) * 64u + (size_t)sx) * 4u;
                    for (unsigned c = 0u; c < 3u; ++c) {
                        double linear = decode_luminance((double)composite[c] / composite[3]) * composite[3] / 255.0;
                        check_within((double)actual[c], 255.0 * encode_luminance(linear), 2.0);
                    }
                    ++checked;
                }
                check_true(checked > 20u); check_equal(cleartty_gl_renderer_last_status(renderer), CLEARTTY_OK);
            }
        }
    }

    it("changes R8 and RGBA storage on the same texture and samples gray alpha without tinting color") {
        const uint8_t rgba[] = {64u, 0u, 0u, 128u};
        const uint8_t gray = 128u;
        const uint32_t backgrounds[4] = {0};
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)};
        HGLRC context = wglGetCurrentContext();
        GLint texture, current; uint8_t pixel[4];
        cleartty_cell_text cell = {0}; cleartty_pass pass;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
        config.native_window = window; config.rows = config.cols = 2u;
        config.cell_width = config.cell_height = 16u;
        config.atlas_width = config.atlas_height = 1u;
        cell.glyph_w = cell.glyph_h = 1u; cell.color[1] = cell.color[3] = 255u;
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 1u), CLEARTTY_OK);
        for (unsigned round = 0u; round < 3u; ++round) {
            config.atlas_format = round == 1u ? CLEARTTY_ATLAS_R8 : CLEARTTY_ATLAS_RGBA8;
            config.atlas_pixels = round == 1u ? &gray : rgba;
            config.atlas_length = round == 1u ? 1u : sizeof(rgba);
            check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
            check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
            check_true(wglGetCurrentContext() == context);
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &current); check_equal(current, texture);
            check_equal(cleartty_gl_renderer_upload_backgrounds(renderer, backgrounds, 4u), CLEARTTY_OK);
            check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
            check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 63u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
            check_equal(pixel[0], (uint8_t)0u); check_equal(pixel[2], (uint8_t)0u);
            check_true(pixel[1] >= 187u && pixel[1] <= 189u);
            if (round != 1u) {
                cell.flags = CLEARTTY_CELL_COLOR_GLYPH;
                check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
                check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
                check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 63u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
                /* Straight sRGB red=0.5, alpha=0.5, then linear blending. */
                double expected = 255.0 * encode_luminance(decode_luminance(0.5) * 128.0 / 255.0);
                check_true(fabs(pixel[0] - expected) <= 1.0);
                check_equal(pixel[1], (uint8_t)0u); check_equal(pixel[2], (uint8_t)0u);
                cell.flags = 0u;
            }
        }
    }

    it("rejects invalid color formats lengths pixels and color records on R8") {
        const uint8_t invalid[] = {129u, 0u, 0u, 128u};
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)}; cleartty_cell_text cell = {0};
        config.native_window = window; config.rows = config.cols = 2u;
        config.cell_width = config.cell_height = 16u;
        config.atlas_width = config.atlas_height = 1u;
        config.atlas_pixels = invalid; config.atlas_length = sizeof(invalid);
        config.atlas_format = CLEARTTY_ATLAS_RGBA8;
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_INVALID_DATA); check_null(candidate);
        config.atlas_length = 3u;
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_INVALID_ARGUMENT); check_null(candidate);
        config.atlas_format = (cleartty_atlas_format)2;
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_INVALID_ARGUMENT); check_null(candidate);
        cell.glyph_w = cell.glyph_h = 1u; cell.flags = CLEARTTY_CELL_COLOR_GLYPH;
        check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_INVALID_DATA);
    }

    it("recreates a core context without resetting the window pixel format") {
        cleartty_pass pass;
        backend.thread_exit(renderer);
        entered = false;
        check_true(wglGetCurrentContext() == NULL);
        check_equal(backend.thread_enter(renderer), CLEARTTY_OK);
        entered = wglGetCurrentContext() != NULL;
        check_true(entered);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x112233ff), 0u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_last_status(renderer), CLEARTTY_OK);
    }

    it("meets requested color-pair contrast against light, dark, colored and composed backgrounds") {
        const struct { uint32_t foreground, background, clear; float ratio; } cases[] = {
            {UINT32_C(0x202020ff), UINT32_C(0x000000ff), UINT32_C(0x000000ff), 4.5f},
            {UINT32_C(0xd0d0d0ff), UINT32_C(0xffffffff), UINT32_C(0x000000ff), 7.0f},
            {UINT32_C(0x605020ff), UINT32_C(0x806030ff), UINT32_C(0x000000ff), 4.5f},
            {UINT32_C(0x10101080), UINT32_C(0x000000ff), UINT32_C(0x000000ff), 4.5f},
            {UINT32_C(0xd0d0d080), UINT32_C(0xffffffff), UINT32_C(0x000000ff), 1.5f},
            {UINT32_C(0x303030ff), 0u, UINT32_C(0x202020ff), 4.5f},
            {UINT32_C(0x404040ff), UINT32_C(0x80808080), UINT32_C(0x202020ff), 4.5f},
            {UINT32_C(0x808080ff), UINT32_C(0x000000ff), UINT32_C(0x000000ff), 21.0f},
            {UINT32_C(0x808080ff), UINT32_C(0xffffffff), UINT32_C(0x000000ff), 21.0f}
        };
        size_t index;
        HGLRC context = wglGetCurrentContext();
        for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index) {
            cleartty_cell_text cell = {0};
            uint32_t backgrounds[4] = {0};
            uint32_t rgba = cases[index].foreground;
            uint8_t pixel[4], background[4];
            cleartty_pass pass;
            info("case %zu ratio %.2f", index, (double)cases[index].ratio);
            check_equal(make_raw_renderer(window, cases[index].ratio, &candidate), CLEARTTY_OK);
            check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
            check_true(wglGetCurrentContext() == context);
            cell.glyph_w = cell.glyph_h = 1u;
            cell.color[0] = (uint8_t)(rgba >> 24u);
            cell.color[1] = (uint8_t)(rgba >> 16u);
            cell.color[2] = (uint8_t)(rgba >> 8u);
            cell.color[3] = (uint8_t)rgba;
            backgrounds[0] = cases[index].background;
            check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_upload_backgrounds(renderer, backgrounds, 4u), CLEARTTY_OK);
            check_equal(cleartty_frame_build(&pass, cases[index].clear, 1u), CLEARTTY_OK);
            check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 63u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_read_pixels(renderer, 4u, 63u, 1u, 1u, background, sizeof(background)), CLEARTTY_OK);
            /* An 8-bit sRGB attachment quantizes the mathematically exact ratio. */
            check_greater_equal(pixel_contrast(pixel, background), (double)cases[index].ratio - 0.05);
        }
    }

    it("uses the strongest attainable endpoint when neither polarity reaches the ratio") {
        cleartty_cell_text cell = {0};
        const uint32_t backgrounds[4] = {UINT32_C(0x808080ff), 0u, 0u, 0u};
        uint8_t pixel[4];
        cleartty_pass pass;
        check_equal(make_raw_renderer(window, 21.0f, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        cell.glyph_w = cell.glyph_h = 1u;
        cell.color[0] = cell.color[1] = cell.color[2] = 128u;
        cell.color[3] = 255u;
        check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_upload_backgrounds(renderer, backgrounds, 4u), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 1u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 63u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)0u);
        check_equal(pixel[1], (uint8_t)0u);
        check_equal(pixel[2], (uint8_t)0u);
        /* With half authored opacity, white yields more contrast on mid-gray.
         * Zero opacity must keep the background and avoid division by zero. */
        cell.color[3] = 128u;
        check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 63u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_true(pixel[0] >= 204u && pixel[0] <= 206u);
        cell.color[3] = 0u;
        check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 63u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)128u);
    }

    it("preserves exempt colors, existing high contrast and antialiasing coverage") {
        cleartty_cell_text cells[3] = {0};
        const uint32_t backgrounds[4] = {0};
        uint8_t pixel[4];
        cleartty_pass pass;
        check_equal(make_raw_renderer(window, 4.5f, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        cells[0].glyph_w = cells[0].glyph_h = 1u;
        cells[0].color[0] = cells[0].color[1] = cells[0].color[2] = 32u;
        cells[0].color[3] = 255u;
        cells[0].flags = CLEARTTY_CELL_NO_MIN_CONTRAST | CLEARTTY_CELL_SCALED;
        cells[0].padding[0] = cells[0].padding[1] = 1u;
        cells[1] = cells[0];
        cells[1].grid_x = 1u;
        cells[1].flags = 0u;
        cells[1].glyph_x = 1u; /* R8 coverage 128, not full foreground color. */
        cells[2] = cells[0];
        cells[2].grid_y = 1u;
        cells[2].flags = 0u;
        cells[2].color[0] = cells[2].color[1] = cells[2].color[2] = 255u;
        check_equal(backend.upload_cells(renderer, cells, 3u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_upload_backgrounds(renderer, backgrounds, 4u), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 3u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 63u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)32u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 16u, 63u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_true(pixel[0] >= 82u && pixel[0] <= 85u); /* linear .175 * 128/255 -> sRGB ~83.6 */
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 47u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)255u);
    }

    it("corrects edge weight in encoded luminance while retaining opacity and coverage endpoints") {
        const struct { uint32_t foreground, background, clear; float ratio; uint8_t flags; } cases[] = {
            {UINT32_C(0xffffffff), UINT32_C(0x000000ff), UINT32_C(0x000000ff), 1.0f, 0u},
            {UINT32_C(0x000000ff), UINT32_C(0xffffffff), UINT32_C(0x000000ff), 1.0f, 0u},
            {UINT32_C(0x808080ff), UINT32_C(0x808080ff), UINT32_C(0x000000ff), 1.0f, 0u},
            {UINT32_C(0xff0000ff), UINT32_C(0x0000ffff), UINT32_C(0x000000ff), 1.0f, 0u},
            {UINT32_C(0xffffff80), UINT32_C(0x000000ff), UINT32_C(0x000000ff), 1.0f, 0u},
            {UINT32_C(0xffffff00), UINT32_C(0x808080ff), UINT32_C(0x000000ff), 1.0f, 0u},
            {UINT32_C(0xffffffff), UINT32_C(0x20608080), UINT32_C(0x302010ff), 1.0f, 0u},
            {UINT32_C(0x202020ff), UINT32_C(0x000000ff), UINT32_C(0x000000ff), 4.5f, 0u},
            {UINT32_C(0x202020ff), UINT32_C(0x000000ff), UINT32_C(0x000000ff), 7.0f, CLEARTTY_CELL_NO_MIN_CONTRAST}
        };
        size_t index;
        for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index) {
            cleartty_cell_text cells[3] = {0};
            uint32_t backgrounds[4];
            uint32_t rgba = cases[index].foreground;
            uint8_t half[4], full[4], background[4], empty[4];
            double expected;
            cleartty_pass pass;
            size_t cell_index;
            info("weight correction case %zu", index);
            check_equal(make_raw_renderer_options(window, cases[index].ratio, true, &candidate), CLEARTTY_OK);
            check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
            cells[0].glyph_w = cells[0].glyph_h = 1u;
            cells[0].glyph_x = 1u; /* Half R8 coverage. */
            cells[0].color[0] = (uint8_t)(rgba >> 24u);
            cells[0].color[1] = (uint8_t)(rgba >> 16u);
            cells[0].color[2] = (uint8_t)(rgba >> 8u);
            cells[0].color[3] = (uint8_t)rgba;
            cells[0].flags = cases[index].flags;
            cells[1] = cells[0]; cells[1].glyph_x = 0u; cells[1].grid_x = 1u;
            cells[2] = cells[0]; cells[2].glyph_x = 0u; cells[2].glyph_y = 1u; cells[2].grid_y = 1u;
            for (cell_index = 0u; cell_index < 4u; ++cell_index) backgrounds[cell_index] = cases[index].background;
            check_equal(backend.upload_cells(renderer, cells, 3u), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_upload_backgrounds(renderer, backgrounds, 4u), CLEARTTY_OK);
            check_equal(cleartty_frame_build(&pass, cases[index].clear, 3u), CLEARTTY_OK);
            check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 63u, 1u, 1u, half, sizeof(half)), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_read_pixels(renderer, 16u, 63u, 1u, 1u, full, sizeof(full)), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_read_pixels(renderer, 4u, 63u, 1u, 1u, background, sizeof(background)), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 47u, 1u, 1u, empty, sizeof(empty)), CLEARTTY_OK);
            /* Validate the desired output luminance from actual endpoints,
             * independently of the shader's coverage-solving expression. */
            expected = decode_luminance((encode_luminance(pixel_luminance(full)) * 128.0 +
                encode_luminance(pixel_luminance(background)) * 127.0) / 255.0);
            check_within(pixel_luminance(half), expected, 0.006);
            check_equal(empty, background, sizeof(empty));
            if (index == 0u) {
                check_equal(full[0], (uint8_t)255u);
                check_true(half[0] >= 127u && half[0] <= 129u);
            } else if (index == 1u) {
                check_equal(full[0], (uint8_t)0u);
                check_true(half[0] >= 126u && half[0] <= 128u);
            } else if (index == 2u || index == 5u) {
                check_equal(half, background, sizeof(half));
            } else if (index == 4u) {
                check_true(full[0] >= 187u && full[0] <= 189u);
                check_true(half[0] >= 93u && half[0] <= 95u);
            } else if (index == 7u) {
                check_greater_equal(pixel_contrast(full, background), 4.45);
            } else if (index == 8u) {
                check_equal(full[0], (uint8_t)32u);
            }
        }
    }

    it("can disable weight correction through a resource update without changing the context") {
        const uint32_t backgrounds[4] = {0};
        cleartty_cell_text cell = {0};
        cleartty_pass pass;
        uint8_t pixel[4];
        unsigned stage;
        HGLRC context = wglGetCurrentContext();
        cell.glyph_x = cell.glyph_w = cell.glyph_h = 1u;
        memset(cell.color, 255, sizeof(cell.color));
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 1u), CLEARTTY_OK);
        for (stage = 0u; stage < 2u; ++stage) {
            check_equal(make_raw_renderer_options(window, 1.0f, stage == 0u, &candidate), CLEARTTY_OK);
            check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
            check_true(wglGetCurrentContext() == context);
            check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_upload_backgrounds(renderer, backgrounds, 4u), CLEARTTY_OK);
            check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 63u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
            if (stage == 0u) check_true(pixel[0] >= 127u && pixel[0] <= 129u);
            else check_true(pixel[0] >= 187u && pixel[0] <= 189u);
        }
    }

    it("retains color policies after candidate destruction, resize and repeated draws") {
        cleartty_cell_text cells[2] = {0};
        const uint32_t backgrounds[6] = {0};
        uint8_t pixel[4], black[4] = {0};
        cleartty_pass pass;
        check_equal(make_raw_renderer_options(window, 7.0f, true, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        check_equal(backend.resize(renderer, 3u, 2u), CLEARTTY_OK);
        cells[0].glyph_w = cells[0].glyph_h = 1u;
        cells[0].grid_x = 2u;
        cells[0].color[3] = 255u;
        cells[1] = cells[0]; cells[1].glyph_x = 1u; cells[1].grid_x = 1u;
        check_equal(backend.upload_cells(renderer, cells, 2u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_upload_backgrounds(renderer, backgrounds, 6u), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 2u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 32u, 63u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_greater_equal(pixel_contrast(pixel, black), 6.95);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 16u, 63u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_true(pixel[0] >= 74u && pixel[0] <= 76u);
    }

    it("rejects invalid contrast including NaN and infinity before creating a candidate") {
        const float values[] = {-1.0f, 0.5f, 21.01f, NAN, INFINITY};
        size_t index;
        for (index = 0u; index < sizeof(values) / sizeof(values[0]); ++index) {
            check_equal(make_raw_renderer(window, values[index], &candidate), CLEARTTY_INVALID_ARGUMENT);
            check_null(candidate);
        }
    }

    it("rejects atlas bounds, excess cells, and undersized readback buffers") {
        cleartty_cell_text cells[5] = {0};
        uint8_t pixel[4];
        cells[0].glyph_x = 2u;
        cells[0].glyph_w = 1u;
        check_equal(backend.upload_cells(renderer, cells, 1u), CLEARTTY_INVALID_DATA);
        check_equal(backend.upload_cells(renderer, cells, 5u), CLEARTTY_CAPACITY_EXCEEDED);
        check_true(backend.frame.begin_frame(renderer));
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 0u, 1u, 1u,
                                                pixel, 3u), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_gl_renderer_last_status(renderer), CLEARTTY_OK);
    }

    it("presents idle frames on the GL owner and can disable them by prepared update") {
        const uint8_t atlas = 255u;
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)};
        cleartty_render_thread_backend next;
        cleartty_render_thread_stats stats;
        uint64_t frame;
        ULONGLONG deadline;
        cleartty_status idle_status;
        backend.thread_exit(renderer); entered = false;
        check_equal(cleartty_gl_renderer_destroy(renderer), CLEARTTY_OK); renderer = NULL;
        config.native_window = window;
        config.rows = config.cols = 2u;
        config.cell_width = config.cell_height = 16u;
        config.atlas_width = config.atlas_height = 1u;
        config.atlas_pixels = &atlas;
        config.atlas_length = 1u;
        config.continuous_frames = true;
        check_equal(cleartty_gl_renderer_create(&config, &renderer), CLEARTTY_OK);
        backend = cleartty_gl_renderer_backend(renderer);
        check_equal(backend.idle_frame_interval_ms, UINT32_C(16));
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 2u, 2u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --empty"), &termio), CLEARTTY_OK);
        check_equal(cleartty_render_thread_create(cleartty_heap_allocator(), termio, &backend, UINT32_C(0x000000ff), &render_thread), CLEARTTY_OK);
        check_true(wglGetCurrentContext() == NULL);
        check_equal(cleartty_render_thread_wait_presented(render_thread, 3u, 5000u), CLEARTTY_OK);
        config.continuous_frames = false;
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
        next = cleartty_gl_renderer_backend(candidate);
        check_equal(next.idle_frame_interval_ms, UINT32_C(0));
        check_equal(cleartty_render_thread_update(render_thread, 2u, 2u, &next, &frame), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_render_thread_wait_presented(render_thread, frame, 5000u), CLEARTTY_OK);
        deadline = GetTickCount64() + 5000u;
        do {
            check_equal(cleartty_render_thread_get_stats(render_thread, &stats), CLEARTTY_OK);
            idle_status = cleartty_render_thread_wait_presented(render_thread, stats.frames_presented, 60u);
            if (idle_status == CLEARTTY_TIMEOUT) break;
            check_equal(idle_status, CLEARTTY_OK); /* Real asynchronous ConPTY resize damage. */
        } while (GetTickCount64() < deadline);
        check_equal(idle_status, CLEARTTY_TIMEOUT);
        check_equal(cleartty_render_thread_stop(render_thread), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_last_status(renderer), CLEARTTY_OK);
    }

    it("creates and releases the WGL context on the dedicated render worker") {
        backend.thread_exit(renderer);
        entered = false;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 2u, 2u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --empty"), &termio),
            CLEARTTY_OK);
        check_equal(cleartty_render_thread_create(cleartty_heap_allocator(), termio, &backend,
            UINT32_C(0x123456ff), &render_thread), CLEARTTY_OK);
        check_true(wglGetCurrentContext() == NULL);
        check_equal(cleartty_render_thread_wait_presented(render_thread, 0u, 5000u),
                    CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(renderer), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_render_thread_stop(render_thread), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_last_status(renderer), CLEARTTY_OK);
    }

    it("resizes its sRGB target to the current window client extent") {
        uint8_t pixel[4] = {0};
        cleartty_pass pass;
        check_true(SetWindowPos(window, NULL, 0, 0, 96, 48,
                                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x224466ff), 0u), CLEARTTY_OK);
        check_true(backend.frame.begin_frame(renderer));
        backend.frame.submit(renderer, &pass);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 95u, 47u, 1u, 1u,
            pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)0x22u);
        check_equal(pixel[1], (uint8_t)0x44u);
        check_equal(pixel[2], (uint8_t)0x66u);
        backend.frame.present(renderer);
        check_equal(cleartty_gl_renderer_last_status(renderer), CLEARTTY_OK);
    }

    it("grows the grid while retaining context, programs, atlas and buffer objects") {
        const uint32_t backgrounds[] = {0u, 0u, UINT32_C(0x0000ffff), 0u, 0u, 0u};
        HGLRC context = wglGetCurrentContext();
        GLint old_cells, old_backgrounds, old_program, old_atlas, value;
        cleartty_cell_text cell = {0};
        cleartty_pass pass;
        uint8_t pixel[4];
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 0u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, 0u, &old_cells);
        glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, 1u, &old_backgrounds);
        glGetIntegerv(GL_CURRENT_PROGRAM, &old_program);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &old_atlas);
        check_true(old_cells != 0 && old_backgrounds != 0 && old_program != 0 && old_atlas != 0);
        check_equal(backend.resize(renderer, 3u, 2u), CLEARTTY_OK);
        check_true(wglGetCurrentContext() == context);
        glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, 0u, &value);
        check_equal(value, old_cells);
        glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, 1u, &value);
        check_equal(value, old_backgrounds);
        glGetIntegerv(GL_CURRENT_PROGRAM, &value);
        check_equal(value, old_program);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &value);
        check_equal(value, old_atlas);
        cell.glyph_w = cell.glyph_h = 1u;
        cell.grid_x = 2u;
        cell.bearing_x = 2;
        cell.bearing_y = 3;
        cell.color[0] = cell.color[3] = 255u;
        check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_upload_backgrounds(renderer, backgrounds, 6u), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 1u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_last_status(renderer), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 40u, 62u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)0u);
        check_equal(pixel[2], (uint8_t)255u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 34u, 60u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)255u);
        check_equal(pixel[2], (uint8_t)0u);
    }

    it("rejects invalid grid sizes without damage and enforces the new shrunken capacity") {
        const uint32_t old_backgrounds[4] = {0};
        const uint32_t background = UINT32_C(0x00ff00ff);
        cleartty_cell_text cells[2] = {0};
        cleartty_pass pass;
        uint8_t pixel[4];
        HGLRC context = wglGetCurrentContext();
        check_equal(backend.resize(renderer, 0u, 2u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(backend.resize(renderer, 4097u, 2u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(backend.resize(renderer, 4096u, 4096u), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_gl_renderer_upload_backgrounds(renderer, old_backgrounds, 4u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_last_status(renderer), CLEARTTY_OK);
        check_equal(backend.resize(renderer, 1u, 1u), CLEARTTY_OK);
        check_true(wglGetCurrentContext() == context);
        check_equal(backend.upload_cells(renderer, cells, 2u), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_gl_renderer_upload_backgrounds(renderer, old_backgrounds, 4u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_gl_renderer_upload_backgrounds(renderer, &background, 1u), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 0u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 1u, 62u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[1], (uint8_t)255u);
        check_equal(cleartty_gl_renderer_last_status(renderer), CLEARTTY_OK);
    }

    it("subsequent draws retain the resized grid dimensions") {
        const uint32_t backgrounds[] = {0u, 0u, UINT32_C(0xff0000ff)};
        uint8_t pixel[4];
        cleartty_pass pass;
        check_equal(backend.resize(renderer, 3u, 1u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_upload_backgrounds(renderer, backgrounds, 3u), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 0u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 40u, 62u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)255u);
        check_equal(pixel[1], (uint8_t)0u);
        check_equal(cleartty_gl_renderer_last_status(renderer), CLEARTTY_OK);
    }

    it("adopts atlas and metric changes on the retained context after candidate destruction") {
        static const uint8_t atlas[] = {128u};
        const uint32_t backgrounds[3] = {0};
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)};
        HGLRC context = wglGetCurrentContext();
        GLint program, texture, value;
        uint8_t pixel[4];
        cleartty_cell_text cell = {0};
        cleartty_pass pass;
        unsigned attempt;
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 0u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        glGetIntegerv(GL_CURRENT_PROGRAM, &program);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
        config.native_window = window;
        config.cols = 3u; config.rows = 1u;
        config.cell_width = config.cell_height = 8u;
        config.atlas_width = config.atlas_height = 1u;
        config.atlas_pixels = atlas; config.atlas_length = sizeof(atlas);
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, renderer, 2u, 2u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_gl_renderer_last_status(renderer), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 3u, 1u), CLEARTTY_OK);
        check_true(wglGetCurrentContext() == context);
        glGetIntegerv(GL_CURRENT_PROGRAM, &value);
        check_equal(value, program);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &value);
        check_equal(value, texture);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        cell.glyph_w = cell.glyph_h = 1u;
        cell.grid_x = 2u; cell.bearing_x = 1; cell.bearing_y = 2;
        cell.color[0] = cell.color[3] = 255u;
        for (attempt = 0u; attempt < 2u; ++attempt) {
            check_equal(backend.upload_cells(renderer, &cell, 1u), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_upload_backgrounds(renderer, backgrounds, 3u), CLEARTTY_OK);
            check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 1u), CLEARTTY_OK);
            check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_read_pixels(renderer, 17u, 61u, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
            check_true(pixel[0] >= 187u && pixel[0] <= 189u);
            check_equal(cleartty_gl_renderer_last_status(renderer), CLEARTTY_OK);
        }
    }

    it("font replacement updates shaping and metrics after the old font is destroyed") {
        static const char text[] = "\x1b[?25l\x1b[41m \x1b[44mA";
        cleartty_font_options options = {18u, 2048u, 2048u, 80u, true};
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)};
        cleartty_cell_text cells[2];
        cleartty_font_metrics metrics;
        uint8_t pixel[4];
        cleartty_pass pass;
        size_t count, copied;
        uint32_t old_height;
        HGLRC context = wglGetCurrentContext();
        check_equal(test_read_font(&source), 0);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(source.base, source.len), &options, &font), CLEARTTY_OK);
        config.native_window = window; config.cols = config.rows = 2u; config.font = font;
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        backend = cleartty_gl_renderer_backend(renderer);
        check_not_null(backend.build_row);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)text, sizeof(text) - 1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(backend.build_row(renderer, &state, 0u, cells, 2u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)1u);
        old_height = cells[0].glyph_h;
        options.pixel_height = 24u;
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(source.base, source.len), &options, &next_font), CLEARTTY_OK);
        config.font = next_font;
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        cleartty_font_destroy(font); font = NULL;
        check_true(wglGetCurrentContext() == context);
        check_equal(backend.build_row(renderer, &state, 0u, cells, 2u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)1u);
        check_true(cells[0].glyph_h > old_height);
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(backend.upload_cells(renderer, cells, count), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), (uint32_t)count), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        metrics = test_font_metrics(next_font);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, metrics.cell_width - 1u,
            64u - metrics.cell_height, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)205u);
        check_equal(pixel[1], (uint8_t)49u);
        check_equal(pixel[2], (uint8_t)49u);
        check_equal(cleartty_gl_renderer_last_status(renderer), CLEARTTY_OK);
    }

    for (unsigned coverage_chain = 0u; coverage_chain < 2u; ++coverage_chain) {
    it("replaces the Chinese primary atlas while retaining the active context chain=%u",coverage_chain) {
        static const char text[] = "\x1b[?25l\xe4\xb8\xad";
        cleartty_font_options options = {18u, 4096u, 4096u, 80u, true};
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)};
        cleartty_cell_text cells[2];
        cleartty_pass pass;
        GLint primary_texture, updated_texture;
        uint8_t pixels[64u * 64u * 4u];
        size_t count, copied, lit = 0u, index;
        HGLRC context = wglGetCurrentContext();
        check_equal(test_read_font(&source), 0);
        check_equal(test_read_cjk_font(&cjk_source), 0);
        if (coverage_chain == 0u) {
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(cjk_source.base, cjk_source.len), &options, &font), CLEARTTY_OK);
        } else {
            check_equal(fs_read_file(CLEARTTY_NERD_FONT_PATH,&symbols_source),0);
            const cleartty_font_source faces[] = {{vstr_from_buf(symbols_source.base,symbols_source.len),0u},
                {vstr_from_buf(cjk_source.base,cjk_source.len),0u}};
            const cleartty_font_axes axes = {0}; options.pixel_height = 16u;
            check_equal(cleartty_font_create_chain(cleartty_heap_allocator(),faces,2u,&options,1.f,&axes,0u,&font),CLEARTTY_OK);
        }
        config.native_window = window; config.rows = config.cols = 2u; config.font = font;
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        backend = cleartty_gl_renderer_backend(renderer);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &primary_texture);
        check_true(primary_texture != 0);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)text, sizeof(text) - 1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(backend.build_row(renderer, &state, 0u, cells, 2u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)1u);
        check_equal(cells[0].atlas, (uint8_t)coverage_chain);
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(backend.upload_cells(renderer, cells, count), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), (uint32_t)count), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 0u, 64u, 64u,
            pixels, sizeof(pixels)), CLEARTTY_OK);
        for (index = 0u; index < sizeof(pixels); index += 4u)
            if (pixels[index] != 0u) ++lit;
        check_true(lit > 20u);
        options.atlas_width = options.atlas_height = 2048u;
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(source.base, source.len), &options, &next_font), CLEARTTY_OK);
        config.font = next_font;
        check_equal(cleartty_gl_renderer_create(&config, &candidate), CLEARTTY_OK);
        check_equal(backend.update(renderer, candidate, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate), CLEARTTY_OK); candidate = NULL;
        cleartty_font_destroy(font); font = NULL;
        check_true(wglGetCurrentContext() == context);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &updated_texture);
        check_equal(updated_texture, primary_texture);
        check_equal(backend.build_row(renderer, &state, 0u, cells, 2u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)0u);
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(backend.upload_cells(renderer, cells, count), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), 0u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 0u, 64u, 64u,
            pixels, sizeof(pixels)), CLEARTTY_OK);
        for (index = 0u; index < sizeof(pixels); index += 4u) {
            check_equal(pixels[index], (uint8_t)0u);
            check_equal(pixels[index+1u], (uint8_t)0u);
            check_equal(pixels[index+2u], (uint8_t)0u);
        }
        check_equal(cleartty_gl_renderer_last_status(renderer), CLEARTTY_OK);
    }
    }

    for (unsigned color_slot = 1u; color_slot <= 7u; color_slot += 6u) {
    it("replaces the Chinese primary atlas with independent gray and color chain textures slot=%u",color_slot) {
        hb_blob_t *bdf = test_bdf_font(TEST_BDF_REGULAR); check_not_null(bdf);
        unsigned length; const char *bytes = hb_blob_get_data(bdf,&length);
        raster_xml = tstr_new_len(bytes,length); hb_blob_destroy(bdf); check_not_null(raster_xml);
        char *ascii = strstr(raster_xml,"ENCODING 65"); check_not_null(ascii); ascii[10] = '6';
        char *default_char = strstr(raster_xml,"DEFAULT_CHAR 65"); check_not_null(default_char); memcpy(default_char+13u,"77",2u);
        layer_font_blob = test_colr_font(TEST_COLR_DYNAMIC_BLEND_FIRST); check_not_null(layer_font_blob);
        bytes = hb_blob_get_data(layer_font_blob,&length);
        cleartty_font_source faces[CLEARTTY_FONT_CHAIN_MAX];
        for (unsigned i = 0u; i < color_slot; ++i) faces[i] = (cleartty_font_source){tstr_to_v(raster_xml),0u};
        faces[color_slot] = (cleartty_font_source){vstr_from_buf(bytes,length),0u};
        const cleartty_font_options options = {16u,128u,128u,2u,true}; const cleartty_font_axes axes = {0};
        check_equal(cleartty_font_create_chain(cleartty_heap_allocator(),faces,color_slot+1u,&options,1.f,&axes,0u,&font),CLEARTTY_OK);
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .native_window=window,.rows=2u,.cols=2u,.font=font,
            .cursor_color=UINT32_C(0xffffffff),.cursor_text_color=UINT32_C(0x000000ff)};
        check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK);
        check_equal(backend.update(renderer,candidate,2u,2u),CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
        backend = cleartty_gl_renderer_backend(renderer);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(),&terminal,2u,2u),CLEARTTY_OK);
        const char text[] = "\x1b[?25lMA";
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,sizeof(text)-1u),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&state,2u,2u),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[2];
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(backend.build_row(renderer,&state,0u,cells,2u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u);
        check_equal(cells[0].atlas,(uint8_t)0u); check_equal(cells[1].atlas,(uint8_t)color_slot);
        check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK); check_equal(backend.upload_cells(renderer,cells,count),CLEARTTY_OK);
        cleartty_pass pass; check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),(uint32_t)count),CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
        uint8_t pixels[64u*64u*4u];
        check_equal(cleartty_gl_renderer_read_pixels(renderer,0u,0u,64u,64u,pixels,sizeof(pixels)),CLEARTTY_OK);
        size_t gray = 0u, colored = 0u;
        for (size_t y = 0u; y < 64u; ++y) for (size_t x = 0u; x < 16u; ++x) {
            const uint8_t *p = pixels+(y*64u+x)*4u;
            if (x < 8u && p[0] != 0u && p[0] == p[1] && p[1] == p[2]) ++gray;
            if (x >= 8u && (p[0] != p[1] || p[1] != p[2])) ++colored;
        }
        check_greater(gray,(size_t)5u); check_greater(colored,(size_t)5u);
    }
    }

    it("renders VT text through HarfBuzz and the real FreeType atlas") {
        static const uint8_t text[] = {'A'};
        cleartty_font_options options = {18u, 2048u, 2048u, 80u, true};
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)};
        cleartty_cell_text cells[2];
        uint8_t pixels[64u * 64u * 4u];
        size_t count = 0u, copied = 0u, index, lit = 0u;
        cleartty_pass pass;
        backend.thread_exit(renderer);
        entered = false;
        check_equal(cleartty_gl_renderer_destroy(renderer), CLEARTTY_OK);
        renderer = NULL;
        check_equal(test_read_font(&source), 0);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(source.base, source.len),
                                     &options, &font), CLEARTTY_OK);
        fs_buf_free(&source);
        config.native_window = window;
        config.rows = 2u;
        config.cols = 2u;
        config.font = font;
        check_equal(cleartty_gl_renderer_create(&config, &renderer), CLEARTTY_OK);
        backend = cleartty_gl_renderer_backend(renderer);
        check_equal(backend.thread_enter(renderer), CLEARTTY_OK);
        entered = true;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_terminal_feed(&terminal, text, sizeof(text)), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(backend.build_row(renderer, &state, 0u, cells, 2u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)1u);
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(backend.upload_cells(renderer, cells, count), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), (uint32_t)count), CLEARTTY_OK);
        check_true(backend.frame.begin_frame(renderer));
        backend.frame.submit(renderer, &pass);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 0u, 64u, 64u,
                                                pixels, sizeof(pixels)), CLEARTTY_OK);
        for (index = 0u; index < sizeof(pixels); index += 4u)
            if (pixels[index] != 0u) ++lit;
        check_true(lit > 10u && lit < 500u);
        check_equal(backend.frame_status(renderer), CLEARTTY_OK);
    }

    it("renders parsed indexed and RGB colors through the sRGB target and inverse projection") {
        static const uint8_t text[] =
            "\x1b[?25l\x1b[38;2;18;52;86;48:5:214mA"
            "\x1b[38:2::0:255:0;48;2;11;22;33mB\x1b[7mC";
        cleartty_font_options options = {18u, 2048u, 2048u, 80u, true};
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)};
        cleartty_cell_text cells[4];
        cleartty_font_metrics metrics;
        cleartty_pass pass;
        uint8_t pixel[4];
        uint8_t glyph_pixels[64u * 64u * 4u];
        size_t copied, count, total = 0u, index, exact_foreground = 0u;
        uint32_t row;
        backend.thread_exit(renderer);
        entered = false;
        check_equal(cleartty_gl_renderer_destroy(renderer), CLEARTTY_OK);
        renderer = NULL;
        check_equal(test_read_font(&source), 0);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(source.base, source.len), &options, &font), CLEARTTY_OK);
        fs_buf_free(&source);
        metrics = test_font_metrics(font);
        config.native_window = window;
        config.rows = config.cols = 2u;
        config.font = font;
        check_equal(cleartty_gl_renderer_create(&config, &renderer), CLEARTTY_OK);
        backend = cleartty_gl_renderer_backend(renderer);
        check_equal(backend.thread_enter(renderer), CLEARTTY_OK);
        entered = true;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_terminal_feed(&terminal, text, sizeof(text) - 1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 2u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        for (row = 0u; row < 2u; ++row) {
            check_equal(backend.build_row(renderer, &state, row, cells + total, 4u - total, &count), CLEARTTY_OK);
            total += count;
        }
        check_equal(total, (size_t)3u);
        check_equal(cells[0].color[0], (uint8_t)18u);
        check_equal(cells[0].color[1], (uint8_t)52u);
        check_equal(cells[0].color[2], (uint8_t)86u);
        check_equal(cells[2].color[0], (uint8_t)11u);
        check_equal(cells[2].color[1], (uint8_t)22u);
        check_equal(cells[2].color[2], (uint8_t)33u);
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(backend.upload_cells(renderer, cells, total), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), (uint32_t)total), CLEARTTY_OK);
        check_true(backend.frame.begin_frame(renderer));
        backend.frame.submit(renderer, &pass);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, metrics.cell_width - 1u,
            64u - metrics.cell_height, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)255u);
        check_equal(pixel[1], (uint8_t)175u);
        check_equal(pixel[2], (uint8_t)0u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 2u * metrics.cell_width - 1u,
            64u - metrics.cell_height, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)11u);
        check_equal(pixel[1], (uint8_t)22u);
        check_equal(pixel[2], (uint8_t)33u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, metrics.cell_width - 1u,
            64u - 2u * metrics.cell_height, 1u, 1u, pixel, sizeof(pixel)), CLEARTTY_OK);
        check_equal(pixel[0], (uint8_t)0u);
        check_equal(pixel[1], (uint8_t)255u);
        check_equal(pixel[2], (uint8_t)0u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 64u - metrics.cell_height,
            metrics.cell_width, metrics.cell_height, glyph_pixels, sizeof(glyph_pixels)), CLEARTTY_OK);
        for (index = 0u; index < (size_t)metrics.cell_width * metrics.cell_height * 4u; index += 4u)
            if (glyph_pixels[index] == 18u && glyph_pixels[index + 1u] == 52u &&
                glyph_pixels[index + 2u] == 86u) ++exact_foreground;
        check_true(exact_foreground > 0u);
        backend.frame.present(renderer);
        check_equal(backend.frame_status(renderer), CLEARTTY_OK);
    }

    it("renders a DEC border identically to its literal Unicode glyphs") {
        static const char *const inputs[] = {
            "\x1b[?25l\x1b(0lqqk\x1b(B",
            "\x1b[?25l\xe2\x94\x8c\xe2\x94\x80\xe2\x94\x80\xe2\x94\x90"
        };
        cleartty_font_options options = {18u, 2048u, 2048u, 80u, true};
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)};
        cleartty_cell_text cells[4];
        uint8_t pixels[2][64u * 64u * 4u];
        size_t count, copied, index, lit = 0u;
        unsigned variant;
        cleartty_pass pass;
        backend.thread_exit(renderer);
        entered = false;
        check_equal(cleartty_gl_renderer_destroy(renderer), CLEARTTY_OK);
        renderer = NULL;
        check_equal(test_read_font(&source), 0);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(source.base, source.len), &options, &font), CLEARTTY_OK);
        fs_buf_free(&source);
        config.native_window = window;
        config.rows = 2u;
        config.cols = 4u;
        config.font = font;
        check_equal(cleartty_gl_renderer_create(&config, &renderer), CLEARTTY_OK);
        backend = cleartty_gl_renderer_backend(renderer);
        check_equal(backend.thread_enter(renderer), CLEARTTY_OK);
        entered = true;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 4u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 4u), CLEARTTY_OK);
        for (variant = 0u; variant < 2u; ++variant) {
            cleartty_screen_reset(&terminal.screen);
            check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)inputs[variant], strlen(inputs[variant])), CLEARTTY_OK);
            check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
            check_equal(backend.build_row(renderer, &state, 0u, cells, 4u, &count), CLEARTTY_OK);
            check_equal(count, (size_t)4u);
            check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
            check_equal(backend.upload_cells(renderer, cells, count), CLEARTTY_OK);
            check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), (uint32_t)count), CLEARTTY_OK);
            check_true(backend.frame.begin_frame(renderer));
            backend.frame.submit(renderer, &pass);
            check_equal(cleartty_gl_renderer_read_pixels(renderer, 0u, 0u, 64u, 64u,
                pixels[variant], sizeof(pixels[variant])), CLEARTTY_OK);
        }
        check_equal(memcmp(pixels[0], pixels[1], sizeof(pixels[0])), 0);
        for (index = 0u; index < sizeof(pixels[0]); index += 4u)
            if (pixels[0][index] > 0u) ++lit;
        check_true(lit > 10u);
        check_equal(backend.frame_status(renderer), CLEARTTY_OK);
    }

    

    it("presents mixed Chinese and bundled-font text to the window front buffer") {
        static const uint8_t text[] = "A\xe4\xb8\xad" "B";
        cleartty_font_options options = {18u, 4096u, 4096u, 80u, true};
        cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)};
        cleartty_cell_text cells[8];
        uint8_t pixels[128u * 64u * 4u];
        size_t count = 0u, copied = 0u, index, lit = 0u;
        cleartty_font_metrics metrics;
        cleartty_pass pass;
        backend.thread_exit(renderer);
        entered = false;
        check_equal(cleartty_gl_renderer_destroy(renderer), CLEARTTY_OK);
        renderer = NULL;
        check_equal(fs_read_file(CLEARTTY_NERD_FONT_PATH, &source), 0);
        check_equal(test_read_cjk_font(&cjk_source), 0);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(cjk_source.base, cjk_source.len), &options, &font), CLEARTTY_OK);
        metrics = test_font_metrics(font);
        fs_buf_free(&source);
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 128, 64,
                                 SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        config.native_window = window;
        config.rows = 2u;
        config.cols = 8u;
        config.font = font;
        check_equal(cleartty_gl_renderer_create(&config, &renderer), CLEARTTY_OK);
        backend = cleartty_gl_renderer_backend(renderer);
        check_equal(backend.thread_enter(renderer), CLEARTTY_OK);
        entered = true;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 8u), CLEARTTY_OK);
        check_equal(cleartty_terminal_feed(&terminal, text, sizeof(text) - 1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 8u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(backend.build_row(renderer, &state, 0u, cells, 8u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)3u);
        check_equal(cells[1].atlas, (uint8_t)0u);
        check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
        check_equal(backend.upload_cells(renderer, cells, count), CLEARTTY_OK);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x000000ff), (uint32_t)count), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame, &pass), CLEARTTY_OK);
        check_equal(backend.frame_status(renderer), CLEARTTY_OK);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        glReadBuffer(GL_FRONT);
        glReadPixels(0, 0, 128, 64, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        check_equal(glGetError(), (GLenum)GL_NO_ERROR);
        /* Count only the two cells occupied by the Chinese glyph. Latin
         * characters elsewhere cannot make a broken Chinese glyph test pass. */
        for (index = 0u; index < sizeof(pixels); index += 4u) {
            size_t x = (index / 4u) % 128u;
            if (x >= metrics.cell_width && x < 3u * metrics.cell_width &&
                pixels[index] > 32u) ++lit;
        }
        check_true(lit > 50u && lit < 1000u);
    }
}
