#pragma once

#include <filesystem>
#include <string>
#include <windows.h>

namespace cleartty {

inline std::filesystem::path windows_executable_path() {
    constexpr DWORD max_path_units = 32768;
    std::wstring path(max_path_units, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), max_path_units);
    if (length == 0 || length >= max_path_units) return {};
    path.resize(length);
    return path;
}

}
