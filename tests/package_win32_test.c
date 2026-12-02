#include "../src/platform/win32/file_win32.h"
#include <tinytest.h>
#include <fmt.h>
#include <cmeta_crypto.h>
#include <windows.h>
#include <dbghelp.h>
#include <delayimp.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static tstr package_directory, package_bin, package_command;
static gty_win32_file package_image_bytes;
static void *package_image;
static size_t package_image_size;
static bool package_created;
static wchar_t package_wide[4096];
typedef struct package_error_window { DWORD pid; bool observed; } package_error_window;
static BOOL CALLBACK package_close_error(HWND window, LPARAM context) {
    package_error_window *search = (package_error_window *)context; DWORD pid;
    (void)GetWindowThreadProcessId(window, &pid);
    if (pid != search->pid) return TRUE;
    wchar_t name[32], title[128];
    if (GetClassNameW(window, name, 32) > 0 && wcscmp(name, L"#32770") == 0 &&
        GetWindowTextW(window, title, 128) > 0 && wcscmp(title, L"ClearTTY could not start") == 0) {
        search->observed = true; (void)PostMessageW(window, WM_CLOSE, 0u, 0u);
    }
    return TRUE;
}
/* Every child is suspended until admitted to this fixture's kill-on-close job.
 * No command shell, global environment mutation or unrelated window control. */
static bool package_run(const char *command, const wchar_t *directory, wchar_t *environment,
    DWORD *exit_code, bool *error_observed) {
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, command, -1, NULL, 0);
    if (count <= 0) return false;
    wchar_t *wide = malloc((size_t)count*sizeof(*wide));
    if (wide == NULL) return false;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, command, -1, wide, count) != count) { free(wide); return false; }
    HANDLE job = CreateJobObjectW(NULL, NULL); PROCESS_INFORMATION child = {0};
    HANDLE output = NULL, errors = NULL, input = INVALID_HANDLE_VALUE;
    bool success = false;
    if (job == NULL) { free(wide); return false; }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {0}; limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) goto cleanup;
    HANDLE self = GetCurrentProcess();
    if (!DuplicateHandle(self, GetStdHandle(STD_OUTPUT_HANDLE), self, &output, 0u, TRUE, DUPLICATE_SAME_ACCESS) ||
        !DuplicateHandle(self, GetStdHandle(STD_ERROR_HANDLE), self, &errors, 0u, TRUE, DUPLICATE_SAME_ACCESS)) goto cleanup;
    SECURITY_ATTRIBUTES attributes = {sizeof(attributes), NULL, TRUE};
    input = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &attributes, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (input == INVALID_HANDLE_VALUE) goto cleanup;
    STARTUPINFOW startup = {0}; startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES; startup.wShowWindow = SW_HIDE;
    startup.hStdInput = input; startup.hStdOutput = output; startup.hStdError = errors;
    if (!CreateProcessW(NULL, wide, NULL, NULL, TRUE, CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW,
        environment, directory, &startup, &child)) goto cleanup;
    if (!AssignProcessToJobObject(job, child.hProcess)) { (void)TerminateProcess(child.hProcess, 1u); goto cleanup; }
    if (ResumeThread(child.hThread) == (DWORD)-1) goto cleanup;
    package_error_window error = {child.dwProcessId, false}; ULONGLONG deadline = GetTickCount64()+10000u;
    for (;;) {
        DWORD waited = WaitForSingleObject(child.hProcess, 20u);
        if (waited == WAIT_OBJECT_0) { success = GetExitCodeProcess(child.hProcess, exit_code) != 0; break; }
        if (waited != WAIT_TIMEOUT || GetTickCount64() >= deadline) break;
        if (error_observed != NULL && !EnumWindows(package_close_error, (LPARAM)&error)) break;
    }
    if (error_observed != NULL) *error_observed = error.observed;
cleanup:
    if (!CloseHandle(job)) success = false;
    if (child.hProcess != NULL) {
        if (WaitForSingleObject(child.hProcess, 3000u) != WAIT_OBJECT_0) success = false;
        if (!CloseHandle(child.hProcess)) success = false;
    }
    if (child.hThread != NULL && !CloseHandle(child.hThread)) success = false;
    if (input != INVALID_HANDLE_VALUE && !CloseHandle(input)) success = false;
    if (output != NULL && !CloseHandle(output)) success = false;
    if (errors != NULL && !CloseHandle(errors)) success = false;
    free(wide); return success;
}
static bool package_exists(const char *path) {
    wchar_t wide[4096];
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, 4096) <= 0) return false;
    DWORD attributes = GetFileAttributesW(wide);
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0u;
}
static bool package_os_import(const char *name) {
    if (_strnicmp(name, "api-ms-win-", 11u) == 0 || _strnicmp(name, "ext-ms-win-", 11u) == 0) return true;
    /* OS DLLs are explicit; a newly introduced vendor dependency must be
     * packaged rather than accepted from the SDK PATH or this host's loader. */
    static const char *const names[] = {"kernel32.dll", "kernelbase.dll", "ntdll.dll", "user32.dll", "gdi32.dll",
        "advapi32.dll", "shell32.dll", "shlwapi.dll", "ole32.dll", "oleaut32.dll", "comctl32.dll", "comdlg32.dll",
        "imm32.dll", "opengl32.dll", "ws2_32.dll", "bcrypt.dll", "crypt32.dll", "secur32.dll", "ncrypt.dll",
        "iphlpapi.dll", "dnsapi.dll", "normaliz.dll", "msvcrt.dll", "version.dll", "userenv.dll", "winmm.dll",
        "powrprof.dll", "wtsapi32.dll", "dwmapi.dll", "uxtheme.dll", "propsys.dll", "usp10.dll", "d2d1.dll",
        "dwrite.dll", "dxgi.dll", "d3d11.dll", "d3dcompiler_47.dll", "icu.dll", "ktmw32.dll", "ucrtbase.dll"};
    for (size_t i = 0u; i < sizeof(names)/sizeof(*names); ++i) if (_stricmp(name, names[i]) == 0) return true;
    return false;
}
static void package_import_name(PIMAGE_NT_HEADERS nt, DWORD rva) {
    const char *name = ImageRvaToVa(nt, package_image, rva, NULL); check_not_null(name);
    uintptr_t offset = (uintptr_t)name-(uintptr_t)package_image;
    check_less(offset, (uintptr_t)package_image_size);
    size_t remaining = package_image_size-(size_t)offset;
    size_t length = strnlen(name, remaining);
    check_true(length > 0u && length < remaining && length < MAX_PATH);
    check_null(strchr(name, '/')); check_null(strchr(name, '\\')); check_null(strchr(name, ':'));
    if (!package_os_import(name)) {
        tstr target = tstr_format("{}/{}", package_bin, name); check_not_null(target);
        bool exists = package_exists(target); tstr_free(target);
        info("Missing packaged import: %s", name); check_true(exists);
    }
}
static void package_check_imports(const char *path) {
    info("Inspecting packaged image: %s", path);
    check_equal(gty_win32_read_file(gty_heap_allocator(), path, 64u*1024u*1024u, &package_image_bytes), GTY_OK);
    /* DbgHelp consumes a native image base. A tstr is a byte view with no
     * native image-base alignment contract; admit aligned storage first. */
    package_image_size = package_image_bytes.bytes.len;
    package_image = malloc(package_image_size); check_not_null(package_image);
    memcpy(package_image, package_image_bytes.bytes.data, package_image_size);
    gty_win32_file_destroy(&package_image_bytes);
    PIMAGE_NT_HEADERS nt = ImageNtHeader(package_image); check_not_null(nt);
    check_equal(nt->OptionalHeader.Magic, (WORD)IMAGE_NT_OPTIONAL_HDR64_MAGIC);
    ULONG size = 0u;
    const IMAGE_IMPORT_DESCRIPTOR *imports = ImageDirectoryEntryToData(package_image, FALSE, IMAGE_DIRECTORY_ENTRY_IMPORT, &size);
    if (nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress != 0u) check_not_null(imports);
    if (imports != NULL) {
        size_t count = size/sizeof(*imports); bool ended = false;
        for (size_t i = 0u; i < count; ++i) {
            if (imports[i].Name == 0u) { ended = true; break; }
            package_import_name(nt, imports[i].Name);
        }
        check_true(ended);
    }
    const ImgDelayDescr *delayed = ImageDirectoryEntryToData(package_image, FALSE, IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT, &size);
    if (nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].VirtualAddress != 0u) check_not_null(delayed);
    if (delayed != NULL) {
        size_t count = size/sizeof(*delayed); bool ended = false;
        for (size_t i = 0u; i < count; ++i) {
            if (delayed[i].rvaDLLName == 0u) { ended = true; break; }
            check_true((delayed[i].grAttrs & dlattrRva) != 0u);
            package_import_name(nt, delayed[i].rvaDLLName);
        }
        check_true(ended);
    }
    free(package_image); package_image = NULL; package_image_size = 0u;
}

suite("standalone Windows release archive") {
    static tstr root, target;
    static HANDLE config, enumeration;
    static wchar_t parent[4096], environment[4096];
    before_each() {
        config = INVALID_HANDLE_VALUE; enumeration = INVALID_HANDLE_VALUE;
        package_directory = tstr_format(CLEARTTY_TEST_DUMP_DIR "/portable-\xe4\xb8\xad-{}-{}", GetCurrentProcessId(), GetTickCount64());
        check_not_null(package_directory);
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, package_directory, -1, package_wide, 4096) > 0);
        /* Prove the final cleanup target is a child of the intended workspace
         * directory before taking exclusive ownership with CreateDirectory. */
        DWORD n = GetFullPathNameW(CLEARTTY_TEST_DUMP_DIR_W, 4096u, parent, NULL); check_true(n > 0u && n < 4096u);
        wchar_t resolved[4096]; n = GetFullPathNameW(package_wide, 4096u, resolved, NULL); check_true(n > 0u && n < 4096u);
        size_t prefix = wcslen(parent);
        check_equal(_wcsnicmp(resolved, parent, prefix), 0); check_equal(resolved[prefix], L'\\');
        check_true(CreateDirectoryW(package_wide, NULL) != 0); package_created = true;
#ifdef CLEARTTY_SLATE_PACKAGE
        package_command = tstr_format("slate fs unpack \"{}\" .", CLEARTTY_PACKAGE_ARCHIVE);
#else
        package_command = tstr_format("\"{}\" -E tar xf \"{}\"", CLEARTTY_CMAKE_PATH, CLEARTTY_PACKAGE_ARCHIVE);
#endif
        check_not_null(package_command);
        DWORD code;
        check_true(package_run(package_command, package_wide, NULL, &code, NULL)); check_equal(code, (DWORD)0u);
        tstr_free(package_command); package_command = NULL;
        root = tstr_format("{}/{}", package_directory, CLEARTTY_PACKAGE_NAME); check_not_null(root);
        package_bin = tstr_format("{}/bin", root); check_not_null(package_bin);
    }
    after_each() {
        if (config != INVALID_HANDLE_VALUE) { check_true(CloseHandle(config) != 0); config = INVALID_HANDLE_VALUE; }
        if (enumeration != INVALID_HANDLE_VALUE) { check_true(FindClose(enumeration) != 0); enumeration = INVALID_HANDLE_VALUE; }
        tstr_free(package_command); package_command = NULL;
        gty_win32_file_destroy(&package_image_bytes);
        free(package_image); package_image = NULL; package_image_size = 0u;
        if (package_created) {
#ifdef CLEARTTY_SLATE_PACKAGE
            package_command = tstr_format("slate fs rm -r \"{}\"", package_directory);
#else
            package_command = tstr_format("\"{}\" -E rm -r -- \"{}\"", CLEARTTY_CMAKE_PATH, package_directory);
#endif
            check_not_null(package_command);
            DWORD code;
            check_true(package_run(package_command, parent, NULL, &code, NULL)); check_equal(code, (DWORD)0u);
            package_created = false; tstr_free(package_command); package_command = NULL;
        }
        tstr_free(package_directory); package_directory = NULL; tstr_free(package_bin); package_bin = NULL;
        tstr_free(root); root = NULL; tstr_free(target); target = NULL;
    }
    it("extracts a complete dependency closure and runs without SDK PATH or an implicit font configuration") {
        check_equal(gty_win32_read_file(gty_heap_allocator(), CLEARTTY_PACKAGE_ARCHIVE, 64u*1024u*1024u, &package_image_bytes), GTY_OK);
        uint8_t digest[SALTS_SHA256_DIGEST_BYTES];
        check_equal(cmeta_sha256(package_image_bytes.bytes.data, package_image_bytes.bytes.len, digest), 0);
        gty_win32_file_destroy(&package_image_bytes);
        check_equal(gty_win32_read_file(gty_heap_allocator(), CLEARTTY_PACKAGE_ARCHIVE ".sha256", 4096u, &package_image_bytes), GTY_OK);
        static const char suffix[] = "  " CLEARTTY_PACKAGE_NAME ".zip\r\n";
        check_equal(package_image_bytes.bytes.len, 64u+sizeof(suffix)-1u);
        check_equal(memcmp(package_image_bytes.bytes.data+64u, suffix, sizeof(suffix)-1u), 0);
        static const char hex[] = "0123456789abcdef";
        for (size_t i = 0u; i < sizeof(digest); ++i) {
            const char *high = memchr(hex, package_image_bytes.bytes.data[2u*i], sizeof(hex)-1u);
            const char *low = memchr(hex, package_image_bytes.bytes.data[2u*i+1u], sizeof(hex)-1u);
            check_not_null(high); check_not_null(low);
            check_equal(digest[i], (uint8_t)(((unsigned)(high-hex) << 4u) | (unsigned)(low-hex)));
        }
        gty_win32_file_destroy(&package_image_bytes);
        static const char *const required[] = {"bin/cleartty.exe", "bin/cleartty-icat.exe", "bin/cleartty-config.exe", "bin/OpenConsole.exe", "bin/conpty.dll",
#ifdef __MINGW32__
            "bin/libsalts.dll", "bin/libc++.dll", "bin/libunwind.dll", "bin/libwinpthread-1.dll",
            "share/cleartty/licenses/llvm-mingw/LICENSE.TXT",
#else
            "bin/salts.dll", "bin/msvcp140.dll", "bin/vcruntime140.dll", "bin/vcruntime140_1.dll",
#endif
            "PORTABLE.md", "CONFIGURATION.md",
            "share/cleartty/LICENSE", "share/cleartty/NOTICE",
            "share/cleartty/themes/dark.ini", "share/cleartty/themes/solarized-dark.ini", "share/cleartty/themes/solarized-light.ini",
            "share/cleartty/themes/onedark.ini", "share/cleartty/themes/nord.ini", "share/cleartty/themes/dracula.ini",
            "share/cleartty/themes/gruvbox-dark.ini", "share/cleartty/THIRD_PARTY_NOTICES.md", "share/cleartty/licenses/cleartty-conpty/copyright",
            "share/cleartty/licenses/freetype/copyright", "share/cleartty/licenses/libiconv/copyright",
            "share/cleartty/licenses/iniparser/copyright",
            "share/cleartty/licenses/aklomp-base64/copyright",
            "share/cleartty/licenses/libjpeg-turbo/copyright",
            "share/cleartty/licenses/libjpeg-turbo/instance-allocator.md",
            "share/cleartty/licenses/tre/copyright",
            "share/cleartty/licenses/tre/instance-allocator.md",
            "share/cleartty/licenses/harfbuzz/copyright",
            "share/cleartty/licenses/harfbuzz/buffer-allocator.md",
            "share/cleartty/licenses/harfbuzz/blob-allocator.md",
            "share/cleartty/licenses/harfbuzz/face-allocator.md",
            "share/cleartty/licenses/harfbuzz/font-plan-allocator.md",
            "share/cleartty/licenses/harfbuzz/ot-cache-allocator.md",
            "share/cleartty/licenses/harfbuzz/glyf-storage-allocator.md",
            "share/cleartty/licenses/harfbuzz/shaping-storage-allocator.md",
            "share/cleartty/licenses/harfbuzz/unicode-owner-allocator.md",
            "share/cleartty/licenses/harfbuzz/set-owner-allocator.md",
            "share/cleartty/licenses/harfbuzz/lookup-owner-allocator.md",
            "share/cleartty/licenses/harfbuzz/plan-storage-allocator.md",
            "share/cleartty/licenses/harfbuzz/script-plan-allocator.md",
            "share/cleartty/licenses/harfbuzz/aat-owner-allocator.md",
            "share/cleartty/licenses/harfbuzz/arabic-owner-allocator.md",
            "share/cleartty/licenses/harfbuzz/kern-owner-allocator.md",
            "share/cleartty/licenses/harfbuzz/cff-dict-owner-allocator.md",
            "share/cleartty/licenses/harfbuzz/cff-blend-owner-allocator.md",
            "share/cleartty/licenses/harfbuzz/cmap-owner-allocator.md",
            "share/cleartty/licenses/harfbuzz/gdef-owner-allocator.md",
            "share/cleartty/licenses/harfbuzz/context-owner-allocator.md",
            "share/cleartty/licenses/harfbuzz/language-owner-allocator.md",
            "share/cleartty/licenses/harfbuzz/language-conversion-failure.md",
            "share/cleartty/licenses/freetype/variation-allocation-rollback.md",
            "share/cleartty/examples/cleartty.ini", "share/cleartty/examples/cleartty.keys",
            "share/cleartty/examples/hints.ini",
            "share/cleartty/keybindings/windows.keys", "share/cleartty/keybindings/vi.keys",
            "share/cleartty/keybindings/emacs.keys", "share/cleartty/keybindings/tmux.keys",
            "share/cleartty/shell-integration/powershell/cleartty.ps1"};
        for (size_t i = 0u; i < sizeof(required)/sizeof(*required); ++i) {
            target = tstr_format("{}/{}", root, required[i]); check_not_null(target);
            info("Required artifact: %s", required[i]); check_true(package_exists(target)); tstr_free(target); target = NULL;
        }
        target = tstr_format("{}/cleartty.ini", package_bin); check_not_null(target); check_false(package_exists(target));
        tstr_free(target); target = NULL;
        static const char *const excluded[] = {"include/cleartty/config.h", "lib/cleartty_platform.lib", "bin/cleartty_package_test.exe"};
        for (size_t i = 0u; i < sizeof(excluded)/sizeof(*excluded); ++i) {
            target = tstr_format("{}/{}", root, excluded[i]); check_not_null(target);
            check_false(package_exists(target)); tstr_free(target); target = NULL;
        }
        target = tstr_format("{}/*", package_bin); check_not_null(target);
        wchar_t pattern[4096]; check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, target, -1, pattern, 4096) > 0);
        tstr_free(target); target = NULL;
        WIN32_FIND_DATAW item; enumeration = FindFirstFileW(pattern, &item); check_true(enumeration != INVALID_HANDLE_VALUE);
        unsigned images = 0u;
        do {
            if ((item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u) continue;
            const wchar_t *extension = wcsrchr(item.cFileName, L'.');
            if (extension == NULL || (_wcsicmp(extension, L".dll") != 0 && _wcsicmp(extension, L".exe") != 0)) continue;
            char name[1024]; check_true(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, item.cFileName, -1, name, 1024, NULL, NULL) > 0);
            target = tstr_format("{}/{}", package_bin, name); check_not_null(target);
            package_check_imports(target); tstr_free(target); target = NULL; ++images;
        } while (FindNextFileW(enumeration, &item));
        check_equal(GetLastError(), (DWORD)ERROR_NO_MORE_FILES); check_greater(images, 10u);
        check_true(FindClose(enumeration) != 0); enumeration = INVALID_HANDLE_VALUE;
        wchar_t windows[1024]; UINT count = GetWindowsDirectoryW(windows, 1024u); check_true(count > 0u && count < 1024u);
        /* Include only OS paths; the package must provide every non-OS DLL. */
        char windows_utf8[4096], environment_utf8[8192];
        check_true(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, windows, -1, windows_utf8, sizeof(windows_utf8), NULL, NULL) > 0);
        int used = fmt(environment_utf8, sizeof(environment_utf8),
            "ComSpec={}/System32/cmd.exe\x1f" "PATH={}/System32\x1f" "SystemRoot={}\x1f", windows_utf8, windows_utf8, windows_utf8);
        check_true(used > 0 && (size_t)used < sizeof(environment_utf8));
        for (int i = 0; i < used; ++i) if (environment_utf8[i] == '\x1f') environment_utf8[i] = '\0';
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, environment_utf8, used+1, environment, 4096) > 0);
        DWORD code; bool error = false;
        package_command = tstr_format("\"{}/cleartty-config.exe\" --help",package_bin); check_not_null(package_command);
        check_true(package_run(package_command,package_wide,environment,&code,&error)); check_false(error); check_equal(code,(DWORD)0u);
        tstr_free(package_command); package_command = NULL;
        package_command = tstr_format("\"{}/cleartty.exe\"", package_bin); check_not_null(package_command);
        check_true(package_run(package_command, package_wide, environment, &code, &error));
        check_true(error); check_equal(code, (DWORD)1u);
        target = tstr_format("{}/cleartty.ini", package_bin); check_not_null(target);
        wchar_t ini[4096]; check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, target, -1, ini, 4096) > 0);
        config = CreateFileW(ini, GENERIC_WRITE, 0u, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL); check_true(config != INVALID_HANDLE_VALUE);
        static const char selected[] = "include=../share/cleartty/examples/cleartty.ini\n"
            "include=../share/cleartty/examples/hints.ini\n"
            "[app]\ntheme=../share/cleartty/themes/dark.ini\n[font]\nfamily=SimSun\n"
            "[profile.cmd]\ncommand=cmd.exe /d /c exit 23\ndirectory=.\ntitle=Archive acceptance\n";
        DWORD written;
        check_true(WriteFile(config, selected, sizeof(selected)-1u, &written, NULL) != 0); check_equal(written, (DWORD)(sizeof(selected)-1u));
        check_true(CloseHandle(config) != 0); config = INVALID_HANDLE_VALUE;
        tstr_free(target); target = NULL; tstr_free(package_command); package_command = NULL;
        package_command = tstr_format("\"{}/cleartty.exe\"", package_bin); check_not_null(package_command);
        error = false;
        check_true(package_run(package_command, package_wide, environment, &code, &error)); check_false(error); check_equal(code, (DWORD)23u);
    }
}
