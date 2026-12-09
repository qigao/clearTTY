#include <cleartty/pty.h>
#include "allocation_fixture.h"
#include <tinytest.h>

#include <stdbool.h>
#include <string.h>
#include <windows.h>
#include <wchar.h>
#include <core/fmt.h>

static bool contains_bytes(const uint8_t *haystack, size_t haystack_length,
                           const char *needle) {
    size_t needle_length = strlen(needle);
    size_t index;
    if (needle_length > haystack_length) return false;
    for (index = 0u; index <= haystack_length - needle_length; ++index) {
        if (memcmp(haystack + index, needle, needle_length) == 0) return true;
    }
    return false;
}

static cleartty_status read_until(cleartty_pty *pty, uint8_t *buffer, size_t capacity,
                             const char *needle, size_t *out_length) {
    size_t used = 0u;
    while (used < capacity) {
        size_t read_count = 0u;
        cleartty_status status = cleartty_pty_read(pty, buffer + used, capacity - used,
                                         &read_count);
        if (status != CLEARTTY_OK) return status;
        used += read_count;
        if (contains_bytes(buffer, used, needle)) {
            *out_length = used;
            return CLEARTTY_OK;
        }
    }
    *out_length = used;
    return CLEARTTY_CAPACITY_EXCEEDED;
}

suite("selected native PTY storage") {
    static allocation_probe memory;
    static cleartty_pty *owner;
    before_each() { memory = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY}; owner = NULL; }
    after_each() {
        cleartty_pty_destroy(owner); owner = NULL;
        check_equal(memory.used, (size_t)0u); check_equal(memory.live, (size_t)0u);
    }
    it("requires an explicit complete allocator before starting native construction") {
        stl_allocator invalid = {0};
        check_equal(cleartty_pty_create(invalid, 80u, 24u, vstr_from_cstr("cmd.exe /d"), &owner), CLEARTTY_INVALID_ARGUMENT);
        check_null(owner); check_equal(memory.calls, (size_t)0u);
    }
    for (unsigned directory = 0u; directory < 2u; ++directory) {
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    for (size_t failure = 1u; failure <= (directory != 0u ? 4u : 3u); ++failure) {
    it("releases launch scratch and owner after selected failure directory=%u capacity=%u point=%zu", directory, capacity, failure) {
        cleartty_pty_launch_options options = {80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""),
            vstr_from_cstr(directory != 0u ? "C:/" : "")};
        memory.fail_at = failure; memory.failure = capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY;
        check_equal(cleartty_pty_launch(allocation_probe_allocator(&memory), &options, &owner),
            capacity != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
        check_equal(memory.calls, failure); check_null(owner); check_equal(memory.used, (size_t)0u);
    }
    }
    }
    it("retains only copied-allocator metadata after launch and releases it after close directory=%u", directory) {
        stl_allocator selected = allocation_probe_allocator(&memory);
        cleartty_pty_launch_options options = {80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""),
            vstr_from_cstr(directory != 0u ? "C:/" : "")};
        check_equal(cleartty_pty_launch(selected, &options, &owner), CLEARTTY_OK);
        selected = (stl_allocator){0};
        check_equal(memory.calls, directory != 0u ? (size_t)4u : (size_t)3u);
        check_equal(memory.live, (size_t)1u); check_greater(memory.peak, memory.used);
        uint8_t output[1024]; size_t length;
        check_equal(read_until(owner, output, sizeof(output), "cleartty-ready", &length), CLEARTTY_OK);
        check_equal(cleartty_pty_close(owner), CLEARTTY_OK); check_equal(memory.live, (size_t)1u);
        cleartty_pty_destroy(owner); owner = NULL; check_equal(memory.used, (size_t)0u);
    }
    }
    it("releases admitted buffers when CreateProcess rejects the configured command") {
        check_equal(cleartty_pty_create(allocation_probe_allocator(&memory), 80u, 24u,
            vstr_from_cstr("cleartty-no-such-program-7a6d2f.exe"), &owner), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(memory.calls, (size_t)3u); check_null(owner); check_equal(memory.used, (size_t)0u);
    }
    it("releases the converted command if the configured directory encoding is invalid") {
        const char bad[] = "\xc3\x28";
        cleartty_pty_launch_options options = {80u, 24u, vstr_from_cstr("cmd.exe /d"), vstr_from_buf(bad, sizeof(bad)-1u)};
        check_equal(cleartty_pty_launch(allocation_probe_allocator(&memory), &options, &owner), CLEARTTY_INVALID_DATA);
        check_equal(memory.calls, (size_t)1u); check_null(owner); check_equal(memory.used, (size_t)0u);
    }
}

suite("Win32 ConPTY adapter") {
    static cleartty_pty *owned_pty;
    static cleartty_pty *second_pty;
    static wchar_t owned_directory[1024];
    static bool directory_created;
    static tstr launch_text;

    after_each() {
        cleartty_pty_destroy(owned_pty);
        owned_pty = NULL;
        cleartty_pty_destroy(second_pty); second_pty = NULL;
        if (directory_created) { check_true(RemoveDirectoryW(owned_directory) != 0); directory_created = false; }
        tstr_free(launch_text); launch_text = NULL;
    }

    for (unsigned local=0u;local<2u;++local) {
    it("checks system Console API Unicode input from local and PTY producers local=%u",local) {
        launch_text=tstr_format("\"{}\" --unicode-input-{}",CLEARTTY_PTY_CHILD_PATH,local!=0u?"local":"transport");
        check_not_null(launch_text);
        check_equal(cleartty_pty_create(cleartty_heap_allocator(),80u,12u,tstr_to_v(launch_text),&owned_pty),CLEARTTY_OK);
        uint8_t output[4096]; size_t length,written; uint32_t code;
        check_equal(read_until(owned_pty,output,sizeof(output),"unicode-api-ready",&length),CLEARTTY_OK);
        const char *first=local!=0u?"a":"a\xe4\xb8\xad\xf0\x9f\x98\x80Z";
        check_equal(cleartty_pty_write(owned_pty,(const uint8_t *)first,strlen(first),&written),CLEARTTY_OK);
        check_equal(written,strlen(first));
        check_equal(read_until(owned_pty,output,sizeof(output),"unicode-wide-ok",&length),CLEARTTY_OK);
        const char *second=local!=0u?"b":"b\xe4\xb8\xad\xf0\x9f\x98\x80Z";
        check_equal(cleartty_pty_write(owned_pty,(const uint8_t *)second,strlen(second),&written),CLEARTTY_OK);
        check_equal(written,strlen(second));
        check_equal(read_until(owned_pty,output,sizeof(output),"unicode-api-complete",&length),CLEARTTY_OK);
        /* ReadConsoleW must preserve the exact pair above. The system host
         * can also split the surrogate pair into two U+FFFD in ReadFile. */
        check_true(contains_bytes(output,length,"unicode-byte-result:e4b8adf09f98805a") ||
                   contains_bytes(output,length,"unicode-byte-result:e4b8adefbfbdefbfbd5a"));
        check_equal(cleartty_pty_wait(owned_pty,2000u,&code),CLEARTTY_OK); check_equal(code,(uint32_t)0u);
    }
    }

    it("starts independent processes in exact Unicode directories without changing the parent directory") {
        wchar_t original[1024], windows_directory[1024]; char directory[4096], other_directory[4096];
        check_true(GetCurrentDirectoryW(1024u, original) > 0u);
        DWORD prefix = GetTempPathW(1024u, owned_directory); check_true(prefix > 0u && prefix < 900u);
        launch_text = tstr_format("cleartty-cwd-{}-{}-\xe4\xb8\xad\xe6\x96\x87", GetCurrentProcessId(), GetTickCount64()); check_not_null(launch_text);
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, launch_text, -1, owned_directory + prefix, (int)(1024u-prefix)) > 0);
        check_true(CreateDirectoryW(owned_directory, NULL) != 0); directory_created = true;
        check_true(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, owned_directory, -1, directory, sizeof(directory), NULL, NULL) > 0);
        check_true(GetWindowsDirectoryW(windows_directory, 1024u) > 0u);
        check_true(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, windows_directory, -1, other_directory, sizeof(other_directory), NULL, NULL) > 0);
        cleartty_pty_launch_options options = {1024u, 4u, vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --directory-session"), vstr_from_cstr(directory)};
        check_equal(cleartty_pty_launch(cleartty_heap_allocator(), &options, &owned_pty), CLEARTTY_OK);
        options.directory = vstr_from_cstr(other_directory);
        check_equal(cleartty_pty_launch(cleartty_heap_allocator(), &options, &second_pty), CLEARTTY_OK);
        uint8_t output[16384]; size_t length;
        check_equal(read_until(owned_pty, output, sizeof(output), "cleartty-directory-ready", &length), CLEARTTY_OK);
        check_true(contains_bytes(output, length, directory));
        check_equal(read_until(second_pty, output, sizeof(output), "cleartty-directory-ready", &length), CLEARTTY_OK);
        check_true(contains_bytes(output, length, other_directory));
        wchar_t after[1024]; check_true(GetCurrentDirectoryW(1024u, after) > 0u);
        check_equal(wcscmp(original, after), 0);
        size_t written; uint32_t code;
        check_equal(cleartty_pty_write(owned_pty, (const uint8_t *)"z", 1u, &written), CLEARTTY_OK);
        check_equal(cleartty_pty_write(second_pty, (const uint8_t *)"z", 1u, &written), CLEARTTY_OK);
        check_equal(cleartty_pty_wait(owned_pty, 5000u, &code), CLEARTTY_OK); check_equal(code, 0u);
        check_equal(cleartty_pty_wait(second_pty, 5000u, &code), CLEARTTY_OK); check_equal(code, 0u);
    }
    for (unsigned target = 0u; target < 2u; ++target) {
    it("rejects embedded NUL malformed UTF-8 and excessive native strings before creating a process target=%u", target) {
        const char nul[] = "cmd.exe\0ignored", bad[] = "\xc3\x28";
        const vstr cases[] = {vstr_from_buf(nul, sizeof(nul)-1u), vstr_from_buf(bad, sizeof(bad)-1u)};
        cleartty_pty_launch_options options = {80u, 24u, vstr_from_cstr("cmd.exe /d"), vstr_from_cstr("C:/")};
        for (size_t i = 0u; i < sizeof(cases)/sizeof(*cases); ++i) {
            if (target == 0u) options.command_line = cases[i]; else options.directory = cases[i];
            check_equal(cleartty_pty_launch(cleartty_heap_allocator(), &options, &owned_pty), CLEARTTY_INVALID_DATA); check_null(owned_pty);
        }
        launch_text = tstr_new_len(NULL, 32767u); check_not_null(launch_text); memset(launch_text, 'a', 32767u);
        options.command_line = target == 0u ? tstr_to_v(launch_text) : vstr_from_cstr("cmd.exe /d");
        options.directory = target != 0u ? tstr_to_v(launch_text) : vstr_from_cstr("C:/");
        check_equal(cleartty_pty_launch(cleartty_heap_allocator(), &options, &owned_pty), CLEARTTY_CAPACITY_EXCEEDED); check_null(owned_pty);
    }
    }
    it("propagates a missing explicit directory and preserves output on invalid launch arguments") {
        cleartty_pty_launch_options options = {80u, 24u, vstr_from_cstr("cmd.exe /d"), vstr_from_cstr("C:/cleartty-directory-does-not-exist-20261030")};
        check_equal(cleartty_pty_launch(cleartty_heap_allocator(), &options, &owned_pty), CLEARTTY_DEPENDENCY_ERROR); check_null(owned_pty);
        cleartty_pty *sentinel = (cleartty_pty *)(uintptr_t)1u;
        check_equal(cleartty_pty_launch(cleartty_heap_allocator(), NULL, &sentinel), CLEARTTY_INVALID_ARGUMENT); check_true(sentinel == (cleartty_pty *)(uintptr_t)1u);
        options.directory.data = NULL; options.directory.len = 1u;
        check_equal(cleartty_pty_launch(cleartty_heap_allocator(), &options, &sentinel), CLEARTTY_INVALID_ARGUMENT); check_true(sentinel == (cleartty_pty *)(uintptr_t)1u);
    }

    it("rejects invalid creation inputs without publishing an object") {
        static const uint8_t invalid_utf8[] = {UINT8_C(0xc3), UINT8_C(0x28)};
        cleartty_pty *pty = (cleartty_pty *)(uintptr_t)1u;
        check_equal(cleartty_pty_create(cleartty_heap_allocator(), 0u, 24u, vstr_from_cstr("cmd.exe"), &pty),
                    CLEARTTY_INVALID_ARGUMENT);
        check_true(pty == (cleartty_pty *)(uintptr_t)1u);
        check_equal(cleartty_pty_create(cleartty_heap_allocator(), 80u, 24u, vstr_from_cstr(""), &pty),
                    CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_pty_create(cleartty_heap_allocator(), 80u, 24u,
                    vstr_from_buf((const char *)invalid_utf8,
                                  sizeof(invalid_utf8)), &pty),
                    CLEARTTY_INVALID_DATA);
        check_true(pty == NULL);
    }

    it("exchanges bytes, resizes, closes input, and waits for exit") {
        static const char input[] = "marker\r";
        uint8_t output[4096];
        cleartty_pty *pty = NULL;
        size_t written = 0u;
        size_t read_count = 0u;
        uint32_t exit_code = UINT32_MAX;
        cleartty_status status = cleartty_pty_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &pty);

        check_equal(status, CLEARTTY_OK);
        check_not_null(pty);
        if (status != CLEARTTY_OK || pty == NULL) return;
        status = read_until(pty, output, sizeof(output), "cleartty-ready",
                            &read_count);
        check_equal(status, CLEARTTY_OK);
        if (status != CLEARTTY_OK) {
            cleartty_pty_destroy(pty);
            return;
        }
        check_equal(cleartty_pty_wait(pty, 0u, &exit_code), CLEARTTY_TIMEOUT);
        check_equal(exit_code, UINT32_MAX);
        check_equal(cleartty_pty_resize(pty, 100u, 30u), CLEARTTY_OK);
        status = cleartty_pty_write(pty, (const uint8_t *)input,
                               sizeof(input) - 1u, &written);
        check_equal(status, CLEARTTY_OK);
        check_equal(written, sizeof(input) - 1u);
        status = cleartty_pty_wait(pty, 5000u, &exit_code);
        check_equal(status, CLEARTTY_OK);
        check_equal(exit_code, 0u);
        check_equal(cleartty_pty_close_input(pty), CLEARTTY_OK);
        status = read_until(pty, output, sizeof(output),
                            "cleartty-write:marker", &read_count);
        check_equal(status, CLEARTTY_OK);

        cleartty_pty_destroy(pty);
    }

    it("reports a missing executable instead of publishing a failed process") {
        check_equal(cleartty_pty_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("cleartty-test-executable-does-not-exist.exe"), &owned_pty),
            CLEARTTY_DEPENDENCY_ERROR);
        check_null(owned_pty);
    }

    it("terminates the owned process when closing a live console session") {
        uint8_t output[4096];
        size_t length = 0u;
        uint32_t exit_code = UINT32_MAX;
        check_equal(cleartty_pty_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &owned_pty), CLEARTTY_OK);
        check_equal(read_until(owned_pty, output, sizeof(output),
                                "cleartty-ready", &length), CLEARTTY_OK);
        check_equal(cleartty_pty_wait(owned_pty, 0u, &exit_code), CLEARTTY_TIMEOUT);
        check_equal(cleartty_pty_close(owned_pty), CLEARTTY_OK);
        check_equal(cleartty_pty_wait(owned_pty, 5000u, &exit_code), CLEARTTY_OK);
        check_not_equal(exit_code, (uint32_t)259u); /* STILL_ACTIVE */
        check_equal(cleartty_pty_close(owned_pty), CLEARTTY_OK);
    }
}
