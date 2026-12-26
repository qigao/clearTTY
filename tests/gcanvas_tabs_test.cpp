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
    std::vector<std::filesystem::path> extra_files;
    std::filesystem::path copy_font(const std::filesystem::path& relative, const char* source) {
        const auto destination = folder / relative;
        std::filesystem::create_directories(destination.parent_path());
        std::filesystem::copy_file(source, destination);
        extra_files.push_back(destination);
        return destination;
    }
    static constexpr std::string_view original = "; Keep this comment\r\n[app]\r\ninclude = shell.ini\r\n"
        "[colors]\r\nforeground = \"#fedcba\"\r\n";

    SettingsFixture() {
        std::filesystem::create_directories(folder / "themes");
        write(path, original);
        const auto font = std::filesystem::absolute("assets/fonts/JetBrainsMonoNerdFont-Regular.ttf").generic_u8string();
        write(folder / "shell.ini", "[app]\ncommand = shell\ndefault_profile = one\n[font]\nfile = \"" + font + "\"\n"
            "[profile.one]\ntitle = One\ndirectory = .\ncommand = sh\n"
            "[profile.two]\ntitle = Two\ndirectory = .\ncommand = sh\n");
        write(folder / "themes" / "nord.ini", "[colors]\nbackground = \"#243b52\"\nforeground = \"#123456\"\n");
    }
    ~SettingsFixture() {
        std::error_code ignored;
        for (auto file : extra_files) {
            while (file != folder && std::filesystem::remove(file, ignored)) file = file.parent_path();
        }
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
    static size_t index(const cleartty::SettingsConfig& config, std::string_view name) {
        for (size_t i = 0; i < config.entries().size(); ++i)
            if (config.entries()[i].name() == name) return i;
        throw std::runtime_error("Missing setting " + std::string(name));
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

    it("targets the nearest pane edge and reserves the center for the existing detach gesture") {
        using cleartty::PaneEdge;
        using cleartty::pane_drop_edge;
        check_true(pane_drop_edge(0.05, 0.5) == PaneEdge::Left);
        check_true(pane_drop_edge(0.92, 0.15) == PaneEdge::Right);
        check_true(pane_drop_edge(0.2, 0.1) == PaneEdge::Top);
        check_true(pane_drop_edge(0.5, 0.85) == PaneEdge::Bottom);
        check_false(pane_drop_edge(0.5, 0.5).has_value());
        check_false(pane_drop_edge(1, 0.5).has_value());
        check_false(pane_drop_edge(0.5, -0.1).has_value());
        check_true(tabs->join_target(0, *tabs) == 1u);
        check_true(tabs->join_target(1, *tabs) == 0u);
        tabs->select(0);
        check_true(tabs->join_target(0, *tabs) == 1u);
        tabs->close(1);
        check_false(tabs->join_target(0, *tabs).has_value());
    }

    it("rejects a replacement tab at the same pane drop coordinates after a shell exits") {
        using cleartty::PaneEdge;
        const cleartty::PaneDrop target{0, 0, PaneEdge::Left};
        tabs->select(0);
        const cleartty::PaneDropPreview preview{target, tabs->id(0)};
        check_true(preview.matches(target, tabs->id(0)));
        check_false(preview.matches({0, 0, PaneEdge::Right}, tabs->id(0)));
        check_false(preview.matches({0, 1, PaneEdge::Left}, tabs->id(0)));
        tabs->close_pane(0, 0);
        check_equal(tabs->selected(), size_t{0});
        check_false(preview.matches(target, tabs->id(0)));
    }

    it("previews and joins a background tab to the left of a specific pane without replacing either shell") {
        using cleartty::PaneEdge;
        auto* moved = tabs->at(0);
        auto* left = tabs->at(1);
        check_null(tabs->rename(1, vstr_from_cstr("Workspace")));
        check_null(tabs->split(true, 41, 15, 8, 16));
        auto* right = tabs->at(1);
        tabs->focus_pane(0);
        const cleartty::PaneDrop drop{1, 1, PaneEdge::Left};
        cleartty_pane_rect preview{};
        check_null(tabs->preview_join(0, *tabs, drop, 41, 15, preview));
        check_equal(preview.col, 21u);
        check_equal(preview.cols, 9u);
        check_equal(tabs->count(), size_t{2});
        check_true(tabs->at(0) == moved && tabs->at(1) == left);
        check_null(tabs->join(0, *tabs, drop, 41, 15));
        check_equal(tabs->count(), size_t{1});
        check_equal(tabs->selected(), size_t{0});
        check_equal(tabs->label(0), std::string("Workspace"));
        const auto view = tabs->project(0, 41, 15);
        check_equal(view.count, 3u);
        check_equal(view.focused, 1u);
        check_equal(view.panes[1].col, preview.col);
        check_equal(view.panes[1].cols, preview.cols);
        check_true(tabs->pane(0, view.panes[0].pane) == left);
        check_true(tabs->at(0) == moved);
        check_true(tabs->pane(0, view.panes[2].pane) == right);
        tabs->close_pane(0, tabs->focused(0));
        check_equal(tabs->project(0, 41, 15).count, 2u);
        check_true(tabs->pane(0, 0) == left && tabs->pane(0, 1) == right);
    }

    it("joins a live split tab from a second window and keeps its sparse slots, ratio and focus mapped") {
        using cleartty::PaneEdge;
        auto other = settings;
#ifdef _WIN32
        other.launch.command_line = "cmd.exe /d /q /c \"set /p first= && echo joined-ok && set /p last=\"";
#else
        other.launch.command_line = "IFS= read -r first; printf 'joined-ok\\n'; IFS= read -r last";
#endif
        cleartty::Tabs source(other);
        check_null(source.open(41, 21, 8, 16));
        check_null(source.split(false, 41, 21, 8, 16));
        source.close_pane(0, 0);
        auto* first = source.at(0);
        check_null(source.split(true, 41, 21, 8, 16));
        auto* second = source.at(0);
        const auto divider = source.dividers(41, 21).items[0];
        source.move_divider(41, 21, divider.node, 12);
        source.zoom_pane();
        auto* original = tabs->at(1);
        const cleartty::PaneDrop drop{1, 0, PaneEdge::Top};
        cleartty_pane_rect preview{};
        check_null(source.preview_join(0, *tabs, drop, 41, 21, preview));
        check_equal(preview.cols, 41u);
        check_equal(preview.rows, 10u);
        check_equal(source.project(0, 41, 21).count, 1u);
        check_null(source.join(0, *tabs, drop, 41, 21));
        check_equal(source.count(), size_t{0});
        check_equal(tabs->count(), size_t{2});
        const auto view = tabs->project(1, 41, 21);
        check_equal(view.count, 3u);
        check_equal(view.focused, 1u);
        check_equal(view.panes[0].cols, 12u);
        check_equal(view.panes[2].row, 11u);
        check_true(tabs->pane(1, view.panes[0].pane) == first);
        check_true(tabs->at(1) == second);
        check_true(tabs->pane(1, view.panes[2].pane) == original);
        check_null(canvas_terminal_input(second, "next\r", 5));
        check_true(wait_for_text(second, U"joined-ok"));
    }

    it("rejects self drops, invalid panes, insufficient space and pane limits atomically") {
        using cleartty::PaneEdge;
        auto* original = tabs->at(0);
        auto* moved = tabs->at(1);
        check_not_null(tabs->join(1, *tabs, {1, 0, PaneEdge::Top}, 21, 9));
        check_not_null(tabs->join(1, *tabs, {0, 4, PaneEdge::Bottom}, 21, 9));
        check_not_null(tabs->join(1, *tabs, {0, 0, PaneEdge::Right}, 2, 9));
        settings.pane_limit = 1;
        check_not_null(tabs->join(1, *tabs, {0, 0, PaneEdge::Bottom}, 21, 9));
        check_equal(tabs->count(), size_t{2});
        check_equal(tabs->selected(), size_t{1});
        check_true(tabs->at(0) == original && tabs->at(1) == moved);
        settings.pane_limit = 2;
        check_null(tabs->join(1, *tabs, {0, 0, PaneEdge::Bottom}, 21, 9));
        const auto view = tabs->project(0, 21, 9);
        check_equal(view.panes[1].row, 5u);
        check_true(tabs->at(0) == moved && tabs->pane(0, 0) == original);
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

    it("renders the Terminal prefix and distinct numbers on tabs 10 and 11") {
        // Keep only the last two tabs open so IDs grow past the simultaneous tab limit.
        for (int n = 3; n <= 11; ++n) {
            tabs->close(0);
            check_null(tabs->open(20, 4, 8, 16));
        }
        check_equal(tabs->label(0), std::string("Terminal 10"));
        check_equal(tabs->label(1), std::string("Terminal 11"));
        constexpr int width = 320, height = 80;
        gcanvas::WindowConfig config{"ClearTTY numbered tabs", width, height};
        config.visible = false;
        config.native_pixel_size = true;
        window = gcanvas::Window::create(config);
        auto& context = window->create_context();
        tabs->draw_bar(context, width, 0, 32, {}, {});
        context.draw_frame();
        const auto pixels = context.read_pixels();
        check_equal(pixels.size(), size_t{width * height * 4});
        const auto ink = [&](int x, int y) { return pixels[(y * width + x) * 4] > 140; };
        bool prefix10 = false, prefix11 = false, distinct = false;
        for (int y = 7; y < 26; ++y) {
            for (int x = 30; x < 58; ++x) {
                prefix10 |= ink(x, y);
                prefix11 |= ink(112 + x, y);
            }
            for (int x = 60; x < 88; ++x)
                distinct |= ink(x, y) != ink(112 + x, y);
        }
        context.present_frame();
        check_true(prefix10 && prefix11);
        check_true(distinct);
        check_true(tabs->hit_test(85, width).control == cleartty::TabControl::Body);
        check_true(tabs->hit_test(100, width).control == cleartty::TabControl::Close);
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

    it("opens settings with Ctrl+Comma in both desktop key tables and preserves Prefix+Comma") {
        for (const char* path : {static_cast<const char*>(nullptr), "keybindings/gcanvas.ini"}) {
            canvas_shortcuts* keys = nullptr;
            check_equal(canvas_shortcuts_open(path, &keys), CLEARTTY_OK);
            shortcuts.reset(keys);
            const auto open = press(0xbc, CLEARTTY_MOD_CONTROL);
            check_true(open.handled);
            check_equal(open.action, int{CLEARTTY_ACTION_OPEN_SETTINGS});
            check_false(press(0xbc).handled);
            check_true(press('B', CLEARTTY_MOD_CONTROL).handled);
            check_equal(press(0xbc).action, int{CLEARTTY_ACTION_RENAME_TAB});
        }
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
        check_false(settings.restart_required());
        settings.select(Setting::Ligatures, 1);
        settings.select(Setting::Profile, 2);
        check_true(settings.restart_required());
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
        check_equal(reopened.choice(Setting::Profile).selected, size_t{2});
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

    it("round trips schema settings and included profiles in a single removable INI footer") {
        SettingsFixture files;
        const auto path = files.path.u8string();
        cleartty::SettingsConfig config(path.c_str());
        const auto index = [&](const char* name) { return files.index(config, name); };
        const auto rows = index("surface.rows"), title = index("profile.one.title");
        check_true(config.entries().size() >= size_t{82});
        config.select(cleartty::Setting::TabBar, 1);
        config.set_value(rows, "48");
        config.set_value(index("window.opacity"), "0.8");
        config.set_value(index("clipboard.osc52_write"), "true");
        config.set_value(index("limits.tabs_max"), "34");
        config.set_value(index("app.command"), "cmd.exe /d /k \"C:\\My Tools\\start.cmd\"");
        check_equal(config.entries()[index("app.command")].value, std::string("cmd.exe /d /k \"C:\\My Tools\\start.cmd\""));
        config.set_value(index("palette.color11"), "#ab1234");
        config.set_value(title, u8"终端");
        check_true(config.changed(cleartty::Setting::TabBar));
        check_true(config.changed(cleartty::Setting::Theme));
        check_true(config.restart_required());
        check_true(files.read() == SettingsFixture::original);
        config.save();
        cleartty::SettingsConfig reopened(path.c_str());
        for (const auto& entry : config.entries()) {
            auto& actual = reopened.entries()[files.index(reopened, entry.name())];
            check_equal(actual.value, entry.value);
            check_true(actual.overridden == entry.overridden);
        }
        check_equal(reopened.entries()[rows].value, std::string("48"));
        check_true(reopened.entries()[rows].overridden);
        check_equal(reopened.entries()[title].value, std::string(u8"终端"));
        reopened.set_value(rows, "64");
        reopened.set_value(title, std::nullopt);
        check_equal(reopened.entries()[title].value, std::string("One"));
        reopened.save();
        const auto result = files.read();
        check_true(result.compare(0, SettingsFixture::original.size(), SettingsFixture::original) == 0);
        check_contains(result.c_str(), "rows = \"64\"\r\n");
        check_true(result.find("rows = \"48\"") == std::string::npos);
        check_true(result.find("; ClearTTY graphical settings", result.find("; ClearTTY graphical settings") + 1) == std::string::npos);
    }

    it("validates the whole draft and keeps the original disk identity through INI edits") {
        SettingsFixture files;
        const auto path = files.path.u8string();
        cleartty::SettingsConfig config(path.c_str());
        const auto rows = files.index(config, "surface.rows");
        config.set_value(rows, "48");
        const auto staged = config.document();
        check_throws_as(config.set_value(rows, "0"), std::runtime_error);
        check_throws_as(config.set_value(rows, "41\ncols=10"), std::runtime_error);
        check_throws_as(config.set_document("[app]\nunknown = 0\n"), std::runtime_error);
        check_throws_as(config.set_document(staged + "[limits]\ntabs_max = 4294967295\n"), std::runtime_error);
        check_equal(config.document(), staged);
        config.set_value(rows, std::nullopt);
        check_false(config.dirty());
        const auto raw = config.document() + "[profile.test]\ncommand=sh\ndirectory=.\ntitle=New\n"
            "[hint.links]\nsource=hyperlink\naction=copy\ntarget=0\nalphabet=asdf\nmatches=4\n";
        config.set_document(raw);
        check_equal(config.choice(cleartty::Setting::Profile).options.back().label, std::string("New"));
        config.set_value(files.index(config, "hint.links.matches"), "8");
        check_contains(config.document().c_str(), "matches = \"8\"");
        files.write(files.path, "; external edit\n");
        check_throws_as(config.save(), std::runtime_error);
        check_equal(files.read(), std::string("; external edit\n"));
    }

    it("checks the origin of an unchanged relative font path before replacing the INI") {
        SettingsFixture files;
        files.copy_font("sub/main.ttf", "assets/fonts/JetBrainsMonoNerdFont-Regular.ttf");
        files.extra_files.push_back(files.folder / "sub/font.ini");
        files.write(files.folder / "sub/font.ini", "[font]\nfile = main.ttf\n");
        const std::string root = "[app]\ncommand = sh\ninclude = sub/font.ini\n";
        files.write(files.path, root);
        cleartty::SettingsConfig config(files.path.u8string().c_str());
        const auto preview = config.preview_font().get();
        check_not_null(preview.get());
        config.set_document(root + "[font]\nfile = main.ttf\n");
        check_true(config.restart_required());
        check_true(config.changed(cleartty::Setting::FontFamily));
        check_throws_as(config.save(), std::runtime_error);
        check_equal(files.read(), root);
        config.set_document(root + "[font]\nfile = sub/main.ttf\n");
        config.save();
        check_equal(files.read(), config.document());
    }

    it("validates font inputs changed in an include after an unrelated edit") {
        SettingsFixture files;
        cleartty::SettingsConfig config(files.path.u8string().c_str());
        config.select(cleartty::Setting::TabBar, 1);
        files.write(files.folder / "shell.ini", "[app]\ncommand = sh\n[font]\nfile = missing.ttf\n");
        check_throws_as(config.save(), std::runtime_error);
        check_equal(files.read(), std::string(SettingsFixture::original));
    }

    it("resets either half of a primary source change and preserves independent fallback edits") {
        SettingsFixture files;
        const auto path = files.path.u8string();
        cleartty::SettingsConfig config(path.c_str());
        const auto index = [&](const char* name) { return files.index(config, name); };
        config.set_value(index("font.family"), "Consolas");
        config.set_value(index("font.file"), std::nullopt);
        check_false(config.dirty());
        config.set_value(index("font.family"), "Consolas");
        config.set_value(index("font.family"), std::nullopt);
        check_false(config.dirty());
        config.set_document(config.document() + "[font]\nfallback_families = Consolas\n");
        config.set_value(index("font.fallback_families"), "none");
        const auto independent = config.document();
        config.set_value(index("font.fallback_file"), "example.ttf");
        config.set_value(index("font.fallback_file"), std::nullopt);
        check_equal(config.document(), independent);
        config.select_font_file(cleartty::Setting::FontFallback, "example.ttf");
        config.sync();
        config.set_value(index("font.fallback_file"), std::nullopt);
        check_equal(config.document(), independent);
    }

    it("remembers which font clears belong to the picker after saving and reopening") {
        SettingsFixture files;
        const auto path = files.path.u8string();
        const auto original = std::string(SettingsFixture::original) + "[font]\nfallback_families = OldFamily\n";
        files.write(files.path, original);
        const auto icons = files.copy_font("icons.ttf", "assets/fonts/SymbolsOnly/SymbolsNerdFont-Regular.ttf");
        cleartty::SettingsConfig config(path.c_str());
        config.select_font_file(cleartty::Setting::FontFallback, icons.generic_u8string());
        config.save();
        cleartty::SettingsConfig reopened(path.c_str());
        reopened.set_value(files.index(reopened, "font.fallback_file"), std::nullopt);
        check_equal(reopened.document(), original);
    }

    it("restores inherited styles on primary reset and keeps an independently edited style") {
        SettingsFixture files;
        const auto original = std::string(SettingsFixture::original) + "[font]\nbold_file = original.ttf\n";
        files.write(files.path, original);
        cleartty::SettingsConfig config(files.path.u8string().c_str());
        config.select_font_file(cleartty::Setting::FontFamily, "new.ttf");
        config.sync();
        const auto bold = files.index(config, "font.bold_file");
        check_true(config.entries()[bold].value.empty());
        config.set_value(files.index(config, "font.italic_file"), "custom.ttf");
        config.set_value(files.index(config, "font.family"), std::nullopt);
        check_equal(config.entries()[bold].value, std::string("original.ttf"));
        check_equal(config.entries()[files.index(config, "font.italic_file")].value, std::string("custom.ttf"));
        config.set_value(files.index(config, "font.italic_file"), std::nullopt);
        check_equal(config.document(), original);
    }

    it("keeps INI-only options out of desktop edits and restart prompts") {
        using namespace gcanvas;
        SettingsFixture files;
        cleartty::SettingsConfig config(files.path.u8string().c_str());
        for (const auto* name : {"surface.rows", "surface.cols", "window.opacity", "cursor.style", "clipboard.osc52_write"})
            check_false(config.entries()[files.index(config, name)].desktop_supported());
        config.set_document(config.document() + "[window]\nopacity = 0.7\n");
        check_true(config.dirty());
        check_false(config.restart_required());
        cleartty::SettingsEditor editor;
        editor.open(config, false);
        editor.insert(config, "window.opacity");
        key_event event{};
        event.key = KEY_ENTER;
        event.action = ACTION_PRESS;
        check_throws_as(editor.key(config, event), std::runtime_error);
        config.save();
        check_equal(files.read(), config.document());
    }

    it("shares the new pane directory preference across Startup, the tree and the saved INI") {
        using cleartty::Setting;
        SettingsFixture files;
        cleartty::SettingsConfig config(files.path.u8string().c_str());
        const auto index = files.index(config, "app.inherit_directory");
        check_true(config.entries()[index].desktop_supported());
        check_equal(config.entries()[index].value, std::string("true"));
        config.select(Setting::InheritDirectory, 1);
        config.sync();
        check_equal(config.entries()[index].value, std::string("false"));
        check_false(config.restart_required());
        config.set_value(index, std::nullopt);
        check_false(config.dirty());
        cleartty::SettingsEditor editor;
        editor.open(config, false);
        editor.insert(config, "startup inherit directory");
        gcanvas::key_event toggle{};
        toggle.action = gcanvas::ACTION_PRESS;
        toggle.key = gcanvas::KEY_ENTER;
        editor.key(config, toggle);
        check_equal(config.choice(Setting::InheritDirectory).selected, size_t{1});
        check_true(config.changed(Setting::InheritDirectory));
        check_false(config.restart_required());
        config.save();
        canvas_settings loaded{};
        canvas_startup* raw = nullptr;
        check_null(canvas_startup_load(files.path.u8string().c_str(), &loaded, &raw));
        canvas_startup_close(raw);
        check_false(loaded.inherit_directory);
    }

    it("groups profiles and hints, counts their overrides and restores expansion after search") {
        SettingsFixture files;
        cleartty::SettingsConfig config(files.path.u8string().c_str());
        config.set_document(config.document() +
            "[hint.links]\nsource=hyperlink\naction=copy\ntarget=0\nalphabet=asdf\nmatches=4\n");
        config.set_value(files.index(config, "profile.one.title"), "Local");
        cleartty::SettingsTree tree;
        const auto find = [&](const char* path) {
            for (int i = 0; i < tree.size(); ++i) if (tree[i].path == path) return i;
            return -1;
        };
        tree.rebuild(config.entries(), "");
        check_false(tree.any_open());
        check_equal(tree.matches(), static_cast<int>(config.entries().size()));
        check_true(tree.panel(0) == cleartty::SettingsPanel::Theme);
        tree.toggle(0);
        tree.rebuild(config.entries(), "");
        for (auto path : {"theme.files", "theme.colors", "theme.palette"})
            check_equal(tree[find(path)].parent, 0);
        const auto background = files.index(config, "colors.background");
        const auto selected = tree.select(config.entries(), background);
        check_equal(tree[selected].parent, find("theme.colors"));
        check_equal(tree.entry_at(tree.section(selected), 1), background);
        check_equal(find("app.theme"), -1);
        tree.expand_all(false);
        tree.rebuild(config.entries(), "");
        const int profiles = find("profile");
        check_true(profiles >= 0);
        check_equal(tree[profiles].settings, 6);
        check_equal(tree[profiles].overrides, 1);
        tree.toggle(profiles);
        tree.rebuild(config.entries(), "");
        const int one = find("profile.one");
        check_equal(tree[one].parent, profiles);
        check_equal(find("profile.one.title"), -1);
        tree.toggle(one);
        tree.rebuild(config.entries(), "");
        check_equal(tree[find("profile.one.title")].parent, one);
        check_equal(find("profile.two.title"), -1);
        tree.rebuild(config.entries(), "Profiles");
        check_equal(tree.matches(), 6);
        check_true(find("profile.two.title") >= 0);
        tree.rebuild(config.entries(), "Hints links");
        check_equal(tree[0].path, std::string("hint"));
        tree.rebuild(config.entries(), "Hint links matches");
        check_equal(tree.matches(), 1);
        check_equal(tree.size(), 3);
        check_equal(tree[0].path, std::string("hint"));
        check_equal(tree[1].path, std::string("hint.links"));
        check_equal(tree[2].entry.value(), files.index(config, "hint.links.matches"));
        tree.rebuild(config.entries(), "not a real setting");
        check_equal(tree.size(), 0);
        tree.rebuild(config.entries(), "");
        check_true(find("profile.one.title") >= 0);
        check_equal(find("profile.two.title"), -1);
        check_equal(find("hint.links"), -1);
        tree.expand_all(true);
        tree.rebuild(config.entries(), "");
        std::vector<int> seen(config.entries().size());
        for (int i = 0; i < tree.size(); ++i)
            if (tree[i].entry) ++seen.at(*tree[i].entry);
        check_true(std::all_of(seen.begin(), seen.end(), [](int n) { return n == 1; }));
    }

    it("browses parent and child rows by keyboard and edits only the selected profile") {
        using namespace gcanvas;
        SettingsFixture files;
        cleartty::SettingsConfig config(files.path.u8string().c_str());
        cleartty::SettingsEditor editor;
        editor.open(config, false);
        const auto key = [&](keyboard_key code, keyboard_mod mods = {}) {
            key_event event{};
            event.key = code;
            event.mods = mods;
            event.action = ACTION_PRESS;
            return editor.key(config, event);
        };
        key(KEY_DOWN);
        key(KEY_END); // Profiles
        key(KEY_RIGHT);
        key(KEY_RIGHT); // one
        key(KEY_DOWN);  // two
        key(KEY_SPACE);
        key(KEY_END);   // two.title
        key(KEY_ENTER);
        check_equal(editor.selection(), std::string("Two"));
        editor.insert(config, "Remote");
        key(KEY_ENTER);
        check_equal(config.entries()[files.index(config, "profile.two.title")].value, std::string("Remote"));
        check_equal(config.entries()[files.index(config, "profile.one.title")].value, std::string("One"));
        key(KEY_LEFT); // parent
        key(KEY_LEFT); // collapse two
        key(KEY_UP);   // one
        key(KEY_ENTER);
        key(KEY_RIGHT);
        key(KEY_ENTER);
        check_equal(editor.selection(), std::string("sh"));
        key(KEY_ESCAPE);
        key(KEY_RIGHT, KEY_MOD_CONTROL);
        key(KEY_END);
        key(KEY_DELETE);
        check_false(config.dirty());
        key(KEY_LEFT, KEY_MOD_CONTROL);
        key(KEY_DOWN); // Fonts follows Theme.
        key(KEY_ENTER);
        key(KEY_RIGHT);
        key(KEY_ENTER);
        check_equal(config.entries()[files.index(config, "font.ligatures")].value, std::string("false"));
        key(KEY_DELETE);
        check_false(config.dirty());
        editor.edit_named(config, "font.file");
        check_equal(editor.selection(), config.entries()[files.index(config, "font.file")].value);
    }

    it("filters settings by keyboard, edits a number and saves the combined picker and editor draft") {
        using namespace gcanvas;
        using cleartty::SettingsResult;
        SettingsFixture files;
        cleartty::SettingsPage page(files.path.u8string().c_str());
        const auto key = [&](keyboard_key code, keyboard_mod mods = {}) {
            key_event event{};
            event.key = code;
            event.mods = mods;
            event.action = ACTION_PRESS;
            return page.key(event);
        };
        key(KEY_DOWN); // Fonts
        key(KEY_DOWN); // Startup
        key(KEY_DOWN); // Window
        key(KEY_TAB);
        key(KEY_ENTER);
        key(KEY_DOWN);
        key(KEY_ENTER);
        key(KEY_F, KEY_MOD_CONTROL);
        check_true(page.typing());
        text_input_event commit{};
        commit.kind = text_input_kind::Commit;
        commit.text = "Surface resize wait ms";
        page.text_event(commit);
        key(KEY_ENTER);
        check_equal(page.selection(), std::string("100"));
        page.insert("5001");
        key(KEY_TAB, KEY_MOD_CONTROL); // Invalid drafts must keep focus in the detail editor.
        key(KEY_A, KEY_MOD_CONTROL);
        check_equal(page.selection(), std::string("5001"));
        check_true(key(KEY_S, KEY_MOD_CONTROL) == SettingsResult::Continue);
        check_true(files.read() == SettingsFixture::original);
        key(KEY_A, KEY_MOD_CONTROL);
        page.insert("87");
        key(KEY_TAB, KEY_MOD_CONTROL);
        key(KEY_A, KEY_MOD_CONTROL);
        check_equal(page.selection(), page.config().document());
        check_true(files.read() == SettingsFixture::original);
        key(KEY_TAB, static_cast<keyboard_mod>(KEY_MOD_CONTROL | KEY_MOD_SHIFT));
        key(KEY_ENTER);
        check_equal(page.selection(), std::string("87"));
        check_true(key(KEY_S, KEY_MOD_CONTROL) == SettingsResult::Saved);
        cleartty::SettingsConfig saved(files.path.u8string().c_str());
        check_equal(saved.entries()[files.index(saved, "surface.resize_wait_ms")].value, std::string("87"));
        check_equal(saved.choice(cleartty::Setting::TabBar).selected, size_t{1});
    }

    it("edits the INI as UTF-8 text and keeps failed edits available for undo before saving") {
        using namespace gcanvas;
        using cleartty::SettingsResult;
        SettingsFixture files;
        cleartty::SettingsPage page(files.path.u8string().c_str());
        const auto key = [&](keyboard_key code, keyboard_mod mods = {}) {
            key_event event{};
            event.key = code;
            event.mods = mods;
            event.action = ACTION_PRESS;
            return page.key(event);
        };
        key(KEY_TAB, KEY_MOD_CONTROL);
        key(KEY_END, KEY_MOD_CONTROL);
        page.insert(u8"; 你好");
        key(KEY_BACKSPACE);
        key(KEY_ENTER);
        page.insert("[window]\r\ntab_bar_position = bottom\r\n");
        page.insert("bad_setting = 100");
        check_true(key(KEY_S, KEY_MOD_CONTROL) == SettingsResult::Continue);
        check_true(files.read() == SettingsFixture::original);
        key(KEY_Z, KEY_MOD_CONTROL);
        check_true(key(KEY_S, KEY_MOD_CONTROL) == SettingsResult::Saved);
        check_equal(files.read(), std::string(SettingsFixture::original) + u8"; 你\r\n[window]\r\ntab_bar_position = bottom\r\n");
        check_true(page.config().changed(cleartty::Setting::TabBar));
    }

    it("toggles and resets an override by mouse, then selects text in the root INI without saving") {
        using namespace gcanvas;
        SettingsFixture files;
        cleartty::SettingsPage page(files.path.u8string().c_str());
        constexpr int width = 800, height = 500;
        WindowConfig config{"ClearTTY INI editor test", width, height};
        config.visible = false;
        config.native_pixel_size = true;
        window = Window::create(config);
        auto& context = window->create_context();
        const auto draw = [&]() {
            page.draw(context, width, height);
            context.draw_frame();
            context.present_frame();
        };
        const auto mouse = [&](double x, double y, bool press) {
            mouse_button_event e{};
            e.button = MOUSE_BUTTON_LEFT;
            e.action = press ? ACTION_PRESS : ACTION_RELEASE;
            e.x = x;
            e.y = y;
            return page.click(e, width, height, &context);
        };
        const auto click = [&](double x, double y) {
            mouse(x, y, true);
            return mouse(x, y, false);
        };
        click(599, 24); // All settings tab.
        draw();
        const auto ligatures = files.index(page.config(), "font.ligatures");
        click(20, 148); // Expand Fonts.
        draw();
        click(52, 179); // Select the leaf without changing the value.
        check_false(page.config().dirty());
        draw();
        page.move(600, 125);
        page.scroll(-1, height); // Scroll the details down three fields.
        draw();
        click(600, 125);
        check_equal(page.selection(), page.config().entries()[files.index(page.config(), "font.weight")].value);
        page.move(60, 145);
        page.scroll(-1, height); // Only the tree moves.
        draw();
        click(52, 148); // Three rows down in the tree, select size_pt.
        click(600, 125);
        check_equal(page.selection(), page.config().entries()[files.index(page.config(), "font.size_pt")].value);
        page.move(60, 145);
        page.scroll(1, height);
        draw();
        click(52, 179); // Re-selecting ligatures also reveals its right-hand row.
        draw();
        click(600, 125);
        check_equal(page.config().entries()[ligatures].value, std::string("false"));
        draw();
        click(740, 125);
        check_false(page.config().dirty());
        check_equal(page.config().entries()[ligatures].value, std::string("true"));
        click(50, 426); // Collapse all.
        draw();
        click(50, 426); // Expand all.
        draw();
        click(60, 178); // Theme > Theme files > theme.
        draw();
        click(600, 125);
        check_true(page.typing());
        check_false(page.config().dirty());
        click(733, 24); // INI file tab.
        draw();
        mouse(66, 93, true);
        mouse(620, 93, false);
        check_equal(page.selection(), std::string("; Keep this comment"));
        page.insert("; replacement");
        draw();
        check_true(click(638, 469) == cleartty::SettingsResult::Cancel);
        check_true(files.read() == SettingsFixture::original);
    }

    it("restores the app command after saving a named default profile") {
        using cleartty::Setting;
        SettingsFixture files;
        const auto path = files.path.u8string();
        cleartty::SettingsConfig settings(path.c_str());
        const auto& profile = settings.choice(Setting::Profile);
        check_equal(profile.options.at(profile.selected).value, std::string("one"));
        check_equal(profile.options.front().label, std::string("Default command"));
        settings.select(Setting::Profile, 0);
        check_true(settings.restart_required());
        settings.save();
        cleartty::SettingsConfig reopened(path.c_str());
        check_equal(reopened.choice(Setting::Profile).selected, size_t{0});
        check_false(reopened.dirty());
        reopened.select(Setting::Profile, 2);
        reopened.save();
        cleartty::SettingsConfig named(path.c_str());
        check_true(named.choice(Setting::Profile).options.front().value.empty());
        check_equal(named.choice(Setting::Profile).selected, size_t{2});
    }

    it("does not offer an empty command for profile-only configurations") {
        SettingsFixture files;
        SettingsFixture::write(files.folder / "shell.ini", "[app]\ndefault_profile = one\n[font]\nfamily = monospace\n"
            "[profile.one]\ntitle = One\ndirectory = .\ncommand = sh\n");
        cleartty::SettingsConfig settings(files.path.u8string().c_str());
        const auto& options = settings.choice(cleartty::Setting::Profile).options;
        check_equal(options.size(), size_t{1});
        check_equal(options.front().value, std::string("one"));
    }

    it("preserves the INI when a staged font size will not fit the atlas") {
        SettingsFixture files;
        const auto original = std::string(SettingsFixture::original) + "[renderer]\natlas_size = 256\n";
        SettingsFixture::write(files.path, original);
        cleartty::SettingsConfig config(files.path.u8string().c_str());
        const auto& sizes = config.choice(cleartty::Setting::FontSize);
        config.select(cleartty::Setting::FontSize, sizes.options.size() - 1);
        check_throws_as(config.save(), std::runtime_error);
        check_equal(files.read(), original);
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
        settings.sync();
        settings.set_value(files.index(settings, "app.theme_light"), std::nullopt);
        check_false(settings.dirty());
        check_true(settings.theme().follows_system);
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
        settings.sync();
        settings.set_value(files.index(settings, "app.theme"), std::nullopt);
        check_false(settings.dirty());
        check_false(settings.theme().follows_system);
        settings.select(Setting::Theme, 1);
        settings.save();
        cleartty::SettingsConfig reopened(path.c_str(), themes);
        check_true(reopened.theme().follows_system);
        reopened.set_system_theme(false);
        check_equal(reopened.preview().background, 0xfdf6e3ffu);
        check_equal(reopened.entries()[files.index(reopened, "colors.background")].value, std::string("#fdf6e3"));
        reopened.set_system_theme(true);
        check_equal(reopened.preview().background, 0x1e1e2effu);
        check_equal(reopened.entries()[files.index(reopened, "colors.background")].value, std::string("#1e1e2e"));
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
        const auto sample = static_cast<size_t>((220 * width + 450) * 4);
        check_equal(pixels[sample], uint8_t{0x24});
        check_equal(pixels[sample + 1], uint8_t{0x3b});
        check_equal(pixels[sample + 2], uint8_t{0x52});
        context.present_frame();
        check_true(key(gcanvas::KEY_ESCAPE) == cleartty::SettingsResult::Cancel);
        check_true(files.read() == SettingsFixture::original);
    }

    it("finds custom themes and independently stages light and dark choices") {
        using cleartty::Setting;
        SettingsFixture files;
        files.extra_files = {files.folder / "themes" / "My Light.ini", files.folder / "themes" / "broken.ini"};
        files.write(files.extra_files[0], "[colors]\nbackground = \"#ffeecc\"\n");
        files.write(files.extra_files[1], "[app]\ncommand = invalid\n");
        files.write(files.path, std::string(SettingsFixture::original) +
            "[app]\r\ntheme_light = themes/nord.ini\r\ntheme_dark = themes/nord.ini\r\n");
        const auto path = files.path.u8string();
        cleartty::SettingsConfig config(path.c_str());
        const auto select = [&](Setting field, const std::string& name) {
            const auto& options = config.choice(field).options;
            auto found = std::find_if(options.begin(), options.end(), [&](const auto& item) { return item.label == name; });
            if (found == options.end()) throw std::logic_error("Missing theme " + name);
            config.select(field, static_cast<size_t>(found - options.begin()));
        };
        select(Setting::ThemeLight, "My Light");
        check_true(config.changed(Setting::Theme));
        check_false(config.restart_required());
        check_equal(config.theme().light.background, 0xffeeccffu);
        check_equal(config.theme().dark.background, 0x243b52ffu);
        check_throws_as(select(Setting::ThemeDark, "broken"), std::runtime_error);
        check_equal(config.theme().dark.background, 0x243b52ffu);
        select(Setting::ThemeLight, "Nord");
        check_false(config.dirty());
        select(Setting::ThemeDark, "My Light");
        config.save();
        cleartty::SettingsConfig reopened(path.c_str());
        check_true(reopened.theme().follows_system);
        check_equal(reopened.theme().light.background, 0x243b52ffu);
        check_equal(reopened.theme().dark.background, 0xffeeccffu);
    }

    it("opens the theme picker from a tree search and keeps the preview across navigation") {
        using namespace gcanvas;
        SettingsFixture files;
        cleartty::SettingsPage page(files.path.u8string().c_str());
        const auto key = [&](keyboard_key code, keyboard_mod mods = {}) {
            key_event event{};
            event.action = ACTION_PRESS;
            event.key = code;
            event.mods = mods;
            return page.key(event);
        };
        key(KEY_F, KEY_MOD_CONTROL);
        page.insert("theme");
        key(KEY_ENTER);
        key(KEY_DOWN);
        key(KEY_ENTER);
        check_equal(page.config().preview().background, 0x243b52ffu);
        key(KEY_TAB, KEY_MOD_CONTROL);
        key(KEY_A, KEY_MOD_CONTROL);
        check_contains(page.selection().c_str(), "theme = \"themes/nord.ini\"");
        key(KEY_TAB, KEY_MOD_CONTROL);
        check_equal(page.config().preview().background, 0x243b52ffu);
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
        click(60, 178); // Startup
        click(60, 118); // Theme
        check_true(click(660, 130) == cleartty::SettingsResult::Continue);
        check_true(click(660, 198) == cleartty::SettingsResult::Continue);
        check_true(files.read() == SettingsFixture::original);
        check_true(click(730, 475) == cleartty::SettingsResult::Saved);
        check_contains(files.read().c_str(), "theme = \"themes/nord.ini\"");
    }

    it("keeps the focused option clickable when the settings window shrinks and expands") {
        using namespace gcanvas;
        SettingsFixture files;
        cleartty::SettingsPage page(files.path.u8string().c_str());
        const auto click = [&](double x, double y, int height) {
            mouse_button_event event{};
            event.button = MOUSE_BUTTON_LEFT;
            event.x = x;
            event.y = y;
            event.action = ACTION_PRESS;
            page.click(event, 800, height);
            event.action = ACTION_RELEASE;
            page.click(event, 800, height);
        };
        click(55, 148, 500);
        click(600, 260, 500);
        key_event event{};
        event.action = ACTION_PRESS;
        event.key = KEY_END;
        page.key(event, 150);
        // The fourth and last visible row must be the final font size.
        click(600, 119, 150);
        const auto& size = page.config().choice(cleartty::Setting::FontSize);
        check_equal(size.options.at(size.selected).value, std::string("32"));
        click(600, 260, 500);
        event.key = KEY_HOME;
        page.key(event, 150);
        click(600, 65, 500);
        check_equal(size.options.at(size.selected).value, std::string("9"));
        check_equal(files.read(), std::string(SettingsFixture::original));
    }

    it("drags the settings scrollbar without selecting an option on release") {
        using namespace gcanvas;
        SettingsFixture files;
        cleartty::SettingsPage page(files.path.u8string().c_str());
        const auto button = [&](int x, int y, bool down) {
            mouse_button_event event{};
            event.button = MOUSE_BUTTON_LEFT;
            event.x = x;
            event.y = y;
            event.action = down ? ACTION_PRESS : ACTION_RELEASE;
            page.click(event, 800, 500);
        };
        button(55, 148, true);
        button(55, 148, false);
        button(600, 260, true);
        button(600, 260, false);
        button(761, 55, true);
        page.move(761, 195);
        button(761, 195, false);
        check_false(page.config().dirty());
        button(600, 225, true);
        button(600, 225, false);
        const auto& size = page.config().choice(cleartty::Setting::FontSize);
        check_equal(size.options.at(size.selected).value, std::string("32"));
    }

#ifdef _WIN32
    it("previews staged font sizes without writing or retaining the settings page") {
        using cleartty::Setting;
        SettingsFixture files;
        const std::string original = "[app]\ncommand = cmd.exe /d\n[font]\nfamily = Consolas\nsize_pt = 12\n";
        SettingsFixture::write(files.path, original);
        std::future<cleartty::SettingsConfig::PreviewFont> pending;
        {
            cleartty::SettingsConfig config(files.path.u8string().c_str());
            config.select(Setting::FontSize, 7);
            pending = config.preview_font();
            config.select(Setting::FontSize, 0);
        }
        const auto font = pending.get();
        canvas_atlas_set atlas{};
        check_null(canvas_font_atlases(font.get(), &atlas));
        check_true(atlas.cell_height >= 24);
        check_equal(files.read(), original);
    }

    it("discovers shared fonts, previews and reopens file sources, then switches both back to system settings") {
        using cleartty::Setting;
        using Kind = cleartty::SettingOption::Kind;
        SettingsFixture files;
        const auto path = files.path.u8string();
        files.write(files.folder / "shell.ini", "[app]\ncommand=cmd.exe /d\n[font]\nfamily=Consolas\nfallback_families=OldFamily\n");
        files.copy_font("share/cleartty/fonts/Shared Regular.ttf", "assets/fonts/JetBrainsMonoNerdFont-Regular.ttf");
        files.copy_font("share/cleartty/fonts/SymbolsOnly/Icons.ttf", "assets/fonts/SymbolsOnly/SymbolsNerdFont-Regular.ttf");
        cleartty::SettingsConfig config(path.c_str(), (files.folder / "share/cleartty/themes").u8string());
        config.discover_fonts();
        const auto select = [](cleartty::SettingsConfig& model, Setting field, const std::string& value, Kind kind) {
            const auto& options = model.choice(field).options;
            auto it = std::find_if(options.begin(), options.end(), [&](const auto& option) {
                return option.kind == kind && option.value == value;
            });
            if (it == options.end()) throw std::runtime_error("Missing font option " + value);
            model.select(field, static_cast<size_t>(it - options.begin()));
        };
        select(config, Setting::FontFamily, "share/cleartty/fonts/Shared Regular.ttf", Kind::FontFile);
        select(config, Setting::FontFallback, "share/cleartty/fonts/SymbolsOnly/Icons.ttf", Kind::FontFile);
        auto font = config.preview_font().get();
        check_not_null(font.get());
        check_true(files.read() == SettingsFixture::original);
        config.sync();
        check_true(config.changed(Setting::FontFamily));
        check_true(config.changed(Setting::FontFallback));
        config.save();
        const auto saved = files.read();
        check_contains(saved.c_str(), "family = \"\"");
        check_contains(saved.c_str(), "file = \"share/cleartty/fonts/Shared Regular.ttf\"");
        check_contains(saved.c_str(), "fallback_file = \"share/cleartty/fonts/SymbolsOnly/Icons.ttf\"");
        check_contains(saved.c_str(), "fallback_families = \"none\"");
        cleartty::SettingsConfig reopened(path.c_str());
        check_true(reopened.choice(Setting::FontFamily).options[0].kind == Kind::FontFile);
        check_true(reopened.choice(Setting::FontFallback).options[0].kind == Kind::FontFile);
        reopened.discover_fonts();
        select(reopened, Setting::FontFamily, "Consolas", Kind::Value);
        select(reopened, Setting::FontFallback, "none", Kind::Value);
        reopened.save();
        const auto updated = files.read();
        check_contains(updated.c_str(), "family = \"Consolas\"");
        check_contains(updated.c_str(), "fallback_file = \"\"");
        check_true(updated.find("Shared Regular.ttf") == std::string::npos);
    }

    it("chooses external font paths in the Fonts panel and rejects a missing fallback before writing") {
        using namespace gcanvas;
        using cleartty::Setting;
        SettingsFixture files;
        const auto path = files.path.u8string();
        const auto external = files.copy_font(std::filesystem::u8path(u8"Custom/外部 Regular.ttf"),
            "assets/fonts/JetBrainsMonoNerdFont-Regular.ttf").u8string();
        cleartty::SettingsPage page(path.c_str());
        const auto key = [&](keyboard_key code) {
            key_event event{};
            event.key = code;
            event.action = ACTION_PRESS;
            return page.key(event);
        };
        key(KEY_DOWN);
        key(KEY_TAB);
        key(KEY_ENTER);
        key(KEY_DOWN);
        key(KEY_ENTER);
        check_true(page.take_font_request() == Setting::FontFamily);
        check_false(page.config().dirty());
        key(KEY_ENTER);
        gcanvas::text_input_event text{};
        text.kind = text_input_kind::Commit;
        text.text = "courier";
        page.text_event(text);
        key(KEY_SPACE);
        text.text = "new";
        page.text_event(text);
        key(KEY_ENTER);
        const auto& selected = page.config().choice(Setting::FontFamily);
        check_equal(selected.options.at(selected.selected).value, std::string("Courier New"));
        page.select_font_file(Setting::FontFamily, external);
        page.select_font_file(Setting::FontFallback, "missing.ttf");
        check_throws_as(page.config().save(), std::runtime_error);
        check_true(files.read() == SettingsFixture::original);
        const auto fallback = files.copy_font("Custom/Icons.ttf", "assets/fonts/SymbolsOnly/SymbolsNerdFont-Regular.ttf").u8string();
        page.select_font_file(Setting::FontFallback, fallback);
        page.config().save();
        cleartty::SettingsConfig saved(path.c_str());
        check_equal(saved.choice(Setting::FontFamily).options.front().value, external);
        check_equal(saved.choice(Setting::FontFallback).options.front().value, fallback);
        canvas_settings loaded{};
        canvas_startup* raw = nullptr;
        check_null(canvas_startup_load(path.c_str(), &loaded, &raw));
        canvas_startup_close(raw);
    }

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
suite("gCanvas working directories") {
    it("inherits from the focused pane for splits and tabs without changing the startup directory") {
        SettingsFixture files;
        const auto project = files.folder / "project work";
        std::filesystem::create_directory(project);
        const auto startup = files.folder.u8string();
        std::string path;
#ifdef _WIN32
        path = "/";
#endif
        for (unsigned char c : project.generic_u8string()) {
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                c == '/' || c == ':' || c == '-' || c == '.' || c == '_') path += c;
            else {
                const char digits[] = "0123456789ABCDEF";
                path += '%';
                path += digits[c >> 4];
                path += digits[c & 15];
            }
        }
        // Each shell prints a marker from its actual working directory. The
        // initial pane reports a local project and the split reports a remote host.
        files.extra_files = {files.folder / "report.txt", project / "report.txt"};
        files.write(files.extra_files[0], "\x1b]7;file://localhost" + path + "\x07startup-ready\n");
        files.write(files.extra_files[1], "\x1b]7;file://remote.invalid" + path + "\x07project-ready\n");
        canvas_settings active{};
        active.inherit_directory = true;
        active.tab_limit = 6;
        active.pane_limit = 2;
        active.launch.directory = startup.c_str();
#ifdef _WIN32
        active.launch.command_line = "cmd.exe /d /q /c \"type report.txt & set /p answer=\"";
#else
        active.launch.command_line = "cat report.txt; IFS= read -r answer";
#endif
        cleartty::Tabs sessions(active);
        const auto open = [&](std::u32string_view marker) {
            check_null(sessions.open(80, 10, 8, 16));
            check_true(wait_for_text(sessions.at(sessions.selected()), marker));
        };
        open(U"startup-ready");
        check_null(sessions.split(true, 80, 10, 8, 16));
        check_true(wait_for_text(sessions.at(0), U"project-ready"));
        open(U"startup-ready"); // The focused split reported a remote path.
        sessions.select(0);
        sessions.focus_pane(0);
        open(U"project-ready");
        sessions.select(0);
        active.inherit_directory = false;
        open(U"startup-ready");
        active.inherit_directory = true;
        sessions.select(0);
        sessions.close(2);
        sessions.close_pane(0, 1);
        std::filesystem::remove(files.extra_files[1]);
        // Windows can retain the shell's working directory briefly after PTY close.
        std::error_code error;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
        while (!std::filesystem::remove(project, error) && error && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        check_false(std::filesystem::exists(project));
        open(U"startup-ready"); // The original pane's directory is now gone.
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

    it("uses configured scrollback and a zero resize delay for a live session") {
        SettingsFixture files;
        files.write(files.path, std::string(SettingsFixture::original) +
            "[surface]\nscrollback_lines = 1\nresize_wait_ms = 0\n");
        canvas_settings loaded{};
        canvas_startup* raw = nullptr;
        check_null(canvas_startup_load(files.path.u8string().c_str(), &loaded, &raw));
        std::unique_ptr<canvas_startup, decltype(&canvas_startup_close)> owner(raw, canvas_startup_close);
        loaded.launch.command_line = settings.launch.command_line;
        loaded.launch.directory = nullptr;
        cleartty::Tabs session(loaded);
        check_null(session.open(20, 4, 8, 16));
        auto* terminal = session.at(0);
        check_true(wait_for_text(terminal, U"L8"));
        check_null(canvas_terminal_scroll_view(terminal, 1));
        check_true(canvas_terminal_at_history_start(terminal));
        const cleartty_render_state* frame = nullptr;
        for (int i = 0; i < 400 && !session.grid_ready(0, 0, 40, 8); ++i) {
            check_null(session.frame(0, 0, 40, 8, 0, &frame));
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        check_true(session.grid_ready(0, 0, 40, 8));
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


