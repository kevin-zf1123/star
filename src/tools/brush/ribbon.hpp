#pragma once
#include "plot.hpp"
namespace retas::brush::plot {
struct RibbonCursor {
    std::optional<TipChoice> tip;
    RibbonNode head;
    unsigned turn{};
    double start{}, finish{}, step{};
    bool started{}, has_tangent{};
};
// Each section shares its cross-section with the following section.
// UVs advance in material coordinates rather than in canvas tile units.
class RibbonPatch {
    struct Vertex {
        double x{}, y{}, u{}, v{};
    };
    Bitmap bitmap_;
    std::array<Vertex, 4> corners_;
    bool along_u_{}, aa_{};
    int sample(double u, double v, TipSample* color) const;

public:
    RibbonPatch(const Stamp&, const Pattern&);
    Point extent(double x, double y) const;
    void row(int left, int y, std::span<std::uint16_t>, int flow, TipColors colors = {}) const;
};
}  // namespace retas::brush::plot
