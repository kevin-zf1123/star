#pragma once
#include "retas/raster_stroke_constraints.hpp"
#include "retas/vector_brush_stroke.hpp"
#include "../../vector/geometry/vector_mask_contour.hpp"
namespace retas::raster_constraint_detail {
struct PathHit {
    std::size_t span{};
    float t{};
    VectorFaceVertex point;
    std::int64_t distance{};
};
class StrokeConstraint {
    std::shared_ptr<const StylosStrokeGuides> guides_;
    std::optional<std::size_t> path_;
    PathHit anchor_{};
    StylosInputPlatform platform_;
    bool overlay_{};

public:
    StrokeConstraint(std::shared_ptr<const StylosStrokeGuides> guides, StylosInputPlatform platform)
        : guides_(std::move(guides)), platform_(platform) {}
    bool active() const { return path_.has_value() || overlay_; }
    bool ruler() const { return path_.has_value(); }
    VectorFaceVertex press(ContinuousViewPoint client, VectorFaceVertex raw, vector_probe_detail::Budget);
    std::vector<VectorFaceVertex> trace(VectorFaceVertex, vector_probe_detail::Budget);
    VectorFaceVertex snap(VectorFaceVertex point, VectorFaceVertex on_miss, vector_probe_detail::Budget) const;
};
std::vector<vector_mask_detail::StrokeSample> packets(const RasterStrokeConstraints&, std::uint32_t flags,
                                                      std::span<const VectorBrushStrokeSample>, bool pressure,
                                                      bool average, vector_probe_detail::Budget);
}  // namespace retas::raster_constraint_detail
