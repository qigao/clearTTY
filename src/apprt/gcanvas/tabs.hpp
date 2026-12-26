#ifndef CLEARTTY_GCANVAS_TABS_HPP
#define CLEARTTY_GCANVAS_TABS_HPP

#include "startup.h"
#include "history_win32.hpp"
#include "tab_name.hpp"
#include <array>
#include <threads/threads.h>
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

enum class PaneEdge { Left, Right, Top, Bottom };
struct PaneDrop {
    size_t tab;
    uint32_t pane;
    PaneEdge edge;
};

// Owned by the destination window and invalidated on pane removal or resize.
// A new tab can occupy the same index and pane slot after a shell exits.
struct PaneDropPreview {
    PaneDrop drop;
    uint32_t tab_id;

    bool matches(PaneDrop target, uint32_t id) const {
        return id == tab_id && drop.tab == target.tab && drop.pane == target.pane && drop.edge == target.edge;
    }
};

// Fractional coordinates within one pane. Leave its center free for detaching.
std::optional<PaneEdge> pane_drop_edge(double x, double y);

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
    explicit Tabs(const canvas_settings& settings, bool archive = false) : settings_(settings), archive_(archive) {}

#ifdef _WIN32
    History* history(canvas_terminal* terminal) const;
    History* history(size_t index, uint32_t slot) const { return tabs_[index].panes[slot]->history.get(); }
#endif
    bool browsing(canvas_terminal* terminal) const;
    const char* scroll(canvas_terminal* terminal, int64_t distance);

    const char* open(uint16_t cols, uint16_t rows, uint32_t cell_width, uint32_t cell_height);
    void close(size_t index);
    void select(size_t index);
    void cycle(bool backwards);
    void reorder(size_t from, size_t to);
    const char* transfer(size_t from, Tabs& destination, size_t before);
    std::optional<size_t> join_target(size_t from, const Tabs& destination) const;
    const char* preview_join(size_t from, const Tabs& destination, PaneDrop drop, uint16_t cols, uint16_t rows,
                             cleartty_pane_rect& bounds) const;
    const char* join(size_t from, Tabs& destination, PaneDrop drop, uint16_t cols, uint16_t rows);
    canvas_terminal* at(size_t index) const { return pane(index, focused(index)); }
    canvas_terminal* pane(size_t index, uint32_t slot) const {
        const auto& owner = tabs_[index].panes[slot];
        return owner ? owner->terminal : nullptr;
    }
    const char* frame(size_t index, uint32_t slot, uint16_t cols, uint16_t rows, double now,
                      const cleartty_render_state** snapshot);
    bool grid_ready(size_t index, uint32_t slot, uint16_t cols, uint16_t rows) const;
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
        TabHit hover, std::optional<size_t> drop, TerminalView* view = nullptr,
        std::optional<size_t> preview_tab = {}) const;
    TabHit hit_test(double x, int width) const;
    size_t insertion_at(double x, int width) const;

private:
    // Keep the terminal and its in-flight resize together across tab moves.
    struct Pane {
        canvas_terminal* terminal = nullptr;
        thrd_t resize = nullptr;
        atomic32 resize_ready{};
        const char* resize_error = nullptr;
        uint16_t resize_cols = 0, resize_rows = 0;
        static int prepare_resize(void* context) noexcept;
        void join_resize();
        uint16_t requested_cols = 0, requested_rows = 0;
        double due = 0;
#ifdef _WIN32
        std::unique_ptr<History> history;
#endif
        ~Pane();
    };
    const char* open_pane(Pane& pane, uint16_t cols, uint16_t rows, uint32_t cell_width, uint32_t cell_height);
    struct Tab {
        uint32_t id;
        uint32_t label_id;
        cleartty_tab_topology layout{};
        std::array<std::unique_ptr<Pane>, CLEARTTY_SPLIT_MAX_PANES> panes;
        TabName name;
    };
    struct JoinPlan {
        cleartty_tab_topology layout{};
        std::array<uint8_t, CLEARTTY_SPLIT_MAX_PANES> slots{};
        cleartty_pane_rect bounds{};
    };
    const char* plan_join(size_t from, const Tabs& destination, PaneDrop drop, uint16_t cols, uint16_t rows,
                          JoinPlan& plan) const;
    struct Bar {
        size_t first, visible;
        float tab_width, close_width, add_x;
    };
    Bar bar(int width) const;

    const canvas_settings& settings_;
    bool archive_;
    cleartty_window_tabs order_{0, 0, 1};
    std::vector<Tab> tabs_;
};

}

#endif
