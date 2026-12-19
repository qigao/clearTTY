#include "../src/platform/win32/image_media_win32.h"
#include <cleartty/terminal.h>
#include <cleartty/termio.h>
#include <tinytest.h>
#include "raster_fixture.h"
#include "allocation_fixture.h"
#include <core/base64.h>
#include <core/fmt.h>
#include <windows.h>
#include <stdlib.h>
#include <string.h>

static cleartty_status media_feed(cleartty_terminal *terminal, const char *header, const char *name) {
    char encoded[4097], packet[4608];
    if (tn_base64_encode_buf_ex((const uint8_t *)name, strlen(name), encoded, sizeof(encoded)) != TN_BASE64_OK)
        return CLEARTTY_CAPACITY_EXCEEDED;
    int length = fmt(packet, sizeof(packet), "\x1b_G{};{}\x1b\\", header, encoded);
    if (length <= 0 || (size_t)length >= sizeof(packet)) return CLEARTTY_CAPACITY_EXCEEDED;
    for (int i = 0; i < length; ++i) {
        cleartty_status status = cleartty_terminal_feed(terminal, (const uint8_t *)packet + i, 1u);
        if (status != CLEARTTY_OK) return status;
    }
    return CLEARTTY_OK;
}
static bool media_wide(const char *path, wchar_t *wide, int capacity) {
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, capacity) > 0;
}
static bool media_write(const wchar_t *path, const void *data, DWORD length) {
    DWORD written;
    HANDLE file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    bool ok = WriteFile(file, data, length, &written, NULL) != 0 && written == length;
    if (!CloseHandle(file)) ok = false;
    return ok;
}
static cleartty_status media_reply(void *context, const uint8_t *data, size_t length) {
    tstr *out = context;
    tstr next = tstr_cat_v(*out, vstr_from_buf((const char *)data, length));
    if (next == NULL) return CLEARTTY_OUT_OF_MEMORY;
    *out = next; return CLEARTTY_OK;
}
static cleartty_status media_wait(cleartty_termio *termio, cleartty_render_state *state) {
    ULONGLONG deadline = GetTickCount64() + 5000u;
    do {
        char title[CLEARTTY_VT_MAX_TITLE_BYTES + 1u]; size_t length, copied; uint64_t generation;
        cleartty_status status = cleartty_termio_copy_title(termio, title, sizeof(title), &length, &generation);
        if (status != CLEARTTY_OK) return status;
        if (strcmp(title, "kitty-media-ready") == 0) return cleartty_termio_sync_render_state(termio, state, &copied);
        status = cleartty_termio_last_status(termio);
        if (status != CLEARTTY_OK) return status;
        status = cleartty_termio_wait_damage(termio, 50u);
        if (status != CLEARTTY_OK && status != CLEARTTY_TIMEOUT) return status;
    } while (GetTickCount64() < deadline);
    return CLEARTTY_TIMEOUT;
}

typedef struct media_allocator_edit {
    allocation_probe *memory;
    stl_allocator *descriptor;
    cleartty_owned_bytes *pending;
    bool published_early;
} media_allocator_edit;
static stl_status media_edit_allocate(void *context, size_t bytes, void **out) {
    media_allocator_edit *edit = context;
    stl_status status = allocation_probe_allocate(edit->memory, bytes, out);
    if (status == STL_OK) *edit->descriptor = (stl_allocator){0};
    return status;
}
static void media_edit_deallocate(void *context, void *storage, size_t bytes) {
    media_allocator_edit *edit = context;
    if (edit->pending != NULL && edit->pending->bytes.data != NULL) edit->published_early = true;
    allocation_probe_deallocate(edit->memory, storage, bytes);
}

suite("Kitty Win32 local image media") {
    static cleartty_terminal terminal;
    static cleartty_render_state state;
    static cleartty_termio *termio;
    static char path[4096], auxiliary[4096], mapping_name[256];
    static wchar_t wide[4096], other[4096], mapping_wide[256];
    static bool file_exists, other_exists;
    static HANDLE mapping;
    static uint8_t *view;
    static tstr reply, fixture;
    static cleartty_owned_bytes bytes;
    static allocation_probe memory;
    static media_allocator_edit edit;
    before_each() {
        memory = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        wchar_t temp[2048]; char utf8[4096];
        DWORD n = GetTempPathW(2048u, temp);
        check_true(n > 0u && n < 2048u);
        check_true(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, temp, -1, utf8, sizeof(utf8), NULL, NULL) > 0);
        int length = fmt(path, sizeof(path), "{}tty-graphics-protocol-\xe4\xb8\xad\xf0\x9f\x98\x80-{}-{}.bin",
            utf8, GetCurrentProcessId(), GetTickCount64());
        check_true(length > 0 && (size_t)length < sizeof(path));
        check_true(media_wide(path, wide, 4096));
        const uint8_t pixels[] = {1u, 2u, 3u, 4u, 255u, 0u, 0u, 9u, 10u};
        check_true(media_write(wide, pixels, sizeof(pixels))); file_exists = true;
        length = fmt(mapping_name, sizeof(mapping_name), "Local\\cleartty-kitty-{}-{}", GetCurrentProcessId(), GetTickCount64());
        check_true(length > 0 && (size_t)length < sizeof(mapping_name));
        check_true(media_wide(mapping_name, mapping_wide, 256));
        mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0u, 131072u, mapping_wide);
        check_not_null(mapping); check_not_equal(GetLastError(), (DWORD)ERROR_ALREADY_EXISTS);
        view = MapViewOfFile(mapping, FILE_MAP_WRITE, 0u, 0u, 131072u); check_not_null(view);
        view[65539u] = 0u; view[65540u] = 255u; view[65541u] = 0u;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 4u, 8u), CLEARTTY_OK);
        terminal.screen.cell_width = 8u; terminal.screen.cell_height = 16u;
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 4u, 8u), CLEARTTY_OK);
        reply = tstr_new_len("", 0u); check_not_null(reply);
        check_equal(cleartty_vt_parser_set_reply(&terminal.parser, &reply, media_reply), CLEARTTY_OK);
        check_equal(cleartty_vt_parser_set_image_source(&terminal.parser, NULL, win32_read_image_source), CLEARTTY_OK);
    }
    after_each() {
        cleartty_termio_destroy(termio); termio = NULL;
        cleartty_render_state_destroy(&state); cleartty_terminal_destroy(&terminal);
        if (view != NULL) { check_true(UnmapViewOfFile(view) != 0); view = NULL; }
        if (mapping != NULL) { check_true(CloseHandle(mapping) != 0); mapping = NULL; }
        tstr_free(reply); reply = NULL; tstr_free(fixture); fixture = NULL; cleartty_owned_bytes_destroy(&bytes);
        if (other_exists) { check_true(DeleteFileW(other) != 0); other_exists = false; }
        if (file_exists) { check_true(DeleteFileW(wide) != 0); file_exists = false; }
        check_equal(memory.used, (size_t)0u); check_equal(memory.live, (size_t)0u);
    }
    for (unsigned medium = 0u; medium < 3u; ++medium) {
    const size_t points = medium == 0u ? 3u : medium == 1u ? 5u : 2u;
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    for (size_t fault = 1u; fault <= points; ++fault) {
    it("rejects every native scratch or payload allocation without publishing or deleting its source medium=%u capacity=%u fault=%zu", medium, capacity, fault) {
        stl_allocator selected = allocation_probe_allocator(&memory);
        memory.fail_at = fault; memory.failure = capacity ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY;
        cleartty_image_source source = {vstr_from_cstr(medium == 2u ? mapping_name : path),
            medium == 0u ? 'f' : medium == 1u ? 't' : 's', medium == 2u ? 65539u : 4u, 3u, 0u};
        check_equal(win32_read_image_source(selected, NULL, &source, &bytes),
            capacity ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
        check_null(bytes.bytes.data); check_equal(memory.calls, fault); check_equal(memory.used, (size_t)0u);
        check_equal(memory.live, (size_t)0u); check_true(GetFileAttributesW(wide) != INVALID_FILE_ATTRIBUTES);
        /* Allocation rejection must leave both the requested bytes and file
         * ownership intact. No allocation is retried by the rejected call. */
        check_true(view[65540u] == 255u);
        HANDLE exclusive = CreateFileW(wide, GENERIC_READ | GENERIC_WRITE, 0u, NULL, OPEN_EXISTING, 0u, NULL);
        check_true(exclusive != INVALID_HANDLE_VALUE); check_true(CloseHandle(exclusive) != 0);
    }
    }
    }
    it("charges overlapping scratch and retains the selected payload until release medium=%u", medium) {
        stl_allocator selected = allocation_probe_allocator(&memory);
        cleartty_image_source source = {vstr_from_cstr(medium == 2u ? mapping_name : path),
            medium == 0u ? 'f' : medium == 1u ? 't' : 's', medium == 2u ? 65539u : 4u, 3u, 0u};
        check_equal(win32_read_image_source(selected, NULL, &source, &bytes), CLEARTTY_OK);
        if (medium == 1u) file_exists = false;
        check_equal(memory.calls, points); check_greater(memory.peak, (size_t)0u);
        check_equal(memory.used, (size_t)4u); check_equal(memory.live, (size_t)1u);
        const uint8_t expected_file[] = {255u, 0u, 0u}, expected_mapping[] = {0u, 255u, 0u};
        check_equal(bytes.bytes.len, (size_t)3u);
        check_equal(bytes.bytes.data, medium == 2u ? expected_mapping : expected_file, 3u);
        size_t peak = memory.peak;
        cleartty_owned_bytes_destroy(&bytes);
        if (medium == 1u) {
            const uint8_t original[] = {1u, 2u, 3u, 4u, 255u, 0u, 0u, 9u, 10u};
            check_true(media_write(wide, original, sizeof(original))); file_exists = true;
        }
        memory = (allocation_probe){.limit = peak, .failure = STL_OUT_OF_MEMORY};
        check_equal(win32_read_image_source(selected, NULL, &source, &bytes), CLEARTTY_OK);
        if (medium == 1u) file_exists = false;
        check_equal(memory.peak, peak); check_equal(memory.used, (size_t)4u);
        cleartty_owned_bytes_destroy(&bytes);
        if (medium == 1u) {
            const uint8_t original[] = {1u, 2u, 3u, 4u, 255u, 0u, 0u, 9u, 10u};
            check_true(media_write(wide, original, sizeof(original))); file_exists = true;
        }
        memory = (allocation_probe){.limit = peak-1u, .failure = STL_OUT_OF_MEMORY};
        check_equal(win32_read_image_source(selected, NULL, &source, &bytes), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(bytes.bytes.data); check_equal(memory.used, (size_t)0u); check_true(GetFileAttributesW(wide) != INVALID_FILE_ATTRIBUTES);
    }
    it("uses the copied descriptor through retirement and publishes only after releasing scratch medium=%u", medium) {
        stl_allocator selected;
        /* Retained output cleanup also runs after a fatal assertion: its
         * allocator context must outlive this case's local block. */
        edit = (media_allocator_edit){&memory, &selected, &bytes, false};
        selected = (stl_allocator){&edit, media_edit_allocate, media_edit_deallocate};
        cleartty_image_source source = {vstr_from_cstr(medium == 2u ? mapping_name : path),
            medium == 0u ? 'f' : medium == 1u ? 't' : 's', medium == 2u ? 65539u : 4u, 3u, 0u};
        check_equal(win32_read_image_source(selected, NULL, &source, &bytes), CLEARTTY_OK);
        if (medium == 1u) file_exists = false;
        check_true(selected.allocate == NULL); check_false(edit.published_early);
        check_equal(memory.calls, points); check_equal(memory.used, (size_t)4u);
        check_equal(bytes.bytes.len, (size_t)3u);
        edit.pending = NULL; cleartty_owned_bytes_destroy(&bytes);
        check_equal(memory.used,(size_t)0u);
    }
    it("releases admitted scratch after a native range error and preserves temporary ownership medium=%u", medium) {
        stl_allocator selected = allocation_probe_allocator(&memory);
        cleartty_image_source source = {vstr_from_cstr(medium == 2u ? mapping_name : path),
            medium == 0u ? 'f' : medium == 1u ? 't' : 's', medium == 2u ? UINT32_MAX : 8u, 3u, 0u};
        check_equal(win32_read_image_source(selected, NULL, &source, &bytes), medium == 2u ? CLEARTTY_IO_ERROR : CLEARTTY_INVALID_DATA);
        check_null(bytes.bytes.data); check_equal(memory.calls, points-1u); check_equal(memory.used, (size_t)0u);
        check_true(GetFileAttributesW(wide) != INVALID_FILE_ATTRIBUTES);
    }
    }
    for (unsigned temporary=0u;temporary<2u;++temporary) {
    it("owns exactly one selected NUL for an empty file temporary=%u",temporary) {
        check_true(media_write(wide,"",0u));
        cleartty_image_source source={.name=vstr_from_cstr(path),.medium=temporary?'t':'f'};
        check_equal(win32_read_image_source(allocation_probe_allocator(&memory),NULL,&source,&bytes),CLEARTTY_OK);
        if (temporary) file_exists=false;
        check_not_null(bytes.bytes.data); check_equal(bytes.bytes.len,(size_t)0u);
        check_equal(bytes.bytes.data[0],'\0'); check_equal(memory.used,(size_t)1u);
        check_equal(memory.live,(size_t)1u);
        cleartty_owned_bytes_destroy(&bytes); check_equal(memory.used,(size_t)0u);
    }
    }
    it("retains selected binary bytes after the mapping and its producer view close") {
        cleartty_image_source source={vstr_from_cstr(mapping_name),'s',65539u,3u,0u};
        check_equal(win32_read_image_source(allocation_probe_allocator(&memory),NULL,&source,&bytes),CLEARTTY_OK);
        check_true(UnmapViewOfFile(view)!=0); view=NULL;
        check_true(CloseHandle(mapping)!=0); mapping=NULL;
        const uint8_t expected[]={0u,255u,0u};
        check_equal(bytes.bytes.data,expected,sizeof(expected));
        check_equal(bytes.bytes.data[3],'\0'); check_equal(memory.used,(size_t)4u);
        cleartty_owned_bytes_destroy(&bytes); check_equal(memory.used,(size_t)0u);
    }
    it("requires a complete explicit allocator and preserves an occupied output without allocation") {
        cleartty_image_source source = {vstr_from_cstr(path), 't', 4u, 3u, 0u};
        stl_allocator invalid[] = {{0}, {&memory, allocation_probe_allocate, NULL}, {&memory, NULL, allocation_probe_deallocate}};
        for (size_t i = 0u; i < sizeof(invalid)/sizeof(*invalid); ++i)
            check_equal(win32_read_image_source(invalid[i], NULL, &source, &bytes), CLEARTTY_INVALID_ARGUMENT);
        check_null(bytes.bytes.data); check_equal(memory.calls, (size_t)0u);
        check_equal(cleartty_owned_bytes_copy(cleartty_heap_allocator(),vstr_from_cstr("retained"),CLEARTTY_IMAGE_MAX_SOURCE_BYTES,&bytes),CLEARTTY_OK);
        stl_allocator selected = allocation_probe_allocator(&memory);
        check_equal(win32_read_image_source(selected, NULL, &source, &bytes), CLEARTTY_INVALID_STATE);
        check_equal(bytes.bytes.data, "retained"); check_equal(memory.calls, (size_t)0u);
        check_true(GetFileAttributesW(wide) != INVALID_FILE_ATTRIBUTES);
    }
#ifdef CLEARTTY_ICAT_PATH
    for (unsigned sizing = 0u; sizing < 4u; ++sizing) {
    it("keeps subsequent shell output readable after displaying or clearing a picture, case=%u", sizing) {
        const char *options[] = {"", "--columns 4096", "--columns 4096 --rows 4096", "--rows 2"};
        const bool clear = sizing == 3u;
        if (sizing == 0u) {
            tstr png = test_raster_black_png();
            check_not_null(png);
            bool written = media_write(wide, png, (DWORD)tstr_len(png));
            tstr_free(png);
            check_true(written);
        } else check_true(media_write(wide, test_raster_png, sizeof(test_raster_png)));
        fixture = tstr_format("cmd.exe /d /s /c \"\"{}\" {} \"{}\" && echo READY{}\"",
            CLEARTTY_ICAT_PATH, options[sizing], path, clear ? "&& \"" CLEARTTY_ICAT_PATH "\" --clear" : "");
        check_not_null(fixture);
        check_equal(cleartty_termio_create_with_metrics(cleartty_heap_allocator(),8u,4u,tstr_to_v(fixture),4u,8u,16u,&termio), CLEARTTY_OK);
        const ULONGLONG deadline = GetTickCount64()+5000u;
        uint32_t code = UINT32_MAX;
        uint32_t prompt = state.rows;
        do {
            size_t copied;
            check_equal(cleartty_termio_sync_render_state(termio,&state,&copied), CLEARTTY_OK);
            cleartty_status exited = cleartty_termio_poll_exit(termio,&code);
            check_true(exited == CLEARTTY_OK || exited == CLEARTTY_TIMEOUT);
            prompt = state.rows;
            for (uint32_t row = 0u; row < state.rows; ++row) {
                uint32_t col = 0u;
                while (col < 5u && cleartty_render_state_cell(&state,row,col)->codepoint == (uint32_t)"READY"[col]) ++col;
                if (col == 5u) prompt = row;
            }
            if (exited == CLEARTTY_OK && prompt < state.rows && (!clear || state.images.count == 0u)) break;
            Sleep(5u);
        } while (GetTickCount64() < deadline);
        check_equal(code,0u);
        check_less(prompt,state.rows);
        check_equal(state.images.count, clear ? (size_t)0u : (size_t)1u);
        if (!clear) {
            const cleartty_image_draw *draw = &state.images.draws[0];
            info("icat y=%f height=%f z=%d prompt=%u", (double)draw->y, (double)draw->height, draw->z, prompt);
            check_true(draw->y + draw->height <= (float)prompt);
            check_true(draw->x + draw->width <= (float)state.cols);
            check_less(draw->z, (int32_t)0);
        }
    }
    }

    for (unsigned reserve = 0u; reserve < 2u; ++reserve) {
    it("runs the shipped OSC sender on a Unicode PNG path through system ConPTY reserve=%u", reserve) {
        check_true(media_write(wide, test_raster_png, sizeof(test_raster_png)));
        fixture = tstr_format("\"{}\" {} --columns 2 --rows 2 \"{}\"", CLEARTTY_ICAT_PATH,
            reserve != 0u ? "" : "--no-reserve", path); check_not_null(fixture);
        check_equal(cleartty_termio_create_with_metrics(cleartty_heap_allocator(),8u,4u,tstr_to_v(fixture),4u,8u,16u,&termio), CLEARTTY_OK);
        ULONGLONG deadline = GetTickCount64()+5000u;
        uint32_t code = UINT32_MAX;
        while (GetTickCount64() < deadline) {
            size_t copied;
            check_equal(cleartty_termio_sync_render_state(termio,&state,&copied),CLEARTTY_OK);
            cleartty_status exited = cleartty_termio_poll_exit(termio,&code);
            if (exited == CLEARTTY_OK && state.images.count != 0u) break;
            check_true(exited == CLEARTTY_OK || exited == CLEARTTY_TIMEOUT);
            Sleep(1u);
        }
        check_equal(code,0u); check_equal(state.images.count,(size_t)1u);
        check_equal(state.images.draws[0].z, reserve != 0u ? (int32_t)-1 : (int32_t)0);
        uint32_t width,height;
        const uint8_t *pixels = cleartty_image_pixels_data(state.images.draws[0].pixels,&width,&height);
        check_equal(width,2u); check_equal(height,2u);
        const uint8_t expected[] = {255,0,0,255,0,255,0,128,0,0,255,255,255,0,0,0};
        check_equal(pixels,expected,sizeof(expected));
    }
    }
#endif
    it("reads an exact Unicode file range and infers raw sizes without consuming trailing bytes") {
        size_t copied; uint32_t width, height;
        check_equal(media_feed(&terminal, "a=T,i=1,t=f,C=1,f=24,s=1,v=1,O=4,S=3,N=1", path), CLEARTTY_OK);
        check_equal(reply, "\x1b_Gi=1;OK\x1b\\");
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        const uint8_t *pixels = cleartty_image_pixels_data(state.images.draws[0].pixels, &width, &height);
        check_equal(pixels[0], (uint8_t)255u); check_equal(pixels[3], (uint8_t)255u);
        check_equal(media_feed(&terminal, "a=q,i=2,t=f,f=24,s=1,v=1,O=4", path), CLEARTTY_OK);
        check_true(GetFileAttributesW(wide) != INVALID_FILE_ATTRIBUTES);
    }
    it("decodes local compressed PNG using S as source length rather than inflated PNG length") {
        tn_base64_bytes_result_t compressed = tn_base64_decode_ex(
            "eJzrDPBz5+WS4mJgYOD19HAJAtKMIMzBBiTlRY90giVcHEMq5iT/OH/ggzwDKwPj/86ZtrJACQZPVz+XdU4JTQDMxBAe");
        check_true(compressed.ok);
        fixture = tstr_new_len((const char *)compressed.value.data, compressed.value.len); free(compressed.value.data);
        check_not_null(fixture); check_equal(tstr_len(fixture), (size_t)69u);
        check_true(media_write(wide, fixture, (DWORD)tstr_len(fixture)));
        check_equal(media_feed(&terminal, "a=T,i=1,t=f,C=1,f=100,o=z,S=69", path), CLEARTTY_OK);
        check_equal(media_feed(&terminal, "a=q,i=2,t=f,f=100,o=z", path), CLEARTTY_OK);
        memcpy(view + 65539u, fixture, tstr_len(fixture));
        check_equal(media_feed(&terminal, "a=f,i=1,t=s,f=100,o=z,O=65539,S=69", mapping_name), CLEARTTY_OK);
        size_t copied; uint32_t width, height;
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        const uint8_t *pixels = cleartty_image_pixels_data(state.images.draws[0].pixels, &width, &height);
        check_equal(width, 1u); check_equal(height, 1u);
        check_equal(pixels[0], (uint8_t)255u); check_equal(pixels[3], (uint8_t)255u);
    }
    it("deletes a safe temporary file by handle after reading, including query-only transfers") {
        check_equal(media_feed(&terminal, "a=q,i=1,t=t,f=24,s=1,v=1,O=4,S=3", path), CLEARTTY_OK);
        check_equal(GetFileAttributesW(wide), (DWORD)INVALID_FILE_ATTRIBUTES); file_exists = false;
        check_equal(reply, "\x1b_Gi=1;OK\x1b\\");
    }
    it("does not delete a temporary file when its requested range cannot be read") {
        check_equal(media_feed(&terminal, "a=q,i=1,t=t,f=24,s=1,v=1,O=8,S=3", path), CLEARTTY_INVALID_DATA);
        check_equal(reply, "\x1b_Gi=1;EBADF:Failed to read image file\x1b\\");
        check_true(GetFileAttributesW(wide) != INVALID_FILE_ATTRIBUTES);
    }
    it("consumes an admitted temporary source even when its decoded pixels are invalid") {
        check_equal(media_feed(&terminal, "a=q,i=1,t=t,f=100,O=4,S=3", path), CLEARTTY_INVALID_DATA);
        check_equal(GetFileAttributesW(wide), (DWORD)INVALID_FILE_ATTRIBUTES); file_exists = false;
    }
    it("rejects temporary deletion outside the actual OS temp directory") {
        int n = fmt(auxiliary, sizeof(auxiliary), CLEARTTY_TEST_DUMP_DIR "/tty-graphics-protocol-{}-{}.dat",
            GetCurrentProcessId(), GetTickCount64());
        check_true(n > 0 && (size_t)n < sizeof(auxiliary)); check_true(media_wide(auxiliary, other, 4096));
        check_true(media_write(other, "abc", 3u)); other_exists = true;
        check_equal(media_feed(&terminal, "a=q,i=1,t=t,f=24,s=1,v=1", auxiliary), CLEARTTY_INVALID_DATA);
        check_equal(reply, "\x1b_Gi=1;EBADF:Failed to read image file\x1b\\");
        check_true(GetFileAttributesW(other) != INVALID_FILE_ATTRIBUTES);
    }
    it("requires the protocol marker before deleting any temporary file") {
        char *marker = strstr(path, "tty-graphics-protocol"); check_not_null(marker);
        *marker = 'x'; check_true(media_wide(path, other, 4096));
        check_true(media_write(other, "abc", 3u)); other_exists = true;
        check_equal(media_feed(&terminal, "a=q,i=1,t=t,f=24,s=1,v=1", path), CLEARTTY_INVALID_DATA);
        check_true(GetFileAttributesW(other) != INVALID_FILE_ATTRIBUTES);
    }
    it("denies device namespaces, reserved device names, relative paths, invalid UTF-8 and directories") {
        const char *bad[] = {"C:\\NUL", "C:\\NUL.txt", "C:\\COM1", "C:\\LPT\xc2\xb9.txt",
            "\\\\.\\pipe\\cleartty", "\\\\?\\C:\\file", "relative.bin", "C:\\file:stream", "\xc0\xaf", "C:\\"};
        for (size_t i = 0u; i < sizeof(bad) / sizeof(bad[0]); ++i) {
            tstr_free(reply); reply = tstr_new_len("", 0u); check_not_null(reply);
            check_not_equal(media_feed(&terminal, "a=q,i=1,t=f,f=24,s=1,v=1", bad[i]), CLEARTTY_OK);
            check_equal(reply, "\x1b_Gi=1;EBADF:Failed to read image file\x1b\\");
        }
    }
    it("copies an unaligned named shared-memory range and retains pixels after client closure") {
        size_t copied; uint32_t width, height;
        check_equal(media_feed(&terminal, "a=T,i=1,t=s,C=1,f=24,s=1,v=1,O=65539,S=3", mapping_name), CLEARTTY_OK);
        check_equal(media_feed(&terminal, "a=q,i=2,t=s,f=24,s=1,v=1,O=65539", mapping_name), CLEARTTY_OK);
        check_true(UnmapViewOfFile(view) != 0); view = NULL;
        check_true(CloseHandle(mapping) != 0); mapping = NULL;
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        const uint8_t *pixels = cleartty_image_pixels_data(state.images.draws[0].pixels, &width, &height);
        check_equal(pixels[1], (uint8_t)255u);
        check_equal(media_feed(&terminal, "a=q,i=3,t=s,f=24,s=1,v=1,O=65539", mapping_name), CLEARTTY_IO_ERROR);
    }
    it("fails oversized, missing-size and out-of-object mappings without publishing pixels") {
        check_equal(media_feed(&terminal, "a=q,i=1,t=s,f=24,s=1,v=1,O=4294967295,S=3", mapping_name), CLEARTTY_IO_ERROR);
        check_equal(media_feed(&terminal, "a=q,i=1,t=s,f=100", mapping_name), CLEARTTY_INVALID_DATA);
        check_equal(media_feed(&terminal, "a=q,i=1,t=s,f=24,s=1,v=1,S=18874369", mapping_name), CLEARTTY_CAPACITY_EXCEEDED);
    }
    it("receives local media, safe deletion and a shared-memory frame over OSC on system ConPTY") {
        char encoded_file[4097], encoded_mapping[513], command[8192];
        check_equal(tn_base64_encode_buf_ex((const uint8_t *)path, strlen(path), encoded_file, sizeof(encoded_file)), TN_BASE64_OK);
        check_equal(tn_base64_encode_buf_ex((const uint8_t *)mapping_name, strlen(mapping_name), encoded_mapping, sizeof(encoded_mapping)), TN_BASE64_OK);
        int n = fmt(command, sizeof(command), "\"" CLEARTTY_PTY_CHILD_PATH "\" --kitty-media {} {}", encoded_file, encoded_mapping);
        check_true(n > 0 && (size_t)n < sizeof(command));
        check_equal(cleartty_termio_create_with_metrics(cleartty_heap_allocator(), 8u, 4u, vstr_from_cstr(command), 4u, 8u, 16u, &termio), CLEARTTY_OK);
        check_equal(media_wait(termio, &state), CLEARTTY_OK);
        check_equal(state.images.count, (size_t)1u); uint32_t width, height;
        const uint8_t *pixels = cleartty_image_pixels_data(state.images.draws[0].pixels, &width, &height);
        check_equal(pixels[1], (uint8_t)255u);
        check_equal(GetFileAttributesW(wide), (DWORD)INVALID_FILE_ATTRIBUTES); file_exists = false;
        check_equal(cleartty_termio_enqueue_input(termio, (const uint8_t *)"q", 1u), CLEARTTY_OK);
        check_equal(cleartty_termio_last_status(termio), CLEARTTY_OK);
    }
}
