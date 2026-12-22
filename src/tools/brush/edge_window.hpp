#pragma once
#include "effects.hpp"
namespace retas::brush::plot {
// Window extrema for the classic watercolour edge. Squared distances
// remain integer until the final edge profile is evaluated.
struct EdgeSample {
    std::int64_t distance2;
    int maximum;
    bool operator==(const EdgeSample&) const = default;
};
class EdgeWindow {
    struct Row {
        int distance, maximum;
    };
    struct Site {
        int row;
        std::int64_t offset, first;
    };
    Rect area_{};
    std::vector<Row> rows_;
    std::vector<EdgeSample> output_;
    std::vector<int> queue_, values_;
    std::vector<Site> sites_;

public:
    void build(const MaterialSurface&, Rect area, const Raster&, int radius);
    EdgeSample at(int x, int y) const { return output_.at(std::size_t(y - area_.y) * area_.width + (x - area_.x)); }
};
}  // namespace retas::brush::plot
