#include "app.hpp"
#include "vector_target.hpp"
#include "../render/lettering.hpp"
#include "../../tools/object_targets.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <set>

namespace retas::studio {
namespace {
using Point = ContinuousViewPoint;
using Slot = std::pair<std::size_t, std::size_t>;
using Handle = TransformBox::Handle;
constexpr auto rad = std::numbers::pi / 180.;
Point middle(Point a, Point b) {
    return {std::midpoint(a.x, b.x), std::midpoint(a.y, b.y)};
}
double distance(Point a, Point b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}
int coordinate(double x) {
    if (!std::isfinite(x) || x < INT_MIN || x > INT_MAX)
        throw std::invalid_argument("type.dimensions");
    return int(std::lround(x));
}
struct Frame {
    Slot slot;
    TextParameters text;
    lettering::Layout layout;
    double width{}, height{}, scale{};
    TransformBox box;
    bool inside(Point at) const {
        auto local = Homography::unit_to(box.corners).inverse().map(at);
        return local.x >= 0 && local.x <= 1 && local.y >= 0 && local.y <= 1;
    }
    bool touches(Point a, Point b) const {
        // Separating axes of the selection rectangle and the text frame.
        const auto test = [&](double x, double y) {
            double low = INFINITY, high = -INFINITY;
            for (auto p : box.corners) {
                auto t = p.x * x + p.y * y;
                low = std::min(low, t);
                high = std::max(high, t);
            }
            return high >= std::min(a.x * x, b.x * x) + std::min(a.y * y, b.y * y) &&
                   low <= std::max(a.x * x, b.x * x) + std::max(a.y * y, b.y * y);
        };
        auto c = box.corners;
        return test(1, 0) && test(0, 1) && test(c[1].y - c[0].y, c[0].x - c[1].x) &&
               test(c[3].y - c[0].y, c[0].x - c[3].x);
    }
    void apply(DocumentData& data, const Homography& delta, NativePreferenceEncoding enc) const {
        auto& owner = data.layers.at(slot.first);
        auto& plane = owner.planes.at(slot.second);
        auto updated = text;
        auto props = layout;
        auto& style = props.options;
        auto center = delta.map(box.pivot);
        const auto& m = delta.m;
        double w = width, h = height;
        if (m[0] != 1 || m[1] != 0 || m[3] != 0 || m[4] != 1) {
            // Decompose in the text's own axes. Preserve vertical skew, so
            // rotating a previously slanted label doesn't reset its sliders.
            auto a = delta.map(box.corners[0]), b = delta.map(box.corners[1]), c = delta.map(box.corners[3]);
            auto ky = std::tan(style.skew_y * rad);
            auto angle = std::atan2(b.y - a.y, b.x - a.x) - std::atan(ky);
            const auto x = std::cos(angle) * (c.x - a.x) + std::sin(angle) * (c.y - a.y);
            const auto y = std::cos(angle) * (c.y - a.y) - std::sin(angle) * (c.x - a.x);
            w = distance(a, b) / std::hypot(1., ky);
            h = y - ky * x;
            if (!(w > 0 && h > 0))
                throw std::invalid_argument("type.dimensions");
            style.rotation = std::remainder(angle / rad, 360.);
            style.skew_x = std::clamp(std::atan(x / h) / rad, -89., 89.);
            auto sx = w / width, sy = h / height;
            if (std::abs(sx - 1) > 1e-7 || std::abs(sy - 1) > 1e-7) {
                auto base = std::max(1L, std::lround(style.font_size)) == text.font_size ? style.font_size
                                                                                         : double(text.font_size);
                auto amount = std::min(sx, sy);
                if (std::abs(sx - 1) < 1e-7 || std::abs(sy - 1) < 1e-7)
                    amount = 1;
                const auto size = std::clamp(base * amount, .1, 2048.);
                style.text_width = std::clamp(style.text_width * sx * base / size, 1., 1000.);
                style.text_height = std::clamp(style.text_height * sy * base / size, 1., 1000.);
                style.font_size = size;
                updated.font_size = std::max(1, coordinate(size));
                if (props.width)
                    props.width = std::max(1, coordinate(w / scale));
                if (props.height)
                    props.height = std::max(1, coordinate(h / scale));
                if (!style.line_space_type)
                    style.line_space *= style.vertical ? sx : sy;
            }
            lettering::set_layout(updated, props);
        }
        updated.text_anchor = {coordinate((center.x - owner.common.x - w * .5) / scale),
                               coordinate((center.y - owner.common.y - h * .5) / scale)};
        auto raster = lettering::render(updated, plane.common, data.base, enc);
        plane.specific = encode_text_parameters(updated);
        auto& c = plane.common;
        plane.runtime_text_cache = std::make_shared<TextRasterCache>(
            TextRasterCache{plane.specific, c.width, c.height, c.resolution, std::move(raster)});
    }
};
std::optional<Frame> text_frame(const App& app, Slot slot) {
    const auto& d = app.project.active().document->data;
    const auto& layer = d.layers.at(slot.first);
    const auto& p = layer.planes.at(slot.second);
    if (p.family != lettering::plane || p.opaque || p.arc || layer.opaque || !layer.appearance.visible() ||
        layer.common.flags[0] || !layer.common.flags[1] || p.common.flags[0] || !p.common.flags[1] ||
        !p.common.opacity || !layer.common.opacity)
        return {};
    auto raster = text_raster_cache(layer, p, d.base.dpi);
    if (!raster)
        return {};
    Frame f;
    f.slot = slot;
    f.scale = d.base.dpi / p.common.resolution;
    f.text = decode_text_parameters(p.specific);
    f.layout = lettering::layout_of(f.text);
    auto size = lettering::measure(*raster, f.text, f.layout, lettering::decode(f.text.text, app.project.encoding()),
                                   lettering::decode(f.text.font_name, app.project.encoding()), f.scale);
    if (!(size.width > 0 && size.height > 0))
        return {};
    f.width = size.width;
    f.height = size.height;
    f.box =
        TransformBox::rectangle(layer.common.x + std::round(f.text.text_anchor[0] * f.scale),
                                layer.common.y + std::round(f.text.text_anchor[1] * f.scale), size.width, size.height);
    auto base = f.layout.options;
    base.flip_x = base.flip_y = false;
    const auto m = lettering::text_axes(base);
    for (auto& c : f.box.corners) {
        const auto x = c.x - f.box.pivot.x, y = c.y - f.box.pivot.y;
        c = {f.box.pivot.x + m.xx * x + m.xy * y, f.box.pivot.y + m.yx * x + m.yy * y};
    }
    return f;
}
auto grips(const TransformBox& b, double zoom, int mode) {
    std::vector<std::pair<Handle, Point>> result;
    for (int i = 0; i < 4; ++i) {
        auto p = b.corners[i], q = b.corners[(i + 1) % 4];
        if (mode != 3)
            result.emplace_back(mode == 2 ? Handle::Rotate : Handle(i), p);
        if (mode != 2)
            result.emplace_back(Handle(i + 4), middle(p, q));
    }
    if (mode != 1 && mode != 3) {
        auto q = middle(b.corners.front(), b.corners[1]);
        double f = 25. / (zoom * std::max(.01, distance(b.pivot, q)));
        result.emplace_back(Handle::Rotate, Point{q.x + f * (q.x - b.pivot.x), q.y + f * (q.y - b.pivot.y)});
    }
    return result;
}
std::optional<TransformBox> transform_text(const TransformBox& b, Handle handle, Point press, Point at,
                                           const ToolParameters& cfg, bool shift) {
    if (handle == Handle::Translate || handle == Handle::Rotate)
        return b.drag(handle, press, at, b.corners);
    if ((cfg.text_aspect != shift) && cfg.text_transform != 3 && !(cfg.text_transform == 4 && handle >= Handle::Top))
        return b.drag(handle, press, at, b.corners);
    auto basis = Homography::unit_to(b.corners);
    auto inv = basis.inverse();
    auto p = inv.map(press), q = inv.map(at);
    double dx = q.x - p.x, dy = q.y - p.y;
    auto next = b;
    const auto k = unsigned(handle);
    const bool shear = cfg.text_transform == 3 || (cfg.text_transform == 4 && k >= 4);
    for (unsigned i = 0; i < 4; ++i) {
        const bool left = i == 0 || i == 3, top = i < 2;
        Point u{double(!left), double(!top)};
        if (shear) {
            if ((k == 4 && top) || (k == 6 && !top))
                u.x += dx;
            if ((k == 7 && left) || (k == 5 && !left))
                u.y += dy;
        } else {
            if ((left && (k == 0 || k == 3 || k == 7)) || (!left && (k == 1 || k == 2 || k == 5)))
                u.x += dx;
            if ((top && (k == 0 || k == 1 || k == 4)) || (!top && (k == 2 || k == 3 || k == 6)))
                u.y += dy;
        }
        next.corners[i] = basis.map(u);
    }
    try {
        next.content = Homography::between(b.corners, next.corners);
        next.pivot = next.content.map(b.pivot);
        return next;
    } catch (const std::invalid_argument&) {
        return {};
    }
}
}  // namespace
struct App::LetteringEdit {
    DrawingKey owner;
    std::uint64_t serial{};
    std::uint64_t selected{};
    std::map<Slot, Frame> items;
    TransformBox box, previous;
    std::optional<Handle> handle;
    Point press, tip;
    bool marquee{}, moved{}, edit_on_click{};
    TransformPreview preview;
    bool valid(const App& app) const {
        if (!app.project.active_id() || app.project.active_id() != owner.id || app.project_serial != serial ||
            app.project.blank() || !app.project.current(owner))
            return false;
        auto p = app.project.active().document->data.active_plane();
        return selected == (p ? p->common.runtime_identity : 0);
    }
    void update(const App& app) {
        serial = app.project_serial;
        owner = app.project.key(app.project.active_id());
        if (auto p = app.project.active().document->data.active_plane())
            selected = p->common.runtime_identity;
        else
            selected = 0;
        if (items.empty())
            return;
        box = items.begin()->second.box;
        if (items.size() > 1) {
            Point low = box.pivot, high = low;
            for (auto& [_, item] : items)
                for (auto p : item.box.corners) {
                    low.x = std::min(low.x, p.x);
                    low.y = std::min(low.y, p.y);
                    high.x = std::max(high.x, p.x);
                    high.y = std::max(high.y, p.y);
                }
            box = TransformBox::rectangle(low.x, low.y, high.x - low.x, high.y - low.y);
        }
        previous = box;
    }
    void init(const App& app) {
        const auto& data = app.project.active().document->data;
        const auto& l = data.layers.at(data.current_layer);
        if (data.active_plane()) {
            Slot id = {data.current_layer, l.current_plane};
            if (auto value = text_frame(app, id))
                items.emplace(id, std::move(*value));
        }
        update(app);
    }
    void select(App& app, std::optional<Slot> hit, int mode) {
        if (!mode)
            items.clear();
        const auto& data = app.project.active().document->data;
        for (std::size_t i = 0; i < data.layers.size(); ++i) {
            const auto& owner = data.layers[i];
            if (owner.family != lettering::normal && owner.family != lettering::indication)
                continue;
            for (std::size_t j = 0; j < owner.planes.size(); ++j) {
                Slot id{i, j};
                if (hit && id != *hit)
                    continue;
                auto item = text_frame(app, id);
                if (!item || (!hit && !item->touches(press, tip)))
                    continue;
                if (mode != 2 || !items.erase(id))
                    items.emplace(id, std::move(*item));
            }
        }
        if (!items.empty()) {
            auto id = hit && items.contains(*hit) ? *hit : items.rbegin()->first;
            app.project.select_plane(id.first, id.second);
        }
        update(app);
    }
    void prepare(App& app) {
        if (preview.source || !preview.hull.empty() || items.empty())
            return;
        const auto& data = app.project.active().document->data;
        double l = data.base.width(), t = data.base.height(), r = 0, b = 0;
        for (auto p : previous.corners) {
            l = std::min(l, p.x);
            t = std::min(t, p.y);
            r = std::max(r, p.x);
            b = std::max(b, p.y);
        }
        auto edge = [](double x, int extent) { return int(std::clamp(x, 0., double(extent))); };
        auto x = edge(std::floor(l) - 32, data.base.width()), y = edge(std::floor(t) - 32, data.base.height());
        auto w = edge(std::ceil(r) + 32, data.base.width()) - x, h = edge(std::ceil(b) + 32, data.base.height()) - y;
        if (w < 1 || h < 1 || std::uint64_t(w) * h > (8u << 20))
            return;
        ArtTargets targets;
        for (auto& [slot, _] : items)
            targets[slot.first].push_back(slot.second);
        auto found = app.cache.find(owner.id);
        auto bg = found == app.cache.end() ? std::optional<PreviewPixel>{} : found->second.background;
        preview = preview_art(data, rectangle_selection({x, y, w, h}), std::move(targets), app.options.live_antialias,
                              bg, {});
    }
};
bool App::edit_lettering(const ui::Event& e, ui::Point canvas) {
    using enum ui::Input;
    if (!project.editable() || project.blank() || free_transform)
        return false;
    const bool object = effective_tool == Tool::Object;
    const auto& cfg = view_config.parameters;
    if (object && !(cfg.object_targets & objects::text))
        return false;
    if (!object && view_config.output != Output::PlaceText)
        return false;
    auto& doc = *project.active().document;
    auto& d = doc.data;
    const auto zoom = paper.w / d.base.width();
    const Point at{canvas.x, canvas.y};
    if (e.type == Down) {
        if (!lettering_edit || !lettering_edit->valid(*this)) {
            lettering_edit = std::make_shared<LetteringEdit>();
            lettering_edit->init(*this);
        }
        auto& s = *lettering_edit;
        s.press = s.tip = at;
        s.moved = s.edit_on_click = false;
        s.preview = {};
        if (cfg.text_handles && !s.items.empty()) {
            auto best = std::max(7.f, ui::TapOptions{}.travel);
            for (auto [handle, p] : grips(s.box, zoom, cfg.text_transform)) {
                auto dist = distance(at, p) * zoom;
                if (dist < best) {
                    best = float(dist);
                    s.handle = handle;
                }
            }
        }
        if (!s.handle) {
            if (!object && cfg.text_drag == 1)
                s.marquee = true;
            else {
                if (!object && !cfg.text_insert)
                    return false;
                auto hit = hit_art(d, {at.x, at.y}, object ? &view_config : nullptr);
                if (hit) {
                    auto& p = d.layers[hit->first].planes[hit->second];
                    if (p.family != lettering::plane || p.arc || !text_frame(*this, *hit)) {
                        if (object)
                            lettering_edit.reset();
                        return false;
                    }
                } else
                    for (const auto& [id, frame] : s.items)
                        if (frame.inside(at)) {
                            hit = id;
                            break;
                        }
                if (!hit) {
                    if (object)
                        lettering_edit.reset();
                    return false;
                }
                if (object && cfg.object_combine)
                    return false;
                if (!s.items.contains(*hit) || (!object && cfg.text_select))
                    s.select(*this, hit, object ? 0 : cfg.text_select);
                if (!s.items.contains(*hit)) {
                    rebuild = true;
                    return true;
                }
                if (object)
                    select_objects(std::span(&*hit, 1), cfg);
                else
                    project.select_plane(hit->first, hit->second);
                s.update(*this);
                s.handle = Handle::Translate;
                s.edit_on_click = object ? e.clicks >= 2 : !cfg.text_select;
            }
        }
        if (object)
            object_edit.reset();
        helper_drag = true;
        helper_owner = s.owner;
        scene().invalidate(Canvas);
        return true;
    }
    if (!lettering_edit || (!lettering_edit->marquee && !lettering_edit->handle))
        return false;
    auto& s = *lettering_edit;
    if (!s.valid(*this)) {
        cancel_helpers();
        return true;
    }
    s.tip = at;
    s.moved = distance(at, s.press) * zoom > 2.;
    if (s.handle) {
        auto placement = transform_text(s.previous, *s.handle, s.press, at, cfg, e.modifiers & ui::Shift);
        if (placement)
            s.box = *placement;
        if (s.moved && e.type == Move)
            s.prepare(*this);
    }
    scene().invalidate(Canvas);
    if (e.type != Up)
        return true;
    helper_owner.reset();
    helper_drag = false;
    s.preview = {};
    if (std::exchange(s.marquee, false)) {
        if (!s.moved) {
            auto hit = hit_art(d, {at.x, at.y});
            if (!hit || !text_frame(*this, *hit)) {
                type_at(canvas);
                return true;
            }
            s.select(*this, hit, cfg.text_select);
        } else
            s.select(*this, {}, cfg.text_select);
        rebuild = true;
        return true;
    }
    s.handle.reset();
    if (!s.moved) {
        s.box = s.previous;
        if (s.edit_on_click)
            type_at({}, true);
        else
            rebuild = true;
        return true;
    }
    auto edit = std::exchange(lettering_edit, {});
    doc.transact(
        tr("type.edit"),
        [&](DocumentData& data) {
            for (auto& [_, item] : edit->items)
                item.apply(data, edit->box.content, project.encoding());
        },
        HistorySelection::PreserveCurrent);
    auto active = std::make_shared<LetteringEdit>();
    for (auto& [id, _] : edit->items)
        if (auto updated = text_frame(*this, id))
            active->items.emplace(id, std::move(*updated));
    active->update(*this);
    lettering_edit = std::move(active);
    refresh();
    return true;
}
void App::paint_lettering_controls(ui::Painter& painter) {
    if (!project.editable() || project.blank())
        return;
    const auto tool = helper_drag ? effective_tool : keys.target(options.tool);
    if (tool != Tool::Text && tool != Tool::Object)
        return;
    auto process = helper_drag ? view_config : process_for(tool);
    const auto& cfg = process.parameters;
    if ((tool == Tool::Object && !(cfg.object_targets & objects::text)) ||
        (tool == Tool::Text && process.output != Output::PlaceText))
        return;
    if (!lettering_edit || !lettering_edit->valid(*this)) {
        if (helper_drag)
            return;
        auto p = project.active().document->data.active_plane();
        if (!p || p->family != lettering::plane || p->arc)
            return;
        lettering_edit = std::make_shared<LetteringEdit>();
        lettering_edit->init(*this);
    }
    auto& s = *lettering_edit;
    const auto zoom = paper.w / project.active().document->data.base.width();
    auto view = transform_view();
    auto screen = [&](Point p) {
        auto q = view.map(p);
        return ui::Point{float(q.x), float(q.y)};
    };
    auto blue = ui::Color::rgb(0x378bea);
    auto rectangle = [&](Quadrilateral box) {
        for (int i = 0; i < 4; ++i)
            painter.line(screen(box[i]), screen(box[(i + 1) % 4]), blue, 1.f);
    };
    if (s.marquee)
        rectangle({s.press, {s.tip.x, s.press.y}, s.tip, {s.press.x, s.tip.y}});
    if (s.items.empty())
        return;
    if (s.preview.source && s.moved) {
        auto b = s.preview.bounds;
        auto section = Homography::translate(b.x, b.y) * Homography::scale(b.width, b.height);
        auto clip = painter.clipped(paper_transform.bounds(paper));
        clip.projected_image(s.preview.background, (view * section).m, 1, ui::Sampling::Nearest);
        clip.projected_image(s.preview.source, (view * s.box.content * section).m, 1,
                             cfg.fast_preview ? ui::Sampling::Nearest : ui::Sampling::Linear);
    }
    if (!cfg.text_handles)
        return;
    rectangle(s.box.corners);
    if (s.items.size() > 1)
        for (auto& [_, entry] : s.items) {
            auto corners = entry.box.corners;
            for (auto& p : corners)
                p = s.box.content.map(p);
            rectangle(corners);
        }
    for (auto [h, point] : grips(s.box, zoom, cfg.text_transform)) {
        auto c = screen(point);
        if (h == Handle::Rotate && point != s.box.corners[0] && point != s.box.corners[1] &&
            point != s.box.corners[2] && point != s.box.corners[3])
            painter.line(screen(middle(s.box.corners[0], s.box.corners[1])), c, blue, 1.f);
        painter.box({c.x - 4, c.y - 4, 8, 8}, blue, h == Handle::Rotate ? 4.f : 1.f, ui::Color::rgb(0xffffff), 1.f);
    }
}
}  // namespace retas::studio
