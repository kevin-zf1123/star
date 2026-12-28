#include "app.hpp"
#include "plane_pick.hpp"
#include "rgb_hex.hpp"
#include "../drawing_planes.hpp"
#include "../render/reference_sample.hpp"
#include "../../canvas/stroke_projection.hpp"
#include "../../tools/vector/drawing_index.hpp"
#include "../../tools/layer_reference.hpp"
#include "../../tools/process_geometry.hpp"
#include "retas/layer_plane.hpp"
#include "retas/light_table.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace retas::studio {
namespace {
unsigned trace_color(std::uint64_t c) {
    return unsigned(((c >> 8) & 255) << 16 | ((c >> 24) & 255) << 8 | ((c >> 40) & 255));
}
}  // namespace
void App::setup_trace_planes(Layer& layer) {
    auto main = std::move(layer.planes.back());
    layer.planes.clear();
    for (std::size_t j = cut.trace_colors.size(); j > 0; --j) {
        auto title = tr("trace.colorPlane") + " " + std::to_string(j);
        auto plane = make_plane(layer, 0x21220001, encode_native_preference_text(title, project.encoding()),
                                pack_ink(cut.trace_colors[j - 1]));
        plane.common.flags[4] = 1;
        layer.planes.push_back(std::move(plane));
    }
    main.common.name = encode_native_preference_text(tr("trace.main"), project.encoding());
    layer.current_plane = int(layer.planes.size());
    layer.planes.push_back(std::move(main));
}
void App::trace_planes(ui::Rect box) {
    using ui::Kind;
    using ui::Widget;
    const auto& data = project.active().document->data;
    auto& colors = cut.trace_colors;
    const float width = box.w - 14, gap = 5;
    put({TraceBody, Dlg, Kind::Group, box});
    auto load = [this](const std::vector<unsigned>& values) {
        cut.trace_colors = values;
        cut.trace_selected = values.size();
        cut.error.clear();
        rebuild = true;
    };
    std::vector<unsigned> prior;
    bool has_prior = false;
    auto take = [&](const Layer& l) {
        if (has_prior || (l.family != 0x22100000 && l.family != 0x24400000))
            return;
        has_prior = true;
        for (auto it = l.planes.rbegin(); it != l.planes.rend() && prior.size() < 64; ++it)
            if (it->family == 0x21220001)
                prior.push_back(trace_color(it->common.color));
    };
    take(data.layers.at(data.current_layer));
    for (auto it = data.layers.rbegin(); it != data.layers.rend() && !has_prior; ++it)
        take(*it);
    auto third = (width - 2 * gap) / 3;
    button(TracePreset, TraceBody, {0, 0, third, 31}, tr("trace.last"),
           [this, load] { load(preferences_.default_planes); });
    button(
        TracePrior, TraceBody, {third + gap, 0, third, 31}, tr("trace.fromLayer"), [prior, load] { load(prior); },
        false, has_prior);
    button(TraceDefault, TraceBody, {2 * (third + gap), 0, third, 31}, tr("dialogs.reset"), [this, load] {
        const Preferences defaults;
        cut.trace_palette = defaults.trace_palette;
        load(defaults.default_planes);
    });
    label(TraceMain, TraceBody, {0, 38, width, 24},
          tr("trace.main") + " + " + std::to_string(colors.size()) + " " + tr("trace.count"), 13);
    auto chips = [&](const std::vector<unsigned>& list, bool palette, float y) {
        const unsigned cols = std::max(1u, unsigned(width / 43));
        const float pitch = width / cols;
        for (std::size_t i = 0; i < list.size(); ++i) {
            unsigned rgb = list[i];
            Widget spot{
                dynamic_id++, TraceBody, Kind::Button, {(i % cols) * pitch, y + (i / cols) * 40.f, pitch - 4, 36}};
            spot.tip = spot.accessible_name = rgb_hex::hex(rgb);
            spot.selected = palette ? rgb_hex::parse_color(cut.trace_hex) == rgb : i == cut.trace_selected;
            spot.paint = [this, rgb, i, palette](auto& p, ui::Rect b) {
                const auto c = ui::palette(scene().theme());
                p.box(b.inset(4), ui::Color::rgb(rgb), 5, c.edge, 1, 1);
                if (!palette) {
                    auto lum = 3 * ((rgb >> 16) & 255) + 6 * ((rgb >> 8) & 255) + (rgb & 255);
                    p.text(b, std::to_string(i + 1), ui::Color::rgb(lum > 1350 ? 0 : 0xffffff), 12, ui::Align::Center);
                }
            };
            spot.on_event = [this, rgb, i, palette](auto&, ui::Id, const auto& e) {
                if (e.type != ui::Input::Action)
                    return;
                if (!palette)
                    cut.trace_selected = i;
                cut.trace_hex = rgb_hex::hex(rgb);
                cut.error.clear();
                rebuild = true;
            };
            put(std::move(spot));
        }
        return y + std::max<std::size_t>(1, (list.size() + cols - 1) / cols) * 40;
    };
    auto y = chips(colors, false, 66) + 3;
    auto valid = cut.trace_selected < colors.size();
    const float part = std::min(95.f, width * .24f);
    Widget field{TraceEdit, TraceBody, Kind::TextField, {0, y, part, 31}, 0, cut.trace_hex};
    field.accessible_name = tr("display.hex");
    field.on_event = [this](auto& s, ui::Id id, const auto& e) {
        if (e.type == ui::Input::Change)
            cut.trace_hex = s.get(id).text;
    };
    put(std::move(field));
    auto color = [this]() -> std::optional<unsigned> {
        auto v = rgb_hex::parse_color(cut.trace_hex);
        if (!v) {
            cut.error = tr("display.bad_color");
            rebuild = true;
        }
        return v;
    };
    color_button(ColorPickTrace, TraceBody, {part + 2, y, 31, 31}, rgb_hex::parse_color(cut.trace_hex).value_or(0u),
                 true, [this](unsigned c) {
                     cut.trace_hex = rgb_hex::hex(c);
                     if (cut.trace_selected < cut.trace_colors.size())
                         cut.trace_colors[cut.trace_selected] = c;
                     cut.error.clear();
                 });
    auto pitch = (width - part - 99) / 3;
    button(
        TraceAdd, TraceBody, {part + 37, y, pitch - 3, 31}, tr("trace.add"),
        [this, color] {
            if (auto rgb = color(); rgb && cut.trace_colors.size() < 64) {
                cut.trace_colors.push_back(*rgb);
                cut.trace_selected = cut.trace_colors.size() - 1;
                cut.error.clear();
                rebuild = true;
            }
        },
        false, colors.size() < 64);
    button(
        TraceApply, TraceBody, {part + pitch + 37, y, pitch - 3, 31}, tr("trace.apply"),
        [this, color] {
            if (auto rgb = color(); rgb && cut.trace_selected < cut.trace_colors.size()) {
                cut.trace_colors[cut.trace_selected] = *rgb;
                cut.error.clear();
                rebuild = true;
            }
        },
        false, valid);
    button(
        TraceDelete, TraceBody, {part + 2 * pitch + 37, y, pitch - 3, 31}, tr("trace.remove"),
        [this] {
            auto& list = cut.trace_colors;
            if (cut.trace_selected < list.size())
                list.erase(list.begin() + cut.trace_selected);
            cut.trace_selected = list.size();
            rebuild = true;
        },
        false, valid);
    auto move = [this](int step) {
        auto i = cut.trace_selected;
        auto j = std::ptrdiff_t(i) + step;
        auto& list = cut.trace_colors;
        if (i < list.size() && j >= 0 && std::size_t(j) < list.size()) {
            std::swap(list[i], list[j]);
            cut.trace_selected = j;
            rebuild = true;
        }
    };
    icon(
        TracePrev, TraceBody, {width - 60, y, 28, 31}, Glyph::Back, tr("trace.previous"), [move] { move(-1); }, false,
        valid && cut.trace_selected > 0, 14);
    icon(
        TraceNext, TraceBody, {width - 29, y, 28, 31}, Glyph::Forward, tr("trace.next"), [move] { move(1); }, false,
        valid && cut.trace_selected + 1 < colors.size(), 14);
    y += 40;
    label(TraceChooser, TraceBody, {0, y, width - 111, 29}, tr("trace.palette"), 13);
    button(
        TracePaletteAdd, TraceBody, {width - 106, y, 50, 29}, "+",
        [this, color] {
            if (auto rgb = color(); rgb && cut.trace_palette.size() < 64) {
                if (std::ranges::find(cut.trace_palette, *rgb) == cut.trace_palette.end())
                    cut.trace_palette.push_back(*rgb);
                cut.error.clear();
                rebuild = true;
            }
        },
        false, cut.trace_palette.size() < 64, tr("trace.saveColor"));
    button(
        TracePaletteRemove, TraceBody, {width - 51, y, 50, 29}, "−",
        [this, color] {
            if (auto rgb = color()) {
                std::erase(cut.trace_palette, *rgb);
                cut.error.clear();
                rebuild = true;
            }
        },
        false, !cut.trace_palette.empty(), tr("trace.dropColor"));
    y = chips(cut.trace_palette, true, y + 34);
    label(TracePreview, TraceBody, {0, y, width, 27}, tr("trace.hint"), 12);
    scene().set_vertical_scroll(TraceBody, y + 35, cut.trace_scroll, 39);
}
namespace {
struct PlaneHit {
    std::size_t owner{}, child{};
    unsigned rgb{};
    std::uint64_t area{};
    float distance{std::numeric_limits<float>::infinity()};
    bool ink{};
    void sample(unsigned a, float d, float radius) {
        if (!a)
            return;
        if (d <= radius)
            area += a;
        distance = std::min(distance, d);
    }
};
// Distances are measured in document pixels, independent of the monitor DPI.
// Only the current strip of the mask is resident, including for A3 scans.
struct PickMask {
    ToolPath path;
    bool interior{};
    double radius{};
    Rect bounds{};
    PickMask(std::span<const ToolPoint> input, const ProcessSettings& cfg, const BaseInfo& base) {
        if (input.empty())
            return;
        if (cfg.input == Form::Point)
            path = {input.back()};
        else {
            auto paths = construct_paths(input, cfg);
            if (paths.empty())
                return;
            path = std::move(paths.front());
        }
        if (path.empty())
            return;
        interior = (fixed_input(cfg.input) || cfg.input == Form::Lasso) && path.size() >= 3;
        if (interior)
            path.push_back(path.front());
        radius = std::clamp(.5 * cfg.diameter, .75, 8192.);
        double left = base.width(), top = base.height(), right = 0, bottom = 0;
        for (auto p : path) {
            if (!std::isfinite(p.x) || !std::isfinite(p.y))
                return;
            left = std::min(left, p.x);
            top = std::min(top, p.y);
            right = std::max(right, p.x);
            bottom = std::max(bottom, p.y);
        }
        auto clamp = [](double p, int limit) { return int(std::clamp(p, 0., double(limit))); };
        const auto margin = radius + 1;
        int x = clamp(std::floor(left - margin), base.width()), y = clamp(std::floor(top - margin), base.height());
        bounds = {x, y, clamp(std::ceil(right + margin), base.width()) - x,
                  clamp(std::ceil(bottom + margin), base.height()) - y};
    }
    template <class F> void visit(F action) const {
        if (bounds.width <= 0 || bounds.height <= 0)
            return;
        std::vector<float> mask;
        std::vector<double> cross;
        const int length = std::clamp(262144 / bounds.width, 1, 256);
        for (int row = bounds.y; row < bounds.y + bounds.height; row += length) {
            Rect strip{bounds.x, row, bounds.width, std::min(length, bounds.y + bounds.height - row)};
            mask.assign(std::size_t(strip.width) * strip.height, std::numeric_limits<float>::infinity());
            bool any = false;
            for (int y = row; y < row + strip.height; ++y) {
                const auto line = mask.data() + std::size_t(y - row) * strip.width;
                double v = y + .5;
                cross.clear();
                auto col = [&](double x) { return int(std::clamp(x, double(strip.x), double(strip.x + strip.width))); };
                for (std::size_t i = 0; i < path.size(); ++i) {
                    const auto a = path[i ? i - 1 : 0], b = path[i];
                    if (v < std::min(a.y, b.y) - radius || v > std::max(a.y, b.y) + radius)
                        continue;
                    const double dx = b.x - a.x, dy = b.y - a.y, dd = dx * dx + dy * dy;
                    if (interior && ((a.y > v) != (b.y > v)))
                        cross.push_back(a.x + (v - a.y) * dx / dy);
                    // Restrict each scan line to the strip touched by the capsule.
                    double lo = 0, hi = 1;
                    if (dy != 0) {
                        lo = std::clamp((v - a.y - std::copysign(radius, dy)) / dy, 0., 1.);
                        hi = std::clamp((v - a.y + std::copysign(radius, dy)) / dy, 0., 1.);
                    }
                    int first = col(std::floor(a.x + std::min(lo * dx, hi * dx) - radius));
                    int end = col(std::ceil(a.x + std::max(lo * dx, hi * dx) + radius));
                    for (int x = first; x < end; ++x) {
                        double u = x + .5;
                        double t = dd ? std::clamp(((u - a.x) * dx + (v - a.y) * dy) / dd, 0., 1.) : 0.;
                        double du = u - a.x - dx * t, dv = v - a.y - dy * t;
                        double d2 = du * du + dv * dv;
                        if (d2 > radius * radius)
                            continue;
                        auto& z = line[x - strip.x];
                        z = std::min(z, float(std::sqrt(d2)));
                        any = true;
                    }
                }
                std::ranges::sort(cross);
                for (std::size_t i = 1; i < cross.size(); i += 2) {
                    auto a = col(std::ceil(cross[i - 1] - .5)), b = col(std::ceil(cross[i] - .5));
                    if (a < b) {
                        std::fill(line + (a - strip.x), line + (b - strip.x), 0.f);
                        any = true;
                    }
                }
            }
            if (any)
                action(strip, mask);
        }
    }
};
}  // namespace

void App::pick_planes(std::span<const ToolPoint> input, const ProcessSettings& cfg) {
    if (!project.editable() || !project.active_id())
        return;
    auto& data = project.active().document->data;
    if (data.current_layer < 0 || std::size_t(data.current_layer) >= data.layers.size())
        return;
    const auto& current = data.layers[data.current_layer];
    if (current.family == 0x10040000) {
        // Read the uncomposited back paint, without the boundary, paper,
        // layer opacity or a tinted light-table registration.
        const auto paint = std::ranges::find(current.planes, 0x12400001u, &Plane::family);
        if (paint == current.planes.end() || !paint->raster || !paint->common.flags[1] || !current.common.flags[1] ||
            !current.appearance.visible()) {
            message(tr("pickPlane.none"));
            return;
        }
        const auto& raster = *paint->raster;
        const auto scale = raster.resolution / data.base.dpi;
        const auto& favorites = preferences_.liquid.favorites;
        auto palette =
            favorites.empty() ? std::span<const unsigned>(drawing_colors) : std::span<const unsigned>(favorites);
        if (cfg.plane_light) {
            plane_pick::Query light;
            for (auto rgb : palette)
                light.targets.push_back({0, 0, rgb, true});
            if (auto slot = light.match(*this, input, cfg, plane_pick::Query::LightOnly)) {
                set_color(palette[*slot]);
                return;
            }
        }
        const PickMask mask(input, cfg, data.base);
        std::vector<PlaneHit> hits;
        for (auto rgb : palette)
            hits.push_back({0, 0, rgb});
        const bool nearest = cfg.input == Form::Point || cfg.plane_nearest;
        std::map<unsigned, std::size_t> matched;
        mask.visit([&](Rect area, const auto& distances) {
            for (std::size_t i = 0; i < distances.size(); ++i) {
                if (!std::isfinite(distances[i]))
                    continue;
                double u = (area.x + double(i % area.width) + .5 - current.common.x) * scale;
                double v = (area.y + double(i / area.width) + .5 - current.common.y) * scale;
                if (!(u >= 0 && v >= 0 && u < raster.width && v < raster.height))
                    continue;
                auto pixel = raster.pixel(int(u), int(v));
                if (!pixel.a ||
                    (paint->common.opacity_mode == 5 && pixel.r == 65535 && pixel.g == 65535 && pixel.b == 65535))
                    continue;
                const unsigned rgb = (unsigned(pixel.r >> 8) << 16) | (unsigned(pixel.g >> 8) << 8) | (pixel.b >> 8);
                auto key = matched.find(rgb);
                std::size_t winner = 0;
                if (key != matched.end())
                    winner = key->second;
                else {
                    int min = INT_MAX;
                    for (std::size_t k = 0; k < hits.size(); ++k) {
                        int cost = 0;
                        for (unsigned shift : {0, 8, 16}) {
                            int delta = int((rgb >> shift) & 255) - int((hits[k].rgb >> shift) & 255);
                            cost += delta * delta;
                        }
                        if (cost < min) {
                            min = cost;
                            winner = k;
                        }
                    }
                    if (matched.size() < 4096)
                        matched.emplace(rgb, winner);
                }
                hits[winner].sample(pixel.a, distances[i], mask.interior ? .01f : float(mask.radius));
            }
        });
        const PlaneHit* best = nullptr;
        for (const auto& h : hits)
            if (std::isfinite(h.distance) &&
                (!best || (nearest ? std::pair{h.distance, best->area} < std::pair{best->distance, h.area}
                                   : std::pair{h.area, best->distance} > std::pair{best->area, h.distance})))
                best = &h;
        if (best)
            set_color(best->rgb);
        else
            message(tr("pickPlane.none"));
        return;
    }
    plane_pick::Query query;
    query.collect(*this, cfg, false);
    if (auto index = query.match(*this, input, cfg, plane_pick::Query::Tool)) {
        const auto& chosen = query.targets[*index];
        project.select_plane(chosen.owner, chosen.child);
        message(plane_title(chosen.owner, chosen.child));
        resolve_tool();
        rebuild = true;
    } else
        message(tr("pickPlane.none"));
}

void plane_pick::Query::collect(const App& app, const ProcessSettings& cfg, bool lines_only) {
    targets.clear();
    prepared.clear();
    drawing.reset();
    const auto& data = app.project.active().document->data;
    const auto& current = data.layers.at(data.current_layer);
    const auto& checks = app.checked_art();
    auto selected = cfg.all_layers && cfg.source == FillSource::Selected && !checks.empty()
                        ? selected_art(data, checks, ArtUse::Clipboard)
                        : ArtTargets{};
    for (std::size_t i = data.layers.size(); i-- > 0;) {
        auto& l = data.layers[i];
        const bool self = &l == &current;
        if (l.opaque || excluded_reference(l, cfg) ||
            (!cfg.plane_hidden && (!l.common.flags[1] || !l.appearance.visible() || !l.common.opacity)))
            continue;
        if (!cfg.all_layers && !self)
            continue;
        if (cfg.all_layers &&
            ((cfg.omit_self && self) || (cfg.source == FillSource::References && !l.appearance.reference) ||
             (cfg.source == FillSource::Group && l.appearance.group != current.appearance.group) ||
             (cfg.source == FillSource::Selected && !(checks.empty() ? l.common.flags[2] != 0 : selected.contains(i)))))
            continue;
        for (std::size_t j = l.planes.size(); j-- > 0;) {
            const auto& p = l.planes[j];
            if (p.opaque || excluded_reference(p, cfg) ||
                (!cfg.plane_hidden && (!p.common.flags[1] || !p.common.opacity)))
                continue;
            if (auto it = selected.find(i);
                it != selected.end() && std::ranges::find(it->second, j) == it->second.end())
                continue;
            bool ink = p.family == 0x21210001 || p.family == 0x21220001 || is_line_bitmap(p.family);
            if (!ink && (lines_only || !p.raster || !p.raster->can_edit()))
                continue;
            targets.push_back({i, j, trace_color(p.common.color), ink});
        }
    }
}

std::optional<std::size_t> plane_pick::Query::match(const App& app, std::span<const ToolPoint> input,
                                                     const ProcessSettings& cfg, Mode mode) {
    if (targets.empty() || input.empty())
        return {};
    const auto& project = app.project;
    const bool table = cfg.plane_light && !app.light_hidden && project.table_opacity() &&
                       (project.has_light_tables() || app.in_light_page());
    if (mode == LightOnly && !table)
        return {};
    const auto& data = project.active().document->data;
    const PickMask mask(input, cfg, data.base);
    if (mask.bounds.width <= 0 || mask.bounds.height <= 0)
        return {};
    std::vector<PlaneHit> all;
    all.reserve(targets.size());
    for (const auto& target : targets) {
        auto& h = all.emplace_back(target.owner, target.child, target.rgb);
        h.ink = target.ink;
    }
    const bool point = mode == Tool && cfg.input == Form::Point;
    const float inside = mask.interior ? .01f : point ? .72f : float(mask.radius);
    auto best = [&]() -> const PlaneHit* {
        const PlaneHit* winner = nullptr;
        for (auto& h : all) {
            if (!std::isfinite(h.distance))
                continue;
            if (!winner || ((cfg.plane_nearest || point)
                                ? std::pair{h.distance, winner->area} < std::pair{winner->distance, h.area}
                                : std::pair{h.area, winner->distance} > std::pair{winner->area, h.distance}))
                winner = &h;
        }
        return winner;
    };
    if (table) {
        std::vector<ReferenceSampler> sheets;
        for (const auto& ref : app.reference_targets()) {
            // Ignore synthetic onion skins. The flipper's starting sheet is
            // the only temporary reference that contributes original colors.
            if ((!ref.registration && !app.in_light_page()) || !ref.visible ||
                ref.opacity * project.table_opacity() < 50 || ref.id == project.active_id())
                continue;
            auto it = app.cache.find(ref.id);
            if (it == app.cache.end() || !it->second.picture || !project.current(it->second.key))
                continue;
            const auto& picture = *it->second.picture;
            const auto& source = it->second.pixels;
            if (source.size() != std::size_t(picture.width) * picture.height)
                continue;
            ReferenceView view{int(picture.width), int(picture.height), source};
            view.pose = ref.pose;
            view.warp = ref.warp;
            view.flip_x = ref.flip_x;
            view.flip_y = ref.flip_y;
            view.high_quality = app.preferences_.table.quality;
            sheets.emplace_back(view);
        }
        // Resolve stack priority per pixel. Ink near the perimeter on a local
        // sheet must not hide a direct hit on a shared registration.
        if (!sheets.empty())
            mask.visit([&](Rect b, const auto& distances) {
                for (std::size_t k = 0; k < distances.size(); ++k) {
                    if (!std::isfinite(distances[k]))
                        continue;
                    const double x = b.x + .5 + k % b.width, y = b.y + .5 + k / b.width;
                    for (const auto& sheet : sheets) {
                        const auto pixel = light_table_straight(sheet.at(x, y));
                        if (!pixel.a || std::min({pixel.r, pixel.g, pixel.b}) > 247)
                            continue;
                        const int rgb[] = {pixel.r, pixel.g, pixel.b};
                        PlaneHit* nearest = nullptr;
                        int cost = INT_MAX;
                        for (auto& h : all) {
                            if (!h.ink)
                                continue;
                            int d = 0;
                            for (int c = 0; c < 3; ++c) {
                                int delta = rgb[c] - int((h.rgb >> (16 - 8 * c)) & 255);
                                d += delta * delta;
                            }
                            if (d < cost) {
                                nearest = &h;
                                cost = d;
                            }
                        }
                        if (nearest)
                            nearest->sample(pixel.a, distances[k], inside);
                        break;
                    }
                }
            });
    }
    if (!best() && mode != LightOnly) {
        const auto scene = app.strokes.drawing_scene(project);
        const auto spatial = app.strokes.spatial(project);
        for (auto& h : all) {
            const auto index = std::size_t(&h - all.data());
            const auto& owner = data.layers[h.owner];
            const auto& c = owner.common;
            const auto& child = owner.planes[h.child];
            // For a plain drawing the single-child compositor reads just
            // this mask. The prepared scene already contains the same AA2
            // samples, including the last stroke and its fractional edges.
            if ((owner.family == 0x22100000 || owner.family == 0x24400000) && c.opacity == 100 && c.opacity_mode == 1 &&
                c.resolution == data.base.dpi && c.depth == 32 && !owner.appearance.draws_effect() && !child.ink &&
                !child.raster && (child.family == 0x21210001 || child.family == 0x21220001)) {
                const auto* coverage = scene ? StrokeProjection::drawing_mask(*scene, h.owner, h.child) : nullptr;
                std::optional<Raster> nearby;
                if (!coverage && spatial && int(h.owner) == data.current_layer) {
                    // Raw-pixel display does not have a prepared AA2 mask.
                    // Use the pen's spatial index to rasterize the probe only.
                    const auto left = std::int64_t(mask.bounds.x) - c.x;
                    const auto top = std::int64_t(mask.bounds.y) - c.y;
                    const auto right = std::min<std::int64_t>(c.width, left + mask.bounds.width);
                    const auto bottom = std::min<std::int64_t>(c.height, top + mask.bounds.height);
                    if (right <= 0 || bottom <= 0 || left >= c.width || top >= c.height)
                        continue;
                    Rect box{int(std::max<std::int64_t>(0, left)), int(std::max<std::int64_t>(0, top))};
                    box.width = int(right) - box.x;
                    box.height = int(bottom) - box.y;
                    auto lines = spatial->render(h.child, drawing_edit::grid(box, 1));
                    if (lines.lines.strokes.empty())
                        continue;
                    VectorRenderContext context{c.width, c.height, 32, c.resolution, 16, {}, std::nullopt, 2};
                    nearby = vector_render_detail::render_stored_line_mask(lines, context, {});
                    coverage = &*nearby;
                }
                if (!coverage && !c.flags[0] && std::ranges::all_of(owner.planes, [](const Plane& p) {
                        return !p.ink && (p.family == 0x21210001 || p.family == 0x21220001);
                    })) {
                    // Before priming has finished, decode a shared owner once
                    // instead of rebuilding its full graph for every child.
                    if (!drawing || drawing_owner != h.owner) {
                        DocumentData view;
                        view.base = data.base;
                        view.dga = data.dga;
                        view.current_layer = 0;
                        auto& layer = view.layers.emplace_back(owner);
                        layer.common.flags[1] = 1;
                        for (auto& p : layer.planes)
                            p.common.flags[1] = 1;
                        PreviewOptions opt;
                        opt.retain_edit_buffers = opt.drawing_plane_inks = opt.drawing_vector_antialias = true;
                        drawing.emplace(view, nullptr, nullptr, opt);
                        drawing_owner = h.owner;
                    }
                    coverage = StrokeProjection::drawing_mask(*drawing, 0, h.child);
                }
                if (coverage) {
                    mask.visit([&](Rect b, const auto& distances) {
                        for (std::size_t k = 0; k < distances.size(); ++k) {
                            if (!std::isfinite(distances[k]))
                                continue;
                            auto x = std::int64_t(b.x) + int(k % b.width) - c.x;
                            auto y = std::int64_t(b.y) + int(k / b.width) - c.y;
                            if (x >= 0 && y >= 0 && x < coverage->width && y < coverage->height)
                                h.sample(coverage->pixel(int(x), int(y)).a / 257, distances[k], inside);
                        }
                    });
                    continue;
                }
            }
            auto prepare = [&] {
                // Preserve the native vector graph. Its plane references use the original indices.
                DocumentData view;
                view.base = data.base;
                view.dga = data.dga;
                view.current_layer = 0;
                auto& layer = view.layers.emplace_back(data.layers[h.owner]);
                layer.common.flags[1] = 1;
                layer.appearance.group = 0;
                layer.current_plane = int(h.child);
                for (std::size_t n = 0; n < layer.planes.size(); ++n)
                    layer.planes[n].common.flags[1] = (n == h.child);
                PreviewOptions opt;
                opt.drawing_vector_antialias = true;
                opt.drawing_plane_inks = true;
                return PreviewScene(view, nullptr, {}, opt);
            };
            auto visit = [&](const PreviewScene& source) {
                mask.visit([&](Rect b, const auto& distances) {
                    auto raster = source.render_layers(b);
                    const auto& pixels = raster.pixels();
                    for (std::size_t k = 0; k < pixels.size(); ++k)
                        if (std::isfinite(distances[k]))
                            h.sample(pixels[k].a, distances[k], inside);
                });
            };
            if (mode == Hover && index < 16) {
                auto entry = prepared.find(index);
                if (entry == prepared.end())
                    entry = prepared.emplace(index, prepare()).first;
                visit(entry->second);
            } else
                visit(prepare());
        }
    }
    if (auto chosen = best())
        return std::size_t(chosen - all.data());
    return {};
}
}  // namespace retas::studio
