#include "lettering.hpp"
#include "ipc.hpp"
#include <atomic>
#include <algorithm>

// iPadOS has no desktop worker executable. Reuse the same immutable snapshots,
// job keys and background coordinator. Never render during UIKit input dispatch.
namespace retas::studio::ipc {
struct Child::Impl {
    std::atomic_bool stopped{};
};
Child::Child(const std::filesystem::path&) : impl_(std::make_unique<Impl>()) {
}
Child::~Child() = default;
void Child::interrupt() noexcept {
    impl_->stopped = true;
}
Result Child::render(const RenderKey& key, const DocumentData& data, unsigned) {
    auto poll = [this] {
        if (impl_->stopped.load())
            throw std::runtime_error("Preview canceled");
    };
    poll();
    PreviewOptions options;
    options.minimum_line_width = key.minimum_width;
    options.drawing_vector_antialias = key.antialias;
    options.motion_check = key.motion_check;
    options.motion_show_shadow = key.motion_check && key.motion_show_shadow;
    options.stylos_score_pixels = key.motion_check;
    options.drawing_plane_inks = true;
    auto display = lettering::worker_copy(data);
    // The desktop forwards the compressed bytes to the worker process.
    // Here expand them in a private render snapshot so prefetching a cut
    // does not leave every source tile resident in the editor.
    const auto has_packed = [](const Layer& layer) {
        return std::ranges::any_of(layer.planes, [](const Plane& plane) {
            return plane.raster && std::ranges::any_of(plane.raster->tiles, [](const auto& tile) {
                       return !tile.second.encoded().empty();
                   });
        });
    };
    if (!display && std::ranges::any_of(data.layers, has_packed))
        display = data;
    if (display) {
        for (auto& layer : display->layers)
            for (auto& plane : layer.planes) {
                if (!plane.raster)
                    continue;
                for (auto& [_, tile] : plane.raster->tiles) {
                    poll();
                    if (!tile.encoded().empty())
                        tile.detach();
                }
            }
    }
    PreviewScene scene(display ? *display : data, nullptr, {}, options);
    Result result;
    result.key = key;
    result.background = scene.background();
    auto image = scene.render_layers(key.region);
    poll();
    const auto& pixels = image.pixels();
    if (key.thumbnail) {
        result.thumbnail =
            reduce({reinterpret_cast<const std::uint8_t*>(pixels.data()), pixels.size() * sizeof(PreviewPixel)},
                   key.region.width,
                   key.region.height,
                   result.background,
                   *key.thumbnail);
    }
    if (key.thumbnail && key.thumbnail->retain_sparse)
        result.sparse = SparsePreview::pack(
            {reinterpret_cast<const std::uint8_t*>(pixels.data()), pixels.size() * sizeof(PreviewPixel)});
    if (!key.thumbnail || !key.thumbnail->only)
        result.pixels = pixels;
    return result;
}
} // namespace retas::studio::ipc
