#ifndef CLEARTTY_GCANVAS_POINTER_HPP
#define CLEARTTY_GCANVAS_POINTER_HPP

#include "terminal.h"
#include "terminal_view.hpp"
#include <cleartty/actions.h>
#include <gcanvas/event.hpp>
#include <cstdint>

namespace cleartty {

// One logical wheel notch. gCanvas forwards native scroll deltas, which are
// whole notches for wheel mice and fractional values for trackpads.
inline constexpr double wheel_notch = 1.0;
// Primary-screen rows per wheel notch while the application has no mouse
// tracking; matches the Win32 default of three lines per detent.
inline constexpr int64_t wheel_rows_per_notch = 3;

// A zero-based viewport cell of the pane under the pointer.
struct MouseCell {
    uint32_t row = 0;
    uint32_t col = 0;

    bool operator==(const MouseCell& other) const { return row == other.row && col == other.col; }
    bool operator!=(const MouseCell& other) const { return !(*this == other); }
};

// Maps logical window coordinates to a pane cell. Points outside the viewport
// clamp to the nearest edge cell so a captured drag keeps reporting at the
// boundary instead of leaving the pane.
MouseCell mouse_cell(double x, double y, const TerminalViewport& viewport,
    int cell_width, int cell_height, uint32_t cols, uint32_t rows);

// xterm button index: 0 left, 1 middle, 2 right, 3 none (motion without a
// held button). Non-primary buttons stay local to the window.
uint32_t mouse_button(gcanvas::mouse_button button);

// Only Shift, Alt and Control reach xterm reports, matching cleartty_input_mouse;
// Super and lock bits describe the local keyboard instead.
uint32_t mouse_mods(int mods);

// Accumulates fractional scroll deltas into whole notches. Positive offsets are
// older content, so a wheel-up gesture returns a positive count.
class WheelNotches {
public:
    int take(double offset);
    void reset() { remainder_ = 0.0; }

private:
    double remainder_ = 0.0;
};

// Retained-history rows for the configurable line-scroll actions; zero for every
// action the pointer and keyboard layers do not scroll with.
int64_t scroll_rows(cleartty_action action);

// A press..release gesture that the application owns. The window thread owns
// the gesture; it borrows the terminal only as an identity and never outlives
// the pane's canvas_terminal.
class MouseGesture {
public:
    void press(canvas_terminal* terminal, TerminalViewport viewport, uint32_t cols,
        uint32_t rows, uint32_t button, MouseCell cell);
    // Clamps a window point into the pressed pane. True when the pointer entered
    // a different cell, which is the only motion xterm tracking reports.
    bool track(double x, double y, int cell_width, int cell_height);
    void cancel() { terminal_ = nullptr; }
    bool active() const { return terminal_ != nullptr; }
    canvas_terminal* terminal() const { return terminal_; }
    uint32_t button() const { return button_; }
    MouseCell cell() const { return cell_; }

private:
    canvas_terminal* terminal_ = nullptr;
    TerminalViewport viewport_{};
    uint32_t cols_ = 1u, rows_ = 1u, button_ = 3u;
    MouseCell cell_{};
};

}

#endif
