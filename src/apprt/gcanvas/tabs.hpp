#ifndef CLEARTTY_GCANVAS_TABS_HPP
#define CLEARTTY_GCANVAS_TABS_HPP

#include "startup.h"
#include "tab_name.hpp"
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <vector>

extern "C" {
#include <cleartty/tab_topology.h>
#include <cleartty/window_tabs.h>
}

namespace gcanvas { class Context; }

namespace cleartty {

enum class TabControl { None, Body, Close, Add };

struct TabHit {
    TabControl control = TabControl::None;
    size_t index = 0;

    bool is_tab() const { return control == TabControl::Body || control == TabControl::Close; }
    bool operator==(const TabHit& other) const { return control == other.control && index == other.index; }
};

struct TabBarRegion {
    int top, height;

    bool contains(double y) const { return height >= 22 && y >= top && y < top + height; }
};

TabBarRegion tab_bar_region(int window_height, bool visible, bool bottom);

struct SettingsMenu {
    int left, top, width, height;
    static SettingsMenu at(TabBarRegion bar, int width, int height, double x);
    bool contains(double x, double y) const;
    void draw(gcanvas::Context& context, bool highlighted) const;
};

struct TabBarRelease {
    TabHit target;
    std::optional<size_t> source;
};

struct Dividers {
    std::array<cleartty_split_divider, CLEARTTY_SPLIT_MAX_PANES - 1> items{};
    uint32_t count = 0;

    std::optional<cleartty_split_divider> hit(double col, double row) const;
};

struct DividerDrag {
    cleartty_split_divider divider;
    double grab_offset;

    int32_t position(double col, double row, uint16_t cols, uint16_t rows) const;
};

// A gesture borrows only the current tab indices. Cancel it before any tab
// mutation or resize that would change the meaning of a recorded hit.
class TabBarPointer {
public:
    void press(TabHit hit, double x, double y);
    void move(TabHit hit, double x, double y);
    TabBarRelease release(TabHit hit, double x, double y);
    void cancel();
    bool pressed() const { return pressed_.control != TabControl::None; }
    TabHit hover() const { return hover_; }
    std::optional<size_t> moving() const;

private:
    TabHit pressed_, hover_;
    double start_x_ = 0, start_y_ = 0;
    bool moved_ = false;
};

// The window thread owns all tabs and synchronously retires their native I/O.
class Tabs {
public:
    explicit Tabs(const canvas_settings& settings) : settings_(settings) {}

    const char* open(uint16_t cols, uint16_t rows, uint32_t cell_width, uint32_t cell_height);
    void close(size_t index);
    void select(size_t index);
    void cycle(bool backwards);
    void reorder(size_t from, size_t to);
    const char* transfer(size_t from, Tabs& destination, size_t before);
    canvas_terminal* at(size_t index) const { return pane(index, focused(index)); }
    canvas_terminal* pane(size_t index, uint32_t slot) const { return tabs_[index].panes[slot].get(); }
    uint32_t focused(size_t index) const { return tabs_[index].layout.focused_pane; }
    cleartty_tab_projection project(size_t index, uint16_t cols, uint16_t rows) const;
    const char* split(bool vertical, uint16_t cols, uint16_t rows, uint32_t cell_width, uint32_t cell_height);
    void close_pane(size_t index, uint32_t slot);
    void focus_pane(uint32_t slot);
    void cycle_pane(bool backwards);
    void direct_pane(uint16_t cols, uint16_t rows, bool vertical, bool positive);
    void resize_pane(uint16_t cols, uint16_t rows, bool vertical, bool positive);
    Dividers dividers(uint16_t cols, uint16_t rows) const;
    void move_divider(uint16_t cols, uint16_t rows, uint8_t node, int32_t position);
    void equalize_panes();
    void zoom_pane();
    size_t count() const { return order_.count; }
    size_t selected() const { return order_.selected; }
    uint32_t id(size_t index) const { return tabs_[index].id; }
    std::string label(size_t index) const;
    const char* rename(size_t index, vstr name);
    std::string title() const;
    void draw_bar(gcanvas::Context& context, int width, int top, int height,
        TabHit hover, std::optional<size_t> drop, TerminalView* view = nullptr) const;
    TabHit hit_test(double x, int width) const;
    size_t insertion_at(double x, int width) const;

private:
    struct CloseTerminal {
        void operator()(canvas_terminal* terminal) const { canvas_terminal_close(terminal); }
    };
    struct Tab {
        uint32_t id;
        uint32_t label_id;
        cleartty_tab_topology layout{};
        std::array<std::unique_ptr<canvas_terminal, CloseTerminal>, CLEARTTY_SPLIT_MAX_PANES> panes;
        TabName name;
    };
    struct Bar {
        size_t first, visible;
        float tab_width, close_width, add_x;
    };
    Bar bar(int width) const;

    const canvas_settings& settings_;
    cleartty_window_tabs order_{0, 0, 1};
    std::vector<Tab> tabs_;
};

}

#endif
