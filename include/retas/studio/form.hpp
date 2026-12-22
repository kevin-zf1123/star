#pragma once
namespace retas::studio {
enum class Form {
    Brush,
    Flood,
    Lasso,
    Box,
    Line,
    Ellipse,
    Polyline,
    Curve,
    Polygon,
    Point,
    Drag,
    Horizontal,
    Vertical,
    Cubic
};
constexpr bool curve_input(Form f) {
    return f == Form::Curve || f == Form::Cubic;
}
}  // namespace retas::studio
