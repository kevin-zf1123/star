#pragma once
#include "retas/brush/engine.hpp"
#include <functional>
namespace retas::brush {
// The contact worker is the sole owner while capture is live. Publication
// drops the scene and all negative lookups, leaving immutable touched tiles
// shared by history, replay and the save worker.
struct ReferenceTiles {
    static constexpr int side = 128;
    unsigned tolerance{}, method{};
    int growth{};
    mutable std::map<TileCoord, Image> tiles;
    std::function<Image(TileCoord)> load;
    ReferenceTiles(const Style&, double dpi);
    const Mask* get(TileCoord) const;
    void freeze();
    Pixel pixel(int x, int y) const;
};
std::shared_ptr<ReferenceTiles> capture_references(const DocumentData&, const Style&, bool filtered = false);
class ReferenceMask {
    Rect box_{};
    std::vector<std::uint8_t> state_, alpha_;
    std::vector<std::size_t> queue_;
    std::vector<float> source_, scaled_;
    void grow(const ReferenceTiles&);

public:
    bool prepare(const Stroke&, Rect footprint, double x, double y, const Raster&);
    bool contains(int x, int y) const {
        return box_.contains(x, y) && state_[std::size_t(y - box_.y) * box_.width + x - box_.x] == 2;
    }
};
}  // namespace retas::brush
