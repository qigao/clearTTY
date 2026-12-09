#include "png_fixture.h"
#include <cleartty/gl_renderer.h>
#include <cleartty/terminal.h>
#include <file/fs.h>
#include <core/fmt.h>
#include <tinytest.h>
#include <GL/gl.h>
#include <stdlib.h>
#include <string.h>

static cleartty_gpu_budget test_gpu_budget;

enum { GPU_ROWS = 10, GPU_COLS = 48, MATRIX_ROWS = 8, MATRIX_COLS = 16,
       MATRIX_WIDTH = 384, MATRIX_HEIGHT = 224, GPU_RGB_TOLERANCE = 1 };

typedef struct gpu_difference {
    size_t pixels, first;
    unsigned channel, maximum;
} gpu_difference;

static gpu_difference gpu_compare(const uint8_t *expected, const uint8_t *actual, size_t pixels) {
    gpu_difference result = {0};
    size_t i;
    for (i = 0u; i < pixels; ++i) {
        unsigned channel;
        bool different = false;
        for (channel = 0u; channel < 4u; ++channel) {
            unsigned a = actual[i * 4u + channel], e = expected[i * 4u + channel];
            unsigned delta = a > e ? a - e : e - a;
            unsigned tolerance = channel == 3u ? 0u : GPU_RGB_TOLERANCE;
            if (delta > result.maximum) result.maximum = delta;
            if (delta <= tolerance) continue;
            if (result.pixels == 0u && !different) {
                result.first = i; result.channel = channel;
            }
            different = true;
        }
        if (different) ++result.pixels;
    }
    return result;
}

static HWND gpu_window(void) {
    WNDCLASSW cls = {0};
    cls.style = CS_OWNDC;
    cls.lpfnWndProc = DefWindowProcW;
    cls.hInstance = GetModuleHandleW(NULL);
    cls.lpszClassName = L"ClearTTY_GPU_Golden";
    if (!RegisterClassW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return NULL;
    return CreateWindowExW(0u, cls.lpszClassName, L"GPU golden fixture", WS_POPUP,
        0, 0, MATRIX_WIDTH, MATRIX_HEIGHT, NULL, NULL, cls.hInstance, NULL);
}

static bool gpu_client_is(HWND window, UINT width, UINT height) {
    RECT client;
    return GetClientRect(window, &client) != 0 && client.left == 0 && client.top == 0 &&
        client.right == (LONG)width && client.bottom == (LONG)height;
}

static void gpu_identity(void) {
    info("GL vendor=%s renderer=%s version=%s", (const char *)glGetString(GL_VENDOR),
        (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));
}

static cleartty_status gpu_capture(cleartty_gl_renderer *renderer, const cleartty_render_thread_backend *backend,
    const cleartty_pass *pass, UINT width, UINT height, uint8_t *raw, uint8_t *top_down) {
    UINT row;
    cleartty_status status;
    if (!backend->frame.begin_frame(renderer)) return CLEARTTY_INVALID_STATE;
    backend->frame.submit(renderer, pass);
    status = backend->frame_status(renderer);
    if (status != CLEARTTY_OK) return status;
    status = cleartty_gl_renderer_read_pixels(renderer, 0u, 0u, width, height, raw,
        (size_t)width * height * 4u);
    if (status != CLEARTTY_OK) return status;
    for (row = 0u; row < height; ++row)
        memcpy(top_down + (size_t)row * width * 4u,
            raw + (size_t)(height - row - 1u) * width * 4u, (size_t)width * 4u);
    return CLEARTTY_OK;
}

static HRESULT gpu_baseline(IWICImagingFactory *factory, const char *name, UINT width,
    UINT height, const uint8_t *actual, uint8_t *expected, gpu_difference *difference) {
    char path[2048];
    int length = fmt(path, sizeof(path), CLEARTTY_GPU_OUTPUT "/{}.png", name);
    HRESULT result;
    if (length <= 0 || (size_t)length >= sizeof(path)) return E_INVALIDARG;
    result = test_png_write(factory, path, width, height, 4u, actual);
    if (FAILED(result)) return result;
    info("Actual=%s", path);
    length = fmt(path, sizeof(path), CLEARTTY_GPU_GOLDEN "/{}.png", name);
    if (length <= 0 || (size_t)length >= sizeof(path)) return E_INVALIDARG;
    result = test_png_read(factory, path, width, height, 4u, expected);
    info("Baseline=%s decode=0x%08lX", path, (unsigned long)result);
    if (FAILED(result)) return result;
    *difference = gpu_compare(expected, actual, (size_t)width * height);
    if (difference->pixels != 0u) {
        size_t byte = difference->first * 4u + difference->channel;
        info("%zu differing pixels, first=(%zu,%zu), channel=%u expected=%u actual=%u max_delta=%u",
            difference->pixels, difference->first % width, difference->first / width,
            difference->channel, expected[byte], actual[byte], difference->maximum);
    }
    return S_OK;
}

static void gpu_matrix(uint8_t atlas[512], uint32_t backgrounds[128], cleartty_cell_text cells[128]) {
    static const uint32_t palette[16] = {
        0x101820ffu,0xcd3131ffu,0x0dbc79ffu,0xe5e510ffu,0x2472c8ffu,0xbc3fbcffu,0x11a8cdffu,0xe5e5e5ffu,
        0x666666ffu,0xf14c4cffu,0x23d18bffu,0xf5f543ffu,0x3b8eeaffu,0xd670d6ffu,0x29b8dbffu,0xffffffffu
    };
    unsigned x, y;
    for (y = 0u; y < 16u; ++y) {
        for (x = 0u; x < 16u; ++x) {
            atlas[y * 32u + x] = (uint8_t)(x * 17u);
            atlas[y * 32u + 16u + x] = x == 0u || y == 0u || x == 15u || y == 15u ||
                x == y || x + y == 15u ? 255u : 0u;
        }
    }
    for (y = 0u; y < MATRIX_ROWS; ++y) {
        for (x = 0u; x < MATRIX_COLS; ++x) {
            unsigned i = y * MATRIX_COLS + x;
            uint32_t foreground = 0xf0e8d8ffu;
            cleartty_cell_text *cell = &cells[i];
            *cell = (cleartty_cell_text){0};
            backgrounds[i] = 0x101820ffu;
            if (y == 0u) foreground = 0xf0e8d800u | (x * 17u);
            if (y == 1u) { backgrounds[i] = 0xe0e8f0ffu; foreground = 0x10182000u | (x * 17u); }
            if (y == 2u) { backgrounds[i] = palette[x]; foreground = 0x555555ffu; }
            if (y == 3u) {
                unsigned alpha = x % 4u == 3u ? 255u : (x % 4u + 1u) * 64u;
                backgrounds[i] = 0x80302000u | alpha; foreground = 0xe0f0ffc0u;
            }
            if (y == 4u) { backgrounds[i] = 0x202838ffu; foreground = palette[x]; }
            if (y == 5u) { backgrounds[i] = 0xf0e0c0ffu; foreground = 0x103080c0u; }
            if (y == 6u) { backgrounds[i] = palette[x]; foreground = 0xffffffffu; }
            cell->glyph_x = y >= 4u ? 16u : 0u;
            cell->glyph_w = cell->glyph_h = 16u;
            cell->grid_x = (uint16_t)x; cell->grid_y = (uint16_t)y;
            cell->bearing_x = 3; cell->bearing_y = 5;
            cell->color[0] = (uint8_t)(foreground >> 24u);
            cell->color[1] = (uint8_t)(foreground >> 16u);
            cell->color[2] = (uint8_t)(foreground >> 8u);
            cell->color[3] = (uint8_t)foreground;
            if (y == 2u && x % 2u != 0u) cell->flags |= CLEARTTY_CELL_NO_MIN_CONTRAST;
            if (y == 4u || y == 5u) {
                cell->flags |= CLEARTTY_CELL_SCALED;
                cell->padding[0] = (uint8_t)(x % 2u != 0u ? 20u : 8u);
                cell->padding[1] = (uint8_t)(x % 2u != 0u ? 24u : 10u);
            }
            if (y == 6u) { cell->bearing_x = -4; cell->bearing_y = -3; }
        }
    }
}

suite("GPU golden frames") {
    static HWND window;
    static IWICImagingFactory *factory;
    static HRESULT com_status;
    static cleartty_gl_renderer *renderer;
    static cleartty_render_thread_backend backend;
    static bool entered;
    static cleartty_font *font;
    static fs_buf_t source, symbols;
    static cleartty_terminal terminal;
    static cleartty_render_state state, full;
    static uint8_t *actual, *expected, *raw;

    before_each() {
        check_equal(cleartty_gpu_budget_init(&test_gpu_budget,UINT64_C(1073741824)),CLEARTTY_OK);
        com_status = CoInitializeEx(NULL, COINIT_MULTITHREADED);
        check_true(SUCCEEDED(com_status));
        check_true(SUCCEEDED(CoCreateInstance(&CLSID_WICImagingFactory, NULL,
            CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&factory)));
        window = gpu_window(); check_not_null(window);
        check_true(gpu_client_is(window, MATRIX_WIDTH, MATRIX_HEIGHT));
    }

    after_each() {
        if (entered) backend.thread_exit(renderer);
        entered = false;
        cleartty_gl_renderer_destroy(renderer); renderer = NULL;
        cleartty_font_destroy(font); font = NULL;
        cleartty_render_state_destroy(&state); cleartty_render_state_destroy(&full);
        cleartty_terminal_destroy(&terminal);
        fs_buf_free(&source); fs_buf_free(&symbols);
        free(actual); free(expected); free(raw); actual = expected = raw = NULL;
        if (factory != NULL) IWICImagingFactory_Release(factory);
        factory = NULL;
        if (SUCCEEDED(com_status)) CoUninitialize(); com_status = E_FAIL;
        if (window != NULL) (void)DestroyWindow(window); window = NULL;
        check_equal(cleartty_gpu_budget_destroy(&test_gpu_budget),CLEARTTY_OK);
    }

    it("preserves RGBA and enforces RGB-one alpha-exact comparison bounds") {
        const uint8_t input[16] = {0,255,128,0, 17,39,240,64, 255,0,10,128, 64,90,100,255};
        uint8_t output[16];
        gpu_difference difference;
        check_true(SUCCEEDED(test_png_write(factory, CLEARTTY_GPU_OUTPUT "/codec.png", 4u, 1u, 4u, input)));
        check_true(SUCCEEDED(test_png_read(factory, CLEARTTY_GPU_OUTPUT "/codec.png", 4u, 1u, 4u, output)));
        check_equal(memcmp(input, output, sizeof(input)), 0);
        output[4] += 1u; difference = gpu_compare(input, output, 4u);
        check_equal(difference.pixels, (size_t)0u);
        output[4] += 1u; difference = gpu_compare(input, output, 4u);
        check_equal(difference.pixels, (size_t)1u);
        check_equal(difference.first, (size_t)1u); check_equal(difference.channel, 0u);
        memcpy(output, input, sizeof(input)); output[7] += 1u;
        difference = gpu_compare(input, output, 4u);
        check_equal(difference.pixels, (size_t)1u); check_equal(difference.channel, 3u);
        check_true(FAILED(test_png_read(factory, CLEARTTY_GPU_OUTPUT "/codec.png", 4u, 1u, 1u, output)));
        check_false(test_png_size(4096u, 4096u, 4u));
        check_false(test_png_size(4u, 4u, 0u));
    }

    for (unsigned contrast = 0u; contrast < 2u; ++contrast) {
        for (unsigned correction = 0u; correction < 2u; ++correction) {
            it("captures color opacity scaling and cursor modes contrast=%u correction=%u", contrast, correction) {
                uint8_t atlas[512]; uint32_t backgrounds[128]; cleartty_cell_text cells[128];
                cleartty_gl_renderer_config config = {.allocator=cleartty_heap_allocator(), .gpu_budget = &test_gpu_budget, .cursor_color = UINT32_C(0xffffffff), .cursor_text_color = UINT32_C(0x000000ff)};
                cleartty_pass pass;
                gpu_difference difference;
                unsigned panel;
                size_t copied, frame_bytes = MATRIX_WIDTH * MATRIX_HEIGHT * 4u;
                char name[64]; int length;
                gpu_matrix(atlas, backgrounds, cells);
                actual = (uint8_t *)calloc(frame_bytes * 4u, 1u);
                expected = (uint8_t *)calloc(frame_bytes * 4u, 1u);
                raw = (uint8_t *)malloc(frame_bytes);
                check_not_null(actual); check_not_null(expected); check_not_null(raw);
                config.native_window = window; config.rows = MATRIX_ROWS; config.cols = MATRIX_COLS;
                config.cell_width = 24u; config.cell_height = 28u;
                config.atlas_width = 32u; config.atlas_height = 16u;
                config.atlas_pixels = atlas; config.atlas_length = sizeof(atlas);
                config.min_contrast = contrast != 0u ? 4.5f : 1.0f;
                config.linear_correction = correction != 0u; config.show_cursor = true;
                check_equal(cleartty_gl_renderer_create(&config, &renderer), CLEARTTY_OK);
                backend = cleartty_gl_renderer_backend(renderer);
                check_equal(backend.thread_enter(renderer), CLEARTTY_OK); entered = true; gpu_identity();
                check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, MATRIX_ROWS, MATRIX_COLS), CLEARTTY_OK);
                cleartty_screen_set_cursor(&terminal.screen, 7u, 6u); cleartty_screen_put(&terminal.screen, 0x4e2du);
                cleartty_screen_set_cursor(&terminal.screen, 7u, 6u);
                check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, MATRIX_ROWS, MATRIX_COLS), CLEARTTY_OK);
                check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
                for (panel = 0u; panel < 4u; ++panel) {
                    state.cursor_style = (cleartty_cursor_style)(panel < 3u ? panel * 2u + 2u : 2u);
                    state.cursor_visible = panel != 3u;
                    check_equal(backend.upload_snapshot(renderer, &state), CLEARTTY_OK);
                    check_equal(cleartty_gl_renderer_upload_backgrounds(renderer, backgrounds, 128u), CLEARTTY_OK);
                    check_equal(backend.upload_cells(renderer, cells, 128u), CLEARTTY_OK);
                    check_equal(cleartty_frame_build(&pass, panel == 3u ? 0x20304080u : 0x203040ffu, 128u), CLEARTTY_OK);
                    check_equal(gpu_capture(renderer, &backend, &pass, MATRIX_WIDTH, MATRIX_HEIGHT,
                        raw, actual + panel * frame_bytes), CLEARTTY_OK);
                    check_equal(gpu_capture(renderer, &backend, &pass, MATRIX_WIDTH, MATRIX_HEIGHT,
                        raw, expected + panel * frame_bytes), CLEARTTY_OK);
                    check_equal(memcmp(actual + panel * frame_bytes, expected + panel * frame_bytes, frame_bytes), 0);
                }
                length = fmt(name, sizeof(name), "gpu-color-{}-{}", contrast, correction);
                check_true(length > 0 && (size_t)length < sizeof(name));
                check_true(SUCCEEDED(gpu_baseline(factory, name, MATRIX_WIDTH, MATRIX_HEIGHT * 4u,
                    actual, expected, &difference)));
                check_equal(difference.pixels, (size_t)0u);
            }
        }
    }

    for (unsigned ligatures = 0u; ligatures < 2u; ++ligatures) {
        
    }
}
