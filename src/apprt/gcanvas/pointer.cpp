#include "pointer.hpp"

#include <algorithm>
#include <cmath>

namespace cleartty {

MouseCell mouse_cell(double x, double y, const TerminalViewport& viewport,
    int cell_width, int cell_height, uint32_t cols, uint32_t rows) {
    if (cols == 0u || rows == 0u || cell_width <= 0 || cell_height <= 0) return MouseCell{};
    const auto column = std::floor((x - viewport.left) / cell_width);
    const auto row = std::floor((y - viewport.top) / cell_height);
    return {static_cast<uint32_t>(std::clamp(row, 0.0, static_cast<double>(rows - 1u))),
        static_cast<uint32_t>(std::clamp(column, 0.0, static_cast<double>(cols - 1u)))};
}

uint32_t mouse_button(gcanvas::mouse_button button) {
    switch (button) {
    case gcanvas::MOUSE_BUTTON_LEFT: return 0u;
    case gcanvas::MOUSE_BUTTON_MIDDL: return 1u;
    case gcanvas::MOUSE_BUTTON_RIGHT: return 2u;
    default: return 3u;
    }
}

uint32_t mouse_mods(int mods) {
    uint32_t translated = 0u;
    if ((mods & gcanvas::MOUSE_MOD_SHIFT) != 0) translated |= CLEARTTY_MOD_SHIFT;
    if ((mods & gcanvas::MOUSE_MOD_CONTROL) != 0) translated |= CLEARTTY_MOD_CONTROL;
    if ((mods & gcanvas::MOUSE_MOD_ALT) != 0) translated |= CLEARTTY_MOD_ALT;
    return translated;
}

int WheelNotches::take(double offset) {
    remainder_ += offset;
    /* Binary rounding of fractional deltas must not swallow a completed notch. */
    const auto notches = std::trunc(remainder_ + (remainder_ < 0.0 ? -1e-9 : 1e-9));
    /* Keep the pending fraction so fractional trackpad deltas still add up. */
    remainder_ -= notches * wheel_notch;
    if (std::abs(remainder_) < 1e-9) remainder_ = 0.0;
    return static_cast<int>(notches);
}

void MouseGesture::press(canvas_terminal* terminal, TerminalViewport viewport,
    uint32_t cols, uint32_t rows, uint32_t button, MouseCell cell) {
    terminal_ = terminal;
    viewport_ = viewport;
    cols_ = cols == 0u ? 1u : cols;
    rows_ = rows == 0u ? 1u : rows;
    button_ = button > 3u ? 3u : button;
    cell_ = cell;
}

bool MouseGesture::track(double x, double y, int cell_width, int cell_height) {
    if (terminal_ == nullptr) return false;
    const auto cell = mouse_cell(x, y, viewport_, cell_width, cell_height, cols_, rows_);
    if (cell == cell_) return false;
    cell_ = cell;
    return true;
}

int64_t scroll_rows(cleartty_action action) {
    switch (action) {
    case CLEARTTY_ACTION_SCROLL_LINE_UP: return 1;
    case CLEARTTY_ACTION_SCROLL_LINE_DOWN: return -1;
    default: return 0;
    }
}

}
