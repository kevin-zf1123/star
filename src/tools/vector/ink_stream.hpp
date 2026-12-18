#pragma once
#include "stylos_append.hpp"
#include "../../vector/render/vector_stored_line.hpp"
#include "../../vector/geometry/vector_mask_contour.hpp"
#include <deque>

namespace retas::ink_detail {
inline bool outside_page(const BaseInfo& page,ContinuousViewPoint point) {
    return point.x<0 || point.y<0 || point.x>=page.width() || point.y>=page.height();
}
struct Parameters {
    float radius;
    bool variable, mean, sharpen;
    vector_mask_detail::StrokeSamplingSettings sampling;
    int snap_radius{};
    bool magnet{};
    StylosInputPlatform input_platform{StylosInputPlatform::Win32};
    std::shared_ptr<const StylosStrokeGuides> guides;
};
Parameters parameters(const Layer&, const StylosPenSettings&, const VectorBrushStrokeView&);
struct Run {
    vector_render_detail::StoredLinePlane frozen, tip;
    std::size_t total{}, settled{};
};
// The sampler's Main emissions fix the interior of the stroke. Its leading
// endpoint is still mutable until the following span resolves the join.
class PenStream {
    struct State;
    std::unique_ptr<State> state_;

public:
    PenStream(const DocumentData&,
              const StylosPenSettings&,
              const VectorBrushStrokeView&,
              std::uint64_t color,
              VectorBrushStrokeSample);
    ~PenStream();
    void move(VectorBrushStrokeSample);
    Run extend(VectorBrushStrokeSample, bool tablet, bool release);
    Layer finish();
};
} // namespace retas::ink_detail
