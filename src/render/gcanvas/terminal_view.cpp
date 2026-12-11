#include "terminal_view.hpp"
#include "terminal_snapshot.h"

#include <cleartty/render_state.h>
#include <gcanvas/context.hpp>
#include <glad/glad.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace cleartty {
namespace {
constexpr float caption_height = 14.0f;

gcanvas::color color(uint32_t rgba) {
    return {static_cast<int>(rgba >> 24), static_cast<int>((rgba >> 16) & 255),
            static_cast<int>((rgba >> 8) & 255), static_cast<int>(rgba & 255)};
}

struct Frame {
    gcanvas::Context& context;
    float cell_width;
    float cell_height;
    float left;
    float top;
    gcanvas::Image* const* atlases;
    std::exception_ptr error;
    bool has_text = false;
    bool has_color_glyph = false;
    float scale = 1.0f;
    const gcanvas::color* caption_ink = nullptr;
    gcanvas::Font* const* mtsdf_fonts = nullptr;
    int font_size = 0;
    bool has_mtsdf_glyph = false;
};

void draw_cell(void* opaque, uint32_t row, uint32_t col, uint32_t foreground,
               uint32_t background, const uint32_t* text, size_t length) {
    auto& frame = *static_cast<Frame*>(opaque);
    if (frame.error) return;
    try {
        const auto x = frame.left + static_cast<float>(col) * frame.cell_width;
        const auto y = frame.top + static_cast<float>(row) * frame.cell_height;
        if (!text) {
            frame.context.set_fill_color(color(background));
            frame.context.fill_rect(x, y, frame.cell_width, frame.cell_height);
        } else if (length && text[0] && text[0] != U' ') {
            frame.has_text = true;
            frame.context.set_fill_color(color(foreground));
            std::u32string glyph;
            for (size_t i = 0; i < length; ++i) glyph.push_back(static_cast<char32_t>(text[i]));
            frame.context.draw_text(x, y, std::move(glyph));
        }
    } catch (...) {
        frame.error = std::current_exception();
    }
}

bool draw_mtsdf(Frame& frame, const canvas_glyph& glyph) {
    if (!frame.mtsdf_fonts || glyph.mtsdf_scalar == 0) return false;
    auto* font = frame.mtsdf_fonts[glyph.atlas];
    if (!font) return false;
    const auto scalar = static_cast<char32_t>(glyph.mtsdf_scalar);
    font->ensure_glyph(scalar);
    const auto& glyphs = font->get_characters();
    const auto found = glyphs.find(scalar);
    if (found == glyphs.end() || found->second.size.get_x() <= 0.0f ||
        found->second.size.get_y() <= 0.0f) return false;
    // Keep the shaped pen and baseline. gCanvas draw_text takes the top of its em box.
    frame.context.set_font(*font);
    frame.context.draw_text(frame.left + static_cast<float>(glyph.x) - glyph.bitmap_left,
        frame.top + static_cast<float>(glyph.y) + static_cast<float>(glyph.bitmap_top - frame.font_size),
        std::u32string(1, scalar));
    return true;
}

int draw_glyph(void* opaque, const canvas_glyph* glyph) {
    auto& frame = *static_cast<Frame*>(opaque);
    try {
        const auto ink = glyph->intrinsic_color ? gcanvas::color(255, 255, 255, glyph->rgba[3])
            : gcanvas::color(glyph->rgba[0], glyph->rgba[1], glyph->rgba[2], glyph->rgba[3]);
        frame.context.set_fill_color(!glyph->intrinsic_color && frame.caption_ink ? *frame.caption_ink : ink);
        if (draw_mtsdf(frame, *glyph)) {
            frame.has_text = frame.has_mtsdf_glyph = true;
            return 1;
        }
        frame.context.draw_image(frame.left + frame.scale * static_cast<float>(glyph->x),
            frame.top + frame.scale * static_cast<float>(glyph->y),
            frame.scale * static_cast<float>(glyph->width), frame.scale * static_cast<float>(glyph->height),
            *frame.atlases[glyph->atlas],
            static_cast<float>(glyph->atlas_x), static_cast<float>(glyph->atlas_y),
            static_cast<float>(glyph->atlas_width), static_cast<float>(glyph->atlas_height), true);
        frame.has_text = true;
        frame.has_color_glyph |= glyph->intrinsic_color != 0;
        return 1;
    } catch (...) {
        frame.error = std::current_exception();
        return 0;
    }
}

gcanvas::Image& upload_atlas(gcanvas::Context& context, const canvas_atlas& atlas) {
    const auto width = static_cast<int>(atlas.width);
    const auto height = static_cast<int>(atlas.height);
    // Glyph tiles have a one-texel guard. Interpolate coverage when gCanvas
    // draws the atlas at a fractional desktop scale.
    if (atlas.channels == 1) {
        const gcanvas::ImageConfig coverage{false, gcanvas::LINEAR, gcanvas::ImageChannelMapping::CoverageR8};
        return context.create_image(width, height, 1, atlas.pixels, atlas.size, coverage);
    }

    // gCanvas samples straight RGBA. ClearTTY stores coverage in all four
    // channels of monochrome tiles, so this also produces white coverage ink.
    std::vector<uint8_t> straight(atlas.size);
    for (size_t i = 0; i < atlas.size; i += 4) {
        const unsigned alpha = atlas.pixels[i + 3];
        if (!alpha) continue;
        for (size_t channel = 0; channel < 3; ++channel) {
            const unsigned component = atlas.pixels[i + channel];
            straight[i + channel] = static_cast<uint8_t>((component * 255u + alpha / 2u) / alpha);
        }
        straight[i + 3] = static_cast<uint8_t>(alpha);
    }
    return context.create_image(width, height, 4, straight.data(), straight.size(), {false, gcanvas::LINEAR});
}

bool has_visible_pixels(gcanvas::Context& context, bool require_chroma) {
    const auto pixels = context.read_pixels();
    for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
        if (require_chroma ? (pixels[i] != pixels[i + 1] || pixels[i] != pixels[i + 2])
            : (pixels[i] || pixels[i + 1] || pixels[i + 2])) return true;
    }
    return false;
}

}

TerminalView::TerminalView(gcanvas::Context& context, const char* font_file, int font_size, bool shaped,
                           bool ligatures, cleartty_font* configured_font, bool mtsdf, GLFWwindow* window)
    : context_(context), window_(window), font_size_(font_size) {
    shaped_font_ = configured_font;
    if (shaped && !shaped_font_) {
        cleartty_font* font = nullptr;
        if (const char* error = canvas_font_open(font_file, static_cast<uint32_t>(font_size), ligatures, &font))
            throw std::runtime_error(error);
        positional_font_.reset(font);
        shaped_font_ = font;
    }
    if (shaped_font_) {
        if (const char* error = canvas_font_atlases(shaped_font_, &atlases_)) throw std::runtime_error(error);
        cell_width_ = static_cast<int>(atlases_.cell_width);
        cell_height_ = static_cast<int>(atlases_.cell_height);
        for (size_t i = 0; i < atlases_.count; ++i) {
            atlas_images_[i] = &upload_atlas(context_, atlases_.slots[i]);
            if (!mtsdf) continue;
            const vstr source = canvas_font_mtsdf_source(shaped_font_, i);
            if (!source.len) continue;
            auto& font = context_.create_font(reinterpret_cast<const unsigned char*>(source.data), source.len);
            if (font.is_msdf()) {
                mtsdf_fonts_[i] = &font;
                has_mtsdf_fonts_ = true;
            }
        }
        return;
    }
    canvas_font_ = &context_.create_font(font_file);
    context_.set_font(*canvas_font_);
    context_.set_font_size(font_size);
    const auto metrics = context_.measure_text("M");
    if (!(metrics.get_x() >= 1 && metrics.get_x() <= 256 &&
          metrics.get_y() >= 1 && metrics.get_y() <= 256))
        throw std::runtime_error("Invalid font metrics");
    cell_width_ = static_cast<int>(std::ceil(metrics.get_x()));
    cell_height_ = static_cast<int>(std::ceil(metrics.get_y()));
}

void TerminalView::prepare_frame() const {
    if (!window_) return;
    // gCanvas uploads lazily generated glyphs while queuing draws, before draw_frame().
    if (glfwGetCurrentContext() != window_) glfwMakeContextCurrent(window_);
    // The SDK's resize callback may have updated the previously current window's viewport.
    int width = 0, height = 0;
    glfwGetFramebufferSize(window_, &width, &height);
    glViewport(0, 0, width, height);
}

uint32_t TerminalView::caption_row(std::string_view text, const cleartty_render_state** snapshot) {
    if (!caption_) {
        canvas_caption* owner = nullptr;
        if (const char* error = canvas_caption_open(&owner)) throw std::runtime_error(error);
        caption_.reset(owner);
    }
    uint32_t columns = 0;
    if (const char* error = canvas_caption_prepare(caption_.get(), vstr_from_buf(text.data(), text.size()),
            &columns, snapshot)) throw std::runtime_error(error);
    return columns;
}

float TerminalView::measure_caption(std::string_view text) {
    if (text.empty()) return 0;
    if (!shaped_font_) return context_.measure_text(std::string(text)).get_x();
    return static_cast<float>(caption_row(text, nullptr)) * cell_width_ * caption_height / cell_height_;
}

void TerminalView::draw_caption(float x, float y, std::string_view text, const gcanvas::color& ink) {
    if (text.empty()) return;
    if (!shaped_font_) {
        context_.set_fill_color(ink);
        context_.draw_text(x, y, std::string(text));
        return;
    }
    const cleartty_render_state* snapshot = nullptr;
    caption_row(text, &snapshot);
    Frame frame{context_, static_cast<float>(cell_width_), static_cast<float>(cell_height_),
        x, y, atlas_images_.data(), {}};
    frame.scale = caption_height / cell_height_;
    frame.caption_ink = &ink;
    const char* error = canvas_font_draw(shaped_font_, &atlases_, snapshot, 0, draw_glyph, &frame);
    if (frame.error) std::rethrow_exception(frame.error);
    if (error) throw std::runtime_error(error);
}

bool TerminalView::draw(const cleartty_render_state& snapshot, bool show_cursor, SmokeCheck check,
                        TerminalViewport viewport, size_t ordinal) {
    Frame frame{context_, static_cast<float>(cell_width_), static_cast<float>(cell_height_),
        static_cast<float>(viewport.left), static_cast<float>(viewport.top), atlas_images_.data(), {}};
    context_.set_rect_mask(frame.left, frame.top, static_cast<float>(viewport.width), static_cast<float>(viewport.height));
    context_.set_fill_color(color(snapshot.background_color));
    context_.fill_rect(frame.left, frame.top, static_cast<float>(viewport.width), static_cast<float>(viewport.height));
    canvas_cursor cursor{};
    const auto cells = [&](canvas_cell_pass pass) {
        const char* error = canvas_visit_snapshot(&snapshot, pass, draw_cell, &frame, &cursor);
        if (frame.error) std::rethrow_exception(frame.error);
        if (error) throw std::runtime_error(error);
    };
    auto& images = images_[ordinal];
    images.prepare(context_, snapshot);
    const auto image_layer = [&](ImageLayer layer) {
        return images.draw(context_, layer, frame.cell_width, frame.cell_height, frame.left, frame.top);
    };
    bool drew_image = false;
    if (images.has(ImageLayer::BelowBackground)) {
        cells(CANVAS_DEFAULT_BACKGROUNDS);
        drew_image = image_layer(ImageLayer::BelowBackground);
        cells(CANVAS_EXPLICIT_BACKGROUNDS);
    } else {
        cells(CANVAS_ALL_BACKGROUNDS);
    }
    drew_image |= image_layer(ImageLayer::BehindText);
    if (shaped_font_) {
        if (has_mtsdf_fonts_) {
            frame.mtsdf_fonts = mtsdf_fonts_.data();
            frame.font_size = font_size_;
            context_.set_font_size(font_size_);
        }
        const char* error = canvas_font_draw(shaped_font_, &atlases_, &snapshot,
            has_mtsdf_fonts_, draw_glyph, &frame);
        if (frame.has_mtsdf_glyph) context_.use_default_font();
        if (frame.error) std::rethrow_exception(frame.error);
        if (error) throw std::runtime_error(error);
    } else {
        context_.set_font(*canvas_font_);
        context_.set_font_size(font_size_);
        cells(CANVAS_TEXT);
        frame.has_mtsdf_glyph = frame.has_text && canvas_font_->is_msdf();
    }
    if (show_cursor && cursor.visible) {
        context_.set_fill_color(color(snapshot.cursor_color));
        context_.fill_rect(frame.left + static_cast<float>(cursor.col) * frame.cell_width,
            frame.top + (static_cast<float>(cursor.row) + 1) * frame.cell_height - 2, frame.cell_width, 2);
    }
    drew_image |= image_layer(ImageLayer::AboveText);
    context_.remove_rect_mask();
    return (check == SmokeCheck::Text && frame.has_text) || (check == SmokeCheck::Image && drew_image) ||
        (check == SmokeCheck::Color && frame.has_color_glyph) ||
        (check == SmokeCheck::Mtsdf && frame.has_mtsdf_glyph);
}

bool TerminalView::present(size_t pane_count, SmokeCheck check, bool has_smoke_content) {
    for (size_t i = pane_count; i < images_.size(); ++i) images_[i].clear();
    context_.draw_frame();
    const bool verified = has_smoke_content && has_visible_pixels(context_, check == SmokeCheck::Color);
    context_.present_frame();
    return verified;
}

}
