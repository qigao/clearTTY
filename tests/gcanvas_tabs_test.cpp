#include "tabs.hpp"
#include "pointer.hpp"
#include "settings_menu_win32.hpp"
#include "settings_page.hpp"
#include "shortcuts.h"
#include "shortcut_text.hpp"
#include "terminal_view.hpp"
#include "window_launch_win32.hpp"

#include <cleartty/actions.h>
#include <cleartty/input.h>
#include <cleartty/render_state.h>
#include <gcanvas/window.hpp>
#include <tinytest.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define GLFW_INCLUDE_NONE
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>
#endif

namespace {

canvas_settings settings{};
canvas_glyph_buffer glyph_buffer{};
std::unique_ptr<cleartty::Tabs> tabs;
std::unique_ptr<gcanvas::Window> window;
std::unique_ptr<canvas_shortcuts, decltype(&canvas_shortcuts_close)>
    shortcuts(nullptr, canvas_shortcuts_close);

canvas_key_result press(uint32_t key, uint32_t mods = 0, uint32_t layout_alias = 0) {
    canvas_key_result result{};
    check_equal(canvas_shortcuts_key(shortcuts.get(), key, mods, layout_alias, &result), CLEARTTY_OK);
    return result;
}

bool snapshot_contains(const cleartty_render_state* snapshot, std::u32string_view expected) {
    if (!snapshot) return false;
    for (uint32_t row = 0; row < snapshot->rows; ++row) {
        const auto* line = snapshot->cells + row * snapshot->cols;
        const auto* end = line + snapshot->cols;
        if (std::search(line, end, expected.begin(), expected.end(), [](const cleartty_cell& cell, char32_t codepoint) {
                return cell.codepoint == codepoint;
            }) != end) return true;
    }
    return false;
}

bool shows_text(canvas_terminal* terminal, std::u32string_view expected) {
    const cleartty_render_state* snapshot = nullptr;
    return !canvas_terminal_snapshot(terminal, &snapshot) && snapshot_contains(snapshot, expected);
}

#ifdef _WIN32
// Constructed before the storage thread, so cleanup runs after SQLite closes.
struct HistoryFixture {
    std::filesystem::path db = std::filesystem::temp_directory_path() /
        ("cleartty-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".sqlite3");
    ~HistoryFixture() {
        std::error_code ignored;
        std::filesystem::remove(db, ignored);
    }
};

bool history_shows(cleartty::History& history, std::u32string_view expected, uint16_t cols = 80) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    double now = 1;
    do {
        const auto* page = history.frame(cols, 10, now);
        if (page && page->cols == cols && snapshot_contains(page, expected)) return !page->cursor_visible;
        if (!history.active()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        now += 0.005;
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}
#endif

bool wait_for_text(canvas_terminal* terminal, std::u32string_view expected) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    do {
        if (shows_text(terminal, expected)) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}

struct SettingsFixture {
    std::filesystem::path folder = std::filesystem::temp_directory_path() /
        ("cleartty-settings-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::path path = folder / "cleartty.ini";
    static constexpr std::string_view original = "; Keep this comment\r\n[app]\r\ninclude = shell.ini\r\n"
        "[colors]\r\nforeground = \"#fedcba\"\r\n";

    SettingsFixture() {
        std::filesystem::create_directories(folder / "themes");
        write(path, original);
        write(folder / "shell.ini", "[app]\ncommand = shell\ndefault_profile = one\n[font]\nfamily = monospace\n"
            "[profile.one]\ntitle = One\ndirectory = .\ncommand = sh\n"
            "[profile.two]\ntitle = Two\ndirectory = .\ncommand = sh\n");
        write(folder / "themes" / "nord.ini", "[colors]\nbackground = \"#243b52\"\nforeground = \"#123456\"\n");
    }
    ~SettingsFixture() {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        std::filesystem::remove(folder / "shell.ini", ignored);
        std::filesystem::remove(folder / "themes" / "nord.ini", ignored);
        std::filesystem::remove(folder / "themes", ignored);
        std::filesystem::remove(folder, ignored);
    }
    static void write(const std::filesystem::path& path, std::string_view text) {
        std::ofstream file(path, std::ios::binary);
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file.write(text.data(), static_cast<std::streamsize>(text.size()));
    }
    std::string read() const {
        std::ifstream file(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }
};

/* The graphical fixtures paint a whole-screen background as their stage. */
uint32_t cell_background(canvas_terminal* terminal, uint32_t row, uint32_t col) {
    const cleartty_render_state* snapshot = nullptr;
    if (canvas_terminal_snapshot(terminal, &snapshot)) return 0u;
    if (row >= snapshot->rows || col >= snapshot->cols) return 0u;
    return snapshot->cells[static_cast<size_t>(row) * snapshot->cols + col].background;
}

bool wait_for_background(canvas_terminal* terminal, uint32_t background) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    do {
        if (cell_background(terminal, 0u, 0u) == background) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}

#ifdef _WIN32
/* Git for Windows installs bash here; CLEARTTY_TEST_BASH overrides the lookup so a
 * machine without Git Bash reports nothing instead of failing. */
std::string bash_executable() {
    if (const char* configured = std::getenv("CLEARTTY_TEST_BASH")) return configured;
    for (const char* candidate : {"C:/Program Files/Git/bin/bash.exe",
             "C:/Program Files (x86)/Git/bin/bash.exe"})
        if (std::filesystem::exists(candidate)) return candidate;
    return {};
}

/* Writes one temporary shell script and returns its path, so a shell child can be
 * launched with space-free, individually quoted arguments. */
std::filesystem::path write_script(std::string_view body) {
    static unsigned sequence = 0u;
    const auto path = std::filesystem::temp_directory_path() /
        ("cleartty-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
            "-" + std::to_string(++sequence) + ".sh");
    std::ofstream file(path, std::ios::binary);
    file.exceptions(std::ios::badbit | std::ios::failbit);
    file.write(body.data(), static_cast<std::streamsize>(body.size()));
    return path;
}
#endif

#if defined(_WIN32) && defined(CLEARTTY_PTY_CHILD_PATH)
/* Drives the exact-byte fixture: tracking may exist only after its first frame, so
 * the admitted poll press is exactly the report it admits first. Then follow the
 * ordered motion, release, middle, right and both wheel axes, its focus handshake
 * and a clean exit. */
void run_mouse_report_fixture(canvas_terminal* terminal) {
    const auto report = [&](cleartty_mouse_kind kind, uint32_t button, uint32_t row, uint32_t col) {
        bool sent = false;
        check_null(canvas_terminal_mouse(terminal, static_cast<uint32_t>(kind), button,
            row, col, 0u, &sent));
        return sent;
    };
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    bool tracked = false;
    do {
        tracked = report(CLEARTTY_MOUSE_PRESS, 0u, 0u, 0u);
        if (!tracked) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    } while (!tracked && std::chrono::steady_clock::now() < deadline);
    check_true(tracked);
    check_true(report(CLEARTTY_MOUSE_MOVE, 0u, 0u, 1u));
    check_true(report(CLEARTTY_MOUSE_RELEASE, 0u, 0u, 1u));
    check_true(report(CLEARTTY_MOUSE_PRESS, 1u, 0u, 0u));
    check_true(report(CLEARTTY_MOUSE_RELEASE, 1u, 0u, 0u));
    check_true(report(CLEARTTY_MOUSE_PRESS, 2u, 0u, 0u));
    check_true(report(CLEARTTY_MOUSE_RELEASE, 2u, 0u, 0u));
    check_true(report(CLEARTTY_MOUSE_WHEEL, 0u, 0u, 0u));
    check_true(report(CLEARTTY_MOUSE_WHEEL, 3u, 0u, 0u));
    check_true(report(CLEARTTY_MOUSE_WHEEL, 1u, 0u, 0u));
    check_true(report(CLEARTTY_MOUSE_WHEEL, 2u, 0u, 0u));
    /* The child then drops tracking and clears the screen to green. */
    check_true(wait_for_background(terminal, 0x00c800ffu));
    check_null(canvas_terminal_input(terminal, "\x1b[O\x1b[I", 6));
    check_true(wait_for_background(terminal, 0x00c8c8ffu));
    check_null(canvas_terminal_input(terminal, "n", 1));
    int exited = 0;
    uint32_t code = 1;
    const auto exit_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    do {
        check_null(canvas_terminal_exit(terminal, &exited, &code));
        if (exited) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    } while (std::chrono::steady_clock::now() < exit_deadline);
    check_equal(exited, 1);
    check_equal(code, uint32_t{0});
}
#endif

}


suite("gCanvas tabs and panes") {
    before_each() {
        settings.tab_limit = 8;
        settings.pane_limit = 3;
#ifdef _WIN32
        settings.launch.command_line = "cmd.exe /d /c exit 0";
#else
        settings.launch.command_line = "exit 0";
#endif
        tabs = std::make_unique<cleartty::Tabs>(settings);
        check_null(tabs->open(20, 4, 8, 16));
        check_null(tabs->open(20, 4, 8, 16));
    }

    after_each() {
        canvas_glyph_buffer_destroy(&glyph_buffer);
        window.reset();
        tabs.reset();
        shortcuts.reset();
    }

    it("closes only on release in the original button after a click") {
        using cleartty::TabControl;
        cleartty::TabBarPointer pointer;
        const auto close = tabs->hit_test(100, 560);
        check_true(close.control == TabControl::Close);
        pointer.press(close, 100, 16);
        check_true(pointer.release({}, 100, 60).target.control == TabControl::None);
        pointer.press(close, 100, 16);
        pointer.move({}, 100, 60);
        check_true(pointer.release(close, 100, 16).target.control == TabControl::None);
        pointer.press(close, 100, 16);
        const auto action = pointer.release(close, 101, 17);
        check_true(action.target == close);
        const auto* selected = tabs->at(tabs->selected());
        tabs->close(action.target.index);
        check_equal(tabs->count(), size_t{1});
        check_true(tabs->at(tabs->selected()) == selected);
    }

    it("moves the same session and keeps the active tab on a drag") {
        cleartty::TabBarPointer pointer;
        const auto first = tabs->hit_test(20, 560), last = tabs->hit_test(140, 560);
        const auto* original = tabs->at(first.index);
        const auto* selected = tabs->at(tabs->selected());
        pointer.press(first, 20, 16);
        pointer.move(last, 140, 16);
        check_true(pointer.moving().has_value());
        const auto action = pointer.release(last, 140, 16);
        check_true(action.source.has_value());
        tabs->reorder(*action.source, action.target.index);
        check_true(tabs->at(last.index) == original);
        check_true(tabs->at(tabs->selected()) == selected);
        pointer.press(last, 140, 16);
        pointer.cancel();
        check_true(pointer.release(first, 20, 16).target.control == cleartty::TabControl::None);
    }

    it("detaches a live split tab, inserts it into another window and leaves it in place when full") {
        auto destination_settings = settings;
        destination_settings.tab_limit = 2;
        cleartty::Tabs destination(destination_settings);
        check_null(destination.open(21, 9, 8, 16));
        const auto* existing = destination.at(0);
#ifdef _WIN32
        settings.launch.command_line = "cmd.exe /d /q /c \"set /p answer= && echo moved-ok && set /p last=\"";
#else
        settings.launch.command_line = "IFS= read -r answer; printf 'moved-ok\\n'; IFS= read -r last";
#endif
        tabs->close(tabs->selected());
        check_null(tabs->open(21, 9, 8, 16));
        const size_t source = tabs->selected();
        const auto* first = tabs->at(source);
        check_null(tabs->split(true, 21, 9, 8, 16));
        const auto* second = tabs->at(source);
        check_null(tabs->rename(source, vstr_from_cstr("Moving")));
        cleartty::Tabs detached(settings);
        check_null(tabs->transfer(source, detached, 0));
        check_equal(tabs->count(), size_t{1});
        check_equal(detached.count(), size_t{1});
        check_equal(detached.label(0), std::string("Moving"));
        check_true(detached.pane(0, 0) == first);
        check_true(detached.at(0) == second);
        check_equal(detached.project(0, 21, 9).count, uint32_t{2});
        check_equal(destination.insertion_at(20, 560), size_t{0});
        check_equal(destination.insertion_at(90, 560), size_t{1});
        check_null(detached.transfer(0, destination, 0));
        check_equal(detached.count(), size_t{0});
        check_equal(destination.selected(), size_t{0});
        check_equal(destination.label(0), std::string("Moving"));
        check_true(destination.pane(0, 0) == first);
        check_true(destination.at(0) == second);
        check_true(destination.at(1) == existing);
        check_equal(destination.project(0, 21, 9).count, uint32_t{2});
        check_null(canvas_terminal_input(destination.at(0), "next\r", 5));
        check_true(wait_for_text(destination.at(0), U"moved-ok"));
        const auto* remaining = tabs->at(0);
        check_not_null(tabs->transfer(0, destination, 1));
        check_true(tabs->at(0) == remaining);
        check_equal(destination.count(), size_t{2});
        check_null(destination.transfer(0, destination, destination.count()));
        check_true(destination.at(0) == existing);
        check_true(destination.at(1) == second);
    }

    it("routes the rename shortcut and keeps custom titles on the same tab after reordering") {
        canvas_shortcuts* keys = nullptr;
        check_equal(canvas_shortcuts_open("keybindings/gcanvas.ini", &keys), CLEARTTY_OK);
        shortcuts.reset(keys);
        check_equal(press(0x71, CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT).action, int{CLEARTTY_ACTION_RENAME_TAB});
        check_true(press('B', CLEARTTY_MOD_CONTROL).handled);
        check_equal(press(0xbc).action, int{CLEARTTY_ACTION_RENAME_TAB});

        const size_t index = tabs->selected();
        const auto* session = tabs->at(index);
        cleartty::TabNameEditor editor;
        check_true(editor.open(tabs->label(index)));
        editor.text_event({gcanvas::text_input_kind::CompositionStart, 1, {}});
        editor.text_event({gcanvas::text_input_kind::Commit, 1, u8"\u6784\u5efa"});
        editor.text_event({gcanvas::text_input_kind::CompositionEnd, 1, {}});
        check_null(tabs->rename(index, editor.value()));
        check_equal(tabs->label(index), std::string(u8"\u6784\u5efa"));

        editor.insert(vstr_from_cstr(" never saved"));
        editor.close();
        check_equal(tabs->label(index), std::string(u8"\u6784\u5efa"));
        tabs->reorder(index, 0);
        check_equal(tabs->selected(), size_t{0});
        check_true(tabs->at(0) == session);
        check_contains(tabs->title().c_str(), u8"\u6784\u5efa");
        check_null(tabs->rename(0, {}));
        check_equal(tabs->label(0), std::string("Terminal 2"));
    }

    it("edits a name at grapheme boundaries and preserves it after invalid input") {
        cleartty::TabNameEditor editor;
        check_true(editor.open("old"));
        editor.insert(vstr_from_cstr(u8"Xe\u0301Y"));
        editor.move(false);
        editor.erase(false);
        check_true(vstr_eq(editor.value(), vstr_from_cstr("XY")));
        editor.insert(vstr_from_cstr(u8"\U0001f600"));
        check_true(vstr_eq(editor.value(), vstr_from_cstr(u8"X\U0001f600Y")));
        editor.insert(vstr_from_cstr("\n"));
        check_not_null(editor.error());
        check_true(vstr_eq(editor.value(), vstr_from_cstr(u8"X\U0001f600Y")));
        editor.select_all();
        editor.insert(vstr_from_cstr("123456789012345678901234567890123"));
        check_not_null(editor.error());
        check_true(vstr_eq(editor.value(), vstr_from_cstr(u8"X\U0001f600Y")));
        editor.erase(true);
        check_true(editor.active());
        check_equal(editor.value().len, size_t{0});
    }

    it("drags nested dividers on either axis while retaining their pane sessions") {
        const auto index = tabs->selected();
        auto* left = tabs->at(index);
        check_null(tabs->split(true, 21, 9, 8, 16));
        auto* upper = tabs->at(index);
        check_null(tabs->split(false, 21, 9, 8, 16));
        auto* lower = tabs->at(index);
        const auto dividers = tabs->dividers(21, 9);
        check_equal(dividers.count, uint32_t{2});
        check_false(dividers.hit(3, 4).has_value());
        const auto vertical = dividers.hit(10.7, 4.8);
        check_true(vertical.has_value());
        check_true(vertical->vertical);
        const cleartty::DividerDrag drag{*vertical, 0.7};
        check_equal(drag.position(10.7, 4.8, 21, 9), int32_t{10});
        tabs->move_divider(21, 9, vertical->node, drag.position(14.7, 4.8, 21, 9));
        check_equal(tabs->project(index, 21, 9).panes[1].col, uint32_t{15});
        const auto horizontal = tabs->dividers(21, 9).hit(17, 4.3);
        check_true(horizontal.has_value());
        check_false(horizontal->vertical);
        const cleartty::DividerDrag lower_drag{*horizontal, 0.3};
        tabs->move_divider(21, 9, horizontal->node, lower_drag.position(17, -900, 21, 9));
        const auto projected = tabs->project(index, 21, 9);
        check_equal(projected.panes[1].rows, uint32_t{1});
        check_equal(projected.panes[2].row, uint32_t{2});
        check_true(tabs->pane(index, projected.panes[0].pane) == left);
        check_true(tabs->pane(index, projected.panes[1].pane) == upper);
        check_true(tabs->at(index) == lower);
        check_equal(tabs->dividers(2, 9).count, uint32_t{0});
        tabs->zoom_pane();
        check_equal(tabs->dividers(21, 9).count, uint32_t{0});
    }

    it("draws the tab strip at the configured edge") {
        constexpr int width = 560, height = 120;
        gcanvas::WindowConfig config{"ClearTTY tab bar test", width, height};
        config.visible = false;
        config.native_pixel_size = true;
        window = gcanvas::Window::create(config);
        auto& context = window->create_context();
        context.set_clear_color({0, 0, 0});
        for (bool bottom : {false, true}) {
            const auto region = cleartty::tab_bar_region(height, true, bottom);
            const int y = bottom ? height - 16 : 16;
            check_true(region.contains(y));
            check_false(region.contains(height - y));
            tabs->draw_bar(context, width, region.top, region.height, {}, {});
            context.draw_frame();
            const auto pixels = context.read_pixels();
            check_equal(pixels.size(), static_cast<size_t>(width * height * 4));
            const auto bar = static_cast<size_t>((y * width + 400) * 4);
            const auto content = static_cast<size_t>(((height - y) * width + 400) * 4);
            check_equal(pixels[bar], uint8_t{27});
            check_equal(pixels[content], uint8_t{0});
            context.present_frame();
        }
    }

    it("keeps the tab strip at its own size when a second window resizes") {
        constexpr int width = 320, height = 120;
        gcanvas::WindowConfig config{"ClearTTY viewport test", width, height};
        config.visible = false;
        config.native_pixel_size = true;
        window = gcanvas::Window::create(config);
        auto& context = window->create_context();
        config.width = width * 2;
        config.height = height * 2;
        auto other = gcanvas::Window::create(config);
        auto& other_context = other->create_context();

        other_context.resize_context(config.width, config.height);
        context.set_clear_color({0, 0, 0});
        const auto region = cleartty::tab_bar_region(height, true, true);
        tabs->draw_bar(context, width, region.top, region.height, {}, {});
        context.draw_frame();
        const auto pixels = context.read_pixels();
        const auto red = [&](int x, int y) { return pixels[(y * width + x) * 4]; };
        check_equal(red(260, region.top - 4), uint8_t{0});
        check_equal(red(260, region.top + 4), uint8_t{27});
        context.present_frame();
    }

    it("draws a renamed Unicode tab using the configured shaped font") {
        constexpr int width = 560, height = 120;
        gcanvas::WindowConfig config{"ClearTTY tab name test", width, height};
        config.visible = false;
        config.native_pixel_size = true;
        window = gcanvas::Window::create(config);
        auto& context = window->create_context();
        cleartty::TerminalView view(context, "tests/data/JetBrainsMonoNoNF-Regular.ttf", 16, false);
        check_null(tabs->rename(tabs->selected(), vstr_from_cstr(u8"\u03a9")));
        check_greater(view.measure_caption(u8"\u03a9"), 6.0f);
        tabs->draw_bar(context, width, 0, 32, {}, {}, &view);
        context.draw_frame();
        const auto pixels = context.read_pixels();
        check_equal(pixels.size(), static_cast<size_t>(width * height * 4));
        bool ink = false;
        for (int y = 9; y < 24; ++y) {
            for (int x = 120; x < 133; ++x) {
                const auto offset = static_cast<size_t>((y * width + x) * 4);
                ink |= pixels[offset] > 160;
            }
        }
        context.present_frame();
        check_true(ink);
    }

    it("uses the tmux prefix for splits and can still send Ctrl+B to the shell") {
        canvas_shortcuts* keys = nullptr;
        check_equal(canvas_shortcuts_open(nullptr, &keys), CLEARTTY_OK);
        shortcuts.reset(keys);
        check_equal(press('N', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT).action, int{CLEARTTY_ACTION_NEW_WINDOW});
        check_false(press('5', CLEARTTY_MOD_SHIFT).handled);
        check_true(press('B', CLEARTTY_MOD_CONTROL).handled);
        check_true(press(0x10, CLEARTTY_MOD_SHIFT).handled);
        check_equal(press('5', CLEARTTY_MOD_SHIFT).action, int{CLEARTTY_ACTION_SPLIT_VERTICAL});
        check_true(press('B', CLEARTTY_MOD_CONTROL).handled);
        check_equal(press(0xde, CLEARTTY_MOD_SHIFT).action, int{CLEARTTY_ACTION_SPLIT_HORIZONTAL});
        check_true(press('B', CLEARTTY_MOD_CONTROL).handled);
        check_equal(press('2', CLEARTTY_MOD_SHIFT, 0xde).action, int{CLEARTTY_ACTION_SPLIT_HORIZONTAL});
        check_true(press('B', CLEARTTY_MOD_CONTROL).handled);
        check_equal(press(0x25).action, int{CLEARTTY_ACTION_FOCUS_PANE_LEFT});
        check_true(press('B', CLEARTTY_MOD_CONTROL).handled);
        check_equal(press('B', CLEARTTY_MOD_CONTROL).literal, '\x02');
        check_true(press('B', CLEARTTY_MOD_CONTROL).handled);
        check_true(press(0x1b).handled);
        check_false(press('X').handled);
        check_true(press('B', CLEARTTY_MOD_CONTROL).handled);
        canvas_shortcuts_cancel(shortcuts.get());
        check_false(press('X').handled);
        check_equal(press('W', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT).action, int{CLEARTTY_ACTION_CLOSE_TAB});
    }

    it("loads the selected Salts INI prefix and aliases in place of the defaults") {
        canvas_shortcuts* keys = nullptr;
        check_equal(canvas_shortcuts_open("tests/data/gcanvas-shortcuts.ini", &keys), CLEARTTY_OK);
        shortcuts.reset(keys);
        check_false(press('B', CLEARTTY_MOD_CONTROL).handled);
        check_false(press('W', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT).handled);
        check_true(press('A', CLEARTTY_MOD_CONTROL).handled);
        check_equal(press('V').action, int{CLEARTTY_ACTION_SPLIT_VERTICAL});
        check_equal(press(0x75).action, int{CLEARTTY_ACTION_SPLIT_VERTICAL});
        check_true(press('A', CLEARTTY_MOD_CONTROL).handled);
        check_equal(press('H').action, int{CLEARTTY_ACTION_SPLIT_HORIZONTAL});
        check_equal(press('2', CLEARTTY_MOD_SHIFT, '5').action, int{CLEARTTY_ACTION_SPLIT_HORIZONTAL});
        check_true(press('A', CLEARTTY_MOD_CONTROL).handled);
        check_equal(press('A', CLEARTTY_MOD_CONTROL).literal, '\x01');
        check_true(press(0x76).handled);
    }

    it("consumes both split characters after creating the pane when gCanvas sends no scope ID") {
        using namespace gcanvas;
        canvas_shortcuts* keys = nullptr;
        check_equal(canvas_shortcuts_open(nullptr, &keys), CLEARTTY_OK);
        shortcuts.reset(keys);
        cleartty::ShortcutText text;
        const auto raw_mod = static_cast<keyboard_mod>(KEY_MOD_SHIFT);
        for (const bool vertical : {true, false}) {
            const auto slot = tabs->focused(tabs->selected());
            const char* character = vertical ? "%" : "\"";
            key_event event{vertical ? KEY_5 : KEY_APOSTROPHE, 0, ACTION_PRESS, raw_mod,
                vertical ? "5" : "'", character};
            check_true(press('B', CLEARTTY_MOD_CONTROL).handled);
            const auto result = press(vertical ? '5' : 0xde, CLEARTTY_MOD_SHIFT);
            check_true(result.handled);
            check_equal(result.action, int{vertical ? CLEARTTY_ACTION_SPLIT_VERTICAL : CLEARTTY_ACTION_SPLIT_HORIZONTAL});
            text.key(event, result.handled);
            check_null(tabs->split(vertical, 21, 9, 8, 16));
            check_not_equal(tabs->focused(tabs->selected()), slot);

            const text_input_event commit{text_input_kind::Commit, 0, character};
            check_true(text.suppress(commit));
            event.action = ACTION_REPEAT;
            text.key(event, true);
            event.action = ACTION_RELEASE;
            text.key(event, false);
            check_true(text.suppress(commit));

            event.action = ACTION_PRESS;
            text.key(event, false);
            check_false(text.suppress(commit));
        }
    }

    it("associates untagged characters in order and expires a prediction at the pump boundary") {
        using namespace gcanvas;
        cleartty::ShortcutText text;
        const key_event digit{KEY_5, 0, ACTION_PRESS, KEY_MOD_SHIFT, "5", {}};
        const text_input_event percent{text_input_kind::Commit, 0, "%"};
        text.key(digit, false);
        text.key(digit, true);
        check_false(text.suppress(percent));
        check_true(text.suppress(percent));

        text.key(digit, true);
        check_false(text.suppress({text_input_kind::Commit, 17, "%"}));
        check_true(text.suppress(percent));
        text.key(digit, true);
        check_false(text.suppress({text_input_kind::CompositionStart, 18, {}}));
        check_false(text.suppress(percent));

        text.key(digit, true);
        text.reset();
        check_false(text.suppress(percent));
        const key_event letter{KEY_C, 0, ACTION_PRESS, KEY_MOD_CAPS_LOCK, "c", "C"};
        text.key(letter, true);
        check_true(text.suppress({text_input_kind::Commit, 0, "C"}));
    }

    it("matches a tagged commit only to the consumed native key scope") {
        using namespace gcanvas;
        cleartty::ShortcutText text;
        constexpr uint64_t input_id = 42;
        const key_event key{KEY_5, 0, ACTION_PRESS, KEY_MOD_SHIFT, "5", "%", input_id};
        text.key(key, true);
        text_input_event commit{text_input_kind::Commit, 0, "%"};
        check_false(text.suppress(commit));
        commit.key_input_id = input_id + 1;
        check_false(text.suppress(commit));
        commit.key_input_id = input_id;
        check_true(text.suppress(commit));
        check_true(text.suppress(commit));
        text.complete(input_id);
        check_false(text.suppress(commit));
    }

    it("selects legacy presets and passes through actions that the desktop does not implement") {
        canvas_shortcuts* keys = nullptr;
        check_equal(canvas_shortcuts_open("keybindings/tmux.keys", &keys), CLEARTTY_OK);
        shortcuts.reset(keys);
        check_equal(press('V', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT).action, int{CLEARTTY_ACTION_PASTE});
        check_false(press('F', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT).handled);
        check_true(press('B', CLEARTTY_MOD_CONTROL).handled);
        check_equal(press('5', CLEARTTY_MOD_SHIFT).action, int{CLEARTTY_ACTION_SPLIT_VERTICAL});
        check_true(press('B', CLEARTTY_MOD_CONTROL).handled);
        const auto unsupported = press('D');
        check_true(unsupported.handled);
        check_equal(unsupported.action, int{CLEARTTY_ACTION_NONE});
    }

    it("routes configured clipboard chords and preserves plain Ctrl+C and Ctrl+V") {
        canvas_shortcuts* keys = nullptr;
        check_equal(canvas_shortcuts_open("keybindings/gcanvas.ini", &keys), CLEARTTY_OK);
        shortcuts.reset(keys);
        check_equal(press('C', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT).action, int{CLEARTTY_ACTION_COPY});
        check_equal(press('V', CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_SHIFT).action, int{CLEARTTY_ACTION_PASTE});
        check_equal(press('C', CLEARTTY_MOD_SUPER).action, int{CLEARTTY_ACTION_COPY});
        check_equal(press('V', CLEARTTY_MOD_SUPER).action, int{CLEARTTY_ACTION_PASTE});
        check_false(press('C', CLEARTTY_MOD_CONTROL).handled);
        check_false(press('V', CLEARTTY_MOD_CONTROL).handled);
    }

    it("binds the scrollback chords in the shipped table") {
        canvas_shortcuts* keys = nullptr;
        check_equal(canvas_shortcuts_open("keybindings/gcanvas.ini", &keys), CLEARTTY_OK);
        shortcuts.reset(keys);
        check_equal(press(0x26, CLEARTTY_MOD_SHIFT).action, int{CLEARTTY_ACTION_SCROLL_LINE_UP});
        check_equal(press(0x28, CLEARTTY_MOD_SHIFT).action, int{CLEARTTY_ACTION_SCROLL_LINE_DOWN});
        /* An unmodified arrow stays terminal input. */
        check_false(press(0x26).handled);
    }

    it("nests per-tab splits, preserves sessions across focus and applies the pane limit") {
        const size_t index = tabs->selected();
        const auto* original = tabs->at(index);
        check_not_null(tabs->split(true, 2, 8, 8, 16));
        check_true(tabs->at(index) == original);
        check_null(tabs->split(true, 21, 9, 8, 16));
        const auto* right = tabs->at(index);
        check_true(right != original);
        check_null(tabs->split(false, 21, 9, 8, 16));
        const auto* lower = tabs->at(index);
        check_true(lower != right && lower != original);
        auto projection = tabs->project(index, 21, 9);
        check_equal(projection.count, uint32_t{3});
        check_equal(projection.panes[1].col, uint32_t{11});
        check_equal(projection.panes[2].row, uint32_t{5});
        check_not_null(tabs->split(true, 21, 9, 8, 16));
        check_true(tabs->at(index) == lower);
        tabs->direct_pane(21, 9, false, false);
        check_true(tabs->at(index) == right);
        tabs->resize_pane(21, 9, true, false);
        check_equal(tabs->project(index, 21, 9).panes[1].col, uint32_t{10});
        tabs->equalize_panes();
        check_equal(tabs->project(index, 21, 9).panes[1].col, uint32_t{11});
        tabs->zoom_pane();
        check_equal(tabs->project(index, 21, 9).count, uint32_t{1});
        tabs->zoom_pane();
        check_equal(tabs->project(index, 2, 9).count, uint32_t{1});
        check_equal(tabs->project(index, 21, 9).count, uint32_t{3});
        tabs->cycle_pane(false);
        check_true(tabs->at(index) == lower);
        tabs->close_pane(index, tabs->focused(index));
        check_equal(tabs->project(index, 21, 9).count, uint32_t{2});
        check_true(tabs->at(index) == original);
        check_equal(tabs->project(0, 21, 9).count, uint32_t{1});
    }

    it("sends valid Unicode commits only to the focused native session and preserves its sibling on exit") {
#ifdef _WIN32
        settings.launch.command_line = "cmd.exe /d /q /c \"set /p answer= & exit /b 23\"";
#else
        settings.launch.command_line = "IFS= read -r answer; exit 23";
#endif
        tabs = std::make_unique<cleartty::Tabs>(settings);
        check_null(tabs->open(21, 9, 8, 16));
        const auto original_slot = tabs->focused(0);
        auto* original = tabs->at(0);
        check_null(tabs->split(true, 21, 9, 8, 16));
        const auto added_slot = tabs->focused(0);
        tabs->focus_pane(original_slot);
        const char invalid[] = "a\xed\xa0\x80";
        const char embedded_nul[] = "a\0b";
        const char valid[] = u8"\u4e2de\u0301\U0001f600";
        check_not_null(canvas_terminal_commit_text(tabs->at(0), invalid, sizeof(invalid) - 1));
        check_not_null(canvas_terminal_commit_text(tabs->at(0), embedded_nul, sizeof(embedded_nul) - 1));
        check_null(canvas_terminal_commit_text(tabs->at(0), valid, sizeof(valid) - 1));
        check_null(canvas_terminal_input(tabs->at(0), "\r", 1));
        uint32_t code = 0;
        int exited = 0;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
        do {
            check_null(canvas_terminal_exit(original, &exited, &code));
            if (exited) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        } while (std::chrono::steady_clock::now() < deadline);
        check_true(exited != 0);
        check_equal(code, uint32_t{23});
        tabs->close_pane(0, original_slot);
        check_equal(tabs->focused(0), added_slot);
        check_null(canvas_terminal_exit(tabs->at(0), &exited, &code));
        check_equal(exited, 0);
        tabs->close_pane(0, added_slot);
        check_equal(tabs->count(), size_t{0});
    }

    it("copies only the dragged logical selection and paints it in the snapshot") {
#ifdef _WIN32
        settings.launch.command_line = "cmd.exe /d /q /c \"echo BRAVO&echo DELTA&set /p answer=\"";
#else
        settings.launch.command_line = "printf 'BRAVO\\nDELTA\\n'; IFS= read -r answer";
#endif
        check_null(tabs->open(20, 8, 8, 16));
        auto* terminal = tabs->at(tabs->selected());
        check_true(wait_for_text(terminal, U"DELTA"));
        char text[32];
        size_t length = 0;
        check_null(canvas_terminal_copy_selection(terminal, text, sizeof(text), &length));
        check_equal(length, size_t{0});
        bool dragging = false;
        check_null(canvas_terminal_begin_selection(terminal, 0, 1));
        check_null(canvas_terminal_drag_selection(terminal, 1, 1, true, &dragging));
        check_false(dragging);
        check_null(canvas_terminal_copy_selection(terminal, text, sizeof(text), &length));
        check_equal(length, size_t{8});
        check_equal(text, "RAVO\r\nDE");
        const cleartty_render_state* snapshot = nullptr;
        check_null(canvas_terminal_snapshot(terminal, &snapshot));
        const auto colors = cleartty_terminal_colors_defaults();
        check_equal(snapshot->cells[1].background, colors.selection_background);
        check_equal(snapshot->cells[0].background, colors.background);
    }

#ifdef _WIN32
    it("pastes normalized Unicode through the real ConPTY with and without bracketed framing") {
        settings.launch.command_line = "\"" CLEARTTY_PTY_CHILD_PATH "\" --input-modes";
        check_null(tabs->open(30, 8, 8, 16));
        auto* terminal = tabs->at(tabs->selected());
        check_true(wait_for_text(terminal, U"modes-ready"));
        check_null(canvas_terminal_input(terminal, "typed", 5));
        check_true(wait_for_text(terminal, U"typed-ok"));
        check_null(canvas_terminal_key(terminal, 0x26, 0));
        check_true(wait_for_text(terminal, U"arrow-ok"));

        char escape[] = "\x1b[201~";
        char paste[] = u8"A\r\nB\u4e2d";
        check_not_null(canvas_terminal_paste(terminal, escape, sizeof(escape) - 1));
        check_null(canvas_terminal_paste(terminal, paste, sizeof(paste) - 1));
        check_true(wait_for_text(terminal, U"normal-ready"));
        check_null(canvas_terminal_key(terminal, 0x26, 0));
        char plain[] = "plain";
        check_null(canvas_terminal_paste(terminal, plain, sizeof(plain) - 1));
        check_true(wait_for_text(terminal, U"input-modes-ok"));
        check_null(canvas_terminal_input(terminal, "x", 1));
    }
#endif

    it("starts every tab and pane with the composed INI theme and recolors live panes") {
        canvas_startup* raw = nullptr;
        canvas_settings themed_settings{};
        const char* error = canvas_startup_load("tests/data/theme-startup.ini", &themed_settings, &raw);
        const std::unique_ptr<canvas_startup, decltype(&canvas_startup_close)>
            startup(raw, canvas_startup_close);
        check_null(error);
        check_true(std::filesystem::equivalent(std::filesystem::u8path(themed_settings.config_path),
            "tests/data/theme-startup.ini"));
        check_equal(themed_settings.launch.colors->palette.color1, 0xff3300ffu);
#ifdef _WIN32
        themed_settings.launch.command_line = "cmd.exe /d /q /c \"set /p answer=\"";
#else
        themed_settings.launch.command_line = "read -r answer";
#endif
        cleartty::Tabs themed(themed_settings);
        check_null(themed.open(20, 4, 8, 16));
        check_null(themed.open(20, 4, 8, 16));
        auto* initial = themed.at(0);
        auto* second = themed.at(1);
        check_null(themed.split(true, 20, 4, 8, 16));
        for (auto* terminal : {initial, second, themed.at(1)}) {
            const cleartty_render_state* snapshot = nullptr;
            check_null(canvas_terminal_snapshot(terminal, &snapshot));
            check_equal(snapshot->background_color, 0x102030ffu);
            check_equal(snapshot->cells[0].background, 0x102030ffu);
            check_equal(snapshot->cells[0].foreground, 0xf0e0d0ffu);
            auto next = *themed_settings.launch.colors;
            next.background = 0x203040ffu;
            next.foreground = 0xe0d0c0ffu;
            check_null(canvas_terminal_rebase_colors(terminal, &next));
            check_null(canvas_terminal_snapshot(terminal, &snapshot));
            check_equal(snapshot->background_color, next.background);
            check_equal(snapshot->cells[0].foreground, next.foreground);
        }
    }

    it("places the settings menu beside either tab bar and within the canvas") {
        const auto top = cleartty::SettingsMenu::at(cleartty::tab_bar_region(300, true, false), 220, 300, 200);
        const auto bottom = cleartty::SettingsMenu::at(cleartty::tab_bar_region(300, true, true), 220, 300, 200);
        check_equal(top.left + top.width, 220);
        check_true(top.contains(219, top.top));
        check_false(top.contains(220, top.top));
        check_equal(top.top, cleartty::tab_bar_region(300, true, false).height);
        check_equal(bottom.top + bottom.height, cleartty::tab_bar_region(300, true, true).top);
    }

    it("previews composed theme colors and preserves INI content across graphical saves") {
        using cleartty::Setting;
        SettingsFixture files;
        const auto path = files.path.u8string();
        cleartty::SettingsConfig settings(path.c_str());
        cleartty::SettingsConfig stale(path.c_str());
        check_equal(settings.choice(Setting::Theme).options.size(), size_t{2});
        settings.select(Setting::Theme, 1);
        settings.select(Setting::TabBar, 1);
        settings.select(Setting::Ligatures, 1);
        settings.select(Setting::Profile, 1);
        settings.select(Setting::FontSize, 5);
        check_equal(settings.preview().background, 0x243b52ffu);
        check_equal(settings.preview().foreground, 0xfedcbaffu);
        check_true(files.read() == SettingsFixture::original);
        settings.save();
        const auto saved = files.read();
        check_true(saved.compare(0, SettingsFixture::original.size(), SettingsFixture::original) == 0);
        check_contains(saved.c_str(), "theme = \"themes/nord.ini\"\r\n");
        check_contains(saved.c_str(), "default_profile = \"two\"\r\n");
        check_contains(saved.c_str(), "tab_bar_position = \"bottom\"\r\n");
        check_contains(saved.c_str(), "ligatures = \"false\"\r\n");
        stale.select(Setting::TabBar, 1);
        check_throws_as(stale.save(), std::runtime_error);
        check_equal(files.read(), saved);

        cleartty::SettingsConfig reopened(path.c_str());
        check_equal(reopened.preview().background, 0x243b52ffu);
        check_equal(reopened.choice(Setting::Profile).selected, size_t{1});
        check_equal(reopened.choice(Setting::TabBar).selected, size_t{1});
        check_equal(reopened.choice(Setting::Ligatures).selected, size_t{1});
        check_equal(reopened.choice(Setting::FontSize).selected, size_t{5});
        reopened.select(Setting::FontSize, 6);
        reopened.save();
        const auto next = files.read();
        const auto marker = next.find("; ClearTTY graphical settings");
        check_true(marker != std::string::npos);
        check_true(next.find("; ClearTTY graphical settings", marker + 1) == std::string::npos);
        check_contains(next.c_str(), "size_pt = \"16\"\r\n");
    }

    it("lets the theme picker replace a configured system pair") {
        using cleartty::Setting;
        SettingsFixture files;
        const auto path = files.path.u8string();
        SettingsFixture::write(files.path, std::string(SettingsFixture::original) +
            "\r\n[app]\r\ntheme_light = themes/nord.ini\r\ntheme_dark = themes/nord.ini\r\n");
        cleartty::SettingsConfig settings(path.c_str());
        check_equal(settings.choice(Setting::Theme).options.front().label, std::string("Follow system"));
        settings.select(Setting::Theme, 1);
        check_true(settings.changed(Setting::Theme));
        settings.save();
        const auto saved = files.read();
        check_contains(saved.c_str(), "theme = \"themes/nord.ini\"\r\n");
        check_contains(saved.c_str(), "theme_light = \"\"\r\n");
        check_contains(saved.c_str(), "theme_dark = \"\"\r\n");
        cleartty::SettingsConfig reopened(path.c_str());
        check_equal(reopened.preview().background, 0x243b52ffu);
    }

    it("restores Follow system from a fixed theme and previews both variants") {
        using cleartty::Setting;
        SettingsFixture files;
        SettingsFixture::write(files.path, std::string(SettingsFixture::original) +
            "\r\n[app]\r\ntheme = themes/nord.ini\r\n");
        const auto path = files.path.u8string();
        const auto themes = std::filesystem::absolute("themes").u8string();
        cleartty::SettingsConfig settings(path.c_str(), themes);
        const auto& choices = settings.choice(Setting::Theme).options;
        check_equal(choices[1].label, std::string("Follow system"));
        settings.select(Setting::Theme, 1);
        settings.save();
        cleartty::SettingsConfig reopened(path.c_str(), themes);
        check_true(reopened.theme().follows_system);
        reopened.set_system_theme(false);
        check_equal(reopened.preview().background, 0xfdf6e3ffu);
        reopened.set_system_theme(true);
        check_equal(reopened.preview().background, 0x1e1e2effu);
        check_equal(reopened.preview().foreground, 0xfedcbaffu);
    }

    it("changes the rendered theme preview with the keyboard and cancels without saving") {
        SettingsFixture files;
        const auto path = files.path.u8string();
        cleartty::SettingsPage settings(path.c_str());
        constexpr int width = 800, height = 500;
        gcanvas::WindowConfig config{"ClearTTY graphical settings test", width, height};
        config.visible = false;
        config.native_pixel_size = true;
        window = gcanvas::Window::create(config);
        auto& context = window->create_context();
        const auto key = [&](gcanvas::keyboard_key code) {
            gcanvas::key_event event{};
            event.key = code;
            event.action = gcanvas::ACTION_PRESS;
            return settings.key(event);
        };
        key(gcanvas::KEY_TAB);
        key(gcanvas::KEY_ENTER);
        key(gcanvas::KEY_DOWN);
        key(gcanvas::KEY_ENTER);
        settings.draw(context, width, height);
        context.draw_frame();
        const auto pixels = context.read_pixels();
        check_equal(pixels.size(), size_t{width * height * 4});
        const auto sample = static_cast<size_t>((263 * width + 450) * 4);
        check_equal(pixels[sample], uint8_t{0x24});
        check_equal(pixels[sample + 1], uint8_t{0x3b});
        check_equal(pixels[sample + 2], uint8_t{0x52});
        context.present_frame();
        check_true(key(gcanvas::KEY_ESCAPE) == cleartty::SettingsResult::Cancel);
        check_true(files.read() == SettingsFixture::original);
    }

    it("saves the theme chosen in the graphical drop-down") {
        SettingsFixture files;
        const auto path = files.path.u8string();
        cleartty::SettingsPage settings(path.c_str());
        const auto click = [&](double x, double y) {
            gcanvas::mouse_button_event event{};
            event.button = gcanvas::MOUSE_BUTTON_LEFT;
            event.x = x;
            event.y = y;
            event.action = gcanvas::ACTION_PRESS;
            settings.click(event, 800, 500);
            event.action = gcanvas::ACTION_RELEASE;
            return settings.click(event, 800, 500);
        };
        check_true(click(660, 100) == cleartty::SettingsResult::Continue);
        check_true(click(660, 172) == cleartty::SettingsResult::Continue);
        check_true(files.read() == SettingsFixture::original);
        check_true(click(730, 475) == cleartty::SettingsResult::Saved);
        check_contains(files.read().c_str(), "theme = \"themes/nord.ini\"");
    }

#ifdef _WIN32
    it("switches from an included font file to an installed family and saves fallback choices") {
        using cleartty::Setting;
        SettingsFixture files;
        SettingsFixture::write(files.folder / "shell.ini", "[app]\ncommand = cmd.exe /d\n"
            "[font]\nfile = \"C:/Windows/Fonts/consola.ttf\"\nbold_file = \"C:/Windows/Fonts/consolab.ttf\"\n"
            "fallback_families = OldClearTTYFont\n");
        const auto path = files.path.u8string();
        cleartty::SettingsConfig settings(path.c_str());
        check_contains(settings.choice(Setting::FontFamily).options[0].label.c_str(), "consola.ttf");
        settings.discover_fonts();
        const auto& primary = settings.choice(Setting::FontFamily).options;
        const auto installed = std::find_if(primary.begin(), primary.end(), [](const auto& option) {
            return option.value == "Courier New";
        });
        check_true(installed != primary.end());
        const auto& fallback = settings.choice(Setting::FontFallback).options;
        const auto simsun = std::find_if(fallback.begin(), fallback.end(), [](const auto& option) {
            return option.value == "SimSun";
        });
        const auto chosen = simsun == fallback.end() ? fallback.begin() + 1 : simsun;
        settings.select(Setting::FontFamily, static_cast<size_t>(installed - primary.begin()));
        settings.select(Setting::FontFallback, static_cast<size_t>(chosen - fallback.begin()));
        settings.save();
        const auto saved = files.read();
        check_contains(saved.c_str(), "family = \"Courier New\"");
        check_contains(saved.c_str(), "file = \"\"");
        check_contains(saved.c_str(), "bold_file = \"\"");
        const auto expected = "fallback_families = \"" + chosen->value + "\"";
        check_contains(saved.c_str(), expected.c_str());
        info("Validated the font chain with fallback %s", chosen->value.c_str());
        if (simsun != fallback.end()) {
            canvas_settings loaded{};
            canvas_startup* raw = nullptr;
            check_null(canvas_startup_load(path.c_str(), &loaded, &raw));
            const std::unique_ptr<canvas_startup, decltype(&canvas_startup_close)>
                startup(raw, canvas_startup_close);
            canvas_atlas_set atlas{};
            check_null(canvas_font_atlases(loaded.configured_font, &atlas));
            std::array<cleartty_cell, 2> cells{};
            cells[0].codepoint = 0x4e2d;
            cells[0].width = 2;
            cells[0].foreground = 0xffffffffu;
            cells[1].flags = CLEARTTY_CELL_CONTINUATION;
            cleartty_render_state snapshot{};
            snapshot.rows = 1;
            snapshot.cols = 2;
            snapshot.cells = cells.data();
            unsigned glyphs = 0;
            const auto count = [](void* target, const canvas_glyph* glyph) {
                if (glyph->width && glyph->height) ++*static_cast<unsigned*>(target);
                return 1;
            };
            check_null(canvas_font_draw(loaded.configured_font, &atlas, &snapshot, &glyph_buffer,
                loaded.mtsdf, count, &glyphs));
            check_true(glyphs != 0);
        }
        cleartty::SettingsConfig reopened(path.c_str());
        check_equal(reopened.choice(Setting::FontFamily).options[0].value, std::string("Courier New"));
        check_equal(reopened.choice(Setting::FontFallback).options[0].value, chosen->value);
        reopened.select(Setting::FontSize, 5);
        reopened.save();
        check_contains(files.read().c_str(), "bold_file = \"\"");
    }

    it("adds Settings to the native window menu and defers its command to the window loop") {
        gcanvas::WindowConfig config{"ClearTTY settings test", 160, 120};
        config.visible = false;
        window = gcanvas::Window::create(config);
        window->create_context();
        const auto hwnd = glfwGetWin32Window(cleartty::desktop_window(*window));
        check_not_null(hwnd);
        const auto menu = GetSystemMenu(hwnd, FALSE);
        check_not_null(menu);
        const int count = GetMenuItemCount(menu);
        UINT command = 0;
        {
            cleartty::SettingsMenuHook settings;
            check_true(settings.attach_title_menu(cleartty::desktop_window(*window)));
            check_equal(GetMenuItemCount(menu), count + 1);
            for (int position = 0; position < count + 1; ++position) {
                wchar_t label[64]{};
                if (GetMenuStringW(menu, position, label, 64, MF_BYPOSITION) && std::wstring_view(label) == L"Settings...") {
                    command = GetMenuItemID(menu, position);
                    break;
                }
            }
            check_true(command != 0);
            check_false(settings.take_title_menu_request());
            SendMessageW(hwnd, WM_SYSCOMMAND, command, 0);
            check_true(settings.take_title_menu_request());
            check_false(settings.take_title_menu_request());
        }
        check_equal(GetMenuItemCount(menu), count);
    }
#endif

    it("composes distinct terminal backgrounds with independent clips in a single frame") {
        constexpr int width = 160, height = 120;
        gcanvas::WindowConfig config{"ClearTTY pane render test", width, height};
        config.visible = false;
        config.native_pixel_size = true;
        window = gcanvas::Window::create(config);
        auto& context = window->create_context();
        context.set_clear_color({0, 0, 0});
        cleartty::TerminalView view(context, "tests/data/JetBrainsMonoNoNF-Regular.ttf", 16, false);
        std::array<cleartty_cell, 8> cells{};
        for (auto& cell : cells) cell.background = 0xc02030ffu;
        cleartty_render_state first{};
        first.rows = 2;
        first.cols = 4;
        first.cells = cells.data();
        first.cursor_visible = true;
        first.cursor_color = 0x27bb66ffu;
        auto other_cells = cells;
        for (auto& cell : other_cells) cell.background = 0x2040c0ffu;
        auto second = first;
        second.cells = other_cells.data();
        using cleartty::SmokeCheck;
        view.draw(first, true, SmokeCheck::None, {12, 8, 5, view.cell_height() + 2}, 0);
        view.draw(second, false, SmokeCheck::None, {64, 35, 5, 5}, 1);
        context.draw_frame();
        // Readback is bottom-up in the native pixel viewport.
        const auto pixels = context.read_pixels();
        check_equal(pixels.size(), static_cast<size_t>(width * height * 4));
        const auto red_at = [&](int x, int y) { return pixels[static_cast<size_t>((y * width + x) * 4)]; };
        check_equal(red_at(13, 9), uint8_t{0xc0});
        check_equal(red_at(13, 8 + view.cell_height() - 1), uint8_t{0x27});
        check_equal(red_at(65, 36), uint8_t{0x20});
        check_equal(red_at(18, 9), uint8_t{0});
        check_equal(red_at(67, 42), uint8_t{0});
        context.present_frame();
    }

    it("blends shaped glyph coverage between texels at 125 percent DPI") {
        constexpr int origin = 8;
        constexpr float dpi = 1.25f;
        gcanvas::WindowConfig config{"ClearTTY glyph coverage test", 160, 120};
        config.visible = false;
        config.native_pixel_size = true;
        window = gcanvas::Window::create(config);
        auto& context = window->create_context();
        const int width = context.get_width(), height = context.get_height();
        context.set_clear_color({0, 0, 0});

        cleartty_font* raw = nullptr;
        check_null(canvas_font_open("tests/data/JetBrainsMonoNoNF-Regular.ttf", 16, true, &raw));
        const std::unique_ptr<cleartty_font, decltype(&canvas_font_close)> font(raw, canvas_font_close);
        canvas_atlas_set atlas{};
        check_null(canvas_font_atlases(font.get(), &atlas));

        cleartty_cell cell{};
        cell.codepoint = 'A';
        cell.width = 1;
        cell.foreground = 0xffffffffu;
        cell.background = 0x000000ffu;
        cleartty_render_state snapshot{};
        snapshot.rows = snapshot.cols = 1;
        snapshot.cells = &cell;
        canvas_glyph glyph{};
        const auto record = [](void* target, const canvas_glyph* source) {
            *static_cast<canvas_glyph*>(target) = *source;
            return 1;
        };
        check_null(canvas_font_draw(font.get(), &atlas, &snapshot, &glyph_buffer, 0, record, &glyph));
        check_true(glyph.width > 1 && glyph.height > 1);
        check_equal(glyph.width, glyph.atlas_width);
        check_equal(glyph.height, glyph.atlas_height);
        const auto& mask = atlas.slots[glyph.atlas];
        check_equal(mask.channels, 1);

        auto metrics = context.metrics();
        metrics.dpi_scale = dpi;
        context.set_metrics(metrics);
        cleartty::TerminalView view(context, nullptr, 16, true, font.get(), false);
        view.draw(snapshot, false, cleartty::SmokeCheck::None,
            {origin, origin, view.cell_width(), view.cell_height()}, 0);
        context.draw_frame();
        const auto pixels = context.read_pixels();
        check_equal(pixels.size(), static_cast<size_t>(width * height * 4));
        const auto coverage = [&](int x, int y) {
            return static_cast<float>(mask.pixels[static_cast<size_t>(glyph.atlas_y + y) * mask.width + glyph.atlas_x + x]);
        };
        int worst_error = 0, difference_from_nearest = 0;
        bool antialiased = false;
        for (int y = 0; y < height; ++y) {
            const float sy = (static_cast<float>(y) + 0.5f) / dpi - origin - glyph.y - 0.5f;
            if (sy < 0 || sy >= static_cast<float>(glyph.atlas_height - 1)) continue;
            const int iy = static_cast<int>(sy);
            const float fy = sy - iy;
            for (int x = 0; x < width; ++x) {
                const float sx = (static_cast<float>(x) + 0.5f) / dpi - origin - glyph.x - 0.5f;
                if (sx < 0 || sx >= static_cast<float>(glyph.atlas_width - 1)) continue;
                const int ix = static_cast<int>(sx);
                const float fx = sx - ix;
                const float top = (1.0f - fx) * coverage(ix, iy) + fx * coverage(ix + 1, iy);
                const float bottom = (1.0f - fx) * coverage(ix, iy + 1) + fx * coverage(ix + 1, iy + 1);
                const int linear = static_cast<int>(std::lround((1.0f - fy) * top + fy * bottom));
                const int nearest = static_cast<int>(coverage(ix + (fx >= 0.5f), iy + (fy >= 0.5f)));
                const int actual = pixels[static_cast<size_t>((y * width + x) * 4)];
                antialiased |= nearest > 0 && nearest < 255;
                worst_error = std::max(worst_error, std::abs(actual - linear));
                difference_from_nearest = std::max(difference_from_nearest, std::abs(nearest - linear));
            }
        }
        context.present_frame();
        check_true(antialiased);
        check_greater(difference_from_nearest, 25);
        check_less_equal(worst_error, 3);
    }

    it("keeps reverse-video text visible in both terminal text paths") {
        gcanvas::WindowConfig config{"ClearTTY reverse video test", 160, 120};
        config.visible = false;
        config.native_pixel_size = true;
        window = gcanvas::Window::create(config);
        auto& context = window->create_context();
        cleartty_cell cell{};
        cell.codepoint = 'W';
        cell.width = 1;
        cell.attrs = CLEARTTY_ATTR_INVERSE;
        cell.foreground = 0xf0e0d0ffu;
        cell.background = 0x102030ffu;
        cleartty_render_state snapshot{};
        snapshot.rows = snapshot.cols = 1;
        snapshot.cells = &cell;
        snapshot.background_color = cell.background;

        for (bool mtsdf : {false, true}) {
            cleartty::TerminalView view(context, "tests/data/JetBrainsMonoNoNF-Regular.ttf", 16, true, nullptr, mtsdf);
            view.draw(snapshot, false, cleartty::SmokeCheck::None, {0, 0, view.cell_width(), view.cell_height()}, 0);
            context.draw_frame();
            const auto pixels = context.read_pixels();
            const int width = context.get_width(), height = context.get_height();
            check_equal(pixels[0], uint8_t{0xf0});
            bool dark_ink = false;
            for (int y = 1; y < view.cell_height(); ++y) {
                for (int x = 1; x < view.cell_width(); ++x) {
                    const auto offset = static_cast<size_t>((y * width + x) * 4);
                    dark_ink |= pixels[offset] < 100;
                }
            }
            check_true(dark_ink);
            context.present_frame();
        }
    }

#ifdef _WIN32
    it("draws Chinese alongside Latin text with the installed font settings") {
        if (!std::filesystem::exists("C:/Windows/Fonts/simsun.ttc")) return;
        SettingsFixture files;
        SettingsFixture::write(files.path, "[app]\ncommand = cmd.exe /d\n"
            "[font]\nfamily = Consolas\nfallback_families = SimSun\nmtsdf = true\n"
            "bold_file = C:/Windows/Fonts/consolab.ttf\nitalic_file = C:/Windows/Fonts/consolai.ttf\n"
            "bold_italic_file = C:/Windows/Fonts/consolaz.ttf\n");
        canvas_settings loaded{};
        canvas_startup* raw = nullptr;
        check_null(canvas_startup_load(files.path.u8string().c_str(), &loaded, &raw));
        const std::unique_ptr<canvas_startup, decltype(&canvas_startup_close)> startup(raw, canvas_startup_close);
        gcanvas::WindowConfig config{"ClearTTY CJK glyph test", 160, 120};
        config.visible = false;
        config.native_pixel_size = true;
        window = gcanvas::Window::create(config);
        auto& context = window->create_context();
        std::array<cleartty_cell, 6> cells{};
        for (auto& cell : cells) {
            cell.foreground = 0xffffffffu;
            cell.background = 0x000000ffu;
            cell.width = 1;
        }
        cells[0].codepoint = 'A';
        cells[1].codepoint = 0x4e2d;
        cells[1].width = 2;
        cells[2].flags = CLEARTTY_CELL_CONTINUATION;
        cells[3].codepoint = 0x6587;
        cells[3].width = 2;
        cells[3].attrs = CLEARTTY_ATTR_BOLD;
        cells[4].flags = CLEARTTY_CELL_CONTINUATION;
        cells[5].codepoint = 0x00e9;
        cleartty_render_state snapshot{};
        snapshot.rows = 1;
        snapshot.cols = static_cast<uint32_t>(cells.size());
        snapshot.cells = cells.data();
        snapshot.background_color = 0x000000ffu;
        for (bool mtsdf : {false, true}) {
            cleartty::TerminalView view(context, nullptr, loaded.font_pixels, true,
                loaded.configured_font, mtsdf);
            std::unique_ptr<gcanvas::Window> other;
            if (mtsdf) {
                other = gcanvas::Window::create(config);
                other->create_context().present_frame();
            }
            const int cell_width = view.cell_width(), cell_height = view.cell_height();
            view.draw(snapshot, false, cleartty::SmokeCheck::None, {0, 0, cell_width * 6, cell_height}, 0);
            context.draw_frame();
            const auto pixels = context.read_pixels();
            for (const auto span : {std::pair{0,1}, std::pair{1,3}, std::pair{3,5}, std::pair{5,6}}) {
                bool ink = false;
                for (int y = 0; y < cell_height; ++y) {
                    for (int x = span.first * cell_width; x < span.second * cell_width; ++x) {
                        const auto offset = static_cast<size_t>((y *
                            context.get_width() + x) * 4);
                        ink |= pixels[offset] > 48;
                    }
                }
                info("MTSDF=%d, column=%d", static_cast<int>(mtsdf), span.first);
                check_true(ink);
            }
            context.present_frame();
        }
    }
#endif
}
#ifdef _WIN32
suite("Windows launch handoff") {
    it("shares an executable and opens a separate inbox after its file is replaced") {
        SettingsFixture files;
        const auto executable = files.path;
        cleartty::WindowLaunchInbox original, repeated, updated, updated_repeated;
        cleartty::WindowLaunch request{"first.ini", "test folder", true};
        check_false(original.forward_or_listen(executable, request));
        check_true(repeated.forward_or_listen(executable, request));
        auto pending = original.take();
        check_equal(pending.size(), size_t{1});
        check_equal(pending.front().config, request.config);
        check_equal(pending.front().directory, request.directory);
        check_true(pending.front().directory_override);

        const auto replacement = files.folder / "shell.ini";
        SettingsFixture::write(replacement, files.read());
        std::filesystem::last_write_time(replacement, std::filesystem::last_write_time(executable));
        check_true(MoveFileExW(replacement.c_str(), executable.c_str(), MOVEFILE_REPLACE_EXISTING) != 0);

        request.config = "updated.ini";
        check_false(updated.forward_or_listen(executable, request));
        check_true(updated_repeated.forward_or_listen(executable, request));
        check_true(original.take().empty());
        pending = updated.take();
        check_equal(pending.size(), size_t{1});
        check_equal(pending.front().config, request.config);
    }
}
#endif

suite("gCanvas pointer routing") {
    it("maps a window point to a clamped pane cell") {
        const cleartty::TerminalViewport viewport{24, 30, 160, 64};
        check_true(cleartty::mouse_cell(24, 30, viewport, 8, 16, 20, 4) == (cleartty::MouseCell{0, 0}));
        check_true(cleartty::mouse_cell(24 + 8 * 3 + 7, 30 + 16 * 2 + 15, viewport, 8, 16, 20, 4) ==
            (cleartty::MouseCell{2, 3}));
        /* Padding, separators and captured drags clamp to an edge cell. */
        check_true(cleartty::mouse_cell(-40, -40, viewport, 8, 16, 20, 4) == (cleartty::MouseCell{0, 0}));
        check_true(cleartty::mouse_cell(1000, 1000, viewport, 8, 16, 20, 4) == (cleartty::MouseCell{3, 19}));
        check_true(cleartty::mouse_cell(24, 30, viewport, 0, 0, 20, 4) == (cleartty::MouseCell{0, 0}));
        check_true(cleartty::mouse_cell(24, 30, viewport, 8, 16, 0, 0) == (cleartty::MouseCell{0, 0}));
    }

    it("translates only the xterm button and modifier bits") {
        check_equal(cleartty::mouse_button(gcanvas::MOUSE_BUTTON_LEFT), uint32_t{0});
        check_equal(cleartty::mouse_button(gcanvas::MOUSE_BUTTON_MIDDL), uint32_t{1});
        check_equal(cleartty::mouse_button(gcanvas::MOUSE_BUTTON_RIGHT), uint32_t{2});
        check_equal(cleartty::mouse_button(gcanvas::MOUSE_BUTTON_4), uint32_t{3});
        check_equal(cleartty::mouse_button(gcanvas::MOUSE_BUTTON_UNDEFINED), uint32_t{3});
        check_equal(cleartty::mouse_mods(gcanvas::MOUSE_MOD_SHIFT | gcanvas::MOUSE_MOD_ALT |
                gcanvas::MOUSE_MOD_CONTROL | gcanvas::MOUSE_MOD_SUPER | gcanvas::MOUSE_MOD_CAPS_LOCK),
            uint32_t{CLEARTTY_MOD_SHIFT | CLEARTTY_MOD_ALT | CLEARTTY_MOD_CONTROL});
        check_equal(cleartty::mouse_mods(gcanvas::MOUSE_MOD_SUPER), uint32_t{0});
    }

    it("accumulates fractional wheel deltas into whole notches") {
        cleartty::WheelNotches wheel;
        check_equal(wheel.take(0.4), 0);
        check_equal(wheel.take(0.4), 0);
        check_equal(wheel.take(0.4), 1);
        /* One pending fraction survives in both directions. */
        check_equal(wheel.take(-1.2), -1);
        check_equal(wheel.take(-0.9), 0);
        check_equal(wheel.take(-0.2), -1);
        wheel.reset();
        check_equal(wheel.take(-0.7), 0);
    }

    it("keeps a reported press inside its pane until the release") {
        int marker = 0;
        /* The gesture borrows the terminal only as an identity. */
        auto* identity = reinterpret_cast<canvas_terminal*>(&marker);
        cleartty::MouseGesture gesture;
        const cleartty::TerminalViewport viewport{16, 20, 80, 48};
        check_false(gesture.active());
        check_false(gesture.track(16, 20, 8, 16));
        gesture.press(identity, viewport, 10, 3, 0, cleartty::MouseCell{1, 2});
        check_true(gesture.active());
        check_true(gesture.terminal() == identity);
        check_equal(gesture.button(), uint32_t{0});
        check_true(gesture.cell() == (cleartty::MouseCell{1, 2}));
        check_false(gesture.track(16 + 8 * 2 + 3, 20 + 16 * 1 + 5, 8, 16));
        check_true(gesture.track(16 + 8 * 2 + 9, 20 + 16 * 1 + 5, 8, 16));
        check_equal(gesture.cell().col, uint32_t{3});
        check_true(gesture.track(1000, -10, 8, 16));
        check_true(gesture.cell() == (cleartty::MouseCell{0, 9}));
        gesture.cancel();
        check_false(gesture.active());
        check_false(gesture.track(16, 20, 8, 16));
    }

    it("maps only the two line-scroll actions to history rows") {
        check_equal(cleartty::scroll_rows(CLEARTTY_ACTION_SCROLL_LINE_UP), int64_t{1});
        check_equal(cleartty::scroll_rows(CLEARTTY_ACTION_SCROLL_LINE_DOWN), int64_t{-1});
        check_equal(cleartty::scroll_rows(CLEARTTY_ACTION_COPY), int64_t{0});
        check_equal(cleartty::scroll_rows(CLEARTTY_ACTION_NONE), int64_t{0});
    }
};
suite("gCanvas terminal scrollback") {
    before_each() {
        settings = canvas_settings{};
        settings.tab_limit = 8;
        settings.pane_limit = 3;
#ifdef _WIN32
        settings.launch.command_line = "cmd.exe /d /q /c \"echo L1&echo L2&echo L3&echo L4"
            "&echo L5&echo L6&echo L7&echo L8&set /p answer=\"";
#else
        settings.launch.command_line = "printf 'L1\\nL2\\nL3\\nL4\\nL5\\nL6\\nL7\\nL8\\n'; IFS= read -r answer";
#endif
        tabs.reset();
        tabs = std::make_unique<cleartty::Tabs>(settings);
    }

    after_each() {
        tabs.reset();
    }

    it("keeps the published grid during a resize burst and transfers the pending pane") {
        check_null(tabs->open(20, 4, 8, 16));
        auto* terminal = tabs->at(0);
        check_true(wait_for_text(terminal, U"L8"));
        const cleartty_render_state* frame = nullptr;
        check_null(tabs->frame(0, 0, 40, 8, 0, &frame));
        check_null(tabs->frame(0, 0, 48, 9, 0.06, &frame));
        check_null(tabs->frame(0, 0, 48, 9, 0.14, &frame));
        check_equal(frame->cols, 20u);
        check_null(tabs->frame(0, 0, 48, 9, 0.18, &frame));
        cleartty::Tabs detached(settings);
        check_null(tabs->transfer(0, detached, 0));
        check_true(detached.at(0) == terminal);
        for (int i = 0; i < 400 && frame->cols != 48; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            check_null(detached.frame(0, 0, 48, 9, 1, &frame));
        }
        check_equal(frame->cols, 48u);
        check_equal(frame->rows, 9u);
        check_null(detached.frame(0, 0, 30, 5, 2, &frame));
        check_null(detached.frame(0, 0, 30, 5, 3, &frame));
        detached.close(0);
    }

#ifdef _WIN32
    it("pages a large archive in both directions, reflows and isolates completed sessions") {
        static HistoryFixture fixture;
        check_equal(_wputenv_s(L"CLEARTTY_HISTORY_DB", fixture.db.c_str()), 0);
        auto long_session = cleartty::History::open();
        auto writer = cleartty::History::open();
        check_true(writer != nullptr);
        const auto* sink = writer->sink();
        for (int i = 0; i < 200000; ++i) {
            auto value = "row-" + std::to_string(i) + "\n";
            sink->append(sink->context, value.data(), value.size());
        }
        writer->frame(80, 10, 0);
        writer->scroll(1);
        check_true(history_shows(*writer, U"row-199999"));
        check_false(snapshot_contains(writer->frame(80, 10, 1), U"row-199989"));
        writer->scroll(1);
        check_true(history_shows(*writer, U"row-199989"));
        check_true(snapshot_contains(writer->frame(80, 10, 1), U"row-199998"));
        check_false(snapshot_contains(writer->frame(80, 10, 1), U"row-199999"));
        writer->scroll(-1);
        check_true(history_shows(*writer, U"row-199999"));
        check_true(history_shows(*writer, U"row-199999", 40));
        writer->leave();
        check_false(writer->active());
        // Abandon an in-flight read and queue more output. The old page
        // must never replace the result of the next request.
        writer->scroll(1);
        check_true(writer->active());
        writer->leave();
        constexpr std::string_view tail = "after-reopen\n";
        sink->append(sink->context, tail.data(), tail.size());
        writer->scroll(1);
        check_true(history_shows(*writer, U"after-reopen", 40));
        writer->leave();
        writer->scroll(1);
        writer.reset(); // The worker may still own the suspended page.
        {
            cleartty::Tabs second(settings, true);
            check_null(second.open(20, 4, 8, 16));
            check_true(wait_for_text(second.at(0), U"L8"));
        }
        auto reader = cleartty::History::open();
        reader->frame(80, 10, 0);
        reader->previous();
        check_true(history_shows(*reader, U"L8"));
        check_false(snapshot_contains(reader->frame(80, 10, 1), U"row-199999"));
        reader->previous();
        check_true(history_shows(*reader, U"after-reopen"));
        check_true(snapshot_contains(reader->frame(80, 10, 1), U"row-199999"));
        // A session that started first but ended last is the latest archive.
        reader->leave();
        constexpr std::string_view output = u8"\u5f52\u6863\nclosed-last\n";
        long_session->sink()->append(long_session->sink()->context, output.data(), output.size());
        long_session.reset();
        reader->previous();
        check_true(history_shows(*reader, U"closed-last"));
        check_true(snapshot_contains(reader->frame(80, 10, 1), U"\u5f52"));
        reader->previous();
        check_true(history_shows(*reader, U"L8"));
        reader->scroll(1);
        reader->leave();
        check_false(reader->active());
        check_equal(_wputenv_s(L"CLEARTTY_HISTORY_DB", L""), 0);
    }
#endif

    /* Eight lines in a four-row pane: the first half is retained history, so a
     * scrolled viewport proves the view mapping reaches the rendered snapshot. */
    it("scrolls retained lines into the viewport and back to the live bottom") {
        check_null(tabs->open(20, 4, 8, 16));
        auto* terminal = tabs->at(tabs->selected());
        check_true(wait_for_text(terminal, U"L8"));
        check_false(shows_text(terminal, U"L1"));
        check_null(canvas_terminal_scroll_view(terminal, 64)); /* Clamped at the oldest row. */
        check_true(shows_text(terminal, U"L1"));
        check_false(shows_text(terminal, U"L8"));
        check_null(canvas_terminal_scroll_view(terminal, -64)); /* Back to the live bottom. */
        check_true(shows_text(terminal, U"L8"));
        check_false(shows_text(terminal, U"L1"));
    }
};

#if defined(_WIN32) && defined(CLEARTTY_PTY_CHILD_PATH)
suite("gCanvas terminal mouse reports") {
    before_each() {
        settings = canvas_settings{};
        settings.tab_limit = 8;
        settings.pane_limit = 3;
        settings.launch.command_line = "\"" CLEARTTY_PTY_CHILD_PATH "\" --mouse-reports";
        tabs.reset();
        tabs = std::make_unique<cleartty::Tabs>(settings);
    }

    after_each() {
        tabs.reset();
    }

    /* The child admits exact bytes only, so a matching pass proves the ordering,
     * coordinates, buttons and both wheel axes of every queued report. */
    it("queues press, motion, release and wheel reports in the negotiated encoding") {
        check_null(tabs->open(20, 8, 8, 16));
        run_mouse_report_fixture(tabs->at(tabs->selected()));
    }

    /* A click inside a bash session must reach the program bash runs. bash only
     * forwards the console input stream, so the same exact bytes must arrive. */
    it("delivers the same reports to a program started by bash") {
        const auto bash = bash_executable();
        if (bash.empty()) return; /* Machine gate: no Git Bash to forward through. */
        const auto script = write_script("\"$1\" --mouse-reports\nexit $?\n");
        const std::string line = "\"" + bash + "\" \"" + script.generic_u8string() + "\" \"" +
            CLEARTTY_PTY_CHILD_PATH "\"";
        settings.launch.command_line = line.c_str();
        check_null(tabs->open(20, 8, 8, 16));
        run_mouse_report_fixture(tabs->at(tabs->selected()));
        std::error_code ignored;
        std::filesystem::remove(script, ignored);
    }
};
#endif


