#pragma once
#include "retas/studio/gesture.hpp"
namespace retas::studio {
class SlideFill {
    DocumentData data_;
    std::optional<RasterSelection> selection_;
    FillSettings settings_;
    Pixel paint_, match_;
    bool over_{}, erase_{}, changed_{};
    Rect dirty_{}, pending_{};
    std::stop_token stop_;
    Point previous_;
    std::optional<Raster> light_;
    FillReferences refs_;
    void seed(int, int, bool first);

public:
    SlideFill(const Document&, const StrokeOptions&, Pixel, Point);
    SlideFill(const SlideFill&) = delete;
    bool sweep(Point);
    const DocumentData& data() const { return data_; }
    Rect dirty() const { return dirty_; }
    Rect take_damage() {
        auto next = pending_;
        pending_ = {};
        return next;
    }
    bool changed() const { return changed_; }
    bool commit(Document&);
};
}  // namespace retas::studio
