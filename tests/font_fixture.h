#ifndef CLEARTTY_TEST_FONT_FIXTURE_H
#define CLEARTTY_TEST_FONT_FIXTURE_H

#include <cmeta/compiler.h>
#include <file/fs.h>
#include <windows.h>

/* Uses an installed Windows font; no font binary is copied into the repo. */
CMETA_LOCAL int test_read_font(fs_buf_t *bytes) {
    char windows_directory[MAX_PATH];
    char font_path[MAX_PATH];
    UINT length = GetWindowsDirectoryA(windows_directory, MAX_PATH);
    if (length == 0u || length >= MAX_PATH) return -1;
    if (fs_path_join(font_path, sizeof(font_path), windows_directory,
                           "Fonts/consola.ttf") != 0) return -1;
    return fs_read_file(font_path, bytes);
}

CMETA_LOCAL int test_read_cjk_font(fs_buf_t *bytes) {
    char windows_directory[MAX_PATH], font_path[MAX_PATH];
    UINT length = GetWindowsDirectoryA(windows_directory, MAX_PATH);
    if (length == 0u || length >= MAX_PATH) return -1;
    if (fs_path_join(font_path, sizeof(font_path), windows_directory,
                           "Fonts/msyh.ttc") != 0) return -1;
    return fs_read_file(font_path, bytes);
}

CMETA_LOCAL int test_read_color_font(fs_buf_t *bytes) {
    char directory[MAX_PATH], path[MAX_PATH];
    UINT length = GetWindowsDirectoryA(directory, MAX_PATH);
    if (length == 0u || length >= MAX_PATH ||
        fs_path_join(path, sizeof(path), directory, "Fonts/seguiemj.ttf") != 0) return -1;
    return fs_read_file(path, bytes);
}

#endif
