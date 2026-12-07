#ifndef CLEARTTY_GCANVAS_CLIPBOARD_HPP
#define CLEARTTY_GCANVAS_CLIPBOARD_HPP

#include <cstddef>
#include <string>

namespace gcanvas { class Window; }

namespace cleartty {

// Use the window owner's clipboard connection. Returned text is owned.
std::string read_clipboard(gcanvas::Window& window, std::size_t maximum);
void write_clipboard(gcanvas::Window& window, const std::string& text, std::size_t maximum);

}

#endif
