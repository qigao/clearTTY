#include "terminal_images.hpp"

#include <gcanvas/context.hpp>
#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

namespace cleartty {
namespace {

ImageLayer layer_of(int32_t z) {
    if (z < std::numeric_limits<int32_t>::min() / 2) return ImageLayer::BelowBackground;
    return z < 0 ? ImageLayer::BehindText : ImageLayer::AboveText;
}

uint32_t padded_extent(uint32_t size, uint32_t edge) {
    return std::min(size + 2, edge);
}

}

void TerminalImages::prepare(gcanvas::Context& context, const cleartty_render_state& snapshot) {
    draws_.clear();
    for (size_t i = 0; i < canvas_image_count(&snapshot); ++i) {
        canvas_image_draw draw{};
        const int visible = canvas_image_at(&snapshot, i, &draw);
        if (visible < 0) throw std::runtime_error("Invalid terminal image snapshot");
        if (visible > 0) draws_.push_back(draw);
    }
    if (draws_.empty()) {
        clear();
        return;
    }
    std::stable_sort(draws_.begin(), draws_.end(), [](const auto& left, const auto& right) {
        if (left.z != right.z) return left.z < right.z;
        return left.image_id < right.image_id;
    });

    std::vector<const canvas_image_draw*> sources;
    for (const auto& draw : draws_) {
        if (std::none_of(sources.begin(), sources.end(), [&](const auto* source) {
            return source->identity == draw.identity;
        })) sources.push_back(&draw);
    }
    if (sources.size() == slots_.size() && std::all_of(sources.begin(), sources.end(), [&](const auto* source) {
        return std::any_of(slots_.begin(), slots_.end(), [&](const Slot& slot) {
            return slot.identity == source->identity;
        });
    })) return;

    std::stable_sort(sources.begin(), sources.end(), [](const auto* left, const auto* right) {
        if (left->height != right->height) return left->height > right->height;
        return left->width > right->width;
    });
    upload(context, snapshot, sources);
}

void TerminalImages::clear() {
    draws_.clear();
    slots_.clear();
    refs_.reset();
}

void TerminalImages::upload(gcanvas::Context& context, const cleartty_render_state& snapshot,
    const std::vector<const canvas_image_draw*>& sources) {
    struct Packed {
        uint32_t x, y, width, height;
    };
    std::vector<Packed> packed;
    packed.reserve(sources.size());
    size_t selected = 0;
    for (; selected < edges_.size(); ++selected) {
        const uint32_t edge = edges_[selected];
        uint32_t x = 0, y = 0, shelf = 0;
        packed.clear();
        for (const auto* source : sources) {
            if (source->width > edge || source->height > edge) break;
            const auto width = padded_extent(source->width, edge);
            const auto height = padded_extent(source->height, edge);
            if (width > edge - x) {
                y += shelf;
                x = shelf = 0;
            }
            if (height > edge - y) break;
            packed.push_back({x, y, width, height});
            shelf = std::max(shelf, height);
            x += width;
        }
        if (packed.size() == sources.size()) break;
    }
    if (selected == edges_.size()) throw std::runtime_error("Terminal images exceed the gCanvas atlas capacity");

    const uint32_t edge = edges_[selected];
    constexpr size_t channels = 4;
    std::vector<uint8_t> pixels(static_cast<size_t>(edge) * edge * channels);
    std::vector<Slot> slots;
    slots.reserve(sources.size());
    for (size_t i = 0; i < sources.size(); ++i) {
        const auto& source = *sources[i];
        const auto& rect = packed[i];
        const uint32_t gutter_x = rect.width > source.width;
        const uint32_t gutter_y = rect.height > source.height;
        const size_t row_bytes = static_cast<size_t>(source.width) * channels;
        for (uint32_t row = 0; row < rect.height; ++row) {
            const uint32_t source_row = std::min(row > gutter_y ? row - gutter_y : 0, source.height - 1);
            const auto* input = source.rgba + source_row * row_bytes;
            auto* output = pixels.data() + (static_cast<size_t>(rect.y + row) * edge + rect.x) * channels;
            if (gutter_x) std::memcpy(output, input, channels);
            std::memcpy(output + gutter_x * channels, input, row_bytes);
            if (rect.width > source.width + gutter_x)
                std::memcpy(output + (source.width + gutter_x) * channels, input + row_bytes - channels, channels);
        }
        slots.push_back({source.identity, rect.x + gutter_x, rect.y + gutter_y});
    }

    canvas_image_refs* retained = nullptr;
    if (const char* error = canvas_image_retain(&snapshot, &retained)) throw std::runtime_error(error);
    decltype(refs_) refs(retained, canvas_image_release);
    auto*& texture = textures_[selected];
    if (texture) texture->update_data(pixels.data(), pixels.size());
    else texture = &context.create_image(static_cast<int>(edge), static_cast<int>(edge), channels,
        pixels.data(), pixels.size());
    active_texture_ = texture;
    slots_ = std::move(slots);
    refs_ = std::move(refs);
}

bool TerminalImages::has(ImageLayer layer) const {
    return std::any_of(draws_.begin(), draws_.end(), [&](const auto& draw) { return layer_of(draw.z) == layer; });
}

bool TerminalImages::draw(gcanvas::Context& context, ImageLayer layer, float cell_width, float cell_height,
                          float left, float top) const {
    bool submitted = false;
    for (const auto& draw : draws_) {
        if (layer_of(draw.z) != layer) continue;
        const auto slot = std::find_if(slots_.begin(), slots_.end(), [&](const Slot& item) {
            return item.identity == draw.identity;
        });
        if (slot == slots_.end()) throw std::runtime_error("Missing terminal image from the gCanvas atlas");
        const float width = static_cast<float>(draw.width), height = static_cast<float>(draw.height);
        context.draw_image(left + draw.x * cell_width, top + draw.y * cell_height, draw.w * cell_width, draw.h * cell_height,
            *active_texture_, static_cast<float>(slot->x) + draw.u * width,
            static_cast<float>(slot->y) + draw.v * height, draw.uw * width, draw.vh * height);
        submitted = true;
    }
    return submitted;
}

}
