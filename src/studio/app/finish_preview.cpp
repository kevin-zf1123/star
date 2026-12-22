#include "app.hpp"
#include "../render/lettering.hpp"
#include "../../vector/render/vector_line_output.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
namespace finish {
namespace {
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("finish.cancelled");
}

// Average all the source pixels covered by a reduced texel. In particular
// a one-pixel stroke must not disappear between two nearest-neighbour taps.
Page levels(std::shared_ptr<ui::Image> image, std::shared_ptr<const DocumentData> vectors, std::stop_token stop) {
    auto page = std::make_shared<PreviewPage>();
    page->vectors = std::move(vectors);
    for (;;) {
        image->color_space = 1;
        page->levels.push_back(image);
        const auto w = image->width, h = image->height;
        if (std::max(w, h) <= 128)
            break;
        auto next = std::make_shared<ui::Image>((w + 1) / 2, (h + 1) / 2);
        for (unsigned y = 0; y < h; y += 2) {
            poll(stop);
            const auto* upper = image->rgba.data() + std::size_t(y) * w * 4;
            const auto* lower = y + 1 < h ? upper + w * 4 : upper;
            auto* out = next->rgba.data() + std::size_t(y / 2) * next->width * 4;
            for (unsigned x = 0; x < w; x += 2) {
                const auto right = x + 1 < w ? 4 : 0;
                for (int k = 0; k < 3; ++k)
                    out[k] = (upper[k] + lower[k] + upper[k + right] + lower[k + right] + 2) / 4;
                out[3] = 255;
                out += 4;
                upper += 4 + right;
                lower += 4 + right;
            }
        }
        image = std::move(next);
    }
    return page;
}

// Repaint native vectors at display resolution, but keep rasterized output
// at the delivered pixel pitch. A complex or textured stack always keeps
// its already composited pixels, including masks, groups and blending.
std::shared_ptr<const DocumentData> vector_page(const DocumentData& data, int left, int top) {
    auto result = std::make_shared<DocumentData>();
    result->base = data.base;
    result->dga = data.dga;
    for (const auto& layer : data.layers) {
        if (!layer.common.flags[1] || !layer.appearance.visible() || layer.family == 0x40001000)
            continue;
        if (layer.opaque || layer.appearance.draws_effect() || layer.common.resolution != data.base.dpi ||
            (layer.family != 0x22100000 && layer.family != 0x21200000) ||
            std::ranges::any_of(layer.planes, [](const Plane& p) { return p.raster || p.ink || p.opaque; }))
            return {};
        const auto x = std::int64_t(layer.common.x) - left, y = std::int64_t(layer.common.y) - top;
        if (std::abs(x) > 65536 || std::abs(y) > 65536)
            return {};
        auto& copy = result->layers.emplace_back(layer);
        copy.common.x = int(x);
        copy.common.y = int(y);
    }
    if (result->layers.empty())
        return {};
    return result;
}

Page original(Sample& sample, std::stop_token stop) {
    auto& data = sample.drawing;
    if (data.encoded_reference)
        data = data.materialize_reference(stop);
    lettering::prepare(data, sample.encoding);
    auto display = lettering::worker_copy(data);
    PreviewScene scene(display ? *display : data);
    RasterExportOptions crop;
    crop.whole = sample.margins;
    const auto paper = raster_export_page(data.base, crop);
    const int width = paper.base.width(), height = paper.base.height();
    auto image = std::make_shared<ui::Image>(width, height);
    for (int y = 0; y < height; y += Raster::tile_side) {
        poll(stop);
        const auto rows = std::min(Raster::tile_side, height - y);
        auto band = scene.render_layers({paper.offset[0], paper.offset[1] + y, width, rows});
        display_rgba(band.pixels(),
                     std::span(image->rgba).subspan(std::size_t(y) * width * 4, std::size_t(rows) * width * 4),
                     scene.background());
    }
    return levels(std::move(image), vector_page(data, paper.offset[0], paper.offset[1]), stop);
}

std::shared_ptr<ui::Image> finished(const Raster& raster, std::stop_token stop) {
    if (raster.depth != 32 || !raster.can_edit())
        throw std::invalid_argument("finish.geometry");
    auto image = std::make_shared<ui::Image>(raster.width, raster.height);
    std::ranges::fill(image->rgba, 255);
    // Display transparent output on white before filtering, so coverage
    // and color at the edge of a line stay coupled at every zoom level.
    for (const auto& [key, tile] : raster.tiles) {
        poll(stop);
        if (!tile || tile->size() != raster.tile_bytes() || key.x < 0 || key.y < 0 ||
            key.x > (raster.width - 1) / Raster::tile_side || key.y > (raster.height - 1) / Raster::tile_side)
            throw std::invalid_argument("finish.geometry");
        const auto x0 = key.x * Raster::tile_side, y0 = key.y * Raster::tile_side;
        const int w = std::min(Raster::tile_side, raster.width - x0);
        const int h = std::min(Raster::tile_side, raster.height - y0);
        for (int y = 0; y < h; ++y) {
            auto* to = image->rgba.data() + 4 * (std::size_t(y + y0) * raster.width + x0);
            const auto* from = tile->data() + 4 * y * Raster::tile_side;
            for (int x = 0; x < w; ++x, to += 4, from += 4) {
                const unsigned a = from[3];
                if (!a)
                    continue;
                for (int k = 0; k < 3; ++k)
                    to[k] = 255u - ((255u - from[2 - k]) * a + 127) / 255;
            }
        }
    }
    image->color_space = 1;
    return image;
}
}  // namespace

spiderui::Picture draw_region(const ZoomRegion& zoom, std::stop_token stop) {
    using namespace vector_render_detail;
    poll(stop);
    if (!zoom.vectors || zoom.scale <= 0 || zoom.area.width <= 0 || zoom.area.height <= 0)
        throw std::invalid_argument("finish.geometry");
    auto page = *zoom.vectors;
    for (auto& layer : page.layers) {
        auto x = std::int64_t(layer.common.x) - zoom.area.x, y = std::int64_t(layer.common.y) - zoom.area.y;
        if (std::abs(x) > 65536 || std::abs(y) > 65536)
            return {};
        layer.common.x = int(x);
        layer.common.y = int(y);
    }
    auto& paper = page.base;
    paper.dpi *= zoom.scale;
    paper.lengths[0] = {double(zoom.area.width) * zoom.scale, 0, paper.dpi};
    paper.lengths[1] = {double(zoom.area.height) * zoom.scale, 0, paper.dpi};
    auto raster = render_native_line_document(page, 32, LineDocumentOutput::StandardImageWhite, stop, nullptr, false,
                                              StylosInputPlatform::Win32, true);
    if (!raster)
        return {};
    return finished(*raster, stop);
}

void Detail::clear() {
    stop.request_stop();
    region = {};
    image.reset();
}

spiderui::Picture PreviewPage::at_scale(double pixels_per_sample) const {
    std::size_t level = 0;
    while (level + 1 < levels.size() && pixels_per_sample < .70710678) {
        pixels_per_sample *= 2;
        ++level;
    }
    return levels.at(level);
}

Preview preview(Sample& sample, const Style& style, std::stop_token stop) {
    poll(stop);
    if (!sample.original)
        sample.original = original(sample, stop);
    Preview result{sample.original};
    try {
        auto output = prepare_preview(sample, style, stop);
        // The preview composites on white even for a transparent file.
        // Leave empty paper sparse until the display image is assembled.
        auto raster = flatten(output, false, stop);
        result.after = levels(finished(raster, stop), vector_page(output, 0, 0), stop);
    } catch (const std::exception& e) {
        poll(stop);
        result.error = e.what();
    }
    return result;
}
}  // namespace finish

void App::poll_finish_detail() {
    auto& d = finishing;
    if (!d.visible && !d.detail[0].rendering.valid() && !d.detail[1].rendering.valid())
        return;
    for (unsigned i = 0; i < 2; ++i) {
        auto& detail = d.detail[i];
        const ui::Id pane = 23858 + i;
        const auto& page = finish_pictures[i];
        const bool active = d.visible && d.details && page && page->vectors && scene().contains(pane);
        if (detail.rendering.valid() &&
            detail.rendering.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                auto image = detail.rendering.get();
                if (active && !detail.stop.stop_requested() && detail.region.vectors == page->vectors) {
                    detail.image = std::move(image);
                    scene().invalidate(pane);
                }
            } catch (const std::exception&) {
                // A scale outside native vector admission still has a
                // pixel-accurate proof from the delivery-size renderer.
            }
        }
        if (!active) {
            detail.clear();
            continue;
        }
        const auto box = scene().bounds(pane);
        const auto& full = page->levels.front();
        const auto fit_scale = std::min(double(box.w) / full->width, double(box.h) / full->height);
        const auto scale = finish_zoom * fit_scale;
        const auto physical = scale * window->surface_scale(scene().surface_of(pane));
        if (!(physical > 1.001)) {
            detail.clear();
            continue;
        }
        auto interval = [&](int size, double extent, double pan) {
            double first = size * .5 - (extent * .5 + pan) / scale;
            double last = size * .5 + (extent * .5 - pan) / scale;
            return std::pair{int(std::clamp(std::floor(first), 0., double(size))),
                             int(std::clamp(std::ceil(last), 0., double(size)))};
        };
        auto [l, r] = interval(int(full->width), box.w, finish_pan.x);
        auto [t, b] = interval(int(full->height), box.h, finish_pan.y);
        const int factor = int(std::min(64., std::ceil(physical)));
        const auto& old = detail.region;
        if (old.vectors == page->vectors && old.scale == factor && old.area.x <= l && old.area.y <= t &&
            old.area.x + old.area.width >= r && old.area.y + old.area.height >= b && !detail.stop.stop_requested())
            continue;
        detail.clear();
        if (detail.rendering.valid() || r <= l || b <= t)
            continue;
        // A small overscan keeps short hand drags inside one rendered area.
        const int dx = (r - l) / 10, dy = (b - t) / 10;
        l = std::max(0, l - dx);
        t = std::max(0, t - dy);
        r = std::min(int(full->width), r + dx);
        b = std::min(int(full->height), b + dy);
        detail.region = {page->vectors, {l, t, r - l, b - t}, factor};
        detail.stop = std::stop_source{};
        detail.rendering = std::async(std::launch::async,
                                      [region = detail.region, stop = detail.stop.get_token(), wake = window->waker()] {
                                          struct Done {
                                              std::function<void()> wake;
                                              ~Done() {
                                                  if (wake)
                                                      wake();
                                              }
                                          } done{wake};
                                          return finish::draw_region(region, stop);
                                      });
    }
}

void App::set_finish_view(double zoom, ui::Point pan) {
    if (!std::isfinite(zoom) || !std::isfinite(pan.x) || !std::isfinite(pan.y))
        return;
    finish_zoom = std::clamp(zoom, .5, 32.);
    finish_pan = {};
    auto& s = scene();
    if (!s.contains(23858))
        return;
    if (const auto& page = finish_pictures[0]) {
        const auto box = s.bounds(23858);
        const auto& image = page->levels.front();
        const auto r = fit(box, image->width, image->height);
        const auto dx = std::max(0.f, float(r.w * finish_zoom - box.w) * .5f);
        const auto dy = std::max(0.f, float(r.h * finish_zoom - box.h) * .5f);
        finish_pan = {std::clamp(pan.x, -dx, dx), std::clamp(pan.y, -dy, dy)};
    }
    s.set_value(23862, std::log2(finish_zoom));
    s.set_text(23864, std::to_string(std::lround(finish_zoom * 100)) + "%");
    s.invalidate(23858);
    s.invalidate(23859);
}

void App::zoom_finish(ui::Rect box, double factor, ui::Point start, ui::Point end, double zoom, ui::Point pan) {
    if (!std::isfinite(factor) || factor <= 0)
        return;
    const double next = std::clamp(zoom * factor, .5, 32.);
    const auto x = box.x + box.w * .5f, y = box.y + box.h * .5f;
    set_finish_view(next, {float(end.x - x - (start.x - x - pan.x) * next / zoom),
                           float(end.y - y - (start.y - y - pan.y) * next / zoom)});
}

bool App::touch_finish(const ui::TouchGesture& event) {
    using enum ui::Input;
    auto& pinch = finishing.pinch;
    if (event.phase == Down) {
        pinch.reset();
        if (!finishing.visible || !finishing.details || dialog || scene().popup() || event.start.size() != 2)
            return false;
        const auto pane = scene().hit(event.start[0], event.surface);
        if ((pane != 23858 && pane != 23859) || scene().hit(event.start[1], event.surface) != pane)
            return false;
        pinch = finish::Dialog::Pinch{pane, finish_zoom, finish_pan};
        liquid.navigation.reset();
        liquid.suppress_touch_tap = true;
        return true;
    }
    if (!pinch)
        return false;
    if (event.phase == Cancel || !scene().contains(pinch->pane) || event.start.size() != 2 ||
        event.current.size() != 2) {
        pinch.reset();
        return true;
    }
    auto mid = [](auto p) { return ui::Point{(p[0].x + p[1].x) * .5f, (p[0].y + p[1].y) * .5f}; };
    auto length = [](auto p) { return std::hypot(p[1].x - p[0].x, p[1].y - p[0].y); };
    auto initial = length(event.start);
    if (initial > 1)
        zoom_finish(scene().bounds(pinch->pane), length(event.current) / initial, mid(event.start), mid(event.current),
                    pinch->zoom, pinch->pan);
    if (event.phase == Up)
        pinch.reset();
    return true;
}
}  // namespace retas::studio
