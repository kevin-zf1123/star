#include "app.hpp"
#include "../../canvas/overlay_lengths.hpp"
#include "retas/frame_move.hpp"
#include "retas/layer_plane.hpp"
#include "retas/vanishing_point_move.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
namespace retas::studio {
namespace {
template <class ProjectPoint>
void paper_frame(ui::Painter& paint, const DocumentData& data, FrameTarget target, bool origin,
                 const ProjectPoint& project_point) {
    const auto frame = frame_print_geometry(data, target);
    const auto ink = ui::Color::rgb(origin ? 0x3884c5 : 0xe85133, .78f);
    const auto fine = ui::Color::rgb(origin ? 0x3884c5 : 0xe85133, .48f);
    auto point = [&](FramePoint p) { return project_point(p.x, p.y); };
    auto outline = [&](const auto& points, ui::Color color) {
        for (std::size_t k = 0; k < points.size(); ++k)
            paint.line(point(points[k]), point(points[(k + 1) % points.size()]), color, 1);
    };
    outline(frame.outline, ink);
    const auto& base = data.base;
    const auto px = [&](int i) { return overlay_detail::pixels(base.lengths[i], base.dpi); };
    if (px(10) || px(11) || px(12) || px(13))
        outline(frame.safe_area, fine);
    for (auto& mark : frame.marks)
        paint.line(point(mark[0]), point(mark[1]), fine, 1);
    if (!origin)
        return;

    // Paper margins describe the output crop independently of a moved frame.
    const int left = px(6), top = px(7);
    const auto right = std::int64_t(base.width()) - px(8), bottom = std::int64_t(base.height()) - px(9);
    if (left >= 0 && top >= 0 && right > left && bottom > top && right <= base.width() && bottom <= base.height()) {
        const std::array<FramePoint, 4> crop{
            {{left, top}, {left, int(bottom)}, {int(right), int(bottom)}, {int(right), top}}};
        if (crop != frame.outline)
            outline(crop, ui::Color::rgb(0xbd4cab, .72f));
    }

    // Stylos COriginFramePlane uses a 36-point centre hole and two
    // 38-point slots. All three belong to the unscaled origin rectangle.
    const auto cm = [&](double length) { return overlay_detail::pixels({length, 1, base.dpi}, base.dpi); };
    const auto rect = frame_geometry(data, target).unscaled;
    const auto pose = frame_parameters(data, target);
    const double theta = pose.angle * std::numbers::pi / 180;
    const double c = std::cos(theta) * pose.scale / 100, s = std::sin(theta) * pose.scale / 100;
    const double cx = rect.x + rect.width * .5 - pose.point.x;
    const double cy = double(rect.y) - cm(.7) - pose.point.y;
    const auto hole_ink = ui::Color::rgb(0x6495bc, .95f);
    auto hole = [&](double left, double right, double radius) {
        ui::Point first{}, previous{};
        const int count = left == right ? 36 : 38;
        for (int i = 0; i < count; ++i) {
            const bool second = count == 38 && i >= 19;
            const double a = (i - int(second)) * std::numbers::pi / 18;
            const auto x = cx + (second ? left : right) + radius * std::sin(a);
            const auto y = cy - radius * std::cos(a);
            auto point = project_point(pose.point.x + c * x - s * y, pose.point.y + s * x + c * y);
            if (i)
                paint.line(previous, point, hole_ink, 1.2f);
            else
                first = point;
            previous = point;
        }
        paint.line(previous, first, hole_ink, 1.2f);
    };
    hole(0, 0, cm(.3));
    const double outer = cm(10.8), inner = outer - cm(1.5), radius = cm(.15);
    hole(-outer, -inner, radius);
    hole(inner, outer, radius);
}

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
}  // namespace
std::optional<bool> App::group_visible(std::string_view command) const {
    if (!project.active_id() || project.blank())
        return {};
    const auto& data = project.active().document->data;
    std::optional<bool> result;
    each_layer(data, command,
               [&](std::size_t i) { result = result.value_or(true) && data.layers[i].common.flags[1] != 0; });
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
    auto project_point = [&](double x, double y) {
        return paper_transform.map({float(paper.x + x * scale), float(paper.y + y * scale)});
    };
    bool has_frame = false;
    for (std::size_t i = 0; i < data.layers.size(); ++i) {
        auto& layer = data.layers[i];
        has_frame |= layer.family == 0x40001000;
        if (layer.opaque || !layer.common.flags[1] || !layer.appearance.visible() ||
            (layer.family != 0x40001000 && layer.family != 0x40020000))
            continue;
        for (std::size_t j = 0; j < layer.planes.size(); ++j) {
            auto& child = layer.planes[j];
            if (child.opaque || !child.common.flags[1])
                continue;
            try {
                if (child.family == 0x40001008 || child.family == 0x40002008) {
                    if (preferences_.paper_guides)
                        paper_frame(paint, data, {i, j}, child.family == 0x40001008, project_point);
                } else if (child.family == 0x40000080) {
                    auto raw = vanishing_point_parameters(data, {i, j});
                    auto params = materialize_vanishing_point_parameters(raw);
                    auto points = vanishing_point_pixels(params, data.base.dpi);
                    auto color = ui::Color::rgb(((params.color & 255) << 16) | (params.color & 0xff00) |
                                                    ((params.color >> 16) & 255),
                                                std::clamp(params.opacity / 100.f, 0.f, 1.f));
                    auto center = project_point(0, 0);
                    auto end = project_point(data.base.width(), data.base.height());
                    for (auto pt : points) {
                        auto pivot = project_point(pt.x, pt.y);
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
    if (const auto& paper = project.animation_paper(); preferences_.paper_guides && paper) {
        auto outline = [&](AnimationPaper::Box box, unsigned rgb, bool cross) {
            std::array corners = {project_point(box.x, box.y), project_point(box.x + box.width, box.y),
                                  project_point(box.x + box.width, box.y + box.height),
                                  project_point(box.x, box.y + box.height)};
            auto color = ui::Color::rgb(rgb, .85f);
            for (std::size_t i = 0; i < 4; ++i)
                paint.line(corners[i], corners[(i + 1) % 4], color, 1.f);
            if (cross) {
                auto x = box.x + box.width / 2, y = box.y + box.height / 2;
                auto r = 8. / std::max(.001, scale);
                paint.line(project_point(x - r, y), project_point(x + r, y), color, 1);
                paint.line(project_point(x, y - r), project_point(x, y + r), color, 1);
            }
        };
        if (paper->show) {
            if (paper->drawing)
                outline(paper->drawing_box(), 0xa046ab, false);
            outline(paper->base_box(), 0x1765db, false);
        }
        if (paper->action && paper->show_action)
            outline(paper->action_box(), 0x088866, true);
    } else if (preferences_.paper_guides && !has_frame && (data.dga || data.base.frame_mode)) {
        // Newly created drawings can carry just BaseInfo. Keep the implicit
        // origin out of the document, undo stack and saved layer list.
        try {
            DocumentData view;
            view.base = data.base;
            LayerCreateOptions options;
            options.family = 0x40001000;
            view.layers.push_back(make_layer(view.base, options));
            paper_frame(paint, view, {0, 0}, true, project_point);
        } catch (const std::exception&) {
        }
    }
}
}  // namespace retas::studio
