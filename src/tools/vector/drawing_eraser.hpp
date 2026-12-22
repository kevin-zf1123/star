#pragma once
#include "vector_sweep.hpp"
#include "retas/vector_eraser_stroke.hpp"

namespace retas::drawing_edit {
// Split lines at selected native curve intervals, retaining both sides.
// Only newly split pieces receive new IDs. Parent IDs bind brush material.
struct LinePartition {
    Lines selected;
    std::map<int, int> parents;
};
using SpanSelection = std::map<int, std::map<std::size_t, Intervals>>;
// Update the private graph and plane owners together. The caller encodes
// the graph once, after relocating the selected pieces.
LinePartition partition(Layer&, VectorLineArchive&, const LineEntries&, const SpanSelection&);
void remove_lines(Layer&, const Index&, const Lines&);
// Additional layers supply intersection parameters only. They never enter
// the writable target list or a target layer's line-ID namespace.
class CrossingLayers {
    const DocumentData& source_;
    std::map<std::size_t, std::unique_ptr<Index>> trees_;

public:
    explicit CrossingLayers(const DocumentData& source) : source_(source) {}
    std::vector<double> locate(std::size_t owner, const VectorLineSpan&);
};
// Immutable source coordinates are used for every packet in a contact.
// Intersections therefore cannot disappear halfway through a fast stroke.
bool indexed_selection(const Document&);
class Eraser {
    struct Impl;
    std::unique_ptr<Impl> state_;

public:
    Eraser(const Document&, const Index&, const EraserSettings&, const VectorEraserStrokeView&,
           std::span<const std::size_t> targets, std::shared_ptr<CrossingLayers> other = {},
           std::optional<std::size_t> owner = {});
    ~Eraser();
    bool append(VectorEraserStrokeSample);
    bool changed() const;
    std::size_t probes() const;
    Lines take_lines();
    std::map<std::size_t, VectorBounds> damage() const;
    PlaneRender preview(std::size_t plane, VectorBounds bounds, const std::vector<int>& excluded) const;
    Workspace finish() const;
};
}  // namespace retas::drawing_edit
