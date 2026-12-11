#include "window_launch_win32.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace cleartty {
namespace {

constexpr wchar_t inbox_class[] = L"ClearTTY.WindowLaunch.1";
constexpr ULONG_PTR launch_message = 0x43545410;
constexpr size_t max_payload = 256 * 1024;
constexpr size_t max_pending = 32;

std::wstring launch_endpoint(const std::filesystem::path& executable) {
    auto path = executable.native();
    CharLowerBuffW(path.data(), static_cast<DWORD>(path.size()));
    uint64_t hash = UINT64_C(14695981039346656037);
    const auto hash_unit = [&hash](uint64_t unit) {
        hash ^= unit;
        hash *= UINT64_C(1099511628211);
    };
    for (wchar_t unit : path) hash_unit(static_cast<uint16_t>(unit));

    using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
    const auto native = CreateFileW(executable.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (native == INVALID_HANDLE_VALUE) return {};
    const Handle image(native, CloseHandle);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(image.get(), &info)) return {};

    // A running Windows process can keep its old executable mapped after an
    // update. Only hand launches to an instance of the same executable file.
    hash_unit(info.dwVolumeSerialNumber);
    hash_unit(info.nFileIndexHigh);
    hash_unit(info.nFileIndexLow);
    hash_unit(info.ftLastWriteTime.dwHighDateTime);
    hash_unit(info.ftLastWriteTime.dwLowDateTime);
    return std::wstring(inbox_class) + L"." + std::to_wstring(hash);
}

LRESULT CALLBACK inbox_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    if (message != WM_COPYDATA) return DefWindowProcW(window, message, wparam, lparam);
    auto* pending = reinterpret_cast<std::deque<WindowLaunch>*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(lparam);
    if (!pending || pending->size() >= max_pending || !data || !data->lpData ||
        data->cbData < 2 || data->cbData > max_payload ||
        data->dwData < launch_message || data->dwData > launch_message + 3) return FALSE;
    const std::string_view payload(static_cast<const char*>(data->lpData), data->cbData);
    const auto separator = payload.find('\0');
    if (separator == 0 || separator == std::string_view::npos ||
        payload.find('\0', separator + 1) != std::string_view::npos) return FALSE;
    try {
        const auto options = data->dwData - launch_message;
        pending->push_back({std::string(payload.substr(0, separator)),
            std::string(payload.substr(separator + 1)), (options & 1u) != 0, (options & 2u) != 0});
        return TRUE;
    } catch (...) {
        return FALSE;
    }
}

}

WindowLaunchInbox::~WindowLaunchInbox() {
    if (window_) DestroyWindow(static_cast<HWND>(window_));
}

bool WindowLaunchInbox::forward_or_listen(const std::filesystem::path& executable, const WindowLaunch& initial) {
    const auto endpoint = launch_endpoint(executable);
    if (endpoint.empty()) return false;
    using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
    const Handle lock(CreateMutexW(nullptr, FALSE, (L"Local\\" + endpoint).c_str()), CloseHandle);
    const auto acquired = lock ? WaitForSingleObject(lock.get(), 5000) : WAIT_FAILED;
    if (acquired != WAIT_OBJECT_0 && acquired != WAIT_ABANDONED)
        throw std::runtime_error("Could not coordinate ClearTTY window creation");
    const Handle held(lock.get(), ReleaseMutex);
    if (const auto existing = FindWindowExW(HWND_MESSAGE, nullptr, inbox_class, endpoint.c_str())) {
        DWORD pid = 0;
        GetWindowThreadProcessId(existing, &pid);
        if (pid) AllowSetForegroundWindow(pid);
        std::string payload = initial.config;
        payload.push_back('\0');
        payload += initial.directory;
        if (payload.size() > max_payload) throw std::runtime_error("ClearTTY window paths are too long");
        const ULONG_PTR options = (initial.shaped ? 1u : 0u) | (initial.directory_override ? 2u : 0u);
        const COPYDATASTRUCT request{launch_message + options,
            static_cast<DWORD>(payload.size()), payload.data()};
        DWORD_PTR accepted = 0;
        if (SendMessageTimeoutW(existing, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&request),
                SMTO_ABORTIFHUNG | SMTO_BLOCK, 3000, &accepted) && accepted) return true;
        if (IsWindow(existing)) throw std::runtime_error("The running ClearTTY could not open a window");
    }
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW descriptor{};
    descriptor.lpfnWndProc = inbox_proc;
    descriptor.hInstance = instance;
    descriptor.lpszClassName = inbox_class;
    if (!RegisterClassW(&descriptor) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        throw std::runtime_error("Could not register the ClearTTY launch window");
    window_ = CreateWindowExW(0, inbox_class, endpoint.c_str(), 0, 0, 0, 0, 0,
        HWND_MESSAGE, nullptr, instance, &pending_);
    if (!window_) throw std::runtime_error("Could not register for ClearTTY launches");
    return false;
}

std::deque<WindowLaunch> WindowLaunchInbox::take() {
    std::deque<WindowLaunch> requests;
    requests.swap(pending_);
    return requests;
}

}
#endif
