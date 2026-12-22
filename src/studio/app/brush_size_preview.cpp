#include "app.hpp"
#include "../../tools/brush/plot.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>

namespace retas::studio {
namespace {
using ui::Point;
using ui::Rect;
using ui::Color;

ui::Picture preview_mask(const brush::Mask& mask) {
    // Cache in tip coordinates. A resize changes the transform alone.
    // Bound the upload even when a preset contains a full-page bitmap.
    constexpr int limit = 512;
    const double scale = std::min(1., double(limit) / std::max(mask.width, mask.height));
    const int width = std::max(1, int(std::lround(mask.width * scale)));
    const int height = std::max(1, int(std::lround(mask.height * scale)));
    auto image = std::make_shared<ui::Image>(width, height);
    unsigned peak = 0;
    for (int i = 0; i < height; ++i)
        for (int j = 0; j < width; ++j) {
            const auto y = std::size_t((i + .5) * mask.height / height);
            const auto x = std::size_t((j + .5) * mask.width / width);
            auto a = mask.pixels[y * mask.width + x];
            auto* dst = image->rgba.data() + 4 * (i * width + j);
            dst[0] = dst[1] = dst[2] = 255;
            dst[3] = a;
            peak = std::max<unsigned>(peak, a);
        }
    if (!peak)
        return {};
    // Keep faint tips visible. Leave holes and disconnected islands intact.
    for (std::size_t i = 3; i < image->rgba.size(); i += 4)
        image->rgba[i] = std::uint8_t(std::min(255u, 510u * image->rgba[i] / peak));
    return image;
}
}  // namespace

void App::preview_brush_size() {
    if (!window || !project.active_id() || project.blank() || paper.empty() || home.visible || motion || xview.open ||
        !scene().contains(Canvas))
        return;
    const auto scale = paper.w / project.active().document->data.base.width();
    const auto width = brush_width(options.tool, scale);
    if (!std::isfinite(width) || width <= 0)
        return;
    size_preview.width = width;
    size_preview.until = Clock::now() + std::chrono::milliseconds(720);
    size_preview.drawing = project.active_id();
    cursor_dirty = true;
    scene().invalidate(Canvas);
}

bool App::paint_brush_tip(ui::Painter& p, Point at, float diameter, Tool t, bool resizing) {
    if (!std::isfinite(diameter) || diameter <= 0)
        return false;
    auto group = options.tool;
    std::string_view id;
    if (!resizing) {
        if (gesture || dragging || helper_drag)
            id = contact_subtool;
        else if (pointer_event.device == ui::Device::Eraser)
            group = Tool::Eraser;
        else if (auto rule = modifier_rule(contact_modifiers(pointer_event.modifiers));
                 rule && native_tool(rule->action)) {
            group = *native_tool(rule->action);
            id = rule->target;
        }
    }
    if (id.empty())
        id = keys.current(group);
    const auto* slot = keys.slot(id);
    if (t == Tool::Eraser && (!slot || slot->target() != t))
        slot = keys.slot(keys.current(t));
    const brush::Style* style{};
    double angle = 0, thickness = 1;
    bool flip_u = false, flip_v = false, vertical = false;
    const auto& eraser = slot && group != options.tool ? slot->options.eraser : options.eraser;
    bool square =
        (t == Tool::Eraser && eraser.pattern_raw != 1) || (t == Tool::Brush && options.brush.pattern_raw != 1);
    brush::Image material;
    if (t == Tool::Ink) {
        style = slot && slot->options.ink_style ? slot->options.ink_style.get() : options.ink_style.get();
        if (style) {
            angle = style->angle;
            thickness = style->thickness;
            vertical = style->vertical;
            // A stable first sample describes a multi-tip brush without
            // advancing the stroke's random source or sequence.
            if (!style->tips.empty()) {
                std::uint32_t seed = 1;
                std::size_t index = 0;
                brush::plot::Sequence order;
                order.start(*style, seed);
                if (auto tip = order.next(*style, index, seed)) {
                    material = style->tips.at(tip->index);
                    flip_u = tip->horizontal;
                    flip_v = tip->vertical;
                }
            }
        }
    } else if (t == Tool::Eraser && slot && slot->options.process.eraser_surface.active()) {
        const auto& surface = slot->options.process.eraser_surface;
        angle = surface.tip_angle;
        thickness = surface.thickness * .01;
        square = false;
        if (auto* tip = keys.slot(surface.tip);
            tip && tip->options.ink_style && !tip->options.ink_style->tips.empty()) {
            style = tip->options.ink_style.get();
            material = style->tips.front();
        }
    }
    if (style) {
        if (style->rotation_source & 16)
            angle +=
                270 - std::round(std::atan2(-pointer_event.tilt_y, pointer_event.tilt_x) * 180. / std::numbers::pi);
        else if (style->rotation_source & 32)
            angle -= pointer_event.rotation;
    }
    const auto* bitmap = material.get();
    if (!resizing && !bitmap && !square && thickness == 1)
        return false;
    const auto axes = brush::plot::rotation(std::isfinite(angle) ? angle : 0.);
    auto axis = [&](double x, double y) {
        return Point{float(paper_transform.x.x * x + paper_transform.y.x * y),
                     float(paper_transform.x.y * x + paper_transform.y.y * y)};
    };
    auto x = axis(axes.c, axes.s), y = axis(-axes.s, axes.c);
    const auto size = std::clamp(diameter, 1.f, 1.e6f);
    float w = size * (vertical ? 1. : thickness), h = size * (vertical ? thickness : 1.);
    w = std::clamp(w, 1.f, 1.e6f);
    h = std::clamp(h, 1.f, 1.e6f);
    if (bitmap && bitmap->width > 0 && bitmap->height > 0 &&
        bitmap->pixels.size() == std::size_t(bitmap->width) * bitmap->height) {
        if (size_preview.source.lock() != material) {
            size_preview.source = material;
            size_preview.silhouette = preview_mask(*bitmap);
        }
        if (size_preview.silhouette) {
            const auto extent = float(std::max(bitmap->width, bitmap->height));
            w = std::max(1.f, w * bitmap->width / extent);
            h = std::max(1.f, h * bitmap->height / extent);
            if (flip_u)
                x = {-x.x, -x.y};
            if (flip_v)
                y = {-y.x, -y.y};
            ui::Affine transform{x, y, at};
            Rect box{-w * .5f, -h * .5f, w, h};
            if (resizing)
                p.transformed_image(box, size_preview.silhouette, transform, Color::rgb(0x629eff, .23f));
            p.mask_outline(box, size_preview.silhouette, transform, 0);
            return true;
        }
    }
    auto white = Color::rgb(0xffffff), black = Color::rgb(0x111827);
    if (!square && w == h) {
        auto r = Rect{at.x - w * .5f, at.y - h * .5f, w, h};
        p.box(r.inset(-1), Color::rgb(0, 0), w * .5f + 1, white, 1);
        p.box(r, resizing ? Color::rgb(0x4288ef, .1f) : Color::rgb(0, 0), w * .5f, black, 1);
        return true;
    }
    const unsigned count = square ? 4u : unsigned(std::clamp(std::ceil(std::sqrt(std::max(w, h)) * 4), 20.f, 160.f));
    auto boundary = [&](unsigned i) {
        const float t = i * (std::numbers::pi_v<float> * 2 / count);
        const auto u = w * .5f * (square ? (i % 4 < 2 ? 1.f : -1.f) : std::cos(t));
        const auto v = h * .5f * (square ? ((i + 1) % 4 < 2 ? 1.f : -1.f) : std::sin(t));
        return Point{at.x + u * x.x + v * y.x, at.y + u * x.y + v * y.y};
    };
    for (float width : {2.6f, 1.f}) {
        auto prev = boundary(0);
        for (unsigned i = 1; i <= count; ++i) {
            auto pt = boundary(i);
            p.line(prev, pt, width > 1 ? white : black, width);
            prev = pt;
        }
    }
    return true;
}

bool App::paint_size_preview(ui::Painter& p) {
    const bool dragging_size = navigation == Navigation::Resize;
    if ((!dragging_size && size_preview.until == Clock::time_point{}) || gesture || motion || xview.open ||
        !project.active_id() || project.blank() || paper.empty() || size_preview.drawing != project.active_id())
        return false;
    auto at = cursor.value_or(size_preview.last_canvas_point.value_or(screen_center()));
    if (!canvas_view.contains(at))
        at = screen_center();
    const double width = dragging_size ? preview_width : size_preview.width;
    const auto scale = paper.w / project.active().document->data.base.width();
    auto t = dragging_size ? effective_tool : keys.target(options.tool);
    auto diameter = width * scale;
    if (t == Tool::Push)
        diameter *= 2;
    if ((t == Tool::Eraser && options.eraser.sync_view_scale) || (t == Tool::Push && options.push.sync_view_scale))
        diameter /= scale;
    if (!paint_brush_tip(p, at, float(diameter), t, true))
        return false;
    auto c = Color::rgb(0x101725);
    p.box({at.x - 2, at.y - 2, 4, 4}, Color::rgb(0xffffff), 2, c, 1);
    char number[64];
    std::snprintf(number, sizeof(number), "%.2f px", width);
    const auto b = canvas_view.inset(4);
    const float side = std::clamp(float(diameter) * .5f + 8, 17.f, 56.f);
    float y = at.y - side - 25;
    if (y < b.y)
        y = at.y + side;
    const float w = std::min(106.f, std::max(1.f, b.w));
    Rect tag{std::clamp(at.x - w / 2, b.x, std::max(b.x, b.x + b.w - w)),
             std::clamp(y, b.y, std::max(b.y, b.y + b.h - 25)), w, 25};
    p.box(tag, Color::rgb(0x15223a, .91f), 12, Color::rgb(0xffffff, .41f), 1);
    p.text(tag, number, Color::rgb(0xffffff), 12, ui::Align::Center);
    return true;
}
}  // namespace retas::studio
