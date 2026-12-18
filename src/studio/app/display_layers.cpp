#include "app.hpp"
#include "retas/frame_move.hpp"
#include "retas/vanishing_point_move.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
namespace retas::studio {
namespace {
// Correction numbers follow the order shown in the layer panel, including
// both raster and vector correction layers.
template <class Visit> void each_layer(const DocumentData& data, std::string_view command, Visit visit) {
    using namespace std::literals;
    unsigned n{};
    for (std::size_t i = 0; i < data.layers.size(); ++i) {
        auto f = data.layers[i].family;
        std::string_view label;
        switch (f) {
        case 0x12000200:
        case 0x22100000:
            label = "VIEW_LAYER_DRAW";
            break;
        case 0x10000400:
            label = "VIEW_LAYER_DRAFT";
            break;
        case 0x18004000:
        case 0x48040800:
            label = "VIEW_LAYER_INDICATE";
            break;
        case 0x40001000:
            label = "VIEW_LAYER_CAMERAFRAME";
            break;
        case 0x40020000:
            label = "VIEW_LAYER_VANISHINGPOINT";
            break;
        case 0x14002000:
        case 0x24400000:
            ++n;
            if (command.starts_with("VIEW_LAYER_MODIFY_"sv) && command.substr(18) == std::to_string(n))
                label = command;
            break;
        }
        if (!label.empty() && label == command && !data.layers[i].opaque)
            visit(i);
    }
}
} // namespace
std::optional<bool> App::group_visible(std::string_view command) const {
    if (!project.active_id() || project.blank())
        return {};
    const auto& data = project.active().document->data;
    std::optional<bool> result;
    each_layer(data, command, [&](std::size_t i) {
        result = result.value_or(true) && data.layers[i].common.flags[1] != 0;
    });
    return result;
}
bool App::toggle_layer_group(std::string_view command) {
    if (!project.editable() || gesture || helper_drag || motion || xview.open || opening.valid())
        return false;
    auto current = group_visible(command);
    if (!current) {
        message(tr("layers.missing_group"));
        return true;
    }
    auto& doc = *project.active().document;
    // Match the layer palette eye, preserving the per-plane visibility flags.
    each_layer(doc.data, command, [&](std::size_t index) { doc.set_visibility(index, {}, !*current); });
    resolve_tool();
    refresh();
    return true;
}
void App::paint_guides(ui::Painter& paint) {
    const auto& data = project.active().document->data;
    const double scale = double(paper.w) / data.base.width();
    auto project_point = [&](FramePoint point) {
        return paper_transform.map({float(paper.x + point.x * scale), float(paper.y + point.y * scale)});
    };
    for (std::size_t i = 0; i < data.layers.size(); ++i) {
        auto& layer = data.layers[i];
        if (layer.opaque || !layer.common.flags[1] || (layer.family != 0x40001000 && layer.family != 0x40020000))
            continue;
        for (std::size_t j = 0; j < layer.planes.size(); ++j) {
            auto& child = layer.planes[j];
            if (child.opaque || !child.common.flags[1])
                continue;
            try {
                if (child.family == 0x40001008 || child.family == 0x40002008) {
                    auto corners = frame_geometry(data, {i, j}).corners;
                    auto color = ui::Color::rgb(child.family == 0x40001008 ? 0x3884c5 : 0xe85133, .76f);
                    for (int k = 0; k < 4; ++k)
                        paint.line(project_point(corners[k]), project_point(corners[(k + 1) % 4]), color, 1);
                } else if (child.family == 0x40000080) {
                    auto raw = vanishing_point_parameters(data, {i, j});
                    auto params = materialize_vanishing_point_parameters(raw);
                    auto points = vanishing_point_pixels(params, data.base.dpi);
                    auto color = ui::Color::rgb(((params.color & 255) << 16) | (params.color & 0xff00) |
                                                    ((params.color >> 16) & 255),
                                                std::clamp(params.opacity / 100.f, 0.f, 1.f));
                    auto center = project_point({0, 0});
                    auto end = project_point({data.base.width(), data.base.height()});
                    for (auto pt : points) {
                        auto pivot = project_point(pt);
                        double radius = std::hypot(center.x - pivot.x, center.y - pivot.y) +
                                        std::hypot(center.x - end.x, center.y - end.y);
                        for (int angle = 0; angle < 180; angle += std::max(1, params.angle_step)) {
                            double a = angle * std::numbers::pi / 180;
                            const auto x = std::cos(a) * radius, y = std::sin(a) * radius;
                            ui::Point d{float(x * paper_transform.x.x + y * paper_transform.y.x),
                                        float(x * paper_transform.x.y + y * paper_transform.y.y)};
                            paint.line({pivot.x - d.x, pivot.y - d.y}, {pivot.x + d.x, pivot.y + d.y}, color, 1.f);
                        }
                        paint.box({pivot.x - 3, pivot.y - 3, 6, 6}, color, 3);
                    }
                }
            } catch (const std::exception&) {
                // Unreadable optional geometry must not hide the rest of the drawing.
            }
        }
    }
}
} // namespace retas::studio
