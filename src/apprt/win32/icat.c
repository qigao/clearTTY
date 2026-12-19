#include "../../common/image_sender.h"
#include "../../common/kitty_osc.h"
#include "text_scratch_win32.h"
#include <core/fmt.h>
#include "../../platform/file_internal.h"
#include <cleartty/image.h>
#include <core/tlog.h>
#include <windows.h>
#include <wchar.h>
#include <string.h>

typedef struct icat_output {
    HANDLE handle;
    uint32_t reserve;
    vstr up;
    bool started;
} icat_output;

static cleartty_status icat_write(HANDLE handle, vstr bytes) {
    size_t offset = 0u;
    while (offset < bytes.len) {
        DWORD written = 0u;
        if (!WriteFile(handle, bytes.data+offset, (DWORD)(bytes.len-offset), &written, NULL) ||
            written == 0u) return CLEARTTY_IO_ERROR;
        offset += written;
    }
    return CLEARTTY_OK;
}
static cleartty_status icat_image_write(void *self, vstr bytes) {
    icat_output *output = self;
    if (!output->started) {
        for (uint32_t i = 0u; i < output->reserve; ++i) {
            cleartty_status status = icat_write(output->handle, vstr_from_cstr("\r\n"));
            if (status != CLEARTTY_OK) return status;
        }
        if (output->up.len!=0u) {
            cleartty_status status = icat_write(output->handle, output->up);
            if (status != CLEARTTY_OK) return status;
        }
        output->started = true;
    }
    return icat_write(output->handle, bytes);
}
static bool icat_number(const wchar_t *text, uint32_t *out) {
    uint32_t number = 0u;
    if (*text == 0) return false;
    for (; *text != 0; ++text) {
        if (*text < L'0' || *text > L'9') return false;
        number = number*10u+(uint32_t)(*text-L'0');
        if (number > 4096u) return false;
    }
    if (number == 0u) return false;
    *out = number; return true;
}
int wmain(int argc, wchar_t **argv) {
    const tlog_config_t log_options = {.min_level = SALTS_LOG_LEVEL_ERROR, .buffer_size = 65536u, .pool_size = 32768u};
    tlog_t *log = tlog_create(&log_options);
    if (log == NULL) return 1;
    const console_sink_opts_t sink_options = {.output = stderr, .use_colors = 0, .pattern = "{component}: {message}"};
    log_sink_t *sink = sink_console_create(&sink_options);
    if (sink == NULL || tlog_add_sink(log, sink) != 0) {
        if (sink != NULL) sink_destroy(sink);
        tlog_destroy(log); return 1;
    }
    cleartty_status status = CLEARTTY_OK;
    const char *phase = "arguments";
    const wchar_t *filename = NULL;
    uint32_t columns = 0u, rows = 0u;
    bool no_reserve = false;
    const bool clear = argc == 2 && wcscmp(argv[1], L"--clear") == 0;
    /* Four UTF8 bytes per native file path unit; read_file enforces its32768
     * UTF16-unit path contract before opening. Both cursor commands are bounded
     * uint32 decimal values and borrow these buffers through synchronous send. */
    enum { ICAT_PATH_BYTES=4*32768 };
    cleartty_owned_bytes path={0}; char up_buffer[32],down_buffer[32]; vstr down={0};
    stl_allocator allocator=cleartty_heap_allocator();
    cleartty_owned_bytes contents = {0};
    icat_output output = {.handle = GetStdHandle(STD_OUTPUT_HANDLE)};
    DWORD console_mode = 0u;
    bool restore_mode = false;
    image_carrier carrier = IMAGE_APC;
    if (argc == 2 && wcscmp(argv[1], L"--help") == 0) {
        status = icat_write(output.handle, vstr_from_cstr(
            "Usage: cleartty-icat [--columns N] [--rows N] [--no-reserve] IMAGE\r\n"
            "       cleartty-icat --clear\r\n"
            "Display a PNG/JPEG using Kitty graphics. Cell extents must be 1..4096.\r\n"
            "Fit the picture within the requested cells and leave room for the prompt.\r\n"
            "--no-reserve emits only the graphics stream, with natural size by default.\r\n"
            "--clear removes visible images and keeps the terminal text.\r\n"
            "ClearTTY sessions use OSC transport. Redirected output uses standard Kitty APC.\r\n"));
        goto done;
    }
    for (int i = 1; !clear && i < argc; ++i) {
        if (wcscmp(argv[i], L"--no-reserve") == 0 && !no_reserve) no_reserve = true;
        else if (wcscmp(argv[i], L"--columns") == 0 && columns == 0u && i+1 < argc) {
            if (!icat_number(argv[++i], &columns)) { status = CLEARTTY_INVALID_ARGUMENT; goto done; }
        } else if (wcscmp(argv[i], L"--rows") == 0 && rows == 0u && i+1 < argc) {
            if (!icat_number(argv[++i], &rows)) { status = CLEARTTY_INVALID_ARGUMENT; goto done; }
        } else if (argv[i][0] != L'-' && filename == NULL) filename = argv[i];
        else { status = CLEARTTY_INVALID_ARGUMENT; goto done; }
    }
    if (!clear) {
        if (filename == NULL) { status = CLEARTTY_INVALID_ARGUMENT; goto done; }
        phase = "Unicode file path";
        if (filename[0]==L'\0') { status=CLEARTTY_INVALID_DATA; goto done; }
        status=win32_text_utf8(allocator,filename,ICAT_PATH_BYTES,&path);
        if (status!=CLEARTTY_OK) goto done;
        phase = "image file read";
        status=read_regular_file(allocator,path.bytes.data,CLEARTTY_IMAGE_MAX_SOURCE_BYTES,&contents);
        if (status != CLEARTTY_OK) goto done;
    }
    wchar_t transport[2];
    if (GetEnvironmentVariableW(KITTY_OSC_ENV,transport,2u) == 1u && transport[0] == L'1' &&
        GetConsoleMode(output.handle,&console_mode)) {
        carrier = IMAGE_OSC;
        if ((console_mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) == 0u) {
            phase = "console output mode";
            if (!SetConsoleMode(output.handle,console_mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) {
                status = CLEARTTY_IO_ERROR; goto done;
            }
            restore_mode = true;
        }
    }
    if (clear) {
        phase = "clear visible Kitty images";
        status = icat_write(output.handle, vstr_from_cstr(carrier == IMAGE_OSC ?
            "\x1b]" KITTY_OSC_PREFIX "a=d,d=A,q=2\x07" : "\x1b_Ga=d,d=A,q=2\x1b\\"));
        goto done;
    }
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (!no_reserve || carrier == IMAGE_OSC) {
        phase = "console geometry";
        if (!GetConsoleScreenBufferInfo(output.handle, &info)) { status = CLEARTTY_IO_ERROR; goto done; }
    }
    if (carrier == IMAGE_OSC) {
        /* Commit the current cursor to flush ConPTY's initial clear before
         * the first OSC packet. The cursor and cells keep their values. */
        phase = "console cursor synchronization";
        if (!SetConsoleCursorPosition(output.handle,info.dwCursorPosition)) { status = CLEARTTY_IO_ERROR; goto done; }
    }
    if (!no_reserve) {
        const int width = info.srWindow.Right-info.srWindow.Left+1;
        const int height = info.srWindow.Bottom-info.srWindow.Top+1;
        if (width < 1 || height < 3) { status = CLEARTTY_CAPACITY_EXCEEDED; goto done; }
        /* Moving the cursor does not clip a Kitty placement. Bound both
         * dimensions so even a tall image stays inside the reserved rows. */
        const uint32_t max_columns = width > 4096 ? 4096u : (uint32_t)width;
        const uint32_t max_rows = height-2 > 4096 ? 4096u : (uint32_t)(height-2);
        if (columns == 0u || columns > max_columns) columns = max_columns;
        if (rows == 0u || rows > max_rows) rows = max_rows;
        output.reserve = rows;
        int up_length=fmt(up_buffer,sizeof(up_buffer),"\x1b[{}A\r",output.reserve);
        int down_length=fmt(down_buffer,sizeof(down_buffer),"\x1b[{}B\r\n",output.reserve);
        if (up_length<=0 || (size_t)up_length>=sizeof(up_buffer) ||
            down_length<=0 || (size_t)down_length>=sizeof(down_buffer)) { status=CLEARTTY_INVALID_STATE; goto done; }
        output.up=vstr_from_buf(up_buffer,(size_t)up_length); down=vstr_from_buf(down_buffer,(size_t)down_length);
    }
    phase = "Kitty image transmission";
    status = image_send_kitty(allocator, contents.bytes, columns, rows, carrier, !no_reserve, icat_image_write, &output);
    if (status == CLEARTTY_OK && down.len!=0u) status = icat_write(output.handle, down);
done:
    if (restore_mode && !SetConsoleMode(output.handle,console_mode) && status == CLEARTTY_OK) {
        phase = "restore console output mode";
        status = CLEARTTY_IO_ERROR;
    }
    if (status != CLEARTTY_OK)
        SALTS_LOG_ERRORF(log, "cleartty-icat", "{}: {}. Use --help for usage.", phase, cleartty_status_string(status));
    cleartty_owned_bytes_destroy(&contents); cleartty_owned_bytes_destroy(&path);
    tlog_flush(log); tlog_destroy(log);
    return status == CLEARTTY_OK ? 0 : status == CLEARTTY_INVALID_ARGUMENT ? 2 : 1;
}
