#pragma once
#include "clip_store.hpp"
#include "retas/brush/engine.hpp"

namespace retas::studio::media::clip_detail {
void brush_records(ClipStore&);
void brush_style(ClipStore&, Id id, Id next);
bool line_plane(const retas::Layer&, std::size_t);
struct InkBinding {
    unsigned style{};
    const brush::Stroke* stroke{};
    std::shared_ptr<const brush::Style> material;
};
using BoundInks = std::map<int, InkBinding>;
using PreservedLines = std::map<int, std::span<const std::uint8_t>>;
// Resource indices belong to one native CLIP, never to the live brush.
// Emit image pyramids after the canvas mipmaps have received their indices.
class ClipBrushes {
    ClipStore& file_;
    std::map<const brush::Style*, unsigned> styles_;
    std::map<Bytes, Id> graphs_;
    std::map<const brush::Mask*, Id> images_;
    struct Image {
        Id id;
        std::string name;
        brush::Image mask;
    };
    std::vector<Image> pending_;
    Id graph(const brush::Graph&);
    Bytes effect(const brush::Dynamics&);
    Id image(const brush::Image&, std::string_view name);
    Id patterns(const brush::Style&, std::string_view name);
    unsigned add(const brush::Style&, std::string_view name);

public:
    explicit ClipBrushes(ClipStore& file) : file_(file) {}
    InkBinding bind(const brush::Stroke&);
    void finish();
};
Bytes vector_records(const retas::Layer&, std::size_t plane, double dpi, unsigned style = 1, int offset_x = 0,
                     int offset_y = 0, const PreservedLines& originals = {}, const BoundInks& ink = {});
}  // namespace retas::studio::media::clip_detail
