#include "settings_menu_win32.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#define GLFW_INCLUDE_NONE
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>
#include <utility>

namespace cleartty {

namespace {
constexpr UINT settings_command = 0x1fe0;

LRESULT CALLBACK title_menu_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
                                 UINT_PTR id, DWORD_PTR data) {
    if (message == WM_SYSCOMMAND && (wparam & 0xfff0) == settings_command) {
        *reinterpret_cast<bool*>(data) = true;
        return 0;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, title_menu_proc, id);
    return DefSubclassProc(window, message, wparam, lparam);
}
}

SettingsMenuHook::~SettingsMenuHook() {
    const auto window = static_cast<HWND>(window_);
    if (window && RemoveWindowSubclass(window, title_menu_proc, settings_command)) {
        if (const auto menu = GetSystemMenu(window, FALSE)) DeleteMenu(menu, settings_command, MF_BYCOMMAND);
    }
}

bool SettingsMenuHook::attach_title_menu() {
    const auto current = glfwGetCurrentContext();
    const auto window = current ? glfwGetWin32Window(current) : nullptr;
    const auto menu = window ? GetSystemMenu(window, FALSE) : nullptr;
    if (!menu || !SetWindowSubclass(window, title_menu_proc, settings_command,
                                   reinterpret_cast<DWORD_PTR>(&requested_))) return false;
    if (!InsertMenuW(menu, SC_CLOSE, MF_BYCOMMAND | MF_STRING, settings_command, L"Settings...")) {
        RemoveWindowSubclass(window, title_menu_proc, settings_command);
        return false;
    }
    window_ = window;
    return true;
}

bool SettingsMenuHook::take_title_menu_request() {
    return std::exchange(requested_, false);
}

}
#endif
