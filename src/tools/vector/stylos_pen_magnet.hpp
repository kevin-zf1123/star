#pragma once
#include "retas/document.hpp"
#include "../../vector/geometry/vector_probe.hpp"

namespace retas::vector_brush_detail {
// LINE, CURV and PLLN query visible endpoints first on each pointer event.
class LineMagnet {
    struct Index;
    Layer source_;
    std::unique_ptr<Index> index_;
    int radius_;
    StylosInputPlatform platform_;

public:
    LineMagnet(const Layer&, int power, StylosInputPlatform = StylosInputPlatform::Win32);
    ~LineMagnet();
    std::optional<VectorFaceVertex> find(VectorFaceVertex, std::stop_token = {});
};
// A single PEN gesture retains its hit LC across misses and Shift toggles.
class PenMagnet {
    struct Index;
    Layer source_;
    std::unique_ptr<Index> index_;
    std::optional<int> locked_;
    bool enabled_;
    StylosInputPlatform platform_;
    int radius_;
    VectorFaceVertex query(VectorFaceVertex, bool press, vector_probe_detail::Budget);

public:
    PenMagnet(const Layer&, bool enabled, int radius, StylosInputPlatform = StylosInputPlatform::Win32);
    ~PenMagnet();
    VectorFaceVertex press(VectorFaceVertex, vector_probe_detail::Budget);
    VectorFaceVertex move(VectorFaceVertex, bool shift, vector_probe_detail::Budget);
};
}  // namespace retas::vector_brush_detail
