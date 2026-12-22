#pragma once
#include "retas/vector_eraser_stroke.hpp"
#include "../../vector/geometry/vector_mask_contour.hpp"
#include "../../vector/render/vector_stored_line.hpp"

#include <deque>
namespace retas {
// A frozen selection or mixed-detail contact can require native copying of
// entire subcurves. Return their previous owner IDs to the material editor.
VectorEraserResult erase_with_sources(Document&, const EraserSettings&, std::span<const VectorEraserStrokeSample>,
                                      const VectorEraserStrokeView&, std::span<const std::size_t>, std::map<int, int>*,
                                      std::stop_token,
                                      const std::function<void(const DocumentData&)>& prepare_display = {});
}  // namespace retas
namespace retas::vector_graph_detail {
struct Editor;
}
namespace retas::vector_eraser_stroke_detail {
void append_pen_span(vector_graph_detail::Editor&, int line, int& model, int& endpoint,
                     const vector_mask_detail::StrokeSpan&, std::deque<vector_mask_detail::StrokeSample>&,
                     bool variable, bool sharpen);
struct TemporaryStroke {
    Layer owner;
    VectorLineArchive graph;
    VectorBounds dirty, release_dirty;
    float radius16{};
    std::size_t accepted_samples{};
    vector_render_detail::StoredLineCacheCosts costs;
};
// Owns the three temporary lines and the native sampler for a single stroke.
class TemporaryStrokeStream {
    struct State;
    std::unique_ptr<State> state_;

public:
    TemporaryStrokeStream(const Layer&, float radius, bool variable, vector_mask_detail::StrokeSamplingSettings,
                          vector_render_detail::StoredLineCacheCosts, std::stop_token, bool native_brush_owner,
                          bool sharpen);
    ~TemporaryStrokeStream();
    void append(const vector_mask_detail::StrokeSample&, bool releasing = false);
    const TemporaryStroke& snapshot();
    const Layer& displayed_layer() const;
    TemporaryStroke finish();
};
// 5423E0/542890/542E80 accepted geometry input; ordinary pressure release is0,
// with542E80's source-origin click override preserving the prior strength.
std::vector<vector_mask_detail::StrokeSample> accepted_packets(const Layer&, const EraserSettings&,
                                                               std::span<const VectorEraserStrokeSample>,
                                                               const VectorEraserStrokeView&,
                                                               vector_probe_detail::Budget);
// 5CA790/5CCD20/5CA950 native main and auxiliary LC materialization.
// BRSH additionally keeps owner origin and native zero child wh/depth; the
// legacy ERAS adapter retains its existing carrier metadata.
TemporaryStroke temporary_stroke(const Layer&, float radius16, bool pressure,
                                 std::span<const vector_mask_detail::StrokeSample>,
                                 vector_mask_detail::StrokeSamplingSettings, vector_render_detail::StoredLineCacheCosts,
                                 std::stop_token, bool native_brush_owner = false, bool sharpen_corner = false,
                                 std::size_t release_begin = SIZE_MAX);
float eraser_radius(const Layer&, const EraserSettings&, const VectorEraserStrokeView&);
float pressure_parameter(const vector_probe_detail::Curve&, VectorFaceVertex, vector_probe_detail::Budget,
                         StylosInputPlatform = StylosInputPlatform::Win32);
}  // namespace retas::vector_eraser_stroke_detail
