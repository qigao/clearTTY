#ifndef CLEARTTY_WINDOW_LAUNCH_WIN32_HPP
#define CLEARTTY_WINDOW_LAUNCH_WIN32_HPP

#ifdef _WIN32
#include <deque>
#include <filesystem>
#include <string>

namespace cleartty {

struct WindowLaunch {
    std::string config;
    std::string directory;
    bool shaped = false;
    bool directory_override = false;
};

// One message window per installed executable file on the current Windows
// desktop. The owner drains requests between event dispatch and painting.
class WindowLaunchInbox {
public:
    WindowLaunchInbox() = default;
    ~WindowLaunchInbox();
    WindowLaunchInbox(const WindowLaunchInbox&) = delete;
    WindowLaunchInbox& operator=(const WindowLaunchInbox&) = delete;

    bool forward_or_listen(const std::filesystem::path& executable, const WindowLaunch& initial);
    std::deque<WindowLaunch> take();

private:
    void* window_ = nullptr;
    std::deque<WindowLaunch> pending_;
};

}
#endif
#endif
