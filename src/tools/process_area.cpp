#include "brush/reference.hpp"
#include "gradient.hpp"
#include "retas/layer_plane.hpp"
#include "solid_runs.hpp"
#include "process_geometry.hpp"
#include "process_area.hpp"
#include "layer_reference.hpp"
#include "closed_fill.hpp"
#include "coverage_fill.hpp"
#include "../studio/drawing_planes.hpp"
#include "../document/layer_groups.hpp"
#include "../canvas/layer_composite.hpp"
#include "../canvas/selection_mix.hpp"
#include "../canvas/stroke_projection.hpp"
#include "../canvas/process.hpp"
#include "retas/mask_geometry.hpp"
#include "retas/operations.hpp"
#include "retas/preview.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace retas::studio {
namespace {
void check(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("fill.cancelled");
}
Pixel unpack(std::uint64_t value) {
    return {std::uint16_t(value), std::uint16_t(value >> 16), std::uint16_t(value >> 32), std::uint16_t(value >> 48)};
}
std::uint16_t unit(float f) {
    return std::uint16_t(std::lround(std::clamp(f, 0.f, 1.f) * 65535.f));
}
// Vertically supersample only the rows in the contour. Within each row,
// integrate the exact horizontal coverage of each even/odd interval. This
// avoids allocating a supersampled copy of the entire animation frame.
ClosedArea polygon_coverage(std::span<const ToolPoint> path, int w, int h, unsigned quality, std::stop_token stop) {
    if (path.size() < 3 || w <= 0 || h <= 0)
        return {};
    double left = w, top = h, right = 0, bottom = 0;
    for (auto p : path) {
        left = std::min(left, p.x);
        top = std::min(top, p.y);
        right = std::max(right, p.x);
        bottom = std::max(bottom, p.y);
    }
    int x0 = int(std::clamp(std::floor(left), 0., double(w)));
    int x1 = int(std::clamp(std::ceil(right), 0., double(w)));
    int y0 = int(std::clamp(std::floor(top), 0., double(h)));
    int y1 = int(std::clamp(std::ceil(bottom), 0., double(h)));
    if (x0 >= x1 || y0 >= y1)
        return {};
    const int n = 1 << std::clamp(quality, 1u, 3u), width = x1 - x0;
    ClosedArea result{{x0, y0, width, y1 - y0}, {}};
    result.coverage.resize(std::size_t(width) * (y1 - y0));
    struct Edge {
        double start, end, x, dy;
    };
    std::vector<Edge> pending, active;
    for (std::size_t i = 0; i < path.size(); ++i) {
        auto a = path[i], b = path[(i + 1) % path.size()];
        if (a.y > b.y)
            std::swap(a, b);
        if (a.y == b.y || a.y >= y1 || b.y <= y0)
            continue;
        pending.push_back({a.y, b.y, a.x, (b.x - a.x) / (b.y - a.y)});
    }
    std::ranges::sort(pending, {}, &Edge::start);
    std::size_t cursor = 0;
    std::vector<double> crosses, row(width + 1);
    for (int y = y0; y < y1; ++y) {
        check(stop);
        std::ranges::fill(row, 0.);
        for (int k = 0; k < n; ++k) {
            double sy = y + (k + .5) / n;
            while (cursor < pending.size() && pending[cursor].start <= sy)
                active.push_back(pending[cursor++]);
            std::erase_if(active, [&](auto& e) { return e.end <= sy; });
            crosses.clear();
            for (auto& e : active)
                crosses.push_back(std::clamp(e.x + (sy - e.start) * e.dy - x0, 0., double(width)));
            std::ranges::sort(crosses);
            // Difference array. A boundary at x+f contributes (1-f)
            // to this pixel and f more to the following ones.
            for (std::size_t i = 0; i + 1 < crosses.size(); i += 2) {
                for (unsigned j = 0; j < 2; ++j) {
                    double x = crosses[i + j];
                    int px = int(x);
                    if (px >= width)
                        continue;
                    double sign = j ? -1. : 1., frac = x - px;
                    row[px] += sign * (1. - frac);
                    row[px + 1] += sign * frac;
                }
            }
        }
        double total = 0;
        for (int x = 0; x < width; ++x) {
            total += row[x];
            result.coverage[std::size_t(y - y0) * width + x] =
                std::uint8_t(std::lround(255 * std::clamp(total / n, 0., 1.)));
        }
    }
    return result;
}
struct Field {
    const Document& doc;
    const StrokeOptions& options;
    const ProcessSettings& cfg;
    const Layer& layer;
    int x0, y0, w, h;
    bool selecting;
    unsigned pitch{};
    ClosedArea coverage;
    // A gap can have a different surrounding ink from neighboring gaps.
    // Keep one entry per affected pixel, only for this mode.
    std::map<std::size_t, Pixel> repairs;
    std::optional<Rect> frame;
    bool shared{};
    const PreviewScene* prepared{};
    std::shared_ptr<const brush::ReferenceTiles> centers, vector_paths;
    std::optional<PreviewImage> source;
    std::vector<ToolPoint> points;
    BinaryMask mask;
    Field(const Document& d, const StrokeOptions& o, const Layer& l, bool selection, int x, int y, int width,
          int height, const PreviewScene* scene)
        : doc(d), options(o), cfg(o.process), layer(l), x0(x), y0(y), w(width), h(height), selecting(selection),
          prepared(scene), points(*o.input_path), mask(width, height) {
        check(o.cancellation);
        if (!o.paint_mask && d.data.active_plane())
            pitch = line_bitmap_scale(l, *d.data.active_plane());
        for (auto& p : points) {
            p.x -= x0;
            p.y -= y0;
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.pressure) ||
                std::abs(p.x) > INT_MAX / 2 || std::abs(p.y) > INT_MAX / 2)
                throw std::invalid_argument("fill.invalid");
        }
        if (cfg.parameters.refer_frame) {
            frame = inner_frame(d.data.base);
            frame->x -= x0;
            frame->y -= y0;
        }
        shared = cfg.all_layers || cfg.snap_lines || (selection && !d.data.active_plane()->raster);
        if (!o.selection_fill && shared && cfg.area != AreaRule::Enclosed &&
            (cfg.input == Form::Flood || contours(cfg.output) || cfg.area == AreaRule::Particles || cfg.snap_lines))
            prepare({0, 0, w, h});
    }
    void prepare(Rect bounds) {
        auto view = doc.data;
        bool found = false, unchanged = prepared != nullptr;
        const bool magnet_references =
            cfg.snap_lines && !cfg.all_layers && std::ranges::any_of(view.layers, [](const auto& item) {
                return item.appearance.reference && item.common.flags[1] && item.appearance.visible();
            });
        auto& edit = view.layers.at(view.current_layer);
        std::optional<folders::Tree> hierarchy;
        if (cfg.all_layers && cfg.source == FillSource::Group && edit.appearance.group)
            hierarchy.emplace(view);
        for (std::size_t i = 0; i < view.layers.size(); ++i) {
            auto& item = view.layers[i];
            bool current = &item == &edit;
            const std::vector<std::size_t>* children = nullptr;
            bool include = magnet_references ? item.appearance.reference : current;
            if (cfg.all_layers) {
                switch (cfg.source) {
                case FillSource::All:
                    include = true;
                    break;
                case FillSource::References:
                    include = item.appearance.reference;
                    break;
                case FillSource::Selected:
                    if (options.targets) {
                        auto row = options.targets->find(i);
                        include = row != options.targets->end();
                        if (include)
                            children = &row->second;
                    } else
                        include = item.common.flags[2];
                    break;
                case FillSource::Group:
                    include = hierarchy ? hierarchy->contains(edit.appearance.group, item.appearance.group)
                                        : !item.appearance.group;
                    break;
                }
                if (current)
                    include = !cfg.omit_self;
                if (excluded_reference(item, cfg))
                    include = false;
                for (std::size_t j = 0; j < item.planes.size(); ++j) {
                    auto& plane = item.planes[j];
                    if ((children && std::ranges::find(*children, j) == children->end()) ||
                        excluded_reference(plane, cfg)) {
                        if (item.common.flags[1] && plane.common.flags[1])
                            unchanged = false;
                        plane.common.flags[1] = 0;
                    }
                }
            }
            if (!include && item.common.flags[1]) {
                unchanged = false;
                item.common.flags[1] = 0;
            }
            found |= item.common.flags[1] && item.appearance.visible() &&
                     std::ranges::any_of(item.planes, [](auto& p) { return p.common.flags[1]; });
        }
        if (!found && cfg.all_layers && cfg.source != FillSource::All)
            throw std::invalid_argument("studioTools.noSource");
        if (found && ((cfg.centerline && cfg.include_centerline) ||
                      (cfg.parameters.include_outline && cfg.parameters.touch_vector))) {
            auto vector_view = view;
            for (auto& item : vector_view.layers)
                for (auto& plane : item.planes)
                    if (plane.raster || plane.opaque)
                        plane.common.flags[1] = 0;
            brush::Style shape;
            shape.reference_center = true;
            vector_paths = brush::capture_references(vector_view, shape, true);
        }
        if ((cfg.centerline || (cfg.snap_lines && cfg.snap_centers)) && found) {
            brush::Style shape;
            shape.reference_center = true;
            centers = brush::capture_references(view, shape, true);
            return;
        }
        auto clipped = [](int at, int pos, int page) {
            return int(std::clamp<std::int64_t>(std::int64_t(at) + pos, 0, page));
        };
        int left = clipped(x0, bounds.x, view.base.width()), top = clipped(y0, bounds.y, view.base.height());
        int right = clipped(x0, bounds.x + bounds.width, view.base.width()),
            bottom = clipped(y0, bounds.y + bounds.height, view.base.height());
        if (left < right && top < bottom) {
            PreviewOptions display;
            display.drawing_vector_antialias = true;
            const Rect area{left, top, right - left, bottom - top};
            if (unchanged)
                source = prepared->render_layers(area);
            else if (prepared)
                source = StrokeProjection::reference(*prepared, doc.data, view, area, options.cancellation);
            else
                source = PreviewScene(view, nullptr, {}, display).render_layers(area);
        }
    }
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h; }
    bool permits(int x, int y) const {
        return (!frame || frame->contains(x, y)) &&
               (selecting || !doc.region_selection.active() || doc.region_selection.contains_document(x + x0, y + y0));
    }
    Pixel sample(int x, int y) const {
        if (!inside(x, y))
            return {};
        if (centers)
            return centers->pixel(x + x0, y + y0);
        if (shared)
            return source ? canvas::straight_color(source->pixel(x + x0, y + y0)) : Pixel{};
        if (options.paint_mask)
            return {0, 0, 0, std::uint16_t(layer.appearance.coverage(x, y) * 257)};
        const auto& r = doc.data.active_plane()->raster;
        x += x0 - layer.common.x;
        y += y0 - layer.common.y;
        if (!r || !r->contains(x, y))
            return {};
        if (pitch) {
            if (x >= layer.common.width || y >= layer.common.height)
                return {};
            auto p = unpack(doc.data.active_plane()->common.color);
            p.a = std::uint16_t(coverage_fill::alpha(*r, x, y, int(pitch)));
            return p.a ? p : Pixel{};
        }
        auto p = r->pixel(x, y);
        return p.a ? p : Pixel{};
    }
    void color_area() {
        auto box = mask.extent({0, 0, w, h});
        if (box.width <= 0 || box.height <= 0)
            return;
        if (shared)
            prepare(box);
        if (x0 == INT_MIN || y0 == INT_MIN)
            throw std::invalid_argument("fill.invalid");
        Rect page{-x0, -y0, doc.data.base.width(), doc.data.base.height()};
        coverage = solve_color_area(
            box, page, cfg, [&](int x, int y) { return mask.test(x, y) && permits(x, y); },
            [&](int x, int y) { return sample(x, y); }, options.cancellation);
        for (int y = box.y; y < box.y + box.height; ++y)
            for (int x = box.x; x < box.x + box.width; ++x)
                mask.set(x, y, coverage.at(x, y) != 0);
    }
    static unsigned difference(Pixel a, Pixel b) {
        return unsigned(std::max({std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b), std::abs(a.a - b.a)}));
    }
    // Discover and mark a complete horizontal span before enqueuing it.
    // Each run can be enqueued only once, even at diagonal joins. A small
    // seed region never needs three full-canvas floating-point planes.
    void connected(int sx, int sy, Pixel match, unsigned tolerance) {
        struct Span {
            int y, left, right;
        };
        std::vector<Span> pending;
        const auto& raster = doc.data.active_plane()->raster;
        const bool simple = !shared && !options.paint_mask && raster && raster->depth == 32 && raster->can_edit() &&
                            x0 == layer.common.x && y0 == layer.common.y && w == raster->width && h == raster->height;
        const bool selected = frame.has_value() || (!selecting && doc.region_selection.active());
        solid_runs::Read input;
        auto open = [&](int x, int y) {
            if (mask.test(x, y) || (selected && !permits(x, y)))
                return false;
            Pixel p;
            if (simple) {
                p = input.sample(*raster, x, y);
                if (!p.a)
                    p = Pixel{};
            } else
                p = sample(x, y);
            return (p.a <= tolerance && match.a <= tolerance) || difference(p, match) <= tolerance;
        };
        auto enter = [&](int x, int y) {
            int left = x, right = x + 1;
            while (left > 0 && open(left - 1, y))
                --left;
            while (right < w && open(right, y))
                ++right;
            for (auto k = left; k < right; ++k)
                mask.set(k, y);
            pending.push_back({y, left, right});
            return right;
        };
        enter(sx, sy);
        while (!pending.empty()) {
            check(options.cancellation);
            auto [y, left, right] = pending.back();
            pending.pop_back();
            if (cfg.diagonal) {
                left = std::max(0, left - 1);
                right = std::min(w, right + 1);
            }
            for (int v : {y - 1, y + 1})
                if (v >= 0 && v < h) {
                    for (int x = left; x < right;)
                        x = open(x, v) ? enter(x, v) : x + 1;
                }
        }
    }
    void flood() {
        const int sx = int(std::floor(points.front().x)), sy = int(std::floor(points.front().y));
        if (!inside(sx, sy) || !permits(sx, sy))
            return;
        auto match = sample(sx, sy);
        const auto t = fill_tolerance(cfg);
        if (cfg.parameters.exclude_seed && difference(match, unpack(cfg.parameters.seed_color.rgba())) <= t)
            return;
        if (cfg.contiguous && !cfg.gap && !cfg.grow)
            return connected(sx, sy, match, t);
        const auto count = std::size_t(w) * h;
        std::vector<float> walls(count), seeds(count), out(count);
        for (int y = 0; y < h; ++y) {
            check(options.cancellation);
            for (int x = 0; x < w; ++x) {
                const auto i = std::size_t(y) * w + x;
                auto p = sample(x, y);
                walls[i] = !permits(x, y) || (!(p.a <= t && match.a <= t) && difference(p, match) > t);
            }
        }
        const auto at = std::size_t(sy) * w + sx;
        seeds[at] = 1;
        if (cfg.contiguous) {
            std::vector<std::uint8_t> closed;
            if (cfg.gap) {
                canvas::bridge_gaps(walls, out, w, h, cfg.gap, options.cancellation);
                if (cfg.narrow) {
                    closed.resize(count);
                    for (std::size_t i = 0; i < count; ++i)
                        closed[i] = !walls[i] && out[i];
                }
                walls.swap(out);
                walls[at] = 0;
            }
            canvas::flood(seeds, walls, out, w, h, cfg.diagonal, options.cancellation);
            if (!closed.empty()) {
                // Restore the blind pockets closed by bridging. The passage
                // between two independently reachable regions stays shut.
                std::vector<std::size_t> pocket;
                for (std::size_t i = 0; i < count; ++i) {
                    if (!closed[i])
                        continue;
                    bool reached = false, other = false;
                    pocket.clear();
                    pocket.push_back(i);
                    closed[i] = 0;
                    auto touch = [&](std::size_t n) {
                        if (closed[n]) {
                            pocket.push_back(n);
                            closed[n] = 0;
                        } else if (!walls[n]) {
                            reached |= out[n] > 0;
                            other |= !out[n];
                        }
                    };
                    for (std::size_t j = 0; j < pocket.size(); ++j) {
                        if (!(j % 4096))
                            check(options.cancellation);
                        auto n = pocket[j];
                        if (n % w)
                            touch(n - 1);
                        if (n % w + 1 < std::size_t(w))
                            touch(n + 1);
                        if (n >= std::size_t(w))
                            touch(n - w);
                        if (n + w < count)
                            touch(n + w);
                    }
                    if (reached && !other)
                        for (auto n : pocket)
                            out[n] = 1;
                }
            }
        } else
            for (std::size_t i = 0; i < count; ++i)
                out[i] = !walls[i];
        if (cfg.grow) {
            if (cfg.grow > 0 && cfg.corners == 2) {
                for (int pass = 0; pass < cfg.grow; ++pass) {
                    check(options.cancellation);
                    bool any = false;
                    for (int y = 0; y < h; ++y)
                        for (int x = 0; x < w; ++x) {
                            auto i = std::size_t(y) * w + x;
                            if (out[i] || !permits(x, y))
                                continue;
                            auto extend = [&](int u, int v) {
                                return inside(u, v) && out[std::size_t(v) * w + u] &&
                                       fill_density(sample(u, v)) <= fill_density(sample(x, y));
                            };
                            if (extend(x - 1, y) || extend(x + 1, y) || extend(x, y - 1) || extend(x, y + 1)) {
                                seeds[i] = 1;
                                any = true;
                            }
                        }
                    if (!any)
                        break;
                    for (std::size_t i = 0; i < count; ++i)
                        if (seeds[i])
                            out[i] = 1;
                }
            } else {
                canvas::scale_mask(out, seeds, w, h, cfg.grow, cfg.corners == 1, options.cancellation);
                out.swap(seeds);
            }
        }
        for (int y = 0; y < h; ++y) {
            check(options.cancellation);
            for (int x = 0; x < w; ++x) {
                const auto i = std::size_t(y) * w + x;
                if (out[i] && permits(x, y))
                    mask.set(x, y);
            }
        }
    }
    void particles() {
        const auto& p = cfg.parameters;
        const bool gaps = selecting ? p.select_dust == 2 : p.dust_mode >= 2;
        const bool white = selecting ? p.select_dust == 1 : p.dust_mode == 1;
        const auto size = p.particle_limit.value ? p.particle_limit.pixels(cfg.working_dpi) : double(cfg.diameter);
        if (!(size > 0 && std::isfinite(size)))
            throw std::invalid_argument("fill.invalid");
        BinaryMask visited(w, h), marked(w, h);
        std::vector<MaskPoint> cluster;
        auto target = [&](int x, int y) {
            auto c = sample(x, y);
            const auto limit = fill_tolerance(cfg);
            if (gaps)
                return c.a <= limit;
            return c.a > limit && (!white || difference(c, Pixel::rgba8(255, 255, 255)) > limit);
        };
        constexpr int dx[]{-1, 1, 0, 0, 1, 1, -1, -1}, dy[]{0, 0, 1, -1, 1, -1, 1, -1};
        const auto box = mask.extent({0, 0, w, h});
        for (int y = box.y; y < box.y + box.height; ++y) {
            check(options.cancellation);
            for (int x = box.x; x < box.x + box.width; ++x) {
                if (visited.test(x, y) || !mask.test(x, y) || !target(x, y))
                    continue;
                cluster.clear();
                cluster.push_back({x, y});
                visited.set(x, y);
                int l = x, t = y, r = x, b = y;
                bool exterior = false;
                std::map<std::array<std::uint16_t, 4>, std::size_t> colors;
                const bool neighbor_color = !selecting && cfg.parameters.dust_mode == 2;
                for (std::size_t n = 0; n < cluster.size(); ++n) {
                    if (!(n % 4096))
                        check(options.cancellation);
                    auto p = cluster[n];
                    for (int k = 0; k < (cfg.diagonal ? 8 : 4); ++k) {
                        auto u = p.x + dx[k], v = p.y + dy[k];
                        if (!inside(u, v)) {
                            exterior = true;
                            continue;
                        }
                        if (visited.test(u, v))
                            continue;
                        if (!target(u, v)) {
                            if (neighbor_color && !exterior) {
                                auto pixel = sample(u, v);
                                ++colors[{pixel.r, pixel.g, pixel.b, pixel.a}];
                            }
                            continue;
                        }
                        if (!mask.test(u, v) || !permits(u, v)) {
                            exterior = true;
                            continue;
                        }
                        visited.set(u, v);
                        cluster.push_back({u, v});
                        l = std::min(l, u);
                        r = std::max(r, u);
                        t = std::min(t, v);
                        b = std::max(b, v);
                    }
                }
                if (exterior || std::max(r - l + 1, b - t + 1) > size)
                    continue;
                Pixel replacement{};
                if (neighbor_color) {
                    if (colors.empty())
                        continue;
                    auto color = std::ranges::max_element(colors, {}, [](const auto& c) { return c.second; })->first;
                    replacement = {color[0], color[1], color[2], color[3]};
                }
                for (auto p : cluster) {
                    marked.set(p.x, p.y);
                    if (neighbor_color)
                        repairs.emplace(std::size_t(p.y) * w + p.x, replacement);
                }
            }
        }
        mask = std::move(marked);
    }
    void magnet() {
        if (cfg.area == AreaRule::Enclosed && shared)
            prepare({0, 0, w, h});
        // Reuse edge candidates across the many neighboring samples of a
        // single lasso. The 500 px preset must not rescan a megapixel for
        // each tablet event. The gradient bound makes the search exact.
        struct Feature {
            int x, y;
            unsigned contrast;
        };
        constexpr int edge = 24;
        std::map<std::pair<int, int>, std::vector<Feature>> tiles;
        const double radius = std::min<double>(cfg.snap_radius, std::max(w, h));
        if (!(radius > 0 && radius <= INT_MAX / 4))
            return;
        const auto width = (w - 1) / edge + 1, height = (h - 1) / edge + 1;
        auto features = [&](int cx, int cy) -> const std::vector<Feature>& {
            auto [it, added] = tiles.try_emplace(std::pair{cx, cy});
            if (added) {
                check(options.cancellation);
                for (int y = cy * edge; y < std::min(h, cy * edge + edge); ++y) {
                    for (int x = cx * edge; x < std::min(w, cx * edge + edge); ++x) {
                        auto c = sample(x, y);
                        if (!c.a)
                            continue;
                        const auto contrast = [&](int u, int v) {
                            return inside(u, v) ? difference(c, sample(u, v)) : 0u;
                        };
                        unsigned delta = std::max(contrast(x - 1, y), contrast(x + 1, y)) +
                                         std::max(contrast(x, y - 1), contrast(x, y + 1));
                        if (delta)
                            it->second.push_back({x, y, delta});
                    }
                }
            }
            return it->second;
        };
        const auto count = std::min(int(std::ceil(radius / edge)) + 1, std::max(width, height));
        for (std::size_t i = 0; i < points.size(); ++i) {
            check(options.cancellation);
            auto& p = points[i];
            const int px = int(std::floor(p.x)), py = int(std::floor(p.y));
            if (!inside(px, py))
                continue;
            if (cfg.input == Form::Lasso && cfg.lasso_mode && cfg.snap_off && i > 0) {
                auto a = (*options.input_path)[i - 1], b = (*options.input_path)[i];
                const bool straight = std::hypot(a.x - b.x, a.y - b.y) * options.view_scale > 8.;
                if ((cfg.snap_off == 1 && straight) || (cfg.snap_off == 2 && !straight))
                    continue;
            }
            const auto cx = px / edge, cy = py / edge;
            double best = 0.;
            auto visit = [&](int x, int y) {
                if (x < 0 || y < 0 || x >= width || y >= height)
                    return;
                for (auto mark : features(x, y)) {
                    auto d = std::hypot(double(px - mark.x), double(py - mark.y));
                    if (d > radius)
                        continue;
                    auto score = mark.contrast / (1. + d);
                    if (score > best) {
                        best = score;
                        p.x = mark.x;
                        p.y = mark.y;
                    }
                }
            };
            visit(cx, cy);
            for (int n = 1; n <= count; ++n) {
                auto closest = double((n - 1) * edge + 1);
                if (closest > radius || best >= 131070. / (1. + closest))
                    break;
                for (int u = cx - n; u <= cx + n; ++u) {
                    visit(u, cy - n);
                    visit(u, cy + n);
                }
                for (int v = cy - n + 1; v < cy + n; ++v) {
                    visit(cx - n, v);
                    visit(cx + n, v);
                }
            }
        }
    }
    Rect selection_area() {
        const auto& selection = doc.region_selection;
        const auto width = doc.data.base.width(), height = doc.data.base.height();
        const auto range = selection.active() ? selection.document_bounds() : Rect{0, 0, width, height};
        auto edge = [](std::int64_t value, int page, int origin, int size) {
            return int(std::clamp<std::int64_t>(std::clamp<std::int64_t>(value, 0, page) - origin, 0, size));
        };
        const int l = edge(range.x, width, x0, w), t = edge(range.y, height, y0, h);
        const int r = edge(std::int64_t(range.x) + range.width, width, x0, w);
        const int b = edge(std::int64_t(range.y) + range.height, height, y0, h);
        if (l >= r || t >= b)
            return {};
        // Holes and partial values stay on the original carrier. The solver
        // sees the nonzero footprint, then paint applies the weight once.
        for (int y = t; y < b; ++y) {
            check(options.cancellation);
            mask.set_span(y, l, r);
        }
        if (cfg.area == AreaRule::Direct && cfg.closed == ClosedTarget::Colors && !cfg.grow)
            return {l, t, r - l, b - t};
        color_area();
        return mask.extent({l, t, r - l, b - t});
    }
    Rect solve_input() {
        if (points.empty())
            return {};
        const auto a = points.front(), b = points.back();
        if (options.tool == Tool::Gradient) {
            if (a.x == b.x && a.y == b.y)
                return {};
            return {0, 0, w, h};
        }
        if (cfg.input == Form::Flood)
            flood();
        else if (cfg.input == Form::Brush || cfg.input == Form::Line || curve_input(cfg.input)) {
            if (cfg.input != Form::Brush)
                points = construct_paths(points, cfg).front();
            StylosRangeBrush stamp({a.x, a.y}, a.pressure, float(cfg.diameter) * .5f, cfg.pressure,
                                   options.pen.input_platform);
            for (std::size_t n = 0; n < points.size(); ++n) {
                const auto& p = points[n];
                stamp.append(mask, {p.x, p.y}, p.pressure, n + 1 == points.size());
            }
        } else if ((cfg.input == Form::Box || cfg.input == Form::Ellipse) && !cfg.parameters.center &&
                   !cfg.parameters.aspect && !cfg.parameters.rotate_after && !cfg.parameters.round_corners &&
                   (!cfg.antialias_level || !cfg.anti_alias)) {
            const int l = int(std::max(0., std::floor(std::min(a.x, b.x)))),
                      t = int(std::max(0., std::floor(std::min(a.y, b.y))));
            const int r = int(std::min(double(w), std::ceil(std::max(a.x, b.x)))),
                      bottom = int(std::min(double(h), std::ceil(std::max(a.y, b.y))));
            const double rx = std::abs(a.x - b.x) / 2, ry = std::abs(a.y - b.y) / 2;
            for (int y = t; y < bottom; ++y)
                for (int x = l; x < r; ++x)
                    if (cfg.input == Form::Box ||
                        (rx > 0 && ry > 0 &&
                         std::hypot((x + .5 - (a.x + b.x) / 2) / rx, (y + .5 - (a.y + b.y) / 2) / ry) <= 1.))
                        mask.set(x, y);
        } else {
            if (fixed_input(cfg.input) || cfg.input == Form::Polyline)
                points = construct_paths(points, cfg).front();
            if (cfg.snap_lines && cfg.snap_off != 3 && !(cfg.snap_off == 1 && cfg.input == Form::Polyline) &&
                !(cfg.snap_off == 2 && cfg.input != Form::Polyline && !cfg.lasso_mode))
                magnet();
            if (cfg.anti_alias && cfg.antialias_level && cfg.area == AreaRule::Direct) {
                coverage = polygon_coverage(points, w, h, cfg.antialias_level, options.cancellation);
                auto box = coverage.bounds;
                for (int y = box.y; y < box.y + box.height; ++y)
                    for (int x = box.x; x < box.x + box.width; ++x)
                        if (coverage.at(x, y))
                            mask.set(x, y);
                return mask.extent(box);
            }
            std::vector<MaskPoint> poly;
            for (auto p : points) {
                MaskPoint v{int(std::round(p.x)), int(std::round(p.y))};
                if (poly.empty() || poly.back() != v)
                    poly.push_back(v);
            }
            if (poly.size() > 2)
                mask_polygon(mask, poly, INT64_MAX, PolygonEdgeMode::HalfOpen);
        }
        if (cfg.area == AreaRule::Enclosed)
            color_area();
        else if (cfg.area == AreaRule::Particles)
            particles();
        return mask.extent({0, 0, w, h});
    }
    void fill_edge(Rect region) {
        const auto& params = cfg.parameters;
        const bool perimeter = params.include_outline;
        const bool aa = cfg.input == Form::Flood && cfg.anti_alias && !contours(cfg.output) && !cfg.grow;
        if (!region.width || (!perimeter && !vector_paths && !aa))
            return;
        const auto tolerance = fill_tolerance(cfg);
        struct Mark {
            int x, y;
            unsigned alpha;
        };
        std::vector<Mark> edge;
        const auto near = [&](int x, int y) {
            return (x > 0 && mask.test(x - 1, y)) || (x + 1 < w && mask.test(x + 1, y)) ||
                   (y > 0 && mask.test(x, y - 1)) || (y + 1 < h && mask.test(x, y + 1));
        };
        const int l = std::max(0, region.x - 1), r = std::min(w, region.x + region.width + 1);
        const int t = std::max(0, region.y - 1), b = std::min(h, region.y + region.height + 1);
        auto matches = [&](Pixel color) {
            if (!perimeter || !color.a)
                return false;
            for (auto& ink : params.boundary_colors) {
                if (ink.disabled)
                    continue;
                auto target = unpack(ink.color.rgba());
                target.a = color.a;
                if (difference(color, target) <= tolerance)
                    return true;
            }
            return false;
        };
        const auto on_vector = [&](int x, int y) { return vector_paths && vector_paths->pixel(x + x0, y + y0).a; };
        for (int y = t; y < b; ++y) {
            check(options.cancellation);
            for (int x = l; x < r; ++x) {
                if (mask.test(x, y) || !permits(x, y) || !near(x, y))
                    continue;
                const auto c = sample(x, y);
                if (matches(c) || on_vector(x, y))
                    edge.push_back({x, y, 255});
                else if (aa && c.a > tolerance && c.a < 65535) {
                    const auto alpha = 255u - (c.a + 128u) / 257u;
                    if (alpha)
                        edge.push_back({x, y, alpha});
                }
            }
        }
        if (edge.empty())
            return;
        if (aa && std::ranges::any_of(edge, [](auto& e) { return e.alpha != 255; }))
            coverage = {{l, t, r - l, b - t}, std::vector<std::uint8_t>(std::size_t(r - l) * (b - t), 255)};
        auto mark = [&](int x, int y, unsigned a) {
            mask.set(x, y);
            if (coverage.bounds.contains(x, y))
                coverage.coverage[std::size_t(y - coverage.bounds.y) * coverage.bounds.width + x - coverage.bounds.x] =
                    std::uint8_t(a);
        };
        for (auto pt : edge)
            mark(pt.x, pt.y, pt.alpha);
        if (!perimeter)
            return;
        // Grow only through matching perimeter inks. A black crossing or a
        // non-target color is a barrier, even when the seed color is clear.
        for (std::size_t i = 0; i < edge.size(); ++i) {
            if (!(i % 4096))
                check(options.cancellation);
            const auto [x, y, a] = edge[i];
            if (a != 255)
                continue;
            const bool trace = params.touch_vector && on_vector(x, y);
            auto follow = [&](int u, int v) {
                if (!inside(u, v) || mask.test(u, v) || !permits(u, v))
                    return;
                if (!coverage.coverage.empty() && !coverage.bounds.contains(u, v))
                    return;
                if (!matches(sample(u, v)) && !(trace && params.vector_extent == 1 && on_vector(u, v)))
                    return;
                mark(u, v, 255);
                edge.push_back({u, v, 255});
            };
            follow(x - 1, y);
            follow(x + 1, y);
            follow(x, y - 1);
            follow(x, y + 1);
        }
    }
    Rect solve() {
        if (options.selection_fill)
            return selection_area();
        auto region = solve_input();
        if (options.tool == Tool::Gradient)
            return region;
        if (cfg.input == Form::Flood || cfg.area == AreaRule::Enclosed)
            fill_edge(region);
        if (frame && selecting) {
            for (int y = region.y; y < region.y + region.height; ++y)
                for (int x = region.x; x < region.x + region.width; ++x)
                    if (!permits(x, y))
                        mask.set(x, y, false);
        }
        if (auto guide = options.guide; guide && guide->enabled && guide->kind == Output::Symmetry &&
                                        (cfg.input == Form::Flood ? cfg.snap_symmetry : cfg.shape_snap) &&
                                        cfg.area == AreaRule::Direct) {
            auto original = *options.input_path;
            std::vector<std::uint8_t> alpha;
            if (cfg.anti_alias || !coverage.coverage.empty()) {
                alpha.resize(std::size_t(w) * h);
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x)
                        if (mask.test(x, y))
                            alpha[std::size_t(y) * w + x] = coverage.coverage.empty() ? 255 : coverage.at(x, y);
            }
            for (unsigned image = 1; image < std::min(guide->divisions, 32u); ++image) {
                check(options.cancellation);
                auto arm = options;
                arm.guide.reset();
                ToolPath copy = original;
                if (fixed_input(cfg.input)) {
                    copy = fixed_outline(original, cfg);
                    arm.process.input = Form::Lasso;
                }
                for (auto& pt : copy)
                    pt = guide->copy(pt, image);
                arm.input_path = std::make_shared<ToolPath>(std::move(copy));
                Field next(doc, arm, layer, selecting, x0, y0, w, h, prepared);
                auto box = next.solve();
                for (int y = box.y; y < box.y + box.height; ++y)
                    for (int x = box.x; x < box.x + box.width; ++x)
                        if (next.mask.test(x, y)) {
                            mask.set(x, y);
                            if (!alpha.empty()) {
                                auto& channel = alpha[std::size_t(y) * w + x];
                                channel = std::max<unsigned>(
                                    channel, next.coverage.coverage.empty() ? 255 : next.coverage.at(x, y));
                            }
                        }
            }
            if (!alpha.empty())
                coverage = {{0, 0, w, h}, std::move(alpha)};
        }
        return mask.extent({0, 0, w, h});
    }
    unsigned weight(int x, int y) const {
        if (!mask.test(x, y) || !permits(x, y))
            return 0;
        const unsigned area = coverage.coverage.empty() ? 255 : coverage.at(x, y);
        const unsigned selected =
            doc.region_selection.active() ? doc.region_selection.coverage_document(x + x0, y + y0) : 255;
        const unsigned opacity = std::min(100u, cfg.opacity);
        return (area * selected * opacity + 12750) / 25500;
    }
    bool solid(Document& output, Rect region, const Raster& source, Pixel color) {
        auto dest = source;
        const auto paint = Pixel::rgba8((color.r + 128) / 257, (color.g + 128) / 257, (color.b + 128) / 257);
        bool dirty = false;
        const auto right = region.x + region.width;
        for (int y = region.y; y < region.y + region.height; ++y) {
            check(options.cancellation);
            auto inside = [&](int x) { return mask.test(x, y) && permits(x, y); };
            for (int x = region.x; x < right;) {
                while (x < right && !inside(x))
                    ++x;
                int begin = x;
                while (x < right && inside(x))
                    ++x;
                solid_runs::store(dest, source, paint, y, begin, x, [&](int, int, int) { dirty = true; });
            }
        }
        check(options.cancellation);
        return dirty && commit(output, std::move(dest));
    }
    bool paint(Document& output, Rect region) {
        if (region.width <= 0 || region.height <= 0 || !cfg.opacity)
            return false;
        const auto& d = doc.data;
        auto& r = *d.active_plane()->raster;
        auto primary = unpack(options.color), secondary = unpack(options.secondary_color);
        const auto a = points.front(), b = points.back();
        const bool gradient = options.tool == Tool::Gradient;
        const bool dust = cfg.area == AreaRule::Particles;
        if (dust && cfg.parameters.dust_mode == 1)
            primary = Pixel::rgba8(255, 255, 255);
        const bool erase = (cfg.erase || (!primary.a && repairs.empty()) || cfg.output == Output::EraseClosed ||
                            (dust && cfg.parameters.dust_mode == 0));
        if (pitch) {
            if (layer.appearance.lock_alpha || dust || gradient || contours(cfg.output))
                throw std::invalid_argument("studioTools.writable");
            Raster dest = r;
            return coverage_fill::write(dest, region, int(pitch), erase, options.cancellation,
                                        [this](int x, int y) { return weight(x, y); }) &&
                   commit(output, std::move(dest));
        }
        std::array<double, 6> transform{};
        std::optional<Ramp> ramp;
        std::optional<ContourRamp> fields;
        if (gradient) {
            if (erase && !primary.a)
                primary.a = 65535;
            ramp.emplace(cfg.ramp, primary, secondary);
            transform = ramp_transform(cfg.ramp, a, b);
        } else if (contours(cfg.output)) {
            fields.emplace(
                region, mask, w, h, cfg.ramp, primary, [&](int x, int y) { return sample(x, y); }, options.cancellation,
                cfg.diagonal);
        }
        const auto& selection = doc.region_selection;
        const bool weighted = selection.active() && selection.mask && selection.mask->fractional();
        if (!weighted && !gradient && !fields && repairs.empty() && !erase && !cfg.blend && cfg.opacity == 100 &&
            primary.a == 65535 && coverage.coverage.empty() && !layer.appearance.lock_alpha && r.depth == 32)
            return solid(output, region, r, primary);
        // Including a transparent contour replaces premultiplied colour
        // in the flooded area. Ordinary source-over would leave an opaque
        // interior fully opaque, even at the transparent boundary.
        const bool replace_alpha =
            fields && cfg.ramp.clear == BoundaryInk::Include && !erase && !layer.appearance.lock_alpha;
        const auto n = std::size_t(region.width);
        std::vector<float> back(3 * n), front(3 * n), blended(3 * n), alpha(n), map(gradient ? 2 * n : 0);
        std::vector<Pixel> previous(n);
        Raster dest = r;
        bool dirty = false;
        for (int y = region.y; y < region.y + region.height; ++y) {
            check(options.cancellation);
            if (gradient)
                canvas::affine_map(transform, region.x, y, region.width, 1, map, options.cancellation);
            bool nonempty = false;
            for (std::size_t i = 0; i < n; ++i) {
                const int x = region.x + int(i);
                if (!(gradient || mask.test(x, y)) || !permits(x, y)) {
                    alpha[i] = -1;
                    continue;
                }
                Pixel ink = primary;
                if (!repairs.empty())
                    ink = repairs.at(std::size_t(y) * w + x);
                if (ramp)
                    ink = ramp->sample(map[i], map[i + n], x + x0, y + y0);
                else if (fields) {
                    auto next = fields->color(x, y);
                    if (!next) {
                        alpha[i] = -1;
                        continue;
                    }
                    ink = *next;
                }
                auto base = previous[i] = r.pixel(x, y);
                nonempty = true;
                front[i] = ink.r / 65535.f;
                front[n + i] = ink.g / 65535.f;
                front[2 * n + i] = ink.b / 65535.f;
                alpha[i] = cfg.opacity * .01f * ((erase && !ramp) ? 1.f : ink.a / 65535.f);
                if (!coverage.coverage.empty())
                    alpha[i] *= coverage.at(x, y) / 255.f;
                back[i] = base.r / 65535.f;
                back[n + i] = base.g / 65535.f;
                back[2 * n + i] = base.b / 65535.f;
            }
            if (!nonempty)
                continue;
            if (!erase)
                canvas::blend(canvas::Blend(cfg.blend), back, front, blended);
            for (std::size_t i = 0; i < n; ++i) {
                if (alpha[i] < 0 || (!replace_alpha && !alpha[i]))
                    continue;
                const int x = region.x + int(i);
                const auto base = previous[i];
                const float ba = base.a / 65535.f, fa = alpha[i];
                const float retained = ba * (1 - (replace_alpha ? cfg.opacity * .01f : fa));
                const float out = fa + retained;
                auto over = [&](std::size_t k) {
                    return unit(out > 0 ? (std::lerp(front[k], blended[k], ba) * fa + back[k] * retained) / out
                                        : back[k]);
                };
                Pixel next = erase ? Pixel{base.r, base.g, base.b, unit(ba * (1 - fa))}
                                   : Pixel{over(i), over(i + n), over(i + 2 * n), unit(out)};
                if (layer.appearance.lock_alpha) {
                    if (!base.a || erase)
                        continue;
                    next.a = base.a;
                }
                if (weighted)
                    next = canvas::selected_pixel(base, next, selection.coverage_document(x + x0, y + y0));
                if (r.depth == 32)
                    next = Pixel::rgba8((next.r + 128) / 257, (next.g + 128) / 257, (next.b + 128) / 257,
                                        (next.a + 128) / 257);
                if (next == base)
                    continue;
                dest.set_pixel(x, y, next);
                dirty = true;
            }
        }
        if (!dirty)
            return false;
        check(options.cancellation);
        // The data is captured before the transaction and never sampled
        // again after committing. The old raster remains the undo snapshot.
        return commit(output, std::move(dest));
    }
    bool commit(Document& output, Raster dest) {
        check(options.cancellation);
        output.transact(
            options.tool == Tool::Gradient ? "@studioTools.gradient" : "@studioTools.fillRegion",
            [&](DocumentData& data) {
                auto& plane = *data.active_plane();
                plane.raster = std::move(dest);
                plane.pixels_changed = plane.raster_modified = true;
                plane.ink.reset();
            },
            HistorySelection::PreserveCurrent);
        return true;
    }
};
}  // namespace

Rect fill_mask_area(const Document& doc, const StrokeOptions& o, const Layer& mask,
                    const std::function<void(int, int, unsigned)>& put) {
    if (!o.paint_mask || o.tool != Tool::FillRegion || !o.input_path || o.input_path->empty() ||
        o.process.area == AreaRule::Particles || contours(o.process.output))
        throw std::invalid_argument("studioTools.writable");
    const auto& c = mask.common;
    Field f(doc, o, mask, false, c.x, c.y, c.width, c.height, nullptr);
    auto bounds = f.solve();
    for (int y = bounds.y; y < bounds.y + bounds.height; ++y) {
        check(o.cancellation);
        for (int x = bounds.x; x < bounds.x + bounds.width; ++x)
            if (auto alpha = f.weight(x, y))
                put(x, y, alpha);
    }
    return bounds;
}
bool apply_region(Document& doc, const StrokeOptions& o, Rect* local_damage, const PreviewScene* prepared) {
    if (local_damage)
        *local_damage = {};
    if (!o.input_path || o.input_path->empty())
        return false;
    const auto& d = doc.data;
    const auto& layer = d.layers.at(d.current_layer);
    if (o.tool == Tool::SelectRegion) {
        const auto size = selection_carrier_size(doc.region_selection, d.base.width(), d.base.height());
        auto origin = doc.region_selection.origin;
        Field field(doc, o, layer, true, origin[0], origin[1], size[0], size[1], prepared);
        auto box = field.solve();
        if (!field.coverage.coverage.empty()) {
            for (int y = box.y; y < box.y + box.height; ++y) {
                check(o.cancellation);
                for (int x = box.x; x < box.x + box.width; ++x)
                    if (field.mask.test(x, y))
                        field.mask.set_coverage(x, y, std::uint8_t(field.coverage.at(x, y)));
            }
        }
        auto next = combine_selection_mask(doc.region_selection, SelectionCombine(o.process.combine), d.base.width(),
                                           d.base.height(), box, field.mask);
        if (next == doc.region_selection)
            return false;
        check(o.cancellation);
        doc.select_region_with_effect(std::move(next), "@studioTools.selectRegion");
        return true;
    }
    if (o.tool != Tool::FillRegion && o.tool != Tool::Gradient)
        throw std::invalid_argument("fill.invalid");
    auto* plane = d.active_plane();
    const bool bitmap = plane && o.tool == Tool::FillRegion && line_bitmap_scale(layer, *plane);
    if (!plane || !plane->raster || (!bitmap && !plane->raster->can_edit()))
        throw std::invalid_argument("studioTools.writable");
    if (o.tool == Tool::Gradient && o.process.ramp.new_layer && !o.process.erase && unpack(o.color).a) {
        // Draw into a detached, page-sized layer. A cancelled or empty drag
        // leaves no empty layer or separate layer-creation undo step.
        DocumentData data;
        data.base = d.base;
        data.dga = d.dga;
        data.current_layer = 0;
        data.layers.push_back(make_layer(data.base, {.depth = plane->raster->depth}));
        Document empty(std::move(data));
        empty.region_selection = doc.region_selection;
        auto normal = o;
        normal.process.ramp.new_layer = false;
        if (!apply_region(empty, normal))
            return false;
        auto result = std::move(empty.data.layers.front());
        result.appearance.purpose = LayerAppearance::Purpose::Gradient;
        check(o.cancellation);
        doc.transact("@studioTools.gradient", [&](DocumentData& next) {
            const auto index = std::size_t(next.current_layer) + 1;
            next.layers.insert(next.layers.begin() + index, std::move(result));
            next.current_layer = int(index);
        });
        return true;
    }
    Field f(doc, o, layer, false, layer.common.x, layer.common.y, bitmap ? layer.common.width : plane->raster->width,
            bitmap ? layer.common.height : plane->raster->height, prepared);
    auto bounds = f.solve();
    if (!f.paint(doc, bounds))
        return false;
    if (local_damage)
        *local_damage = bounds;
    return true;
}
}  // namespace retas::studio
