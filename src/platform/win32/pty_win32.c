#include <cleartty/pty.h>
#include "../../common/allocation_internal.h"

#include <limits.h>
#include <stdlib.h>
#include <windows.h>
#include <conpty.h>
#include <wchar.h>
#include <string.h>

struct gty_pty {
    stl_allocator allocator;
    HPCON console;
    HANDLE input_write;
    HANDLE output_read;
    HANDLE process;
    HANDLE job;
};

static void gty_close_handle(HANDLE *handle) {
    if (*handle != NULL && *handle != INVALID_HANDLE_VALUE) {
        if (!CloseHandle(*handle)) abort();
        *handle = NULL;
    }
}

/* The redistributable otherwise searches for another host internally. Require
 * its matching adjacent host and pin the file through console creation. */
static HANDLE gty_conpty_host(void) {
    wchar_t path[32768];
    wchar_t executable[32768];
    wchar_t *leaf;
    HMODULE module = GetModuleHandleW(L"conpty.dll");
    DWORD length = module == NULL ? 0u : GetModuleFileNameW(module, path, 32768u);
    if (length == 0u || length >= 32768u) return INVALID_HANDLE_VALUE;
    leaf = wcsrchr(path, L'\\');
    if (leaf == NULL || (size_t)(leaf + 1 - path) + 16u >= 32768u) return INVALID_HANDLE_VALUE;
    length = GetModuleFileNameW(NULL, executable, 32768u);
    if (length == 0u || length >= 32768u) return INVALID_HANDLE_VALUE;
    wchar_t *executable_leaf = wcsrchr(executable, L'\\');
    if (executable_leaf == NULL || leaf - path != executable_leaf - executable ||
        CompareStringOrdinal(path, (int)(leaf - path), executable,
            (int)(executable_leaf - executable), TRUE) != CSTR_EQUAL) return INVALID_HANDLE_VALUE;
    memcpy(leaf + 1, L"OpenConsole.exe", sizeof(L"OpenConsole.exe"));
    return CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ, NULL, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL, NULL);
}

static void gty_close_console(HPCON *console) {
    if (*console != NULL && *console != INVALID_HANDLE_VALUE) {
        ConptyClosePseudoConsole(*console);
        *console = NULL;
    }
}

static gty_status gty_command_line_wide(stl_allocator allocator, vstr command_line,
                                        wchar_t **out_wide, size_t *out_bytes) {
    int source_length;
    int wide_length;
    size_t bytes;
    wchar_t *wide;

    *out_wide = NULL;
    *out_bytes = 0u;
    if (!vstr_is_valid(command_line) || command_line.len == 0u)
        return GTY_INVALID_ARGUMENT;
    if (command_line.len > (size_t)INT_MAX) return GTY_CAPACITY_EXCEEDED;
    if (memchr(command_line.data, 0, command_line.len) != NULL) return GTY_INVALID_DATA;
    source_length = (int)command_line.len;
    wide_length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                      command_line.data, source_length,
                                      NULL, 0);
    if (wide_length <= 0) return GTY_INVALID_DATA;
    if (wide_length > 32766) return GTY_CAPACITY_EXCEEDED;
    if ((size_t)wide_length > (SIZE_MAX / sizeof(wchar_t)) - 1u)
        return GTY_CAPACITY_EXCEEDED;
    bytes = ((size_t)wide_length + 1u) * sizeof(wchar_t);
    void *storage = NULL; size_t allocated;
    gty_status status = gty_array_allocate(allocator, bytes, 1u, &storage, &allocated);
    if (status != GTY_OK) return status;
    wide = storage;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, command_line.data,
                            source_length, wide, wide_length) != wide_length) {
        allocator.deallocate(allocator.context, wide, bytes);
        return GTY_INVALID_DATA;
    }
    wide[wide_length] = L'\0';
    *out_wide = wide;
    *out_bytes = bytes;
    return GTY_OK;
}

gty_status gty_pty_create(stl_allocator allocator, uint16_t cols, uint16_t rows, vstr command_line,
                          gty_pty **out_pty) {
    const gty_pty_launch_options options = {cols, rows, command_line, {0}};
    return gty_pty_launch(allocator, &options, out_pty);
}

gty_status gty_pty_launch(stl_allocator allocator, const gty_pty_launch_options *options, gty_pty **out_pty) {
    gty_pty *pty = NULL;
    HANDLE input_read = NULL;
    HANDLE output_write = NULL;
    HANDLE host = INVALID_HANDLE_VALUE;
    SIZE_T attributes_size = 0u;
    size_t attributes_bytes = 0u, wide_command_bytes = 0u, wide_directory_bytes = 0u;
    LPPROC_THREAD_ATTRIBUTE_LIST attributes = NULL;
    STARTUPINFOEXW startup = {0};
    PROCESS_INFORMATION process_info = {0};
    COORD size;
    wchar_t *wide_command = NULL;
    wchar_t *wide_directory = NULL;
    HRESULT result;
    gty_status status = GTY_DEPENDENCY_ERROR;
    BOOL attributes_initialized = FALSE;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION job_limits = {0};

    if (options == NULL || out_pty == NULL || !gty_allocator_valid(allocator) || options->cols == 0u || options->rows == 0u ||
        options->cols > (uint16_t)SHRT_MAX || options->rows > (uint16_t)SHRT_MAX ||
        !vstr_is_valid(options->command_line) || options->command_line.len == 0u ||
        !vstr_is_valid(options->directory)) {
        return GTY_INVALID_ARGUMENT;
    }
    *out_pty = NULL;
    status = gty_command_line_wide(allocator, options->command_line, &wide_command, &wide_command_bytes);
    if (status != GTY_OK) return status;
    if (options->directory.len != 0u) {
        status = gty_command_line_wide(allocator, options->directory, &wide_directory, &wide_directory_bytes);
        if (status != GTY_OK) goto cleanup;
    }
    void *storage = NULL; size_t allocated;
    status = gty_array_allocate(allocator, 1u, sizeof(*pty), &storage, &allocated);
    if (status != GTY_OK) goto cleanup;
    pty = storage; pty->allocator = allocator;
    status = GTY_DEPENDENCY_ERROR;
    host = gty_conpty_host();
    if (host == INVALID_HANDLE_VALUE) goto cleanup;
    pty->job = CreateJobObjectW(NULL, NULL);
    if (pty->job == NULL) goto cleanup;
    job_limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(pty->job, JobObjectExtendedLimitInformation,
                                  &job_limits, sizeof(job_limits))) goto cleanup;

    if (!CreatePipe(&input_read, &pty->input_write, NULL, 0u) ||
        !CreatePipe(&pty->output_read, &output_write, NULL, 0u)) {
        status = GTY_IO_ERROR;
        goto cleanup;
    }

    size.X = (SHORT)options->cols;
    size.Y = (SHORT)options->rows;
    result = ConptyCreatePseudoConsole(size, input_read, output_write, 0u,
                                 &pty->console);
    gty_close_handle(&host);
    if (FAILED(result)) {
        status = GTY_DEPENDENCY_ERROR;
        goto cleanup;
    }

    startup.StartupInfo.cb = sizeof(startup);
    /*
     * Prevent CreateProcess from duplicating redirected parent standard
     * handles. NULL STARTF_USESTDHANDLES entries let ConPTY install its own
     * console handles for the child.
     */
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    (void)InitializeProcThreadAttributeList(NULL, 1u, 0u, &attributes_size);
    if (attributes_size == 0u) goto cleanup;
    storage = NULL;
    status = gty_array_allocate(allocator, attributes_size, 1u, &storage, &attributes_bytes);
    if (status != GTY_OK) goto cleanup;
    attributes = storage;
    status = GTY_DEPENDENCY_ERROR;
    if (!InitializeProcThreadAttributeList(attributes, 1u, 0u,
                                           &attributes_size)) {
        goto cleanup;
    }
    attributes_initialized = TRUE;
    if (!UpdateProcThreadAttribute(attributes, 0u,
            PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, pty->console,
            sizeof(pty->console), NULL, NULL)) {
        goto cleanup;
    }
    startup.lpAttributeList = attributes;

    if (!CreateProcessW(NULL, wide_command, NULL, NULL, FALSE,
                        EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT |
                            CREATE_SUSPENDED,
                        NULL, wide_directory, &startup.StartupInfo, &process_info)) {
        goto cleanup;
    }
    if (!AssignProcessToJobObject(pty->job, process_info.hProcess) ||
        ResumeThread(process_info.hThread) == (DWORD)-1) {
        /* The unpublished suspended child must never escape its owner. */
        (void)TerminateProcess(process_info.hProcess, ERROR_PROCESS_ABORTED);
        (void)WaitForSingleObject(process_info.hProcess, INFINITE);
        goto cleanup;
    }
    pty->process = process_info.hProcess;
    gty_close_handle(&process_info.hThread);

    DeleteProcThreadAttributeList(attributes);
    allocator.deallocate(allocator.context, attributes, attributes_bytes);
    attributes = NULL;
    gty_close_handle(&input_read);
    gty_close_handle(&output_write);
    allocator.deallocate(allocator.context, wide_command, wide_command_bytes);
    if (wide_directory != NULL) allocator.deallocate(allocator.context, wide_directory, wide_directory_bytes);
    *out_pty = pty;
    return GTY_OK;

cleanup:
    gty_close_handle(&host);
    if (attributes != NULL) {
        if (attributes_initialized) DeleteProcThreadAttributeList(attributes);
        allocator.deallocate(allocator.context, attributes, attributes_bytes);
    }
    gty_close_handle(&process_info.hThread);
    gty_close_handle(&process_info.hProcess);
    gty_close_handle(&input_read);
    gty_close_handle(&output_write);
    if (pty != NULL) {
        gty_close_handle(&pty->input_write);
        gty_close_console(&pty->console);
        gty_close_handle(&pty->output_read);
        gty_close_handle(&pty->process);
        gty_close_handle(&pty->job);
        allocator.deallocate(allocator.context, pty, sizeof(*pty));
    }
    if (wide_command != NULL) allocator.deallocate(allocator.context, wide_command, wide_command_bytes);
    if (wide_directory != NULL) allocator.deallocate(allocator.context, wide_directory, wide_directory_bytes);
    return status;
}

gty_status gty_pty_read(gty_pty *pty, uint8_t *buffer, size_t capacity,
                        size_t *out_read) {
    DWORD read_count = 0u;
    DWORD error;
    if (out_read == NULL) return GTY_INVALID_ARGUMENT;
    *out_read = 0u;
    if (pty == NULL || pty->output_read == NULL || buffer == NULL ||
        capacity == 0u) return GTY_INVALID_ARGUMENT;
    if (capacity > (size_t)MAXDWORD) return GTY_CAPACITY_EXCEEDED;
    if (ReadFile(pty->output_read, buffer, (DWORD)capacity, &read_count, NULL)) {
        *out_read = (size_t)read_count;
        return read_count == 0u ? GTY_CLOSED : GTY_OK;
    }
    error = GetLastError();
    if (error == ERROR_BROKEN_PIPE || error == ERROR_PIPE_NOT_CONNECTED ||
        error == ERROR_NO_DATA) return GTY_CLOSED;
    return GTY_IO_ERROR;
}

gty_status gty_pty_write(gty_pty *pty, const uint8_t *bytes, size_t length,
                         size_t *out_written) {
    size_t total = 0u;
    DWORD written = 0u;
    DWORD error;
    if (out_written == NULL) return GTY_INVALID_ARGUMENT;
    *out_written = 0u;
    if (pty == NULL || pty->input_write == NULL ||
        (length != 0u && bytes == NULL)) return GTY_INVALID_ARGUMENT;
    if (length > (size_t)MAXDWORD) return GTY_CAPACITY_EXCEEDED;
    while (total < length) {
        if (!WriteFile(pty->input_write, bytes + total,
                       (DWORD)(length - total), &written, NULL)) {
            error = GetLastError();
            *out_written = total;
            if (error == ERROR_BROKEN_PIPE || error == ERROR_PIPE_NOT_CONNECTED ||
                error == ERROR_NO_DATA) return GTY_CLOSED;
            return GTY_IO_ERROR;
        }
        if (written == 0u) {
            *out_written = total;
            return GTY_IO_ERROR;
        }
        total += (size_t)written;
    }
    *out_written = total;
    return GTY_OK;
}

gty_status gty_pty_resize(gty_pty *pty, uint16_t cols, uint16_t rows) {
    COORD size;
    HRESULT result;
    if (pty == NULL || pty->console == NULL || cols == 0u || rows == 0u ||
        cols > (uint16_t)SHRT_MAX || rows > (uint16_t)SHRT_MAX)
        return GTY_INVALID_ARGUMENT;
    size.X = (SHORT)cols;
    size.Y = (SHORT)rows;
    result = ConptyResizePseudoConsole(pty->console, size);
    return SUCCEEDED(result) ? GTY_OK : GTY_IO_ERROR;
}

gty_status gty_pty_close_input(gty_pty *pty) {
    if (pty == NULL) return GTY_INVALID_ARGUMENT;
    gty_close_handle(&pty->input_write);
    return GTY_OK;
}

gty_status gty_pty_close(gty_pty *pty) {
    if (pty == NULL) return GTY_INVALID_ARGUMENT;
    gty_close_handle(&pty->job);
    gty_close_console(&pty->console);
    return GTY_OK;
}

gty_status gty_pty_wait(gty_pty *pty, uint32_t timeout_ms,
                        uint32_t *out_exit_code) {
    DWORD wait_result;
    DWORD exit_code;
    if (pty == NULL || pty->process == NULL || out_exit_code == NULL)
        return GTY_INVALID_ARGUMENT;
    wait_result = WaitForSingleObject(pty->process, (DWORD)timeout_ms);
    if (wait_result == WAIT_TIMEOUT) return GTY_TIMEOUT;
    if (wait_result != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(pty->process, &exit_code)) return GTY_IO_ERROR;
    *out_exit_code = (uint32_t)exit_code;
    return GTY_OK;
}

void gty_pty_destroy(gty_pty *pty) {
    if (pty == NULL) return;
    /* Quiescent destruction does not need the final ConPTY output frame. */
    gty_close_handle(&pty->output_read);
    (void)gty_pty_close(pty);
    gty_close_handle(&pty->input_write);
    gty_close_handle(&pty->process);
    stl_allocator allocator = pty->allocator;
    allocator.deallocate(allocator.context, pty, sizeof(*pty));
}
