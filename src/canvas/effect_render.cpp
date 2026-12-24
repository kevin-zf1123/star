#include "effect_render.hpp"
#include "layer_composite.hpp"
#include "parallel.hpp"
#include <algorithm>
#include <bit>
#include <stdexcept>

namespace retas::canvas {
namespace {
template <class F> void blocks(std::size_t size, std::stop_token stop, F f) {
    constexpr std::size_t block = 32768;
    parallel_tiles((size + block - 1) / block, size > block, stop, [&](auto n) {
        auto first = n * block, last = std::min(size, first + block);
        for (auto i = first; i < last; ++i)
            f(i);
    });
}
PreviewPixel input_pixel(PreviewPixel p) {
    if (!p.a)
        return {0, 0, 0, 0};
    if (p.a == 255)
        return p;
    const auto straight = straight_color(p);
    return {std::uint8_t(straight.r >> 8), std::uint8_t(straight.g >> 8), std::uint8_t(straight.b >> 8), p.a};
}
}  // namespace
void effect_input(const PreviewImage& image, std::span<fx::Word> out, std::stop_token stop) {
    const auto& pixels = image.pixels();
    if (pixels.size() != out.size())
        throw std::invalid_argument("fx.invalid");
    blocks(pixels.size(), stop, [&](std::size_t i) {
        const auto p = input_pixel(pixels[i]);
        out[i] = unsigned(p.r) | (unsigned(p.g) << 8) | (unsigned(p.b) << 16) | (unsigned(p.a) << 24);
    });
}
void effect_rgba(const PreviewImage& image, std::span<std::uint8_t> out, std::stop_token stop) {
    const auto& pixels = image.pixels();
    if (out.size() % 4 || pixels.size() != out.size() / 4)
        throw std::invalid_argument("fx.invalid");
    blocks(pixels.size(), stop, [&](std::size_t i) {
        const auto p = input_pixel(pixels[i]);
        out[4 * i] = p.r;
        out[4 * i + 1] = p.g;
        out[4 * i + 2] = p.b;
        out[4 * i + 3] = p.a;
    });
}
void effect_output(std::span<const fx::Word> data, PreviewImage& out, std::stop_token stop) {
    auto pixels = out.writable_pixels();
    if (data.size() != pixels.size())
        throw std::invalid_argument("fx.invalid");
    blocks(pixels.size(), stop, [&](std::size_t i) {
        const fx::Word w = data[i];
        PreviewPixel p{std::uint8_t(w), std::uint8_t(w >> 8), std::uint8_t(w >> 16), std::uint8_t(w >> 24)};
        pixels[i] = p.a == 255 ? p : preview_behind({}, p);
    });
}
void apply_effects(PreviewImage& page, const fx::Stack& stack, std::stop_token stop, double dpi) {
    if (!stack.active())
        return;
    auto area = page.bounds();
    std::vector<fx::Word> source(page.pixels().size()), output(source.size());
    effect_input(page, source, stop);
    fx::Host host;
    host.run({area.width, area.height, 1, dpi}, stack, source, output, 0, stop);
    effect_output(output, page, stop);
}
bool needs_whole_page(const fx::Stack& stack) {
    return std::ranges::any_of(stack.nodes, [](const fx::Node& n) {
        return n.enabled && n.opacity > 0 &&
               ((n.mask && n.mask_enabled) || fx::describe(n.op).group != fx::Group::Tone ||
                n.op == fx::Op::AutoLevels || n.op == fx::Op::Match);
    });
}
Raster filtered_raster(const DocumentData& data, int depth, std::stop_token stop, bool white) {
    PreviewOptions options;
    options.drawing_plane_inks = true;
    options.drawing_vector_antialias = true;
    options.reference_stop = stop;
    PreviewScene scene(data, nullptr, {}, options);
    const auto w = data.base.width(), h = data.base.height();
    auto image = scene.render_layers({0, 0, w, h});
    Raster out(w, h, depth, data.base.dpi);
    const auto base = scene.background().value_or(PreviewPixel{255, 255, 255, 255});
    const auto paper = Pixel::rgba8(base.r, base.g, base.b);
    for (int y = 0; y < h; ++y) {
        if (stop.stop_requested())
            throw std::runtime_error("fx.cancelled");
        for (int x = 0; x < w; ++x) {
            auto value = image.pixel(x, y);
            if (white || value.a)
                out.set_pixel(x, y, white ? preview_display(value, paper) : straight_color(value));
        }
    }
    return out;
}
}  // namespace retas::canvas
