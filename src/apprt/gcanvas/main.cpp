#include "startup.h"
#include "tabs.hpp"
#include <cleartty/render_state.h>
#include "clipboard.hpp"
#include "pointer.hpp"
#include "settings_menu_win32.hpp"
#include "settings_page.hpp"
#include "shortcuts.h"
#include "shortcut_text.hpp"
#include "window_launch_win32.hpp"

#include "terminal_view.hpp"
#include <cleartty/actions.h>
#include <cleartty/input.h>
#include <gcanvas/window.hpp>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <algorithm>
#include <bitset>
#include <cmath>
#include <filesystem>
#include <file/fs.h>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "executable_path_win32.hpp"
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#include <commdlg.h>
#endif

namespace {
constexpr int max_rows = 160;

void check(const char* error) {
    if (error) throw std::runtime_error(error);
}

std::string_view key_bytes(const gcanvas::key_event& event) {
    using namespace gcanvas;
    switch (event.key) {
    case KEY_ENTER: case KEY_KP_ENTER: return "\r";
    case KEY_BACKSPACE: return "\x7f";
    case KEY_TAB: return "\t";
    case KEY_ESCAPE: return "\x1b";
    default: return {};
    }
}

uint32_t shortcut_key(const gcanvas::key_event& event) {
    using namespace gcanvas;
    if (event.key >= KEY_A && event.key <= KEY_Z) return static_cast<uint32_t>('A' + event.key - KEY_A);
    if (event.key >= KEY_0 && event.key <= KEY_9) return static_cast<uint32_t>('0' + event.key - KEY_0);
    if (event.key >= KEY_F1 && event.key <= KEY_F12) return static_cast<uint32_t>(0x70 + event.key - KEY_F1);
    switch (event.key) {
    case KEY_LEFT_SHIFT: case KEY_RIGHT_SHIFT: return 0x10;
    case KEY_LEFT_CONTROL: case KEY_RIGHT_CONTROL: return 0x11;
    case KEY_LEFT_ALT: case KEY_RIGHT_ALT: return 0x12;
    case KEY_LEFT_SUPER: case KEY_RIGHT_SUPER: return 0x5b;
    case KEY_TAB: return 0x09;
    case KEY_ENTER: return 0x0d;
    case KEY_ESCAPE: return 0x1b;
    case KEY_SPACE: return 0x20;
    case KEY_PAGE_UP: return 0x21;
    case KEY_PAGE_DOWN: return 0x22;
    case KEY_END: return 0x23;
    case KEY_HOME: return 0x24;
    case KEY_LEFT: return 0x25;
    case KEY_UP: return 0x26;
    case KEY_RIGHT: return 0x27;
    case KEY_DOWN: return 0x28;
    case KEY_INSERT: return 0x2d;
    case KEY_DELETE: return 0x2e;
    case KEY_SEMICOLON: return 0xba;
    case KEY_EQUAL: return 0xbb;
    case KEY_COMMA: return 0xbc;
    case KEY_MINUS: return 0xbd;
    case KEY_PERIOD: return 0xbe;
    case KEY_SLASH: return 0xbf;
    case KEY_GRAVE_ACCENT: return 0xc0;
    case KEY_LEFT_BRACKET: return 0xdb;
    case KEY_BACKSLASH: return 0xdc;
    case KEY_RIGHT_BRACKET: return 0xdd;
    case KEY_APOSTROPHE: return 0xde;
    default: return 0;
    }
}

uint32_t shortcut_layout_alias(const gcanvas::key_event& event) {
    if (event.mods & gcanvas::KEY_MOD_SHIFT) {
        if (event.shifted_key_name == "%") return '5';
        if (event.shifted_key_name == "\"") return 0xde;
    }
    return 0;
}

uint32_t shortcut_modifiers(const gcanvas::key_event& event) {
    using namespace gcanvas;
    uint32_t mods = 0;
    if (event.mods & KEY_MOD_CONTROL) mods |= CLEARTTY_MOD_CONTROL;
    if (event.mods & KEY_MOD_SHIFT) mods |= CLEARTTY_MOD_SHIFT;
    if (event.mods & KEY_MOD_ALT) mods |= CLEARTTY_MOD_ALT;
    if (event.mods & KEY_MOD_SUPER) mods |= CLEARTTY_MOD_SUPER;
    return mods;
}

struct ContentArea {
    int width, height, top, cell_width, cell_height;

    double column(double x) const { return x / cell_width; }
    double row(double y) const { return (y - top) / cell_height; }

    cleartty::TerminalViewport viewport(const cleartty_pane_rect& pane, const cleartty_tab_projection& projection) const {
        const int x = static_cast<int>(pane.col) * cell_width;
        const int y = static_cast<int>(pane.row) * cell_height;
        const int w = pane.col + pane.cols == projection.cols ? width - x : static_cast<int>(pane.cols) * cell_width;
        const int h = pane.row + pane.rows == projection.rows ? height - y : static_cast<int>(pane.rows) * cell_height;
        return {x, top + y, w, h};
    }
};

struct SelectionDrag {
    canvas_terminal* terminal;
    cleartty_pane_rect pane;
    cleartty::TerminalViewport bounds;
};

struct PaneTarget {
    canvas_terminal* terminal;
    cleartty_pane_rect pane;
    cleartty::TerminalViewport bounds;
};

struct PanePreview {
    cleartty::PaneDropPreview target;
    cleartty::TerminalViewport bounds;
    const char* error;

    void draw(gcanvas::Context& context) const {
        const auto& box = bounds;
        if (box.width < 4 || box.height < 4) return;
        const auto accent = error ? gcanvas::color(255, 155, 139) : gcanvas::color(119, 182, 255);
        context.set_fill_color(error ? gcanvas::color(215, 91, 72, 38) : gcanvas::color(75, 150, 242, 56));
        context.fill_rect(box.left, box.top, box.width, box.height);
        context.set_stroke_color(accent);
        context.set_line_width(2);
        context.stroke_rect(box.left + 1, box.top + 1, box.width - 2, box.height - 2);
        using cleartty::PaneEdge;
        const auto edge = target.drop.edge;
        const char* label = error ? error : edge == PaneEdge::Left ? "Split left" :
            edge == PaneEdge::Right ? "Split right" : edge == PaneEdge::Top ? "Split above" : "Split below";
        context.use_default_font();
        context.set_font_size(14);
        const float w = context.measure_text(label).get_x() + 24;
        if (w + 8 > box.width || box.height < 40) return;
        const float x = box.left + (box.width - w) / 2, y = box.top + (box.height - 32) / 2;
        context.set_fill_color({20, 27, 38});
        context.fill_rounded_rect(x, y, w, 32, 6);
        context.set_fill_color(accent);
        context.draw_text(x + 12, y + 8, label);
    }
};

struct ScreenPoint { int x, y; };

using Startup = std::unique_ptr<canvas_startup, decltype(&canvas_startup_close)>;
using Shortcuts = std::unique_ptr<canvas_shortcuts, decltype(&canvas_shortcuts_close)>;

struct LaunchSettings {
    canvas_settings settings{};
    Startup startup{nullptr, canvas_startup_close};
    std::string directory;
    std::string themes;
    bool directory_override = false;
};

std::shared_ptr<LaunchSettings> load_launch(const std::string& path, const std::string& directory,
                                          const std::string& themes, bool directory_override) {
    auto launch = std::make_shared<LaunchSettings>();
    canvas_startup* loaded = nullptr;
    if (const char* error = canvas_startup_load(path.c_str(), &launch->settings, &loaded))
        throw std::runtime_error(path + ": " + error);
    launch->startup.reset(loaded);
    launch->directory = directory;
    if (!directory.empty() && (directory_override || !launch->settings.launch.directory))
        launch->settings.launch.directory = launch->directory.c_str();
    launch->themes = themes;
    launch->directory_override = directory_override;
    return launch;
}

Shortcuts open_shortcuts(const char* path, std::string& warning) {
    canvas_shortcuts* keyboard = nullptr;
    const auto status = canvas_shortcuts_open(path, &keyboard);
    if (status != CLEARTTY_OK) {
        if (!path) check(cleartty_status_string(status));
        warning = std::string("Using built-in shortcuts. Could not load ") + path + " (" +
            cleartty_status_string(status) + ")";
        std::cerr << "ClearTTY: " << warning << '\n';
        const auto fallback = canvas_shortcuts_open(nullptr, &keyboard);
        if (fallback != CLEARTTY_OK) check(cleartty_status_string(fallback));
    }
    return Shortcuts(keyboard, canvas_shortcuts_close);
}

std::unique_ptr<gcanvas::Window> create_window(bool visible) {
    gcanvas::WindowConfig config{"ClearTTY", 800, 500};
    config.visible = visible;
    return gcanvas::Window::create(config);
}

class Desktop;

class TerminalWindow {
public:
    TerminalWindow(Desktop& desktop, std::shared_ptr<LaunchSettings> launch, cleartty::SmokeCheck check_mode,
                   bool system_dark, bool detached = false)
        : desktop(desktop), launch(std::move(launch)), settings(this->launch->settings),
          check_mode(check_mode), smoke(check_mode != cleartty::SmokeCheck::None),
          window(create_window(!smoke && !detached)), context(window->create_context()),
          view(context, settings.font_file, settings.font_pixels,
              settings.ligatures != 0, settings.configured_font, settings.mtsdf != 0),
          tabs(settings, !smoke), shortcuts(open_shortcuts(settings.keybinds_path, key_warning)), keyboard(shortcuts.get()) {
        if (settings.theme) {
            theme = *settings.theme;
            colors = *canvas_theme_colors(&theme, system_dark);
        } else if (settings.launch.colors) colors = *settings.launch.colors;
        settings.launch.colors = &colors;
        if (!detached) {
            check(open_tab());
            update_title();
        }
#ifdef _WIN32
        if (!smoke && settings.config_path && !settings_hook.attach_title_menu(native_window))
            report_error("Settings is available from the tab bar");
#endif
        if (!key_warning.empty() && !smoke) report_error(key_warning.c_str());
        subscribe();
    }

    void tick() {
        if (smoke && gcanvas::Window::now() - started >= 10)
            throw std::runtime_error("Timed out waiting for the terminal smoke child");
        finish_editor();
#ifdef _WIN32
        if (settings_hook.take_title_menu_request() && tabs.count()) open_settings();
        // Wait until the originating GLFW input callback has returned.
        if (settings_page) {
            if (const auto field = settings_page->take_font_request()) browse_font(*field);
        }
#endif
        shortcut_text.reset_predictions();
        editor_text.reset_predictions();
        if (window->is_minimized() || lost_capture()) {
            stop_drag();
            stop_selection();
            stop_mouse();
            stop_tab_drag();
        }
        if (!window->is_running()) return;
        render();
        reap();
    }

private:
    friend class Desktop;
    Desktop& desktop;
    std::shared_ptr<LaunchSettings> launch;
    canvas_settings settings;
    canvas_theme theme{};
    cleartty_terminal_colors colors = cleartty_terminal_colors_defaults();
    cleartty::SmokeCheck check_mode;
    bool smoke;
    std::unique_ptr<gcanvas::Window> window;
    gcanvas::Context& context;
    GLFWwindow* native_window = cleartty::desktop_window(*window);
#ifdef _WIN32
    cleartty::SettingsMenuHook settings_hook;
#endif
    cleartty::TerminalView view;
    cleartty::Tabs tabs;
#ifdef _WIN32
    std::string history_label;
    double drag_paint_due = 0, resize_until = 0;
#endif
    std::string key_warning;
    Shortcuts shortcuts;
    canvas_shortcuts* keyboard;
    int exit_code = 0;
    const double started = gcanvas::Window::now();
    bool painted = false;
    cleartty::ShortcutText shortcut_text;
    cleartty::ShortcutText editor_text;
    std::bitset<gcanvas::KEY_LAST + 1> handled_press;
    cleartty::TabBarPointer pointer;
    std::optional<size_t> tab_drop;
    std::optional<PanePreview> pane_preview;
    cleartty::TabNameEditor editor;
    bool save_editor = false;
    std::optional<cleartty::DividerDrag> divider_drag;
    std::optional<cleartty_split_divider> divider_hover;
    std::optional<SelectionDrag> selection_drag;
    cleartty::MouseGesture mouse_gesture;
    canvas_terminal* right_click_terminal = nullptr;
    cleartty::WheelNotches wheel_notches, wheel_horizontal_notches;
    double pointer_x = -1, pointer_y = -1;
    uint32_t pointer_mods = 0; /* Last observed keyboard modifiers for motion. */
    std::optional<cleartty::SettingsMenu> settings_menu;
    std::optional<cleartty::SettingsPage> settings_page;
    cleartty::SettingsPreview settings_preview{view};
    bool settings_hover = false;
    bool settings_pressed = false;
    bool captured = false;
    struct TabClick { uint32_t id; double time, x, y; };
    std::optional<TabClick> last_tab_click;
    const bool native_capture = window->supports_pointer_capture();

    gcanvas::WindowListenerSubscription keys, text, key_complete, move, focus, resize, click, scroll;

    void stop_tab_drag();
    void update_tab_drop(double x, double y, size_t source, bool finish);
    void new_window();
    void apply_theme(const cleartty_terminal_colors& palette);
    void refresh_theme(const canvas_theme& next_theme);

    void restyle_tab(size_t index, bool moved = false) {
        for (uint32_t slot = 0; slot < CLEARTTY_SPLIT_MAX_PANES; ++slot) {
            if (auto* terminal = tabs.pane(index, slot)) {
                if (moved) {
                    if (const char* error = canvas_terminal_set_cell_metrics(terminal, view.cell_width(),
                            view.cell_height())) report_error(error);
                }
                if (const char* error = canvas_terminal_rebase_colors(terminal, &colors)) report_error(error);
            }
        }
    }

    bool lost_capture() const { return captured && !window->has_pointer_capture(); }

    void capture_pointer() {
        if (!native_capture) return;
        try {
            window->set_pointer_capture(true);
            captured = true;
        } catch (const std::exception& error) {
            report_error(error.what());
        }
    }

    void release_pointer() {
        if (!std::exchange(captured, false) || !window->has_pointer_capture()) return;
        try { window->set_pointer_capture(false); }
        catch (const std::exception& error) { report_error(error.what()); }
    }

    cleartty::TabBarRegion bar_region() {
        return cleartty::tab_bar_region(window->get_height(), !smoke, settings.tabs_at_bottom != 0);
    }
    uint16_t cols() {
        return static_cast<uint16_t>(std::clamp(window->get_width() / view.cell_width(), 1,
            static_cast<int>(CANVAS_MAX_COLS)));
    }
    uint16_t rows() {
        return static_cast<uint16_t>(std::clamp((window->get_height() - bar_region().height) / view.cell_height(), 1, max_rows));
    }
    ContentArea content_area() {
        const auto region = bar_region();
        return ContentArea{window->get_width(), window->get_height() - region.height,
            settings.tabs_at_bottom ? 0 : region.height, view.cell_width(), view.cell_height()};
    }
    /* The projected pane under a window point. Separator, padding and tab-strip
     * points stay local to the window. */
    std::optional<PaneTarget> pane_at(double x, double y) {
        return pane_at(tabs.selected(), x, y);
    }
    std::optional<PaneTarget> pane_at(size_t index, double x, double y) {
        if (index >= tabs.count()) return std::nullopt;
        const auto area = content_area();
        const auto projection = tabs.project(index, cols(), rows());
        for (uint32_t i = 0; i < projection.count; ++i) {
            const auto& pane = projection.panes[i];
            const auto bounds = area.viewport(pane, projection);
            if (x >= bounds.left && x < bounds.left + bounds.width &&
                y >= bounds.top && y < bounds.top + bounds.height)
                return PaneTarget{tabs.pane(index, pane.pane), pane, bounds};
        }
        return std::nullopt;
    }
    const char* open_tab() { return tabs.open(cols(), rows(), view.cell_width(), view.cell_height()); }
    void update_title() {
        if (tabs.count()) window->set_title(tabs.title());
        else window->close();
    }
    void report_error(const char* error) {
        if (tabs.count()) window->set_title(tabs.title() + " - " + error);
    }
    void new_tab() {
        if (const char* error = open_tab()) window->set_title(tabs.title() + " - " + error);
        else update_title();
    }
    void input(std::string_view bytes, bool committed_text = false) {
        if (!tabs.count() || bytes.empty()) return;
        const auto send = committed_text ? canvas_terminal_commit_text : canvas_terminal_input;
        if (const char* error = send(tabs.at(tabs.selected()), bytes.data(), bytes.size()))
            window->set_title(tabs.title() + " - " + error);
    }
    void set_divider_hover(std::optional<cleartty_split_divider> hit) {
        if (bool(hit) != bool(divider_hover) || (hit && hit->vertical != divider_hover->vertical)) {
            const auto cursor = !hit ? gcanvas::ARROW_CURSOR :
                (hit->vertical ? gcanvas::HRESIZE_CURSOR : gcanvas::VRESIZE_CURSOR);
            window->set_cursor(cursor);
        }
        divider_hover = hit;
    }
    void stop_drag() {
        if (divider_drag) {
            divider_drag.reset();
            release_pointer();
        }
        set_divider_hover(std::nullopt);
    }
    void release_selection() {
        selection_drag.reset();
        release_pointer();
    }
    void stop_selection() {
        if (!selection_drag) return;
        const char* error = canvas_terminal_end_selection(selection_drag->terminal);
        release_selection();
        if (error) report_error(error);
    }
    /* 1 = queued for the application, 0 = the negotiated modes rejected it,
     * -1 = failure already published on the title. */
    int report_mouse(canvas_terminal* terminal, cleartty_mouse_kind kind,
            uint32_t button, cleartty::MouseCell cell, uint32_t mods) {
        if (tabs.browsing(terminal)) return 0;
        bool sent = false;
        if (const char* error = canvas_terminal_mouse(terminal, static_cast<uint32_t>(kind),
                button, cell.row, cell.col, mods, &sent)) {
            report_error(error);
            return -1;
        }
        return sent ? 1 : 0;
    }
    /* The application owns a reported press until its release; every other
     * gesture keeps the pointer for the window. */
    void stop_mouse() {
        wheel_notches.reset();
        wheel_horizontal_notches.reset();
        if (!mouse_gesture.active()) return;
        mouse_gesture.cancel();
        release_pointer();
    }
    bool begin_mouse_report(const PaneTarget& target, const gcanvas::mouse_button_event& event) {
        const uint32_t button = cleartty::mouse_button(event.button);
        if (button == 3u || (event.mods & gcanvas::MOUSE_MOD_SHIFT) != 0) return false;
        const auto cell = cleartty::mouse_cell(event.x, event.y, target.bounds,
            view.cell_width(), view.cell_height(), target.pane.cols, target.pane.rows);
        const int sent = report_mouse(target.terminal, CLEARTTY_MOUSE_PRESS, button, cell,
            cleartty::mouse_mods(event.mods));
        if (sent <= 0) return false;
        mouse_gesture.press(target.terminal, target.bounds, target.pane.cols, target.pane.rows,
            button, cell);
        last_tab_click.reset();
        capture_pointer();
        if (const char* error = canvas_terminal_clear_selection(target.terminal)) report_error(error);
        return true;
    }
    void extend_selection(double x, double y, bool finish) {
        const auto& drag = *selection_drag;
        const auto cell = cleartty::mouse_cell(x, y, drag.bounds, view.cell_width(),
            view.cell_height(), drag.pane.cols, drag.pane.rows);
        bool dragging = false;
        if (const char* error = canvas_terminal_drag_selection(drag.terminal, cell.row, cell.col, finish, &dragging)) {
            stop_selection();
            report_error(error);
        } else if (!dragging) release_selection();
    }
    void close_editor() {
        if (!editor.active()) return;
        save_editor = false;
        const auto composition = editor.composition();
        editor.close();
        if (composition) window->synchronize_text_input({});
    }
    void finish_editor() {
        if (!save_editor) return;
        save_editor = false;
        if (const char* error = tabs.rename(tabs.selected(), editor.value())) editor.set_error(error);
        else { close_editor(); update_title(); }
    }
    void open_editor() {
        last_tab_click.reset();
        if (editor.open(tabs.label(tabs.selected()))) return;
        window->set_title(tabs.title() + " - Could not allocate the tab name");
    }
    void close_settings_menu() {
        settings_menu.reset();
        settings_pressed = false;
    }
    void show_settings_menu(double x) {
        stop_tab_drag();
        stop_drag();
        stop_selection();
        stop_mouse();
        last_tab_click.reset();
        canvas_shortcuts_cancel(keyboard);
        settings_menu = cleartty::SettingsMenu::at(bar_region(), window->get_width(), window->get_height(), x);
        settings_pressed = false;
        settings_hover = true;
    }
    void open_settings() {
        close_settings_menu();
        if (settings_page || !settings.config_path) return;
        stop_tab_drag();
        stop_drag();
        stop_selection();
        stop_mouse();
        close_editor();
        last_tab_click.reset();
        canvas_shortcuts_cancel(keyboard);
        try {
            settings_page.emplace(settings.config_path, launch->themes);
            window->set_title("ClearTTY - Settings");
        } catch (const std::exception& error) {
            report_error(error.what());
        }
    }
#ifdef _WIN32
    void browse_font(cleartty::Setting field) {
        std::vector<wchar_t> path(32768);
        OPENFILENAMEW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = glfwGetWin32Window(native_window);
        dialog.lpstrTitle = field == cleartty::Setting::FontFamily ? L"Choose primary font" : L"Choose fallback font";
        dialog.lpstrFilter = L"Font files\0*.ttf;*.otf;*.ttc;*.otc;*.woff;*.woff2;*.fon;*.fnt;*.bdf;*.pcf\0All files\0*.*\0";
        dialog.lpstrFile = path.data();
        dialog.nMaxFile = static_cast<DWORD>(path.size());
        dialog.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
        if (GetOpenFileNameW(&dialog)) {
            try {
                if (settings_page) settings_page->select_font_file(field, std::filesystem::path(path.data()).u8string());
            } catch (const std::exception& e) {
                if (settings_page) settings_page->set_error(e.what());
            }
        } else if (CommDlgExtendedError() && settings_page) settings_page->set_error("Could not open the font file chooser.");
    }
#endif
    void finish_settings(cleartty::SettingsResult result) {
        if (result == cleartty::SettingsResult::Continue) return;
        using cleartty::Setting;
        const auto& config = settings_page->config();
        const bool saved = result == cleartty::SettingsResult::Saved;
        const bool theme_changed = saved && config.changed(Setting::Theme);
        const auto next_theme = config.theme();
        if (saved && config.changed(Setting::TabBar))
            settings.tabs_at_bottom = config.choice(Setting::TabBar).selected != 0;
        if (saved && config.changed(Setting::InheritDirectory))
            settings.inherit_directory = config.choice(Setting::InheritDirectory).selected == 0;
        const bool restart = saved && config.restart_required();
        settings_page.reset();
        update_title();
        if (theme_changed) refresh_theme(next_theme);
        if (restart) report_error("Configuration saved. Restart ClearTTY to apply all changes.");
    }
    bool copy_selection(canvas_terminal* terminal) {
        constexpr auto maximum = gcanvas::maximum_text_input_bytes;
        std::string text(maximum + 1, '\0');
        size_t length = 0;
        check(canvas_terminal_copy_selection(terminal, text.data(), text.size(), &length));
        if (!length) return false;
        text.resize(length);
        cleartty::write_clipboard(*window, text, maximum);
        return true;
    }

    enum class ClipboardOperation { Copy, Paste, CopyOrPaste };

    void clipboard_command(ClipboardOperation operation, canvas_terminal* terminal) {
        try {
            const bool copied = operation != ClipboardOperation::Paste && copy_selection(terminal);
            if (copied && operation == ClipboardOperation::CopyOrPaste)
                check(canvas_terminal_clear_selection(terminal));
            if (!copied && operation != ClipboardOperation::Copy) {
                auto text = cleartty::read_clipboard(*window, CLEARTTY_INPUT_MAX_TEXT_BYTES);
                check(canvas_terminal_paste(terminal, text.data(), text.size()));
            }
            update_title();
        } catch (const std::exception& error) {
            report_error(error.what());
        }
    }
    void command(int action) {
        const size_t index = tabs.selected();
        stop_tab_drag();
        stop_drag();
        stop_selection();
        stop_mouse();
        right_click_terminal = nullptr;
        last_tab_click.reset();
        switch (action) {
        case CLEARTTY_ACTION_COPY: case CLEARTTY_ACTION_PASTE:
            clipboard_command(action == CLEARTTY_ACTION_COPY ? ClipboardOperation::Copy : ClipboardOperation::Paste,
                tabs.at(index));
            return;
        case CLEARTTY_ACTION_SCROLL_LINE_UP: case CLEARTTY_ACTION_SCROLL_LINE_DOWN:
            /* Retained history, clamped by the terminal owner. */
            if (const char* error = tabs.scroll(tabs.at(index),
                    cleartty::scroll_rows(static_cast<cleartty_action>(action)))) report_error(error);
            return;
        case CLEARTTY_ACTION_RENAME_TAB: open_editor(); return;
        case CLEARTTY_ACTION_NEW_TAB: new_tab(); return;
        case CLEARTTY_ACTION_NEW_WINDOW: new_window(); return;
        case CLEARTTY_ACTION_OPEN_SETTINGS: open_settings(); return;
        case CLEARTTY_ACTION_CLOSE_TAB: tabs.close(index); break;
        case CLEARTTY_ACTION_NEXT_TAB: case CLEARTTY_ACTION_PREVIOUS_TAB:
            tabs.cycle(action == CLEARTTY_ACTION_PREVIOUS_TAB); break;
        case CLEARTTY_ACTION_MOVE_TAB_LEFT: if (index > 0) tabs.reorder(index, index - 1); break;
        case CLEARTTY_ACTION_MOVE_TAB_RIGHT: if (index + 1 < tabs.count()) tabs.reorder(index, index + 1); break;
        case CLEARTTY_ACTION_SPLIT_VERTICAL: case CLEARTTY_ACTION_SPLIT_HORIZONTAL:
            if (const char* error = tabs.split(action == CLEARTTY_ACTION_SPLIT_VERTICAL, cols(), rows(), view.cell_width(), view.cell_height())) {
                window->set_title(tabs.title() + " - " + error);
                return;
            }
            break;
        case CLEARTTY_ACTION_CLOSE_PANE: tabs.close_pane(index, tabs.focused(index)); break;
        case CLEARTTY_ACTION_NEXT_PANE: case CLEARTTY_ACTION_PREVIOUS_PANE:
            tabs.cycle_pane(action == CLEARTTY_ACTION_PREVIOUS_PANE); break;
        case CLEARTTY_ACTION_TOGGLE_PANE_ZOOM: tabs.zoom_pane(); break;
        case CLEARTTY_ACTION_EQUALIZE_PANES: tabs.equalize_panes(); break;
        case CLEARTTY_ACTION_FOCUS_PANE_LEFT: case CLEARTTY_ACTION_FOCUS_PANE_RIGHT:
        case CLEARTTY_ACTION_FOCUS_PANE_UP: case CLEARTTY_ACTION_FOCUS_PANE_DOWN:
            tabs.direct_pane(cols(), rows(), action == CLEARTTY_ACTION_FOCUS_PANE_LEFT || action == CLEARTTY_ACTION_FOCUS_PANE_RIGHT,
                action == CLEARTTY_ACTION_FOCUS_PANE_RIGHT || action == CLEARTTY_ACTION_FOCUS_PANE_DOWN);
            break;
        case CLEARTTY_ACTION_RESIZE_PANE_LEFT: case CLEARTTY_ACTION_RESIZE_PANE_RIGHT:
        case CLEARTTY_ACTION_RESIZE_PANE_UP: case CLEARTTY_ACTION_RESIZE_PANE_DOWN:
            tabs.resize_pane(cols(), rows(), action == CLEARTTY_ACTION_RESIZE_PANE_LEFT || action == CLEARTTY_ACTION_RESIZE_PANE_RIGHT,
                action == CLEARTTY_ACTION_RESIZE_PANE_RIGHT || action == CLEARTTY_ACTION_RESIZE_PANE_DOWN);
            break;
        default: return;
        }
        update_title();
    }
    cleartty::TabHit hit_test(double x, double y) {
        return tabs.count() && bar_region().contains(y) ? tabs.hit_test(x, window->get_width()) : cleartty::TabHit{};
    }
    std::optional<cleartty_split_divider> divider_hit(double x, double y) {
        if (!tabs.count() || editor.active()) return std::nullopt;
        const auto area = content_area();
        if (x < 0 || x >= area.width || y < area.top || y >= area.top + area.height) return std::nullopt;
        return tabs.dividers(cols(), rows()).hit(area.column(x), area.row(y));
    }
    void drag_divider(double x, double y) {
        const auto area = content_area();
        tabs.move_divider(cols(), rows(), divider_drag->divider.node,
            divider_drag->position(area.column(x), area.row(y), cols(), rows()));
    }

    void subscribe() {
        keys = window->subscribe_key_listener([this](const gcanvas::key_event& event) { on_keys(event); });
        text = window->subscribe_text_listener([this](const gcanvas::text_input_event& event) { on_text(event); });
        key_complete = window->subscribe_key_input_complete_listener([this](const gcanvas::key_input_complete_event& event) { on_key_complete(event); });
        move = window->subscribe_mouse_move_listener([this](const gcanvas::mouse_move_event& event) { on_move(event); });
        focus = window->subscribe_focus_listener([this](const gcanvas::focus_event& event) { on_focus(event); });
        resize = window->subscribe_resize_listener([this](const gcanvas::resize_event& event) { on_resize(event); });
        click = window->subscribe_mouse_click_listener([this](const gcanvas::mouse_button_event& event) { on_click(event); });
        scroll = window->subscribe_scroll_listener([this](const gcanvas::scroll_event& event) { on_scroll(event); });
    }

    void on_keys(const gcanvas::key_event& event) {
        const auto physical = static_cast<size_t>(event.key);
        canvas_key_result result{};
        pointer_mods = cleartty::mouse_mods(event.mods);
        if (event.action == gcanvas::ACTION_RELEASE) {
            if (physical < handled_press.size()) handled_press.reset(physical);
            return;
        }
        if (!tabs.count()) return;
        // A drag may temporarily display a different tab. Keep input out of
        // the hidden shell and let Escape cancel even while browsing history.
        if (pointer.moving()) {
            shortcut_text.key(event, true);
            if (physical < handled_press.size()) handled_press.set(physical);
            if (event.key == gcanvas::KEY_ESCAPE) stop_tab_drag();
            return;
        }
        if (settings_page) {
            using namespace gcanvas;
            if (physical < handled_press.size()) handled_press.set(physical);
            const bool command = (event.mods & (KEY_MOD_CONTROL | KEY_MOD_SUPER)) != 0 && !(event.mods & KEY_MOD_ALT);
            const bool typing = settings_page->typing();
            const bool search = settings_page->font_dropdown() && event.key != KEY_SPACE;
            shortcut_text.key(event, (!typing && !search) || command || event.key == KEY_ENTER || event.key == KEY_KP_ENTER || event.key == KEY_TAB);
            if (typing && command && !settings_page->input_target().composition_id &&
                (event.key == KEY_V || event.key == KEY_X || event.key == KEY_C)) {
                if (event.action != ACTION_PRESS) return;
                try {
                    if (event.key == KEY_V)
                        settings_page->insert(cleartty::read_clipboard(*window, maximum_text_input_bytes));
                    else if (const auto selected = settings_page->selection(); !selected.empty()) {
                        cleartty::write_clipboard(*window, selected, maximum_text_input_bytes);
                        if (event.key == KEY_X) settings_page->insert({});
                    }
                } catch (const std::exception&) {
                    settings_page->set_error("Could not access the clipboard.");
                }
                return;
            }
            finish_settings(settings_page->key(event, window->get_height()));
            return;
        }
        if (settings_menu) {
            // The popup owns both key presses and repeats until explicitly dismissed.
            if (physical < handled_press.size()) handled_press.set(physical);
            shortcut_text.key(event, true);
            if (event.action == gcanvas::ACTION_PRESS) {
                using namespace gcanvas;
                if (event.key == KEY_ENTER || event.key == KEY_KP_ENTER || event.key == KEY_SPACE) open_settings();
                else if (event.key == KEY_ESCAPE || event.key == KEY_MENU) close_settings_menu();
                else settings_hover = true;
            }
            return;
        }
        if (editor.active()) {
            using namespace gcanvas;
            if (physical < handled_press.size()) handled_press.set(physical);
            editor_text.key(event, true);
            if (editor.composition()) return; // The native IME handles its candidate keys.
            const int modifiers = event.mods & (KEY_MOD_CONTROL | KEY_MOD_SHIFT | KEY_MOD_ALT | KEY_MOD_SUPER);
            if (modifiers == KEY_MOD_CONTROL && event.key == KEY_A) editor.select_all();
            else if ((modifiers == KEY_MOD_CONTROL || modifiers == KEY_MOD_SUPER) && event.key == KEY_V &&
                     event.action == ACTION_PRESS) {
                try {
                    const auto text = cleartty::read_clipboard(*window, gcanvas::maximum_text_input_bytes);
                    editor.insert(vstr_from_buf(text.data(), text.size()));
                } catch (const std::exception&) {
                    editor.set_error("Could not read the clipboard");
                }
            } else if (modifiers == 0) {
                switch (event.key) {
                case KEY_ENTER: case KEY_KP_ENTER:
                    if (event.action == ACTION_PRESS) save_editor = true;
                    break;
                case KEY_ESCAPE: close_editor(); break;
                case KEY_BACKSPACE: case KEY_DELETE: editor.erase(event.key == KEY_DELETE); break;
                case KEY_LEFT: case KEY_RIGHT: editor.move(event.key == KEY_RIGHT); break;
                case KEY_HOME: case KEY_END: editor.move(event.key == KEY_END, true); break;
                default: break;
                }
            }
            return;
        }
#ifdef _WIN32
        if (auto* history = tabs.history(tabs.at(tabs.selected()))) {
            using namespace gcanvas;
            auto* terminal = tabs.at(tabs.selected());
            const int mods = event.mods & (KEY_MOD_CONTROL | KEY_MOD_SHIFT | KEY_MOD_ALT | KEY_MOD_SUPER);
            const bool previous = event.key == KEY_H && mods == (KEY_MOD_CONTROL | KEY_MOD_SHIFT);
            const bool page = event.key == KEY_PAGE_UP || event.key == KEY_PAGE_DOWN;
            if (history->active() || previous || (mods == KEY_MOD_SHIFT && page)) {
                shortcut_text.key(event, true);
                if (physical < handled_press.size()) handled_press.set(physical);
                if (previous) {
                    if (event.action == ACTION_PRESS) history->previous();
                } else if (page) {
                    int64_t height = canvas_terminal_published(terminal)->rows;
                    if (const char* error = tabs.scroll(terminal, event.key == KEY_PAGE_UP ? height : -height))
                        report_error(error);
                } else if (event.key == KEY_UP || event.key == KEY_DOWN) {
                    history->scroll(event.key == KEY_UP ? 1 : -1);
                } else if (event.key == KEY_ESCAPE) {
                    history->leave();
                    if (const char* error = canvas_terminal_scroll_view(terminal, -INT64_MAX))
                        report_error(error);
                }
                return;
            }
        }
#endif
        if (!smoke && settings.config_path && event.key == gcanvas::KEY_MENU &&
            event.action == gcanvas::ACTION_PRESS) {
            show_settings_menu(0);
            return;
        }
        if (event.action == gcanvas::ACTION_PRESS) {
            const auto status = canvas_shortcuts_key(keyboard, shortcut_key(event),
                shortcut_modifiers(event), shortcut_layout_alias(event), &result);
            if (status != CLEARTTY_OK) {
                canvas_shortcuts_cancel(keyboard);
                report_error(cleartty_status_string(status));
            }
            if (result.action == CLEARTTY_ACTION_OPEN_SETTINGS && (smoke || !settings.config_path)) result = {};
            if ((pointer.pressed() || divider_drag || selection_drag) && event.key == gcanvas::KEY_ESCAPE) {
                stop_tab_drag();
                stop_drag();
                stop_selection();
                result.handled = true;
            }
            if (physical < handled_press.size()) handled_press.set(physical, result.handled);
        } else if (physical < handled_press.size()) {
            result.handled = handled_press.test(physical);
        }
        shortcut_text.key(event, result.handled);
        if (result.handled) {
            if (result.literal) input(std::string_view(&result.literal, 1));
            if (result.action != CLEARTTY_ACTION_NONE) command(result.action);
            return;
        }
        if ((event.mods & gcanvas::KEY_MOD_CONTROL) && !(event.mods & gcanvas::KEY_MOD_ALT) &&
            event.key >= gcanvas::KEY_A && event.key <= gcanvas::KEY_Z) {
            const char control = static_cast<char>(event.key - gcanvas::KEY_A + 1);
            input(std::string_view(&control, 1));
        } else {
            const auto bytes = key_bytes(event);
            if (bytes.empty() || (event.key == gcanvas::KEY_TAB && (event.mods & gcanvas::KEY_MOD_SHIFT))) {
                if (const char* error = canvas_terminal_key(tabs.at(tabs.selected()), shortcut_key(event),
                        shortcut_modifiers(event))) report_error(error);
            } else input(bytes);
        }
    }

    void on_text(const gcanvas::text_input_event& event) {
        if (event.kind == gcanvas::text_input_kind::CompositionStart) canvas_shortcuts_cancel(keyboard);
        const bool suppressed = shortcut_text.suppress(event);
        const bool was_editor_key = editor_text.suppress(event);
        if (settings_menu || pointer.moving()) return;
        if (settings_page) {
            if (!suppressed) settings_page->text_event(event);
            return;
        }
        if (editor.active()) {
            if (!suppressed) editor.text_event(event);
        } else if (event.kind == gcanvas::text_input_kind::Commit && !suppressed && !was_editor_key) {
            if (tabs.count() && !tabs.browsing(tabs.at(tabs.selected()))) input(event.text, true);
        }
    }

    void on_key_complete(const gcanvas::key_input_complete_event& event) {
        shortcut_text.complete(event.key_input_id);
        editor_text.complete(event.key_input_id);
    }

    void on_move(const gcanvas::mouse_move_event& event) {
        pointer_x = event.x;
        pointer_y = event.y;
        if (settings_page) {
            settings_page->move(event.x, event.y, &context);
            return;
        }
        if (settings_menu) {
            settings_hover = settings_menu->contains(event.x, event.y);
            return;
        }
        if (editor.active()) return;
        if (mouse_gesture.active()) {
            /* A reported press owns the pointer until its release, including
             * motion outside the pane that only clamps at the edge. */
            if (lost_capture()) stop_mouse();
            else if (mouse_gesture.track(event.x, event.y, view.cell_width(), view.cell_height()))
                (void)report_mouse(mouse_gesture.terminal(), CLEARTTY_MOUSE_MOVE, mouse_gesture.button(),
                    mouse_gesture.cell(), pointer_mods);
            return;
        }
        if (divider_drag && lost_capture()) stop_drag();
        if (divider_drag) {
            drag_divider(event.x, event.y);
            return;
        }
        if (selection_drag) {
            if (lost_capture()) stop_selection();
            else extend_selection(event.x, event.y, false);
            return;
        }
        pointer.move(hit_test(event.x, event.y), event.x, event.y);
        if (const auto source = pointer.moving()) update_tab_drop(event.x, event.y, *source, false);
        set_divider_hover(pointer.pressed() ? std::nullopt : divider_hit(event.x, event.y));
        /* Buttonless motion reaches an application that negotiated mode1003 and
         * is rejected by every other mode without changing local state. */
        if (!pointer.pressed() && !divider_hover) {
            if (const auto target = pane_at(event.x, event.y)) {
                const auto cell = cleartty::mouse_cell(event.x, event.y, target->bounds,
                    view.cell_width(), view.cell_height(), target->pane.cols, target->pane.rows);
                (void)report_mouse(target->terminal, CLEARTTY_MOUSE_MOVE, 3u, cell, pointer_mods);
            }
        }
    }

    void on_focus(const gcanvas::focus_event& event) {
        if (!event.focused) {
            close_settings_menu();
            stop_tab_drag();
            stop_drag();
            stop_selection();
            stop_mouse();
            right_click_terminal = nullptr;
            close_editor();
            last_tab_click.reset();
            canvas_shortcuts_cancel(keyboard);
            handled_press.reset();
            pointer_mods = 0;
            shortcut_text.reset();
            editor_text.reset();
        }
    }

    void on_resize(const gcanvas::resize_event&) {
        pane_preview.reset();
        close_settings_menu();
        stop_tab_drag();
        stop_drag();
        stop_selection();
        stop_mouse();
        right_click_terminal = nullptr;
        last_tab_click.reset();
#ifdef _WIN32
        // Windows runs its own message loop while the user resizes a window.
        // Paint after gCanvas updates the framebuffer and logical size.
        resize_until = gcanvas::Window::now() + 0.100;
        if (tabs.count() && window->is_running()) render();
#endif
    }

    void on_click(const gcanvas::mouse_button_event& event) {
        using cleartty::TabControl;
        pointer_x = event.x;
        pointer_y = event.y;
        pointer_mods = cleartty::mouse_mods(event.mods);
        if (settings_page) {
            finish_settings(settings_page->click(event, window->get_width(), window->get_height(), &context));
            return;
        }
        if (editor.active() || !tabs.count()) return;
        if (mouse_gesture.active()) {
            /* The release belongs to the application that owns this press,
             * wherever the pointer travelled in the meantime. */
            if (event.action == gcanvas::ACTION_RELEASE && cleartty::mouse_button(event.button) == mouse_gesture.button()) {
                auto* terminal = mouse_gesture.terminal();
                mouse_gesture.track(event.x, event.y, view.cell_width(), view.cell_height());
                const auto cell = mouse_gesture.cell();
                const uint32_t button = mouse_gesture.button();
                stop_mouse();
                (void)report_mouse(terminal, CLEARTTY_MOUSE_RELEASE, button, cell,
                    cleartty::mouse_mods(event.mods));
            }
            return;
        }
        if (event.button == gcanvas::MOUSE_BUTTON_RIGHT && event.action == gcanvas::ACTION_RELEASE) {
            auto* click_terminal = std::exchange(right_click_terminal, nullptr);
            if (selection_drag || divider_drag || pointer.pressed()) return;
            if (const auto target = pane_at(event.x, event.y); target && target->terminal == click_terminal) {
                tabs.focus_pane(target->pane.pane);
                clipboard_command(ClipboardOperation::CopyOrPaste, click_terminal);
            } else if (!click_terminal && settings.config_path && bar_region().contains(event.y) &&
                event.x >= 0 && event.x < window->get_width()) show_settings_menu(event.x);
            else close_settings_menu();
            return;
        }
        if (event.button != gcanvas::MOUSE_BUTTON_LEFT) {
            /* Secondary presses reach an application that tracks the pointer;
             * the tab strip only maps primary buttons. */
            if (event.action == gcanvas::ACTION_PRESS && !settings_menu &&
                !selection_drag && !divider_drag && !pointer.pressed()) {
                if (const auto target = pane_at(event.x, event.y)) {
                    if (tabs.browsing(target->terminal)) return;
                    if (begin_mouse_report(*target, event)) tabs.focus_pane(target->pane.pane);
                    else if (event.button == gcanvas::MOUSE_BUTTON_RIGHT) right_click_terminal = target->terminal;
                }
            }
            return;
        }
        if (settings_menu) {
            const bool inside = settings_menu->contains(event.x, event.y);
            if (event.action == gcanvas::ACTION_PRESS) {
                settings_pressed = inside;
                if (inside) return;
                close_settings_menu();
            } else if (event.action == gcanvas::ACTION_RELEASE) {
                if (inside && settings_pressed) open_settings();
                else close_settings_menu();
                return;
            }
        }
        const auto hit = hit_test(event.x, event.y);
        if (event.action == gcanvas::ACTION_PRESS) {
            canvas_shortcuts_cancel(keyboard);
            right_click_terminal = nullptr;
            stop_selection();
            stop_mouse();
            if (const auto divider = divider_hit(event.x, event.y)) {
                stop_tab_drag();
                last_tab_click.reset();
                capture_pointer();
                const auto area = content_area();
                const double cell = divider->vertical ? area.column(event.x) : area.row(event.y);
                divider_drag = cleartty::DividerDrag{*divider, cell - divider->position};
                set_divider_hover(divider);
                return;
            }
            pointer.press(hit, event.x, event.y);
            if (pointer.pressed()) capture_pointer();
            if (hit.control == TabControl::None) {
                if (const auto target = pane_at(event.x, event.y)) {
                    last_tab_click.reset();
                    tabs.focus_pane(target->pane.pane);
                    if (tabs.browsing(target->terminal)) return;
                    try {
                        // Selection coordinates must refer to the grid actually shown.
                        if (!tabs.grid_ready(tabs.selected(), target->pane.pane,
                                static_cast<uint16_t>(target->pane.cols), static_cast<uint16_t>(target->pane.rows))) return;
                        /* A reported press disables the local selection for the
                         * whole gesture; Shift always keeps it local. */
                        if (begin_mouse_report(*target, event)) return;
                        const auto cell = cleartty::mouse_cell(event.x, event.y, target->bounds,
                            view.cell_width(), view.cell_height(), target->pane.cols, target->pane.rows);
                        capture_pointer();
                        selection_drag = SelectionDrag{target->terminal, target->pane, target->bounds};
                        check(canvas_terminal_begin_selection(target->terminal, cell.row, cell.col));
                    } catch (const std::exception& error) {
                        if (selection_drag) stop_selection();
                        report_error(error.what());
                    }
                }
            }
            return;
        }
        if (event.action != gcanvas::ACTION_RELEASE) return;
        if (selection_drag) {
            extend_selection(event.x, event.y, true);
            return;
        }
        if (divider_drag) {
            drag_divider(event.x, event.y);
            stop_drag();
            set_divider_hover(divider_hit(event.x, event.y));
            return;
        }
        const auto released = pointer.release(hit, event.x, event.y);
        const auto prior_click = std::exchange(last_tab_click, std::nullopt);
        release_pointer();
        if (released.source) {
            update_tab_drop(event.x, event.y, *released.source, true);
            return;
        }
        if (released.target.control == TabControl::None) return;
        if (released.target.control == TabControl::Add) new_tab();
        else {
            if (released.target.control == TabControl::Close) tabs.close(released.target.index);
            else {
                tabs.select(released.target.index);
                const TabClick current{tabs.id(tabs.selected()), gcanvas::Window::now(), event.x, event.y};
                if (prior_click && prior_click->id == current.id && current.time - prior_click->time <= 0.5 &&
                    std::abs(current.x - prior_click->x) + std::abs(current.y - prior_click->y) <= 5) {
                    open_editor();
                    return;
                }
                last_tab_click = current;
            }
            update_title();
        }
    }

    void on_scroll(const gcanvas::scroll_event& event) {
        if (settings_page) {
            settings_page->scroll(event.yoffset, window->get_height());
            return;
        }
        if (editor.active() || settings_menu || !tabs.count() || pointer.moving()) return;
        /* Trackpad deltas are fractional, so whole notches are accumulated. */
        const bool vertical = event.yoffset != 0;
        auto& pending = vertical ? wheel_notches : wheel_horizontal_notches;
        const int notches = pending.take(vertical ? event.yoffset : event.xoffset);
        if (notches == 0) return;
        /* The wheel follows the pane under the pointer, then the focused pane. */
        canvas_terminal* terminal = tabs.at(tabs.selected());
        auto cell = cleartty::MouseCell{};
        if (const auto target = pane_at(pointer_x, pointer_y)) {
            terminal = target->terminal;
            cell = cleartty::mouse_cell(pointer_x, pointer_y, target->bounds,
                view.cell_width(), view.cell_height(), target->pane.cols, target->pane.rows);
        }
        const uint32_t button = vertical ? (notches > 0 ? 0u : 1u) : (notches > 0 ? 3u : 2u);
        const int count = notches > 0 ? notches : -notches;
        /* Shift keeps the wheel local, the same override as a local selection. */
        const bool local = (pointer_mods & CLEARTTY_MOD_SHIFT) != 0u;
        const int first = local ? 0 : report_mouse(terminal, CLEARTTY_MOUSE_WHEEL, button, cell, pointer_mods);
        if (first < 0) return;
        if (first == 0) {
            /* No negotiated tracking: the wheel scrolls the retained history. */
            if (!vertical) return;
            if (const char* error = tabs.scroll(terminal,
                    static_cast<int64_t>(notches) * cleartty::wheel_rows_per_notch)) report_error(error);
            return;
        }
        for (int notch = 1; notch < count; ++notch)
            if (report_mouse(terminal, CLEARTTY_MOUSE_WHEEL, button, cell, pointer_mods) < 0) return;
    }

    void render() {
#ifdef _WIN32
        // Both the modal Win32 resize callback and the normal tick can paint
        // the same geometry. Limit only the drag preview to 30 frames/s.
        const double now = gcanvas::Window::now();
        if (now < resize_until && now < drag_paint_due) return;
        drag_paint_due = now + 1.0 / 30.0;
#endif
        const int width = window->get_width(), height = window->get_height();
        if (window->is_minimized() || width <= 0 || height <= 0) return;
        if (settings_page) {
            settings_page->draw(context, width, height, &settings_preview);
            const auto target = settings_page->input_target();
            if (target.composition_id) window->synchronize_text_input(target);
            context.draw_frame();
            context.present_frame();
        } else {
            if (settings_preview.job.valid() && !settings_preview.loading()) settings_preview.job = {};
            // Preview the destination without changing the selected tab or routing input to it.
            const size_t index = pane_preview ? pane_preview->target.drop.tab : tabs.selected();
            const auto projection = tabs.project(index, cols(), rows());
            const auto area = content_area();
            const auto region = bar_region();
            if (projection.count > 1) {
                context.set_fill_color({34, 40, 49});
                context.fill_rect(0, area.top, area.width, area.height);
            }
            if (region.height) tabs.draw_bar(context, width, region.top, region.height, pointer.hover(), tab_drop, &view, index);
            const auto pending = painted ? cleartty::SmokeCheck::None : check_mode;
            bool has_smoke_content = false;
            for (uint32_t i = 0; i < projection.count; ++i) {
                const auto& pane = projection.panes[i];
                auto* session = tabs.pane(index, pane.pane);
                const cleartty_render_state* snapshot = nullptr;
                const char* error = tabs.frame(index, pane.pane, static_cast<uint16_t>(pane.cols),
                    static_cast<uint16_t>(pane.rows), gcanvas::Window::now(), &snapshot);
                if (error) {
                    // A child can exit between a geometry change and its next
                    // snapshot. The exit pass below retires just that pane.
                    int exited = 0;
                    uint32_t code = 0;
                    check(canvas_terminal_exit(session, &exited, &code));
                    if (exited) continue;
                    check(error);
                }
                const auto bounds = area.viewport(pane, projection);
                const bool focused = i == projection.focused;
#ifdef _WIN32
                auto* history = tabs.history(index, pane.pane);
                if (history) {
                    if (auto* page = history->frame(static_cast<uint16_t>(pane.cols),
                            static_cast<uint16_t>(pane.rows), gcanvas::Window::now())) snapshot = page;
                }
                if (focused && !pane_preview) {
                    auto label = history ? history->label() : std::string{};
                    if (label != history_label) {
                        history_label = std::move(label);
                        if (history_label.empty()) update_title();
                        else window->set_title(history_label);
                    }
                }
#endif
                has_smoke_content |= view.draw(*snapshot, !smoke && focused, pending, bounds, i);
                if (focused && projection.count > 1) {
                    context.set_fill_color({119, 182, 255});
                    context.fill_rect(bounds.left, bounds.top, bounds.width, 1);
                }
            }
            if (pane_preview) pane_preview->draw(context);
            else if (divider_hover) {
                const auto dividers = tabs.dividers(cols(), rows());
                for (uint32_t i = 0; i < dividers.count; ++i) {
                    const auto& divider = dividers.items[i];
                    if (divider.node != divider_hover->node) continue;
                    context.set_fill_color({119, 182, 255});
                    if (divider.vertical) context.fill_rect(divider.position * area.cell_width + area.cell_width / 2.f - 1,
                        area.top + divider.bounds.row * area.cell_height, 2, divider.bounds.rows * area.cell_height);
                    else context.fill_rect(divider.bounds.col * area.cell_width,
                        area.top + divider.position * area.cell_height + area.cell_height / 2.f - 1,
                        divider.bounds.cols * area.cell_width, 2);
                    break;
                }
            }
            if (editor.active()) {
                const auto target = editor.draw(context, view, width, height);
                if (target.composition_id) window->synchronize_text_input(target);
            }
            if (settings_menu) settings_menu->draw(context, settings_hover);
            painted |= view.present(projection.count, pending, has_smoke_content);
        }
    }

    void reap() {
        for (size_t index = 0; index < tabs.count();) {
            const size_t tab_count = tabs.count();
            for (uint32_t slot = 0; slot < CLEARTTY_SPLIT_MAX_PANES; ++slot) {
                auto* session = tabs.pane(index, slot);
                if (!session) continue;
                int exited = 0;
                uint32_t code = 0;
                check(canvas_terminal_exit(session, &exited, &code));
                if (!exited) continue;
                pane_preview.reset();
                tab_drop.reset();
                stop_tab_drag();
                stop_drag();
                stop_mouse();
                right_click_terminal = nullptr;
                const bool editing_tab = editor.active() && index == tabs.selected();
                last_tab_click.reset();
                canvas_shortcuts_cancel(keyboard);
                stop_selection();
                tabs.close_pane(index, slot);
                if (editing_tab && tabs.count() != tab_count) close_editor();
                if (tabs.count() == 0) {
                    if (smoke && !painted)
                        throw std::runtime_error("The terminal smoke child produced no requested rendered content");
                    exit_code = static_cast<int>(code);
                    window->close();
                    return;
                }
                update_title();
                if (tabs.count() != tab_count) break;
            }
            if (tabs.count() == tab_count) ++index;
        }
    }
};

class Desktop {
public:
#ifdef _WIN32
    cleartty::WindowLaunchInbox inbox;
#endif

    int run(std::shared_ptr<LaunchSettings> launch, cleartty::SmokeCheck check_mode) {
        themes = launch->themes;
        window_limit = launch->settings.window_limit;
        (void)canvas_system_theme(&system_dark);
        windows.push_back(std::make_unique<TerminalWindow>(*this, std::move(launch), check_mode, system_dark));
        int exit_code = 0;
        while (!windows.empty()) {
            windows.front()->window->wait_events(0.016f);
            detach_pending();
            update_system_theme();
            for (auto& item : windows) item->tick();
            for (auto it = windows.begin(); it != windows.end();) {
                if ((*it)->window->is_running()) ++it;
                else {
                    exit_code = (*it)->exit_code;
                    it = windows.erase(it);
                }
            }
            open_pending();
        }
        return exit_code;
    }

    void request_window(TerminalWindow& source) {
        if (windows.size() + pending.size() >= window_limit) source.report_error("Window limit reached");
        else pending.push_back(source.launch);
    }

    void refresh_theme(TerminalWindow& source, const canvas_theme& next_theme) {
        for (auto& item : windows) {
            if (item->settings.config_path && std::string_view(item->settings.config_path) == source.settings.config_path) {
                item->theme = next_theme;
                item->apply_theme(*canvas_theme_colors(&next_theme, system_dark));
            }
        }
    }

    void clear_drop() {
        joining = false;
        for (auto& item : windows) {
            item->tab_drop.reset();
            item->pane_preview.reset();
        }
    }

    void tab_drag(TerminalWindow& source, double x, double y, size_t from, bool finish) {
        const auto drop = drop_at(source, x, y, from);
        const auto* pane = std::get_if<JoinTarget>(&drop);
        // Never reinterpret an invalidated preview as a detach, reorder or
        // join to a different shell. Motion can establish a fresh preview.
        if (finish && (joining || pane)) {
            const auto* preview = pane && pane->window->pane_preview ? &*pane->window->pane_preview : nullptr;
            if (!preview || !preview->target.matches(pane->drop, pane->window->tabs.id(pane->drop.tab)) || preview->error) {
                if (preview && preview->error) source.report_error(preview->error);
                clear_drop();
                return;
            }
        }
        clear_drop();
        if (const auto* outside = std::get_if<DetachTarget>(&drop)) {
            if (finish) pending_detach.push_back({&source, source.tabs.id(from), outside->position});
            return;
        }
        if (pane) {
            auto& destination = *pane->window;
            const auto cols = destination.cols(), rows = destination.rows();
            if (!finish) {
                cleartty_pane_rect bounds{};
                const auto* error = source.tabs.preview_join(from, destination.tabs, pane->drop, cols, rows, bounds);
                const auto projection = destination.tabs.project(pane->drop.tab, cols, rows);
                const auto box = error ? pane->bounds : destination.content_area().viewport(bounds, projection);
                destination.pane_preview = PanePreview{{pane->drop, destination.tabs.id(pane->drop.tab)}, box, error};
                joining = true;
                return;
            }
            if (const auto* error = source.tabs.join(from, destination.tabs, pane->drop, cols, rows)) {
                source.report_error(error);
                return;
            }
            destination.set_divider_hover(std::nullopt);
            if (&destination == &source) destination.update_title();
            else finish_transfer(source, destination, destination.tabs.selected());
            return;
        }
        const auto* target = std::get_if<DropTarget>(&drop);
        if (!target) return;
        auto& destination = *target->window;
        const auto before = destination.tabs.insertion_at(target->x, destination.window->get_width());
        if (!finish) {
            destination.tab_drop = before;
            return;
        }
        if (const char* error = source.tabs.transfer(from, destination.tabs, before)) {
            source.report_error(error);
            return;
        }
        if (&destination == &source) destination.update_title();
        else finish_transfer(source, destination, before);
    }

private:
    struct DropTarget { TerminalWindow* window; double x; };
    struct JoinTarget { TerminalWindow* window; cleartty::PaneDrop drop; cleartty::TerminalViewport bounds; };
    struct DetachTarget { std::optional<ScreenPoint> position; };
    struct DetachRequest { TerminalWindow* source; uint32_t tab_id; std::optional<ScreenPoint> position; };
    using TabDrop = std::variant<std::monostate, DropTarget, JoinTarget, DetachTarget>;
    std::vector<std::unique_ptr<TerminalWindow>> windows;
    std::vector<std::shared_ptr<LaunchSettings>> pending;
    std::vector<DetachRequest> pending_detach;
    bool joining = false; // Survives the destination window closing during a drag.
    std::string themes;
    uint64_t window_limit = 1;
    bool system_dark = true;
    double next_system_theme_check = 0;

    void update_system_theme() {
        const double now = gcanvas::Window::now();
        if (now < next_system_theme_check) return;
        next_system_theme_check = now + 1;
        bool dark = system_dark;
        if (!canvas_system_theme(&dark) || dark == system_dark) return;
        system_dark = dark;
        for (auto& item : windows) {
            if (item->theme.follows_system) item->apply_theme(*canvas_theme_colors(&item->theme, system_dark));
            if (item->settings_page) item->settings_page->set_system_theme(system_dark);
        }
    }

    void open(std::shared_ptr<LaunchSettings> launch) {
        if (windows.size() >= window_limit) throw std::runtime_error("Window limit reached");
        windows.push_back(std::make_unique<TerminalWindow>(*this, std::move(launch), cleartty::SmokeCheck::None, system_dark));
    }

    void launch_error(const std::exception& error) {
        std::cerr << "ClearTTY: " << error.what() << '\n';
        if (!windows.empty()) windows.back()->report_error(error.what());
    }

    void open_pending() {
        for (auto& launch : std::exchange(pending, {})) {
            try {
                if (launch->settings.config_path)
                    launch = load_launch(launch->settings.config_path, launch->directory, themes,
                        launch->directory_override);
                open(std::move(launch));
            } catch (const std::exception& error) {
                launch_error(error);
            }
        }
#ifdef _WIN32
        for (const auto& request : inbox.take()) {
            try { open(load_launch(request.config, request.directory, themes, request.directory_override)); }
            catch (const std::exception& error) { launch_error(error); }
        }
#endif
    }

    static void finish_transfer(TerminalWindow& source, TerminalWindow& destination, size_t index) {
        source.update_title();
        destination.update_title();
        destination.last_tab_click.reset();
        destination.right_click_terminal = nullptr;
        canvas_shortcuts_cancel(destination.keyboard);
        destination.restyle_tab(index, true);
        if (glfwGetPlatform() != GLFW_PLATFORM_WAYLAND) glfwFocusWindow(destination.native_window);
    }

    void detach_pending() {
        for (const auto& request : std::exchange(pending_detach, {})) {
            auto& source = *request.source; // Processed before closed windows are erased.
            if (!source.window->is_running()) continue;
            for (size_t index = 0; index < source.tabs.count(); ++index) {
                if (source.tabs.id(index) != request.tab_id) continue;
                try { detach_tab(source, index, request.position); }
                catch (const std::exception& error) { source.report_error(error.what()); }
                break;
            }
        }
    }

    void detach_tab(TerminalWindow& source, size_t index, std::optional<ScreenPoint> position) {
        if (source.tabs.count() > 1 && windows.size() >= window_limit) {
            source.report_error("Window limit reached");
            return;
        }
        windows.reserve(windows.size() + 1);
        auto destination = std::make_unique<TerminalWindow>(*this, source.launch, cleartty::SmokeCheck::None,
            system_dark, true);
        destination->theme = source.theme;
        destination->colors = source.colors;
        if (position) place_detached_window(*destination, *position);
        if (const char* error = source.tabs.transfer(index, destination->tabs, 0)) {
            source.report_error(error);
            return;
        }
        windows.push_back(std::move(destination));
        auto& detached = *windows.back();
        glfwShowWindow(detached.native_window);
        finish_transfer(source, detached, 0);
    }

    static void place_detached_window(TerminalWindow& destination, ScreenPoint point) {
        auto* window = destination.native_window;
        int width = 0, height = 0, frame_left = 0, frame_top = 0, frame_right = 0, frame_bottom = 0;
        glfwGetWindowSize(window, &width, &height);
        glfwGetWindowFrameSize(window, &frame_left, &frame_top, &frame_right, &frame_bottom);
        int x = point.x - 40;
        int y = point.y - (destination.settings.tabs_at_bottom ? height - 16 : 16);
        int count = 0;
        auto** monitors = glfwGetMonitors(&count);
        for (int i = 0; i < count; ++i) {
            const auto* mode = glfwGetVideoMode(monitors[i]);
            int left = 0, top = 0;
            glfwGetMonitorPos(monitors[i], &left, &top);
            if (!mode || point.x < left || point.y < top ||
                point.x >= left + mode->width || point.y >= top + mode->height) continue;
            int work_width = 0, work_height = 0;
            glfwGetMonitorWorkarea(monitors[i], &left, &top, &work_width, &work_height);
            left += frame_left;
            top += frame_top;
            x = std::clamp(x, left, std::max(left, left + work_width - frame_left - frame_right - width));
            y = std::clamp(y, top, std::max(top, top + work_height - frame_top - frame_bottom - height));
            break;
        }
        glfwSetWindowPos(window, x, y);
    }

    TabDrop drop_at(TerminalWindow& source, double x, double y, size_t from) {
        const auto over_window = [&](TerminalWindow& item, double local_x, double local_y) -> TabDrop {
            if (!item.window->is_running() || item.window->is_minimized() || item.settings_page ||
                item.settings_menu || item.editor.active() || local_x < 0 || local_x >= item.window->get_width())
                return {};
            if (item.bar_region().contains(local_y)) return DropTarget{&item, local_x};
            const auto index = source.tabs.join_target(from, item.tabs);
            if (!index) return {};
            const auto pane = item.pane_at(*index, local_x, local_y);
            if (!pane) return {};
            const auto& box = pane->bounds;
            const auto edge = cleartty::pane_drop_edge((local_x - box.left) / box.width, (local_y - box.top) / box.height);
            if (edge) return JoinTarget{&item, {*index, pane->pane.pane, *edge}, box};
            return {};
        };
        const auto over_source_content = [&source](double local_x, double local_y) {
            const auto bar = source.bar_region();
            constexpr int detach_distance = 32;
            return local_x >= 0 && local_x < source.window->get_width() &&
                local_y >= 0 && local_y < source.window->get_height() &&
                (local_y <= bar.top - detach_distance || local_y >= bar.top + bar.height + detach_distance);
        };
        int source_width = 0, source_height = 0;
        glfwGetWindowSize(source.native_window, &source_width, &source_height);
        const int logical_width = source.window->get_width(), logical_height = source.window->get_height();
        if (logical_width <= 0 || logical_height <= 0 || source_width <= 0 || source_height <= 0)
            return {};
        const double client_x = x * source_width / logical_width;
        const double client_y = y * source_height / logical_height;
#ifdef _WIN32
        POINT screen{static_cast<LONG>(client_x), static_cast<LONG>(client_y)};
        if (!ClientToScreen(glfwGetWin32Window(source.native_window), &screen)) return {};
        const HWND top = GetAncestor(WindowFromPoint(screen), GA_ROOT);
        const DetachTarget detached{ScreenPoint{static_cast<int>(screen.x), static_cast<int>(screen.y)}};
        for (auto& item : windows) {
            const HWND hwnd = glfwGetWin32Window(item->native_window);
            if (hwnd != top) continue;
            POINT local = screen;
            if (!ScreenToClient(hwnd, &local)) return {};
            int width = 0, height = 0;
            glfwGetWindowSize(item->native_window, &width, &height);
            if (width <= 0 || height <= 0) return {};
            const double local_x = static_cast<double>(local.x) * item->window->get_width() / width;
            const double local_y = static_cast<double>(local.y) * item->window->get_height() / height;
            auto target = over_window(*item, local_x, local_y);
            if (!std::holds_alternative<std::monostate>(target)) return target;
            if (item.get() == &source && over_source_content(local_x, local_y)) return detached;
            return {};
        }
        return detached;
#else
        auto target = over_window(source, x, y);
        if (!std::holds_alternative<std::monostate>(target)) return target;
        const bool inside = client_x >= 0 && client_x < source_width && client_y >= 0 && client_y < source_height;
        if (inside && !over_source_content(x, y)) return {};
        if (glfwGetPlatform() == GLFW_PLATFORM_WAYLAND) return DetachTarget{};
        int left = 0, top = 0;
        glfwGetWindowPos(source.native_window, &left, &top);
        const double screen_x = left + client_x, screen_y = top + client_y;
        const DetachTarget detached{ScreenPoint{static_cast<int>(screen_x), static_cast<int>(screen_y)}};
        if (inside) return detached;
        for (auto it = windows.rbegin(); it != windows.rend(); ++it) {
            auto& item = **it;
            int width = 0, height = 0;
            glfwGetWindowSize(item.native_window, &width, &height);
            if (width <= 0 || height <= 0) continue;
            glfwGetWindowPos(item.native_window, &left, &top);
            const double local_x = (screen_x - left) * item.window->get_width() / width;
            const double local_y = (screen_y - top) * item.window->get_height() / height;
            if (screen_x >= left && screen_x < left + width &&
                screen_y >= top && screen_y < top + height) return over_window(item, local_x, local_y);
        }
        return detached;
#endif
    }
};

void TerminalWindow::stop_tab_drag() {
    if (!pointer.pressed()) return;
    pointer.cancel();
    desktop.clear_drop();
    release_pointer();
}

void TerminalWindow::update_tab_drop(double x, double y, size_t source, bool finish) {
    desktop.tab_drag(*this, x, y, source, finish);
}

void TerminalWindow::new_window() {
    if (!smoke) desktop.request_window(*this);
}

void TerminalWindow::refresh_theme(const canvas_theme& next_theme) {
    desktop.refresh_theme(*this, next_theme);
}

void TerminalWindow::apply_theme(const cleartty_terminal_colors& palette) {
    colors = palette;
    for (size_t index = 0; index < tabs.count(); ++index) restyle_tab(index);
}

}

static int desktop_main(int argc, char** argv) {
    using cleartty::SmokeCheck;
    SmokeCheck smoke = SmokeCheck::None;
    const char* config_path = nullptr;
    const char* working_directory = nullptr;
    bool show_usage = false;
    // Paths are literal, including leading '@'. Everything after FONT_FILE
    // belongs to the child. Never load a launch directory's .env here.
    int font = 1;
    for (; font < argc; ++font) {
        const std::string_view arg(argv[font]);
        if (arg.empty() || arg.front() != '-') break;
        if (arg == "--") { ++font; break; }
        const auto equals = arg.find('=');
        const auto name = arg.substr(0, equals);
        if (name == "--config" || name == "--working-directory") {
            const char*& path = name == "--config" ? config_path : working_directory;
            if (equals != std::string_view::npos) path = argv[font] + equals + 1;
            else if (font + 1 < argc) path = argv[++font];
            else { show_usage = true; break; }
            continue;
        }
        SmokeCheck check;
        if (arg == "--smoke") check = SmokeCheck::Text;
        else if (arg == "--smoke-image") check = SmokeCheck::Image;
        else if (arg == "--smoke-color") check = SmokeCheck::Color;
        else if (arg == "--smoke-mtsdf") check = SmokeCheck::Mtsdf;
        else { show_usage = true; break; }
        if (smoke != SmokeCheck::None && smoke != check) { show_usage = true; break; }
        smoke = check;
    }
    const bool use_default_config = !config_path && argc == font;
    if (use_default_config) config_path = "cleartty.ini";
#ifdef _WIN32
    const bool positional = argc == font + 2;
    const char* arguments = "FONT_FILE COMMAND_LINE";
    const char* default_config_location = "beside cleartty.exe";
#else
    const bool positional = argc >= font + 2;
    const char* arguments = "FONT_FILE /absolute/program [ARG ...]";
    const char* default_config_location = "in the working directory";
#endif
    if (show_usage || !(config_path ? argc == font : positional)) {
        std::cerr << "Usage: cleartty [--smoke|--smoke-image|--smoke-color|--smoke-mtsdf] "
                     "[--working-directory DIRECTORY] [--config FILE | "
                  << arguments << "]\n"
                  << "The default configuration is cleartty.ini " << default_config_location << ".\n";
        return 2;
    }
    try {
        std::string themes;
        Desktop desktop;
#ifdef _WIN32
        std::string installed_config;
        const auto executable = cleartty::windows_executable_path();
        if (!executable.empty())
            themes = (executable.parent_path().parent_path() / "share/cleartty/themes").u8string();
        if (use_default_config) {
            if (executable.empty()) throw std::runtime_error("Could not locate cleartty.exe for the default configuration");
            installed_config = (executable.parent_path() / "cleartty.ini").u8string();
            config_path = installed_config.c_str();
        }
#endif
        std::string directory;
        if (working_directory) {
            const auto path = std::filesystem::u8path(working_directory);
            fs_stat_t info{};
            if (path.empty() || fs_stat(working_directory, &info) != 0 || !info.is_directory)
                throw std::runtime_error("--working-directory requires an existing directory");
            directory = std::filesystem::absolute(path).u8string();
        }
        std::shared_ptr<LaunchSettings> launch;
        if (config_path) {
            const auto path = std::filesystem::absolute(std::filesystem::u8path(config_path)).u8string();
#ifdef _WIN32
            if (directory.empty()) directory = std::filesystem::current_path().u8string();
            if (smoke == cleartty::SmokeCheck::None && !executable.empty() &&
                desktop.inbox.forward_or_listen(executable, {path, directory, working_directory != nullptr})) return 0;
#endif
            launch = load_launch(path, directory, themes, working_directory != nullptr);
        } else {
            launch = std::make_shared<LaunchSettings>();
            launch->directory = std::move(directory);
            auto& settings = launch->settings;
            settings.font_file = argv[font];
            settings.font_pixels = 16;
            settings.ligatures = true;
            settings.mtsdf = true;
            settings.launch.argv = argv + font + 1;
            settings.inherit_directory = true;
            settings.launch.directory = working_directory ? launch->directory.c_str() : nullptr;
            settings.tab_limit = CANVAS_DEFAULT_TAB_LIMIT;
            settings.pane_limit = CLEARTTY_SPLIT_MAX_PANES;
            settings.window_limit = CANVAS_DEFAULT_WINDOW_LIMIT;
        }
        check(canvas_terminal_setup_environment());
        return desktop.run(std::move(launch), smoke);
    } catch (const std::exception& error) {
        std::cerr << "ClearTTY: " << error.what() << '\n';
        return 1;
    }
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    try {
        std::vector<std::string> arguments(static_cast<size_t>(argc));
        std::vector<char*> pointers;
        pointers.reserve(arguments.size() + 1);
        for (size_t i = 0; i < arguments.size(); ++i) {
            const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, argv[i], -1,
                nullptr, 0, nullptr, nullptr);
            if (bytes <= 0) throw std::runtime_error("Invalid Unicode command-line argument");
            auto& argument = arguments[i];
            argument.resize(static_cast<size_t>(bytes));
            if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, argv[i], -1,
                    argument.data(), bytes, nullptr, nullptr) != bytes)
                throw std::runtime_error("Could not convert a command-line argument to UTF-8");
            argument.pop_back();
            pointers.push_back(argument.data());
        }
        pointers.push_back(nullptr);
        return desktop_main(argc, pointers.data());
    } catch (const std::exception& error) {
        std::cerr << "ClearTTY: " << error.what() << '\n';
        return 1;
    }
}
#else
int main(int argc, char** argv) {
    return desktop_main(argc, argv);
}
#endif
