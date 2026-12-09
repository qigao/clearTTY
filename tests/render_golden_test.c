#include "headless_frame_fixture.h"
#include <cleartty/terminal.h>
#include <file/fs.h>
#include "sha256_win32_fixture.h"
#include <core/fmt.h>
#include <tinytest.h>
#include <stdlib.h>

static const uint8_t headless_scene[] = "\x1b[?25l\x1b[H\x1b[2J"
    "CPU RenderState / recording (no GPU)"
    "\x1b[2;1H\x1b[1;38;5;214mIndexed 214 \x1b[48;5;21;97mWhite / blue\x1b[0m"
    "\x1b[3;1H\x1b[38;2;18;180;120;48;2;11;22;33mRGB \x1b[7mInverse\x1b[27m normal\x1b[0m"
    "\x1b[4;1H\x1b(0lqqqwqqqk\x1b(B  UK: \x1b(A#\x1b(B charset"
    "\x1b[5;1HWide: \xef\xbd\x9b" "X\xef\xbd\x9d tail"
    "\x1b[6;1HErase stale tail: 01234567890123456789";

static HRESULT headless_baseline(IWICImagingFactory *factory, const char *name,
    UINT width, UINT height, const uint8_t *actual, uint8_t *expected, size_t *out_differences) {
    char path[2048];
    size_t i, count = 0u, first = 0u;
    int length = fmt(path, sizeof(path), CLEARTTY_RENDER_OUTPUT "/{}.png", name);
    HRESULT result;
    if (length <= 0 || (size_t)length >= sizeof(path)) return E_INVALIDARG;
    result = test_png_write(factory, path, width, height, 4u, actual);
    if (FAILED(result)) return result;
    info("Actual=%s", path);
    length = fmt(path, sizeof(path), CLEARTTY_RENDER_GOLDEN "/{}.png", name);
    if (length <= 0 || (size_t)length >= sizeof(path)) return E_INVALIDARG;
    result = test_png_read(factory, path, width, height, 4u, expected);
    info("Baseline=%s decode=0x%08lX", path, (unsigned long)result);
    if (FAILED(result)) return result;
    for (i = 0u; i < (size_t)width * height * 4u; ++i) {
        if (actual[i] == expected[i]) continue;
        if (count == 0u) first = i;
        ++count;
    }
    if (count != 0u) info("%zu changed bytes, first=(%zu,%zu) channel=%zu expected=%u actual=%u",
        count, (first / 4u) % width, (first / 4u) / width, first % 4u, expected[first], actual[first]);
    *out_differences = count;
    return S_OK;
}

suite("GPU-free RenderState golden images") {
    static IWICImagingFactory *factory;
    static HRESULT com_status;
    static FT_Library library;
    static FT_Face face;
    static fs_buf_t source;
    static cleartty_terminal terminal;
    static cleartty_render_state state, full;
    static headless_frame frame, full_frame;
    static uint8_t *actual, *expected;
    static UINT cell_width, cell_height, width, height;
    static int baseline;
    static size_t bytes;

    before_each() {
        static const uint8_t pinned[32] = {
            0xa0,0xbf,0x60,0xef,0x0f,0x83,0xc5,0xed,0x4d,0x7a,0x75,0xd4,0x58,0x38,0x54,0x8b,
            0x1f,0x68,0x73,0x37,0x2d,0xfa,0xc8,0x8f,0x71,0x80,0x44,0x91,0x89,0x8d,0x13,0x8f
        };
        uint8_t digest[32]; size_t copied, rebuilt;
        com_status = CoInitializeEx(NULL, COINIT_MULTITHREADED);
        check_true(SUCCEEDED(com_status));
        check_true(SUCCEEDED(CoCreateInstance(&CLSID_WICImagingFactory, NULL,
            CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&factory)));
        check_equal(fs_read_file(CLEARTTY_RENDER_FONT, &source), 0);
        check_equal(test_sha256(source.base, source.len, digest), 0);
        check_equal(memcmp(digest, pinned, sizeof(pinned)), 0);
        check_equal(FT_Init_FreeType(&library), 0);
        check_true(source.len <= LONG_MAX);
        check_equal(FT_New_Memory_Face(library, (const FT_Byte *)source.base,
            (FT_Long)source.len, 0, &face), 0);
        check_equal(FT_Set_Pixel_Sizes(face, 0u, 18u), 0);
        check_equal(FT_Load_Char(face, 'M', FT_LOAD_DEFAULT), 0);
        check_true(face->glyph->advance.x > 0 && face->glyph->advance.x <= 4096 * 64);
        check_true(face->size->metrics.height > 0 && face->size->metrics.height <= 4096 * 64);
        check_true(face->size->metrics.ascender > 0 && face->size->metrics.ascender <= 4096 * 64);
        cell_width = (UINT)((face->glyph->advance.x + 63) / 64);
        cell_height = (UINT)((face->size->metrics.height + 63) / 64);
        baseline = (int)((face->size->metrics.ascender + 63) / 64);
        width = cell_width * HEADLESS_COLS; height = cell_height * HEADLESS_ROWS;
        check_true(test_png_size(width, height, 4u)); bytes = (size_t)width * height * 4u;
        actual = (uint8_t *)calloc(bytes, 1u); expected = (uint8_t *)calloc(bytes, 1u);
        check_not_null(actual); check_not_null(expected);
        memset(&frame, 0, sizeof(frame)); memset(&full_frame, 0, sizeof(full_frame));
        cleartty_recording_backend_init(&frame.recording); cleartty_recording_backend_init(&full_frame.recording);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, HEADLESS_ROWS, HEADLESS_COLS), CLEARTTY_OK);
        check_equal(cleartty_terminal_feed(&terminal, headless_scene, sizeof(headless_scene) - 1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, HEADLESS_ROWS, HEADLESS_COLS), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)HEADLESS_ROWS);
        check_equal(headless_record(&frame, &state, 0x101820ffu, &rebuilt), CLEARTTY_OK);
        check_equal(rebuilt, (size_t)HEADLESS_ROWS);
        check_equal(headless_paint(&frame, &state, face, cell_width, cell_height, baseline,
            actual, width, height, bytes), CLEARTTY_OK);
    }

    after_each() {
        cleartty_render_state_destroy(&state); cleartty_render_state_destroy(&full);
        cleartty_terminal_destroy(&terminal);
        if (face != NULL) (void)FT_Done_Face(face); face = NULL;
        if (library != NULL) (void)FT_Done_FreeType(library); library = NULL;
        fs_buf_free(&source);
        free(actual); free(expected); actual = expected = NULL;
        if (factory != NULL) IWICImagingFactory_Release(factory); factory = NULL;
        if (SUCCEEDED(com_status)) CoUninitialize(); com_status = E_FAIL;
    }

    it("matches initial pixels and preserves Unicode style color and wide-column records") {
        size_t differences = 0u, i;
        bool bold = false, inverse = false, wide = false, after_wide = false, pound = false, border = false;
        check_equal(frame.recording.frames_started, (size_t)1u);
        check_equal(frame.recording.frames_presented, (size_t)1u);
        check_equal(frame.recording.passes[0].steps[2].count, (uint32_t)frame.count);
        for (i = 0u; i < frame.count; ++i) {
            const cleartty_cell_text *record = &frame.flat[i];
            if (record->grid_y == 1u && record->grid_x == 0u) {
                check_not_equal(record->flags & CLEARTTY_ATTR_BOLD, 0);
                check_equal(record->color[0], (uint8_t)255u); check_equal(record->color[1], (uint8_t)175u);
                bold = true;
            }
            if (record->grid_y == 2u && record->grid_x == 4u) {
                check_not_equal(record->flags & CLEARTTY_ATTR_INVERSE, 0);
                check_equal(record->color[0], (uint8_t)18u); check_equal(record->color[1], (uint8_t)180u);
                inverse = true;
            }
            if (record->glyph_x == 0xff5bu) {
                check_equal(record->grid_x, (uint16_t)6u);
                check_equal(cleartty_render_state_cell(&state, 4u, 6u)->width, (uint8_t)2u); wide = true;
            }
            if (record->grid_y == 4u && record->glyph_x == 'X') {
                check_equal(record->grid_x, (uint16_t)8u); after_wide = true;
            }
            if (record->grid_y == 4u) check_not_equal(record->grid_x, (uint16_t)7u);
            if (record->glyph_x == 0xa3u) pound = true;
            if (record->glyph_x == 0x2500u) border = true;
        }
        check_true(bold && inverse && wide && after_wide && pound && border);
        check_true(SUCCEEDED(headless_baseline(factory, "render-initial", width, height, actual, expected, &differences)));
        check_equal(differences, (size_t)0u);
    }

    it("matches two dirty rows to a full snapshot and erases stale glyphs without rebuilding clean rows") {
        static const uint8_t update[] = "\x1b[2;1H\x1b[38;2;70;210;240mDirty row: rebuilt once\x1b[0m\x1b[K"
            "\x1b[6;1HTail erased\x1b[K";
        cleartty_cell_text untouched[HEADLESS_COLS];
        size_t copied, rebuilt, differences = 0u, old_count = frame.counts[5];
        memcpy(untouched, frame.cells[0], sizeof(untouched));
        check_equal(cleartty_terminal_feed(&terminal, update, sizeof(update) - 1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)2u);
        check_equal(headless_record(&frame, &state, 0x101820ffu, &rebuilt), CLEARTTY_OK);
        check_equal(rebuilt, (size_t)2u);
        check_equal(memcmp(untouched, frame.cells[0], sizeof(untouched)), 0);
        check_true(frame.counts[5] < old_count);
        check_equal(cleartty_render_state_cell(&state, 5u, 39u)->codepoint, (uint32_t)' ');
        check_equal(headless_paint(&frame, &state, face, cell_width, cell_height, baseline, actual, width, height, bytes), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &full, HEADLESS_ROWS, HEADLESS_COLS), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&full, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)HEADLESS_ROWS);
        check_equal(headless_record(&full_frame, &full, 0x101820ffu, &rebuilt), CLEARTTY_OK);
        check_equal(rebuilt, (size_t)HEADLESS_ROWS);
        check_equal(headless_paint(&full_frame, &full, face, cell_width, cell_height, baseline, expected, width, height, bytes), CLEARTTY_OK);
        check_equal(memcmp(actual, expected, bytes), 0);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)0u);
        check_equal(headless_record(&frame, &state, 0x101820ffu, &rebuilt), CLEARTTY_OK);
        check_equal(rebuilt, (size_t)0u);
        check_equal(headless_paint(&frame, &state, face, cell_width, cell_height, baseline, expected, width, height, bytes), CLEARTTY_OK);
        check_equal(memcmp(actual, expected, bytes), 0);
        check_true(SUCCEEDED(headless_baseline(factory, "render-damage", width, height, actual, expected, &differences)));
        check_equal(differences, (size_t)0u);
    }

    it("paints the alternate bank and restores the original primary frame") {
        static const uint8_t enter[] = "\x1b[?1049h\x1b[?25l\x1b[38;2;18;52;86;48;2;230;225;210m\x1b[2J\x1b[H"
            "Alternate screen / CPU only\x1b[3;4H\x1b[7mInverse on light background\x1b[27m"
            "\x1b[5;4H\x1b(0lqqqqqqqqqqqqqqqqqqqqk\x1b(B";
        static const uint8_t leave[] = "\x1b[?1049l";
        size_t copied, rebuilt, differences = 0u;
        check_equal(cleartty_terminal_feed(&terminal, enter, sizeof(enter) - 1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)HEADLESS_ROWS);
        check_equal(headless_record(&frame, &state, 0x101820ffu, &rebuilt), CLEARTTY_OK);
        check_equal(rebuilt, (size_t)HEADLESS_ROWS);
        check_equal(headless_paint(&frame, &state, face, cell_width, cell_height, baseline, actual, width, height, bytes), CLEARTTY_OK);
        check_true(SUCCEEDED(headless_baseline(factory, "render-alternate", width, height, actual, expected, &differences)));
        check_equal(differences, (size_t)0u);
        check_equal(cleartty_terminal_feed(&terminal, leave, sizeof(leave) - 1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)HEADLESS_ROWS);
        check_equal(headless_record(&frame, &state, 0x101820ffu, &rebuilt), CLEARTTY_OK);
        check_equal(rebuilt, (size_t)HEADLESS_ROWS);
        check_equal(headless_paint(&frame, &state, face, cell_width, cell_height, baseline, actual, width, height, bytes), CLEARTTY_OK);
        check_true(SUCCEEDED(headless_baseline(factory, "render-initial", width, height, actual, expected, &differences)));
        check_equal(differences, (size_t)0u);
    }

    it("paints decomposed accents identically through recorded scalar instances") {
        const uint8_t composed[] = "\xc3\xa9X";
        const uint8_t decomposed[] = "e\xcc\x81X";
        size_t copied, rebuilt;
        cleartty_screen_reset(&terminal.screen);
        check_equal(cleartty_terminal_feed(&terminal, composed, sizeof(composed) - 1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(headless_record(&frame, &state, 0x101820ffu, &rebuilt), CLEARTTY_OK);
        check_equal(headless_paint(&frame, &state, face, cell_width, cell_height, baseline, expected, width, height, bytes), CLEARTTY_OK);
        cleartty_screen_reset(&terminal.screen);
        check_equal(cleartty_terminal_feed(&terminal, decomposed, sizeof(decomposed) - 1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(headless_record(&frame, &state, 0x101820ffu, &rebuilt), CLEARTTY_OK);
        check_equal(frame.count, (size_t)3u);
        check_equal(headless_paint(&frame, &state, face, cell_width, cell_height, baseline, actual, width, height, bytes), CLEARTTY_OK);
        check_equal(memcmp(actual, expected, bytes), 0);
    }

    it("consumes recorded draw counts and rejects atlas records unsupported glyphs and undersized output") {
        uint32_t text_count = frame.recording.passes[0].steps[2].count;
        cleartty_cell_text original = frame.flat[0];
        frame.recording.passes[0].steps[2].count = 0u;
        check_equal(headless_paint(&frame, &state, face, cell_width, cell_height, baseline, expected, width, height, bytes), CLEARTTY_OK);
        check_not_equal(memcmp(actual, expected, bytes), 0);
        frame.recording.passes[0].steps[2].count = text_count;
        frame.flat[0].grid_x += 1u;
        check_equal(headless_paint(&frame, &state, face, cell_width, cell_height, baseline, expected, width, height, bytes), CLEARTTY_OK);
        check_not_equal(memcmp(actual, expected, bytes), 0);
        frame.flat[0] = original;
        frame.flat[0].atlas = 1u;
        check_equal(headless_paint(&frame, &state, face, cell_width, cell_height, baseline, expected, width, height, bytes), CLEARTTY_INVALID_DATA);
        frame.flat[0] = original; frame.flat[0].glyph_x = 0x10ffffu;
        check_equal(headless_paint(&frame, &state, face, cell_width, cell_height, baseline, expected, width, height, bytes), CLEARTTY_INVALID_DATA);
        frame.flat[0] = original;
        check_equal(headless_paint(&frame, &state, face, cell_width, cell_height, baseline, expected, width, height, bytes - 1u), CLEARTTY_INVALID_ARGUMENT);
        frame.recording.passes[0].steps[2].count = (uint32_t)frame.count + 1u;
        check_equal(headless_paint(&frame, &state, face, cell_width, cell_height, baseline, expected, width, height, bytes), CLEARTTY_INVALID_DATA);
    }
}
