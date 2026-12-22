#pragma once
#include "retas/studio/projection.hpp"
#include "retas/selection.hpp"
#include <span>
#include <vector>

namespace retas::studio {
struct TransformBox {
    using Point = ContinuousViewPoint;
    enum class Handle {
        TopLeft,
        TopRight,
        BottomRight,
        BottomLeft,
        Top,
        Right,
        Bottom,
        Left,
        Rotate,
        Orient,
        Pivot,
        Translate,
        RadialScale
    };
    enum class Mode { Scale, Points, LightTable, AxisScale };
    Quadrilateral corners{};
    Point pivot{};
    Homography content{};

    static TransformBox rectangle(double left, double top, double width, double height);
    static std::vector<Point> outline(const RegionSelection&);
    // Each update starts from the press-time geometry. Rejected folds and
    // zero-size quads leave the most recent usable placement intact.
    std::optional<TransformBox> drag(Handle handle, Point press, Point current, std::span<const Point> hull,
                                     Mode mode = Mode::Scale, bool frame_only = false) const;
};
}  // namespace retas::studio
