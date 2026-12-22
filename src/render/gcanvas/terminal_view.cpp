#include "terminal_view.hpp"

#include <cleartty/render_state.h>
#include <gcanvas/context.hpp>
#include "window_impl.hpp"
#include <algorithm>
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

TerminalView::TerminalView(gcanvas::Context& context, const char* font_file, int font_size, bool ligatures,
                           cleartty_font* configured_font, bool mtsdf)
    : context_(context), font_size_(font_size) {
    shaped_font_ = configured_font;
    if (!shaped_font_) {
        cleartty_font* font = nullptr;
        if (const char* error = canvas_font_open(font_file, static_cast<uint32_t>(font_size), ligatures, &font))
            throw std::runtime_error(error);
        positional_font_.reset(font);
        shaped_font_ = font;
    }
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
}

// gView 0.0.17 exposes the GLFW accessor only on its desktop implementation.
// Use the matching source header and keep this dependency in one translation unit.
GLFWwindow* desktop_window(gcanvas::Window& window) {
    return dynamic_cast<gcanvas::WindowImpl&>(window).getGLFWWindow();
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
    return static_cast<float>(caption_row(text, nullptr)) * cell_width_ * caption_height / cell_height_;
}

void TerminalView::draw_caption(float x, float y, std::string_view text, const gcanvas::color& ink) {
    if (text.empty()) return;
    const cleartty_render_state* snapshot = nullptr;
    caption_row(text, &snapshot);
    Frame frame{context_, static_cast<float>(cell_width_), static_cast<float>(cell_height_),
        x, y, atlas_images_.data(), {}};
    frame.scale = caption_height / cell_height_;
    frame.caption_ink = &ink;
    const char* error = canvas_font_draw(shaped_font_, &atlases_, snapshot, &glyphs_, 0, draw_glyph, &frame);
    if (frame.error) std::rethrow_exception(frame.error);
    if (error) throw std::runtime_error(error);
}

void TerminalView::prepare_font_sample(cleartty_font* font, std::string_view text) {
    canvas_atlas_set atlases{};
    if (const char* error = canvas_font_atlases(font, &atlases)) throw std::runtime_error(error);
    const cleartty_render_state* snapshot = nullptr;
    const auto columns = caption_row(text, &snapshot);
    sample_glyphs_.clear();
    const auto collect = [](void* data, const canvas_glyph* glyph) -> int {
        try {
            static_cast<std::vector<canvas_glyph>*>(data)->push_back(*glyph);
            return 1;
        } catch (...) { return 0; }
    };
    if (const char* error = canvas_font_draw(font, &atlases, snapshot, &glyphs_, 0, collect, &sample_glyphs_))
        throw std::runtime_error(error);
    // The font loader rasterizes whole faces. Retain just the sample's coverage
    // tiles in one window-owned texture, with a guard pixel for linear filtering.
    constexpr uint32_t edge = 1024;
    std::vector<uint8_t> pixels(edge * edge);
    uint32_t x = 1, y = 1, shelf = 0;
    for (auto& glyph : sample_glyphs_) {
        if (x + glyph.atlas_width >= edge) {
            x = 1;
            y += shelf + 2;
            shelf = 0;
        }
        if (x + glyph.atlas_width >= edge || y + glyph.atlas_height >= edge)
            throw std::runtime_error("Font sample is too large");
        const auto& atlas = atlases.slots[glyph.atlas];
        for (uint32_t row = 0; row < glyph.atlas_height; ++row) {
            const size_t offset = (glyph.atlas_y + row) * atlas.width + glyph.atlas_x;
            for (uint32_t col = 0; col < glyph.atlas_width; ++col)
                pixels[(y + row) * edge + x + col] = atlas.pixels[(offset + col + 1) * atlas.channels - 1];
        }
        glyph.atlas = 0;
        glyph.atlas_x = x;
        glyph.atlas_y = y;
        glyph.intrinsic_color = 0;
        x += glyph.atlas_width + 2;
        shelf = std::max(shelf, glyph.atlas_height);
    }
    if (sample_image_) sample_image_->update_data(pixels.data(), pixels.size());
    else sample_image_ = &context_.create_image(edge, edge, 1, pixels.data(), pixels.size(),
        {false, gcanvas::LINEAR, gcanvas::ImageChannelMapping::CoverageR8});
    sample_width_ = static_cast<float>(columns * atlases.cell_width);
    sample_height_ = static_cast<float>(atlases.cell_height);
}

void TerminalView::draw_font_sample(TerminalViewport box, const gcanvas::color& ink) {
    if (sample_width_ <= 0 || box.width <= 0 || box.height <= 0) return;
    Frame frame{context_, 0, 0, static_cast<float>(box.left), static_cast<float>(box.top), &sample_image_, {}};
    frame.scale = std::min({1.f, box.width / sample_width_, box.height / sample_height_});
    frame.top += std::round((box.height - sample_height_ * frame.scale) / 2);
    frame.caption_ink = &ink;
    for (const auto& glyph : sample_glyphs_) {
        if (!draw_glyph(&frame, &glyph)) std::rethrow_exception(frame.error);
    }
}

bool TerminalView::draw(const cleartty_render_state& snapshot, bool show_cursor, SmokeCheck check,
                        TerminalViewport viewport, size_t ordinal) {
    Frame frame{context_, static_cast<float>(cell_width_), static_cast<float>(cell_height_),
        static_cast<float>(viewport.left), static_cast<float>(viewport.top), atlas_images_.data(), {}};
    context_.set_rect_mask(frame.left, frame.top, static_cast<float>(viewport.width), static_cast<float>(viewport.height));
    context_.set_fill_color(color(snapshot.background_color));
    context_.fill_rect(frame.left, frame.top, static_cast<float>(viewport.width), static_cast<float>(viewport.height));
    enum class Background { All, Default, Explicit };
    const auto backgrounds = [&](Background pass) {
        for (uint32_t row = 0; row < snapshot.rows; ++row) {
            for (uint32_t col = 0; col < snapshot.cols; ++col) {
                const auto& cell = snapshot.cells[static_cast<size_t>(row) * snapshot.cols + col];
                const bool inverse = (cell.attrs & CLEARTTY_ATTR_INVERSE) != 0;
                const bool painted = inverse || (cell.attrs & CLEARTTY_ATTR_BACKGROUND_SET) != 0;
                if ((pass == Background::Default && painted) || (pass == Background::Explicit && !painted)) continue;
                context_.set_fill_color(color(inverse ? cell.foreground : cell.background));
                context_.fill_rect(frame.left + col * frame.cell_width, frame.top + row * frame.cell_height,
                    frame.cell_width, frame.cell_height);
            }
        }
    };
    auto& images = images_[ordinal];
    images.prepare(context_, snapshot);
    const auto image_layer = [&](ImageLayer layer) {
        return images.draw(context_, layer, frame.cell_width, frame.cell_height, frame.left, frame.top);
    };
    bool drew_image = false;
    if (images.has(ImageLayer::BelowBackground)) {
        backgrounds(Background::Default);
        drew_image = image_layer(ImageLayer::BelowBackground);
        backgrounds(Background::Explicit);
    } else {
        backgrounds(Background::All);
    }
    drew_image |= image_layer(ImageLayer::BehindText);
    if (has_mtsdf_fonts_) {
        frame.mtsdf_fonts = mtsdf_fonts_.data();
        frame.font_size = font_size_;
        context_.set_font_size(font_size_);
    }
    const char* error = canvas_font_draw(shaped_font_, &atlases_, &snapshot, &glyphs_,
        has_mtsdf_fonts_, draw_glyph, &frame);
    if (frame.has_mtsdf_glyph) context_.use_default_font();
    if (frame.error) std::rethrow_exception(frame.error);
    if (error) throw std::runtime_error(error);
    if (show_cursor && snapshot.cursor_visible) {
        context_.set_fill_color(color(snapshot.cursor_color));
        context_.fill_rect(frame.left + static_cast<float>(snapshot.cursor_col) * frame.cell_width,
            frame.top + (static_cast<float>(snapshot.cursor_row) + 1) * frame.cell_height - 2, frame.cell_width, 2);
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
