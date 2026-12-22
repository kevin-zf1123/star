#pragma once
#include "retas/vector_brush_stroke.hpp"
#include "vector_eraser_stroke.hpp"
#include "../../vector/geometry/vector_mask_region.hpp"
#include "../../vector/render/vector_mask_render.hpp"
#include "../raster/raster_stroke_constraints.hpp"
namespace retas::vector_brush_detail {
// 539A80/61F830: ClickColor truncates raw coordinates independently of Stroke
// floor mapping. The first current-child physical containing Face wins; a
// non-Solid result disables MaskMode, while a miss returns enabled color0.
vector_graph_detail::P click_point(const Layer&, ContinuousViewPoint, const VectorBrushStrokeView&);
std::optional<std::uint64_t> click_color(const VectorPaintArchive&, const Layer&, vector_graph_detail::P,
                                         vector_probe_detail::Budget);
class PenMagnet;
class StrokeAverage {
    std::array<std::pair<VectorFaceVertex, float>, 5> samples_{};
    std::size_t next_{}, count_{};
    StylosInputPlatform profile_;

public:
    explicit StrokeAverage(StylosInputPlatform profile) : profile_(profile) {}
    std::pair<VectorFaceVertex, float> add(VectorFaceVertex, float);
    std::size_t count() const { return count_; }
    bool filled_with(VectorFaceVertex, float) const noexcept;
};
class BrushInput {
    using P = VectorFaceVertex;
    VectorBrushStrokeView view_;
    std::array<int, 2> origin_;
    P down_{};
    std::optional<P> previous_;
    StrokeAverage average_;
    raster_constraint_detail::StrokeConstraint constraint_;
    float previous_pressure_{};
    bool variable_{}, mean_{};
    PenMagnet* magnet_{};
    int pending_{};
    P local(ContinuousViewPoint) const;
    std::pair<P, float> filtered(P, float, vector_probe_detail::Budget);
    void accept(P, float, bool shift, std::vector<vector_mask_detail::StrokeSample>&, vector_probe_detail::Budget);

public:
    BrushInput(const Layer&, VectorBrushStrokeSample, const VectorBrushStrokeView&, bool pressure, bool mean,
               vector_probe_detail::Budget, PenMagnet* magnet = nullptr,
               StylosInputPlatform = StylosInputPlatform::Win32, std::shared_ptr<const StylosStrokeGuides> = {});
    // A stroke which starts off the paper can cross it between just
    // two packets. Seed the sampler at the actual contact in that case.
    vector_mask_detail::StrokeSample begin_at_press();
    bool redundant_poll(VectorBrushStrokeSample) const;
    void move(VectorBrushStrokeSample, std::vector<vector_mask_detail::StrokeSample>&, vector_probe_detail::Budget);
    void finish(VectorBrushStrokeSample, std::vector<vector_mask_detail::StrokeSample>&, vector_probe_detail::Budget,
                std::size_t* release_begin = nullptr);
};
std::vector<vector_mask_detail::StrokeSample>
accepted_packets(const Layer&, std::span<const VectorBrushStrokeSample>, const VectorBrushStrokeView&,
                 vector_probe_detail::Budget, bool size_pressure = false, bool sampling_enabled = false,
                 PenMagnet* magnet = nullptr, StylosInputPlatform = StylosInputPlatform::Win32,
                 std::shared_ptr<const StylosStrokeGuides> = {}, std::size_t* release_begin = nullptr,
                 bool begin_at_press = false);
struct PreparedBrush {
    vector_eraser_stroke_detail::TemporaryStroke temporary;
    vector_render_detail::BitLineMask bitmap;
    Layer work_owner;
    VectorPaintArchive work;
    vector_mask_detail::RegionConversion conversion;
    bool traced{};
};
PreparedBrush prepare(const Layer&, const BaseInfo&, const RasterStrokeRuntime&, std::uint64_t,
                      std::span<const VectorBrushStrokeSample>, const VectorBrushStrokeView&, const RegionSelection&,
                      std::array<int, 2> selection_carrier, vector_render_detail::StoredLineCacheCosts,
                      std::stop_token);
PreparedBrush prepare(const Layer&, const RasterStrokeRuntime&, std::uint64_t, std::span<const VectorBrushStrokeSample>,
                      const VectorBrushStrokeView&, const RegionSelection&, std::array<int, 2> selection_carrier,
                      vector_render_detail::StoredLineCacheCosts, std::stop_token);
}  // namespace retas::vector_brush_detail
