#include "startup.h"
#include "tabs.hpp"
#include "clipboard.hpp"
#include "pointer.hpp"
#include "settings_menu_win32.hpp"
#include "settings_page.hpp"
#include "shortcuts.h"
#include "shortcut_text.hpp"

#include "terminal_view.hpp"
#include <cleartty/actions.h>
#include <cleartty/input.h>
#include <gcanvas/window.hpp>
#include <algorithm>
#include <bitset>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "executable_path_win32.hpp"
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
    case KEY_UP: return "\x1b[A";
    case KEY_DOWN: return "\x1b[B";
    case KEY_RIGHT: return "\x1b[C";
    case KEY_LEFT: return "\x1b[D";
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

int run(const canvas_settings& settings, canvas_shortcuts* keyboard,
        cleartty::SmokeCheck check_mode, bool shaped) {
    const bool smoke = check_mode != cleartty::SmokeCheck::None;
    gcanvas::WindowConfig config{"ClearTTY", 800, 500};
    config.visible = !smoke;
    auto window = gcanvas::Window::create(config);
    auto& context = window->create_context();
#ifdef _WIN32
    cleartty::SettingsMenuHook settings_hook;
    const bool title_menu_ready = smoke || !settings.config_path || settings_hook.attach_title_menu();
#endif
    cleartty::TerminalView view(context, settings.font_file,
        settings.font_pixels, shaped, settings.ligatures != 0, settings.configured_font,
        settings.mtsdf != 0 && !shaped);
    cleartty::Tabs tabs(settings);
    const auto bar_region = [&] {
        return cleartty::tab_bar_region(window->get_height(), !smoke, settings.tabs_at_bottom != 0);
    };
    const auto cols = [&] {
        return static_cast<uint16_t>(std::clamp(window->get_width() / view.cell_width(), 1,
            static_cast<int>(CANVAS_MAX_COLS)));
    };
    const auto rows = [&] {
        return static_cast<uint16_t>(std::clamp((window->get_height() - bar_region().height) / view.cell_height(), 1, max_rows));
    };
    const auto content_area = [&] {
        const auto region = bar_region();
        return ContentArea{window->get_width(), window->get_height() - region.height,
            settings.tabs_at_bottom ? 0 : region.height, view.cell_width(), view.cell_height()};
    };
    /* The projected pane under a window point. Separator, padding and tab-strip
     * points stay local to the window. */
    const auto pane_at = [&](double x, double y) -> std::optional<PaneTarget> {
        if (!tabs.count()) return std::nullopt;
        const auto area = content_area();
        const auto projection = tabs.project(tabs.selected(), cols(), rows());
        for (uint32_t i = 0; i < projection.count; ++i) {
            const auto& pane = projection.panes[i];
            const auto bounds = area.viewport(pane, projection);
            if (x >= bounds.left && x < bounds.left + bounds.width &&
                y >= bounds.top && y < bounds.top + bounds.height)
                return PaneTarget{tabs.pane(tabs.selected(), pane.pane), pane, bounds};
        }
        return std::nullopt;
    };
    const auto open_tab = [&] { return tabs.open(cols(), rows(), view.cell_width(), view.cell_height()); };
    const auto update_title = [&] {
        if (tabs.count()) window->set_title(tabs.title());
        else window->close();
    };
    const auto report_error = [&](const char* error) {
        if (tabs.count()) window->set_title(tabs.title() + " - " + error);
    };
    const auto new_tab = [&] {
        if (const char* error = open_tab()) window->set_title(tabs.title() + " - " + error);
        else update_title();
    };
    check(open_tab());
    update_title();
#ifdef _WIN32
    if (!title_menu_ready) report_error("Settings is available from the tab bar");
#endif

    const auto input = [&](std::string_view bytes, bool committed_text = false) {
        if (!tabs.count() || bytes.empty()) return;
        const auto send = committed_text ? canvas_terminal_commit_text : canvas_terminal_input;
        if (const char* error = send(tabs.at(tabs.selected()), bytes.data(), bytes.size()))
            window->set_title(tabs.title() + " - " + error);
    };
    cleartty::ShortcutText shortcut_text;
    cleartty::ShortcutText editor_text;
    std::bitset<gcanvas::KEY_LAST + 1> handled_press;
    cleartty::TabBarPointer pointer;
    cleartty::TabNameEditor editor;
    bool save_editor = false;
    std::optional<cleartty::DividerDrag> divider_drag;
    std::optional<cleartty_split_divider> divider_hover;
    std::optional<SelectionDrag> selection_drag;
    cleartty::MouseGesture mouse_gesture;
    cleartty::WheelNotches wheel_notches, wheel_horizontal_notches;
    double pointer_x = -1, pointer_y = -1;
    uint32_t pointer_mods = 0; /* Last observed keyboard modifiers for motion. */
    std::optional<cleartty::SettingsMenu> settings_menu;
    std::optional<cleartty::SettingsPage> settings_page;
    bool settings_hover = false;
    bool settings_pressed = false;
    struct TabClick { uint32_t id; double time, x, y; };
    std::optional<TabClick> last_tab_click;
    const bool native_capture = window->supports_pointer_capture();
    const auto set_divider_hover = [&](std::optional<cleartty_split_divider> hit) {
        if (bool(hit) != bool(divider_hover) || (hit && hit->vertical != divider_hover->vertical)) {
            const auto cursor = !hit ? gcanvas::ARROW_CURSOR :
                (hit->vertical ? gcanvas::HRESIZE_CURSOR : gcanvas::VRESIZE_CURSOR);
            window->set_cursor(cursor);
        }
        divider_hover = hit;
    };
    const auto stop_drag = [&] {
        if (divider_drag) {
            divider_drag.reset();
            if (native_capture && window->has_pointer_capture()) window->set_pointer_capture(false);
        }
        set_divider_hover(std::nullopt);
    };
    const auto release_selection = [&] {
        selection_drag.reset();
        if (native_capture && window->has_pointer_capture()) window->set_pointer_capture(false);
    };
    const auto stop_selection = [&] {
        if (!selection_drag) return;
        const char* error = canvas_terminal_end_selection(selection_drag->terminal);
        release_selection();
        if (error) report_error(error);
    };
    /* 1 = queued for the application, 0 = the negotiated modes rejected it,
     * -1 = failure already published on the title. */
    const auto report_mouse = [&](canvas_terminal* terminal, cleartty_mouse_kind kind,
            uint32_t button, cleartty::MouseCell cell, uint32_t mods) {
        bool sent = false;
        if (const char* error = canvas_terminal_mouse(terminal, static_cast<uint32_t>(kind),
                button, cell.row, cell.col, mods, &sent)) {
            report_error(error);
            return -1;
        }
        return sent ? 1 : 0;
    };
    /* The application owns a reported press until its release; every other
     * gesture keeps the pointer for the window. */
    const auto stop_mouse = [&] {
        wheel_notches.reset();
        wheel_horizontal_notches.reset();
        if (!mouse_gesture.active()) return;
        mouse_gesture.cancel();
        if (native_capture && window->has_pointer_capture()) window->set_pointer_capture(false);
    };
    const auto begin_mouse_report = [&](const PaneTarget& target, const gcanvas::mouse_button_event& event) {
        const uint32_t button = cleartty::mouse_button(event.button);
        if (button == 3u || (event.mods & gcanvas::MOUSE_MOD_SHIFT) != 0) return false;
        const auto cell = cleartty::mouse_cell(event.x, event.y, target.bounds,
            view.cell_width(), view.cell_height(), target.pane.cols, target.pane.rows);
        const int sent = report_mouse(target.terminal, CLEARTTY_MOUSE_PRESS, button, cell,
            cleartty::mouse_mods(event.mods));
        if (sent == 0) return false;
        mouse_gesture.press(target.terminal, target.bounds, target.pane.cols, target.pane.rows,
            button, cell);
        last_tab_click.reset();
        if (native_capture) window->set_pointer_capture(true);
        if (const char* error = canvas_terminal_clear_selection(target.terminal)) report_error(error);
        return true;
    };
    const auto extend_selection = [&](double x, double y, bool finish) {
        const auto& drag = *selection_drag;
        const auto cell = cleartty::mouse_cell(x, y, drag.bounds, view.cell_width(),
            view.cell_height(), drag.pane.cols, drag.pane.rows);
        bool dragging = false;
        if (const char* error = canvas_terminal_drag_selection(drag.terminal, cell.row, cell.col, finish, &dragging)) {
            stop_selection();
            report_error(error);
        } else if (!dragging) release_selection();
    };
    const auto close_editor = [&] {
        if (!editor.active()) return;
        save_editor = false;
        const auto composition = editor.composition();
        editor.close();
        if (composition) window->synchronize_text_input({});
    };
    const auto finish_editor = [&] {
        if (!save_editor) return;
        save_editor = false;
        if (const char* error = tabs.rename(tabs.selected(), editor.value())) editor.set_error(error);
        else { close_editor(); update_title(); }
    };
    const auto open_editor = [&] {
        last_tab_click.reset();
        if (editor.open(tabs.label(tabs.selected()))) return;
        window->set_title(tabs.title() + " - Could not allocate the tab name");
    };
    const auto close_settings_menu = [&] {
        settings_menu.reset();
        settings_pressed = false;
    };
    const auto show_settings_menu = [&](double x) {
        pointer.cancel();
        stop_drag();
        stop_selection();
        stop_mouse();
        last_tab_click.reset();
        canvas_shortcuts_cancel(keyboard);
        settings_menu = cleartty::SettingsMenu::at(bar_region(), window->get_width(), window->get_height(), x);
        settings_pressed = false;
        settings_hover = true;
    };
    const auto open_settings = [&] {
        close_settings_menu();
        if (settings_page || !settings.config_path) return;
        pointer.cancel();
        stop_drag();
        stop_selection();
        stop_mouse();
        close_editor();
        last_tab_click.reset();
        canvas_shortcuts_cancel(keyboard);
        try {
            settings_page.emplace(settings.config_path);
            window->set_title("ClearTTY - Settings");
        } catch (const std::exception& error) {
            report_error(error.what());
        }
    };
    const auto finish_settings = [&](cleartty::SettingsResult result) {
        if (result == cleartty::SettingsResult::Continue) return;
        settings_page.reset();
        if (result == cleartty::SettingsResult::Saved) report_error("Settings saved. Restart to apply.");
        else update_title();
    };
    const auto clipboard_command = [&](int action) {
        auto* terminal = tabs.at(tabs.selected());
        try {
            if (action == CLEARTTY_ACTION_COPY) {
                constexpr auto maximum = gcanvas::maximum_text_input_bytes;
                std::string text(maximum + 1, '\0');
                size_t length = 0;
                check(canvas_terminal_copy_selection(terminal, text.data(), text.size(), &length));
                if (length != 0) {
                    text.resize(length);
                    cleartty::write_clipboard(*window, text, maximum);
                }
            } else {
                auto text = cleartty::read_clipboard(*window, CLEARTTY_INPUT_MAX_TEXT_BYTES);
                check(canvas_terminal_paste(terminal, text.data(), text.size()));
            }
            update_title();
        } catch (const std::exception& error) {
            report_error(error.what());
        }
    };
    const auto command = [&](int action) {
        const size_t index = tabs.selected();
        pointer.cancel();
        stop_drag();
        stop_selection();
        stop_mouse();
        last_tab_click.reset();
        switch (action) {
        case CLEARTTY_ACTION_COPY: case CLEARTTY_ACTION_PASTE: clipboard_command(action); return;
        case CLEARTTY_ACTION_SCROLL_LINE_UP: case CLEARTTY_ACTION_SCROLL_LINE_DOWN:
            /* Retained history, clamped by the terminal owner. */
            if (const char* error = canvas_terminal_scroll_view(tabs.at(index),
                    cleartty::scroll_rows(static_cast<cleartty_action>(action)))) report_error(error);
            return;
        case CLEARTTY_ACTION_RENAME_TAB: open_editor(); return;
        case CLEARTTY_ACTION_NEW_TAB: new_tab(); return;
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
    };
    auto keys = window->subscribe_key_listener([&](const gcanvas::key_event& event) {
        const auto physical = static_cast<size_t>(event.key);
        canvas_key_result result{};
        pointer_mods = cleartty::mouse_mods(event.mods);
        if (event.action == gcanvas::ACTION_RELEASE) {
            if (physical < handled_press.size()) handled_press.reset(physical);
            return;
        }
        if (!tabs.count()) return;
        if (settings_page) {
            if (physical < handled_press.size()) handled_press.set(physical);
            shortcut_text.key(event, true);
            finish_settings(settings_page->key(event, window->get_height()));
            return;
        }
        if (settings_menu) {
            if (physical < handled_press.size()) handled_press.set(physical);
            shortcut_text.key(event, true);
            if (event.action == gcanvas::ACTION_PRESS) {
                if (event.key == gcanvas::KEY_ESCAPE) close_settings_menu();
                else if (event.key == gcanvas::KEY_ENTER || event.key == gcanvas::KEY_KP_ENTER) open_settings();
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
        if (!smoke && settings.config_path && event.key == gcanvas::KEY_MENU &&
            event.action == gcanvas::ACTION_PRESS) {
            show_settings_menu(0);
            return;
        }
        if (event.action == gcanvas::ACTION_PRESS) {
            const auto status = canvas_shortcuts_key(keyboard, shortcut_key(event),
                shortcut_modifiers(event), shortcut_layout_alias(event), &result);
            if (status != CLEARTTY_OK) check(cleartty_status_string(status));
            if ((pointer.pressed() || divider_drag || selection_drag) && event.key == gcanvas::KEY_ESCAPE) {
                pointer.cancel();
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
            input(key_bytes(event));
        }
    });
    auto text = window->subscribe_text_listener([&](const gcanvas::text_input_event& event) {
        if (event.kind == gcanvas::text_input_kind::CompositionStart) canvas_shortcuts_cancel(keyboard);
        const bool suppressed = shortcut_text.suppress(event);
        const bool was_editor_key = editor_text.suppress(event);
        if (settings_menu || settings_page) return;
        if (editor.active()) {
            if (!suppressed) editor.text_event(event);
        } else if (event.kind == gcanvas::text_input_kind::Commit && !suppressed && !was_editor_key) {
            input(event.text, true);
        }
    });
    auto key_complete = window->subscribe_key_input_complete_listener([&](const gcanvas::key_input_complete_event& event) {
        shortcut_text.complete(event.key_input_id);
        editor_text.complete(event.key_input_id);
    });
    const auto hit_test = [&](double x, double y) {
        return tabs.count() && bar_region().contains(y) ? tabs.hit_test(x, window->get_width()) : cleartty::TabHit{};
    };
    const auto divider_hit = [&](double x, double y) -> std::optional<cleartty_split_divider> {
        if (!tabs.count() || editor.active()) return std::nullopt;
        const auto area = content_area();
        if (x < 0 || x >= area.width || y < area.top || y >= area.top + area.height) return std::nullopt;
        return tabs.dividers(cols(), rows()).hit(area.column(x), area.row(y));
    };
    const auto drag_divider = [&](double x, double y) {
        const auto area = content_area();
        tabs.move_divider(cols(), rows(), divider_drag->divider.node,
            divider_drag->position(area.column(x), area.row(y), cols(), rows()));
    };
    auto move = window->subscribe_mouse_move_listener([&](const gcanvas::mouse_move_event& event) {
        pointer_x = event.x;
        pointer_y = event.y;
        if (settings_page) {
            settings_page->move(event.x, event.y);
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
            if (native_capture && !window->has_pointer_capture()) stop_mouse();
            else if (mouse_gesture.track(event.x, event.y, view.cell_width(), view.cell_height()))
                (void)report_mouse(mouse_gesture.terminal(), CLEARTTY_MOUSE_MOVE, mouse_gesture.button(),
                    mouse_gesture.cell(), pointer_mods);
            return;
        }
        if (divider_drag && native_capture && !window->has_pointer_capture()) stop_drag();
        if (divider_drag) {
            drag_divider(event.x, event.y);
            return;
        }
        if (selection_drag) {
            if (native_capture && !window->has_pointer_capture()) stop_selection();
            else extend_selection(event.x, event.y, false);
            return;
        }
        pointer.move(hit_test(event.x, event.y), event.x, event.y);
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
    });
    auto focus = window->subscribe_focus_listener([&](const gcanvas::focus_event& event) {
        if (!event.focused) {
            close_settings_menu();
            pointer.cancel();
            stop_drag();
            stop_selection();
            stop_mouse();
            close_editor();
            last_tab_click.reset();
            canvas_shortcuts_cancel(keyboard);
            handled_press.reset();
            shortcut_text.reset();
            editor_text.reset();
        }
    });
    auto resize = window->subscribe_resize_listener([&](const gcanvas::resize_event&) {
        close_settings_menu();
        pointer.cancel();
        stop_drag();
        stop_selection();
        stop_mouse();
        last_tab_click.reset();
    });
    auto click = window->subscribe_mouse_click_listener([&](const gcanvas::mouse_button_event& event) {
        using cleartty::TabControl;
        pointer_x = event.x;
        pointer_y = event.y;
        if (settings_page) {
            finish_settings(settings_page->click(event, window->get_width(), window->get_height()));
            return;
        }
        if (editor.active() || !tabs.count()) return;
        if (mouse_gesture.active()) {
            /* The release belongs to the application that owns this press,
             * wherever the pointer travelled in the meantime. */
            if (event.action == gcanvas::ACTION_RELEASE) {
                auto* terminal = mouse_gesture.terminal();
                const auto cell = mouse_gesture.cell();
                const uint32_t button = mouse_gesture.button();
                stop_mouse();
                (void)report_mouse(terminal, CLEARTTY_MOUSE_RELEASE, button, cell,
                    cleartty::mouse_mods(event.mods));
                return;
            }
            if (event.button == gcanvas::MOUSE_BUTTON_LEFT) return; /* One gesture. */
            stop_mouse();
        }
        if (event.button == gcanvas::MOUSE_BUTTON_RIGHT && event.action == gcanvas::ACTION_RELEASE) {
            if (settings.config_path && bar_region().contains(event.y) &&
                event.x >= 0 && event.x < window->get_width()) show_settings_menu(event.x);
            else close_settings_menu();
            return;
        }
        if (event.button != gcanvas::MOUSE_BUTTON_LEFT) {
            /* Secondary presses reach an application that tracks the pointer;
             * the tab strip only maps primary buttons. */
            if (event.action == gcanvas::ACTION_PRESS && !settings_menu) {
                if (const auto target = pane_at(event.x, event.y)) {
                    stop_selection();
                    tabs.focus_pane(target->pane.pane);
                    (void)begin_mouse_report(*target, event);
                }
            }
            return;
        }
        if (settings_menu) {
            const bool inside = settings_menu->contains(event.x, event.y);
            if (event.action == gcanvas::ACTION_PRESS) {
                settings_pressed = inside;
                if (!inside) close_settings_menu();
            } else if (event.action == gcanvas::ACTION_RELEASE) {
                if (inside && settings_pressed) open_settings();
                else close_settings_menu();
            }
            return;
        }
        const auto hit = hit_test(event.x, event.y);
        if (event.action == gcanvas::ACTION_PRESS) {
            canvas_shortcuts_cancel(keyboard);
            stop_selection();
            stop_mouse();
            if (const auto divider = divider_hit(event.x, event.y)) {
                pointer.cancel();
                last_tab_click.reset();
                if (native_capture) {
                    try { window->set_pointer_capture(true); }
                    catch (const std::exception& error) {
                        window->set_title(tabs.title() + " - " + error.what());
                        return;
                    }
                }
                const auto area = content_area();
                const double cell = divider->vertical ? area.column(event.x) : area.row(event.y);
                divider_drag = cleartty::DividerDrag{*divider, cell - divider->position};
                set_divider_hover(divider);
                return;
            }
            pointer.press(hit, event.x, event.y);
            if (hit.control == TabControl::None) {
                if (const auto target = pane_at(event.x, event.y)) {
                    last_tab_click.reset();
                    tabs.focus_pane(target->pane.pane);
                    try {
                        check(canvas_terminal_resize(target->terminal,
                            static_cast<uint16_t>(target->pane.cols), static_cast<uint16_t>(target->pane.rows)));
                        /* A reported press disables the local selection for the
                         * whole gesture; Shift always keeps it local. */
                        if (begin_mouse_report(*target, event)) return;
                        const auto cell = cleartty::mouse_cell(event.x, event.y, target->bounds,
                            view.cell_width(), view.cell_height(), target->pane.cols, target->pane.rows);
                        if (native_capture) window->set_pointer_capture(true);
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
        if (released.target.control == TabControl::None) return;
        pointer.cancel();
        if (!released.source && released.target.control == TabControl::Add) new_tab();
        else {
            if (released.source) tabs.reorder(*released.source, released.target.index);
            else if (released.target.control == TabControl::Close) tabs.close(released.target.index);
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
    });
    auto scroll = window->subscribe_scroll_listener([&](const gcanvas::scroll_event& event) {
        if (settings_page) {
            settings_page->scroll(event.yoffset, window->get_height());
            return;
        }
        if (editor.active() || settings_menu || !tabs.count()) return;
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
            if (const char* error = canvas_terminal_scroll_view(terminal,
                    static_cast<int64_t>(notches) * cleartty::wheel_rows_per_notch)) report_error(error);
            return;
        }
        for (int notch = 1; notch < count; ++notch)
            if (report_mouse(terminal, CLEARTTY_MOUSE_WHEEL, button, cell, pointer_mods) < 0) return;
    });
    const double started = gcanvas::Window::now();
    bool painted = false;
    while (window->is_running()) {
        if (smoke && gcanvas::Window::now() - started >= 10)
            throw std::runtime_error("Timed out waiting for the terminal smoke child");
        window->poll_events();
        finish_editor();
#ifdef _WIN32
        if (settings_hook.take_title_menu_request() && tabs.count()) open_settings();
#endif
        shortcut_text.reset();
        editor_text.reset();
        if (divider_drag && (window->is_minimized() || (native_capture && !window->has_pointer_capture()))) stop_drag();
        if (selection_drag && (window->is_minimized() || (native_capture && !window->has_pointer_capture()))) stop_selection();
        if (mouse_gesture.active() && (window->is_minimized() || (native_capture && !window->has_pointer_capture()))) stop_mouse();
        if (!window->is_running()) break;
        const int width = window->get_width(), height = window->get_height();
        if (settings_page && !window->is_minimized() && width > 0 && height > 0) {
            settings_page->draw(context, width, height);
            context.draw_frame();
            context.present_frame();
        } else if (!window->is_minimized() && width > 0 && height > 0) {
            const size_t index = tabs.selected();
            const auto projection = tabs.project(index, cols(), rows());
            const auto area = content_area();
            const auto region = bar_region();
            if (projection.count > 1) {
                context.set_fill_color({34, 40, 49});
                context.fill_rect(0, area.top, area.width, area.height);
            }
            if (region.height) tabs.draw_bar(context, width, region.top, region.height, pointer.hover(), pointer.moving(), &view);
            const auto pending = painted ? cleartty::SmokeCheck::None : check_mode;
            bool has_smoke_content = false;
            for (uint32_t i = 0; i < projection.count; ++i) {
                const auto& pane = projection.panes[i];
                auto* session = tabs.pane(index, pane.pane);
                const cleartty_render_state* snapshot = nullptr;
                const char* error = canvas_terminal_resize(session,
                    static_cast<uint16_t>(pane.cols), static_cast<uint16_t>(pane.rows));
                if (!error) error = canvas_terminal_snapshot(session, &snapshot);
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
                has_smoke_content |= view.draw(*snapshot, !smoke && focused, pending, bounds, i);
                if (focused && projection.count > 1) {
                    context.set_fill_color({119, 182, 255});
                    context.fill_rect(bounds.left, bounds.top, bounds.width, 1);
                }
            }
            if (divider_hover) {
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
        for (size_t index = 0; index < tabs.count();) {
            const size_t tab_count = tabs.count();
            for (uint32_t slot = 0; slot < CLEARTTY_SPLIT_MAX_PANES; ++slot) {
                auto* session = tabs.pane(index, slot);
                if (!session) continue;
                int exited = 0;
                uint32_t code = 0;
                check(canvas_terminal_exit(session, &exited, &code));
                if (!exited) continue;
                pointer.cancel();
                stop_drag();
                stop_mouse();
                const bool editing_tab = editor.active() && index == tabs.selected();
                last_tab_click.reset();
                canvas_shortcuts_cancel(keyboard);
                stop_selection();
                tabs.close_pane(index, slot);
                if (editing_tab && tabs.count() != tab_count) close_editor();
                if (tabs.count() == 0) {
                    if (smoke && !painted)
                        throw std::runtime_error("The terminal smoke child produced no requested rendered content");
                    return static_cast<int>(code);
                }
                update_title();
                if (tabs.count() != tab_count) break;
            }
            if (tabs.count() == tab_count) ++index;
        }
        window->wait_events(0.016f);
        finish_editor();
        shortcut_text.reset();
        editor_text.reset();
    }
    return 0;
}
}

static int desktop_main(int argc, char** argv) {
    cleartty::SmokeCheck smoke = cleartty::SmokeCheck::None;
    bool shaped = false;
    const char* config_path = nullptr;
    const char* working_directory = nullptr;
    int font = 1;
    for (; font < argc; ++font) {
        const std::string_view option(argv[font]);
        if (option == "--smoke") smoke = cleartty::SmokeCheck::Text;
        else if (option == "--smoke-image") smoke = cleartty::SmokeCheck::Image;
        else if (option == "--smoke-color") smoke = cleartty::SmokeCheck::Color;
        else if (option == "--smoke-mtsdf") smoke = cleartty::SmokeCheck::Mtsdf;
        else if (option == "--shaped") shaped = true;
        else if (option == "--config" && !config_path && font + 1 < argc) config_path = argv[++font];
        else if (option == "--working-directory" && !working_directory && font + 1 < argc)
            working_directory = argv[++font];
        else break;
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
    if (!(config_path ? argc == font : positional) || (smoke == cleartty::SmokeCheck::Color && !shaped && !config_path)) {
        std::cerr << "Usage: cleartty [--smoke|--smoke-image|--smoke-color|--smoke-mtsdf] [--shaped] "
                     "[--working-directory DIRECTORY] [--config FILE | "
                  << arguments << "]\n"
                  << "The default configuration is cleartty.ini " << default_config_location << ".\n";
        return 2;
    }
    try {
#ifdef _WIN32
        std::string installed_config;
        if (use_default_config) {
            const auto executable = cleartty::windows_executable_path();
            if (executable.empty()) throw std::runtime_error("Could not locate cleartty.exe for the default configuration");
            installed_config = (executable.parent_path() / "cleartty.ini").u8string();
            config_path = installed_config.c_str();
        }
#endif
        std::string launch_directory;
        if (working_directory) {
            const auto path = std::filesystem::u8path(working_directory);
            if (path.empty() || !std::filesystem::is_directory(path))
                throw std::runtime_error("--working-directory requires an existing directory");
            launch_directory = std::filesystem::absolute(path).u8string();
        }
        check(canvas_terminal_setup_environment());
        canvas_settings settings{};
        canvas_startup* loaded = nullptr;
        if (config_path) {
            if (const char* error = canvas_startup_load(config_path, &settings, &loaded)) {
                std::cerr << "ClearTTY: " << config_path << ": " << error << '\n';
                return 1;
            }
        } else {
            settings = {argv[font], 16, 1, {argv + font + 1, nullptr, nullptr, nullptr},
                CANVAS_DEFAULT_TAB_LIMIT, 0, CLEARTTY_SPLIT_MAX_PANES, nullptr, nullptr, nullptr, 0};
        }
        if (working_directory) settings.launch.directory = launch_directory.c_str();
        const std::unique_ptr<canvas_startup, decltype(&canvas_startup_close)>
            startup(loaded, canvas_startup_close);
        canvas_shortcuts* keyboard = nullptr;
        if (const auto status = canvas_shortcuts_open(settings.keybinds_path, &keyboard); status != CLEARTTY_OK) {
            std::cerr << "ClearTTY: keybindings"
                      << (settings.keybinds_path ? " " : "")
                      << (settings.keybinds_path ? settings.keybinds_path : "")
                      << ": " << cleartty_status_string(status) << '\n';
            return 1;
        }
        const std::unique_ptr<canvas_shortcuts, decltype(&canvas_shortcuts_close)>
            shortcuts(keyboard, canvas_shortcuts_close);
        return run(settings, keyboard, smoke, shaped);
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
