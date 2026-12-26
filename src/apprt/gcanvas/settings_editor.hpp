#ifndef CLEARTTY_GCANVAS_SETTINGS_EDITOR_HPP
#define CLEARTTY_GCANVAS_SETTINGS_EDITOR_HPP

#include "settings_tree.hpp"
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
    void focus_tree() { begin(Mode::Tree, {}); }
    SettingsPanel panel() const {
        return mode_ == Mode::File ? SettingsPanel::File : tree_.panel(row_);
    }
    void layout(float width, float height);
    bool over_tree(double x) const { return mode_ != Mode::File && x < tree_width_; }
    void sync(SettingsConfig& config);
    void edit_named(SettingsConfig& config, std::string_view name);
    void commit(SettingsConfig& config);
    bool key(SettingsConfig& config, const gcanvas::key_event& event);
    void click(SettingsConfig& config, float x, float y, float width, gcanvas::Context* context, bool extend = false);
    bool start_scroll(float x, float y, float width);
    void drag_scroll(float y);
    void end_scroll() { scrollbar_.reset(); }
    void scroll(int direction, double pointer_x);
    void draw(gcanvas::Context& context, const SettingsConfig& config, float left, float width, float height,
              bool focused, double mouse_x, double mouse_y);
    bool typing() const { return mode_ != Mode::Tree; }
    bool dirty() const { return (mode_ == Mode::Value || mode_ == Mode::File) && text_ != original_; }
    std::string selection() const;
    void insert(const SettingsConfig& config, std::string_view text);
    gcanvas::text_input_target target{};
    std::string preedit;
private:
    enum class Mode { Search, Tree, Value, File };
    Mode mode_ = Mode::Search;
    std::string filter_, original_, text_, eol_;
    size_t cursor_ = 0, anchor_ = 0, horizontal_ = 0;
    struct Undo { size_t start, length; std::string replaced; };
    std::deque<Undo> undo_;
    SettingsTree tree_;
    std::vector<size_t> lines_;
    int first_ = 0, row_ = 0, visible_ = 1;
    float row_height_ = 40, top_ = 0;
    float tree_width_ = 220, detail_height_ = 44, bottom_ = 0;
    int detail_first_ = 0, detail_visible_ = 1;
    std::string detail_section_;
    struct ScrollbarDrag { float y, scale; int first; bool detail; };
    std::optional<ScrollbarDrag> scrollbar_;
    int count() const { return mode_ == Mode::File ? static_cast<int>(lines_.size()) : tree_.size(); }
    void begin(Mode mode, std::string value);
    void filter(const SettingsConfig& config);
    void expand_all(SettingsConfig& config, bool open);
    void edit(SettingsConfig& config);
    void update_lines();
    size_t line_end(int row) const;
    void move(size_t position, bool extend = false);
    void reveal();
    int detail_count() const;
    void reveal_detail();
    void draw_input(gcanvas::Context& context, int row, float x, float y, float width, bool focused);
};

}

#endif
