#include "tabs.hpp"
#include "terminal_view.hpp"

#include <cleartty/render_state.h>
#include <cleartty/shell_directory.h>
#include <gcanvas/context.hpp>
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <new>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace cleartty {

SettingsMenu SettingsMenu::at(TabBarRegion bar, int width, int height, double x) {
    const int menu_width = std::clamp(width, 0, 168);
    const int menu_height = std::clamp(height, 0, 34);
    const int above = bar.top - menu_height;
    const int below = bar.top + bar.height;
    const int top = below + menu_height <= height ? below : above;
    return {static_cast<int>(std::clamp(x, 0.0, static_cast<double>(std::max(0, width - menu_width)))),
        std::clamp(top, 0, std::max(0, height - menu_height)), menu_width, menu_height};
}

bool SettingsMenu::contains(double x, double y) const {
    return x >= left && x < left + width && y >= top && y < top + height;
}

void SettingsMenu::draw(gcanvas::Context& context, bool highlighted) const {
    if (width < 4 || height < 4) return;
    const float x = static_cast<float>(left), y = static_cast<float>(top);
    const float w = static_cast<float>(width), h = static_cast<float>(height);
    context.set_rect_mask(x, y, w, h);
    context.set_fill_color({92, 104, 121});
    context.fill_rect(x, y, w, h);
    context.set_fill_color(highlighted ? gcanvas::color(53, 69, 91) : gcanvas::color(34, 40, 49));
    context.fill_rect(x + 1, y + 1, w - 2, h - 2);
    context.use_default_font();
    context.set_font_size(14);
    context.set_fill_color({235, 240, 246});
    context.draw_text(x + 10, y + 8, "Settings...");
    context.remove_rect_mask();
}

namespace {

void check(cleartty_status status) {
    if (status != CLEARTTY_OK) throw std::logic_error(cleartty_status_string(status));
}

}

TabBarRegion tab_bar_region(int window_height, bool visible, bool bottom) {
    constexpr int tab_bar_height = 32;
    const int height = visible ? std::clamp(window_height - 1, 0, tab_bar_height) : 0;
    return {bottom ? window_height - height : 0, height};
}

void TabBarPointer::press(TabHit hit, double x, double y) {
    pressed_ = hover_ = hit;
    start_x_ = x;
    start_y_ = y;
    moved_ = false;
}

void TabBarPointer::move(TabHit hit, double x, double y) {
    constexpr double drag_threshold = 5;
    hover_ = hit;
    if (pressed()) moved_ |= std::abs(x - start_x_) + std::abs(y - start_y_) >= drag_threshold;
}

std::optional<size_t> TabBarPointer::moving() const {
    if (moved_ && pressed_.control == TabControl::Body) return pressed_.index;
    return std::nullopt;
}

TabBarRelease TabBarPointer::release(TabHit hit, double x, double y) {
    move(hit, x, y);
    TabBarRelease action{};
    if (pressed()) {
        if (const auto source = moving()) action = {hit, source};
        else if (!moved_ && pressed_ == hit) action.target = hit;
    }
    pressed_ = {};
    moved_ = false;
    return action;
}

void TabBarPointer::cancel() {
    pressed_ = hover_ = {};
    moved_ = false;
}

const char* Tabs::open_pane(Pane& pane, uint16_t cols, uint16_t rows, uint32_t cell_width, uint32_t cell_height) {
    auto launch = settings_.launch;
    cleartty_shell_directory snapshot;
    // The old selection still owns focus until the new PTY opens successfully.
    if (settings_.inherit_directory && count()) {
        if (const auto* directory = canvas_terminal_directory(at(selected()), &snapshot))
            launch.directory = directory;
    }
#ifdef _WIN32
    if (archive_) pane.history = History::open();
    if (pane.history) launch.history_sink = pane.history->sink();
#endif
    return canvas_terminal_open(&pane.terminal, &launch, cols, rows, cell_width, cell_height);
}

#ifdef _WIN32
History* Tabs::history(canvas_terminal* terminal) const {
    if (count()) {
        for (const auto& pane : tabs_[selected()].panes)
            if (pane && pane->terminal == terminal) return pane->history.get();
    }
    return nullptr;
}
#endif

bool Tabs::browsing(canvas_terminal* terminal) const {
#ifdef _WIN32
    const auto* archive = history(terminal);
    return archive && archive->active();
#else
    (void)terminal;
    return false;
#endif
}

const char* Tabs::scroll(canvas_terminal* terminal, int64_t distance) {
#ifdef _WIN32
    auto* archive = history(terminal);
    if (archive && (archive->active() || (distance > 0 && canvas_terminal_at_history_start(terminal)))) {
        archive->scroll(distance);
        return nullptr;
    }
#endif
    return canvas_terminal_scroll_view(terminal, distance);
}

int Tabs::Pane::prepare_resize(void* context) noexcept {
    auto& pane = *static_cast<Pane*>(context);
    pane.resize_error = canvas_terminal_prepare_resize(pane.terminal, pane.resize_cols, pane.resize_rows);
    if (atomic32_store(&pane.resize_ready, 1, SALTS_MEMORY_RELEASE) != SALTS_OK) std::abort();
    return 0;
}

void Tabs::Pane::join_resize() {
    int result;
    if (thrd_join(resize, &result) != thrd_success) std::abort();
    resize = nullptr;
}

Tabs::Pane::~Pane() {
    if (resize) join_resize();
    canvas_terminal_close(terminal);
}

bool Tabs::grid_ready(size_t index, uint32_t slot, uint16_t cols, uint16_t rows) const {
    const auto& owner = *tabs_[index].panes[slot];
    const auto* current = canvas_terminal_published(owner.terminal);
    return !owner.resize && current->cols == cols && current->rows == rows;
}

const char* Tabs::frame(size_t index, uint32_t slot, uint16_t cols, uint16_t rows, double now,
                        const cleartty_render_state** snapshot) {
    auto& owner = *tabs_[index].panes[slot];
    auto* terminal = owner.terminal;
    if (cols != owner.requested_cols || rows != owner.requested_rows) {
        owner.requested_cols = cols;
        owner.requested_rows = rows;
        owner.due = now + (settings_.config_path ? settings_.resize_wait_ms : 100) / 1000.0;
    }
    // Resize reflows scrollback under the TermIO lock. Never try to sync
    // the scene on the window thread while that worker owns it.
    const auto* current = canvas_terminal_published(terminal);
    *snapshot = current;
    if (owner.resize) {
        uint32_t ready = 0;
        if (atomic32_load(&owner.resize_ready, SALTS_MEMORY_ACQUIRE, &ready) != SALTS_OK) std::abort();
        if (!ready) return nullptr;
        owner.join_resize();
        if (owner.resize_error) return owner.resize_error;
        canvas_terminal_publish_resize(terminal);
        return nullptr;
    }
    if (current->cols == cols && current->rows == rows)
        return canvas_terminal_snapshot(terminal, snapshot);

    // Clip the previous frame to the live viewport until the drag settles.
    if (!current->has_snapshot) {
        if (const char* error = canvas_terminal_snapshot(terminal, snapshot)) return error;
    }
    if (now >= owner.due) {
        // The live viewport can keep changing while the worker owns this request.
        owner.resize_cols = cols;
        owner.resize_rows = rows;
        if (atomic32_init(&owner.resize_ready, 0) != SALTS_OK) std::abort();
        thrd_t worker{};
        const int rc = thrd_create(&worker, Pane::prepare_resize, &owner);
        if (rc != thrd_success)
            return cleartty_status_string(rc == thrd_nomem ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_DEPENDENCY_ERROR);
        owner.resize = worker;
    }
    return nullptr;
}

const char* Tabs::open(uint16_t cols, uint16_t rows, uint32_t cell_width, uint32_t cell_height) {
    cleartty_window_tabs candidate = order_;
    uint32_t id = 0;
    const auto status = cleartty_window_tabs_append(&candidate, settings_.tab_limit, &id);
    if (status == CLEARTTY_CAPACITY_EXCEEDED) return "Tab limit reached";
    check(status);
    Tab tab{id, id, {}, {}, {}};
    tab.panes[0] = std::make_unique<Pane>();
    if (const char* error = open_pane(*tab.panes[0], cols, rows, cell_width, cell_height)) return error;
    check(cleartty_tab_topology_init(&tab.layout, 0));
    try {
        tabs_.push_back(std::move(tab));
    } catch (const std::bad_alloc&) {
        return cleartty_status_string(CLEARTTY_OUT_OF_MEMORY);
    }
    order_ = candidate;
    return nullptr;
}

void Tabs::close(size_t index) {
    check(cleartty_window_tabs_remove(&order_, index));
    tabs_.erase(tabs_.begin() + static_cast<std::ptrdiff_t>(index));
}

cleartty_tab_projection Tabs::project(size_t index, uint16_t cols, uint16_t rows) const {
    const auto& layout = tabs_[index].layout;
    cleartty_tab_projection projection{};
    check(cleartty_tab_topology_project(&layout, cols, rows, false, &projection));
    // Keep the selected pane usable if the window is shrunk below the
    // layout's minimum. The tree and the other PTYs stay intact.
    if (projection.cols != cols || projection.rows != rows) {
        projection = {cols, rows, 1, 0, {{0, 0, cols, rows, static_cast<uint8_t>(layout.focused_pane)}}};
    }
    return projection;
}

const char* Tabs::split(bool vertical, uint16_t cols, uint16_t rows, uint32_t cell_width, uint32_t cell_height) {
    auto& tab = tabs_[selected()];
    const auto occupied = std::count_if(tab.panes.begin(), tab.panes.end(), [](const auto& pane) { return bool(pane); });
    if (static_cast<uint32_t>(occupied) >= settings_.pane_limit) return "Pane limit reached";
    const auto free = std::find(tab.panes.begin(), tab.panes.end(), nullptr);
    if (free == tab.panes.end()) return "Pane limit reached";
    auto candidate = tab.layout;
    const auto slot = static_cast<uint32_t>(free - tab.panes.begin());
    check(cleartty_tab_topology_split(&candidate, slot, vertical));
    cleartty_tab_projection projection{};
    check(cleartty_tab_topology_project(&candidate, cols, rows, false, &projection));
    if (projection.cols != cols || projection.rows != rows) return "Window is too small to split";
    const auto& target = projection.panes[projection.focused];
    auto owner = std::make_unique<Pane>();
    if (const char* error = open_pane(*owner,
            static_cast<uint16_t>(target.cols), static_cast<uint16_t>(target.rows), cell_width, cell_height)) return error;
    *free = std::move(owner);
    tab.layout = candidate;
    return nullptr;
}

void Tabs::close_pane(size_t index, uint32_t slot) {
    auto& tab = tabs_[index];
    const auto status = cleartty_tab_topology_remove(&tab.layout, slot);
    if (status == CLEARTTY_INVALID_STATE) close(index);
    else {
        check(status);
        tab.panes[slot].reset();
    }
}

void Tabs::focus_pane(uint32_t slot) {
    check(cleartty_tab_topology_focus(&tabs_[selected()].layout, slot));
}

void Tabs::cycle_pane(bool backwards) {
    uint32_t slot = 0;
    check(cleartty_tab_topology_neighbor(&tabs_[selected()].layout, backwards, &slot));
    focus_pane(slot);
}

void Tabs::direct_pane(uint16_t cols, uint16_t rows, bool vertical, bool positive) {
    uint32_t slot = 0;
    check(cleartty_tab_topology_direction(&tabs_[selected()].layout, cols, rows, vertical, positive, &slot));
    focus_pane(slot);
}

void Tabs::resize_pane(uint16_t cols, uint16_t rows, bool vertical, bool positive) {
    auto& layout = tabs_[selected()].layout;
    const auto projection = project(selected(), cols, rows);
    if (projection.count == 1) return;
    bool changed = false;
    const auto status = cleartty_tab_topology_resize(&layout, cols, rows, vertical, positive, &changed);
    if (status != CLEARTTY_INVALID_STATE) check(status); // A pane may have no divider on this axis.
}

std::optional<cleartty_split_divider> Dividers::hit(double col, double row) const {
    for (uint32_t i = 0; i < count; ++i) {
        const auto& divider = items[i];
        const double along = divider.vertical ? col : row;
        const double across = divider.vertical ? row : col;
        const double start = divider.vertical ? divider.bounds.row : divider.bounds.col;
        const double extent = divider.vertical ? divider.bounds.rows : divider.bounds.cols;
        if (along >= divider.position && along < divider.position + 1 && across >= start && across < start + extent)
            return divider;
    }
    return std::nullopt;
}

int32_t DividerDrag::position(double col, double row, uint16_t cols, uint16_t rows) const {
    const double across = divider.vertical ? col : row;
    const double extent = divider.vertical ? cols : rows;
    if (!std::isfinite(across)) return static_cast<int32_t>(divider.position);
    return static_cast<int32_t>(std::round(std::clamp(across - grab_offset, 0.0, extent)));
}

Dividers Tabs::dividers(uint16_t cols, uint16_t rows) const {
    Dividers result;
    const auto& layout = tabs_[selected()].layout;
    if (layout.zoomed) return result;
    const auto status = cleartty_split_dividers(&layout.split, cols, rows, result.items.data(), &result.count);
    if (status != CLEARTTY_CAPACITY_EXCEEDED) check(status); // A shrunken window presents only the focused pane.
    return result;
}

void Tabs::move_divider(uint16_t cols, uint16_t rows, uint8_t node, int32_t position) {
    bool changed = false;
    auto& layout = tabs_[selected()].layout;
    check(cleartty_split_resize(&layout.split, cols, rows, node, position, &changed));
}

void Tabs::equalize_panes() {
    auto& layout = tabs_[selected()].layout;
    if (!layout.zoomed) check(cleartty_tab_topology_equalize(&layout));
}

void Tabs::zoom_pane() {
    const auto status = cleartty_tab_topology_toggle_zoom(&tabs_[selected()].layout);
    if (status != CLEARTTY_INVALID_STATE) check(status); // A sole pane already fills the tab.
}

void Tabs::select(size_t index) {
    check(cleartty_window_tabs_select(&order_, index));
}

void Tabs::cycle(bool backwards) {
    size_t index = 0;
    check(cleartty_window_tabs_neighbor(&order_, backwards, &index));
    select(index);
}

void Tabs::reorder(size_t from, size_t to) {
    check(cleartty_window_tabs_reorder(&order_, from, to));
    const auto source = tabs_.begin() + static_cast<std::ptrdiff_t>(from);
    const auto target = tabs_.begin() + static_cast<std::ptrdiff_t>(to);
    if (from < to) std::rotate(source, source + 1, target + 1);
    else if (from > to) std::rotate(target, source, source + 1);
}

const char* Tabs::transfer(size_t from, Tabs& destination, size_t before) {
    static_assert(std::is_nothrow_move_constructible_v<Tab> && std::is_nothrow_move_assignable_v<Tab>);
    if (from >= count() || before > destination.count()) return "Invalid tab drop position";
    if (this == &destination) {
        reorder(from, before - (before > from ? 1 : 0));
        return nullptr;
    }
    auto target_order = destination.order_;
    auto source_order = order_;
    uint32_t id = 0;
    const auto status = cleartty_window_tabs_append(&target_order, destination.settings_.tab_limit, &id);
    if (status == CLEARTTY_CAPACITY_EXCEEDED) return "Destination tab limit reached";
    check(status);
    check(cleartty_window_tabs_reorder(&target_order, target_order.selected, before));
    check(cleartty_window_tabs_remove(&source_order, from));
    try {
        destination.tabs_.reserve(target_order.count);
    } catch (const std::bad_alloc&) {
        return cleartty_status_string(CLEARTTY_OUT_OF_MEMORY);
    }
    const auto source = tabs_.begin() + static_cast<std::ptrdiff_t>(from);
    const auto target = destination.tabs_.begin() + static_cast<std::ptrdiff_t>(before);
    source->id = id;
    destination.tabs_.insert(target, std::move(*source));
    tabs_.erase(source);
    order_ = source_order;
    destination.order_ = target_order;
    return nullptr;
}

std::optional<PaneEdge> pane_drop_edge(double x, double y) {
    if (!(x >= 0 && x < 1 && y >= 0 && y < 1)) return std::nullopt;
    const auto dx = std::min(x, 1 - x), dy = std::min(y, 1 - y);
    if (std::min(dx, dy) > 0.25) return std::nullopt;
    if (dx <= dy) return x < 0.5 ? PaneEdge::Left : PaneEdge::Right;
    return y < 0.5 ? PaneEdge::Top : PaneEdge::Bottom;
}

std::optional<size_t> Tabs::join_target(size_t from, const Tabs& destination) const {
    if (from >= count() || !destination.count()) return std::nullopt;
    if (this != &destination || from != selected()) return destination.selected();
    // Dragging the active tab exposes the neighbor underneath it.
    if (count() == 1) return std::nullopt;
    return from ? from - 1 : 1;
}

const char* Tabs::plan_join(size_t from, const Tabs& destination, PaneDrop drop, uint16_t cols, uint16_t rows,
                            JoinPlan& plan) const {
    if (from >= count() || drop.tab >= destination.count() || (this == &destination && from == drop.tab) ||
        drop.pane >= CLEARTTY_SPLIT_MAX_PANES || !cols || !rows) return "Invalid pane destination";
    const auto& source = tabs_[from];
    const auto& target = destination.tabs_[drop.tab];
    if (!target.panes[drop.pane]) return "Invalid pane destination";

    // Reassign only the incoming slots. The target's other panes and dividers
    // keep their identities, including any gaps left by previously closed panes.
    uint32_t occupied = 0;
    for (const auto& owner : target.panes) if (owner) ++occupied;
    uint32_t next = 0, incoming = 0;
    for (size_t i = 0; i < source.panes.size(); ++i) {
        if (!source.panes[i]) continue;
        while (next < target.panes.size() && target.panes[next]) ++next;
        if (next == target.panes.size() || occupied >= destination.settings_.pane_limit) return "Pane limit reached";
        plan.slots[i] = static_cast<uint8_t>(next);
        incoming |= uint32_t{1} << next;
        ++next;
        ++occupied;
    }

    // Insert a half split at the chosen leaf, keeping the incoming subtree
    // intact (possibly nested, resized or zoomed) and unzoom the joined tab.
    auto split = target.layout.split;
    auto& nodes = split.nodes;
    const auto& added = source.layout.split.nodes;
    std::array<uint8_t, CLEARTTY_SPLIT_MAX_NODES> free_nodes{}, mapped{};
    size_t available = 0;
    cleartty_split_node* leaf = nullptr;
    for (size_t i = 0; i < free_nodes.size(); ++i) {
        if (!nodes[i].used) free_nodes[available++] = static_cast<uint8_t>(i);
        else if (!nodes[i].branch && nodes[i].pane == drop.pane) leaf = &nodes[i];
    }
    if (!leaf || !available) return "Invalid pane destination";
    const auto original = free_nodes[--available];
    nodes[original] = *leaf;
    for (size_t i = 0; i < mapped.size(); ++i) {
        if (!added[i].used) continue;
        if (!available) return "Pane limit reached";
        mapped[i] = free_nodes[--available];
    }
    for (size_t i = 0; i < mapped.size(); ++i) {
        if (!added[i].used) continue;
        auto& node = nodes[mapped[i]];
        node = added[i];
        if (node.branch) {
            node.first = mapped[node.first];
            node.second = mapped[node.second];
        } else node.pane = plan.slots[node.pane];
    }
    const bool vertical = drop.edge == PaneEdge::Left || drop.edge == PaneEdge::Right;
    const bool before = drop.edge == PaneEdge::Left || drop.edge == PaneEdge::Top;
    *leaf = {before ? mapped[0] : original, before ? original : mapped[0], 0, true, vertical, true, CLEARTTY_SPLIT_RATIO_HALF};
    check(cleartty_tab_topology_restore(&split, plan.slots[source.layout.focused_pane], false, &plan.layout));
    cleartty_tab_projection projection{};
    check(cleartty_tab_topology_project(&plan.layout, cols, rows, false, &projection));
    if (projection.cols != cols || projection.rows != rows) return "Window is too small to join these panes";

    // Use the actual projected grid for the preview, including clamping at
    // subtree minima and the one-cell separators between panes.
    uint32_t left = cols, top = rows, right = 0, bottom = 0;
    for (uint32_t i = 0; i < projection.count; ++i) {
        const auto& pane = projection.panes[i];
        if (!(incoming & (uint32_t{1} << pane.pane))) continue;
        left = std::min(left, pane.col);
        top = std::min(top, pane.row);
        right = std::max(right, pane.col + pane.cols);
        bottom = std::max(bottom, pane.row + pane.rows);
    }
    plan.bounds = {left, top, right - left, bottom - top, static_cast<uint8_t>(plan.layout.focused_pane)};
    return nullptr;
}

const char* Tabs::preview_join(size_t from, const Tabs& destination, PaneDrop drop, uint16_t cols, uint16_t rows,
                               cleartty_pane_rect& bounds) const {
    JoinPlan plan;
    if (const char* error = plan_join(from, destination, drop, cols, rows, plan)) return error;
    bounds = plan.bounds;
    return nullptr;
}

const char* Tabs::join(size_t from, Tabs& destination, PaneDrop drop, uint16_t cols, uint16_t rows) {
    JoinPlan plan;
    if (const char* error = plan_join(from, destination, drop, cols, rows, plan)) return error;
    auto target_order = destination.order_;
    check(cleartty_window_tabs_select(&target_order, drop.tab));
    auto source_order = this == &destination ? target_order : order_;
    check(cleartty_window_tabs_remove(&source_order, from));

    // Everything that can fail is complete. Move the original owners, including
    // their PTYs, scrollback, history sinks and any pending resize workers.
    auto& source = tabs_[from];
    auto& target = destination.tabs_[drop.tab];
    for (size_t i = 0; i < source.panes.size(); ++i)
        if (source.panes[i]) target.panes[plan.slots[i]] = std::move(source.panes[i]);
    target.layout = plan.layout;
    tabs_.erase(tabs_.begin() + static_cast<std::ptrdiff_t>(from));
    order_ = source_order;
    if (this != &destination) destination.order_ = target_order;
    return nullptr;
}

std::string Tabs::title() const {
    return "ClearTTY - " + label(selected()) + " (" +
        std::to_string(selected() + 1) + "/" + std::to_string(count()) + ")";
}

std::string Tabs::label(size_t index) const {
    const auto& tab = tabs_[index];
    if (tab.name) return std::string(tab.name.get(), tstr_len(tab.name.get()));
    return "Terminal " + std::to_string(tab.label_id);
}

const char* Tabs::rename(size_t index, vstr name) {
    if (const char* error = tab_name_error(name)) return error;
    name = vstr_trim(name, " ");
    TabName candidate(name.len ? tstr_from_v(name) : nullptr);
    if (name.len && !candidate) return cleartty_status_string(CLEARTTY_OUT_OF_MEMORY);
    tabs_[index].name = std::move(candidate);
    return nullptr;
}

Tabs::Bar Tabs::bar(int width) const {
    constexpr int preferred_tab_width = 112;
    constexpr int preferred_add_width = 34;
    const int add_width = std::min(preferred_add_width, width / 3);
    const int available = width - add_width;
    const size_t slots = static_cast<size_t>(std::max(1, available / preferred_tab_width));
    const size_t visible = std::min(slots, count());
    const size_t first = visible && selected() >= visible ? selected() + 1 - visible : 0;
    const int tab_width = std::min(preferred_tab_width, available);
    return {first, visible, static_cast<float>(tab_width), tab_width >= 44 ? 24.0f : 0.0f,
        static_cast<float>(available)};
}

TabHit Tabs::hit_test(double x, int width) const {
    const auto layout = bar(width);
    if (x >= layout.add_x && x < width && static_cast<float>(width) - layout.add_x >= 22 &&
        count() < settings_.tab_limit) return {TabControl::Add, 0};
    if (!(x >= 0 && x < static_cast<double>(layout.visible) * layout.tab_width)) return {};
    const size_t slot = static_cast<size_t>(x / layout.tab_width);
    const double right = static_cast<double>(slot + 1) * layout.tab_width;
    return {x >= right - layout.close_width ? TabControl::Close : TabControl::Body, layout.first + slot};
}

size_t Tabs::insertion_at(double x, int width) const {
    const auto layout = bar(width);
    if (!layout.visible || layout.tab_width <= 0) return 0;
    const double slot = std::clamp(x / static_cast<double>(layout.tab_width) + 0.5, 0.0,
        static_cast<double>(layout.visible));
    return layout.first + static_cast<size_t>(slot);
}

void Tabs::draw_bar(gcanvas::Context& context, int width, int top, int height,
                    TabHit hover, std::optional<size_t> drop, TerminalView* view, std::optional<size_t> preview_tab) const {
    const auto layout = bar(width);
    const float bar_height = static_cast<float>(height);
    const float bar_top = static_cast<float>(top);
    const float text_top = bar_top + (bar_height - 14) / 2;
    context.set_fill_color({27, 30, 35});
    context.fill_rect(0, bar_top, static_cast<float>(width), bar_height);
    if (height < 22) return;

    context.use_default_font();
    context.set_font_size(14);
    static const std::string close_icon = "\xc3\x97";
    const float close_icon_offset = (layout.close_width - context.measure_text(close_icon).get_x()) / 2;
    for (size_t i = 0; i < layout.visible; ++i) {
        const size_t index = layout.first + i;
        const float left = static_cast<float>(i) * layout.tab_width;
        const float right = left + layout.tab_width;
        const bool active = index == preview_tab.value_or(selected());
        if (active) {
            context.set_fill_color({48, 54, 63});
            context.fill_rect(left, bar_top, layout.tab_width, bar_height);
            context.set_fill_color({119, 182, 255});
            context.fill_rect(left, top ? bar_top : bar_top + bar_height - 2, layout.tab_width, 2);
        }
        const auto ink = active ? gcanvas::color(244, 247, 251) : gcanvas::color(181, 190, 202);
        // The close icon already has padding inside its hit box. Use the full
        // space up to that box for numbered labels without moving any targets.
        const bool custom = bool(tabs_[index].name);
        const float inset = custom ? 8.f : 7.f;
        const float name_width = layout.tab_width - layout.close_width - (custom ? 12.f : inset);
        if (name_width > 0) {
            auto caption = label(index);
            context.set_rect_mask(left + inset, bar_top, name_width, bar_height);
            if (view && custom) view->draw_caption(left + inset, text_top, caption, ink);
            else {
                int size = 14;
                if (!custom) {
                    float measured = context.measure_text(caption).get_x();
                    while (measured > name_width && size > 12) {
                        context.set_font_size(--size);
                        measured = context.measure_text(caption).get_x();
                    }
                    if (measured > name_width) {
                        const auto id = std::to_string(tabs_[index].label_id);
                        caption = "Term " + id;
                        if (context.measure_text(caption).get_x() > name_width) caption = id;
                    }
                }
                context.set_fill_color(ink);
                context.draw_text(left + inset, bar_top + (bar_height - size) / 2, caption);
                if (size != 14) context.set_font_size(14);
            }
            context.remove_rect_mask();
        }
        if (layout.close_width) {
            const float close_x = right - layout.close_width;
            const bool over_close = !drop && hover == TabHit{TabControl::Close, index};
            if (over_close) {
                context.set_fill_color({112, 50, 58});
                context.fill_rounded_rect(close_x + 2, bar_top + 4, layout.close_width - 4, bar_height - 8, 3);
            }
            context.set_fill_color(over_close ? gcanvas::color(255, 237, 240) : ink);
            context.draw_text(close_x + close_icon_offset, text_top, close_icon);
        }
    }
    if (drop && *drop >= layout.first && *drop - layout.first <= layout.visible) {
        const float x = static_cast<float>(*drop - layout.first) * layout.tab_width;
        context.set_fill_color({119, 182, 255});
        context.fill_rect(std::max(0.0f, x - 1), bar_top + 3, 2, bar_height - 6);
    }
    if (static_cast<float>(width) - layout.add_x >= 22) {
        if (!drop && hover.control == TabControl::Add) {
            context.set_fill_color({48, 54, 63});
            context.fill_rect(layout.add_x, bar_top, static_cast<float>(width) - layout.add_x, bar_height);
        }
        context.set_fill_color(count() < settings_.tab_limit ? gcanvas::color(235, 240, 246) : gcanvas::color(109, 118, 130));
        context.draw_text(layout.add_x + 9, text_top, "+");
    }
}

}
