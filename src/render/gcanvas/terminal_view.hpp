#ifndef CLEARTTY_GCANVAS_TERMINAL_VIEW_HPP
#define CLEARTTY_GCANVAS_TERMINAL_VIEW_HPP

#include "terminal_font.h"
#include "terminal_images.hpp"
#include <cleartty/split_layout.h>
#include <memory>
#include <string_view>
#include <vector>

namespace gcanvas { class Window; class Context; class Font; class Image; class color; }
struct GLFWwindow;
struct cleartty_render_state;

namespace cleartty {

GLFWwindow* desktop_window(gcanvas::Window& window);

enum class SmokeCheck { None, Text, Image, Color, Mtsdf };

struct TerminalViewport {
    int left, top, width, height;
};

class TerminalView {
public:
    // The window owns the context and its font. Use the view on that window's
    // owner thread and destroy it before disposing of the context.
    TerminalView(gcanvas::Context& context, const char* font_file, int font_size, bool ligatures,
        cleartty_font* configured_font = nullptr, bool mtsdf = true);
    ~TerminalView() { canvas_glyph_buffer_destroy(&glyphs_); }

    int cell_width() const { return cell_width_; }
    int cell_height() const { return cell_height_; }
    float measure_caption(std::string_view text);
    void draw_caption(float x, float y, std::string_view text, const gcanvas::color& ink);
    void prepare_font_sample(cleartty_font* font, std::string_view text);
    void draw_font_sample(TerminalViewport box, const gcanvas::color& ink);

    // Each visible pane uses a distinct ordinal within the frame. Recorded
    // images keep their texture contents until the composed frame is drawn.
    bool draw(const cleartty_render_state& snapshot, bool show_cursor, SmokeCheck check,
        TerminalViewport viewport, size_t ordinal);
    bool present(size_t pane_count, SmokeCheck check, bool has_smoke_content);

private:
    uint32_t caption_row(std::string_view text, const cleartty_render_state** snapshot);
    gcanvas::Context& context_;
    std::unique_ptr<cleartty_font, decltype(&canvas_font_close)> positional_font_{nullptr, canvas_font_close};
    cleartty_font* shaped_font_ = nullptr;
    canvas_atlas_set atlases_{};
    canvas_glyph_buffer glyphs_{};
    std::unique_ptr<canvas_caption, decltype(&canvas_caption_close)>
        caption_{nullptr, canvas_caption_close};
    std::array<gcanvas::Image*, CLEARTTY_FONT_ATLAS_MAX> atlas_images_{};
    gcanvas::Image* sample_image_ = nullptr;
    std::vector<canvas_glyph> sample_glyphs_;
    float sample_width_ = 0, sample_height_ = 0;
    std::array<gcanvas::Font*, CLEARTTY_FONT_ATLAS_MAX> mtsdf_fonts_{};
    bool has_mtsdf_fonts_ = false;
    std::array<TerminalImages, CLEARTTY_SPLIT_MAX_PANES> images_;
    int font_size_;
    int cell_width_;
    int cell_height_;
};

}

#endif
