#include "slide_fill.hpp"
#include "bucket_target.hpp"
#include "retas/operations.hpp"
#include "../vector/vector_byte_sink.hpp"
#include <cmath>
#include <algorithm>

namespace retas::studio {
namespace {
// Walk every pixel entered by the continuous pointer segment, including a
// one-pixel island between two fast pen packets. Clip before narrowing.
void visit(Point a, Point b, int w, int h, auto fn) {
    if (!(w > 0 && h > 0))
        return;
    const double dx = b.x - a.x, dy = b.y - a.y;
    if (!std::isfinite(dx) || !std::isfinite(dy))
        throw std::invalid_argument("fill.invalid");
    double start = 0, end = 1;
    auto clip = [&](double p, double v, int size) {
        if (!v)
            return p >= 0 && p < size;
        double t0 = -p / v, t1 = (size - p) / v;
        start = std::max(start, std::min(t0, t1));
        end = std::min(end, std::max(t0, t1));
        return start <= end;
    };
    if (!clip(a.x, dx, w) || !clip(a.y, dy, h))
        return;
    auto cell = [](double p, int size) { return int(std::clamp(std::floor(p), 0., double(size - 1))); };
    auto x = cell(std::lerp(a.x, b.x, start), w), y = cell(std::lerp(a.y, b.y, start), h);
    const int last_x = cell(std::lerp(a.x, b.x, end), w), last_y = cell(std::lerp(a.y, b.y, end), h);
    const auto sx = dx > 0 ? 1 : -1, sy = dy > 0 ? 1 : -1;
    if (start > 0 || a.x < 0 || a.y < 0 || a.x >= w || a.y >= h)
        fn(x, y);
    while (x != last_x || y != last_y) {
        const double tx = x == last_x ? INFINITY : ((x + (sx > 0)) - a.x) / dx;
        const double ty = y == last_y ? INFINITY : ((y + (sy > 0)) - a.y) / dy;
        if (tx <= ty)
            x += sx;
        if (ty <= tx)
            y += sy;
        fn(x, y);
    }
}
Rect added(Rect a, Rect b) {
    if (a.width <= 0 || a.height <= 0)
        return b;
    if (b.width <= 0 || b.height <= 0)
        return a;
    int x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, std::max(a.x + a.width, b.x + b.width) - x, std::max(a.y + a.height, b.y + b.height) - y};
}
} // namespace
SlideFill::SlideFill(const Document& doc, const StrokeOptions& options, Pixel paint, Point press)
    : data_(doc.data), settings_(options.fill), paint_(paint), over_(options.fill_over), stop_(options.cancellation), previous_(press) {
    auto& layer = data_.layers.at(data_.current_layer);
    auto& target = *data_.active_plane()->raster;
    match_ = bucket_detail::stored_color(paint, target.depth);
    selection_ = raster_selection(doc, layer, target);
    if (options.fill_reference) {
        auto& item = *options.fill_reference;
        const auto w = item.data.base.width(), h = item.data.base.height();
        light_.emplace(w, h, 32, item.data.base.dpi);
        auto rendered = PreviewScene(item.data).render_layers({0, 0, w, h});
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                auto c = rendered.pixels()[std::size_t(y) * w + x];
                if (c.a)
                    light_->set_pixel(
                        x, y, vector_render_detail::byte_sink::straight(Pixel::rgba8(c.r, c.g, c.b, c.a)));
            }
        auto inverse = item.ref.pose.inverse();
        auto anchor = inverse.map({layer.common.x + .5, layer.common.y + .5});
        auto hx = item.ref.flip_x ? -1. : 1., vy = item.ref.flip_y ? -1. : 1.;
        FillReference ref{&*light_,
                          {hx * inverse.a,
                           -hx * inverse.b,
                           item.ref.flip_x ? w - anchor.x : anchor.x,
                           vy * inverse.b,
                           vy * inverse.a,
                           item.ref.flip_y ? h - anchor.y : anchor.y}};
        refs_.light_line = refs_.light_color = ref;
    }
    if (press.x >= 0 && press.y >= 0 && press.x < target.width && press.y < target.height)
        seed(int(press.x), int(press.y), true);
}
void SlideFill::seed(int x, int y, bool first) {
    auto& owner = data_.layers.at(data_.current_layer);
    auto& plane = *data_.active_plane();
    auto& target = *plane.raster;
    if ((selection_ && !selection_->contains(x, y)) || bucket_detail::line_at(owner, x, y))
        return;
    auto previous = bucket_detail::sample(target, x, y);
    bool blank = !previous.a || (plane.common.opacity_mode == 5 && previous.r == 65535 && previous.g == 65535 &&
                                 previous.b == 65535);
    bool same = previous == match_;
    if (first) {
        erase_ = same && !blank;
        if (erase_) {
            auto& b = settings_.active_bucket();
            b.include.mode = IncludeFillMode::None;
            b.color_margin = b.use_light_color = b.fill_separated = b.stop_if_leaked = 0;
            b.close_gap_on = 0;
        }
    }
    if (erase_ ? !same : ((!blank && !over_) || same))
        return;
    auto result =
        fill_document(data_, {double(x), double(y)}, erase_ ? Pixel{} : paint_, settings_, selection_, stop_, refs_);
    if(result.cancelled)throw std::runtime_error("fill.cancelled");
    if (!result.handled || !result.error.empty())
        throw std::runtime_error(result.error.empty() ? "fill.invalid" : result.error);
    if (result.changed) {
        changed_ = true;
        pending_ = added(pending_,result.dirty);
        dirty_ = added(dirty_, result.dirty);
        plane.ink.reset();
    }
}
bool SlideFill::sweep(Point end) {
    if (!std::isfinite(end.x) || !std::isfinite(end.y))
        throw std::invalid_argument("fill.invalid");
    auto& raster = *data_.active_plane()->raster;
    bool updated = false;
    visit(previous_, end, raster.width, raster.height, [&](int x, int y) {
        auto before = bucket_detail::sample(raster, x, y);
        seed(x, y, false);
        updated |= before != bucket_detail::sample(raster, x, y);
    });
    previous_ = end;
    return updated;
}
bool SlideFill::commit(Document& doc) {
    if (!changed_)
        return false;
    doc.transact(
        "Bucket",
        [&](DocumentData& data) {
            auto& plane = *data.active_plane();
            plane.raster = std::move(data_.active_plane()->raster);
            plane.pixels_changed = true;
            plane.ink.reset();
        },
        HistorySelection::PreserveCurrent);
    return true;
}
} // namespace retas::studio
