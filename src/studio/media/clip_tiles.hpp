#pragma once
#include "clip_store.hpp"
#include "retas/brush/engine.hpp"
#include <functional>
#include <variant>

namespace retas::studio::media::clip_detail {
Id brush_mipmap(ClipStore&, const brush::Mask&);
// A plain raster supplies straight channels. Only composed content needs a
// preview renderer. The source document owns its pixels for the whole write.
using RasterSource = std::reference_wrapper<const retas::Raster>;
struct MaskSurface {
    const retas::Raster& pixels;
    int x{}, y{};
    bool inverted{};
};
using TileSource = std::variant<RasterSource, PreviewScene, MaskSurface>;
TileSource layer_source(const DocumentData&, std::size_t layer, std::optional<std::size_t> plane = {});
class ClipTiles {
    ClipStore& file_;
    int width_, height_, scale_{1}, offscreen_{2}, level_{1};
    int preview_width_, preview_height_;
    Bytes preview_;
    bool paper_{};
    void grid(int owner, int width, int height, const TileSource*, unsigned opacity, Id existing = 0,
              bool mask_level = false);
    void thumbnail(int owner, int id);

public:
    ClipTiles(ClipStore&, int width, int height);
    void mipmap(int id, int owner, int width, int height, const TileSource*, unsigned opacity);
    void layer(int owner, const TileSource*, unsigned preview_opacity, bool allocate_ids = false);
    void paper(int owner, const ClipPaper&);
    void mask(Id owner, const retas::Raster* pixels, int x, int y, bool inverted, bool enabled,
              const Layer* previous = nullptr, bool rewrite_pixels = true);
    void label(Id owner, std::optional<std::uint32_t> rgb);
    void rewrite(Id owner, Id base, Id thumbnail, const TileSource&);
    void preview_art(const ImportedAnimation&);
    void preview_layer(const PreviewScene&, unsigned opacity);
    void background(const ClipPaper&);
    void preview();
};
}  // namespace retas::studio::media::clip_detail
