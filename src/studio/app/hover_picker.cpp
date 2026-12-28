#include "../../tools/layer_reference.hpp"
#include "../../tools/vector/vector_sweep.hpp"
#include "app.hpp"
#include "plane_pick.hpp"
#include "../../tools/process_geometry.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cmath>
#include <cstring>

// Original matching and vote rules by Richard, retas-patches 1.1.3.
// Keep directional trace matching on the drawing. Registered sheets are
// sampled before their display tint, blend and opacity are applied.
#define PLANE_SELECTION_SKIP_LEGACY_MATCH
#include "../extensions/hover_picker/gesture_match.h"
#include "../extensions/hover_picker/stroke_match.h"
#include "../extensions/hover_picker/trace_rescue.h"
#undef PLANE_SELECTION_SKIP_LEGACY_MATCH

// Include the C headers at file scope. The Windows SDK can declare members
// of std in its C compatibility headers, even after the C++ versions.
namespace retas::studio {
namespace picker {
using ::Sample;
using ::Selection;
using ::TracePath;
using ::allows_hover;
using ::clear_line;
using ::follow_trace;
using ::observe_trace;
using ::open_selection;
using ::step_selection;
using ::sweep_direction;
using ::trace_display_candidate;
constexpr auto hold = std::chrono::milliseconds(45);
constexpr auto tick = std::chrono::milliseconds(15);
constexpr auto grace = std::chrono::milliseconds(250);
unsigned clock_ms(Clock::time_point now) {
    return unsigned(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
}
unsigned rgb(std::uint64_t color) {
    return unsigned(((color >> 8) & 255) << 16 | ((color >> 24) & 255) << 8 | ((color >> 40) & 255));
}
unsigned sample(const ui::Picture& picture, int x, int y) {
    if (!picture || x < 0 || y < 0 || unsigned(x) >= picture->width || unsigned(y) >= picture->height)
        return UINT32_MAX;
    const auto* p = picture->rgba.data() + 4 * (std::size_t(y) * picture->width + x);
    return p[3] ? (unsigned(p[0]) << 16) | (unsigned(p[1]) << 8) | p[2] : UINT32_MAX;
}
// Projected shots can use a perspective camera, for which the ordinary
// affine paper transform alone cannot map a screen point to the editing cel.
struct SampleSpace {
    const App& app;
    std::optional<Homography> from_stage;
    explicit SampleSpace(const App& host) : app(host) {
        if (app.projected_canvas)
            from_stage = app.projected_canvas->active.placement().inverse();
    }
    std::optional<ToolPoint> map(ui::Point point, bool clip = true) const {
        const auto& base = app.project.active().document->data.base;
        ToolPoint result{};
        if (from_stage) {
            const auto& shot = *app.projected_canvas;
            const auto& paper = shot.view.paper;
            const auto local = shot.view.transform.unmap(point);
            if (paper.empty() || (clip && !paper.contains(local)))
                return {};
            const double unit = shot.space.width / double(paper.w);
            auto p = from_stage->project({(local.x - paper.x) * unit, (local.y - paper.y) * unit});
            if (!p)
                return {};
            result = {p->x, p->y};
        } else {
            const auto& paper = app.paper;
            if (paper.empty())
                return {};
            const auto local = app.paper_transform.unmap(point);
            result = {(local.x - paper.x) * base.width() / double(paper.w),
                      (local.y - paper.y) * base.height() / double(paper.h)};
        }
        if (clip && !(result.x >= 0 && result.y >= 0 && result.x < base.width() && result.y < base.height()))
            return {};
        return result;
    }
    // The hover target is specified in screen points. A magnified paper
    // pixel may fill the entire probe. Keep it as one exact texel in that case.
    void footprint(ui::Point tip, ToolPoint& at, ProcessSettings& p) const {
        const auto across = map({tip.x + 1, tip.y}, false);
        const auto down = map({tip.x, tip.y + 1}, false);
        if (across && down) {
            auto dx = std::hypot(across->x - at.x, across->y - at.y);
            auto dy = std::hypot(down->x - at.x, down->y - at.y);
            p.diameter = std::clamp(p.diameter * std::max(dx, dy), 1., 2048.);
        }
        if (p.diameter == 1 && p.input == Form::Point)
            at = {std::floor(at.x) + .5, std::floor(at.y) + .5};
    }
};
}  // namespace picker

struct App::HoverPicker {
    DrawingKey key{};
    ui::Key binding{};
    unsigned mods{}, active{};
    std::uint64_t owner{}, plane{};
    ui::Id surface{};
    Clock::time_point opened{}, next{}, clicked{};
    ui::Point at;
    ui::Rect panel;
    std::array<unsigned, PLANE_COUNT> colors{};
    ProcessSettings options;
    plane_pick::Query query;
    std::size_t first{};
    bool shown{}, fill{}, press{};
    int confirmed{-1}, clicked_row{-1};
    picker::Selection selection{};
    picker::TracePath path{};
    float row{27};
    int page(std::size_t index) {
        const auto start = index / PLANE_COUNT * PLANE_COUNT;
        if (first != start || !active) {
            first = start;
            active = 0;
            for (std::size_t n = 0; n < PLANE_COUNT && first + n < query.targets.size(); ++n) {
                colors[n] = query.targets[first + n].rgb;
                active |= 1u << n;
            }
            path = {};
            picker::open_selection(&selection, -1);
        }
        return int(index - first);
    }
    int swatch() const {
        if (!shown || !panel.contains(at))
            return -1;
        int i = int(std::floor((at.y - panel.y - 4) / row));
        return i >= 0 && i < PLANE_COUNT && (active & (1u << i)) ? i : -1;
    }
    int result() const {
        if (confirmed >= 0)
            return confirmed;
        if (selection.keyboard)
            return -1;
        return fill                                                                   ? selection.locked_line
               : picker::trace_display_candidate(&selection) == selection.locked_line ? selection.locked_line
                                                                                      : -1;
    }
    int probe(App& app, int dx, int dy, bool& strong) {
        using namespace picker;
        const SampleSpace space(app);
        auto point = space.map(at);
        if (!point)
            return -1;
        const auto drawing = app.cache.find(key.id);
        // Live stroke tiles are display composites. They can still contain
        // a reference in its previous position while a full render is queued.
        // Rebuild the hit test from actual planes during that interval.
        const bool pending = drawing == app.cache.end() || drawing->second.key != key ||
                             !drawing->second.updates.empty();
        const bool scoped = !fill && (pending || plane_pick::exact_probe(options));
        if (scoped || options.plane_light) {
            auto effective = options;
            space.footprint(at, *point, effective);
            const auto mode = scoped ? plane_pick::Query::Hover : plane_pick::Query::LightOnly;
            if (auto hit = query.match(app, std::span{&*point, 1}, effective, mode)) {
                strong = true;
                return page(*hit);
            }
            if (scoped)
                return -1;
        }
        if (drawing == app.cache.end())
            return -1;
        const auto& cache = drawing->second;
        auto pixel = [&](int u, int v) {
            const auto position = space.map({at.x + u, at.y + v});
            if (!position)
                return UINT32_MAX;
            const int x = int(position->x), y = int(position->y);
            if (cache.updated_key == key)
                for (auto it = cache.updates.rbegin(); it != cache.updates.rend(); ++it) {
                    auto c = sample(it->image, x - it->area.x, y - it->area.y);
                    if (c != UINT32_MAX)
                        return c;
                }
            return sample(cache.picture, x, y);
        };
        std::array<picker::Sample, RescueCapacity> samples{};
        int count = 0;
        const int radius = fill ? 2 : TraceRadius;
        auto collect = [&](int r) {
            count = 0;
            for (int y = -r; y <= r; ++y)
                for (int x = -r; x <= r; ++x) {
                    if (x * x + y * y > r * r)
                        continue;
                    auto color = pixel(x, y);
                    if (color != UINT32_MAX)
                        samples[count++] = {color, x, y};
                }
        };
        collect(radius);
        if (!count)
            return -1;
        if (fill)
            return match_fill_area(colors.data(), active, samples.data(), count, selection.locked_line);
        std::array<unsigned, 8> border{pixel(0, -12), pixel(8, -8), pixel(12, 0),  pixel(8, 8),
                                       pixel(0, 12),  pixel(-8, 8), pixel(-12, 0), pixel(-8, -8)};
        unsigned paper = 0xffffff;
        int most = 0;
        for (auto c : border)
            if (c != UINT32_MAX) {
                int n = int(std::ranges::count(border, c));
                if (n > most) {
                    most = n;
                    paper = c;
                }
            }
        const bool varied = std::ranges::count_if(border, [&](auto c) {
                                return c != UINT32_MAX && color_distance(c, paper) > 20 * 20;
                            }) >= 2;
        auto tip = tip_ink(colors.data(), active, paper, samples.data(), count);
        auto stroke = crossing_stroke(colors.data(), active, samples.data(), count, tip, dx, dy);
        if (stroke >= 0) {
            strong = true;
            return stroke;
        }
        if (tip >= 0)
            return tip;
        TraceEvidence evidence{};
        auto faint = trace_segments(colors.data(), active, paper, samples.data(), count, varied, &evidence);
        auto hit = choose_trace_segment(&evidence);
        if (varied && hit < 0) {
            auto uniform = trace_segments(colors.data(), active, paper, samples.data(), count, false, &evidence);
            if (faint < 0)
                faint = uniform;
            hit = choose_trace_segment(&evidence);
        }
        if (hit < 0)
            hit = match_rendered_trace(colors.data(), active, paper, samples.data(), count);
        if (hit >= 0)
            return hit;
        if (faint >= 0)
            return faint;
        collect(RescueRadius);
        return match_trace_rescue(colors.data(), active, samples.data(), count);
    }
};
void App::toggle_auto_pick() {
    if (liquid.picking) {
        liquid.picking = false;
        color_sweep.reset();
        rebuild = true;
        return;
    }
    if (!project.editable() || motion || xview.open || file_view.open || free_transform || gesture)
        return;
    end_hover(false);
    liquid.picking = true;
    color_sweep.reset();
    message(tr("pager.sweep"));
    rebuild = true;
}
bool App::sweep_color(const ui::Event& e) {
    using enum ui::Input;
    if (!liquid.picking)
        return false;
    auto finish = [&] {
        color_sweep.reset();
        liquid.picking = false;
        rebuild = true;
        if (scene().contains(Canvas))
            scene().invalidate(Canvas);
    };
    // Rebuilding a focused canvas delivers a synthetic blur. It should
    // only cancel a sweep if the pen has actually gone down.
    if (e.type == Blur && !color_sweep)
        return false;
    if (e.type == Cancel || e.type == Blur || !project.editable()) {
        finish();
        return true;
    }
    if (e.type != Down && e.type != Move && e.type != Up)
        return e.type != Wheel;
    auto id = project.active_id();
    auto& d = project.active().document->data;
    if (!d.active_plane()) {
        finish();
        return true;
    }
    const auto& owner = d.layers[d.current_layer];
    auto pick = plane_pick::popup(preferences_.hover);
    pick.omit_locked = true;
    if (!pick.all_layers && (owner.opaque || excluded_reference(owner, pick) || !owner.common.flags[1] ||
                             !owner.common.opacity || !owner.appearance.visible())) {
        if (e.type == Up) {
            finish();
            message(tr("pager.no_match"));
        }
        return true;
    }
    if (e.type == Down)
        color_sweep = ColorSweep{project.key(id), owner.common.runtime_identity, e.position};
    if (!color_sweep)
        return true;
    auto& scan = *color_sweep;
    if (id != scan.key.id || !project.current(scan.key) || scan.owner != owner.common.runtime_identity) {
        finish();
        return true;
    }
    if (owner.family == 0x10040000 && !paper.empty()) {
        scan.last = e.position;
        if (e.type == Up) {
            const picker::SampleSpace space(*this);
            auto pt = space.map(e.position);
            finish();
            if (pt) {
                space.footprint(e.position, *pt, pick);
                pick_planes(std::span{&*pt, 1}, pick);
            }
        }
        return true;
    }
    bool sampled = false;
    const bool scoped = plane_pick::exact_probe(pick);
    if (!paper.empty() && (scoped || (pick.plane_light && !light_hidden && project.has_light_tables()))) {
        pick.input = Form::Line;
        const picker::SampleSpace space(*this);
        const auto start = space.map(scan.last, false);
        auto end = space.map(e.position, false);
        if (!start || !end) {
            finish();
            return true;
        }
        space.footprint(e.position, *end, pick);
        const std::array path{*start, *end};
        if (!scan.query) {
            scan.query = std::make_shared<plane_pick::Query>();
            scan.query->collect(*this, pick, true);
        }
        auto& query = *scan.query;
        auto mode = scoped ? plane_pick::Query::Hover : plane_pick::Query::LightOnly;
        if (auto match = query.match(*this, path, pick, mode)) {
            const auto& target = query.targets[*match];
            scan.layer = target.owner;
            scan.plane = target.child;
            scan.tint = target.rgb;
            sampled = true;
        }
    }
    auto it = cache.find(id);
    if (!sampled && !scoped && it != cache.end() && it->second.picture && !paper.empty()) {
        auto& c = it->second;
        auto from = paper_transform.unmap(scan.last), to = paper_transform.unmap(e.position);
        auto dx = (to.x - from.x) * d.base.width() / paper.w, dy = (to.y - from.y) * d.base.height() / paper.h;
        // Resolve real coverage on the active drawing before comparing
        // colors. A colored onion skin must never win over a matching stroke.
        auto index = strokes.spatial(project);
        bool use_vector = index && (owner.family == 0x22100000 || owner.family == 0x24400000);
        if (use_vector) {
            auto local = [&](ui::Point p) {
                return VectorPoint{16. * ((p.x - paper.x) * d.base.width() / paper.w - owner.common.x),
                                   16. * ((p.y - paper.y) * d.base.height() / paper.h - owner.common.y)};
            };
            auto a = local(from), b = local(to);
            // Half a displayed pixel covers the pixel square at the contact.
            double radius = 8. * d.base.width() / paper.w;
            drawing_edit::Sweep sweep{a, b, radius, radius, false};
            double best = std::numeric_limits<double>::infinity();
            std::size_t top = 0;
            for (auto hit : index->query(sweep.bounds())) {
                const auto& entry = index->at(hit.line);
                const auto& child = owner.planes.at(entry.plane);
                if (child.opaque || child.common.flags[0] || !child.common.flags[1] || !child.common.opacity)
                    continue;
                const auto& span = entry.stroke.spans.at(hit.span);
                for (auto [lo, hi] : drawing_edit::covered(span, sweep)) {
                    auto q = [&](double x, double c, double y, double t) {
                        return span.linear ? std::lerp(x, y, t) : std::lerp(std::lerp(x, c, t), std::lerp(c, y, t), t);
                    };
                    for (auto t : {lo, (lo + hi) * .5, hi}) {
                        double x = q(span.start.x, span.control.x, span.end.x, t);
                        double y = q(span.start.y, span.control.y, span.end.y, t);
                        if (!owner.appearance.coverage(int(std::floor(x / 16)), int(std::floor(y / 16))))
                            continue;
                        auto remaining = std::hypot(x - b.x, y - b.y);
                        if (remaining < best || (remaining == best && entry.plane > top)) {
                            best = remaining;
                            top = entry.plane;
                            scan.plane = entry.plane;
                            scan.tint = picker::rgb(child.common.color);
                        }
                    }
                }
            }
        }
        // Traverse every crossed pixel, even for a quick Pencil sweep.
        const auto steps = std::max(1, int(std::ceil(std::min<float>(std::max(std::abs(dx), std::abs(dy)),
                                                                     float(d.base.width() + d.base.height())))));
        for (int i = 0; !use_vector && i <= steps; ++i) {
            const auto t = float(i) / steps;
            auto p = ui::Point{std::lerp(from.x, to.x, t), std::lerp(from.y, to.y, t)};
            if (!paper.contains(p))
                continue;
            int x = int((p.x - paper.x) * d.base.width() / paper.w);
            int y = int((p.y - paper.y) * d.base.height() / paper.h);
            if (!owner.appearance.coverage(x - owner.common.x, y - owner.common.y))
                continue;
            unsigned sample = UINT32_MAX;
            if (c.updated_key == scan.key)
                for (auto part = c.updates.rbegin(); part != c.updates.rend(); ++part) {
                    sample = picker::sample(part->image, x - part->area.x, y - part->area.y);
                    if (sample != UINT32_MAX)
                        break;
                }
            if (sample == UINT32_MAX)
                sample = picker::sample(c.picture, x, y);
            if (sample == UINT32_MAX || sample == 0xffffff)
                continue;
            // An antialiased pixel lies on the line between the paper and
            // the plane color. Compare directions independently of coverage.
            auto vec = [](unsigned rgb) {
                return std::array{255 - int(rgb >> 16), 255 - int((rgb >> 8) & 255), 255 - int(rgb & 255)};
            };
            const auto q = vec(sample);
            double best = 0;
            for (std::size_t n = owner.planes.size(); n-- > 0;) {
                const auto& child = owner.planes[n];
                if (child.opaque || child.common.flags[0] || !child.common.flags[1] || !child.common.opacity ||
                    (child.family != 0x21210001 && child.family != 0x21220001 && child.family != 0x11210001 &&
                     child.family != 0x11220001))
                    continue;
                if (child.raster && !child.raster->pixel(x - owner.common.x, y - owner.common.y).a)
                    continue;
                auto color = picker::rgb(child.common.color);
                const auto v = vec(color);
                int norm = 0, dot = 0;
                for (int j = 0; j < 3; ++j) {
                    norm += v[j] * v[j];
                    dot += v[j] * q[j];
                }
                if (!norm || !dot)
                    continue;
                auto score = double(dot) * dot / norm;
                if (score > best || sample == color) {
                    best = score;
                    scan.plane = n;
                    scan.tint = color;
                    if (sample == color)
                        break;
                }
            }
        }
    }
    scan.last = e.position;
    scene().invalidate(Canvas);
    if (e.type == Up) {
        const auto selected = scan.plane;
        const auto layer = scan.layer.value_or(d.current_layer);
        finish();
        if (selected) {
            if (layer != std::size_t(d.current_layer) || owner.current_plane != int(*selected)) {
                project.select_plane(layer, *selected);
                resolve_tool();
            }
            message(tr("pager.picked") + " " + std::to_string(d.layers.at(layer).planes.size() - *selected));
            refresh();
        } else
            message(tr("pager.no_match"));
    }
    return true;
}
bool App::begin_hover(const ui::Event& e) {
    if (hover_picker || !project.editable() || !cursor || point_path || xview.open || motion ||
        !scene().contains(Canvas) || !scene().bounds(Canvas).contains(*cursor) ||
        !picker::SampleSpace(*this).map(*cursor))
        return false;
    auto& data = project.active().document->data;
    auto* p = data.active_plane();
    if (!p)
        return false;
    auto& layer = data.layers.at(data.current_layer);
    auto state = std::make_shared<HoverPicker>();
    auto& h = *state;
    h.options = plane_pick::popup(preferences_.hover);
    h.fill = layer.family == 0x10040000;
    int selected = -1;
    if (h.fill) {
        std::vector<unsigned> swatches;
        auto add = [&](unsigned rgb) {
            if (std::ranges::find(swatches, rgb) == swatches.end())
                swatches.push_back(rgb);
        };
        for (auto c : preferences_.liquid.favorites)
            add(c);
        add(ink_colors[ink_index]);
        for (auto c : recent_colors)
            add(c);
        for (auto c : drawing_colors)
            add(c);
        for (auto c : {0xffff00u, 0x00ffffu, 0xffffffu})
            add(c);
        for (int i = 0; i < PLANE_COUNT; ++i) {
            h.colors[i] = swatches.at(i);
            h.query.targets.push_back({0, 0, h.colors[i], true});
            if (h.colors[i] == ink_colors[ink_index])
                selected = i;
            h.active |= 1u << i;
        }
    } else {
        h.query.collect(*this, h.options, true);
        const auto& list = h.query.targets;
        if (!list.empty()) {
            const auto active = std::ranges::find_if(list, [&](const auto& t) {
                return t.owner == std::size_t(data.current_layer) && t.child == std::size_t(layer.current_plane);
            });
            if (active != list.end())
                selected = h.page(std::size_t(active - list.begin()));
            else
                h.page(0);
        }
    }
    if (!h.active) {
        message(tr("hover.context"));
        return true;
    }
    h.surface = scene().surface_of(Canvas);
    h.opened = Clock::now();
    h.next = h.opened + picker::hold;
    h.binding = e.key;
    h.mods = keys.modifiers(e.modifiers);
    h.at = *cursor;
    h.key = project.key(project.active_id());
    h.owner = layer.common.runtime_identity;
    h.plane = p->common.runtime_identity;
    picker::open_selection(&h.selection, selected);
    hover_picker = std::move(state);
    return true;
}
void App::end_hover(bool accept) {
    if (!hover_picker)
        return;
    auto h = std::exchange(hover_picker, {});
    if (scene().contains(Canvas))
        scene().invalidate(Canvas);
    if (!accept || !h->shown || !project.current(h->key) || project.active_id() != h->key.id || project.blank())
        return;
    const auto& d = project.active().document->data;
    if (!d.active_plane() || d.active_plane()->common.runtime_identity != h->plane ||
        d.layers.at(d.current_layer).common.runtime_identity != h->owner)
        return;
    const int slot = h->press && Clock::now() - h->clicked <= picker::grace ? h->clicked_row : h->result();
    if (slot < 0 || slot >= PLANE_COUNT || !(h->active & (1u << slot)))
        return;
    if (h->fill)
        set_color(h->colors[slot]);
    else {
        const auto& target = h->query.targets.at(h->first + slot);
        if (target.owner == std::size_t(d.current_layer) && int(target.child) == d.layers.at(d.current_layer).current_plane)
            return;
        project.select_plane(target.owner, target.child);
        resolve_tool();
        refresh();
    }
}
void App::hover_tick(Clock::time_point now) {
    if (!hover_picker)
        return;
    auto& h = *hover_picker;
    if (!project.current(h.key) || project.active_id() != h.key.id || project.blank() || dialog || motion ||
        xview.open || !scene().contains(Canvas) || scene().surface_of(Canvas) != h.surface || scene().modal() ||
        scene().popup()) {
        end_hover(false);
        return;
    }
    if (now < h.next || h.press)
        return;
    h.next = now + picker::tick;
    const auto bounds = scene().bounds(Canvas);
    if (!h.shown) {
        if (!bounds.contains(h.at) || !picker::SampleSpace(*this).map(h.at) || bounds.h <= 8) {
            end_hover(false);
            return;
        }
        h.shown = true;
        h.row = std::min(27.f, (bounds.h - 8) / PLANE_COUNT);
        const auto height = h.row * PLANE_COUNT + 8, width = std::min(44.f, bounds.w);
        float x = h.at.x + 30;
        if (x + width > bounds.x + bounds.w)
            x = h.at.x - 30 - width;
        h.panel = {std::max(x, bounds.x),
                   std::clamp(h.at.y - height * .5f - 26, bounds.y, std::max(bounds.y, bounds.y + bounds.h - height)),
                   width, height};
        scene().invalidate(Canvas);
    }
    if (h.confirmed >= 0 || !picker::allows_hover(&h.selection, int(h.at.x), int(h.at.y)))
        return;
    const auto previous = h.selection.candidate;
    const auto page = h.first;
    if (auto n = h.swatch(); n >= 0) {
        h.path = {};
        picker::clear_line(&h.selection);
        h.selection.candidate = n;
    } else {
        auto ms = picker::clock_ms(now);
        int dx = 0, dy = 0;
        bool strong = false;
        picker::sweep_direction(&h.path, int(h.at.x), int(h.at.y), ms, &dx, &dy);
        auto seen = h.probe(*this, dx, dy, strong);
        if (h.fill)
            picker::observe_trace(&h.selection, seen);
        else
            picker::follow_trace(&h.selection, &h.path, seen, strong, int(h.at.x), int(h.at.y), ms);
    }
    if (previous != h.selection.candidate || page != h.first)
        scene().invalidate(Canvas);
}
bool App::hover_input(const ui::Event& e) {
    if (!hover_picker)
        return false;
    using enum ui::Input;
    auto& h = *hover_picker;
    if (e.type == Cancel || e.type == Blur) {
        end_hover(false);
        return false;
    }
    if (e.type == KeyUp && (e.key == h.binding || (keys.modifiers(e.modifiers) & h.mods) != h.mods)) {
        hover_tick(Clock::now());
        end_hover(true);
        return true;
    }
    if (e.type == KeyDown || e.type == KeyUp) {
        if (e.type == KeyDown) {
            if (e.key == ui::Key::Escape) {
                end_hover(false);
                return true;
            }
            if (h.shown && (e.key == ui::Key::Up || e.key == ui::Key::Down)) {
                h.confirmed = -1;
                h.path = {};
                do {
                    picker::step_selection(&h.selection, e.key == ui::Key::Up ? -1 : 1, int(h.at.x), int(h.at.y));
                } while (!(h.active & (1u << h.selection.candidate)));
            } else if (h.shown && e.key == ui::Key::Return)
                h.confirmed = h.selection.candidate;
            if (scene().contains(Canvas))
                scene().invalidate(Canvas);
        }
        return true;
    }
    if (e.surface != h.surface)
        return false;
    if (e.type != Down && e.type != Up && e.type != Move && e.type != PenAxis && e.type != Wheel)
        return false;
    h.at = e.position;
    cursor = h.at;
    if (e.type == Down) {
        if (!h.shown) {
            end_hover(false);
            return false;
        }
        h.press = true;
        h.clicked = Clock::now();
        h.clicked_row = h.swatch();
        if (h.clicked_row >= 0)
            h.selection.candidate = h.clicked_row;
    } else if (e.type == Up && h.press) {
        h.press = false;
        if (h.clicked_row >= 0 && (h.clicked_row == h.swatch() || Clock::now() - h.clicked <= picker::grace)) {
            h.confirmed = h.clicked_row;
            picker::open_selection(&h.selection, h.confirmed);
        }
    } else if (h.shown && !h.press)
        h.next = {};
    hover_tick(Clock::now());
    if (scene().contains(Canvas))
        scene().invalidate(Canvas);
    return true;
}
void App::paint_hover(ui::Painter& p) {
    if (!hover_picker || !hover_picker->shown)
        return;
    auto& h = *hover_picker;
    auto theme = ui::palette(scene().theme());
    p.box(h.panel, theme.panel, 10, theme.edge, 1);
    for (int n = 0; n < PLANE_COUNT; ++n) {
        auto r = ui::Rect{h.panel.x + 4, h.panel.y + 4 + n * h.row, h.panel.w - 8, h.row};
        if (h.active & (1u << n))
            p.box(r.inset(2), ui::Color::rgb(h.colors[n]), 4, theme.edge, 1, 1);
        else
            p.box(r.inset(3), theme.background, 3, theme.edge, 1);
        if (n == h.selection.candidate) {
            p.box(r, ui::Color::rgb(0, 0), 6, theme.accent, 2);
            p.box(r.inset(2), ui::Color::rgb(0, 0), 4, ui::Color::rgb(0xffffff), 1);
        }
    }
}
}  // namespace retas::studio
