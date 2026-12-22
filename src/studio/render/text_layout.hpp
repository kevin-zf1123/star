#pragma once
#include "retas/studio/tool_parameters.hpp"
#include "retas/text_tool.hpp"
#include <string_view>
namespace retas::studio::lettering {
// The built-in text owner retains native strings, anchors and colors.
// Layout is attached to each individual text plane and survives tool changes.
struct Layout {
    ToolParameters options;
    int width{}, height{};
    std::string reading;
    bool operator==(const Layout&) const = default;
};
struct Dimensions {
    double width{}, height{};
};
struct Axes {
    double xx{}, xy{}, yx{}, yy{};
};
Axes text_axes(const ToolParameters&);
Dimensions measure(const Raster&, const TextParameters&, const Layout&, std::string_view, std::string_view,
                   double scale);
Layout layout_of(const TextParameters&);
void set_layout(TextParameters&, const Layout&);
std::string_view next_cluster(std::string_view&);
void render_layout(Raster&, const TextParameters&, const Layout&, std::string_view text, std::string_view family,
                   double x, double y, double scale);
}  // namespace retas::studio::lettering
