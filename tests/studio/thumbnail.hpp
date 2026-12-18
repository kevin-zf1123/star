#pragma once
#include "support.hpp"
#include "retas/studio/render.hpp"
#include <algorithm>
namespace retas::studio::test {
inline void check_thumbnail(
    RenderService& renderer, const Drawing& item, Rect r, int bound_w, int bound_h, std::size_t w, std::size_t h) {
    auto& doc = *item.document;
    const PreviewScene scene(doc.data);
    const auto source = scene.render_layers(r);
    const auto bg = scene.background();
    const auto& pixels = source.pixels();
    std::vector<std::uint8_t> expected;
    // Compare with a full serial page converted pixel by pixel, before
    // averaging the source area contributing to each film-strip sample.
    for (std::size_t y = 0; y < h; ++y) {
        for (std::size_t x = 0; x < w; ++x) {
            std::array<std::uint64_t, 3> rgb{};
            std::uint64_t count{};
            for (std::size_t j = y * r.height / h; j < (y + 1) * r.height / h; ++j) {
                for (std::size_t i = x * r.width / w; i < (x + 1) * r.width / w; ++i) {
                    auto sample = pixels[j * r.width + i];
                    const auto value =
                        bg ? preview_display(sample, Pixel::rgba8(bg->r, bg->g, bg->b)) : preview_display(sample);
                    rgb[0] += value.r >> 8;
                    rgb[1] += value.g >> 8;
                    rgb[2] += value.b >> 8;
                    ++count;
                }
            }
            for (auto channel : rgb)
                expected.push_back(std::uint8_t(channel / count));
            expected.push_back(255);
        }
    }
    if (auto sparse = SparsePreview::pack({reinterpret_cast<const std::uint8_t*>(pixels.data()),
                                           pixels.size()*sizeof(PreviewPixel)}))
        require(sparse->expand() == pixels, "sparse render altered alpha or RGB");
    for (bool only : {true, false}) {
        RenderKey key{{item.id, doc.state_generation()}, r, false, true, ThumbnailRequest{bound_w, bound_h, only}};
        renderer.submit(key, doc, !only);
        auto out = renderer.wait();
        require(out.error.empty() && out.key == key && out.thumbnail.width == int(w) &&
                    out.thumbnail.height == int(h) && std::ranges::equal(expected, out.thumbnail.rgba),
                "thumbnail display pixels or fitted extent");
        require(only ? out.pixels.empty() : out.pixels == pixels, "full-size output intent");
    }
}
} // namespace retas::studio::test
