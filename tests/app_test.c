#include <tinytest.h>
#include <cleartty/hyperlink.h>
#include <windows.h>
#include <dbghelp.h>
#include <dlgs.h>
#include <commctrl.h>
#include <core/fmt.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "../src/apprt/win32/resource.h"
#include "hyperlink_fixture.h"

enum { GTY_TEST_TAB_LIMIT = 8 }; /* Explicit primary.ini test quota. */
#define GTY_TEST_PRIMARY_TEXT "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nfile=" CLEARTTY_PRIMARY_FONT_PATH "\n"
#define GTY_TEST_PRIMARY_ARGS L" --config \"" CLEARTTY_PRIMARY_CONFIG_PATH L"\""
#define GTY_TEST_CJK_ARGS L" --config \"" CLEARTTY_CJK_CONFIG_PATH L"\""

static bool write_fixture_config(const wchar_t *path, const char *text, DWORD disposition) {
    HANDLE file;
    DWORD written = 0u;
    size_t length = strlen(text);
    bool result;
    if (length > MAXDWORD) return false;
    file = CreateFileW(path, GENERIC_WRITE, 0u, NULL, disposition, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    result = WriteFile(file, text, (DWORD)length, &written, NULL) != 0 && written == length;
    return CloseHandle(file) != 0 && result;
}

static bool wait_for_title(HWND window, const wchar_t *part) {
    wchar_t title[256];
    ULONGLONG deadline = GetTickCount64() + 3000u;
    do {
        if (GetWindowTextW(window, title, (int)(sizeof(title) / sizeof(title[0]))) > 0 &&
            wcsstr(title, part) != NULL) return true;
        Sleep(10u);
    } while (GetTickCount64() < deadline);
    (void)GetWindowTextW(window, title, (int)(sizeof(title) / sizeof(title[0])));
    info("Title readiness timeout: expected=%ls observed=%ls alive=%d visible=%d enabled=%d",
        part, title, IsWindow(window), IsWindowVisible(window), IsWindowEnabled(window));
    return false;
}

static bool wait_for_process_title(HWND window, const wchar_t *part, HANDLE process) {
    bool ready = wait_for_title(window, part);
    if (!ready) {
        DWORD exit_code;
        if (GetExitCodeProcess(process, &exit_code))
            info("Title process state: expected=%ls exit=0x%08lx wait=%lu",
                part, exit_code, WaitForSingleObject(process, 0u));
        else info("Title process query failed: error=%lu", GetLastError());
    }
    return ready;
}

static bool wait_for_dim_text(HWND window) {
    HDC dc = GetDC(window);
    ULONGLONG deadline = GetTickCount64() + 3000u;
    bool matched = false;
    unsigned maximum = 0u;
    POINT strongest = {0};
    if (dc == NULL) return false;
    do {
        maximum = 0u;
        int x, y;
        for (y = 0; y < 40; ++y) {
            for (x = 0; x < 120; ++x) {
                COLORREF pixel = GetPixel(dc, x, y);
                if (pixel != CLR_INVALID && GetRValue(pixel) > maximum) {
                    maximum = GetRValue(pixel); strongest = (POINT){x,y};
                }
            }
        }
        matched = maximum > 0u && maximum <= 32u;
        if (!matched) Sleep(10u);
    } while (!matched && GetTickCount64() < deadline);
    (void)ReleaseDC(window, dc);
    if (!matched) {
        POINT screen = strongest; wchar_t name[64] = L"", title[128] = L""; DWORD pid = 0u;
        HWND hit = ClientToScreen(window, &screen) ? WindowFromPoint(screen) : NULL;
        if (hit != NULL) {
            (void)GetClassNameW(hit, name, 64); (void)GetWindowThreadProcessId(hit, &pid);
        }
        (void)GetWindowTextW(window, title, 128);
        info("Dim text timeout: max-red=%u local=(%ld,%ld) screen=(%ld,%ld) target=%p alive=%d visible=%d minimized=%d hit=%p root=%p pid=%lu class=%ls title=%ls",
            maximum, strongest.x, strongest.y, screen.x, screen.y, (void *)window, IsWindow(window),
            IsWindowVisible(window), IsIconic(window), (void *)hit,
            (void *)(hit != NULL ? GetAncestor(hit, GA_ROOT) : NULL), pid, name, title);
    }
    return matched;
}

static bool wait_for_emoji_palette(HWND window) {
    HDC dc = GetDC(window);
    ULONGLONG deadline = GetTickCount64() + 3000u;
    bool matched = false;
    if (dc == NULL) return false;
    do {
        unsigned yellow = 0u, dark = 0u;
        for (int y = 0; y < 48; ++y) for (int x = 0; x < 48; ++x) {
            COLORREF color = GetPixel(dc, x, y);
            if (color == CLR_INVALID) continue;
            if (GetRValue(color) > 160u && GetGValue(color) > 100u &&
                GetRValue(color) > GetBValue(color) + 64u && GetGValue(color) > GetBValue(color) + 32u) ++yellow;
            if (GetRValue(color) < 80u && GetGValue(color) < 80u && GetBValue(color) < 80u) ++dark;
        }
        matched = yellow > 30u && dark > 30u;
        if (!matched) Sleep(10u);
    } while (!matched && GetTickCount64() < deadline);
    (void)ReleaseDC(window, dc);
    return matched;
}

typedef struct icon_ink { int red_height, blue_height; unsigned red_mass, green_pixels; uint64_t green_hash; } icon_ink;

/* Sample only the fixture's red icon and blue cell-height Powerline glyph.
 * Color bounds avoid depending on individual antialiased edge pixels. */
static bool wait_for_colored_ink_filtered(HWND window, int red_limit, int blue_min, int blue_max,
    unsigned red_min_mass, unsigned green_min_pixels, uint64_t green_hash, bool equal_hash, icon_ink *out) {
    ULONGLONG deadline = GetTickCount64() + 3000u;
    HDC dc = GetDC(window);
    HDC memory;
    HBITMAP bitmap;
    HGDIOBJ previous;
    BITMAPINFO format = {0};
    uint8_t *pixels = NULL;
    bool matched = false;
    if (dc == NULL) return false;
    memory = CreateCompatibleDC(dc);
    format.bmiHeader.biSize = sizeof(format.bmiHeader);
    format.bmiHeader.biWidth = 120;
    format.bmiHeader.biHeight = -64;
    format.bmiHeader.biPlanes = 1;
    format.bmiHeader.biBitCount = 32;
    format.bmiHeader.biCompression = BI_RGB;
    bitmap = memory != NULL ? CreateDIBSection(dc, &format, DIB_RGB_COLORS, (void **)&pixels, NULL, 0u) : NULL;
    previous = bitmap != NULL ? SelectObject(memory, bitmap) : NULL;
    if (previous == NULL || previous == HGDI_ERROR) {
        if (bitmap != NULL) (void)DeleteObject(bitmap);
        if (memory != NULL) (void)DeleteDC(memory);
        (void)ReleaseDC(window, dc);
        return false;
    }
    *out = (icon_ink){0};
    do {
        int red_first = 64, red_last = -1, blue_first = 64, blue_last = -1;
        int x, y;
        out->red_mass = out->green_pixels = 0u;
        out->green_hash = UINT64_C(14695981039346656037);
        /* One coherent frame sample avoids thousands of desktop round trips. */
        if (!BitBlt(memory, 0, 0, 120, 64, dc, 0, 0, SRCCOPY) || !GdiFlush()) break;
        for (y = 0; y < 64; ++y) {
            for (x = 0; x < 120; ++x) {
                const uint8_t *color = pixels + ((size_t)y * 120u + (size_t)x) * 4u;
                if (color[2] > color[1] + 32u && color[2] > color[0] + 32u) {
                    out->red_mass += (unsigned)color[2] - color[1];
                    if (y < red_first) red_first = y;
                    red_last = y;
                }
                if (color[0] > color[2] + 32u && color[0] > color[1] + 32u) {
                    if (y < blue_first) blue_first = y;
                    blue_last = y;
                }
                if (color[1] > color[2] + 32u && color[1] > color[0] + 32u) {
                    uint64_t pixel = ((uint64_t)(unsigned)y * 120u + (unsigned)x) << 24u;
                    pixel |= (uint64_t)color[0] | ((uint64_t)color[1] << 8u) | ((uint64_t)color[2] << 16u);
                    ++out->green_pixels;
                    out->green_hash = (out->green_hash ^ pixel) * UINT64_C(1099511628211);
                }
            }
        }
        out->red_height = red_last < 0 ? 0 : red_last - red_first + 1;
        out->blue_height = blue_last < 0 ? 0 : blue_last - blue_first + 1;
        matched = out->red_height > 0 && out->red_height <= red_limit &&
            out->blue_height >= blue_min && out->blue_height <= blue_max &&
            out->red_mass >= red_min_mass && out->green_pixels >= green_min_pixels &&
            (green_hash == 0u || (equal_hash ? out->green_hash == green_hash : out->green_hash != green_hash));
        if (!matched) Sleep(10u);
    } while (!matched && GetTickCount64() < deadline);
    (void)SelectObject(memory, previous);
    (void)DeleteObject(bitmap);
    (void)DeleteDC(memory);
    (void)ReleaseDC(window, dc);
    if (!matched) info("Ink readiness: red=%d limit=%d blue=%d range=%d..%d mass=%u minimum=%u green=%u minimum=%u alive=%d",
        out->red_height, red_limit, out->blue_height, blue_min, blue_max, out->red_mass,
        red_min_mass, out->green_pixels, green_min_pixels, IsWindow(window));
    return matched;
}

static bool wait_for_colored_ink(HWND window, int red_limit, int blue_min, int blue_max,
    unsigned red_min_mass, unsigned green_min_pixels, icon_ink *out) {
    return wait_for_colored_ink_filtered(window, red_limit, blue_min, blue_max, red_min_mass, green_min_pixels, 0u, false, out);
}

static bool wait_for_icon_ink(HWND window, int red_limit, int blue_min, int blue_max, icon_ink *out) {
    return wait_for_colored_ink(window, red_limit, blue_min, blue_max, 0u, 0u, out);
}

typedef enum app_debug_phase {
    APP_DEBUG_STARTING, APP_DEBUG_WAITING_EVENT, APP_DEBUG_CAPTURING_CONTEXT,
    APP_DEBUG_WRITING_DUMP, APP_DEBUG_CONTINUING_EVENT, APP_DEBUG_EXITED
} app_debug_phase;

/* The debugger thread creates and monitors only this fixture's immediate child.
 * ready publishes startup fields; joining the thread publishes crash fields.
 * Command storage is borrowed only until ready, and process/job handles stay
 * owned by the fixture. Descendants remain ordinary job-owned ConPTY children. */
typedef struct app_debug_session {
    HANDLE thread, ready, job;
    PROCESS_INFORMATION *process;
    wchar_t *command;
    wchar_t *environment; /* Optional owned-fixture Unicode block, through ready. */
    WORD show; /* Default SW_HIDE; no-argument launch uses normal activation. */
    DWORD start_error, debug_error, exception_code, dump_error;
    DWORD first_chance_count, second_chance_count;
    /* Atomic observations only; result fields still require joining thread. */
    volatile LONG phase, last_event;
    volatile LONG64 dump_elapsed_ms;
    char dump_path[1024];
} app_debug_session;

static void capture_app_dump(app_debug_session *session, const DEBUG_EVENT *event) {
    CONTEXT registers = {0};
    EXCEPTION_RECORD record = event->u.Exception.ExceptionRecord;
    EXCEPTION_POINTERS pointers = {&record, &registers};
    MINIDUMP_EXCEPTION_INFORMATION exception = {event->dwThreadId, &pointers, FALSE};
    wchar_t wide_path[1024];
    HANDLE file, thread;
    ULONGLONG started;
    int length;
    session->exception_code = record.ExceptionCode;
    InterlockedExchange(&session->phase, APP_DEBUG_CAPTURING_CONTEXT);
    thread = OpenThread(THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, event->dwThreadId);
    if (thread == NULL) { session->dump_error = GetLastError(); return; }
    registers.ContextFlags = CONTEXT_ALL;
    if (!GetThreadContext(thread, &registers)) {
        session->dump_error = GetLastError();
        (void)CloseHandle(thread); return;
    }
    (void)CloseHandle(thread);
    length = fmt(session->dump_path, sizeof(session->dump_path),
        CLEARTTY_TEST_DUMP_DIR "/cleartty-crash-{}-{}.dmp", event->dwProcessId, GetTickCount64());
    if (length <= 0 || (size_t)length >= sizeof(session->dump_path)) {
        session->dump_path[0] = '\0'; session->dump_error = ERROR_INSUFFICIENT_BUFFER; return;
    }
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, session->dump_path, -1,
        wide_path, (int)(sizeof(wide_path) / sizeof(wide_path[0]))) == 0) {
        session->dump_error = GetLastError(); return;
    }
    /* Unique build-tree artifact: never overwrite a pre-existing dump. */
    file = CreateFileW(wide_path, GENERIC_WRITE, 0u, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) { session->dump_error = GetLastError(); return; }
    started = GetTickCount64();
    InterlockedExchange(&session->phase, APP_DEBUG_WRITING_DUMP);
    if (!MiniDumpWriteDump(session->process->hProcess, event->dwProcessId, file,
        MiniDumpWithThreadInfo, &exception, NULL, NULL)) session->dump_error = GetLastError();
    InterlockedExchange64(&session->dump_elapsed_ms, (LONG64)(GetTickCount64() - started));
    (void)CloseHandle(file);
}

static DWORD WINAPI debug_app_process(void *context) {
    app_debug_session *session = context;
    STARTUPINFOW startup = {0};
    bool initial_breakpoint = true;
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = session->show;
    if (!CreateProcessW(NULL, session->command, NULL, NULL, FALSE,
        CREATE_SUSPENDED | DEBUG_ONLY_THIS_PROCESS | CREATE_UNICODE_ENVIRONMENT,
        session->environment, NULL, &startup, session->process)) {
        session->start_error = GetLastError();
        (void)SetEvent(session->ready); return 0u;
    }
    if (!AssignProcessToJobObject(session->job, session->process->hProcess) ||
        ResumeThread(session->process->hThread) == (DWORD)-1) {
        session->start_error = GetLastError();
        (void)TerminateProcess(session->process->hProcess, ERROR_PROCESS_ABORTED);
        (void)SetEvent(session->ready); return 0u;
    }
    (void)SetEvent(session->ready);
    for (;;) {
        DEBUG_EVENT event = {0};
        DWORD continuation = DBG_CONTINUE;
        InterlockedExchange(&session->phase, APP_DEBUG_WAITING_EVENT);
        if (!WaitForDebugEvent(&event, INFINITE)) {
            session->debug_error = GetLastError(); return 0u;
        }
        InterlockedExchange(&session->last_event, (LONG)event.dwDebugEventCode);
        if (event.dwDebugEventCode == CREATE_PROCESS_DEBUG_EVENT && event.u.CreateProcessInfo.hFile != NULL)
            (void)CloseHandle(event.u.CreateProcessInfo.hFile);
        else if (event.dwDebugEventCode == LOAD_DLL_DEBUG_EVENT && event.u.LoadDll.hFile != NULL)
            (void)CloseHandle(event.u.LoadDll.hFile);
        else if (event.dwDebugEventCode == EXCEPTION_DEBUG_EVENT) {
            const EXCEPTION_DEBUG_INFO *exception = &event.u.Exception;
            if (initial_breakpoint && exception->dwFirstChance &&
                exception->ExceptionRecord.ExceptionCode == EXCEPTION_BREAKPOINT) initial_breakpoint = false;
            else {
                continuation = DBG_EXCEPTION_NOT_HANDLED;
                if (exception->dwFirstChance) ++session->first_chance_count;
                else {
                    ++session->second_chance_count;
                    capture_app_dump(session, &event);
                }
            }
        }
        /* Debug-event process/thread handles are closed by Windows on continued
         * exit events; the separate CreateProcess handles remain fixture-owned. */
        InterlockedExchange(&session->phase, APP_DEBUG_CONTINUING_EVENT);
        if (!ContinueDebugEvent(event.dwProcessId, event.dwThreadId, continuation)) {
            session->debug_error = GetLastError(); return 0u;
        }
        if (event.dwDebugEventCode == EXIT_PROCESS_DEBUG_EVENT) {
            InterlockedExchange(&session->phase, APP_DEBUG_EXITED);
            return 0u;
        }
    }
}

static bool start_child_process(wchar_t *command, PROCESS_INFORMATION *process,
                                HANDLE *job, app_debug_session *session, bool debug) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {0};
    *job = CreateJobObjectW(NULL, NULL);
    if (*job == NULL) return false;
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(*job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) return false;
    session->job = *job;
    session->process = process;
    session->command = command;
    if (!debug) {
        STARTUPINFOW startup = {0};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESHOWWINDOW;
        startup.wShowWindow = session->show;
        if (!CreateProcessW(NULL, command, NULL, NULL, FALSE, CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT,
            session->environment, NULL, &startup, process)) {
            session->start_error = GetLastError(); return false;
        }
        if (!AssignProcessToJobObject(*job, process->hProcess) ||
            ResumeThread(process->hThread) == (DWORD)-1) {
            session->start_error = GetLastError();
            (void)TerminateProcess(process->hProcess, ERROR_PROCESS_ABORTED); return false;
        }
        return true;
    }
    session->ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (session->ready == NULL) return false;
    session->thread = CreateThread(NULL, 0u, debug_app_process, session, 0u, NULL);
    if (session->thread == NULL) return false;
    /* The command borrow must end before returning, even on startup failure. */
    return WaitForSingleObject(session->ready, INFINITE) == WAIT_OBJECT_0 && session->start_error == 0u;
}

typedef struct app_window_search { DWORD process_id; HWND window; } app_window_search;

static BOOL CALLBACK find_startup_error(HWND window, LPARAM context) {
    app_window_search *search = (app_window_search *)context;
    DWORD pid = 0u; wchar_t name[32], title[80];
    (void)GetWindowThreadProcessId(window, &pid);
    if (pid == search->process_id && GetClassNameW(window, name, 32) != 0 && wcscmp(name, L"#32770") == 0 &&
        GetWindowTextW(window, title, 80) != 0 && wcscmp(title, L"ClearTTY could not start") == 0) {
        search->window = window; return FALSE;
    }
    return TRUE;
}
static BOOL CALLBACK find_invalid_argument_text(HWND window, LPARAM context) {
    bool *found = (bool *)context;
    wchar_t text[128] = {0}; DWORD_PTR copied = 0u;
    if (SendMessageTimeoutW(window, WM_GETTEXT, 128u, (LPARAM)text,
        SMTO_ABORTIFHUNG | SMTO_BLOCK, 1000u, &copied) != 0 && copied != 0u && wcsstr(text, L"invalid argument\n") == text) {
        *found = true; return FALSE;
    }
    return TRUE;
}

typedef struct config_error_text_probe { bool found,source_required; const wchar_t *token; } config_error_text_probe;
static BOOL CALLBACK find_config_error_text(HWND window, LPARAM context) {
    config_error_text_probe *probe=(config_error_text_probe *)context; wchar_t text[8192]; DWORD_PTR copied;
    if (SendMessageTimeoutW(window, WM_GETTEXT, 8192u, (LPARAM)text,
        SMTO_ABORTIFHUNG | SMTO_BLOCK, 1000u, &copied) != 0 && copied != 0u &&
        wcsstr(text, L"Configuration:") != NULL &&
        wcsstr(text, L"Set exactly one [font] file or family") != NULL &&
        wcsstr(text,L"font-config-\x4e2d\x6587")!=NULL &&
        (!probe->source_required || (wcsstr(text,L"Source:")!=NULL && wcsstr(text,L"Line:")!=NULL && wcsstr(text,L"Token:")!=NULL)) &&
        (probe->token==NULL || wcsstr(text,probe->token)!=NULL)) probe->found=true;
    return TRUE;
}

static bool fixture_native_path(const char *directory, const char *name, wchar_t out[1024]) {
    char utf8[4096]; int length = fmt(utf8, sizeof(utf8), "{}/{}", directory, name);
    return length > 0 && (size_t)length < sizeof(utf8) &&
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, out, 1024) > 0;
}

static BOOL CALLBACK report_startup_error_text(HWND window, LPARAM context) {
    wchar_t text[8192]; char utf8[32768]; DWORD_PTR copied = 0u;
    (void)context;
    if (SendMessageTimeoutW(window, WM_GETTEXT, 8192u, (LPARAM)text,
        SMTO_ABORTIFHUNG | SMTO_BLOCK, 1000u, &copied) != 0 && copied != 0u) {
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1, utf8, sizeof(utf8), NULL, NULL) <= 0)
            info("Startup error control conversion failed: %lu", GetLastError());
        else info("Startup error control: %s", utf8);
    }
    return TRUE;
}

static BOOL CALLBACK find_app_window(HWND window, LPARAM context) {
    app_window_search *search = (app_window_search *)context;
    DWORD process_id = 0u;
    wchar_t name[64];
    (void)GetWindowThreadProcessId(window, &process_id);
    /* GL drivers can create unrelated unowned top-level windows in this PID. */
    if (process_id == search->process_id && GetWindow(window, GW_OWNER) == NULL &&
        GetClassNameW(window, name, (int)(sizeof(name) / sizeof(name[0]))) != 0 &&
        wcscmp(name, L"ClearTTY_Surface") == 0) {
        search->window = window;
        return FALSE;
    }
    return TRUE;
}

typedef struct detach_window_search { DWORD process_id; HWND source, window; } detach_window_search;
static BOOL CALLBACK find_detached_window(HWND window, LPARAM context) {
    detach_window_search *search = (detach_window_search *)context;
    DWORD pid = 0u; wchar_t name[64];
    (void)GetWindowThreadProcessId(window, &pid);
    if (pid == search->process_id && window != search->source && GetWindow(window, GW_OWNER) == NULL &&
        IsWindowVisible(window) && GetClassNameW(window, name, 64) > 0 && wcscmp(name, L"ClearTTY_Surface") == 0) {
        search->window = window; return FALSE;
    }
    return TRUE;
}
static HWND wait_for_detached_window(DWORD process_id, HWND source) {
    detach_window_search search = {process_id, source, NULL};
    ULONGLONG deadline = GetTickCount64() + 3000u;
    do {
        (void)EnumWindows(find_detached_window, (LPARAM)&search);
        if (search.window != NULL) return search.window;
        Sleep(10u);
    } while (GetTickCount64() < deadline);
    return NULL;
}

static bool debug_child_enabled(app_debug_session *debugger) {
    wchar_t option[2];
    DWORD length = GetEnvironmentVariableW(L"CLEARTTY_TEST_DEBUG_CHILD", option, 2u);
    bool debug = length == 1u && option[0] == L'1';
    if ((length == 0u && GetLastError() != ERROR_ENVVAR_NOT_FOUND) ||
        (length != 0u && !debug)) {
        debugger->start_error = ERROR_INVALID_PARAMETER;
    }
    return debug;
}

static HWND start_app(wchar_t *command, PROCESS_INFORMATION *process, HANDLE *job,
                      app_debug_session *debugger) {
    app_window_search search = {0};
    ULONGLONG deadline;
    bool debug = debug_child_enabled(debugger);
    if (debugger->start_error != 0u) return NULL;
    if (!start_child_process(command, process, job, debugger, debug)) return NULL;
    search.process_id = process->dwProcessId;
    deadline = GetTickCount64() + 10000u;
    while (search.window == NULL && GetTickCount64() < deadline) {
        (void)EnumWindows(find_app_window, (LPARAM)&search);
        if (search.window == NULL) Sleep(10u);
    }
    if (search.window == NULL || WaitForInputIdle(process->hProcess, 10000u) != WAIT_OBJECT_0) {
        app_window_search error = {process->dwProcessId, NULL};
        DWORD code;
        if (GetExitCodeProcess(process->hProcess, &code))
            info("Startup process state: exit=0x%08lx wait=%lu", code, WaitForSingleObject(process->hProcess, 0u));
        else info("Startup process query failed: %lu", GetLastError());
        (void)EnumWindows(find_startup_error, (LPARAM)&error);
        if (error.window != NULL) (void)EnumChildWindows(error.window, report_startup_error_text, 0);
        return NULL;
    }
    return search.window;
}

typedef struct find_dialog_search { HWND owner, dialog; int control; } find_dialog_search;
static BOOL CALLBACK find_search_dialog(HWND window, LPARAM context) {
    find_dialog_search *search = (find_dialog_search *)context;
    if (GetWindow(window, GW_OWNER) == search->owner && GetDlgItem(window, search->control) != NULL) {
        search->dialog = window; return FALSE;
    }
    return TRUE;
}
static HWND wait_for_owned_dialog(HWND owner, int control) {
    find_dialog_search search = {owner, NULL, control};
    HWND seen = NULL;
    ULONGLONG deadline = GetTickCount64() + 3000u;
    do {
        (void)EnumWindows(find_search_dialog, (LPARAM)&search);
        if (search.dialog != NULL) seen = search.dialog;
        if (search.dialog != NULL && IsWindowVisible(search.dialog)) return search.dialog;
        search.dialog = NULL;
        Sleep(10u);
    } while (GetTickCount64() < deadline);
    {
        wchar_t title[256] = {0};
        GUITHREADINFO gui = {0};
        gui.cbSize = sizeof(gui);
        (void)GetWindowTextW(owner, title, 256);
        (void)GetGUIThreadInfo(GetWindowThreadProcessId(owner, NULL), &gui);
        info("Owned dialog readiness timeout: control=%d owner=%p alive=%d visible=%d enabled=%d last=%p last-visible=%d capture=%p title=%ls",
            control, (void *)owner, IsWindow(owner), IsWindowVisible(owner), IsWindowEnabled(owner),
            (void *)seen, seen != NULL && IsWindowVisible(seen), (void *)gui.hwndCapture, title);
    }
    return NULL;
}
static HWND wait_for_search_dialog(HWND owner) { return wait_for_owned_dialog(owner, edt1); }
static bool wait_for_thread_focus(HWND target) {
    DWORD thread = GetWindowThreadProcessId(target, NULL);
    if (thread == 0u) return false;
    ULONGLONG deadline = GetTickCount64() + 3000u;
    do {
        GUITHREADINFO gui = {.cbSize = sizeof(gui)};
        if (!GetGUIThreadInfo(thread, &gui)) return false;
        if (gui.hwndFocus == target) return true;
        Sleep(10u);
    } while (GetTickCount64() < deadline);
    return false;
}
static bool wait_for_control_text(HWND control, const wchar_t *expected) {
    wchar_t text[GTY_LINK_MAX_BYTES + 1u];
    ULONGLONG deadline = GetTickCount64() + 3000u;
    do {
        DWORD_PTR copied;
        if (!SendMessageTimeoutW(control, WM_GETTEXT, GTY_LINK_MAX_BYTES + 1u, (LPARAM)text,
            SMTO_ABORTIFHUNG | SMTO_BLOCK, 1000u, &copied)) {
            info("Control read failed: window=%p error=%lu", (void *)control, GetLastError()); return false;
        }
        if (wcscmp(text, expected) == 0) return true;
        Sleep(10u);
    } while (GetTickCount64() < deadline);
    info("Control text timeout: expected=%ls observed=%ls alive=%d", expected, text, IsWindow(control));
    return false;
}
static bool wait_for_list_count(HWND list, LRESULT count) {
    ULONGLONG deadline = GetTickCount64() + 3000u;
    while (SendMessageW(list, LB_GETCOUNT, 0u, 0) != count && GetTickCount64() < deadline) Sleep(10u);
    return SendMessageW(list, LB_GETCOUNT, 0u, 0) == count;
}
static bool wait_for_window_closed(HWND window) {
    ULONGLONG deadline = GetTickCount64() + 3000u;
    while (IsWindow(window) && GetTickCount64() < deadline) Sleep(10u);
    return IsWindow(window) == 0;
}
static bool wait_for_tabs(HWND tabs, LRESULT count, LRESULT selected) {
    ULONGLONG deadline = GetTickCount64() + 5000u;
    do {
        if (SendMessageW(tabs, TCM_GETITEMCOUNT, 0u, 0) == count &&
            SendMessageW(tabs, TCM_GETCURSEL, 0u, 0) == selected) return true;
        Sleep(10u);
    } while (GetTickCount64() < deadline);
    return false;
}
typedef struct tooltip_search { HWND owner, tooltip; } tooltip_search;
static BOOL CALLBACK find_link_tooltip(HWND window, LPARAM context) {
    tooltip_search *search = (tooltip_search *)context;
    wchar_t name[64];
    if (GetWindow(window, GW_OWNER) == search->owner && GetClassNameW(window, name, 64) != 0 &&
        wcscmp(name, TOOLTIPS_CLASSW) == 0) { search->tooltip = window; return FALSE; }
    return TRUE;
}
static HWND owned_link_tooltip(HWND owner) {
    tooltip_search search = {owner, NULL};
    (void)EnumWindows(find_link_tooltip, (LPARAM)&search);
    return search.tooltip;
}

static bool wait_for_capture(HWND window, bool captured) {
    ULONGLONG deadline = GetTickCount64() + 3000u;
    do {
        GUITHREADINFO gui = {0};
        gui.cbSize = sizeof(gui);
        if (!IsWindow(window) || !GetGUIThreadInfo(GetWindowThreadProcessId(window, NULL), &gui)) return false;
        if ((gui.hwndCapture == window) == captured) return true;
        Sleep(10u);
    } while (GetTickCount64() < deadline);
    return false;
}

static bool wait_for_pixel(HWND window, int x, int y, COLORREF expected) {
    HDC dc = GetDC(window);
    ULONGLONG deadline = GetTickCount64() + 3000u;
    bool matched = false;
    if (dc == NULL) return false;
    do {
        COLORREF actual = GetPixel(dc, x, y);
        matched = actual == expected;
        if (!matched) Sleep(10u);
    } while (!matched && GetTickCount64() < deadline);
    (void)ReleaseDC(window, dc);
    if (!matched) {
        POINT sample = {x, y};
        RECT bounds = {0};
        HWND hit = NULL;
        wchar_t name[64] = L"";
        DWORD pid = 0u;
        (void)GetWindowRect(window, &bounds);
        if (ClientToScreen(window, &sample)) hit = WindowFromPoint(sample);
        if (hit != NULL) {
            (void)GetClassNameW(hit, name, 64);
            (void)GetWindowThreadProcessId(hit, &pid);
        }
        info("Pixel readiness timeout: local=(%d,%d) screen=(%ld,%ld) expected=%lu target=%p alive=%d visible=%d minimized=%d rect=(%ld,%ld,%ld,%ld) hit=%p hit-root=%p hit-pid=%lu hit-class=%ls",
            x, y, sample.x, sample.y, expected, (void *)window, IsWindow(window), IsWindowVisible(window), IsIconic(window),
            bounds.left, bounds.top, bounds.right, bounds.bottom, (void *)hit,
            (void *)(hit != NULL ? GetAncestor(hit, GA_ROOT) : NULL), pid, name);
    }
    return matched;
}

static bool wait_for_scroll_position(HWND window, int expected) {
    ULONGLONG deadline = GetTickCount64() + 3000u;
    do {
        SCROLLINFO scroll = {0};
        scroll.cbSize = sizeof(scroll);
        scroll.fMask = SIF_POS;
        if (!GetScrollInfo(window, SB_VERT, &scroll)) return false;
        if (scroll.nPos == expected) return true;
        Sleep(10u);
    } while (GetTickCount64() < deadline);
    return false;
}

static bool wait_for_smaller_scroll_page(HWND window, UINT previous) {
    ULONGLONG deadline = GetTickCount64() + 3000u;
    do {
        SCROLLINFO scroll = {0};
        scroll.cbSize = sizeof(scroll); scroll.fMask = SIF_PAGE;
        if (!GetScrollInfo(window, SB_VERT, &scroll)) return false;
        if (scroll.nPage > 0u && scroll.nPage < previous) return true;
        Sleep(10u);
    } while (GetTickCount64() < deadline);
    return false;
}

static bool find_antialiased_pixel(HWND window, int *out_x, int *out_y, unsigned *out_value) {
    HDC dc = GetDC(window);
    bool found = false;
    int x, y;
    if (dc == NULL) return false;
    for (y = 0; y < 40 && !found; ++y) {
        for (x = 0; x < 120; ++x) {
            COLORREF color = GetPixel(dc, x, y);
            unsigned value = GetRValue(color);
            if (color != CLR_INVALID && value >= 80u && value <= 175u &&
                GetGValue(color) == value && GetBValue(color) == value) {
                *out_x = x; *out_y = y; *out_value = value;
                found = true;
                break;
            }
        }
    }
    (void)ReleaseDC(window, dc);
    return found;
}

static bool wait_for_contrast_text(HWND window) {
    HDC dc = GetDC(window);
    ULONGLONG deadline = GetTickCount64() + 3000u;
    bool matched = false;
    if (dc == NULL) return false;
    do {
        size_t bright = 0u;
        int x, y;
        /* Child emits only RGB(32,32,32) text in this region, and hides its
         * cursor. Many pixels above 100 require the configured correction. */
        for (y = 0; y < 40; ++y) {
            for (x = 0; x < 120; ++x) {
                COLORREF color = GetPixel(dc, x, y);
                if (color != CLR_INVALID && GetRValue(color) > 100u &&
                    GetGValue(color) > 100u && GetBValue(color) > 100u) ++bright;
            }
        }
        matched = bright > 30u;
        if (!matched) Sleep(10u);
    } while (!matched && GetTickCount64() < deadline);
    (void)ReleaseDC(window, dc);
    if (!matched) {
        HDESK desktop = OpenInputDesktop(0u, FALSE, DESKTOP_READOBJECTS);
        if (desktop == NULL) info("Pixel observation cannot open input desktop: error=%lu", GetLastError());
        else {
            char name[128]; DWORD needed;
            if (GetUserObjectInformationA(desktop, UOI_NAME, name, sizeof(name), &needed))
                info("Pixel observation input desktop: %s", name);
            else info("Pixel observation desktop query failed: error=%lu", GetLastError());
            if (!CloseDesktop(desktop)) info("Pixel observation desktop close failed: error=%lu", GetLastError());
        }
        RECT rect; POINT point; char name[128]; DWORD pid = 0u;
        if (GetClientRect(window, &rect)) {
            point = (POINT){rect.right / 2, rect.bottom / 2};
            if (ClientToScreen(window, &point)) {
                HWND hit = WindowFromPoint(point);
                if (hit != NULL) {
                    (void)GetWindowThreadProcessId(hit, &pid);
                    if (GetClassNameA(hit, name, sizeof(name)) > 0)
                        info("Pixel observation hit: class=%s pid=%lu root=%p target=%p", name, pid,
                            (void *)GetAncestor(hit, GA_ROOT), (void *)window);
                }
            }
        }
    }
    return matched;
}

suite("native terminal application") {
    static PROCESS_INFORMATION process;
    static app_debug_session debugger;
    static HANDLE job;
    static HANDLE tab_exit_event;
    static DPI_AWARENESS_CONTEXT previous_dpi;
    static bool expected_crash;
    static char *dump_contents;
    static wchar_t reload_config_path[1024];
    static bool reload_config_created;
    static wchar_t reload_keys_path[1024];
    static bool reload_keys_created;
    static ATOM window_probe_class;
    static HWND window_probe_root, window_probe_owned, window_probe_decoy;
    static char startup_directory[1024];
    static bool startup_directory_created;
    static unsigned startup_file_count;
    /* Exact payload names of the selected ABI, matching its pinned ports and
     * compiler runtime. Keep cleartty.ini last for optional fixture creation. */
    static const char *startup_files[] = {"cleartty.exe",
#ifdef __MINGW32__
        "libsalts.dll", "libfreetype.dll", "libharfbuzz-0.dll", "libpng16.dll", "libz.dll", "libexpat-1.dll",
        "libjpeg-62.dll", "libbz2.dll", "libiconv-2.dll", "libc++.dll", "libunwind.dll", "libwinpthread-1.dll",
#else
        "salts.dll", "freetype.dll", "harfbuzz.dll", "libpng16.dll", "z.dll", "libexpat.dll", "jpeg62.dll", "bz2.dll", "iconv-2.dll",
#endif
        "conpty.dll", "OpenConsole.exe", "cleartty.ini"};
    static wchar_t startup_environment[4096];

    before_each() {
        /* Observe the terminal's physical cell grid without cross-process DPI
         * virtualization of Win32 rectangles and DC coordinates. */
        previous_dpi = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        check_not_null(previous_dpi);
        expected_crash = false;
    }

    after_each() {
        if (window_probe_owned != NULL) {
            (void)DestroyWindow(window_probe_owned); window_probe_owned = NULL;
        }
        if (window_probe_decoy != NULL) {
            (void)DestroyWindow(window_probe_decoy); window_probe_decoy = NULL;
        }
        if (window_probe_root != NULL) {
            (void)DestroyWindow(window_probe_root); window_probe_root = NULL;
        }
        if (window_probe_class != 0) {
            (void)UnregisterClassW(L"ClearTTY_Surface", GetModuleHandleW(NULL));
            window_probe_class = 0;
        }
        if (tab_exit_event != NULL) { (void)CloseHandle(tab_exit_event); tab_exit_event = NULL; }
        if (job != NULL) { (void)CloseHandle(job); job = NULL; }
        if (debugger.thread != NULL) {
            /* Closing the fixture job ends even a hung child. The debugger must
             * continue its exit event before any context/handle is reclaimed. */
            (void)WaitForSingleObject(debugger.thread, INFINITE);
            (void)CloseHandle(debugger.thread);
        }
        if (debugger.ready != NULL) (void)CloseHandle(debugger.ready);
        if (process.hProcess != NULL) {
            (void)WaitForSingleObject(process.hProcess, 5000u);
            (void)CloseHandle(process.hProcess);
        }
        if (process.hThread != NULL) (void)CloseHandle(process.hThread);
        ZeroMemory(&process, sizeof(process));
        if (startup_directory_created) {
            wchar_t path[1024];
            for (unsigned i = 0u; i < startup_file_count; ++i) {
                check_true(fixture_native_path(startup_directory, startup_files[i], path));
                check_true(DeleteFileW(path) != 0);
            }
            check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, startup_directory, -1, path, 1024) > 0);
            check_true(RemoveDirectoryW(path) != 0);
            startup_directory_created = false; startup_file_count = 0u;
        }
        if (previous_dpi != NULL) (void)SetThreadDpiAwarenessContext(previous_dpi);
        previous_dpi = NULL;
        free(dump_contents); dump_contents = NULL;
        if (reload_config_created) {
            BOOL removed = DeleteFileW(reload_config_path);
            reload_config_created = false;
            reload_config_path[0] = L'\0';
            check_true(removed != 0);
        }
        if (reload_keys_created) {
            BOOL removed = DeleteFileW(reload_keys_path);
            reload_keys_created = false;
            reload_keys_path[0] = L'\0';
            check_true(removed != 0);
        }
        if (debugger.exception_code != 0u && !expected_crash)
            info("Unhandled exception 0x%08lx; minidump %s; dump error %lu",
                debugger.exception_code, debugger.dump_path, debugger.dump_error);
        {
            DWORD debug_error = debugger.debug_error;
            DWORD start_error = debugger.start_error;
            DWORD unexpected_exception = expected_crash ? 0u : debugger.exception_code;
            debugger = (app_debug_session){0};
            check_equal(debug_error, (DWORD)0u);
            check_equal(start_error, (DWORD)0u);
            check_equal(unexpected_exception, (DWORD)0u);
        }
    }

    for (unsigned kind = 0u; kind < 2u; ++kind) {
    it("strict failure: preserves uncovered output but rejects malformed UTF-16 kind=%u", kind) {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH L"\\\" --strict-error\"" GTY_TEST_PRIMARY_ARGS;
        HWND window = start_app(command, &process, &job, &debugger);
        DWORD exit_code;
        check_not_null(window); check_true(wait_for_title(window, L"strict-ready"));
        check_true(PostMessageW(window, WM_CHAR, kind == 0u ? 'n' : 0xdc00u, 0) != 0);
        if (kind == 0u) {
            check_true(wait_for_title(window, L"missing-ready"));
            check_equal(WaitForSingleObject(process.hProcess, 0u), WAIT_TIMEOUT);
            check_true(PostMessageW(window, WM_CHAR, 'x', 0) != 0);
        }
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, kind == 0u ? (DWORD)0u : (DWORD)1u);
    }
    }

    for (unsigned kind = 0u; kind < 2u; ++kind) {
    it("strict failure: exits when a session action exceeds capacity kind=%u", kind) {
        enum { pane_limit=4,tab_limit=GTY_TEST_TAB_LIMIT };
        char path[1024],narrow[4096],config[2048]; wchar_t command[4096];
        int length=fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/strict-quota-{}-{}-{}.ini",GetCurrentProcessId(),GetTickCount64(),kind);
        check_true(length>0 && (size_t)length<sizeof(path));
        check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path,-1,reload_config_path,1024)>0);
        /* This scenario owns its quota. The general primary fixture permits16
         * panes; opening a fifth pane there is valid, not an over-quota action. */
        check_less(strlen(CLEARTTY_PRIMARY_FONT_PATH)+256u,sizeof(config));
        length=fmt(config,sizeof(config),"[limits]\nwindows_max=8\nsessions_max=64\ntabs_max={}\nruntime_threads_max=1024\n"
            "panes_per_tab_max={}\ngpu_storage_bytes_max=1073741824\n[font]\nfile={}\n",tab_limit,pane_limit,CLEARTTY_PRIMARY_FONT_PATH);
        check_true(length>0 && (size_t)length<sizeof(config));
        check_true(write_fixture_config(reload_config_path,config,CREATE_NEW)); reload_config_created=true;
        length=fmt(narrow,sizeof(narrow),"\"{}\" --command \"\\\"{}\\\" --tab-session\" --config \"{}\" --keybinds \"{}\"",
            CLEARTTY_APP_PATH,CLEARTTY_PTY_CHILD_PATH,path,CLEARTTY_SPLITS_KEYS_PATH);
        check_true(length>0 && (size_t)length<sizeof(narrow));
        check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,narrow,-1,command,4096)>0);
        HWND window = start_app(command, &process, &job, &debugger);
        DWORD exit_code;
        check_not_null(window); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        unsigned maximum = kind == 0u ? pane_limit : tab_limit;
        unsigned key = kind == 0u ? VK_F2 : VK_F5;
        for (unsigned i = 1u; i < maximum; ++i) {
            check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0);
            check_true(wait_for_title(window, L"tab-green"));
            check_true(PostMessageW(window, WM_KEYDOWN, key, 0) != 0);
            check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        }
        check_true(PostMessageW(window, WM_KEYDOWN, key, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)1u);
    }
    }

    for (unsigned kind = 0u; kind < 2u; ++kind) {
    it("config reload: exits on rejected config kind=%u", kind) {
        char path[1024], narrow[4096]; wchar_t command[4096];
        const char *invalid[] = {"[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nfallback_axes=none", GTY_TEST_PRIMARY_TEXT "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nweight=650"};
        HWND window; DWORD exit_code;
        int length = fmt(path, sizeof(path), CLEARTTY_TEST_DUMP_DIR "/cleartty-strict-{}-{}.ini",
            GetCurrentProcessId(), GetTickCount64());
        check_true(length > 0 && (size_t)length < sizeof(path));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, reload_config_path, 1024) > 0);
        check_true(write_fixture_config(reload_config_path, GTY_TEST_PRIMARY_TEXT "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nweight=400", CREATE_NEW)); reload_config_created = true;
        length = fmt(narrow, sizeof(narrow), "\"{}\" --command \"\\\"{}\\\" --strict-error\" --config \"{}\" --keybinds \"{}\"",
            CLEARTTY_APP_PATH, CLEARTTY_PTY_CHILD_PATH, path, CLEARTTY_RELOAD_KEYS_PATH);
        check_true(length > 0 && (size_t)length < sizeof(narrow));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, narrow, -1, command, 4096) > 0);
        window = start_app(command, &process, &job, &debugger);
        check_not_null(window); check_true(wait_for_title(window, L"strict-ready"));
        check_true(write_fixture_config(reload_config_path, invalid[kind], TRUNCATE_EXISTING));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F8, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)1u);
    }
    }

    it("strict failure: exits when the palette filter exceeds capacity") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --strict-error\" --keybinds \"" CLEARTTY_PALETTE_KEYS_PATH L"\"" GTY_TEST_PRIMARY_ARGS;
        wchar_t excessive[130]; DWORD exit_code;
        HWND window = start_app(command, &process, &job, &debugger);
        check_not_null(window); check_true(wait_for_title(window, L"strict-ready"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F4, 0) != 0);
        HWND palette = wait_for_owned_dialog(window, GTY_IDC_PALETTE_FILTER); check_not_null(palette);
        for (size_t i = 0u; i < 129u; ++i) excessive[i] = L'x'; excessive[129] = L'\0';
        check_true(SendDlgItemMessageW(palette, GTY_IDC_PALETTE_FILTER, WM_SETTEXT, 0u, (LPARAM)excessive) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)1u);
    }

    for (unsigned option = 0u; option < 3u; ++option) {
    it("strict failure: rejects withdrawn font option %u before opening a surface", option) {
        wchar_t file[] = L"\"" CLEARTTY_APP_PATH L"\" --font missing.ttf";
        wchar_t family[] = L"\"" CLEARTTY_APP_PATH L"\" --font-family SimSun";
        wchar_t fallback[] = L"\"" CLEARTTY_APP_PATH L"\" --fallback-font missing.ttf";
        wchar_t *commands[] = {file, family, fallback}; wchar_t *command = commands[option];
        app_window_search error = {0}, surface = {0};
        DWORD exit_code;
        bool found = false;
        bool debug = debug_child_enabled(&debugger);
        check_true(start_child_process(command, &process, &job, &debugger, debug));
        error.process_id = surface.process_id = process.dwProcessId;
        ULONGLONG deadline = GetTickCount64() + 3000u;
        do {
            (void)EnumWindows(find_startup_error, (LPARAM)&error);
            if (error.window != NULL) (void)EnumChildWindows(error.window, find_invalid_argument_text, (LPARAM)&found);
            if (!found) Sleep(10u);
        } while (!found && GetTickCount64() < deadline);
        check_not_null(error.window); check_true(found);
        (void)EnumWindows(find_app_window, (LPARAM)&surface); check_null(surface.window);
        check_true(PostMessageW(error.window, WM_CLOSE, 0u, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)1u);
    }
    }

    for (unsigned kind = 0u; kind < 7u; ++kind) {
    group("%s",kind==0u?"native initial pixels:":"configuration error integration:") {
    it("font config integration: launches without arguments and SDK PATH for config kind=%u", kind) {
        wchar_t source[1024], destination[1024], command[2048];
        char command_utf8[4096], environment[4096], windows[MAX_PATH]; DWORD exit_code;
        const char *configs[] = {"[app]\ncommand=cmd.exe /d\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nfamily=SimSun\n", NULL, "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nsize_pt=12\n",
            "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nfile=missing.ttf\nfamily=SimSun\n", "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nfile=missing.ttf\n",
            "include=\"missing.ini\"\n", "include=\"cleartty.ini\"\n"};
        int length = fmt(startup_directory, sizeof(startup_directory), CLEARTTY_TEST_DUMP_DIR "/font-config-\xe4\xb8\xad\xe6\x96\x87-{}-{}",
            GetCurrentProcessId(), GetTickCount64());
        check_true(length > 0 && (size_t)length < sizeof(startup_directory));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, startup_directory, -1, destination, 1024) > 0);
        check_true(CreateDirectoryW(destination, NULL) != 0); startup_directory_created = true;
        for (unsigned i = 0u; i+1u < sizeof(startup_files)/sizeof(*startup_files); ++i) {
            check_true(fixture_native_path(CLEARTTY_APP_BIN_DIR, startup_files[i], source));
            check_true(fixture_native_path(startup_directory, startup_files[i], destination));
            BOOL copied=CopyFileW(source,destination,TRUE);
            if (!copied) info("Startup payload %s copy failed: %lu",startup_files[i],(unsigned long)GetLastError());
            check_true(copied!=0); ++startup_file_count;
        }
        if (configs[kind] != NULL) {
            check_true(fixture_native_path(startup_directory, "cleartty.ini", destination));
            check_true(write_fixture_config(destination, configs[kind], CREATE_NEW)); ++startup_file_count;
        }
        UINT size = GetWindowsDirectoryA(windows, MAX_PATH); check_true(size > 0u && size < MAX_PATH);
        length = fmt(environment, sizeof(environment), "ComSpec={}/System32/cmd.exe\x1f" "PATH={}/System32\x1f" "SystemRoot={}\x1f",
            windows, windows, windows);
        check_true(length > 0 && (size_t)length < sizeof(environment));
        for (int i = 0; i < length; ++i) if (environment[i] == '\x1f') environment[i] = '\0';
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, environment, length + 1, startup_environment, 4096) > 0);
        debugger.environment = startup_environment;
        if (kind == 0u) debugger.show = SW_SHOWNORMAL;
        length = fmt(command_utf8, sizeof(command_utf8), "\"{}/cleartty.exe\"", startup_directory);
        check_true(length > 0 && (size_t)length < sizeof(command_utf8));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, command_utf8, -1, command, 2048) > 0);
        if (kind == 0u) {
            HWND window = start_app(command, &process, &job, &debugger); check_not_null(window);
            check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
            check_true(wait_for_contrast_text(window));
            const wchar_t input[] = L"exit 23\r";
            for (size_t i = 0u; i < sizeof(input) / sizeof(*input) - 1u; ++i)
                check_true(PostMessageW(window, WM_CHAR, input[i], 0) != 0);
        } else {
            app_window_search error = {0}, surface = {0};
            const wchar_t *tokens[]={NULL,NULL,L"Token: font.file or font.family",L"Token: font.file and font.family",NULL,
                L"Token: missing.ini",L"Token: cleartty.ini"};
            config_error_text_probe probe={.source_required=kind!=4u,.token=tokens[kind]};
            check_true(start_child_process(command, &process, &job, &debugger, debug_child_enabled(&debugger)));
            error.process_id = surface.process_id = process.dwProcessId;
            ULONGLONG deadline = GetTickCount64() + 3000u;
            do {
                (void)EnumWindows(find_startup_error, (LPARAM)&error);
                if (error.window != NULL) (void)EnumChildWindows(error.window, find_config_error_text, (LPARAM)&probe);
                if (!probe.found) Sleep(10u);
            } while (!probe.found && GetTickCount64() < deadline);
            check_not_null(error.window); check_true(probe.found);
            (void)EnumWindows(find_app_window, (LPARAM)&surface); check_null(surface.window);
            check_true(PostMessageW(error.window, WM_CLOSE, 0u, 0) != 0);
        }
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, kind == 0u ? (DWORD)23u : (DWORD)1u);
    }
    }
    }
    it("selection integration: selects words Chinese wide halves and whole-word drags then clears on output") {
        wchar_t command[] = L"\"" CLEARTTY_LINK_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --selection-text\" --config \"" CLEARTTY_SPLITS_CJK_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger);
        RECT client; int cw, ch; DWORD exit_code;
        check_not_null(window); check_true(wait_for_title(window, L"selection-ready"));
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(GetClientRect(window, &client) != 0); cw = client.right / 80; ch = client.bottom / 12;
        check_true(cw > 2 && ch > 2);
        /* Use the existing fixture's virtual-pointer isolation, never move the
         * user's pointer. Sent test motion still reaches production routing. */
        (void)SendMessageW(window, WM_KEYDOWN, VK_CONTROL, 0); (void)SendMessageW(window, WM_KEYUP, VK_CONTROL, 0);
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(2 * cw + 1, 1));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(2 * cw + 1, 1));
        (void)SendMessageW(window, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(2 * cw + 1, 1));
        check_true(wait_for_capture(window, true));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(2 * cw + 1, 1));
        check_true(wait_for_pixel(window, 1, 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 4 * cw + 1, 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 5 * cw + 1, 1, RGB(0, 0, 0)));
        (void)SendMessageW(window, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(2 * cw + 1, 1));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(9 * cw + 1, 1));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(9 * cw + 1, 1));
        check_true(wait_for_pixel(window, 15 * cw + 1, 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 16 * cw + 1, 1, RGB(0, 0, 0)));
        (void)SendMessageW(window, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(9 * cw + 1, 1));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(2 * cw + 1, 1));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(2 * cw + 1, 1));
        check_true(wait_for_pixel(window, 1, 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 15 * cw + 1, 1, RGB(38, 79, 120)));
        (void)SendMessageW(window, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(cw + 1, ch + 1));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(cw + 1, ch + 1));
        check_true(wait_for_pixel(window, 3 * cw + 1, ch + 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 4 * cw + 1, ch + 1, RGB(0, 0, 0)));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"selection-replaced"));
        check_true(wait_for_pixel(window, 3 * cw + 1, ch + 1, RGB(0, 0, 0)));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("selection integration: Ctrl Shift drag highlights a rectangle and complete Chinese edge glyphs") {
        wchar_t command[] = L"\"" CLEARTTY_LINK_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --selection-text\" --config \"" CLEARTTY_HISTORY_CJK_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger);
        RECT client; DWORD exit_code;
        check_not_null(window); check_true(wait_for_title(window, L"selection-ready"));
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(GetClientRect(window, &client) != 0);
        int cw = client.right / 40, ch = client.bottom / 4; check_true(cw > 2 && ch > 2);
        (void)SendMessageW(window, WM_KEYDOWN, VK_CONTROL, 0); (void)SendMessageW(window, WM_KEYUP, VK_CONTROL, 0);
        WPARAM mods = MK_LBUTTON | MK_CONTROL | MK_SHIFT;
        (void)SendMessageW(window, WM_LBUTTONDOWN, mods, MAKELPARAM(2 * cw + 1, 1));
        (void)SendMessageW(window, WM_MOUSEMOVE, mods, MAKELPARAM(cw + 1, ch + 1));
        (void)SendMessageW(window, WM_LBUTTONUP, MK_CONTROL | MK_SHIFT, MAKELPARAM(cw + 1, ch + 1));
        check_true(wait_for_capture(window, false));
        check_true(wait_for_pixel(window, 1, 1, RGB(0, 0, 0)));
        check_true(wait_for_pixel(window, cw + 1, 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 2 * cw + 1, 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 3 * cw + 1, 1, RGB(0, 0, 0)));
        check_true(wait_for_pixel(window, 1, ch + 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 3 * cw + 1, ch + 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 4 * cw + 1, ch + 1, RGB(0, 0, 0)));
        check_true(PostMessageW(window, WM_CLOSE, 0u, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("selection integration: timer scrolls a captured rectangle in both directions and stops on parser cancellation") {
        wchar_t command[] = L"\"" CLEARTTY_LINK_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --selection-rows\" --config \"" CLEARTTY_HISTORY_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger);
        RECT client; DWORD exit_code; SCROLLINFO scroll = {0};
        check_not_null(window); check_true(wait_for_title(window, L"rows-zero"));
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(GetClientRect(window, &client) != 0);
        int cw = client.right / 40, ch = client.bottom / 4; check_true(cw > 2 && ch > 2);
        (void)SendMessageW(window, WM_KEYDOWN, VK_CONTROL, 0); (void)SendMessageW(window, WM_KEYUP, VK_CONTROL, 0);
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"rows-one"));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"rows-two"));
        WPARAM mods = MK_LBUTTON | MK_CONTROL | MK_SHIFT;
        (void)SendMessageW(window, WM_LBUTTONDOWN, mods, MAKELPARAM(2 * cw + 1, 3 * ch + 1));
        (void)SendMessageW(window, WM_MOUSEMOVE, mods, MAKELPARAM(1, -1));
        (void)SendMessageW(window, WM_TIMER, 1u, 0);
        scroll.cbSize = sizeof(scroll); scroll.fMask = SIF_ALL;
        check_true(GetScrollInfo(window, SB_VERT, &scroll) != 0);
        check_equal(scroll.nPos, 0); check_true(scroll.nMax >= 4);
        check_true(wait_for_capture(window, true));
        check_true(wait_for_pixel(window, 2 * cw + 1, 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 3 * cw + 1, 1, RGB(0, 0, 0)));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(1, -1));
        check_true(wait_for_capture(window, false));
        (void)SendMessageW(window, WM_LBUTTONDOWN, mods, MAKELPARAM(1, 1));
        (void)SendMessageW(window, WM_MOUSEMOVE, mods, MAKELPARAM(2 * cw + 1, client.bottom + 1));
        (void)SendMessageW(window, WM_TIMER, 1u, 0);
        check_true(GetScrollInfo(window, SB_VERT, &scroll) != 0);
        check_equal(scroll.nPos, scroll.nMax - (int)scroll.nPage + 1);
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(2 * cw + 1, client.bottom + 1));
        check_true(wait_for_capture(window, false));
        check_true(wait_for_pixel(window, 2 * cw + 1, 3 * ch + 1, RGB(38, 79, 120)));
        (void)SendMessageW(window, WM_VSCROLL, SB_TOP, 0);
        check_true(wait_for_pixel(window, 2 * cw + 1, 1, RGB(38, 79, 120)));
        (void)SendMessageW(window, WM_VSCROLL, SB_BOTTOM, 0);
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(1, 1));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(4 * cw + 1, 1));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"rows-three"));
        (void)SendMessageW(window, WM_TIMER, 1u, 0);
        check_true(wait_for_capture(window, false)); check_true(IsWindow(window) != 0);
        check_true(wait_for_pixel(window, 1, 1, RGB(0, 0, 0)));
        check_true(PostMessageW(window, WM_CLOSE, 0u, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("selection integration: follows completed highlights during output scrolling and clears edited ranges") {
        wchar_t command[] = L"\"" CLEARTTY_LINK_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --selection-rows\" --config \"" CLEARTTY_HISTORY_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger);
        RECT client; int cw, ch; DWORD exit_code;
        check_not_null(window); check_true(wait_for_title(window, L"rows-zero"));
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(GetClientRect(window, &client) != 0); cw = client.right / 40; ch = client.bottom / 4;
        check_true(cw > 2 && ch > 2);
        (void)SendMessageW(window, WM_KEYDOWN, VK_CONTROL, 0); (void)SendMessageW(window, WM_KEYUP, VK_CONTROL, 0);
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"rows-one"));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(1, ch + 1));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(8 * cw + 1, 3 * ch + 1));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(8 * cw + 1, 3 * ch + 1));
        check_true(wait_for_pixel(window, 15 * cw + 1, ch + 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 5 * cw + 1, 3 * ch + 1, RGB(38, 79, 120)));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"rows-two"));
        check_true(wait_for_pixel(window, 15 * cw + 1, 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 5 * cw + 1, 2 * ch + 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 5 * cw + 1, 3 * ch + 1, RGB(0, 0, 0)));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"rows-three"));
        check_true(wait_for_pixel(window, 15 * cw + 1, 1, RGB(0, 0, 0)));
        check_true(wait_for_pixel(window, 5 * cw + 1, 2 * ch + 1, RGB(0, 0, 0)));
        check_true(PostMessageW(window, WM_CLOSE, 0u, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("selection integration: promotes a triple click to visual lines and cancels pending promotion") {
        wchar_t command[] = L"\"" CLEARTTY_LINK_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --selection-text\" --config \"" CLEARTTY_SPLITS_CJK_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger);
        RECT client; int cw, ch; DWORD exit_code;
        check_not_null(window); check_true(wait_for_title(window, L"selection-ready"));
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(GetClientRect(window, &client) != 0); cw = client.right / 80; ch = client.bottom / 12;
        (void)SendMessageW(window, WM_KEYDOWN, VK_CONTROL, 0); (void)SendMessageW(window, WM_KEYUP, VK_CONTROL, 0);
        (void)SendMessageW(window, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(2 * cw + 1, 1));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(2 * cw + 1, 1));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(2 * cw + 1, 1));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(2 * cw + 1, 1));
        check_true(wait_for_pixel(window, 70 * cw + 1, 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 70 * cw + 1, ch + 1, RGB(0, 0, 0)));
        (void)SendMessageW(window, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(2 * cw + 1, 1));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(2 * cw + 1, 1));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(2 * cw + 1, 1));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(7 * cw + 1, 2 * ch + 1));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(7 * cw + 1, 2 * ch + 1));
        check_true(wait_for_pixel(window, 70 * cw + 1, 2 * ch + 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 70 * cw + 1, 3 * ch + 1, RGB(0, 0, 0)));
        (void)SendMessageW(window, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(2 * cw + 1, 1));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(2 * cw + 1, 1));
        (void)SendMessageW(window, WM_CANCELMODE, 0u, 0);
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(2 * cw + 1, 1));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(2 * cw + 1, 1));
        check_true(wait_for_pixel(window, 70 * cw + 1, 1, RGB(0, 0, 0)));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"selection-replaced"));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("selection integration: Shift double-click stays local while a plain double-click follows negotiated mouse reports") {
        wchar_t command[] = L"\"" CLEARTTY_LINK_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --tab-session\" --config \"" CLEARTTY_SPLITS_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger);
        RECT client; int cw, ch; DWORD exit_code;
        check_not_null(window); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(GetClientRect(window, &client) != 0); cw = client.right / 80; ch = client.bottom / 12;
        (void)SendMessageW(window, WM_KEYDOWN, VK_CONTROL, 0); (void)SendMessageW(window, WM_KEYUP, VK_CONTROL, 0);
        check_true(PostMessageW(window, WM_CHAR, 'm', 0) != 0); check_true(wait_for_title(window, L"tab-mouse-ready"));
        (void)SendMessageW(window, WM_LBUTTONDBLCLK, MK_LBUTTON | MK_SHIFT, MAKELPARAM(cw + 1, 1));
        (void)SendMessageW(window, WM_LBUTTONUP, MK_SHIFT, MAKELPARAM(cw + 1, 1));
        check_true(wait_for_pixel(window, 2 * cw + 1, 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 3 * cw + 1, 1, RGB(0, 0, 200)));
        (void)SendMessageW(window, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(cw + 1, ch + 1));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(cw + 1, ch + 1));
        check_true(wait_for_title(window, L"tab-mouse-local")); /* Exact pair; no Shift-gesture leak. */
        check_true(PostMessageW(window, WM_CHAR, 'z', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("preedit integration: displays a native composition underline cancels and commits Unicode exactly once") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --ime-preedit\" --config \"" CLEARTTY_HISTORY_CJK_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger); RECT client; DWORD exit_code;
        check_not_null(window); check_true(wait_for_title(window, L"ime-ready"));
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_SHOWWINDOW) != 0);
        check_true(GetClientRect(window, &client) != 0); int cw = client.right / 40, ch = client.bottom / 4;
        check_true(cw > 2 && ch > 3);
        (void)SendMessageW(window, WM_SETFOCUS, 0u, 0);
        GUITHREADINFO gui = {0}; gui.cbSize = sizeof(gui);
        check_true(GetGUIThreadInfo(GetWindowThreadProcessId(window, NULL), &gui) != 0); check_true(gui.hwndCaret == window);
        LONG base_top = gui.rcCaret.top, base_left = gui.rcCaret.left;
        (void)SendMessageW(window, WM_IME_STARTCOMPOSITION, 0u, 0);
        (void)SendMessageW(window, WM_IME_COMPOSITION, 0x4e2du, CS_INSERTCHAR);
        check_true(GetGUIThreadInfo(GetWindowThreadProcessId(window, NULL), &gui) != 0);
        check_equal(gui.rcCaret.left, base_left + (LONG)(2 * cw)); check_equal(gui.rcCaret.top, base_top);
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_SHOWWINDOW) != 0);
        check_true(wait_for_pixel(window, (int)base_left, (int)base_top + ch - 1, RGB(255,255,255)));
        check_true(wait_for_pixel(window, (int)base_left, (int)base_top + 1, RGB(32,32,32)));
        (void)SendMessageW(window, WM_IME_COMPOSITION, 0u, 0);
        check_true(wait_for_pixel(window, (int)base_left, (int)base_top + ch - 1, RGB(0,0,0)));
        (void)SendMessageW(window, WM_IME_COMPOSITION, 0x4e2du, CS_INSERTCHAR | CS_NOMOVECARET);
        check_true(wait_for_pixel(window, (int)base_left + cw, (int)base_top + ch - 1, RGB(255,255,255)));
        (void)SendMessageW(window, WM_IME_CHAR, 0x4e2du, 0);
        (void)SendMessageW(window, WM_IME_ENDCOMPOSITION, 0u, 0);
        check_true(wait_for_title(window, L"ime-committed"));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }
    it("preedit integration: malformed native composition text fails instead of showing replacement characters") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --ime-preedit\" --config \"" CLEARTTY_HISTORY_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger); DWORD exit_code;
        check_not_null(window); check_true(wait_for_title(window, L"ime-ready"));
        (void)SendMessageW(window, WM_SETFOCUS, 0u, 0);
        GUITHREADINFO gui = {0}; gui.cbSize = sizeof(gui);
        check_true(GetGUIThreadInfo(GetWindowThreadProcessId(window, NULL), &gui) != 0); check_true(gui.hwndCaret == window);
        (void)SendMessageW(window, WM_IME_STARTCOMPOSITION, 0u, 0);
        (void)SendMessageW(window, WM_IME_COMPOSITION, 0xd800u, CS_INSERTCHAR);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)1u);
    }
    it("link picker integration: navigates targets with native keys and opens exactly the selected URI") {
        wchar_t command[] = L"\"" CLEARTTY_LINK_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --link-picker\" --config \"" CLEARTTY_HISTORY_CONFIG_PATH
            L"\" --keybinds \"" CLEARTTY_LINKS_KEYS_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger), dialog, list, preview; DWORD exit_code;
        check_not_null(window); check_true(wait_for_title(window, L"links-ready"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F7, 0) != 0);
        dialog = wait_for_owned_dialog(window, GTY_IDC_LINKS_LIST); check_not_null(dialog);
        list = GetDlgItem(dialog, GTY_IDC_LINKS_LIST); preview = GetDlgItem(dialog, GTY_IDC_LINKS_TARGET);
        check_true(wait_for_list_count(list, 2)); check_true(IsWindowEnabled(window) == 0);
        check_true((GetWindowLongPtrW(list,GWL_STYLE) & WS_TABSTOP) != 0);
        check_true((GetWindowLongPtrW(preview,GWL_STYLE) & (WS_TABSTOP | ES_READONLY)) == (WS_TABSTOP | ES_READONLY));
        check_true(wait_for_control_text(preview, L"https://first.invalid/target"));
        check_true(PostMessageW(list, WM_KEYDOWN, VK_DOWN, 1) != 0);
        check_true(wait_for_control_text(preview, L"https://second.invalid/path"));
        check_true(PostMessageW(list, WM_KEYDOWN, VK_HOME, 1) != 0);
        check_true(wait_for_control_text(preview, L"https://first.invalid/target"));
        check_true(PostMessageW(list, WM_KEYDOWN, VK_END, 1) != 0);
        check_true(wait_for_control_text(preview, L"https://second.invalid/path"));
        check_true(PostMessageW(window, WM_CHAR, 'x', 0) != 0); /* Modal gate must exclude terminal input. */
        check_true(PostMessageW(window, WM_KEYDOWN, VK_LEFT, 0) != 0);
        check_true(PostMessageW(list, WM_KEYDOWN, VK_RETURN, 1) != 0);
        check_true(wait_for_window_closed(dialog)); check_true(IsWindowEnabled(window) != 0);
        check_true(wait_for_title(window, L"https://second.invalid/path"));
        check_equal((UINT_PTR)GetPropW(window, GTY_TEST_LINK_OPEN_COUNT), (UINT_PTR)1u);
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"links-replaced"));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }
    it("link picker integration: previews a complete wrapped target and Escape does not open it") {
        wchar_t command[] = L"\"" CLEARTTY_LINK_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --logical-text\" --config \"" CLEARTTY_HISTORY_CONFIG_PATH
            L"\" --keybinds \"" CLEARTTY_LINKS_KEYS_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger), dialog; DWORD exit_code;
        check_not_null(window); check_true(wait_for_title(window, L"logical-ready"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F7, 0) != 0);
        dialog = wait_for_owned_dialog(window, GTY_IDC_LINKS_LIST); check_not_null(dialog);
        check_true(wait_for_list_count(GetDlgItem(dialog,GTY_IDC_LINKS_LIST), 1));
        check_true(wait_for_control_text(GetDlgItem(dialog,GTY_IDC_LINKS_TARGET),
            L"https://example.invalid/this/path/continues/across/multiple/terminal/rows?x=1&y=2"));
        check_true(PostMessageW(GetDlgItem(dialog,GTY_IDC_LINKS_LIST), WM_KEYDOWN, VK_ESCAPE, 1) != 0);
        check_true(wait_for_window_closed(dialog)); check_true(IsWindowEnabled(window) != 0);
        check_equal((UINT_PTR)GetPropW(window, GTY_TEST_LINK_OPEN_COUNT), (UINT_PTR)0u);
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"logical-replaced"));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }
    it("link picker integration: cancels before owner resize and presents an empty non-activating list") {
        wchar_t command[] = L"\"" CLEARTTY_LINK_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --link-picker\" --config \"" CLEARTTY_HISTORY_CONFIG_PATH
            L"\" --keybinds \"" CLEARTTY_LINKS_KEYS_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger), dialog; RECT bounds; DWORD exit_code;
        check_not_null(window); check_true(wait_for_title(window, L"links-ready"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F7, 0) != 0);
        dialog = wait_for_owned_dialog(window, GTY_IDC_LINKS_LIST); check_not_null(dialog);
        check_true(GetWindowRect(window, &bounds) != 0);
        check_true(SetWindowPos(window, NULL, 0, 0, bounds.right - bounds.left + 24, bounds.bottom - bounds.top,
            SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        check_true(wait_for_window_closed(dialog));
        check_equal((UINT_PTR)GetPropW(window, GTY_TEST_LINK_OPEN_COUNT), (UINT_PTR)0u);
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"links-replaced"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F7, 0) != 0);
        dialog = wait_for_owned_dialog(window, GTY_IDC_LINKS_LIST); check_not_null(dialog);
        check_true(wait_for_list_count(GetDlgItem(dialog,GTY_IDC_LINKS_LIST), 0));
        check_true(IsWindowEnabled(GetDlgItem(dialog,IDOK)) == 0);
        check_true(wait_for_title(GetDlgItem(dialog,GTY_IDC_LINKS_STATUS), L"No links in visible viewport."));
        check_true(PostMessageW(GetDlgItem(dialog,IDCANCEL), WM_KEYDOWN, VK_ESCAPE, 1) != 0);
        check_true(wait_for_window_closed(dialog));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }
    it("link picker integration: palette dispatch opens Links and owner shutdown destroys its dialog") {
        wchar_t command[] = L"\"" CLEARTTY_LINK_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --link-picker\" --config \"" CLEARTTY_HISTORY_CONFIG_PATH
            L"\" --keybinds \"" CLEARTTY_LINKS_KEYS_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger), palette, dialog; DWORD exit_code;
        check_not_null(window); check_true(wait_for_title(window, L"links-ready"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F4, 0) != 0);
        palette = wait_for_owned_dialog(window, GTY_IDC_PALETTE_FILTER); check_not_null(palette);
        check_true(SendMessageW(GetDlgItem(palette,GTY_IDC_PALETTE_FILTER), WM_SETTEXT, 0u, (LPARAM)L"links") != 0);
        check_true(wait_for_list_count(GetDlgItem(palette,GTY_IDC_PALETTE_COMMANDS), 1));
        check_true(PostMessageW(GetDlgItem(palette,GTY_IDC_PALETTE_FILTER), WM_KEYDOWN, VK_RETURN, 1) != 0);
        dialog = wait_for_owned_dialog(window, GTY_IDC_LINKS_LIST); check_not_null(dialog);
        check_true(wait_for_window_closed(palette));
        check_true(PostMessageW(window, WM_CLOSE, 0u, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
        check_true(IsWindow(dialog) == 0);
    }
    it("hyperlink integration: completes an unchanged OSC link press and release through the native opener boundary") {
        wchar_t command[] = L"\"" CLEARTTY_LINK_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --hyperlinks\" --config \"" CLEARTTY_SPLITS_CJK_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger);
        DWORD exit_code;
        RECT client;
        HWND tip;
        check_not_null(window); check_true(wait_for_title(window, L"hyperlink-ready"));
        /* Fixture pointer adapter supplies a stable (1,1), without moving the
         * user's pointer. No WM_MOUSEMOVE is sent before the Control press. */
        (void)SendMessageW(window, WM_KEYDOWN, VK_CONTROL, 0);
        tip = owned_link_tooltip(window); check_not_null(tip);
        (void)SendMessageW(window, WM_KEYUP, VK_CONTROL, 0); check_true(IsWindowVisible(tip) == 0);
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_CONTROL | MK_LBUTTON, MAKELPARAM(1, 1));
        check_true(wait_for_capture(window, true));
        (void)SendMessageW(window, WM_LBUTTONUP, MK_CONTROL, MAKELPARAM(1, 1));
        check_true(wait_for_capture(window, false));
        check_true(wait_for_title(window, L"https://example.invalid/a?x=1&y=2"));
        check_true(GetClientRect(window, &client) != 0);
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_CONTROL | MK_LBUTTON, MAKELPARAM(1, 3 * (client.bottom / 12) + 1));
        check_true(wait_for_capture(window, true));
        (void)SendMessageW(window, WM_LBUTTONUP, MK_CONTROL, MAKELPARAM(1, 3 * (client.bottom / 12) + 1));
        check_true(wait_for_capture(window, false));
        check_true(wait_for_title(window, L"https://plain.invalid/p?q=1&v=2"));
        check_equal((UINT_PTR)GetPropW(window, GTY_TEST_LINK_OPEN_COUNT), (UINT_PTR)2u);
        /* Sent motion must reach production routing even though the fixture
         * isolates unsolicited physical-pointer motion. Leaving and returning
         * invalidates this click; a same-cell release cannot revive it. */
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_CONTROL | MK_LBUTTON, MAKELPARAM(1, 3 * (client.bottom / 12) + 1));
        check_true(wait_for_capture(window, true));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_CONTROL | MK_LBUTTON, MAKELPARAM((WORD)-20, 1));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_CONTROL | MK_LBUTTON, MAKELPARAM(1, 3 * (client.bottom / 12) + 1));
        (void)SendMessageW(window, WM_LBUTTONUP, MK_CONTROL, MAKELPARAM(1, 3 * (client.bottom / 12) + 1));
        check_true(wait_for_capture(window, false));
        check_equal((UINT_PTR)GetPropW(window, GTY_TEST_LINK_OPEN_COUNT), (UINT_PTR)2u);
        check_true(PostMessageW(window, WM_CLOSE, 0u, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("hyperlink integration: rejects a changed target on release and opens its replacement on a fresh click") {
        char name[128], narrow[4096]; wchar_t event_name[128], command[4096], title[256];
        int length; DWORD exit_code; HWND window;
        length = fmt(name, sizeof(name), "Local\\ClearTTY-link-open-{}-{}", GetCurrentProcessId(), GetTickCount64());
        check_true(length > 0 && (size_t)length < sizeof(name));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, event_name, 128) > 0);
        tab_exit_event = CreateEventW(NULL, TRUE, FALSE, event_name); check_not_null(tab_exit_event);
        length = fmt(narrow, sizeof(narrow), "\"{}\" --command \"\\\"{}\\\" --hyperlinks {}\" --config \"{}\"",
            CLEARTTY_LINK_APP_PATH, CLEARTTY_PTY_CHILD_PATH, name, CLEARTTY_SPLITS_CJK_CONFIG_PATH);
        check_true(length > 0 && (size_t)length < sizeof(narrow));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, narrow, -1, command, 4096) > 0);
        window = start_app(command, &process, &job, &debugger);
        check_not_null(window); check_true(wait_for_title(window, L"hyperlink-ready"));
        (void)SendMessageW(window, WM_KEYDOWN, VK_CONTROL, 0);
        (void)SendMessageW(window, WM_KEYUP, VK_CONTROL, 0);
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_CONTROL | MK_LBUTTON, MAKELPARAM(1, 1));
        check_true(wait_for_capture(window, true));
        check_true(SetEvent(tab_exit_event) != 0); check_true(wait_for_title(window, L"hyperlink-replaced"));
        check_true(wait_for_capture(window, true));
        (void)SendMessageW(window, WM_LBUTTONUP, MK_CONTROL, MAKELPARAM(1, 1));
        check_true(wait_for_capture(window, false));
        check_true(GetWindowTextW(window, title, 256) > 0); check_equal(wcscmp(title, L"hyperlink-replaced"), 0);
        check_equal((UINT_PTR)GetPropW(window, GTY_TEST_LINK_OPEN_COUNT), (UINT_PTR)0u);
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_CONTROL | MK_LBUTTON, MAKELPARAM(1, 1));
        check_true(wait_for_capture(window, true));
        (void)SendMessageW(window, WM_LBUTTONUP, MK_CONTROL, MAKELPARAM(1, 1));
        check_true(wait_for_capture(window, false));
        check_true(wait_for_title(window, L"https://replacement.invalid/"));
        check_equal((UINT_PTR)GetPropW(window, GTY_TEST_LINK_OPEN_COUNT), (UINT_PTR)1u);
        check_true(PostMessageW(window, WM_CLOSE, 0u, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("hyperlink integration: previews targets isolates cancelled clicks and rejects non-HTTP mouse activation") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --hyperlinks\" --config \"" CLEARTTY_SPLITS_CJK_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger), tip;
        RECT client; int cw, ch; DWORD exit_code;
        check_not_null(window); check_true(wait_for_title(window, L"hyperlink-ready"));
        check_true(GetClientRect(window, &client) != 0); cw = client.right / 80; ch = client.bottom / 12;
        check_true(cw > 1 && ch > 1);
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_CONTROL, MAKELPARAM(1, 1));
        tip = owned_link_tooltip(window); check_not_null(tip);
        /* Leave can race a posted hover when the physical pointer is elsewhere.
         * Assert owner/lifetime and explicit hiding without moving the user's pointer. */
        (void)SendMessageW(window, WM_MOUSELEAVE, 0u, 0); check_true(IsWindowVisible(tip) == 0);
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_CONTROL | MK_LBUTTON, MAKELPARAM(1, 1));
        check_true(wait_for_capture(window, true));
        (void)SendMessageW(window, WM_CHAR, 'x', 0);
        (void)SendMessageW(window, WM_CHAR, 0xd800u, 0);
        (void)SendMessageW(window, WM_KEYDOWN, VK_UP, 0);
        (void)SendMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0);
        check_true(wait_for_capture(window, false));
        (void)SendMessageW(window, WM_LBUTTONUP, MK_CONTROL, MAKELPARAM(1, 1));
        /* Disallowed file link consumes both edges without capture or selection. */
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_CONTROL | MK_LBUTTON, MAKELPARAM(1, ch + 1));
        check_true(wait_for_capture(window, false));
        (void)SendMessageW(window, WM_LBUTTONUP, MK_CONTROL, MAKELPARAM(1, ch + 1));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_CONTROL | MK_LBUTTON, MAKELPARAM(cw + 1, 2 * ch + 1));
        check_true(wait_for_capture(window, true)); /* Wide continuation resolves the same target. */
        (void)SendMessageW(window, WM_CANCELMODE, 0u, 0); check_true(wait_for_capture(window, false));
        (void)SendMessageW(window, WM_LBUTTONUP, MK_CONTROL, MAKELPARAM(cw + 1, 2 * ch + 1));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"hyperlink-replaced"));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"hyperlink-mouse"));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_CONTROL | MK_LBUTTON, MAKELPARAM(1, 1));
        check_true(wait_for_capture(window, true));
        (void)SendMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0); check_true(wait_for_capture(window, false));
        (void)SendMessageW(window, WM_LBUTTONUP, MK_CONTROL, MAKELPARAM(1, 1));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5 * cw + 1, 1));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(5 * cw + 1, 1));
        check_true(wait_for_title(window, L"hyperlink-done")); /* Child accepted exactly the ordinary pair. */
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("hyperlink integration: cancels captures on composition control release and resize during output replacement") {
        char name[128], narrow[4096]; wchar_t event_name[128], command[4096];
        RECT bounds; int length; DWORD exit_code; HWND window;
        length = fmt(name, sizeof(name), "Local\\ClearTTY-links-{}-{}", GetCurrentProcessId(), GetTickCount64());
        check_true(length > 0 && (size_t)length < sizeof(name));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, event_name, 128) > 0);
        tab_exit_event = CreateEventW(NULL, TRUE, FALSE, event_name); check_not_null(tab_exit_event);
        length = fmt(narrow, sizeof(narrow), "\"{}\" --command \"\\\"{}\\\" --hyperlinks {}\" --config \"{}\"",
            CLEARTTY_APP_PATH, CLEARTTY_PTY_CHILD_PATH, name, CLEARTTY_SPLITS_CJK_CONFIG_PATH);
        check_true(length > 0 && (size_t)length < sizeof(narrow));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, narrow, -1, command, 4096) > 0);
        window = start_app(command, &process, &job, &debugger);
        check_not_null(window); check_true(wait_for_title(window, L"hyperlink-ready"));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_CONTROL | MK_LBUTTON, MAKELPARAM(1, 1));
        check_true(wait_for_capture(window, true));
        (void)SendMessageW(window, WM_IME_STARTCOMPOSITION, 0u, 0); check_true(wait_for_capture(window, false));
        (void)SendMessageW(window, WM_IME_ENDCOMPOSITION, 0u, 0);
        (void)SendMessageW(window, WM_LBUTTONUP, MK_CONTROL, MAKELPARAM(1, 1));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_CONTROL | MK_LBUTTON, MAKELPARAM(1, 1));
        check_true(wait_for_capture(window, true));
        (void)SendMessageW(window, WM_KEYUP, VK_CONTROL, 0); check_true(wait_for_capture(window, false));
        (void)SendMessageW(window, WM_LBUTTONUP, MK_CONTROL, MAKELPARAM(1, 1));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_CONTROL | MK_LBUTTON, MAKELPARAM(1, 1));
        check_true(wait_for_capture(window, true));
        check_true(SetEvent(tab_exit_event) != 0); check_true(wait_for_title(window, L"hyperlink-replaced"));
        check_true(GetWindowRect(window, &bounds) != 0);
        check_true(SetWindowPos(window, NULL, 0, 0, bounds.right - bounds.left + 24,
            bounds.bottom - bounds.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        check_true(wait_for_capture(window, false));
        (void)SendMessageW(window, WM_LBUTTONUP, MK_CONTROL, MAKELPARAM(1, 1));
        check_true(PostMessageW(window, WM_CLOSE, 0u, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("divider integration: drags and preserves proportions across resize tabs and double-click reset") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --tab-session\" --keybinds \"" CLEARTTY_DIVIDER_KEYS_PATH
            L"\" --config \"" CLEARTTY_SPLITS_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger), tabs;
        RECT client, bounds; int cw; DWORD exit_code;
        check_not_null(window); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(GetClientRect(window, &client) != 0); cw = client.right / 80; check_true(cw > 2);
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        tabs = GetDlgItem(window, GTY_IDC_TABS); check_not_null(tabs);
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F2, 0) != 0); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(wait_for_pixel(window, 39 * cw + 1, 1, RGB(64, 64, 64)));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(39 * cw + 1, 1));
        check_true(wait_for_capture(window, true));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(20 * cw + 1, 1));
        check_true(wait_for_pixel(window, 20 * cw + 1, 1, RGB(64, 64, 64)));
        check_true(PostMessageW(window, WM_CHAR, 'x', 0) != 0);
        check_true(PostMessageW(window, WM_CHAR, 0xd800u, 0) != 0);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_UP, 0) != 0);
        check_true(PostMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(20 * cw + 1, 1)) != 0);
        check_true(wait_for_capture(window, false));
        check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0); check_true(wait_for_title(window, L"tab-green"));
        check_true(wait_for_pixel(window, 10 * cw, 1, RGB(200, 0, 0)));
        check_true(wait_for_pixel(window, 60 * cw, 1, RGB(0, 200, 0)));
        check_true(GetWindowRect(window, &bounds) != 0);
        check_true(SetWindowPos(window, NULL, 0, 0, bounds.right - bounds.left + 80 * cw, bounds.bottom - bounds.top,
            SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        check_true(wait_for_pixel(window, 40 * cw + 1, 1, RGB(64, 64, 64)));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F5, 0) != 0);
        check_true(wait_for_tabs(tabs, 2, 1)); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F8, 0) != 0);
        check_true(wait_for_tabs(tabs, 2, 0)); check_true(wait_for_title(window, L"tab-green"));
        check_true(wait_for_pixel(window, 40 * cw + 1, 1, RGB(64, 64, 64)));
        (void)SendMessageW(window, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(40 * cw + 1, 1));
        check_true(wait_for_pixel(window, 79 * cw + 1, 1, RGB(64, 64, 64)));
        check_true(wait_for_capture(window, false));
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        check_true(PostMessageW(window, WM_CLOSE, 0u, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("divider integration: adjusts nested axes with pointer keyboard palette and cancellation") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --tab-session\" --keybinds \"" CLEARTTY_DIVIDER_KEYS_PATH
            L"\" --config \"" CLEARTTY_SPLITS_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger), palette, filter, list;
        RECT client; int cw, ch; DWORD exit_code;
        check_not_null(window); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(GetClientRect(window, &client) != 0); cw = client.right / 80; ch = client.bottom / 12;
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F2, 0) != 0); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0); check_true(wait_for_title(window, L"tab-green"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F1, 0) != 0); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(wait_for_pixel(window, 60 * cw, 5 * ch + 1, RGB(64, 64, 64)));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(60 * cw, 5 * ch + 1));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(60 * cw, 8 * ch + 1));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0) != 0); check_true(wait_for_capture(window, false));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(60 * cw, 2 * ch + 1));
        check_true(wait_for_pixel(window, 60 * cw, 8 * ch + 1, RGB(64, 64, 64)));
        check_true(wait_for_pixel(window, 39 * cw + 1, 1, RGB(64, 64, 64)));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(60 * cw, 8 * ch + 1));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(60 * cw, 2 * ch + 1));
        (void)SendMessageW(window, WM_CANCELMODE, 0u, 0); check_true(wait_for_capture(window, false));
        check_true(wait_for_pixel(window, 60 * cw, 2 * ch + 1, RGB(64, 64, 64)));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F12, 0) != 0);
        check_true(wait_for_pixel(window, 60 * cw, 3 * ch + 1, RGB(64, 64, 64)));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F11, 0) != 0);
        check_true(wait_for_pixel(window, 60 * cw, 2 * ch + 1, RGB(64, 64, 64)));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F9, 0) != 0);
        check_true(wait_for_pixel(window, 35 * cw + 1, 1, RGB(64, 64, 64)));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F10, 0) != 0);
        check_true(wait_for_pixel(window, 39 * cw + 1, 1, RGB(64, 64, 64)));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F4, 0) != 0);
        palette = wait_for_owned_dialog(window, GTY_IDC_PALETTE_FILTER); check_not_null(palette);
        filter = GetDlgItem(palette, GTY_IDC_PALETTE_FILTER); list = GetDlgItem(palette, GTY_IDC_PALETTE_COMMANDS);
        (void)SendMessageW(filter, WM_SETTEXT, 0u, (LPARAM)L"resize_pane_up"); check_true(wait_for_list_count(list, 1));
        check_true(PostMessageW(filter, WM_KEYDOWN, VK_RETURN, 1) != 0); check_true(wait_for_window_closed(palette));
        check_true(wait_for_pixel(window, 60 * cw, ch + 1, RGB(64, 64, 64)));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F4, 0) != 0);
        palette = wait_for_owned_dialog(window, GTY_IDC_PALETTE_FILTER); check_not_null(palette);
        filter = GetDlgItem(palette, GTY_IDC_PALETTE_FILTER); list = GetDlgItem(palette, GTY_IDC_PALETTE_COMMANDS);
        (void)SendMessageW(filter, WM_SETTEXT, 0u, (LPARAM)L"equalize_panes"); check_true(wait_for_list_count(list, 1));
        check_true(PostMessageW(filter, WM_KEYDOWN, VK_RETURN, 1) != 0); check_true(wait_for_window_closed(palette));
        check_true(wait_for_pixel(window, 60 * cw, 5 * ch + 1, RGB(64, 64, 64)));
        check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0); check_true(wait_for_title(window, L"tab-green"));
        check_true(PostMessageW(window, WM_CLOSE, 0u, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("divider integration: isolates negotiated mouse reports and cancels on IME and native resize") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --tab-session\" --keybinds \"" CLEARTTY_DIVIDER_KEYS_PATH
            L"\" --config \"" CLEARTTY_SPLITS_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger);
        RECT client, bounds; int cw, ch; DWORD exit_code;
        check_not_null(window); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(GetClientRect(window, &client) != 0); cw = client.right / 80; ch = client.bottom / 12;
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F2, 0) != 0); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(PostMessageW(window, WM_CHAR, 'm', 0) != 0); check_true(wait_for_title(window, L"tab-mouse-ready"));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(39 * cw + 1, 1));
        check_true(wait_for_capture(window, true));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(20 * cw + 1, 1));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(20 * cw + 1, 1));
        check_true(wait_for_capture(window, false));
        check_true(PostMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(22 * cw + 1, ch + 1)) != 0);
        check_true(PostMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(22 * cw + 1, ch + 1)) != 0);
        check_true(wait_for_title(window, L"tab-mouse-local")); /* Only the local (2,2) pair reached the child. */
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F9, 0) != 0);
        check_true(wait_for_pixel(window, 16 * cw + 1, 1, RGB(64, 64, 64)));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(16 * cw + 1, 1));
        check_true(wait_for_capture(window, true));
        (void)SendMessageW(window, WM_IME_STARTCOMPOSITION, 0u, 0); check_true(wait_for_capture(window, false));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F10, 0) != 0);
        check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0); check_true(wait_for_title(window, L"tab-green"));
        check_true(wait_for_pixel(window, 16 * cw + 1, 1, RGB(64, 64, 64)));
        (void)SendMessageW(window, WM_IME_ENDCOMPOSITION, 0u, 0);
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(16 * cw + 1, 1));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(30 * cw + 1, 1));
        check_true(GetWindowRect(window, &bounds) != 0);
        check_true(SetWindowPos(window, NULL, 0, 0, bounds.right - bounds.left + cw, bounds.bottom - bounds.top,
            SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0); check_true(wait_for_capture(window, false));
        check_true(wait_for_pixel(window, 30 * cw + 1, 1, RGB(64, 64, 64)));
        check_true(PostMessageW(window, WM_CLOSE, 0u, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("divider integration: cancels stale handles when the captured pane exits") {
        char name[128], narrow[4096]; wchar_t command[4096]; int length, cw;
        HWND window; RECT client; DWORD exit_code;
        length = fmt(name, sizeof(name), "Local\\ClearTTY-divider-{}-{}", GetCurrentProcessId(), GetTickCount64());
        check_true(length > 0 && (size_t)length < sizeof(name));
        tab_exit_event = CreateEventA(NULL, TRUE, FALSE, name); check_not_null(tab_exit_event);
        length = fmt(narrow, sizeof(narrow), "\"{}\" --command \"\\\"{}\\\" --tab-session {}\" --config \"{}\" --keybinds \"{}\"",
            CLEARTTY_APP_PATH, CLEARTTY_PTY_CHILD_PATH, name, CLEARTTY_SPLITS_CONFIG_PATH, CLEARTTY_DIVIDER_KEYS_PATH);
        check_true(length > 0 && (size_t)length < sizeof(narrow));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, narrow, -1, command, 4096) > 0);
        window = start_app(command, &process, &job, &debugger); check_not_null(window);
        check_true(wait_for_process_title(window, L"tab-blue", process.hProcess)); check_true(GetClientRect(window, &client) != 0); cw = client.right / 80;
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F2, 0) != 0); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(PostMessageW(window, WM_CHAR, 'h', 0) != 0); check_true(wait_for_title(window, L"tab-departing"));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(39 * cw + 1, 1));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(25 * cw + 1, 1));
        check_true(wait_for_capture(window, true)); check_true(SetEvent(tab_exit_event) != 0);
        check_true(wait_for_capture(window, false)); check_true(wait_for_title(window, L"tab-red"));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(20 * cw + 1, 1));
        check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0); check_true(wait_for_title(window, L"tab-green"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F2, 0) != 0); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(20 * cw + 1, 1));
        check_true(wait_for_pixel(window, 39 * cw + 1, 1, RGB(64, 64, 64)));
        check_true(PostMessageW(window, WM_CLOSE, 0u, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("splits integration: draws independent panes and translates mouse selection reports and IME coordinates") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --tab-session\" --keybinds \"" CLEARTTY_SPLITS_KEYS_PATH
            L"\" --config \"" CLEARTTY_SPLITS_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger);
        RECT client, bounds;
        int cw, ch, right;
        GUITHREADINFO gui = {0};
        DWORD exit_code;
        check_not_null(window); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(GetClientRect(window, &client) != 0); cw = client.right / 80; ch = client.bottom / 12;
        check_true(cw > 2 && ch > 2); right = 40 * cw;
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F2, 0) != 0); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(wait_for_pixel(window, 20 * cw, 1, RGB(200, 0, 0)));
        check_true(wait_for_pixel(window, 60 * cw, 1, RGB(0, 0, 200)));
        check_true(wait_for_pixel(window, 39 * cw + 1, 1, RGB(64, 64, 64)));
        check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0); check_true(wait_for_title(window, L"tab-green"));
        /* Native clicks focus the pane before local selection or negotiated mouse routing. */
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(20 * cw, 1));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(20 * cw, 1));
        check_true(wait_for_title(window, L"tab-red"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F9, 0) != 0); check_true(wait_for_title(window, L"tab-green"));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON | MK_SHIFT, MAKELPARAM(right + 1, 1));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON | MK_SHIFT, MAKELPARAM(right + cw + 1, 1));
        (void)SendMessageW(window, WM_LBUTTONUP, MK_SHIFT, MAKELPARAM(right + cw + 1, 1));
        check_true(wait_for_pixel(window, right + 1, 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 20 * cw, 1, RGB(200, 0, 0)));
        (void)SendMessageW(window, WM_SETFOCUS, 0u, 0);
        (void)SendMessageW(window, WM_IME_STARTCOMPOSITION, 0u, 0);
        gui.cbSize = sizeof(gui);
        check_true(GetGUIThreadInfo(GetWindowThreadProcessId(window, NULL), &gui) != 0);
        check_true(gui.hwndCaret == window); check_greater_equal(gui.rcCaret.left, right);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F11, 0) != 0);
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        check_true(wait_for_pixel(window, 39 * cw + 1, 1, RGB(64, 64, 64)));
        (void)SendMessageW(window, WM_IME_ENDCOMPOSITION, 0u, 0);
        check_true(PostMessageW(window, WM_CHAR, 'm', 0) != 0); check_true(wait_for_title(window, L"tab-mouse-ready"));
        check_true(PostMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(right + cw + 1, ch + 1)) != 0);
        check_true(PostMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(right + cw + 1, ch + 1)) != 0);
        check_true(wait_for_title(window, L"tab-mouse-local"));
        check_true(wait_for_pixel(window, 60 * cw, 1, RGB(0, 200, 200)));
        check_true(GetWindowRect(window, &bounds) != 0);
        check_true(SetWindowPos(window, NULL, 0, 0, bounds.right - bounds.left + 20 * cw,
            bounds.bottom - bounds.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        check_true(wait_for_pixel(window, 70 * cw, 1, RGB(0, 200, 200)));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F11, 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        check_true(wait_for_pixel(window, 70 * cw, 1, RGB(200, 0, 0)));
        check_true(PostMessageW(window, WM_CHAR, 'z', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("splits integration: retains nested splits across tabs and enforces pane and total session limits") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --tab-session\" --keybinds \"" CLEARTTY_SPLITS_KEYS_PATH
            L"\" --config \"" CLEARTTY_SPLITS_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger), tabs, palette, filter, list;
        RECT client; int cw, ch;
        DWORD exit_code;
        check_not_null(window); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(GetClientRect(window, &client) != 0); cw = client.right / 80; ch = client.bottom / 12;
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        tabs = GetDlgItem(window, GTY_IDC_TABS); check_not_null(tabs);
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F2, 0) != 0); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0); check_true(wait_for_title(window, L"tab-green"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F1, 0) != 0); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(wait_for_pixel(window, 60 * cw, 1, RGB(0, 200, 0)));
        check_true(wait_for_pixel(window, 60 * cw, 6 * ch + 1, RGB(0, 0, 200)));
        check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0); check_true(wait_for_title(window, L"tab-green"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F2, 0) != 0); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(wait_for_pixel(window, 50 * cw, 6 * ch + 1, RGB(0, 200, 0)));
        check_true(wait_for_pixel(window, 70 * cw, 6 * ch + 1, RGB(0, 0, 200)));
        check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0); check_true(wait_for_title(window, L"tab-green"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F4, 0) != 0);
        palette = wait_for_owned_dialog(window, GTY_IDC_PALETTE_FILTER); check_not_null(palette);
        filter = GetDlgItem(palette, GTY_IDC_PALETTE_FILTER); list = GetDlgItem(palette, GTY_IDC_PALETTE_COMMANDS);
        (void)SendMessageW(filter, WM_SETTEXT, 0u, (LPARAM)L"split"); check_true(wait_for_list_count(list, 0));
        check_true(PostMessageW(filter, WM_KEYDOWN, VK_ESCAPE, 1) != 0); check_true(wait_for_window_closed(palette));
        for (int count = 2; count <= 5; ++count) {
            check_true(PostMessageW(window, WM_KEYDOWN, VK_F5, 0) != 0);
            check_true(wait_for_tabs(tabs, count, count - 1)); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
            check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0); check_true(wait_for_title(window, L"tab-green"));
        }
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        check_true(wait_for_tabs(tabs, 5, 4));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F7, 0) != 0);
        check_true(wait_for_tabs(tabs, 5, 0)); check_true(wait_for_title(window, L"tab-green"));
        check_true(wait_for_pixel(window, 20 * cw, 1, RGB(200, 0, 0)));
        check_true(wait_for_pixel(window, 60 * cw, 1, RGB(0, 200, 0)));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F6, 0) != 0); /* Whole tab closes all four owners. */
        check_true(wait_for_tabs(tabs, 4, 0)); check_true(wait_for_title(window, L"tab-green"));
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F4, 0) != 0);
        palette = wait_for_owned_dialog(window, GTY_IDC_PALETTE_FILTER); check_not_null(palette);
        filter = GetDlgItem(palette, GTY_IDC_PALETTE_FILTER); list = GetDlgItem(palette, GTY_IDC_PALETTE_COMMANDS);
        (void)SendMessageW(filter, WM_SETTEXT, 0u, (LPARAM)L"split_vertical"); check_true(wait_for_list_count(list, 1));
        check_true(PostMessageW(filter, WM_KEYDOWN, VK_RETURN, 1) != 0); check_true(wait_for_window_closed(palette));
        check_true(wait_for_process_title(window, L"tab-blue", process.hProcess)); /* Released owners permit another split. */
        check_true(PostMessageW(window, WM_CLOSE, 0u, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("splits integration: paints unfocused output and removes an exited pane without cancelling active IME") {
        char event_name[128], narrow[4096]; wchar_t command[4096];
        int length, cw;
        HWND window; RECT client; DWORD exit_code;
        length = fmt(event_name, sizeof(event_name), "Local\\ClearTTY-splits-{}-{}", GetCurrentProcessId(), GetTickCount64());
        check_true(length > 0 && (size_t)length < sizeof(event_name));
        tab_exit_event = CreateEventA(NULL, TRUE, FALSE, event_name); check_not_null(tab_exit_event);
        length = fmt(narrow, sizeof(narrow), "\"{}\" --command \"\\\"{}\\\" --tab-session {}\" --config \"{}\" --keybinds \"{}\"",
            CLEARTTY_APP_PATH, CLEARTTY_PTY_CHILD_PATH, event_name, CLEARTTY_SPLITS_CONFIG_PATH, CLEARTTY_SPLITS_KEYS_PATH);
        check_true(length > 0 && (size_t)length < sizeof(narrow));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, narrow, -1, command, 4096) > 0);
        window = start_app(command, &process, &job, &debugger); check_not_null(window);
        check_true(wait_for_process_title(window, L"tab-blue", process.hProcess)); check_true(GetClientRect(window, &client) != 0); cw = client.right / 80;
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F2, 0) != 0); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(PostMessageW(window, WM_CHAR, 'b', 0) != 0); check_true(wait_for_title(window, L"tab-background-wait"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F10, 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        check_true(SetEvent(tab_exit_event) != 0);
        check_true(wait_for_pixel(window, 60 * cw, 1, RGB(0, 200, 0))); /* No focused-source damage/control wake. */
        check_true(wait_for_title(window, L"tab-red"));
        check_true(ResetEvent(tab_exit_event) != 0);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F9, 0) != 0); check_true(wait_for_title(window, L"tab-background-painted"));
        check_true(PostMessageW(window, WM_CHAR, 'h', 0) != 0); check_true(wait_for_title(window, L"tab-departing"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F10, 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        (void)SendMessageW(window, WM_SETFOCUS, 0u, 0);
        GUITHREADINFO gui = {0}; gui.cbSize = sizeof(gui);
        check_true(GetGUIThreadInfo(GetWindowThreadProcessId(window, NULL), &gui) != 0);
        check_true(gui.hwndCaret == window);
        (void)SendMessageW(window, WM_IME_STARTCOMPOSITION, 0u, 0);
        check_true(SetEvent(tab_exit_event) != 0);
        check_true(wait_for_pixel(window, 60 * cw, 1, RGB(200, 0, 0)));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F2, 0) != 0); /* Still composing, must not split. */
        check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0); check_true(wait_for_title(window, L"tab-green"));
        check_true(wait_for_pixel(window, 60 * cw, 1, RGB(0, 200, 0)));
        (void)SendMessageW(window, WM_IME_ENDCOMPOSITION, 0u, 0);
        check_true(PostMessageW(window, WM_CHAR, 'x', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)7u);
    }

    it("splits integration: commits font reload with pane geometry and survives tiny resize and active shell exit") {
        char config_path[1024], narrow[4096]; wchar_t command[4096];
        static const char initial[] = GTY_TEST_PRIMARY_TEXT "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nsize_pt=10\n[surface]\nrows=12\ncols=80\nscrollback_lines=32";
        static const char changed[] = GTY_TEST_PRIMARY_TEXT "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nsize_pt=14\n[surface]\nrows=12\ncols=80\nscrollback_lines=32";
        int length, cw; HWND window; RECT client, bounds; DWORD exit_code;
        length = fmt(config_path, sizeof(config_path), CLEARTTY_TEST_DUMP_DIR "/cleartty-splits-{}-{}.ini",
            GetCurrentProcessId(), GetTickCount64());
        check_true(length > 0 && (size_t)length < sizeof(config_path));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, config_path, -1, reload_config_path, 1024) > 0);
        check_true(write_fixture_config(reload_config_path, initial, CREATE_NEW)); reload_config_created = true;
        length = fmt(narrow, sizeof(narrow), "\"{}\" --command \"\\\"{}\\\" --tab-session\" --config \"{}\" --keybinds \"{}\"",
            CLEARTTY_APP_PATH, CLEARTTY_PTY_CHILD_PATH, config_path, CLEARTTY_SPLITS_KEYS_PATH);
        check_true(length > 0 && (size_t)length < sizeof(narrow));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, narrow, -1, command, 4096) > 0);
        window = start_app(command, &process, &job, &debugger); check_not_null(window);
        check_true(wait_for_process_title(window, L"tab-blue", process.hProcess)); check_true(GetClientRect(window, &client) != 0); cw = client.right / 80;
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F2, 0) != 0); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(write_fixture_config(reload_config_path, changed, TRUNCATE_EXISTING));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F12, 0) != 0); check_true(wait_for_title(window, L"config generation 2"));
        check_true(wait_for_pixel(window, 20 * cw, 1, RGB(200, 0, 0)));
        check_true(wait_for_pixel(window, 60 * cw, 1, RGB(0, 0, 200)));
        check_true(GetWindowRect(window, &bounds) != 0);
        check_true(SetWindowPos(window, NULL, 0, 0, 20, 20, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 0u), WAIT_TIMEOUT);
        check_true(SetWindowPos(window, NULL, 0, 0, bounds.right - bounds.left, bounds.bottom - bounds.top,
            SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0); check_true(wait_for_title(window, L"tab-green"));
        check_true(wait_for_pixel(window, 60 * cw, 1, RGB(0, 200, 0)));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F10, 0) != 0);
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        check_true(wait_for_pixel(window, 20 * cw, 1, RGB(200, 0, 0)));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F9, 0) != 0); check_true(wait_for_title(window, L"tab-green"));
        check_true(PostMessageW(window, WM_CHAR, 'x', 0) != 0); /* Selected pane exits; surviving pane expands. */
        check_true(wait_for_title(window, L"tab-red"));
        check_true(wait_for_pixel(window, 60 * cw, 1, RGB(200, 0, 0)));
        check_equal(WaitForSingleObject(process.hProcess, 0u), WAIT_TIMEOUT);
        check_true(PostMessageW(window, WM_CHAR, 'z', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("profile integration: starts the explicitly selected command and inherits it into new tabs") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --profile cwd --config \"" CLEARTTY_PROFILES_CONFIG_PATH
            L"\" --keybinds \"" CLEARTTY_PROFILES_KEYS_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger); DWORD exit_code;
        check_not_null(window); check_true(wait_for_process_title(window, L"Directory console", process.hProcess));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F2, 0) != 0);
        check_true(wait_for_tabs(GetDlgItem(window, GTY_IDC_TABS), 2, 1));
        check_true(wait_for_title(window, L"Directory console"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F3, 0) != 0);
        check_true(wait_for_tabs(GetDlgItem(window, GTY_IDC_TABS), 1, 0));
        check_true(PostMessageW(window, WM_CHAR, 'z', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }
    it("profile integration: selects with native arrow and Enter keys then inherits the launch after pane detach") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --tab-session\" --config \"" CLEARTTY_PROFILES_CONFIG_PATH L"\" --keybinds \"" CLEARTTY_PROFILES_KEYS_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger); DWORD exit_code;
        check_not_null(window); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F1, 0) != 0);
        HWND dialog = wait_for_owned_dialog(window, GTY_IDC_PROFILES_LIST); check_not_null(dialog);
        HWND list = GetDlgItem(dialog, GTY_IDC_PROFILES_LIST);
        check_true(wait_for_thread_focus(list));
        check_true(PostMessageW(list, WM_KEYDOWN, VK_TAB, 1) != 0);
        HWND preview = GetDlgItem(dialog, GTY_IDC_PROFILES_COMMAND); check_true(wait_for_thread_focus(preview));
        check_true(PostMessageW(preview, WM_KEYDOWN, VK_ESCAPE, 1) != 0); check_true(wait_for_window_closed(dialog));
        check_true(wait_for_thread_focus(window)); check_true(wait_for_title(window, L"tab-blue"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F1, 0) != 0);
        dialog = wait_for_owned_dialog(window, GTY_IDC_PROFILES_LIST); check_not_null(dialog);
        list = GetDlgItem(dialog, GTY_IDC_PROFILES_LIST);
        check_true(PostMessageW(list, WM_KEYDOWN, VK_DOWN, 1) != 0);
        check_true(wait_for_control_text(GetDlgItem(dialog, GTY_IDC_PROFILES_COMMAND), L"cleartty_pty_child.exe --directory-session"));
        check_true(PostMessageW(list, WM_KEYDOWN, VK_RETURN, 1) != 0); check_true(wait_for_window_closed(dialog));
        check_true(wait_for_tabs(GetDlgItem(window, GTY_IDC_TABS), 2, 1));
        check_true(wait_for_process_title(window, L"Directory console", process.hProcess));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F5, 0) != 0);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F6, 0) != 0);
        HWND child = wait_for_detached_window(process.dwProcessId, window); check_not_null(child);
        check_true(wait_for_process_title(child, L"Directory console", process.hProcess));
        check_true(PostMessageW(window, WM_CLOSE, 0u, 0) != 0); check_true(wait_for_window_closed(window));
        check_equal(WaitForSingleObject(process.hProcess, 0u), WAIT_TIMEOUT);
        check_true(PostMessageW(child, WM_KEYDOWN, VK_F2, 0) != 0);
        check_true(wait_for_tabs(GetDlgItem(child, GTY_IDC_TABS), 2, 1));
        check_true(PostMessageW(child, WM_KEYDOWN, VK_F3, 0) != 0);
        check_true(wait_for_tabs(GetDlgItem(child, GTY_IDC_TABS), 1, 0));
        check_true(PostMessageW(child, WM_CHAR, 'z', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }
    for (unsigned invalid = 0u; invalid < 2u; ++invalid) {
    it("profile integration: rejects unknown profiles and explicit command conflicts before publishing a window invalid=%u", invalid) {
        wchar_t missing[] = L"\"" CLEARTTY_APP_PATH L"\" --profile missing --config \"" CLEARTTY_PROFILES_CONFIG_PATH L"\"";
        wchar_t conflict[] = L"\"" CLEARTTY_APP_PATH L"\" --profile cwd --command cmd.exe --config \"" CLEARTTY_PROFILES_CONFIG_PATH L"\"";
        wchar_t *command = invalid != 0u ? conflict : missing;
        bool debug = debug_child_enabled(&debugger);
        check_true(start_child_process(command, &process, &job, &debugger, debug));
        app_window_search error = {process.dwProcessId, NULL}, surface = {process.dwProcessId, NULL};
        ULONGLONG deadline = GetTickCount64() + 3000u;
        do { (void)EnumWindows(find_startup_error, (LPARAM)&error); if (error.window == NULL) Sleep(10u); }
        while (error.window == NULL && GetTickCount64() < deadline);
        check_not_null(error.window); (void)EnumWindows(find_app_window, (LPARAM)&surface); check_null(surface.window);
        check_true(PostMessageW(error.window, WM_CLOSE, 0u, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        DWORD exit_code; check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)1u);
    }
    }

    for (unsigned pane = 0u; pane < 2u; ++pane) {
    it("detach integration: routes native actions and keeps both windows alive independently pane=%u", pane) {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --tab-session\" --keybinds \"" CLEARTTY_DETACH_KEYS_PATH L"\"" GTY_TEST_PRIMARY_ARGS;
        HWND window = start_app(command, &process, &job, &debugger); DWORD exit_code;
        check_not_null(window); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        check_true(PostMessageW(window, WM_KEYDOWN, pane != 0u ? VK_F2 : VK_F5, 0) != 0);
        check_true(wait_for_title(window, L"tab-blue"));
        check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0); check_true(wait_for_title(window, L"tab-green"));
        check_true(PostMessageW(window, WM_KEYDOWN, pane != 0u ? VK_F10 : VK_F9, 0) != 0);
        HWND child = wait_for_detached_window(process.dwProcessId, window); check_not_null(child);
        check_true(wait_for_process_title(child, L"tab-green", process.hProcess));
        check_true(wait_for_title(window, L"tab-red"));
        check_true(wait_for_tabs(GetDlgItem(window, GTY_IDC_TABS), 1, 0));
        check_true(PostMessageW(window, WM_CLOSE, 0u, 0) != 0); check_true(wait_for_window_closed(window));
        check_equal(WaitForSingleObject(process.hProcess, 0u), WAIT_TIMEOUT);
        /* The copied key table and command remain usable after root retirement. */
        check_true(PostMessageW(child, WM_KEYDOWN, VK_F5, 0) != 0);
        check_true(wait_for_tabs(GetDlgItem(child, GTY_IDC_TABS), 2, 1));
        check_true(wait_for_title(child, L"tab-blue"));
        check_true(PostMessageW(child, WM_KEYDOWN, VK_F6, 0) != 0);
        check_true(wait_for_tabs(GetDlgItem(child, GTY_IDC_TABS), 1, 0));
        check_true(wait_for_title(child, L"tab-green"));
        check_true(PostMessageW(child, WM_CHAR, 'z', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }
    }
    it("detach integration: replaces the last native window without exiting or restarting the session") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --tab-session\" --keybinds \"" CLEARTTY_DETACH_KEYS_PATH L"\"" GTY_TEST_PRIMARY_ARGS;
        HWND window = start_app(command, &process, &job, &debugger); DWORD exit_code;
        check_not_null(window); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0); check_true(wait_for_title(window, L"tab-green"));
        for (unsigned repeat = 0u; repeat < 3u; ++repeat) {
            check_true(PostMessageW(window, WM_KEYDOWN, repeat == 1u ? VK_F10 : VK_F9, 0) != 0);
            HWND child = wait_for_detached_window(process.dwProcessId, window);
            if (child == NULL) {
                DWORD observed = 0u; (void)GetExitCodeProcess(process.hProcess, &observed);
                info("Detach readiness: repeat=%u source=%p source-alive=%d exit=%lu", repeat, (void *)window, IsWindow(window), observed);
            }
            check_not_null(child);
            check_true(wait_for_window_closed(window)); check_true(wait_for_process_title(child, L"tab-green", process.hProcess));
            check_equal(WaitForSingleObject(process.hProcess, 0u), WAIT_TIMEOUT); window = child;
        }
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        check_true(PostMessageW(window, WM_CHAR, 'z', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("tabs integration: preserves independent sessions and survives the selected shell exit") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --tab-session\" --keybinds \"" CLEARTTY_TABS_KEYS_PATH L"\"" GTY_TEST_PRIMARY_ARGS;
        HWND window = start_app(command, &process, &job, &debugger), tabs, find;
        RECT client;
        DWORD exit_code;
        check_not_null(window);
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 900, 400, SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        tabs = GetDlgItem(window, GTY_IDC_TABS); check_not_null(tabs);
        check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(wait_for_tabs(tabs, 1, 0)); check_false(IsWindowVisible(tabs) != 0);
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0);
        check_true(wait_for_title(window, L"tab-red"));
        check_true(wait_for_pixel(window, 800, 1, RGB(200, 0, 0)));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F5, 0) != 0);
        check_true(wait_for_tabs(tabs, 2, 1)); check_true(IsWindowVisible(tabs) != 0);
        check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(wait_for_pixel(window, 800, 1, RGB(0, 0, 200)));
        check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0);
        check_true(wait_for_title(window, L"tab-green"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F3, 0) != 0);
        find = wait_for_search_dialog(window); check_not_null(find);
        /* A tab switch closes Find and keeps its query out of the new session. */
        (void)SendMessageW(GetDlgItem(find, edt1), WM_SETTEXT, 0u, (LPARAM)L"tab");
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F8, 0) != 0);
        check_true(wait_for_tabs(tabs, 2, 0)); check_true(wait_for_window_closed(find));
        check_true(wait_for_title(window, L"tab-red"));
        check_true(wait_for_pixel(window, 800, 1, RGB(200, 0, 0)));
        /* Repeated switches exercise one retained WGL worker under debugger. */
        for (int index = 0; index < 6; ++index) {
            check_true(PostMessageW(window, WM_KEYDOWN, VK_F7, 0) != 0);
            check_true(wait_for_tabs(tabs, 2, 1));
            check_true(wait_for_pixel(window, 800, 1, RGB(0, 200, 0)));
            check_true(PostMessageW(window, WM_KEYDOWN, VK_F8, 0) != 0);
            check_true(wait_for_tabs(tabs, 2, 0));
            check_true(wait_for_pixel(window, 800, 1, RGB(200, 0, 0)));
        }
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F8, 0) != 0); /* wrap to last */
        check_true(wait_for_tabs(tabs, 2, 1));
        check_true(wait_for_title(window, L"tab-green"));
        /* Native tab control mouse selection must route through WM_NOTIFY. */
        check_true(GetClientRect(tabs, &client) != 0);
        (void)SendMessageW(tabs, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(20, client.bottom - 8));
        (void)SendMessageW(tabs, WM_LBUTTONUP, 0u, MAKELPARAM(20, client.bottom - 8));
        check_true(wait_for_tabs(tabs, 2, 0));
        check_true(wait_for_title(window, L"tab-red"));
        check_true(PostMessageW(window, WM_CHAR, 'x', 0) != 0); /* first session exits with 7 */
        check_true(wait_for_tabs(tabs, 1, 0)); check_false(IsWindowVisible(tabs) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 0u), WAIT_TIMEOUT);
        check_true(wait_for_title(window, L"tab-green"));
        check_true(wait_for_pixel(window, 800, 1, RGB(0, 200, 0)));
        check_true(PostMessageW(window, WM_CHAR, 'z', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("tabs integration: reaps an inactive shell without disturbing the selected session") {
        char event_name[128], narrow[4096];
        wchar_t command[4096];
        int length;
        HWND window, tabs;
        DWORD exit_code;
        length = fmt(event_name, sizeof(event_name), "Local\\ClearTTY-tabs-{}-{}", GetCurrentProcessId(), GetTickCount64());
        check_true(length > 0 && (size_t)length < sizeof(event_name));
        tab_exit_event = CreateEventA(NULL, TRUE, FALSE, event_name); check_not_null(tab_exit_event);
        check_equal(GetLastError(), (DWORD)ERROR_SUCCESS); /* Fresh fixture-owned name. */
        length = fmt(narrow, sizeof(narrow), "\"" CLEARTTY_APP_PATH "\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            "\\\" --tab-session {}\" --keybinds \"" CLEARTTY_TABS_KEYS_PATH "\" --config \"" CLEARTTY_PRIMARY_CONFIG_PATH "\"", event_name);
        check_true(length > 0 && (size_t)length < sizeof(narrow));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, narrow, -1, command, 4096) > 0);
        window = start_app(command, &process, &job, &debugger); check_not_null(window);
        tabs = GetDlgItem(window, GTY_IDC_TABS); check_not_null(tabs);
        check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0);
        check_true(wait_for_title(window, L"tab-red"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F5, 0) != 0);
        check_true(wait_for_tabs(tabs, 2, 1)); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(PostMessageW(window, WM_CHAR, 'h', 0) != 0);
        check_true(wait_for_title(window, L"tab-departing"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F8, 0) != 0);
        check_true(wait_for_tabs(tabs, 2, 0)); check_true(wait_for_title(window, L"tab-red"));
        (void)SendMessageW(window, WM_IME_STARTCOMPOSITION, 0u, 0);
        check_true(SetEvent(tab_exit_event) != 0); /* Exit happens only after the tab is hidden. */
        check_true(wait_for_tabs(tabs, 1, 0));
        check_true(wait_for_title(window, L"tab-red"));
        check_equal(WaitForSingleObject(process.hProcess, 0u), WAIT_TIMEOUT);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F5, 0) != 0); /* Composition still owns shortcuts. */
        check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0);
        check_true(wait_for_title(window, L"tab-green")); check_true(wait_for_tabs(tabs, 1, 0));
        (void)SendMessageW(window, WM_IME_ENDCOMPOSITION, 0u, 0);
        check_true(PostMessageW(window, WM_CHAR, 'x', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)7u);
    }

    it("tabs integration: enforces the session bound and executes palette new and close commands") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --tab-session\" --keybinds \"" CLEARTTY_TABS_KEYS_PATH L"\"" GTY_TEST_PRIMARY_ARGS;
        HWND window = start_app(command, &process, &job, &debugger), tabs, palette, filter, list;
        DWORD exit_code;
        check_not_null(window);
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 900, 400, SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        tabs = GetDlgItem(window, GTY_IDC_TABS); check_not_null(tabs);
        check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F4, 0) != 0);
        palette = wait_for_owned_dialog(window, GTY_IDC_PALETTE_FILTER); check_not_null(palette);
        filter = GetDlgItem(palette, GTY_IDC_PALETTE_FILTER);
        list = GetDlgItem(palette, GTY_IDC_PALETTE_COMMANDS);
        (void)SendMessageW(filter, WM_SETTEXT, 0u, (LPARAM)L"new_tab");
        check_true(wait_for_list_count(list, 1));
        check_true(PostMessageW(filter, WM_KEYDOWN, VK_RETURN, 1) != 0);
        check_true(wait_for_window_closed(palette)); check_true(wait_for_tabs(tabs, 2, 1));
        for (int count = 2; count <= GTY_TEST_TAB_LIMIT; ++count) {
            check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0);
            check_true(wait_for_title(window, L"tab-green"));
            if (count == GTY_TEST_TAB_LIMIT) break;
            check_true(PostMessageW(window, WM_KEYDOWN, VK_F5, 0) != 0);
            check_true(wait_for_tabs(tabs, count + 1, count));
            check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        }
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0);
        check_true(wait_for_title(window, L"tab-red"));
        check_true(wait_for_tabs(tabs, GTY_TEST_TAB_LIMIT, GTY_TEST_TAB_LIMIT - 1));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F4, 0) != 0);
        palette = wait_for_owned_dialog(window, GTY_IDC_PALETTE_FILTER); check_not_null(palette);
        filter = GetDlgItem(palette, GTY_IDC_PALETTE_FILTER);
        list = GetDlgItem(palette, GTY_IDC_PALETTE_COMMANDS);
        (void)SendMessageW(filter, WM_SETTEXT, 0u, (LPARAM)L"new_tab");
        check_true(wait_for_list_count(list, 0));
        (void)SendMessageW(filter, WM_SETTEXT, 0u, (LPARAM)L"close_tab");
        check_true(wait_for_list_count(list, 1));
        check_true(PostMessageW(filter, WM_KEYDOWN, VK_RETURN, 1) != 0);
        check_true(wait_for_window_closed(palette));
        check_true(wait_for_tabs(tabs, GTY_TEST_TAB_LIMIT - 1, GTY_TEST_TAB_LIMIT - 2));
        for (int count = GTY_TEST_TAB_LIMIT - 1; count > 1; --count) {
            check_true(PostMessageW(window, WM_KEYDOWN, VK_F6, 0) != 0);
            check_true(wait_for_tabs(tabs, count - 1, count - 2));
        }
        check_false(IsWindowVisible(tabs) != 0);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F6, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("tabs integration: restores a hidden session after a shared font reload and window resize") {
        char config_path[1024], command_utf8[4096];
        wchar_t command[4096];
        static const char initial[] = "[font]\nfile=C:/Windows/Fonts/consola.ttf\nbold_file=C:/Windows/Fonts/consolab.ttf\nitalic_file=C:/Windows/Fonts/consolai.ttf\nbold_italic_file=C:/Windows/Fonts/consolaz.ttf\n" "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nsize_pt=10\n[surface]\nrows=6\ncols=80\nscrollback_lines=32";
        static const char changed[] = "[font]\nfile=C:/Windows/Fonts/consola.ttf\nbold_file=C:/Windows/Fonts/consolab.ttf\nitalic_file=C:/Windows/Fonts/consolai.ttf\nbold_italic_file=C:/Windows/Fonts/consolaz.ttf\n" "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nsize_pt=14\n[surface]\nrows=6\ncols=80\nscrollback_lines=32";
        HWND window, tabs;
        SCROLLINFO before_reload = {0};
        DWORD exit_code;
        int length = fmt(config_path, sizeof(config_path), CLEARTTY_TEST_DUMP_DIR "/cleartty-tabs-{}-{}.ini",
            GetCurrentProcessId(), GetTickCount64());
        check_true(length > 0 && (size_t)length < sizeof(config_path));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, config_path, -1, reload_config_path, 1024) > 0);
        check_true(write_fixture_config(reload_config_path, initial, CREATE_NEW)); reload_config_created = true;
        length = fmt(command_utf8, sizeof(command_utf8),
            "\"{}\" --command \"\\\"{}\\\" --tab-session\" --config \"{}\" --keybinds \"{}\"",
            CLEARTTY_APP_PATH, CLEARTTY_PTY_CHILD_PATH, config_path, CLEARTTY_TABS_KEYS_PATH);
        check_true(length > 0 && (size_t)length < sizeof(command_utf8));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, command_utf8, -1, command, 4096) > 0);
        window = start_app(command, &process, &job, &debugger); check_not_null(window);
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 900, 400, SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        tabs = GetDlgItem(window, GTY_IDC_TABS); check_not_null(tabs);
        check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(PostMessageW(window, WM_CHAR, 'r', 0) != 0); check_true(wait_for_title(window, L"tab-red"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F5, 0) != 0);
        check_true(wait_for_tabs(tabs, 2, 1)); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        before_reload.cbSize = sizeof(before_reload); before_reload.fMask = SIF_PAGE;
        check_true(GetScrollInfo(window, SB_VERT, &before_reload) != 0);
        check_true(before_reload.nPage > 1u);
        check_true(write_fixture_config(reload_config_path, changed, TRUNCATE_EXISTING));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F2, 0) != 0);
        /* The child's OSC title may replace the config title during ConPTY
         * repaint. At fixed client size, larger font metrics reduce live rows. */
        check_true(wait_for_smaller_scroll_page(window, before_reload.nPage));
        check_true(wait_for_pixel(window, 800, 1, RGB(0, 0, 200)));
        check_true(SetWindowPos(window, NULL, 0, 0, 960, 420, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F8, 0) != 0);
        check_true(wait_for_tabs(tabs, 2, 0)); check_true(wait_for_title(window, L"tab-red"));
        check_true(wait_for_pixel(window, 800, 1, RGB(200, 0, 0)));
        check_true(PostMessageW(window, WM_CHAR, 'g', 0) != 0); check_true(wait_for_title(window, L"tab-green"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F6, 0) != 0);
        check_true(wait_for_tabs(tabs, 1, 0)); check_true(wait_for_process_title(window, L"tab-blue", process.hProcess));
        check_true(wait_for_pixel(window, 800, 1, RGB(0, 0, 200)));
        check_true(PostMessageW(window, WM_CHAR, 'z', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("diagnostics: discovers only the unowned terminal surface in the requested process") {
        HINSTANCE instance = GetModuleHandleW(NULL);
        WNDCLASSW cls = {0};
        app_window_search search = {GetCurrentProcessId(), NULL};
        cls.hInstance = instance;
        cls.lpfnWndProc = DefWindowProcW;
        cls.lpszClassName = L"ClearTTY_Surface";
        window_probe_class = RegisterClassW(&cls);
        check_true(window_probe_class != 0);
        /* Hidden, fixture-owned windows exercise the selector without touching
         * the user's focus, pointer or the driver's actual helper windows. */
        window_probe_root = CreateWindowExW(0, cls.lpszClassName, L"terminal probe",
            WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, NULL, NULL, instance, NULL);
        check_not_null(window_probe_root);
        window_probe_owned = CreateWindowExW(0, cls.lpszClassName, L"owned probe",
            WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, window_probe_root, NULL, instance, NULL);
        check_not_null(window_probe_owned);
        window_probe_decoy = CreateWindowExW(0, L"STATIC", L"helper probe",
            WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, NULL, NULL, instance, NULL);
        check_not_null(window_probe_decoy);
        /* Invoke rejected candidates first, independent of desktop Z ordering. */
        check_true(find_app_window(window_probe_decoy, (LPARAM)&search) != FALSE);
        check_true(search.window == NULL);
        check_true(find_app_window(window_probe_owned, (LPARAM)&search) != FALSE);
        check_true(search.window == NULL);
        search.process_id = 0u;
        check_true(find_app_window(window_probe_root, (LPARAM)&search) != FALSE);
        check_true(search.window == NULL);
        search.process_id = GetCurrentProcessId();
        check_true(EnumWindows(find_app_window, (LPARAM)&search) == FALSE);
        check_true(search.window == window_probe_root);
    }

    it("diagnostics: retains an unhandled child exception with its thread context in a readable minidump") {
        wchar_t command[] = L"\"" CLEARTTY_PTY_CHILD_PATH L"\" --unhandled-exception";
        DWORD exit_code;
        size_t bytes;
        MINIDUMP_DIRECTORY *directory = NULL;
        MINIDUMP_EXCEPTION_STREAM *exception = NULL;
        ULONG stream_bytes = 0u;
        expected_crash = true;
        check_true(start_child_process(command, &process, &job, &debugger, true));
        {
            DWORD wait_result = WaitForSingleObject(process.hProcess, 10000u);
            if (wait_result != WAIT_OBJECT_0) {
                info("Debugger phase %ld, last event %ld, completed dump took %lld ms",
                    InterlockedCompareExchange(&debugger.phase, 0, 0),
                    InterlockedCompareExchange(&debugger.last_event, 0, 0),
                    InterlockedCompareExchange64(&debugger.dump_elapsed_ms, 0, 0));
            }
            check_equal(wait_result, WAIT_OBJECT_0);
        }
        check_equal(WaitForSingleObject(debugger.thread, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)EXCEPTION_ACCESS_VIOLATION);
        check_equal(debugger.exception_code, (DWORD)EXCEPTION_ACCESS_VIOLATION);
        check_equal(debugger.first_chance_count, (DWORD)1u);
        check_equal(debugger.second_chance_count, (DWORD)1u);
        check_equal(debugger.dump_error, (DWORD)0u);
        dump_contents = tt_read_file(debugger.dump_path, &bytes);
        check_not_null(dump_contents);
        check_true(bytes >= sizeof(MINIDUMP_HEADER));
        check_true(MiniDumpReadDumpStream(dump_contents, ExceptionStream, &directory,
            (void **)&exception, &stream_bytes) != 0);
        check_equal(exception->ExceptionRecord.ExceptionCode, (DWORD)EXCEPTION_ACCESS_VIOLATION);
        check_true(exception->ThreadId != 0u);
        check_true(exception->ThreadContext.DataSize >= sizeof(CONTEXT));
        check_true(exception->ThreadContext.Rva <= bytes &&
            exception->ThreadContext.DataSize <= bytes - exception->ThreadContext.Rva);
        check_equal(tt_remove_file(debugger.dump_path), 0);
    }

    it("diagnostics: lets handled first-chance exceptions continue without creating a crash artifact") {
        wchar_t command[] = L"\"" CLEARTTY_PTY_CHILD_PATH L"\" --handled-exception";
        DWORD exit_code;
        check_true(start_child_process(command, &process, &job, &debugger, true));
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_equal(WaitForSingleObject(debugger.thread, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
        check_equal(debugger.exception_code, (DWORD)0u);
        check_equal(debugger.first_chance_count, (DWORD)1u);
        check_equal(debugger.second_chance_count, (DWORD)0u);
        check_equal(debugger.dump_path[0], '\0');
    }

    it("tab-control WGL baseline: exits after native tab and one modern worker teardown") {
        wchar_t command[] = L"\"" CLEARTTY_WGL_CHILD_PATH L"\" --tab-worker";
        DWORD exit_code;
        bool debug = debug_child_enabled(&debugger);
        check_equal(debugger.start_error, (DWORD)0u);
        check_true(start_child_process(command, &process, &job, &debugger, debug));
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("exits after bare WGL teardown without terminal or font code") {
        wchar_t command[] = L"\"" CLEARTTY_WGL_CHILD_PATH L"\"";
        DWORD exit_code;
        bool debug = debug_child_enabled(&debugger);
        check_equal(debugger.start_error, (DWORD)0u);
        check_true(start_child_process(command, &process, &job, &debugger, debug));
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("exits after bare WGL worker teardown and join") {
        wchar_t command[] = L"\"" CLEARTTY_WGL_CHILD_PATH L"\" --worker";
        DWORD exit_code;
        bool debug = debug_child_enabled(&debugger);
        check_equal(debugger.start_error, (DWORD)0u);
        check_true(start_child_process(command, &process, &job, &debugger, debug));
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("exits after system RNG initialization and bare WGL worker teardown") {
        wchar_t command[] = L"\"" CLEARTTY_WGL_CHILD_PATH L"\" --rng-worker";
        DWORD exit_code;
        bool debug = debug_child_enabled(&debugger);
        check_equal(debugger.start_error, (DWORD)0u);
        check_true(start_child_process(command, &process, &job, &debugger, debug));
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("exits after bare WGL 4.3 shader compilation and worker teardown") {
        wchar_t command[] = L"\"" CLEARTTY_WGL_CHILD_PATH L"\" --modern-worker";
        DWORD exit_code;
        bool debug = debug_child_enabled(&debugger);
        check_equal(debugger.start_error, (DWORD)0u);
        check_true(start_child_process(command, &process, &job, &debugger, debug));
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("exits after restarting bare WGL 4.3 workers") {
        wchar_t command[] = L"\"" CLEARTTY_WGL_CHILD_PATH L"\" --restart-worker";
        DWORD exit_code;
        bool debug = debug_child_enabled(&debugger);
        check_equal(debugger.start_error, (DWORD)0u);
        check_true(start_child_process(command, &process, &job, &debugger, debug));
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("exits after recreating bare WGL 4.3 contexts on one worker") {
        wchar_t command[] = L"\"" CLEARTTY_WGL_CHILD_PATH L"\" --recreate-worker";
        DWORD exit_code;
        bool debug = debug_child_enabled(&debugger);
        check_equal(debugger.start_error, (DWORD)0u);
        check_true(start_child_process(command, &process, &job, &debugger, debug));
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("window: routes window character input through ConPTY and returns the shell exit code") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"cmd.exe /d /q\"" GTY_TEST_CJK_ARGS;
        static const wchar_t input[] = L"exit 7\r";
        HWND window;
        DWORD exit_code = 0u;
        size_t index;
        window = start_app(command, &process, &job, &debugger);
        check_not_null(window);
        check_true(SetWindowPos(window, NULL, 0, 0, 900, 600,
                                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        {
            RECT suggested = {0};
            check_true(GetWindowRect(window, &suggested) != 0);
            (void)SendMessageW(window, WM_DPICHANGED, (WPARAM)MAKELONG(144, 144),
                                (LPARAM)&suggested);
        }
        for (index = 0u; input[index] != L'\0'; ++index)
            check_true(PostMessageW(window, WM_CHAR, (WPARAM)input[index], 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)7u);
    }

    it("palette integration: filters and executes scroll actions while keeping modal and IME input out of ConPTY") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --search-lines\" --config \"" CLEARTTY_HISTORY_CJK_CONFIG_PATH
            L"\" --keybinds \"" CLEARTTY_PALETTE_KEYS_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger), palette, filter, list;
        RECT resized;
        wchar_t phase[] = L"search-stage-0";
        SCROLLINFO scroll = {0};
        unsigned index;
        int bottom;
        DWORD exit_code;
        check_not_null(window);
        check_true(wait_for_title(window, L"search-ready"));
        for (index = 0u; index < 5u; ++index) {
            phase[sizeof(phase) / sizeof(phase[0]) - 2u] = (wchar_t)(L'0' + index);
            check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
            check_true(wait_for_title(window, phase));
        }
        (void)SendMessageW(window, WM_VSCROLL, SB_BOTTOM, 0);
        scroll.cbSize = sizeof(scroll); scroll.fMask = SIF_POS;
        check_true(GetScrollInfo(window, SB_VERT, &scroll) != 0);
        bottom = scroll.nPos; check_true(bottom > 0);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F4, 0) != 0);
        palette = wait_for_owned_dialog(window, GTY_IDC_PALETTE_FILTER);
        check_not_null(palette); check_true(IsWindowEnabled(window) == 0);
        filter = GetDlgItem(palette, GTY_IDC_PALETTE_FILTER);
        list = GetDlgItem(palette, GTY_IDC_PALETTE_COMMANDS);
        check_true(SendMessageW(filter, WM_SETTEXT, 0u, (LPARAM)L"scroll") != 0);
        check_true(wait_for_list_count(list, 1));
        check_true(PostMessageW(filter, WM_KEYDOWN, VK_RETURN, 1) != 0);
        check_true(wait_for_window_closed(palette));
        check_true(IsWindowEnabled(window) != 0);
        check_true(wait_for_scroll_position(window, bottom - 1));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F4, 0) != 0);
        palette = wait_for_owned_dialog(window, GTY_IDC_PALETTE_FILTER);
        check_not_null(palette);
        filter = GetDlgItem(palette, GTY_IDC_PALETTE_FILTER);
        list = GetDlgItem(palette, GTY_IDC_PALETTE_COMMANDS);
        check_true(SendMessageW(filter, WM_SETTEXT, 0u, (LPARAM)L"scroll") != 0);
        check_true(wait_for_list_count(list, 2));
        (void)SendMessageW(filter, WM_IME_STARTCOMPOSITION, 0u, 0);
        (void)SendMessageW(filter, WM_KEYDOWN, VK_DOWN, 1);
        check_equal(SendMessageW(list, LB_GETCURSEL, 0u, 0), (LRESULT)0);
        (void)SendMessageW(palette, WM_COMMAND, IDOK, 0);
        check_true(IsWindow(palette) != 0);
        (void)SendMessageW(filter, WM_IME_ENDCOMPOSITION, 0u, 0);
        check_true(PostMessageW(filter, WM_KEYDOWN, VK_DOWN, 1) != 0);
        check_true(PostMessageW(filter, WM_KEYDOWN, VK_RETURN, 1) != 0);
        check_true(wait_for_window_closed(palette));
        check_true(wait_for_scroll_position(window, bottom));
        (void)SendMessageW(window, WM_VSCROLL, SB_LINEUP, 0);
        check_true(wait_for_scroll_position(window, bottom - 1));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F4, 0) != 0);
        palette = wait_for_owned_dialog(window, GTY_IDC_PALETTE_FILTER);
        check_not_null(palette);
        filter = GetDlgItem(palette, GTY_IDC_PALETTE_FILTER);
        list = GetDlgItem(palette, GTY_IDC_PALETTE_COMMANDS);
        check_true(SendMessageW(filter, WM_SETTEXT, 0u, (LPARAM)L"scroll") != 0);
        check_true(wait_for_list_count(list, 2));
        check_true(GetWindowRect(window, &resized) != 0);
        check_true(SetWindowPos(window, NULL, 0, 0, resized.right - resized.left + 24,
            resized.bottom - resized.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        check_true(wait_for_scroll_position(window, bottom));
        check_true(wait_for_list_count(list, 1)); /* Existing timer refreshes live availability. */
        check_true(SendMessageW(filter, WM_SETTEXT, 0u, (LPARAM)L"not_a_command") != 0);
        check_true(wait_for_list_count(list, 0));
        check_true(IsWindowEnabled(GetDlgItem(palette, IDOK)) == 0);
        (void)SendMessageW(palette, WM_COMMAND, IDOK, 0);
        check_true(IsWindow(palette) != 0);
        check_true(PostMessageW(window, WM_CHAR, 'x', 0) != 0);
        check_true(PostMessageW(window, WM_CHAR, 0xd800u, 0) != 0);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F3, 0) != 0);
        check_true(PostMessageW(filter, WM_KEYDOWN, VK_ESCAPE, 1) != 0);
        check_true(wait_for_window_closed(palette));
        {
            find_dialog_search search = {window, NULL, edt1};
            (void)EnumWindows(find_search_dialog, (LPARAM)&search);
            check_true(search.dialog == NULL);
        }
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_true(wait_for_title(window, L"search-replaced"));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("palette integration: dispatches search reuses its window and closes safely with the owner") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"cmd.exe /d /q\" --keybinds \""
            CLEARTTY_PALETTE_KEYS_PATH L"\"" GTY_TEST_CJK_ARGS;
        HWND window = start_app(command, &process, &job, &debugger), palette, filter, find;
        DWORD exit_code, selected;
        ULONGLONG deadline;
        check_not_null(window);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F4, 0) != 0);
        palette = wait_for_owned_dialog(window, GTY_IDC_PALETTE_FILTER);
        check_not_null(palette);
        filter = GetDlgItem(palette, GTY_IDC_PALETTE_FILTER);
        check_true(SendMessageW(filter, WM_SETTEXT, 0u, (LPARAM)L"reload") != 0);
        /* Every application launch now has one explicit configuration owner. */
        check_true(wait_for_list_count(GetDlgItem(palette, GTY_IDC_PALETTE_COMMANDS), 1));
        check_true(SendMessageW(filter, WM_SETTEXT, 0u, (LPARAM)L"find") != 0);
        check_true(wait_for_list_count(GetDlgItem(palette, GTY_IDC_PALETTE_COMMANDS), 1));
        check_true(PostMessageW(filter, WM_KEYDOWN, VK_RETURN, 1) != 0);
        find = wait_for_search_dialog(window);
        check_not_null(find); check_true(IsWindow(palette) == 0);
        check_true(IsWindowEnabled(window) != 0);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F4, 0) != 0);
        palette = wait_for_owned_dialog(window, GTY_IDC_PALETTE_FILTER);
        check_not_null(palette); check_true(IsWindowEnabled(find) == 0);
        filter = GetDlgItem(palette, GTY_IDC_PALETTE_FILTER);
        check_true(SendMessageW(filter, WM_SETTEXT, 0u, (LPARAM)L"reuse") != 0);
        (void)SendMessageW(filter, EM_SETSEL, 0u, 0);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F4, 0) != 0);
        deadline = GetTickCount64() + 3000u;
        do {
            selected = (DWORD)SendMessageW(filter, EM_GETSEL, 0u, 0);
            if (HIWORD(selected) == 5u) break;
            Sleep(10u);
        } while (GetTickCount64() < deadline);
        check_equal(HIWORD(selected), (WORD)5u);
        check_true(wait_for_owned_dialog(window, GTY_IDC_PALETTE_FILTER) == palette);
        check_true(PostMessageW(window, WM_CLOSE, 0u, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
        check_true(IsWindow(palette) == 0); check_true(IsWindow(find) == 0);
    }

    it("palette integration: reloads a config and exits on a missing file") {
        char config_path[1024], command_utf8[4096];
        wchar_t command[4096];
        static const char initial[] = GTY_TEST_PRIMARY_TEXT "[renderer]\nmin_contrast=1\n[surface]\nrows=4\ncols=80\nscrollback_lines=32";
        static const char changed[] = GTY_TEST_PRIMARY_TEXT "[renderer]\nmin_contrast=7\n[surface]\nrows=4\ncols=80\nscrollback_lines=32";
        HWND window, palette, filter;
        DWORD exit_code;
        int length = fmt(config_path, sizeof(config_path), CLEARTTY_TEST_DUMP_DIR "/cleartty-palette-{}-{}.ini",
            GetCurrentProcessId(), GetTickCount64());
        check_true(length > 0 && (size_t)length < sizeof(config_path));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, config_path, -1,
            reload_config_path, (int)(sizeof(reload_config_path) / sizeof(reload_config_path[0]))) > 0);
        check_true(write_fixture_config(reload_config_path, initial, CREATE_NEW));
        reload_config_created = true;
        length = fmt(command_utf8, sizeof(command_utf8),
            "\"{}\" --command \"\\\"{}\\\" --reload-colors\" --config \"{}\" --keybinds \"{}\"",
            CLEARTTY_APP_PATH, CLEARTTY_PTY_CHILD_PATH, config_path, CLEARTTY_PALETTE_KEYS_PATH);
        check_true(length > 0 && (size_t)length < sizeof(command_utf8));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, command_utf8, -1,
            command, (int)(sizeof(command) / sizeof(command[0]))) > 0);
        window = start_app(command, &process, &job, &debugger);
        check_not_null(window);
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 900, 400,
            SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(wait_for_pixel(window, 800, 1, RGB(0, 0, 200)));
        check_true(wait_for_dim_text(window));
        check_true(write_fixture_config(reload_config_path, changed, TRUNCATE_EXISTING));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F4, 0) != 0);
        palette = wait_for_owned_dialog(window, GTY_IDC_PALETTE_FILTER);
        check_not_null(palette);
        filter = GetDlgItem(palette, GTY_IDC_PALETTE_FILTER);
        check_true(SendMessageW(filter, WM_SETTEXT, 0u, (LPARAM)L"reload") != 0);
        check_true(wait_for_list_count(GetDlgItem(palette, GTY_IDC_PALETTE_COMMANDS), 1));
        check_true(PostMessageW(filter, WM_KEYDOWN, VK_RETURN, 1) != 0);
        check_true(wait_for_window_closed(palette));
        check_true(wait_for_title(window, L"config generation 2"));
        check_true(wait_for_contrast_text(window));
        check_true(DeleteFileW(reload_config_path) != 0); reload_config_created = false;
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F4, 0) != 0);
        palette = wait_for_owned_dialog(window, GTY_IDC_PALETTE_FILTER);
        check_not_null(palette);
        filter = GetDlgItem(palette, GTY_IDC_PALETTE_FILTER);
        check_true(SendMessageW(filter, WM_SETTEXT, 0u, (LPARAM)L"reload") != 0);
        check_true(PostMessageW(filter, WM_KEYDOWN, VK_RETURN, 1) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)1u);
    }

    it("search integration: highlights a whole wrapped URL and Ctrl opens the complete target from its middle row") {
        static const wchar_t target[] = L"https://example.invalid/this/path/continues/across/multiple/terminal/rows?x=1&y=2";
        wchar_t command[] = L"\"" CLEARTTY_LINK_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --logical-text\" --config \"" CLEARTTY_HISTORY_CONFIG_PATH
            L"\" --keybinds \"" CLEARTTY_SEARCH_KEYS_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger), dialog, edit;
        RECT client, bounds; DWORD exit_code;
        check_not_null(window); check_true(wait_for_title(window, L"logical-ready"));
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(GetClientRect(window, &client) != 0); check_true(GetWindowRect(window, &bounds) != 0);
        int cw = client.right / 40, ch = client.bottom / 4; check_true(cw > 2 && ch > 2);
        (void)SendMessageW(window, WM_KEYDOWN, VK_CONTROL, 0); (void)SendMessageW(window, WM_KEYUP, VK_CONTROL, 0);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F3, 0) != 0);
        dialog = wait_for_search_dialog(window); check_not_null(dialog);
        check_true(SetWindowPos(dialog, NULL, 0, bounds.bottom + 20, 0, 0,
            SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        edit = GetDlgItem(dialog, edt1); check_not_null(edit);
        check_true(SendMessageW(edit, WM_SETTEXT, 0u, (LPARAM)target) != 0);
        check_true(PostMessageW(edit, WM_KEYDOWN, VK_RETURN, 1) != 0);
        check_true(wait_for_pixel(window, 7 * cw + 1, 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 1, ch + 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 7 * cw + 1, 2 * ch + 1, RGB(38, 79, 120)));
        check_true(wait_for_pixel(window, 8 * cw + 1, 2 * ch + 1, RGB(0, 0, 0)));
        check_true(PostMessageW(edit, WM_KEYDOWN, VK_ESCAPE, 1) != 0); check_true(wait_for_window_closed(dialog));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_CONTROL, MAKELPARAM(5 * cw + 1, ch + 1));
        check_not_null(owned_link_tooltip(window));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_CONTROL | MK_LBUTTON, MAKELPARAM(5 * cw + 1, ch + 1));
        check_true(wait_for_capture(window, true));
        (void)SendMessageW(window, WM_LBUTTONUP, MK_CONTROL, MAKELPARAM(5 * cw + 1, ch + 1));
        check_true(wait_for_capture(window, false)); check_true(wait_for_title(window, target));
        check_equal((UINT_PTR)GetPropW(window, GTY_TEST_LINK_OPEN_COUNT), (UINT_PTR)1u);
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"logical-replaced"));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("search integration: switches native Regex mode and highlights the complete soft-wrapped target") {
        static const wchar_t expression[] = L"https://example[.]invalid/.*[?]x=[0-9]&y=[0-9]";
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --logical-text\" --config \"" CLEARTTY_HISTORY_CONFIG_PATH
            L"\" --keybinds \"" CLEARTTY_SEARCH_KEYS_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger), dialog, edit, regex;
        RECT client, bounds; DWORD exit_code; wchar_t label[32];
        check_not_null(window); check_true(wait_for_title(window, L"logical-ready"));
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(GetClientRect(window, &client) != 0); check_true(GetWindowRect(window, &bounds) != 0);
        int cw = client.right / 40, ch = client.bottom / 4; check_true(cw > 2 && ch > 2);
        (void)SendMessageW(window, WM_KEYDOWN, VK_CONTROL, 0); (void)SendMessageW(window, WM_KEYUP, VK_CONTROL, 0);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F3, 0) != 0);
        dialog = wait_for_search_dialog(window); check_not_null(dialog);
        check_true(SetWindowPos(dialog, NULL, 0, bounds.bottom + 20, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        edit = GetDlgItem(dialog, edt1); regex = GetDlgItem(dialog, chx1); check_not_null(edit); check_not_null(regex);
        check_true(IsWindowVisible(regex) != 0); check_true(IsWindowEnabled(regex) != 0);
        check_true((GetWindowLongPtrW(regex, GWL_STYLE) & WS_TABSTOP) != 0);
        check_true(GetWindowTextW(regex, label, 32) > 0); check_true(wcscmp(label, L"&Regex") == 0);
        check_equal(SendMessageW(regex, BM_GETCHECK, 0u, 0), (LRESULT)BST_UNCHECKED);
        check_true(SendMessageW(edit, WM_SETTEXT, 0u, (LPARAM)expression) != 0);
        check_true(PostMessageW(edit, WM_KEYDOWN, VK_RETURN, 1) != 0);
        check_true(wait_for_title(dialog, L"Find - no match"));
        (void)SendMessageW(dialog, WM_NEXTDLGCTL, (WPARAM)regex, TRUE);
        check_true(PostMessageW(regex, WM_KEYDOWN, VK_SPACE, 1) != 0);
        check_true(PostMessageW(regex, WM_KEYUP, VK_SPACE, 1) != 0);
        ULONGLONG checked_deadline = GetTickCount64() + 3000u;
        LRESULT checked;
        do {
            checked = SendMessageW(regex, BM_GETCHECK, 0u, 0);
            if (checked == BST_CHECKED) break;
            Sleep(10u);
        } while (GetTickCount64() < checked_deadline);
        check_equal(checked, (LRESULT)BST_CHECKED);
        check_true(PostMessageW(edit, WM_KEYDOWN, VK_RETURN, 1) != 0);
        check_true(wait_for_pixel(window, 7 * cw + 1, 1, RGB(38,79,120)));
        check_true(wait_for_pixel(window, 1, ch + 1, RGB(38,79,120)));
        check_true(wait_for_pixel(window, 7 * cw + 1, 2 * ch + 1, RGB(38,79,120)));
        check_true(wait_for_pixel(window, 8 * cw + 1, 2 * ch + 1, RGB(0,0,0)));
        check_true(wait_for_title(dialog, L"Find"));
        check_true(PostMessageW(edit, WM_KEYDOWN, VK_RETURN, 1) != 0);
        check_true(wait_for_title(dialog, L"Find - wrapped"));
        (void)SendMessageW(regex, BM_CLICK, 0u, 0);
        check_true(PostMessageW(edit, WM_KEYDOWN, VK_RETURN, 1) != 0);
        check_true(wait_for_title(dialog, L"Find - no match"));
        (void)SendMessageW(regex, BM_CLICK, 0u, 0);
        check_true(PostMessageW(edit, WM_KEYDOWN, VK_RETURN, 1) != 0);
        check_true(wait_for_title(dialog, L"Find")); /* A mode change restarts at the viewport. */
        check_true(PostMessageW(edit, WM_KEYDOWN, VK_ESCAPE, 1) != 0); check_true(wait_for_window_closed(dialog));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F3, 0) != 0);
        dialog = wait_for_search_dialog(window); check_not_null(dialog);
        check_equal(SendMessageW(GetDlgItem(dialog,chx1), BM_GETCHECK, 0u, 0), (LRESULT)BST_CHECKED);
        check_true(PostMessageW(GetDlgItem(dialog,edt1), WM_KEYDOWN, VK_ESCAPE, 1) != 0);
        check_true(wait_for_window_closed(dialog));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"logical-replaced"));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("search integration: invalid TRE syntax terminates the application with exit one") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --logical-text\" --config \"" CLEARTTY_HISTORY_CONFIG_PATH
            L"\" --keybinds \"" CLEARTTY_SEARCH_KEYS_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger), dialog; DWORD exit_code;
        check_not_null(window); check_true(wait_for_title(window, L"logical-ready"));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F3, 0) != 0);
        dialog = wait_for_search_dialog(window); check_not_null(dialog);
        (void)SendMessageW(GetDlgItem(dialog,chx1), BM_CLICK, 0u, 0);
        check_true(SendMessageW(GetDlgItem(dialog,edt1), WM_SETTEXT, 0u, (LPARAM)L"[") != 0);
        check_true(PostMessageW(GetDlgItem(dialog,edt1), WM_KEYDOWN, VK_RETURN, 1) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)1u);
        check_true(IsWindow(dialog) == 0);
    }

    it("search integration: finds historical Unicode text with native controls and keeps search keys out of ConPTY") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --search-lines\" --config \"" CLEARTTY_HISTORY_CJK_CONFIG_PATH
            L"\" --keybinds \"" CLEARTTY_SEARCH_KEYS_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger), dialog, edit;
        RECT client, bounds;
        wchar_t phase[] = L"search-stage-0";
        unsigned index;
        int first_position, cell_width;
        DWORD exit_code;
        SCROLLINFO scroll = {0};
        check_not_null(window);
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0,
            SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(wait_for_title(window, L"search-ready"));
        for (index = 0u; index < 5u; ++index) {
            phase[sizeof(phase) / sizeof(phase[0]) - 2u] = (wchar_t)(L'0' + index);
            check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
            check_true(wait_for_title(window, phase));
        }
        check_true(GetClientRect(window, &client) != 0);
        check_true(GetWindowRect(window, &bounds) != 0);
        cell_width = client.right / 40;
        check_true(cell_width > 2);
        check_equal(client.right % 40, (LONG)0);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F3, 0) != 0);
        dialog = wait_for_search_dialog(window);
        check_not_null(dialog);
        check_true(SetWindowPos(dialog, NULL, 0, bounds.bottom + 20, 0, 0,
            SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        edit = GetDlgItem(dialog, edt1);
        check_not_null(edit);
        check_true(SendMessageW(edit, WM_SETTEXT, 0u, (LPARAM)L"match-0") != 0);
        /* Enter is processed through IsDialogMessage, not terminal translation. */
        check_true(PostMessageW(edit, WM_KEYDOWN, VK_RETURN, 1) != 0);
        check_true(wait_for_title(dialog, L"Find - wrapped"));
        check_true(wait_for_pixel(window, 1, 1, RGB(38, 79, 120)));
        scroll.cbSize = sizeof(scroll); scroll.fMask = SIF_POS;
        check_true(GetScrollInfo(window, SB_VERT, &scroll) != 0);
        first_position = scroll.nPos;
        check_true(SendMessageW(edit, WM_SETTEXT, 0u, (LPARAM)L"\x4e2d\x6587") != 0);
        check_true(PostMessageW(edit, WM_KEYDOWN, VK_RETURN, 1) != 0);
        {
            bool matched = wait_for_pixel(window, cell_width * 8 + 1, 1, RGB(38, 79, 120));
            if (!matched) {
                wchar_t observed_title[128] = {0}, observed_query[128] = {0};
                HDC dc = GetDC(window);
                int x;
                (void)GetWindowTextW(dialog, observed_title, 128);
                (void)SendMessageW(edit, WM_GETTEXT, 128u, (LPARAM)observed_query);
                (void)GetScrollInfo(window, SB_VERT, &scroll);
                info("Search title=%ls query=%04x/%04x width=%ld cell=%d position=%d first=%d pixel=%lu",
                    observed_title, (unsigned)observed_query[0], (unsigned)observed_query[1], client.right, cell_width,
                    scroll.nPos, first_position, GetPixel(dc, cell_width * 8 + 1, 1));
                for (x = 0; x < client.right; ++x)
                    if (GetPixel(dc, x, 1) == RGB(38, 79, 120)) { info("First highlight pixel x=%d", x); break; }
                (void)ReleaseDC(window, dc);
            }
            check_true(matched);
        }
        check_true(PostMessageW(edit, WM_KEYDOWN, VK_RETURN, 1) != 0);
        check_true(wait_for_scroll_position(window, first_position + 1));
        check_not_null(GetDlgItem(dialog, rad1));
        (void)SendMessageW(GetDlgItem(dialog, rad1), BM_CLICK, 0u, 0);
        check_true(PostMessageW(edit, WM_KEYDOWN, VK_RETURN, 1) != 0);
        check_true(wait_for_scroll_position(window, first_position));
        check_true(SendMessageW(edit, WM_SETTEXT, 0u, (LPARAM)L"absent-query") != 0);
        check_true(PostMessageW(edit, WM_KEYDOWN, VK_RETURN, 1) != 0);
        check_true(wait_for_title(dialog, L"Find - no match"));
        check_true(PostMessageW(edit, WM_KEYDOWN, VK_ESCAPE, 1) != 0);
        check_true(wait_for_window_closed(dialog));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_true(wait_for_title(window, L"search-replaced"));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("search integration: reuses one modeless dialog and destroys it before its owner exits") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"cmd.exe /d /q\" --keybinds \""
            CLEARTTY_SEARCH_KEYS_PATH L"\"" GTY_TEST_CJK_ARGS;
        HWND window = start_app(command, &process, &job, &debugger), dialog;
        HWND edit;
        ULONGLONG deadline;
        DWORD selected;
        DWORD exit_code;
        check_not_null(window);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F3, 0) != 0);
        dialog = wait_for_search_dialog(window);
        check_not_null(dialog);
        edit = GetDlgItem(dialog, edt1);
        check_true(SendMessageW(edit, WM_SETTEXT, 0u, (LPARAM)L"reuse-query") != 0);
        (void)SendMessageW(edit, EM_SETSEL, 0u, 0);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F3, 0) != 0);
        deadline = GetTickCount64() + 3000u;
        do {
            selected = (DWORD)SendMessageW(edit, EM_GETSEL, 0u, 0);
            if (HIWORD(selected) == 11u) break;
            Sleep(10u);
        } while (GetTickCount64() < deadline);
        check_equal(HIWORD(selected), (WORD)11u);
        check_true(wait_for_search_dialog(window) == dialog);
        check_true(PostMessageW(window, WM_CLOSE, 0u, 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
        check_true(IsWindow(dialog) == 0);
    }

    it("emoji integration: preserves the explicit primary palette with blue text contrast correction resize and DPI") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --color-emoji\" --config \"" CLEARTTY_EMOJI_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger);
        RECT bounds; DWORD exit_code;
        check_not_null(window); check_true(wait_for_title(window, L"emoji-ready"));
        check_true(GetWindowRect(window, &bounds) != 0);
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0,
            bounds.right - bounds.left + 32, bounds.bottom - bounds.top,
            SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(wait_for_emoji_palette(window));
        UINT dpi = GetDpiForWindow(window); check_true(dpi > 0u);
        UINT next = dpi == 144u ? 96u : 144u;
        check_true(GetWindowRect(window, &bounds) != 0);
        (void)SendMessageW(window, WM_DPICHANGED, MAKEWPARAM(next, next), (LPARAM)&bounds);
        check_true(wait_for_emoji_palette(window));
        check_true(GetWindowRect(window, &bounds) != 0);
        (void)SendMessageW(window, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), (LPARAM)&bounds);
        check_true(wait_for_emoji_palette(window));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("grapheme integration: paints composed and decomposed rows identically after resize and DPI roundtrip") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --graphemes\" --config \"" CLEARTTY_HISTORY_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger);
        RECT client, suggested; UINT original_dpi; DWORD exit_code;
        check_not_null(window); check_true(wait_for_title(window, L"graphemes-ready"));
        check_true(GetClientRect(window, &client) != 0);
        check_true(GetWindowRect(window, &suggested) != 0);
        /* Exercise width reflow and an acknowledged renderer resize before
         * capture; the fixture process initially creates its window hidden. */
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0,
            suggested.right - suggested.left + client.right / 40,
            suggested.bottom - suggested.top, SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        original_dpi = GetDpiForWindow(window); check_true(original_dpi > 0u);
        for (unsigned pass = 0u; pass < 2u; ++pass) {
            int cw, ch; HDC dc; unsigned ink = 0u;
            if (pass != 0u) {
                UINT dpi = original_dpi == 144u ? 96u : 144u;
                check_true(GetWindowRect(window, &suggested) != 0);
                (void)SendMessageW(window, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), (LPARAM)&suggested);
                check_true(IsWindow(window) != 0);
                check_true(GetWindowRect(window, &suggested) != 0);
                (void)SendMessageW(window, WM_DPICHANGED,
                    MAKEWPARAM(original_dpi, original_dpi), (LPARAM)&suggested);
                check_true(IsWindow(window) != 0);
            }
            check_true(GetClientRect(window, &client) != 0);
            cw = client.right / 41; ch = client.bottom / 4;
            check_true(cw > 2 && ch > 2);
            {
                bool ready = wait_for_pixel(window, cw + 1, ch + 1, RGB(0, 120, 0));
                if (!ready) {
                    HDC sample = GetDC(window);
                    info("Grapheme pass=%u client=%ldx%ld cell=%dx%d", pass, client.right, client.bottom, cw, ch);
                    for (int y = 1; y < 80; y += 13)
                        info("row y=%d backgrounds=%lx,%lx,%lx,%lx", y,
                            (unsigned long)GetPixel(sample, 1, y), (unsigned long)GetPixel(sample, 13, y),
                            (unsigned long)GetPixel(sample, 25, y), (unsigned long)GetPixel(sample, 37, y));
                    (void)ReleaseDC(window, sample);
                }
                check_true(ready);
            }
            check_true(wait_for_pixel(window, 2 * cw + 1, ch + 1, RGB(0, 0, 0)));
            dc = GetDC(window); check_not_null(dc);
            bool equal = true;
            for (int y = 0; y < ch; ++y) for (int x = 0; x < 2 * cw; ++x) {
                COLORREF first = GetPixel(dc, x, y), second = GetPixel(dc, x, y + ch);
                if (first != second || first == CLR_INVALID) equal = false;
                if (GetRValue(first) > 128u) ++ink;
            }
            check_true(ReleaseDC(window, dc) != 0);
            check_true(equal);
            check_true(ink > 10u);
        }
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    

    it("VT integration: reflows colored text through native width changes and keeps appended output") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --reflow-text\" --config \"" CLEARTTY_HISTORY_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger);
        RECT client, outer; int cw, ch, border, height; DWORD exit_code;
        check_not_null(window); check_true(wait_for_title(window, L"reflow-ready"));
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(GetClientRect(window, &client) != 0); check_true(GetWindowRect(window, &outer) != 0);
        cw = client.right / 40; ch = client.bottom / 4;
        border = outer.right - outer.left - client.right; height = outer.bottom - outer.top;
        check_true(cw > 2 && ch > 2);
        check_true(SetWindowPos(window, NULL, 0, 0, 20 * cw + border, height, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"reflow-small"));
        check_true(wait_for_pixel(window, 10 * cw + 1, 2 * ch + 1, RGB(0, 0, 200)));
        check_true(wait_for_pixel(window, cw + 1, 3 * ch + 1, RGB(0, 0, 200)));
        check_true(wait_for_pixel(window, 5 * cw + 1, 3 * ch + 1, RGB(0, 0, 0)));
        check_true(SetWindowPos(window, NULL, 0, 0, 40 * cw + border, height, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"reflow-large"));
        check_true(wait_for_pixel(window, 21 * cw + 1, ch + 1, RGB(0, 0, 200)));
        check_true(wait_for_pixel(window, 25 * cw + 1, ch + 1, RGB(0, 0, 0)));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"reflow-appended"));
        check_true(wait_for_pixel(window, 22 * cw + 1, ch + 1, RGB(0, 0, 200)));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("VT integration: preserves colored history rows through native height shrink and growth") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --height-text\" --config \"" CLEARTTY_HISTORY_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger);
        RECT client, outer; int cw, ch, border, width; DWORD exit_code;
        check_not_null(window); check_true(wait_for_title(window, L"height-ready"));
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(GetClientRect(window, &client) != 0); check_true(GetWindowRect(window, &outer) != 0);
        cw = client.right / 40; ch = client.bottom / 4;
        border = outer.bottom - outer.top - client.bottom; width = outer.right - outer.left;
        check_true(cw > 2 && ch > 2);
        check_true(SetWindowPos(window, NULL, 0, 0, width, 2 * ch + border, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"height-small"));
        check_true(wait_for_pixel(window, cw + 1, 1, RGB(0, 0, 200)));
        check_true(wait_for_pixel(window, cw + 1, ch + 1, RGB(0, 200, 200)));
        check_true(SetWindowPos(window, NULL, 0, 0, width, 4 * ch + border, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"height-large"));
        check_true(wait_for_pixel(window, cw + 1, 1, RGB(0, 0, 200)));
        check_true(wait_for_pixel(window, cw + 1, ch + 1, RGB(0, 200, 200)));
        (void)SendMessageW(window, WM_VSCROLL, MAKEWPARAM(SB_TOP, 0), 0);
        check_true(wait_for_pixel(window, cw + 1, 1, RGB(200, 0, 0)));
        check_true(wait_for_pixel(window, cw + 1, ch + 1, RGB(0, 200, 0)));
        check_true(wait_for_pixel(window, cw + 1, 2 * ch + 1, RGB(0, 0, 200)));
        check_true(wait_for_pixel(window, cw + 1, 3 * ch + 1, RGB(0, 200, 200)));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0); check_true(wait_for_title(window, L"height-appended"));
        check_true(wait_for_pixel(window, 8 * cw + 1, ch + 1, RGB(0, 200, 200)));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }

    it("VT integration: displays Unicode OSC titles and clears an empty title") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --titles\"" GTY_TEST_PRIMARY_ARGS;
        HWND window = start_app(command, &process, &job, &debugger);
        DWORD exit_code;
        check_not_null(window);
        check_true(wait_for_title(window, L"cleartty-title-\x4e2d\x6587"));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_true(wait_for_title(window, L"title-two-\xd83d\xde00"));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_true(wait_for_title(window, L"ClearTTY"));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("VT integration: sends mouse presses motion releases and wheels requested by the child") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --mouse-reports\"" GTY_TEST_PRIMARY_ARGS;
        HWND window = start_app(command, &process, &job, &debugger);
        POINT origin = {1, 1};
        DWORD exit_code;
        int cell_width = 0;
        ULONGLONG deadline;
        HDC dc;
        check_not_null(window);
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 900, 400,
            SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(wait_for_pixel(window, 800, 1, RGB(0, 0, 200)));
        dc = GetDC(window);
        check_not_null(dc);
        deadline = GetTickCount64() + 3000u;
        do {
            int x;
            for (x = 1; x < 128; ++x)
                if (GetPixel(dc, x, 1) == RGB(200, 0, 0)) { cell_width = x; break; }
            if (cell_width == 0) Sleep(10u);
        } while (cell_width == 0 && GetTickCount64() < deadline);
        (void)ReleaseDC(window, dc);
        check_true(cell_width > 2 && cell_width < 128);
        /* Shift drag remains local even while tracking is enabled. */
        check_true(PostMessageW(window, WM_LBUTTONDOWN, MK_SHIFT | MK_LBUTTON, MAKELPARAM(1, 1)) != 0);
        check_true(PostMessageW(window, WM_MOUSEMOVE, MK_SHIFT | MK_LBUTTON, MAKELPARAM(cell_width + 1, 1)) != 0);
        check_true(PostMessageW(window, WM_LBUTTONUP, MK_SHIFT, MAKELPARAM(cell_width + 1, 1)) != 0);
        check_true(wait_for_pixel(window, 1, 1, RGB(38, 79, 120)));
        check_true(PostMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(1, 1)) != 0);
        check_true(PostMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(2, 1)) != 0);
        check_true(PostMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(cell_width + 1, 1)) != 0);
        check_true(PostMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(cell_width + 2, 1)) != 0);
        check_true(PostMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(cell_width + 1, 1)) != 0);
        check_true(PostMessageW(window, WM_MBUTTONDOWN, MK_MBUTTON, MAKELPARAM(1, 1)) != 0);
        check_true(PostMessageW(window, WM_MBUTTONUP, 0u, MAKELPARAM(1, 1)) != 0);
        check_true(PostMessageW(window, WM_RBUTTONDOWN, MK_RBUTTON, MAKELPARAM(1, 1)) != 0);
        check_true(PostMessageW(window, WM_RBUTTONUP, 0u, MAKELPARAM(1, 1)) != 0);
        check_true(ClientToScreen(window, &origin) != 0);
        check_true(PostMessageW(window, WM_MOUSEWHEEL, MAKEWPARAM(0u, WHEEL_DELTA / 2), MAKELPARAM(origin.x, origin.y)) != 0);
        check_true(PostMessageW(window, WM_MOUSEHWHEEL, MAKEWPARAM(0u, WHEEL_DELTA / 2), MAKELPARAM(origin.x, origin.y)) != 0);
        check_true(PostMessageW(window, WM_MOUSEWHEEL, MAKEWPARAM(0u, WHEEL_DELTA / 2), MAKELPARAM(origin.x, origin.y)) != 0);
        check_true(PostMessageW(window, WM_MOUSEHWHEEL, MAKEWPARAM(0u, WHEEL_DELTA / 2), MAKELPARAM(origin.x, origin.y)) != 0);
        check_true(PostMessageW(window, WM_MOUSEWHEEL, MAKEWPARAM(0u, (WORD)-WHEEL_DELTA), MAKELPARAM(origin.x, origin.y)) != 0);
        check_true(PostMessageW(window, WM_MOUSEHWHEEL, MAKEWPARAM(0u, (WORD)-WHEEL_DELTA), MAKELPARAM(origin.x, origin.y)) != 0);
        check_true(wait_for_pixel(window, 800, 1, RGB(0, 200, 0)));
        (void)SendMessageW(window, WM_KILLFOCUS, 0u, 0);
        (void)SendMessageW(window, WM_SETFOCUS, 0u, 0);
        check_true(wait_for_pixel(window, 800, 1, RGB(0, 200, 200)));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("VT integration: renders cursor shapes and system-clock blinking from child output") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --cursor-styles\"" GTY_TEST_PRIMARY_ARGS;
        HWND window = start_app(command, &process, &job, &debugger);
        HDC dc;
        int row_height;
        DWORD exit_code;
        UINT interval = GetCaretBlinkTime();
        check_not_null(window);
        check_true(interval != 0u);
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 900, 400,
            SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(wait_for_pixel(window, 800, 1, RGB(0, 0, 200)));
        check_true(wait_for_pixel(window, 3, 3, RGB(255, 255, 255)));
        dc = GetDC(window);
        check_not_null(dc);
        for (row_height = 1; row_height < 128; ++row_height)
            if (GetPixel(dc, 800, row_height) != RGB(0, 0, 200)) break;
        (void)ReleaseDC(window, dc);
        check_true(row_height > 4 && row_height < 128);
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_true(wait_for_pixel(window, 800, 1, RGB(0, 200, 0)));
        check_true(wait_for_pixel(window, 0, 3, RGB(255, 255, 255)));
        check_true(wait_for_pixel(window, 3, 3, RGB(0, 0, 0)));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_true(wait_for_pixel(window, 800, 1, RGB(200, 0, 0)));
        check_true(wait_for_pixel(window, 3, row_height - 1, RGB(255, 255, 255)));
        check_true(wait_for_pixel(window, 0, 3, RGB(0, 0, 0)));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_true(wait_for_pixel(window, 800, 1, RGB(200, 200, 0)));
        check_true(wait_for_pixel(window, 3, 3, RGB(255, 255, 255)));
        /* Do not alter the user's accessibility setting or wait unboundedly
         * when the configured half-period exceeds this fixture's pixel budget. */
        if (interval != INFINITE && interval < 2500u)
            check_true(wait_for_pixel(window, 3, 3, RGB(0, 0, 0)));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_true(wait_for_pixel(window, 800, 1, RGB(0, 200, 200)));
        check_true(wait_for_pixel(window, 3, 3, RGB(0, 0, 0)));
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("window: applies configured text contrast at startup and after a DPI resource update") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --contrast-colors\" --config \"" CLEARTTY_CONTRAST_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger);
        RECT suggested;
        DWORD exit_code;
        check_not_null(window);
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 900, 400,
            SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(wait_for_pixel(window, 800, 1, RGB(0, 0, 200)));
        check_true(wait_for_contrast_text(window));
        check_true(GetWindowRect(window, &suggested) != 0);
        (void)SendMessageW(window, WM_DPICHANGED, (WPARAM)MAKELONG(144, 144), (LPARAM)&suggested);
        check_true(wait_for_pixel(window, 800, 1, RGB(0, 0, 200)));
        check_true(wait_for_contrast_text(window));
        check_true(PostMessageW(window, WM_CHAR, '\r', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("window: corrects glyph edge weight in both polarities before and after DPI") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --weight-colors\" --config \"" CLEARTTY_CONTRAST_CONFIG_PATH L"\"";
        HWND window = start_app(command, &process, &job, &debugger);
        unsigned cycle;
        DWORD exit_code;
        check_not_null(window);
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 900, 400,
            SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        for (cycle = 0u; cycle < 2u; ++cycle) {
            int x = 0, y = 0;
            unsigned first = 0u;
            HDC dc;
            COLORREF inverse;
            if (cycle != 0u) {
                RECT suggested;
                check_true(GetWindowRect(window, &suggested) != 0);
                (void)SendMessageW(window, WM_DPICHANGED, (WPARAM)MAKELONG(144, 144), (LPARAM)&suggested);
                check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
            }
            check_true(wait_for_pixel(window, 800, 1, RGB(0, 0, 200)));
            check_true(find_antialiased_pixel(window, &x, &y, &first));
            check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
            check_true(wait_for_pixel(window, 800, 1, RGB(0, 200, 0)));
            dc = GetDC(window);
            check_not_null(dc);
            inverse = GetPixel(dc, x, y);
            (void)ReleaseDC(window, dc);
            check_not_equal(inverse, (COLORREF)CLR_INVALID);
            /* Encoding the two luminance blends makes their grayscale edge
             * bytes complementary; ordinary linear blending does not. */
            check_true(abs((int)GetRValue(inverse) + (int)first - 255) <= 2);
            check_true(abs((int)GetGValue(inverse) + (int)first - 255) <= 2);
            check_true(abs((int)GetBValue(inverse) + (int)first - 255) <= 2);
        }
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("icon height integration: reloads geometry transactionally and retains the ratio across DPI") {
        char config_path[1024], keys_path[1024], command_utf8[4096];
        wchar_t command[4096];
        const char initial[] = GTY_TEST_PRIMARY_TEXT "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nicon_height_scale=1\n[surface]\nrows=4\ncols=40\nscrollback_lines=32";
        const char small[] = GTY_TEST_PRIMARY_TEXT "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nicon_height_scale=0.25\n[surface]\nrows=4\ncols=40\nscrollback_lines=32";
        HWND window;
        RECT client, changed_client, suggested;
        icon_ink baseline, reduced, dpi, restored;
        int length;
        DWORD exit_code;
        UINT original_dpi;
        length = fmt(config_path, sizeof(config_path), CLEARTTY_TEST_DUMP_DIR "/cleartty-icon-height-{}-{}.ini",
            GetCurrentProcessId(), GetTickCount64());
        check_true(length > 0 && (size_t)length < sizeof(config_path));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, config_path, -1, reload_config_path, 1024) > 0);
        check_true(write_fixture_config(reload_config_path, initial, CREATE_NEW)); reload_config_created = true;
        length = fmt(keys_path, sizeof(keys_path), "{}.keys", config_path);
        check_true(length > 0 && (size_t)length < sizeof(keys_path));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, keys_path, -1, reload_keys_path, 1024) > 0);
        check_true(write_fixture_config(reload_keys_path, "F8=reload_config", CREATE_NEW)); reload_keys_created = true;
        length = fmt(command_utf8, sizeof(command_utf8),
            "\"{}\" --command \"\\\"{}\\\" --icon-height\" --config \"{}\" --keybinds \"{}\"",
            CLEARTTY_APP_PATH, CLEARTTY_PTY_CHILD_PATH, config_path, keys_path);
        check_true(length > 0 && (size_t)length < sizeof(command_utf8));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, command_utf8, -1, command, 4096) > 0);
        window = start_app(command, &process, &job, &debugger);
        check_not_null(window); check_true(wait_for_title(window, L"icons-ready"));
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 600, 300, SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(wait_for_icon_ink(window, 64, 1, 64, &baseline));
        check_true(GetClientRect(window, &client) != 0);
        original_dpi = GetDpiForWindow(window);
        check_greater(original_dpi, 0u);
        check_true(write_fixture_config(reload_config_path, small, TRUNCATE_EXISTING));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F8, 0) != 0);
        check_true(wait_for_title(window, L"config generation 2"));
        check_true(wait_for_icon_ink(window, baseline.red_height / 2,
            baseline.blue_height, baseline.blue_height, &reduced));
        check_true(GetClientRect(window, &changed_client) != 0);
        check_equal(changed_client.right, client.right);
        check_equal(changed_client.bottom, client.bottom);
        check_true(GetWindowRect(window, &suggested) != 0);
        (void)SendMessageW(window, WM_DPICHANGED, (WPARAM)MAKELONG(original_dpi * 3u / 2u, original_dpi * 3u / 2u),
            (LPARAM)&suggested);
        check_true(wait_for_icon_ink(window, baseline.blue_height / 2 + 2, baseline.blue_height + 1, 64, &dpi));
        check_true(dpi.red_height <= (dpi.blue_height + 3) / 4 + 2);
        /* Restore the fixture's font DPI before comparing original raster bounds. */
        (void)SendMessageW(window, WM_DPICHANGED, (WPARAM)MAKELONG(original_dpi, original_dpi), (LPARAM)&suggested);
        check_true(write_fixture_config(reload_config_path, initial, TRUNCATE_EXISTING));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F8, 0) != 0);
        check_true(wait_for_title(window, L"config generation 3"));
        check_true(wait_for_icon_ink(window, baseline.red_height, baseline.blue_height, baseline.blue_height, &restored));
        check_equal(restored.red_height, baseline.red_height);
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    for (unsigned system = 0u; system < 2u; ++system) {
    it("font selection integration: switches real weights for system=%u and retains selection across DPI", system) {
        char config_path[1024], keys_path[1024], command_utf8[4096];
        wchar_t command[4096];
        const char *initial = system != 0u ? "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nfamily=Consolas\nweight=400\n[surface]\nrows=4\ncols=40\nscrollback_lines=32" : GTY_TEST_PRIMARY_TEXT "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nweight=400\n[surface]\nrows=4\ncols=40\nscrollback_lines=32";
        const char *weighted = system != 0u ? "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nfamily=Consolas\nweight=700\n[surface]\nrows=4\ncols=40\nscrollback_lines=32" : "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nfile=" CLEARTTY_BOLD_FONT_PATH "\nweight=700\n[surface]\nrows=4\ncols=40\nscrollback_lines=32";
        HWND window;
        RECT suggested;
        icon_ink baseline, bold, dpi, restored;
        DWORD exit_code;
        UINT original_dpi, target_dpi;
        int length = fmt(config_path, sizeof(config_path), CLEARTTY_TEST_DUMP_DIR "/cleartty-font-select-{}-{}.ini",
            GetCurrentProcessId(), GetTickCount64());
        check_true(length > 0 && (size_t)length < sizeof(config_path));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, config_path, -1, reload_config_path, 1024) > 0);
        check_true(write_fixture_config(reload_config_path, initial, CREATE_NEW)); reload_config_created = true;
        length = fmt(keys_path, sizeof(keys_path), "{}.keys", config_path);
        check_true(length > 0 && (size_t)length < sizeof(keys_path));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, keys_path, -1, reload_keys_path, 1024) > 0);
        check_true(write_fixture_config(reload_keys_path, "F8=reload_config", CREATE_NEW)); reload_keys_created = true;
        length = fmt(command_utf8, sizeof(command_utf8),
            "\"{}\" --command \"\\\"{}\\\" --font-faces\" --config \"{}\" --keybinds \"{}\"",
            CLEARTTY_APP_PATH, CLEARTTY_PTY_CHILD_PATH, config_path, keys_path);
        check_true(length > 0 && (size_t)length < sizeof(command_utf8));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, command_utf8, -1, command, 4096) > 0);
        window = start_app(command, &process, &job, &debugger);
        check_not_null(window); check_true(wait_for_title(window, L"font-faces-ready"));
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 600, 300, SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(wait_for_colored_ink(window, 64, 0, 64, 1u, 1u, &baseline));
        original_dpi = GetDpiForWindow(window); check_greater(original_dpi, 0u);
        check_true(write_fixture_config(reload_config_path, weighted, TRUNCATE_EXISTING));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F8, 0) != 0);
        check_true(wait_for_title(window, L"config generation 2"));
        check_true(wait_for_colored_ink(window, 64, 0, 64, baseline.red_mass * 110u / 100u, 1u, &bold));
        check_true(GetWindowRect(window, &suggested) != 0);
        /* Exercise the established 16/24px admission range. A fixed atlas can
         * reject larger fonts; synthetic relative150% here was180dpi on this host. */
        target_dpi = original_dpi < 144u ? 144u : 96u;
        (void)SendMessageW(window, WM_DPICHANGED, (WPARAM)MAKELONG(target_dpi, target_dpi), (LPARAM)&suggested);
        check_true(wait_for_colored_ink(window, target_dpi > original_dpi ? 64 : bold.red_height - 1,
            0, 64, target_dpi > original_dpi ? bold.red_mass * 110u / 100u : 1u, 1u, &dpi));
        check_true(target_dpi > original_dpi ? dpi.red_mass > bold.red_mass : dpi.red_mass < bold.red_mass);
        (void)SendMessageW(window, WM_DPICHANGED, (WPARAM)MAKELONG(original_dpi, original_dpi), (LPARAM)&suggested);
        check_true(write_fixture_config(reload_config_path, initial, TRUNCATE_EXISTING));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F8, 0) != 0);
        check_true(wait_for_title(window, L"config generation 3"));
        check_true(wait_for_colored_ink(window, 64, 0, 64, baseline.red_mass, 1u, &restored));
        check_equal(restored.red_mass, baseline.red_mass);
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }
    }

    for (unsigned system = 0u; system < 2u; ++system) {
    it("font axes integration: reloads explicit width and weight for system=%u with DPI retention", system) {
        char config_path[1024], keys_path[1024], command_utf8[4096], font_source[1024], initial[2048], varied[2048];
        wchar_t command[4096];
        HWND window; RECT suggested; UINT original_dpi, target_dpi; DWORD exit_code;
        icon_ink baseline, adjusted, dpi, restored;
        int length = fmt(config_path, sizeof(config_path), CLEARTTY_TEST_DUMP_DIR "/cleartty-font-axes-{}-{}.ini",
            GetCurrentProcessId(), GetTickCount64());
        check_true(length > 0 && (size_t)length < sizeof(config_path));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, config_path, -1, reload_config_path, 1024) > 0);
        if (system != 0u) length = fmt(font_source, sizeof(font_source), "{}", "family=Bahnschrift");
        else {
            char directory[MAX_PATH]; UINT size = GetWindowsDirectoryA(directory, MAX_PATH);
            check_true(size > 0u && size < MAX_PATH);
            length = fmt(font_source, sizeof(font_source), "file={}/Fonts/bahnschrift.ttf", directory);
        }
        check_true(length > 0 && (size_t)length < sizeof(font_source));
        length = fmt(initial, sizeof(initial), "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\n{}\naxes=wght:300,wdth:100\n[surface]\nrows=4\ncols=40\nscrollback_lines=32", font_source);
        check_true(length > 0 && (size_t)length < sizeof(initial));
        length = fmt(varied, sizeof(varied), "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\n{}\nweight=100\naxes=wght:650,wdth:85\n[surface]\nrows=4\ncols=40\nscrollback_lines=32", font_source);
        check_true(length > 0 && (size_t)length < sizeof(varied));
        check_true(write_fixture_config(reload_config_path, initial, CREATE_NEW)); reload_config_created = true;
        length = fmt(keys_path, sizeof(keys_path), "{}.keys", config_path);
        check_true(length > 0 && (size_t)length < sizeof(keys_path));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, keys_path, -1, reload_keys_path, 1024) > 0);
        check_true(write_fixture_config(reload_keys_path, "F8=reload_config", CREATE_NEW)); reload_keys_created = true;
        length = fmt(command_utf8, sizeof(command_utf8),
            "\"{}\" --command \"\\\"{}\\\" --font-faces\" --config \"{}\" --keybinds \"{}\"",
            CLEARTTY_APP_PATH, CLEARTTY_PTY_CHILD_PATH, config_path, keys_path);
        check_true(length > 0 && (size_t)length < sizeof(command_utf8));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, command_utf8, -1, command, 4096) > 0);
        window = start_app(command, &process, &job, &debugger);
        check_not_null(window); check_true(wait_for_title(window, L"font-faces-ready"));
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 600, 300, SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(wait_for_colored_ink(window, 64, 0, 64, 1u, 1u, &baseline));
        original_dpi = GetDpiForWindow(window); check_true(original_dpi > 0u);
        check_true(write_fixture_config(reload_config_path, varied, TRUNCATE_EXISTING));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F8, 0) != 0);
        check_true(wait_for_title(window, L"config generation 2"));
        check_true(wait_for_colored_ink(window, 64, 0, 64, baseline.red_mass * 110u / 100u, 1u, &adjusted));
        check_true(GetWindowRect(window, &suggested) != 0);
        target_dpi = original_dpi < 144u ? 144u : 96u;
        (void)SendMessageW(window, WM_DPICHANGED, MAKEWPARAM(target_dpi, target_dpi), (LPARAM)&suggested);
        check_true(wait_for_colored_ink(window, target_dpi > original_dpi ? 64 : adjusted.red_height - 1,
            0, 64, target_dpi > original_dpi ? adjusted.red_mass : 1u, 1u, &dpi));
        check_true(target_dpi > original_dpi ? dpi.red_mass > adjusted.red_mass : dpi.red_mass < adjusted.red_mass);
        (void)SendMessageW(window, WM_DPICHANGED, MAKEWPARAM(original_dpi, original_dpi), (LPARAM)&suggested);
        check_true(write_fixture_config(reload_config_path, initial, TRUNCATE_EXISTING));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F8, 0) != 0);
        check_true(wait_for_title(window, L"config generation 3"));
        check_true(wait_for_colored_ink(window, 64, 0, 64, baseline.red_mass, 1u, &restored));
        check_equal(restored.red_mass, baseline.red_mass);
        check_true(PostMessageW(window, WM_CHAR, 'n', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0); check_equal(exit_code, (DWORD)0u);
    }
    }

    
    

    

    it("window: consumes user chords before translation and routes IME characters once") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH
            L"\" --command \"cmd.exe /d /q /k title cleartty-key-input-ready\" --keybinds \"" CLEARTTY_TEST_KEYS_PATH L"\"" GTY_TEST_CJK_ARGS;
        static const wchar_t input[] = L"exit ";
        HWND window = start_app(command, &process, &job, &debugger);
        DWORD exit_code = 0u;
        size_t index;
        check_not_null(window);
        /* GUI input-idle does not establish child-shell readiness. Wait for
         * this shell's explicit title before exercising its input contract. */
        check_true(wait_for_title(window,L"cleartty-key-input-ready"));
        /* This fixture sends synthetic IME messages without activating the
         * user's foreground window. Establish the production caret first. */
        (void)SendMessageW(window, WM_SETFOCUS, 0u, 0);
        GUITHREADINFO gui = {0}; gui.cbSize = sizeof(gui);
        check_true(GetGUIThreadInfo(GetWindowThreadProcessId(window, NULL), &gui) != 0);
        check_true(gui.hwndCaret == window);
        for (index = 0u; input[index] != L'\0'; ++index)
            check_true(PostMessageW(window, WM_CHAR, (WPARAM)input[index], 0) != 0);
        /* Without pre-translation consumption, this inserts 9 into exit 8. */
        check_true(PostMessageW(window, WM_KEYDOWN, '9', 0x000a0001) != 0);
        check_true(PostMessageW(window, WM_KEYUP, '9', (LPARAM)0xc00a0001u) != 0);
        check_true(PostMessageW(window, WM_IME_STARTCOMPOSITION, 0u, 0) != 0);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_LEFT, 0) != 0);
        check_true(PostMessageW(window, WM_IME_CHAR, '8', 0) != 0);
        check_true(PostMessageW(window, WM_IME_ENDCOMPOSITION, 0u, 0) != 0);
        check_true(PostMessageW(window, WM_CHAR, '\r', 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)8u);
    }

    it("window: routes six cursor keys according to modes received from the child") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\""
            CLEARTTY_PTY_CHILD_PATH L"\\\" --cursor-keys\"" GTY_TEST_PRIMARY_ARGS;
        static const WPARAM keys[] = {VK_UP, VK_DOWN, VK_RIGHT, VK_LEFT, VK_HOME, VK_END};
        HWND window = start_app(command, &process, &job, &debugger);
        DWORD exit_code;
        size_t index;
        check_not_null(window);
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 900, 400,
            SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(wait_for_pixel(window, 400, 1, RGB(13, 188, 121)));
        for (index = 0u; index < sizeof(keys) / sizeof(keys[0]); ++index)
            check_true(PostMessageW(window, WM_KEYDOWN, keys[index], 0) != 0);
        check_true(wait_for_pixel(window, 400, 1, RGB(205, 49, 49)));
        for (index = 0u; index < sizeof(keys) / sizeof(keys[0]); ++index)
            check_true(PostMessageW(window, WM_KEYDOWN, keys[index], 0) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("window: routes function and Alt keys before translation while honoring a disabled F1 binding") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --keybinds \"" CLEARTTY_TEST_KEYS_PATH
            L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH L"\\\" --special-window\"" GTY_TEST_PRIMARY_ARGS;
        HWND window = start_app(command, &process, &job, &debugger);
        DWORD exit_code;
        WPARAM key;
        check_not_null(window);
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 900, 400,
            SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(wait_for_pixel(window, 400, 1, RGB(13, 188, 121)));
        for (key = VK_F1; key <= VK_F12; ++key)
            check_true(PostMessageW(window, key == VK_F10 ? WM_SYSKEYDOWN : WM_KEYDOWN, key, 0) != 0);
        check_true(wait_for_pixel(window, 400, 1, RGB(205, 49, 49)));
        check_true(PostMessageW(window, WM_SYSKEYDOWN, VK_UP, (LPARAM)1u << 29u) != 0);
        check_true(PostMessageW(window, WM_SYSKEYDOWN, VK_F5, (LPARAM)1u << 29u) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("window: distinguishes keypad and main cursor scan codes and follows keypad mode changes") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\""
            CLEARTTY_PTY_CHILD_PATH L"\\\" --keypad\"" GTY_TEST_PRIMARY_ARGS;
        HWND window = start_app(command, &process, &job, &debugger);
        DWORD exit_code;
        LPARAM keypad_up = ((LPARAM)0x48u << 16u) | 1u;
        LPARAM main_up = keypad_up | ((LPARAM)1u << 24u);
        check_not_null(window);
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 900, 400,
            SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(wait_for_pixel(window, 400, 1, RGB(13, 188, 121)));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_UP, keypad_up) != 0);
        check_true(PostMessageW(window, WM_KEYDOWN, VK_UP, main_up) != 0);
        check_true(wait_for_pixel(window, 400, 1, RGB(205, 49, 49)));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_UP, keypad_up) != 0);
        check_equal(WaitForSingleObject(process.hProcess, 10000u), WAIT_OBJECT_0);
        check_true(GetExitCodeProcess(process.hProcess, &exit_code) != 0);
        check_equal(exit_code, (DWORD)0u);
    }

    it("window: displays Chinese output and projects mouse selection into the live window") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH
            L"\" --command \"cmd.exe /d /q /k echo \x4e2d\x6587\"" GTY_TEST_CJK_ARGS;
        HWND window = start_app(command, &process, &job, &debugger);
        HDC dc;
        RECT client;
        ULONGLONG deadline;
        size_t lit = 0u;
        int x, y;
        check_not_null(window);
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 700, 300,
                                 SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(GetClientRect(window, &client) != 0);
        dc = GetDC(window);
        check_not_null(dc);
        deadline = GetTickCount64() + 5000u;
        /* Exclude the bottom of each cell where the cursor underline lives.
         * Several lit pixels across the first row must come from glyphs. */
        do {
            lit = 0u;
            for (y = 0; y < 18 && y < client.bottom; ++y) {
                for (x = 0; x < 500 && x < client.right; ++x) {
                    COLORREF color = GetPixel(dc, x, y);
                    if (color != CLR_INVALID && GetRValue(color) > 32u) ++lit;
                }
            }
            if (lit <= 50u) Sleep(20u);
        } while (lit <= 50u && GetTickCount64() < deadline);
        (void)ReleaseDC(window, dc);
        check_true(lit > 50u && lit < 2000u);
        check_true(wait_for_pixel(window, 2, 1, RGB(0, 0, 0)));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(1, 1));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(200, 1));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(200, 1));
        check_true(wait_for_pixel(window, 2, 1, RGB(38, 79, 120)));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0) != 0);
        check_true(wait_for_pixel(window, 2, 1, RGB(0, 0, 0)));
        /* Reverse drag past the left edge must clamp signed mouse coordinates.
         * Losing capture ends the drag but keeps its last selected range. */
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(200, 1));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM((WORD)-20, 1));
        (void)SendMessageW(window, WM_CANCELMODE, 0u, 0);
        check_true(wait_for_pixel(window, 2, 1, RGB(38, 79, 120)));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0) != 0);
        check_true(wait_for_pixel(window, 2, 1, RGB(0, 0, 0)));
    }

    it("window: browses colored history through wheel, keybinds and scrollbar and selects historical rows") {
        wchar_t command[] = L"\"" CLEARTTY_APP_PATH L"\" --command \"\\\"" CLEARTTY_PTY_CHILD_PATH
            L"\\\" --history-colors\" --config \"" CLEARTTY_HISTORY_CONFIG_PATH
            L"\" --keybinds \"" CLEARTTY_HISTORY_KEYS_PATH L"\"";
        static const wchar_t input[] = L"next\r";
        HWND window = start_app(command, &process, &job, &debugger);
        RECT client;
        int row_height, right;
        unsigned index;
        int bottom;
        UINT wheel_lines = 0u;
        check_not_null(window);
        check_true(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0,
            SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(GetClientRect(window, &client) != 0);
        row_height = client.bottom / 4;
        right = client.right - 2;
        check_true(row_height > 2);
        for (index = 0u; index < 5u; ++index) {
            size_t unit;
            bool matched;
            HDC dc;
            COLORREF observed;
            COLORREF expected = (index & 1u) == 0u ? RGB(205, 49, 49) : RGB(13, 188, 121);
            for (unit = 0u; input[unit] != L'\0'; ++unit)
                check_true(PostMessageW(window, WM_CHAR, (WPARAM)input[unit], 0) != 0);
            matched = wait_for_pixel(window, right, row_height * 2 + 1, expected);
            dc = GetDC(window);
            observed = GetPixel(dc, right, row_height * 2 + 1);
            (void)ReleaseDC(window, dc);
            capture(index, "%u");
            capture(row_height, "%d");
            capture(observed, "%lu");
            check_true(matched);
        }
        check_true(wait_for_pixel(window, right, 1, RGB(13, 188, 121)));
        check_true(SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0u, &wheel_lines, 0u) != 0);
        {
            SCROLLINFO before = {0}, after = {0};
            before.cbSize = sizeof(before); before.fMask = SIF_ALL;
            after.cbSize = sizeof(after); after.fMask = SIF_ALL;
            /* Synchronize the scrollbar's derived position before checking a
             * fractional wheel delta; it must accumulate without scrolling. */
            (void)SendMessageW(window, WM_VSCROLL, SB_BOTTOM, 0);
            check_true(GetScrollInfo(window, SB_VERT, &before) != 0);
            (void)SendMessageW(window, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA / 2), 0);
            check_true(GetScrollInfo(window, SB_VERT, &after) != 0);
            check_equal(after.nPos, before.nPos);
            (void)SendMessageW(window, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA / 2), 0);
            check_true(GetScrollInfo(window, SB_VERT, &after) != 0);
            if (wheel_lines != 0u) check_true(after.nPos < before.nPos);
        }
        (void)SendMessageW(window, WM_MOUSEWHEEL, MAKEWPARAM(0, 10 * WHEEL_DELTA), 0);
        if (wheel_lines != 0u)
            check_true(wait_for_pixel(window, right, 1, RGB(0, 0, 0)));
        /* Acknowledge each posted action by its resulting position. A sent
         * message can overtake queued keys, so a SendMessage is no queue drain. */
        (void)SendMessageW(window, WM_VSCROLL, SB_BOTTOM, 0);
        {
            SCROLLINFO scroll = {0};
            scroll.cbSize = sizeof(scroll); scroll.fMask = SIF_ALL;
            check_true(GetScrollInfo(window, SB_VERT, &scroll) != 0);
            bottom = scroll.nMax - (int)scroll.nPage + 1;
            check_true(bottom > 0);
        }
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F11, 0) != 0);
        check_true(wait_for_scroll_position(window, bottom - 1));
        (void)SendMessageW(window, WM_VSCROLL, SB_TOP, 0);
        check_true(wait_for_pixel(window, right, 1, RGB(0, 0, 0)));
        check_true(wait_for_pixel(window, right, row_height * 2 + 1, RGB(205, 49, 49)));
        (void)SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(1, row_height * 2 + 1));
        (void)SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(150, row_height * 2 + 1));
        (void)SendMessageW(window, WM_LBUTTONUP, 0u, MAKELPARAM(150, row_height * 2 + 1));
        check_true(wait_for_pixel(window, 2, row_height * 2 + 1, RGB(38, 79, 120)));
        check_true(PostMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0) != 0);
        check_true(wait_for_pixel(window, 2, row_height * 2 + 1, RGB(205, 49, 49)));
        {
            SCROLLINFO scroll = {0};
            scroll.cbSize = sizeof(scroll);
            scroll.fMask = SIF_ALL;
            check_true(GetScrollInfo(window, SB_VERT, &scroll) != 0);
            check_equal(scroll.nPos, 0);
            check_equal(scroll.nPage, (UINT)4u);
            check_true(scroll.nMax > 3);
        }
        check_true(PostMessageW(window, WM_KEYDOWN, VK_F12, 0) != 0);
        check_true(wait_for_scroll_position(window, 1));
        (void)SendMessageW(window, WM_VSCROLL, SB_BOTTOM, 0);
        check_true(wait_for_pixel(window, right, 1, RGB(13, 188, 121)));
        (void)SendMessageW(window, WM_VSCROLL, SB_TOP, 0);
        check_true(wait_for_scroll_position(window, 0));
        check_true(PostMessageW(window, WM_CHAR, 'x', 0) != 0);
        check_true(wait_for_scroll_position(window, bottom));
        check_true(wait_for_pixel(window, right, 1, RGB(13, 188, 121)));
    }
}
