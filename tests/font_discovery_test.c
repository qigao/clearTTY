#include "font_queries_fixture.h"
#include <cleartty/font_discovery.h>
#include <cleartty/terminal.h>
#include <tinytest.h>
#include <file/fs.h>
#include <windows.h>
#include <string.h>
#include <limits.h>
#include "allocation_fixture.h"
#include "../src/font/ft_memory.h"

static const cleartty_font_axes no_axes = {0};

suite("Windows physical font discovery") {
    static cleartty_font_asset regular, bold, cjk;
    static cleartty_font *font, *other;
    static cleartty_terminal terminal;
    static cleartty_render_state state;
    before_each() {
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 40u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 40u), CLEARTTY_OK);
    }
    after_each() {
        cleartty_font_destroy(font); cleartty_font_destroy(other); font = other = NULL;
        cleartty_font_asset_destroy(&regular); cleartty_font_asset_destroy(&bold); cleartty_font_asset_destroy(&cjk);
        cleartty_render_state_destroy(&state); cleartty_terminal_destroy(&terminal);
    }
    it("discovers different real weights and preserves default selected-face output") {
        const cleartty_font_options options = {18u, 4096u, 4096u, 40u, true};
        cleartty_cell_text actual[40], expected[40];
        size_t copied, count, expected_count;
        check_equal(cleartty_font_asset_family(cleartty_heap_allocator(), vstr_from_cstr("cOnSoLaS"), 400u, &regular), CLEARTTY_OK);
        check_equal(cleartty_font_asset_family(cleartty_heap_allocator(), vstr_from_cstr("Consolas"), 700u, &bold), CLEARTTY_OK);
        check_equal(regular.weight, 400u); check_equal(bold.weight, 700u);
        check_true(regular.bytes.len != bold.bytes.len ||
            memcmp(regular.bytes.data, bold.bytes.data, regular.bytes.len) != 0);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), regular.bytes, &options, &font), CLEARTTY_OK);
        {
            const cleartty_font_source source = {regular.bytes, regular.face_index};
            check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source, &options, 1.0f, &no_axes, 0u, &other), CLEARTTY_OK);
        }
        cleartty_screen_put(&terminal.screen, 'M'); cleartty_screen_put(&terminal.screen, 'W');
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, expected, 40u, &expected_count), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(other, &state, 0u, actual, 40u, &count), CLEARTTY_OK);
        check_equal(count, expected_count);
        check_equal(memcmp(actual, expected, count * sizeof(*actual)), 0);
        check_equal(test_font_atlas(font).length, test_font_atlas(other).length);
        check_equal(memcmp(test_font_atlas(font).pixels, test_font_atlas(other).pixels,
            test_font_atlas(font).length), 0);
    }
    it("selects a nonzero TTC face and renders Chinese through the configured primary atlas") {
        const cleartty_font_options options = {18u, 4096u, 4096u, 40u, true};
        cleartty_cell_text cells[40];
        size_t copied, count;
        check_equal(cleartty_font_asset_family(cleartty_heap_allocator(), vstr_from_cstr("Consolas"), 400u, &regular), CLEARTTY_OK);
        check_equal(cleartty_font_asset_family(cleartty_heap_allocator(), vstr_from_cstr("Microsoft YaHei UI"), 400u, &cjk), CLEARTTY_OK);
        check_greater(cjk.face_index, 0u);
        {
            const cleartty_font_source primary = {cjk.bytes, cjk.face_index};
            check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), primary, &options, 1.0f, &no_axes, 0u, &font), CLEARTTY_OK);
        }
        cleartty_font_asset_destroy(&regular); cleartty_font_asset_destroy(&cjk);
        check_true(test_font_has_codepoint(font, 0x4e2du));
        cleartty_screen_put(&terminal.screen, 'A'); cleartty_screen_put(&terminal.screen, 0x4e2du);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 40u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)2u);
        check_equal(cells[0].atlas, (uint8_t)0u); check_equal(cells[1].atlas, (uint8_t)0u);
    }
    it("combines an explicit Nerd Font and installed CJK TTC without changing primary metrics") {
        const cleartty_font_options options = {16u,4096u,4096u,40u,true};
        check_equal(cleartty_font_asset_file(cleartty_heap_allocator(),CLEARTTY_CHAIN_PRIMARY_PATH,400u,&regular),CLEARTTY_OK);
        check_equal(cleartty_font_asset_family(cleartty_heap_allocator(),vstr_from_cstr("Microsoft YaHei UI"),400u,&cjk),CLEARTTY_OK);
        const cleartty_font_source faces[] = {{regular.bytes,regular.face_index},{cjk.bytes,cjk.face_index}};
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(),faces[0],&options,1.f,&no_axes,400u,&other),CLEARTTY_OK);
        check_false(test_font_has_codepoint(other,0x4e2du)); check_true(test_font_has_codepoint(other,0xf002u));
        check_equal(cleartty_font_create_chain(cleartty_heap_allocator(),faces,2u,&options,1.f,&no_axes,400u,&font),CLEARTTY_OK);
        cleartty_font_metrics a = test_font_metrics(other), b = test_font_metrics(font); check_equal(&a,&b,sizeof(a));
        check_true(test_font_has_codepoint(font,0x4e2du)); check_true(test_font_has_codepoint(font,0xf002u));
        const char text[] = "A\xe4\xb8\xad\xe6\x96\x87\xef\x80\x82";
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,sizeof(text)-1u),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[40];
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font,&state,0u,cells,40u,&count),CLEARTTY_OK); check_equal(count,(size_t)4u);
        check_equal(cells[1].grid_x,(uint16_t)1u); check_equal(cells[2].grid_x,(uint16_t)3u);
        check_equal(cells[3].grid_x,(uint16_t)5u);
    }
    it("accepts the installed Chinese family alias as UTF8") {
        check_equal(cleartty_font_asset_family(cleartty_heap_allocator(), vstr_from_cstr("\xe5\xbe\xae\xe8\xbd\xaf\xe9\x9b\x85\xe9\xbb\x91"),
            400u, &cjk), CLEARTTY_OK);
        check_true(cjk.bytes.len > 0u);
        check_equal(cjk.weight, 400u);
    }
    it("keeps explicit files limited to their own physical family faces") {
        char windows_path[MAX_PATH], path[MAX_PATH];
        UINT length = GetWindowsDirectoryA(windows_path, MAX_PATH);
        check_true(length > 0u && length < MAX_PATH);
        check_equal(fs_path_join(path, sizeof(path), windows_path, "Fonts/consola.ttf"), 0);
        check_equal(cleartty_font_asset_file(cleartty_heap_allocator(), path, 700u, &regular), CLEARTTY_INVALID_DATA);
        check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,700u,18u,&regular),CLEARTTY_INVALID_DATA);
        check_equal(regular.weight, 0u);
        check_equal(regular.face_index, 0u);
        check_equal(fs_path_join(path, sizeof(path), windows_path, "Fonts/msyh.ttc"), 0);
        check_equal(cleartty_font_asset_file(cleartty_heap_allocator(), path, 400u, &cjk), CLEARTTY_OK);
        check_equal(cleartty_font_asset_file_sized(cleartty_heap_allocator(), path,400u,18u,&regular),CLEARTTY_OK);
        check_equal(regular.face_index,cjk.face_index); check_equal(regular.weight,cjk.weight);
        check_equal(regular.bytes.len,cjk.bytes.len); check_equal(regular.bytes.data,cjk.bytes.data,cjk.bytes.len);
        check_equal(cjk.face_index, 0u);
    }
    it("rejects malformed scalar sequences NUL and controls before discovery") {
        const char nul[] = "Consolas\0suffix";
        const vstr cases[] = {vstr_from_cstr("\xc0\xaf"), vstr_from_cstr("\xed\xa0\x80"),
            vstr_from_cstr("\xf0\x9f"), vstr_from_cstr("Consolas\n"), vstr_from_cstr("\xc2\x85"),
            vstr_from_buf(nul, sizeof(nul) - 1u)};
        size_t index;
        for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index) {
            check_equal(cleartty_font_asset_family(cleartty_heap_allocator(), cases[index], 400u, &regular), CLEARTTY_INVALID_DATA);
            check_null(regular.bytes.data);
        }
        check_equal(cleartty_font_asset_family(cleartty_heap_allocator(), vstr_from_cstr("12345678901234567890123456789012"), 400u, &regular),
            CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_font_asset_family(cleartty_heap_allocator(), vstr_from_cstr("ClearTTY nonexistent family 7"), 400u, &regular), CLEARTTY_INVALID_DATA);
        check_equal(cleartty_font_asset_family(cleartty_heap_allocator(), vstr_from_cstr("Consolas"), 99u, &regular), CLEARTTY_INVALID_ARGUMENT);
    }
    it("admits a variable family without requiring its default OS2 weight to equal a GDI instance") {
        const cleartty_font_options options = {18u, 4096u, 4096u, 40u, true};
        
        cleartty_font_axes variations = {0};
        check_equal(cleartty_font_asset_family(cleartty_heap_allocator(), vstr_from_cstr("Bahnschrift"), 700u, &regular), CLEARTTY_OK);
        check_equal(cleartty_font_axes_parse(vstr_from_cstr("wght:650,wdth:85"), &variations), CLEARTTY_OK);
        const cleartty_font_source source = {regular.bytes, regular.face_index};
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source, &options, 1.0f, &variations, 0u, &font), CLEARTTY_OK);
        check_not_null(font);
    }
    it("rejects replacing a live asset and releases it idempotently") {
        const char *identity;
        check_equal(cleartty_font_asset_family(cleartty_heap_allocator(), vstr_from_cstr("Consolas"), 400u, &regular), CLEARTTY_OK);
        identity = regular.bytes.data;
        check_equal(cleartty_font_asset_family(cleartty_heap_allocator(), vstr_from_cstr("Consolas"), 700u, &regular), CLEARTTY_INVALID_STATE);
        check_true(regular.bytes.data == identity);
        cleartty_font_asset_destroy(&regular); cleartty_font_asset_destroy(&regular);
        check_null(regular.bytes.data); check_equal(regular.face_index, 0u); check_equal(regular.weight, 0u);
    }
    it("rejects missing collection indices without publishing partial owners") {
        const cleartty_font_options options = {18u, 4096u, 4096u, 40u, true};
        cleartty_font_source source;
        check_equal(cleartty_font_asset_family(cleartty_heap_allocator(), vstr_from_cstr("Consolas"), 400u, &regular), CLEARTTY_OK);
        source = (cleartty_font_source){regular.bytes, 256u};
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source, &options, 1.0f, &no_axes, 0u, &font), CLEARTTY_INVALID_ARGUMENT);
        check_null(font);
        source.face_index = 255u;
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), source, &options, 1.0f, &no_axes, 0u, &font), CLEARTTY_INVALID_DATA);
        check_null(font);
    }
}

static cleartty_status selected_asset(unsigned kind, stl_allocator allocator, const char *path, cleartty_font_asset *out) {
    if (kind == 0u) return cleartty_font_asset_file(allocator, path, 400u, out);
    if (kind == 1u) return cleartty_font_asset_file_sized(allocator, path, 400u, 18u, out);
    return cleartty_font_asset_family(allocator, vstr_from_cstr("Consolas"), 400u, out);
}
suite("selected font discovery allocation") {
    static allocation_probe probe;
    static cleartty_font_asset asset,moved;
    static char path[MAX_PATH];
    static ft_memory_owner memory;
    static void *retained, *candidate;
    before_each() {
        probe = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        ft_memory_init(&memory, allocation_probe_allocator(&probe));
        char windows_path[MAX_PATH]; UINT length = GetWindowsDirectoryA(windows_path, MAX_PATH);
        check_true(length > 0u && length < MAX_PATH);
        check_equal(fs_path_join(path, sizeof(path), windows_path, "Fonts/consola.ttf"), 0);
    }
    after_each() {
        ft_free(&memory.memory, candidate); candidate = NULL;
        ft_free(&memory.memory, retained); retained = NULL;
        check_equal(memory.bytes, (size_t)0u);
        cleartty_font_asset_destroy(&asset); cleartty_font_asset_destroy(&moved);
        check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
    }
    it("rejects absent allocation before file family or face selection") {
        stl_allocator absent = {0};
        for (unsigned kind = 0u; kind < 3u; ++kind) {
            check_equal(selected_asset(kind, absent, path, &asset), CLEARTTY_INVALID_ARGUMENT);
            check_null(asset.bytes.data); check_equal(asset.face_index, UINT32_C(0)); check_equal(asset.weight, UINT32_C(0));
        }
        check_equal(probe.calls, (size_t)0u);
    }
    for (unsigned kind = 0u; kind < 3u; ++kind) {
    it("releases scratch and retains only exact selected asset bytes kind=%u", kind) {
        stl_allocator allocator = allocation_probe_allocator(&probe);
        check_equal(selected_asset(kind, allocator, path, &asset), CLEARTTY_OK);
        allocator = (stl_allocator){0}; check_null(allocator.allocate);
        check_greater(probe.calls, (size_t)1u); check_greater(probe.peak, (size_t)0u);
        check_equal(probe.used,asset.bytes.len+1u); check_equal(probe.live,(size_t)1u);
        check_true(asset.allocator.context==&probe); check_true(asset.allocator.deallocate==allocation_probe_deallocate);
        check_equal(asset.bytes.data[asset.bytes.len],'\0');
        check_not_null(asset.bytes.data); check_greater(asset.bytes.len, (size_t)0u); check_equal(asset.weight, UINT32_C(400));
    }
    it("moves selected asset ownership without retaining the local descriptor kind=%u",kind) {
        stl_allocator allocator=allocation_probe_allocator(&probe);
        check_equal(selected_asset(kind,allocator,path,&asset),CLEARTTY_OK);
        allocator=(stl_allocator){0}; check_null(allocator.allocate);
        const char *identity=asset.bytes.data; size_t length=asset.bytes.len;
        moved=asset; asset=(cleartty_font_asset){0}; cleartty_font_asset_destroy(&asset);
        check_true(moved.bytes.data==identity); check_equal(probe.used,length+1u); check_equal(probe.live,(size_t)1u);
        check_equal(moved.bytes.data[length],'\0');
        cleartty_font_asset_destroy(&moved); check_equal(probe.used,(size_t)0u); check_equal(probe.live,(size_t)0u);
        check_null(moved.bytes.data); check_equal(moved.bytes.len,(size_t)0u);
        check_null(moved.allocator.context); check_null(moved.allocator.allocate); check_null(moved.allocator.deallocate);
        cleartty_font_asset_destroy(&moved);
    }
    for (unsigned field=0u;field<7u;++field) {
    it("rejects every nonempty output field before discovery kind=%u field=%u",kind,field) {
        cleartty_font_asset occupied={0};
        if (field==0u) occupied.bytes.data=(const char *)(uintptr_t)1u;
        else if (field==1u) occupied.bytes.len=1u;
        else if (field==2u) occupied.allocator.context=&probe;
        else if (field==3u) occupied.allocator.allocate=allocation_probe_allocate;
        else if (field==4u) occupied.allocator.deallocate=allocation_probe_deallocate;
        else if (field==5u) occupied.face_index=1u;
        else occupied.weight=400u;
        cleartty_font_asset before=occupied;
        check_equal(selected_asset(kind,allocation_probe_allocator(&probe),path,&occupied),CLEARTTY_INVALID_STATE);
        check_true(occupied.bytes.data==before.bytes.data); check_equal(occupied.bytes.len,before.bytes.len);
        check_true(occupied.allocator.context==before.allocator.context);
        check_true(occupied.allocator.allocate==before.allocator.allocate); check_true(occupied.allocator.deallocate==before.allocator.deallocate);
        check_equal(occupied.face_index,before.face_index); check_equal(occupied.weight,before.weight); check_equal(probe.calls,(size_t)0u);
    }
    }
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    it("propagates every path name-table module and face allocation rejection kind=%u capacity=%u", kind, capacity) {
        stl_allocator allocator = allocation_probe_allocator(&probe);
        check_equal(selected_asset(kind, allocator, path, &asset), CLEARTTY_OK);
        size_t count = probe.calls; check_greater(count, (size_t)1u); cleartty_font_asset_destroy(&asset);
        for (size_t i = 1u; i <= count; ++i) {
            probe = (allocation_probe){.limit = SIZE_MAX, .fail_at = i,
                .failure = capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY};
            check_equal(selected_asset(kind, allocator, path, &asset), capacity != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
            check_equal(probe.calls, i);
            check_null(asset.bytes.data); check_equal(asset.weight, UINT32_C(0)); check_equal(asset.face_index, UINT32_C(0));
            check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
        }
    }
    }
    it("admits exact discovery peak and rejects one byte less kind=%u", kind) {
        stl_allocator allocator = allocation_probe_allocator(&probe);
        check_equal(selected_asset(kind, allocator, path, &asset), CLEARTTY_OK);
        size_t peak = probe.peak; cleartty_font_asset_destroy(&asset);
        probe = (allocation_probe){.limit = peak};
        check_equal(selected_asset(kind, allocator, path, &asset), CLEARTTY_OK);
        check_equal(probe.peak, peak); cleartty_font_asset_destroy(&asset);
        probe = (allocation_probe){.limit = peak-1u};
        check_equal(selected_asset(kind, allocator, path, &asset), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(asset.bytes.data); check_equal(probe.used, (size_t)0u);
    }
    }
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    it("preserves the original FT block on rejected realloc and stops later admission capacity=%u", capacity) {
        retained = memory.memory.alloc(&memory.memory, 16); check_not_null(retained); memset(retained, 0x5a, 16u);
        size_t bytes = probe.used, calls = probe.calls;
        probe.fail_at = calls+1u; probe.failure = capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY;
        candidate = memory.memory.realloc(&memory.memory, 16, 32, retained); check_null(candidate);
        check_equal(memory.failure, capacity != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
        check_equal(probe.used, bytes); check_equal(memory.bytes, bytes);
        for (size_t i = 0u; i < 16u; ++i) check_equal(((uint8_t *)retained)[i], (uint8_t)0x5a);
        check_null(memory.memory.alloc(&memory.memory, 4)); check_equal(probe.calls, calls+1u);
    }
    }
    it("copies retained bytes through FT growth and charges old plus candidate overlap") {
        retained = memory.memory.alloc(&memory.memory, 16); check_not_null(retained); memset(retained, 0x5a, 16u);
        candidate = memory.memory.realloc(&memory.memory, 16, 32, retained); check_not_null(candidate); retained = NULL;
        check_equal(probe.live, (size_t)1u); check_equal(memory.bytes, probe.used); check_greater(probe.peak, probe.used);
        for (size_t i = 0u; i < 16u; ++i) check_equal(((uint8_t *)candidate)[i], (uint8_t)0x5a);
        retained = memory.memory.realloc(&memory.memory, 32, 8, candidate); check_not_null(retained); candidate = NULL;
        for (size_t i = 0u; i < 8u; ++i) check_equal(((uint8_t *)retained)[i], (uint8_t)0x5a);
        void *empty = memory.memory.realloc(&memory.memory, 8, 0, retained); retained = NULL;
        check_null(empty); check_equal(memory.bytes, (size_t)0u); check_equal(probe.used, (size_t)0u);
    }
    it("rejects FT domain overflow before invoking the selected allocator") {
        retained = memory.memory.alloc(&memory.memory, LONG_MAX); check_null(retained);
        check_equal(memory.failure, CLEARTTY_CAPACITY_EXCEEDED); check_equal(probe.calls, (size_t)0u);
    }
}
