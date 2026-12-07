#include "clipboard.hpp"

#include <gcanvas/window.hpp>
#include <stdexcept>

#if defined(__linux__)
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#endif

namespace cleartty {

std::string read_clipboard(gcanvas::Window& window, std::size_t maximum) {
#if defined(__linux__)
    (void)window;
    // gCanvas 0.0.9's Linux window initializes the same GLFW instance.
    glfwGetError(nullptr);
    const char* text = glfwGetClipboardString(nullptr);
    const int status = glfwGetError(nullptr);
    if (status == GLFW_FORMAT_UNAVAILABLE) return {};
    if (status != GLFW_NO_ERROR || !text) throw std::runtime_error("Could not read the clipboard");
    std::size_t length = 0;
    while (length < maximum && text[length]) ++length;
    if (text[length]) throw std::length_error("Clipboard text exceeds limit");
    return std::string(text, length);
#else
    return window.read_clipboard_text(maximum);
#endif
}

void write_clipboard(gcanvas::Window& window, const std::string& text, std::size_t maximum) {
#if defined(__linux__)
    (void)window;
    if (text.size() > maximum) throw std::length_error("Clipboard text exceeds limit");
    glfwGetError(nullptr);
    glfwSetClipboardString(nullptr, text.c_str());
    if (glfwGetError(nullptr) != GLFW_NO_ERROR) throw std::runtime_error("Could not write the clipboard");
#else
    window.write_clipboard_text(text, maximum);
#endif
}

}
