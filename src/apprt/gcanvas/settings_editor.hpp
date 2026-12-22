#ifndef CLEARTTY_GCANVAS_SETTINGS_EDITOR_HPP
#define CLEARTTY_GCANVAS_SETTINGS_EDITOR_HPP

#include "settings_config.hpp"
#include <gcanvas/event.hpp>
#include <deque>

namespace gcanvas { class Context; }

namespace cleartty {

// A single editor serves the filter, individual values and the root file.
// Cursor, selection and undo positions are UTF-8 byte offsets.
class SettingsEditor {
public:
    void open(const SettingsConfig& config, bool file);
    void search();
    void edit_named(SettingsConfig& config, std::string_view name);
    void commit(SettingsConfig& config);
    bool key(SettingsConfig& config, const gcanvas::key_event& event);
    void click(SettingsConfig& config, float x, float y, float width, gcanvas::Context* context, bool extend = false);
    bool start_scroll(float x, float y, float width);
    void drag_scroll(float y);
    void end_scroll() { scrollbar_.reset(); }
    void scroll(int direction);
    void draw(gcanvas::Context& context, const SettingsConfig& config, float left, float width, float height,
              bool focused, double mouse_y);
    bool typing() const { return mode_ != Mode::List; }
    bool dirty() const { return (mode_ == Mode::Value || mode_ == Mode::File) && text_ != original_; }
    std::string selection() const;
    void insert(const SettingsConfig& config, std::string_view text);
    gcanvas::text_input_target target{};
    std::string preedit;
private:
    enum class Mode { Search, List, Value, File };
    Mode mode_ = Mode::Search;
    std::string filter_, original_, text_, eol_;
    size_t cursor_ = 0, anchor_ = 0, horizontal_ = 0;
    struct Undo { size_t start, length; std::string replaced; };
    std::deque<Undo> undo_;
    std::vector<size_t> matches_, lines_;
    int first_ = 0, row_ = 0, visible_ = 1;
    float row_height_ = 40, top_ = 0;
    struct ScrollbarDrag { float y, scale; int first; };
    std::optional<ScrollbarDrag> scrollbar_;
    int count() const { return static_cast<int>(mode_ == Mode::File ? lines_.size() : matches_.size()); }
    void begin(Mode mode, std::string value);
    void filter(const SettingsConfig& config);
    void edit(SettingsConfig& config);
    void update_lines();
    size_t line_end(int row) const;
    void move(size_t position, bool extend = false);
    void reveal();
    void draw_input(gcanvas::Context& context, int row, float x, float y, float width, bool focused);
};

}

#endif
