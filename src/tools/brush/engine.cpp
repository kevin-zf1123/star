#include "../../canvas/layer_composite.hpp"
#include "../../canvas/selection_mix.hpp"
#include "retas/brush/engine.hpp"
#include "retas/brush/csp_path.hpp"
#include "effects.hpp"
#include "path_order.hpp"
#include "plot.hpp"
#include "scatter.hpp"
#include "taper.hpp"
#include "input_filter.hpp"
#include "response.hpp"
#include "revision.hpp"
#include "ribbon.hpp"
#include <algorithm>
#include <utility>
#include <bit>
#include <cmath>
#include <deque>
#include <limits>
#include <numbers>
#include <numeric>
#include <stdexcept>
namespace retas::brush {
namespace {
constexpr int Q = 32768;
constexpr double rad = std::numbers::pi / 180;
double unit(double v) {
    return std::clamp(v, 0., 1.);
}
double distance(const Sample& a, const Sample& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}
void check(bool condition) {
    if (!condition)
        throw std::invalid_argument("Invalid brush parameter or material");
}
Sample lerp(Sample a, Sample b, double t) {
    return {std::lerp(a.x, b.x, t),
            std::lerp(a.y, b.y, t),
            std::lerp(a.pressure, b.pressure, t),
            std::lerp(a.tilt_x, b.tilt_x, t),
            std::lerp(a.tilt_y, b.tilt_y, t),
            a.rotation + t * std::remainder(b.rotation - a.rotation, 360.),
            b.time_ns,
            std::lerp(a.width, b.width, t),
            0,
            a.velocity < 0 || b.velocity < 0 ? -1. : std::lerp(a.velocity, b.velocity, t),
            std::lerp(a.opacity, b.opacity, t)};
}
Pixel tint(Pixel a, Pixel b, double t) {
    auto one = [&](double x, double y) { return std::uint16_t(std::round(std::lerp(x, y, unit(t)))); };
    return {one(a.r, b.r), one(a.g, b.g), one(a.b, b.b), one(a.a, b.a)};
}
void extend(Rect& box, int x, int y, int end_x, int end_y) {
    if (x >= end_x || y >= end_y)
        return;
    if (box.width > 0) {
        x = std::min(x, box.x);
        y = std::min(y, box.y);
        end_x = std::max(end_x, box.x + box.width);
        end_y = std::max(end_y, box.y + box.height);
    }
    box = {x, y, end_x - x, end_y - y};
}
}  // namespace
double Graph::value(double x) const {
    if (points.size() < 2)
        return 0;
    if (points.size() == 2)
        return curve_detail::linear(points[0], points[1], x);
    auto a = points.front();
    for (std::size_t i = 1; i + 1 < points.size(); ++i) {
        auto c = points[i];
        auto b = i + 2 == points.size() ? points.back() : curve_detail::middle(c, points[i + 1]);
        if (x > b.x && i + 2 < points.size()) {
            a = b;
            continue;
        }
        return curve_detail::Section(a, c, b).value(x);
    }
    return a.y;
}
double Dynamics::apply(double v, double p, double altitude, double velocity, std::uint32_t& seed,
                       bool draw_random) const {
    if ((flags & 16) && !pressure.points.empty())
        v *= minimum + (1 - minimum) * pressure.value(p);
    if ((flags & 32) && !tilt.points.empty())
        v *= tilt_min + double(float(tilt_max) - float(tilt_min)) * tilt.value(altitude);
    if ((flags & 64) && !speed.points.empty())
        v *= speed_min + (1 - speed_min) * speed.value(velocity);
    if (draw_random && (flags & 128))
        v *= random_min + (1 - random_min) * csp504::random_fraction(seed);
    return v;
}
double Mask::sample(double x, double y, bool tile) const {
    if (!std::isfinite(x) || !std::isfinite(y))
        return 0;
    if (tile) {
        x = std::fmod(x, width);
        y = std::fmod(y, height);
        if (x < 0)
            x += width;
        if (y < 0)
            y += height;
    } else if (x <= -1 || x >= width || y <= -1 || y >= height)
        return 0;
    int ix = int(std::floor(x)), iy = int(std::floor(y));
    auto tap = [&](int u, int v) {
        if (tile) {
            u %= width;
            v %= height;
        }
        if (u < 0 || v < 0 || u >= width || v >= height)
            return 0.;
        return pixels[std::size_t(v) * width + u] / 255.;
    };
    return std::lerp(std::lerp(tap(ix, iy), tap(ix + 1, iy), x - ix),
                     std::lerp(tap(ix, iy + 1), tap(ix + 1, iy + 1), x - ix), y - iy);
}
double Style::pixels(double dpi, double zoom) const {
    check(zoom > 0 && std::isfinite(zoom));
    return pixels_in(size, unit, dpi) / (fixed_size ? zoom : 1);
}
unsigned Mask::color_channels() const {
    if (tones.empty())
        return 0;
    if (tones.size() == pixels.size())
        return 1;
    if (tones.size() % 3 == 0 && tones.size() / 3 == pixels.size())
        return 3;
    throw std::invalid_argument("Invalid brush tip colour dimensions");
}
bool Style::colored_tips() const {
    return std::ranges::any_of(tips, [](const auto& tip) { return tip && !tip->tones.empty(); });
}
Sampler effective_sampler(const Stroke& stroke) {
    if (stroke.sampler != Sampler::Material || !stroke.style)
        return stroke.sampler;
    const auto& style = *stroke.style;
    if (style.colored_tips() || (style.dual && style.dual->colored_tips()) || style.mix || style.timed() ||
        style.ribbon || style.edge || style.dual_enabled || style.spray || style.vary_color || style.vary_stroke ||
        Taper::enabled(style) ||
        (!style.tips.empty() && (style.pattern_order || style.mirror_x > 1 || style.mirror_y > 1)))
        return Sampler::Material;
    return Sampler::FixedPoint;
}
bool Stroke::tracks_input() const {
    if (!style || input_zoom <= 0)
        return false;
    const auto& s = *style;
    const auto uses_velocity = [](const Style& brush) {
        return std::ranges::any_of(brush.dynamics, [](auto& d) { return (d.flags & 64) && !d.speed.points.empty(); });
    };
    return s.flick > 0 || (s.adaptive_window && s.stabilize_by_speed) ||
           (device == ContactSource::Tablet && s.stabilization > 1) || (s.correct && s.correct_speed) ||
           uses_velocity(s) || (s.dual_enabled && s.dual && uses_velocity(*s.dual));
}
void Style::validate() const {
    check(std::isfinite(size) && size > 0 && unit >= 0 && unit <= 8 && supported_composite(unsigned(blend)));
    check(erase_scope <= studio::EraseScope::All);
    check(erase_mode >= 0 && erase_mode <= 2 && magnet_power >= 0 && magnet_power <= 1);
    check(reference_tolerance >= 0 && reference_tolerance <= 1 && std::isfinite(reference_growth));
    check(reference_unit >= 0 && reference_unit <= 8 && reference_method >= 0 && reference_method <= 2);
    check(spacing >= 0 && spacing <= 3 && aa >= 0 && aa <= 3 && stabilization >= 0 && stabilization <= 1000);
    check(correction >= 0 && flick >= 0 && quality >= 0 && quality <= 3);
    check(std::isfinite(interval) && interval > 0 && thickness > 0 && std::isfinite(thickness));
    check(std::isfinite(angle) && std::isfinite(rotation_random));
    for (double v : {opacity, flow, hardness, ink, ink_density, extension})
        check(v >= 0 && v <= 1);
    for (double v : {texture_scale, texture_angle, texture_strength, texture_brightness, texture_contrast, blur,
                     start_length, end_length, start_ratio, end_ratio})
        check(std::isfinite(v));
    for (auto [key, value] : taper)
        check(std::isfinite(value));
    for (int u : {start_unit, end_unit, blur_unit, particle_unit, link_unit, edge_unit, edge_blur_unit})
        check(u >= 0 && u <= 8);
    for (auto v : {hue, saturation, value, secondary, stroke_hue, stroke_saturation, stroke_value, stroke_secondary,
                   particle_rotation, particle_random, particles, bias, particle_size})
        check(std::isfinite(v));
    if (spray)
        check(particle_size > 0 && particles >= 0 && particles <= INT_MAX && bias >= -1 && bias <= 1);
    for (auto v : points)
        check(std::isfinite(v.x) && std::isfinite(v.y));
    check(dual_mode >= 0 && dual_mode <= 12 && (!dual_enabled || dual));
    check(edge_mode >= 0 && edge_mode <= 1);
    check(link_size >= 0 && std::isfinite(link_size));
    check(edge_radius >= 0 && std::isfinite(edge_radius) && edge_blur >= 0 && std::isfinite(edge_blur));
    check(edge_darkness >= -1 && edge_darkness <= 1);
    for (auto v : {edge_strength, edge_opacity, vividness})
        check(v >= 0 && v <= 1);
    if (dual) {
        check(!dual->dual);
        dual->validate();
    }
    check(mirror_x <= 3 && mirror_y <= 3 && pattern_order <= 5);
    check(color_target >= 0 && color_target <= 2 && color_mix >= 0 && color_mix <= 1);
    check(water_mode >= 0 && water_mode <= 2 && taper_type >= 0 && taper_type <= 2);
    check(luminance >= 0 && luminance <= 4);
    check(texture_mode >= 0 && texture_mode <= 9 && (!paper || texture_scale > 0));
    for (auto& d : dynamics) {
        for (double v : {d.minimum, d.tilt_min, d.tilt_max, d.speed_min, d.random_min})
            check(std::isfinite(v));
        for (auto* g : {&d.pressure, &d.tilt, &d.speed})
            for (auto pt : g->points)
                check(std::isfinite(pt.x) && std::isfinite(pt.y));
    }
    auto valid = [](const Image& img) {
        check(img && img->width > 0 && img->height > 0 && img->pixels.size() == std::size_t(img->width) * img->height);
    };
    check(tips.empty() || parked_tips.empty());
    for (auto& item : tip_list()) {
        valid(item);
        (void)item->color_channels();
    }
    if (paper)
        valid(paper);
}
Library builtins() {
    Style smooth;
    auto& size = smooth.control(Channel::Size);
    size.flags = 16;
    size.pressure.points = {{0, 0}, {1, 1}};
    Style pencil = smooth;
    pencil.size = 16;
    pencil.hardness = .74;
    pencil.flow = .45;
    pencil.control(Channel::Flow) = size;
    Style wet = smooth;
    wet.mix = true;
    wet.size = 48;
    wet.flow = .55;
    wet.hardness = .38;
    wet.ink = .32;
    wet.ink_density = .66;
    wet.extension = .8;
    return {{"ink-pen", "@brush.round", std::make_shared<Style>(smooth)},
            {"ink-pencil", "@brush.soft", std::make_shared<Style>(pencil)},
            {"ink-mix", "@brush.wet", std::make_shared<Style>(wet)}};
}
namespace {
struct Cursor {
    Raster output;
    std::map<TileCoord, std::shared_ptr<std::vector<std::uint16_t>>> masks;
    std::optional<std::uint32_t> leading_pulses;
    std::optional<Sample> last;
    Pixel accent;
    std::optional<Pixel> reservoir;
    plot::WetState wet;
    std::uint32_t rng{};
    plot::RibbonCursor strip_state;
    std::size_t tip_index{};
    Rect area{};
    double until{}, speed{}, travelled{};
};
}  // namespace
// A contact owns these checkpoints. Their masks are immutable until the
// next deposit detaches a tile. The current brush state, spacing remainder,
// and RNG resume at an unchanged native span in the same original stroke.
struct DryPrefix {
    Cursor state;
    const Stroke* original{};
    std::size_t count{};
};
struct Engine::State : Cursor {
    Raster base;
    std::optional<Raster> protected_ink;
    bool weighted_stencil{};
    std::optional<Raster> selected_ink;
    Stroke source;
    const Style& style;
    Response response;
    std::optional<Taper> taper;
    std::vector<double> cumulative;
    std::size_t painted{};
    double envelope{1};
    std::optional<plot::Effects> effects;
    std::unique_ptr<State> second;
    plot::Effects* changes{};
    std::optional<plot::Colors> colors;
    plot::Sequence sequence;
    std::optional<plot::Program> rasterizer;
    std::optional<input::Filter> filter;
    std::size_t flick{};
    double peak{}, trailing_length{};
    struct WidthSource {
        double size;
        std::uint32_t seed;
    };
    std::deque<WidthSource> original_width;
    std::vector<Sample> saved_tip;
    std::deque<Sample> queue;
    double window{}, paper_mean{}, cosine{}, sine{};
    bool ended{}, vector{};
    std::vector<Sample> controls;
    std::size_t settled{};
    std::uint32_t width_rng{}, path_width{};
    VectorStroke path;
    std::optional<Cursor> tip;
    // Cursor snapshots can be rolled back. Publication damage must survive
    // that rollback so each new head also repaints the superseded pixels.
    Rect pending_damage{}, provisional{}, displaced{}, display_damage{}, stencil_damage{};
    bool previewing{};
    void mark(int x, int y, int right, int bottom) {
        extend(area, x, y, right, bottom);
        extend(pending_damage, x, y, right, bottom);
        if (previewing)
            extend(provisional, x, y, right, bottom);
    }
    // Publication and selection sampling can consume damage in either
    // order. Keep independent bounds so taking one cannot drop the other.
    void collect_damage() {
        auto r = effects ? effects->take_damage() : pending_damage;
        pending_damage = {};
        extend(r, displaced.x, displaced.y, displaced.x + displaced.width, displaced.y + displaced.height);
        displaced = {};
        extend(display_damage, r.x, r.y, r.x + r.width, r.y + r.height);
        if (weighted_stencil)
            extend(stencil_damage, r.x, r.y, r.x + r.width, r.y + r.height);
    }
    void discard_tip() {
        tip.reset();
        if (second)
            second->tip.reset();
        if (effects)
            effects->clear_tip();
        if (provisional.width) {
            auto r = provisional;
            extend(pending_damage, r.x, r.y, r.x + r.width, r.y + r.height);
            provisional = {};
        }
    }
    State(const Raster& from, const Stroke& record, bool is_vector)
        : base(from), source(record), style(*source.style), vector(is_vector), width_rng(record.seed) {
        output = from;
        check(source.input_zoom >= 0 && std::isfinite(source.input_zoom));
        if (source.revises())
            check(std::isfinite(1. / source.input_zoom) && std::isfinite(revision::strength(style, source.input_zoom)));
        accent = source.secondary;
        rng = source.seed;
        if (vector) {
            path_width = path.geometry.half_width_bits = std::bit_cast<unsigned>(scale(record.diameter * 8));
            check(std::bit_cast<float>(path_width) > 0);
        }
        style.validate();
        response.prepare(style, source.pressure_response.get());
        check(from.can_edit() && source.diameter > 0 && std::isfinite(source.diameter));
        if (source.stencil)
            check(source.stencil->width == source.clip.width && source.stencil->height == source.clip.height &&
                  source.clip.width > 0 && source.clip.height > 0 &&
                  source.stencil->pixels.size() == std::size_t(source.clip.width) * source.clip.height);
        weighted_stencil =
            source.stencil && std::ranges::any_of(source.stencil->pixels, [](auto v) { return v != 0 && v != 255; });
        if (source.tracks_input() && !source.path) {
            filter.emplace(style, source.device, source.input_zoom);
            flick = input::flick_points(source);
        }
        window = style.stabilization < 3 ? style.stabilization : 2;
        source.sampler = effective_sampler(source);
        if (source.sampler == Sampler::Material)
            sequence.start(style, rng);
        if (source.sampler == Sampler::Material && (style.vary_color || style.vary_stroke))
            colors.emplace(source, rng);
        if (source.sampler == Sampler::Material && Taper::enabled(style)) {
            taper.emplace(style, base.resolution);
            cumulative.push_back(0);
        }
        if (source.sampler != Sampler::Legacy)
            rasterizer.emplace(source);
        else if (style.paper) {
            const auto& data = style.paper->pixels;
            auto avg = std::accumulate(data.begin(), data.end(), std::uint64_t{}) / data.size();
            paper_mean = (style.texture_reverse ? avg : 255 - avg) / 255.;
            cosine = std::cos(style.texture_angle * rad) / style.texture_scale;
            sine = std::sin(style.texture_angle * rad) / style.texture_scale;
        }
        if (source.sampler == Sampler::Material && (style.dual_enabled || style.edge)) {
            effects.emplace(source, base);
            changes = &*effects;
            wet.capture = true;
        }
        if (source.sampler == Sampler::Material && style.dual_enabled) {
            Stroke other;
            other.style = style.dual;
            other.input_zoom = source.input_zoom;
            if (style.quality && !other.style->quality) {
                auto secondary = std::make_shared<Style>(*other.style);
                secondary->quality = style.quality;
                other.style = std::move(secondary);
            }
            other.color = source.color;
            other.fixed_ink = source.fixed_ink;
            other.secondary = source.secondary;
            other.seed = source.seed;
            other.references = source.references;
            other.stencil = source.stencil;
            other.clip = source.clip;
            other.diameter = other.style->pixels(base.resolution);
            if (style.dual_link)
                other.diameter *= linked_scale();
            second = std::make_unique<State>(base, other, false);
            second->changes = changes;
            second->wet.capture = true;
            second->path_width = std::bit_cast<unsigned>(scale(other.diameter * 8));
            if (second->taper && !taper) {
                taper.emplace(style, base.resolution);
                cumulative.push_back(0);
            }
        }
    }
    double linked_scale() const {
        return source.diameter / (style.link_size > 0 ? pixels_in(style.link_size, style.link_unit, base.resolution)
                                                      : style.pixels(base.resolution));
    }
    plot::MaterialSurface surface() const {
        auto& active = tip ? *tip : static_cast<const Cursor&>(*this);
        return {active.masks, active.wet, colors ? colors->primary() : source.color};
    }
    const Raster& result() {
        preview();
        if (!effects)
            return tip ? tip->output : output;
        if (!second)
            return effects->resolve(base, surface(), nullptr, ended);
        auto lower = second->surface();
        lower.opacity = plot::fixed(second->style.opacity);
        return effects->resolve(base, surface(), &lower, ended);
    }
    double paper(double a, double density, int x, int y) const {
        if (!style.paper || density <= 0)
            return a;
        double u = (x + .5) * cosine + (y + .5) * sine - .5, v = (y + .5) * cosine - (x + .5) * sine - .5;
        double t = style.paper->sample(u, v, true);
        if (!style.texture_reverse)
            t = 1 - t;
        t = unit((t - .5) * (1 + style.texture_contrast) + .5 + style.texture_brightness);
        const double d = style.texture_stress ? density * 10 : density;
        const double f = style.texture_stress ? unit(paper_mean + (t - paper_mean) * d) : d * t;
        switch (style.texture_mode) {
        case 0:
            return unit(a * (1 + (style.texture_stress ? paper_mean : .5) - f));
        case 1:
            return unit(a * (1 - f));
        case 2:
            return unit(a - f);
        case 3:
            return unit(std::min(a, 1 - f));
        case 4:
            return unit(style.texture_stress ? .5 + (a - .5) * d - f : (1 + d) * a - f);
        case 5:
            return unit(a < .5 ? 2 * (1 - f) * a : 2 * ((1 - f) + a - (1 - f) * a) - 1);
        case 6:
            return f < a ? 1 : f <= 0 ? 0 : unit(a / f);
        case 7:
            return a < f ? 0 : (a >= 1 || f >= 1) ? 1 : unit(1 - (1 - a) / (1 - f));
        case 8:
            return unit(2 * a - f);
        case 9:
            return unit(d * a - (1 - t));
        }
        return a;
    }
    Sample smooth(Sample q) {
        if (style.stabilization <= 1)
            return q;
        if (queue.size() >= 1000)
            queue.pop_back();
        while (!queue.empty() && q.time_ns > queue.back().time_ns && q.time_ns - queue.back().time_ns > 1000000000)
            queue.pop_back();
        if (style.stabilize_by_speed && style.stabilization >= 3 && !queue.empty()) {
            const double ref = 100 + 2. * style.stabilization;
            double step = (ref - distance(q, queue.front())) / ref;
            window = std::clamp(window + step * (step > 0 ? .5 : 1), 2., double(style.stabilization));
        } else if (window < style.stabilization)
            window = std::min(double(style.stabilization),
                              window + std::min(.5, (style.stabilization - window + 1) / style.stabilization));
        queue.push_front(q);
        double x = 0, y = 0, pressure = 0;
        for (unsigned i = 0; i < window; ++i) {
            auto& raw = queue[std::min<std::size_t>(i, queue.size() - 1)];
            double k = std::min(1., window - i);
            x += raw.x * k;
            y += raw.y * k;
            pressure += raw.pressure * k;
        }
        q.x = x / window;
        q.y = y / window;
        q.pressure = pressure / window;
        return q;
    }
    double evaluate(Channel c, double v, const Sample& q) {
        const auto result = response.apply(c, v, q, speed, rng);
        return taper ? result * taper->effect(c, envelope) : result;
    }
    double direction_angle(const Sample& q, double direction) {
        double angle = style.angle;
        if (style.rotation_source & 16)
            angle += 270 - std::round(std::atan2(-q.tilt_y, q.tilt_x) / rad);
        else if (style.rotation_source & 32)
            angle -= q.rotation;
        else if (style.rotation_source & 64)
            angle += direction / rad;
        if (style.rotation_source & 128)
            angle += 360 * style.rotation_random * (csp504::random_fraction(rng) - .5);
        return angle;
    }
    bool strip() const { return style.ribbon && !style.tips.empty() && source.sampler == Sampler::Material; }
    bool any_strip() const { return strip() || (second && second->strip()); }
    plot::WetStamp wet_stamp(const Sample& q, double radius) {
        plot::WetStamp deposit{};
        if (!style.mix)
            return deposit;
        deposit.paint = unit(evaluate(Channel::Ink, style.ink, q));
        deposit.density = unit(evaluate(Channel::InkDensity, style.ink_density, q));
        if (style.water_mode == 1) {
            deposit.radius = style.blur_fixed
                                 ? evaluate(Channel::Blur, pixels_in(style.blur, style.blur_unit, base.resolution), q)
                                 : radius * .3;
            check(std::isfinite(deposit.radius));
        }
        return deposit;
    }
    // A strip consumes one texture over an interval of the path. Publish
    // the previous interval before changing the material, so a seam never
    // uses the next mask to finish the trailing fragment of the old mask.
    double advance_strip(const Sample& q, double radius, double angle, Pixel color, bool final) {
        constexpr double exhausted = std::numeric_limits<double>::max();
        if (strip_state.started && !strip_state.tip)
            return exhausted;
        auto& state = strip_state;
        radius = std::max(.1, radius);
        double thickness = evaluate(Channel::Thickness, style.thickness, q);
        if (radius * thickness < 1.)
            thickness = radius >= 1 ? 1 / radius : std::max(thickness, 1.);
        auto opacity = unit(evaluate(Channel::Opacity, 1., q)) * q.opacity;
        auto flow = unit(evaluate(Channel::Flow, style.flow, q));
        if (radius < 1) {
            if (style.minimum_pixel)
                radius = std::max(.51, radius);
            if (style.aa) {
                flow *= radius;
                radius = 1;
            }
        }
        const double across = radius * (style.vertical ? 1. : thickness);
        const double along = radius * (style.vertical ? thickness : 1.);
        check(std::isfinite(across) && std::isfinite(along) && std::isfinite(angle) && along > 0 && across > 0);
        auto density = style.paper ? unit(evaluate(Channel::Texture, style.texture_strength, q)) : 0.;
        const plot::RibbonNode node{{q.x, q.y}, across, angle};
        if (state.started) {
            if (!state.has_tangent)
                state.head.direction = angle;
            state.has_tangent = true;
            const double part = final ? unit(1 - until / state.step) : 1;
            const auto end = std::lerp(state.start, state.finish, part);
            if (end > state.start) {
                plot::RibbonSpan span{state.head, node, state.start, end, state.turn};
                auto box = rasterizer->paint({q.x, q.y, radius, thickness, angle, style.aa, flow, opacity, density,
                                              color, *state.tip, wet_stamp(q, radius), &span, accent},
                                             base, output, masks, wet);
                if (changes)
                    changes->mark(box);
                mark(box.x, box.y, box.x + box.width, box.y + box.height);
            }
        }
        if (final)
            return exhausted;
        state.head = node;
        if (!state.started || state.finish >= 1.) {
            state.started = true;
            state.tip = sequence.next(style, tip_index, rng);
            if (!state.tip)
                return exhausted;
            const auto degrees = std::fmod(style.angle + (state.tip->vertical ? 180. : 0.), 360.);
            state.turn = unsigned(std::floor((degrees + 405.) / 90.)) % 4;
            state.start = 0;
        } else
            state.start = state.finish;
        const auto& pattern = *style.tips.at(state.tip->index);
        const auto w = state.turn % 2 ? pattern.height : pattern.width;
        const auto h = state.turn % 2 ? pattern.width : pattern.height;
        const auto full = 2 * along * h / w;
        check(std::isfinite(full) && full > 0);
        // The source advances by at most four drawing pixels. Stop early
        // at material boundaries instead of stretching the last row.
        const auto remaining = full * (1 - state.start);
        state.step = std::min(4., remaining);
        state.finish = remaining <= 4. ? 1. : std::min(1., state.start + 4. / full);
        return state.step;
    }
    void close_strip() {
        if (second)
            second->close_strip();
        if (!strip() || !strip_state.tip || !last)
            return;
        const auto& a = strip_state.head.position;
        auto q = *last;
        if (a.x == q.x && a.y == q.y)
            return;
        if (taper)
            envelope = taper->value(travelled);
        const auto color =
            colors ? colors->dab(q, speed, taper ? &*taper : nullptr, envelope, rng, &accent) : source.color;
        const auto radius =
            (vector ? source.diameter * .5 : evaluate(Channel::Size, source.diameter * .5, q)) * q.width;
        advance_strip(q, radius, std::atan2(q.y - a.y, q.x - a.x), color, true);
    }
    double stamp(const Sample& q, double direction, double position = 0) {
        if (q.velocity >= 0)
            speed = q.velocity;
        if (taper)
            envelope = taper->value(travelled + position);
        auto pigment = [&] {
            return colors ? colors->dab(q, speed, taper ? &*taper : nullptr, envelope, rng, &accent) : source.color;
        };
        const bool spray = source.sampler == Sampler::Material && style.spray && !strip();
        auto main = spray ? source.color : pigment();
        double radius = (vector ? source.diameter * .5 : evaluate(Channel::Size, source.diameter * .5, q)) * q.width;
        check(std::isfinite(radius));
        radius = std::max(0., radius);
        if (strip())
            return advance_strip(q, radius, direction, main, false);
        if (!spray)
            return deposit(q, radius, direction, main, false);
        auto scale = style.particle_sync ? linked_scale() : 1.;
        const auto size = pixels_in(style.particle_size, style.particle_unit, base.resolution) * .5 * scale;
        const auto degrees = direction_angle(q, direction);
        auto count = style.points.size();
        if (!style.fixed_particles) {
            auto n = evaluate(Channel::ParticleCount, style.particles, q);
            check(std::isfinite(n) && n <= INT_MAX);
            count = std::size_t(std::max(1., n + .50000001));
        }
        double stride = 1;
        for (std::size_t i = 0; i < count; ++i) {
            auto ink = pigment();
            auto offset = plot::particle_offset(style, i, degrees, radius, rng);
            auto point = q;
            point.x += offset.x;
            point.y += offset.y;
            check(std::isfinite(point.x) && std::isfinite(point.y));
            auto angle = style.particle_rotation;
            if (style.particle_direction & 256)
                angle += degrees;
            else if (style.particle_direction & 64)
                angle += direction / rad;
            else if (style.particle_direction & 512)
                angle += offset.x == 0 && offset.y == 0 ? 90. : std::atan2(offset.y, offset.x) / rad;
            if (style.particle_direction & 128)
                angle += 360 * style.particle_random * csp504::random_fraction(rng);
            auto r = evaluate(Channel::Particle, size, q);
            check(std::isfinite(r));
            auto step = deposit(point, std::max(0., r), angle, ink, true);
            if (step == std::numeric_limits<double>::max())
                return step;
            if (i == 0)
                stride = step;
        }
        return stride;
    }
    double deposit(const Sample& q, double radius, double direction, Pixel ink, bool particle) {
        auto h = style.tips.empty() ? style.hardness : 1.;
        const bool soft = h < .99999999;
        int aa = soft && radius > 3 && radius * (1 - h) > 25 ? 0 : style.aa;
        plot::TipChoice material{};
        const Mask* tip = nullptr;
        if (!style.tips.empty()) {
            if (source.sampler == Sampler::Material) {
                auto selected = sequence.next(style, tip_index, rng);
                if (!selected)
                    return std::numeric_limits<double>::max();
                material = *selected;
            } else {
                auto index = tip_index++ % style.tips.size();
                if (style.pattern_order == 2)
                    index = std::size_t(csp504::random_fraction(rng) * style.tips.size());
                material = {index, style.mirror_x != 0, style.mirror_y != 0};
            }
            tip = style.tips.at(material.index).get();
        }
        double angle = particle ? direction : direction_angle(q, direction);
        auto thick = evaluate(Channel::Thickness, style.thickness, q);
        if (radius * thick < 1)
            thick = radius >= 1 ? 1 / radius : std::max(thick, 1.);
        double ratio = style.spacing ? (3.5 - 2.5 * std::max(h, .2)) *
                                           (style.spacing == 1   ? .12
                                            : style.spacing == 2 ? .08
                                                                 : .04) *
                                           std::clamp(thick, .01, 1.)
                                     : evaluate(Channel::Interval, style.interval, q);
        auto spacing = std::max(2 * std::max(radius, .1) * ratio, aa && thick < 1 ? std::max(thick, .5) : 1.);
        check(std::isfinite(thick) && std::isfinite(spacing) && std::isfinite(angle));
        ratio = spacing * .5 / std::max(radius, .1);
        double opacity = unit(evaluate(Channel::Opacity, 1., q)) * q.opacity,
               flow = evaluate(Channel::Flow, style.flow, q);
        if (radius < 1) {
            if (style.minimum_pixel)
                radius = std::max(.51, radius);
            if (aa || soft) {
                flow *= radius;
                radius = 1;
            }
        }
        if (style.adjust_flow && !style.darken_overlap) {
            if (ratio < .33)
                flow *= 3 * ratio;
            if (thick < 1)
                flow /= thick;
        }
        flow = unit(flow);
        auto density = style.paper ? unit(evaluate(Channel::Texture, style.texture_strength, q)) : 0.;
        if (soft)
            radius *= 1.5 - .5 * h;
        if (!(radius > 0 && flow > 0 && opacity > 0))
            return spacing;
        const double c = std::cos(angle * rad), s = std::sin(angle * rad);
        double rx = radius * (style.vertical ? thick : 1.), ry = radius * (style.vertical ? 1. : thick);
        if (tip) {
            auto extent = double(std::max(tip->width, tip->height));
            rx *= tip->width / extent;
            ry *= tip->height / extent;
        }
        double dx = std::abs(rx * c) + std::abs(ry * s), dy = std::abs(rx * s) + std::abs(ry * c);
        if (rasterizer) {
            // Conservative selection for the rotated, possibly reduced bitmap.
            // The rasterizer computes the final extent with the selected level.
            dx = dy = std::sqrt(2.) * radius * std::max(thick, 1.);
        }
        check(std::isfinite(dx) && std::isfinite(dy));
        auto bounds = [](double value, int limit) { return int(std::clamp(value, 0., double(limit))); };
        int x0 = bounds(std::floor(q.x - dx - 1), output.width), x1 = bounds(std::ceil(q.x + dx + 1), output.width);
        int y0 = bounds(std::floor(q.y - dy - 1), output.height), y1 = bounds(std::ceil(q.y + dy + 1), output.height);
        if (x0 >= x1 || y0 >= y1)
            return spacing;
        plot::WetStamp deposit{};
        if (style.mix && source.sampler == Sampler::Material) {
            deposit = wet_stamp(q, radius);
        } else if (style.mix) {
            // Carry pigment between dabs on this stroke only. Sample before
            // writing any part of a dab so its orientation cannot bias mixing.
            const auto pickup = output.pixel(bounds(q.x, output.width - 1), bounds(q.y, output.height - 1));
            const double weight = unit(evaluate(Channel::Ink, style.ink, q));
            const double density_ink = unit(evaluate(Channel::InkDensity, style.ink_density, q));
            auto carried = reservoir.value_or(pickup.a ? pickup : ink);
            if (pickup.a)
                carried = tint(carried, pickup, (1 - style.extension) * pickup.a / 65535.);
            ink = tint(carried, ink, weight);
            ink.a = std::uint16_t(std::lround(std::lerp(double(pickup.a), double(source.color.a), density_ink)));
            reservoir = ink;
        }
        if (rasterizer) {
            const auto box = rasterizer->paint(
                {q.x, q.y, radius, thick, angle, aa, flow, opacity, density, ink, material, deposit, nullptr, accent},
                base, output, masks, wet);
            if (changes)
                changes->mark(box);
            mark(box.x, box.y, box.x + box.width, box.y + box.height);
            return spacing;
        }
        // v1 and v2 editable strokes keep their original sampling and rounding.
        const double edge = aa ? std::min(radius, aa + .5) : 0.;
        const double core = 1.3 * h - .3;
        const auto global = int(std::lround(style.opacity * Q));
        const int highest = int(std::lround(opacity * Q));
        const double flip_x = style.mirror_x ? -1. : 1., flip_y = style.mirror_y ? -1. : 1.;
        for (int ty = y0 / 256; ty <= (y1 - 1) / 256; ++ty)
            for (int tx = x0 / 256; tx <= (x1 - 1) / 256; ++tx) {
                auto& tile = masks[{tx, ty}];
                if (!tile)
                    tile = std::make_shared<std::vector<std::uint16_t>>(256 * 256);
                else if (tile.use_count() != 1)
                    tile = std::make_shared<std::vector<std::uint16_t>>(*tile);
                int left = std::max(x0, tx * 256), right = std::min(x1, tx * 256 + 256);
                for (int y = std::max(y0, ty * 256); y < std::min(y1, ty * 256 + 256); ++y) {
                    auto* row = tile->data() + (y % 256) * 256;
                    const double delta = y + .5 - q.y;
                    for (int x = left; x < right; ++x) {
                        if (source.clip.width && !source.clip.contains(x, y))
                            continue;
                        if (source.stencil &&
                            !source.stencil
                                 ->pixels[std::size_t(y - source.clip.y) * source.clip.width + (x - source.clip.x)])
                            continue;
                        double xx = x + .5 - q.x, u = (xx * c + delta * s) / rx, v = (delta * c - xx * s) / ry;
                        double strength = 0;
                        if (tip) {
                            if (std::abs(u) > 1 || std::abs(v) > 1)
                                continue;
                            strength = tip->sample((1 + u * flip_x) * .5 * tip->width - .5,
                                                   (1 + v * flip_y) * .5 * tip->height - .5);
                        } else {
                            const double norm = u * u + v * v;
                            if (norm >= 1)
                                continue;
                            strength = 1;
                            if (soft || aa) {
                                auto rho = std::sqrt(norm);
                                if (soft && rho > std::max(core, 0.)) {
                                    const auto t = (rho - core) / (1 - core);
                                    strength = t < .5 ? 1 - 2 * t * t : 2 * (1 - t) * (1 - t);
                                }
                                if (aa && rho > 0)
                                    strength *= unit((1 - rho) * radius / edge);
                            }
                        }
                        if (strength <= 0)
                            continue;
                        if (style.texture_each)
                            strength = paper(strength, density, x, y);
                        auto& old = row[x % 256];
                        int amount = int(std::clamp(flow * strength * Q, 0., double(Q)));
                        int cover = style.darken_overlap
                                        ? std::max(int(old), amount * highest / Q)
                                        : std::max(int(old), int(old) + ((highest - int(old)) * amount + Q / 2) / Q);
                        if (cover == old && !style.mix)
                            continue;
                        old = std::uint16_t(cover);
                        if (!style.texture_each && style.paper)
                            cover = int(paper(cover / double(Q), density, x, y) * Q);
                        if (!cover)
                            continue;
                        auto input = base.pixel(x, y);
                        auto result = composite(input, ink, style.blend, cover, global);
                        if (result != input || style.mix)
                            output.set_pixel(x, y, result);
                    }
                }
            }
        mark(x0, y0, x1, y1);
        return spacing;
    }
    void repeat(const Sample& q) {
        if (!q.pulses || !style.timed())
            return;
        speed = 0;
        auto held = q;
        if (held.velocity >= 0)
            held.velocity = 0;
        for (std::uint32_t i = 0; i < q.pulses; ++i)
            until = stamp(held, 0);
    }
    void segment(Sample q) {
        if (second && !vector)
            second->segment(q);
        if (!last) {
            until = stamp(q, 0);
            repeat(q);
            last = q;
            return;
        }
        auto prev = *last;
        double length = distance(prev, q);
        if (length > 0) {
            double angle = std::atan2(q.y - prev.y, q.x - prev.x);
            if (q.time_ns > prev.time_ns)
                speed = unit(length * 1e6 / (8 * double(q.time_ns - prev.time_ns)));
            else
                speed = unit(length / 20);
            double pos = until;
            while (pos <= length) {
                auto sample = lerp(prev, q, pos / length);
                pos += stamp(sample, angle, pos);
            }
            travelled += length;
            until = pos - length;
        }
        repeat(q);
        last = q;
    }
    static std::int32_t grid(double p) {
        const double value = std::round(p * 16);
        check(value >= INT32_MIN && value <= INT32_MAX);
        return std::int32_t(value);
    }
    static float scale(double v) {
        check(std::isfinite(v) && v >= 0 && v <= std::numeric_limits<float>::max());
        return float(v);
    }
    // A moving stamp and a reloaded path walk the same quadratic in arc
    // length order. Spacing, pickup and random state continue across joins.
    void paint_span(const NativeSpan& span, Sample a, Sample b, bool backward = false) {
        if (second) {
            // Walk the same stored curve with independent spacing, width
            // controls, texture and sequence state for the secondary tip.
            NativeSpan other;
            other.x0 = span.x0;
            other.x1 = span.x1;
            other.y0 = span.y0;
            other.y1 = span.y1;
            other.control_x = span.control_x;
            other.control_y = span.control_y;
            other.linear = span.linear;
            other.fixed_width = true;
            second->paint_span(other, a, b, backward);
        }
        check(span.fixed_width || !span.width.empty());
        a.x = (backward ? span.x1 : span.x0) / 16.;
        a.y = (backward ? span.y1 : span.y0) / 16.;
        b.x = (backward ? span.x0 : span.x1) / 16.;
        b.y = (backward ? span.y0 : span.y1) / 16.;
        auto width = [&](double t) {
            if (backward)
                t = 1. - t;
            const double base = std::bit_cast<float>(path_width) / (source.diameter * 8);
            if (span.fixed_width)
                return base;
            auto prior = span.width.front();
            for (std::size_t i = 1; i < span.width.size(); ++i) {
                auto next = span.width[i];
                const auto t0 = std::bit_cast<float>(prior.parameter_bits);
                const auto t1 = std::bit_cast<float>(next.parameter_bits);
                if (t <= t1 && t1 > t0)
                    return base * std::lerp(double(std::bit_cast<float>(prior.scale_bits)),
                                            double(std::bit_cast<float>(next.scale_bits)), unit((t - t0) / (t1 - t0)));
                prior = next;
            }
            return base * std::bit_cast<float>(prior.scale_bits);
        };
        a.width = width(0);
        b.width = width(1);
        if (!last || last->x != a.x || last->y != a.y) {
            last.reset();
            segment(a);
        }
        csp504::Curve curve = span.linear ? csp504::Curve(csp504::Line{{a.x, a.y}, {b.x, b.y}})
                                          : csp504::Curve(csp504::Quadratic{
                                                {a.x, a.y}, {span.control_x / 16., span.control_y / 16.}, {b.x, b.y}});
        const auto arc = csp504::length(curve);
        if (arc > 0) {
            speed = b.time_ns > a.time_ns ? unit(arc * 1e6 / (8 * double(b.time_ns - a.time_ns))) : unit(arc / 20);
            double pos = until;
            while (pos <= arc) {
                auto [t, pt] = csp504::at_distance(curve, arc, pos);
                auto q = lerp(a, b, t);
                q.x = pt.x;
                q.y = pt.y;
                q.width = width(t);
                const auto dx =
                    span.linear ? b.x - a.x : std::lerp(span.control_x / 16. - a.x, b.x - span.control_x / 16., t);
                const auto dy =
                    span.linear ? b.y - a.y : std::lerp(span.control_y / 16. - a.y, b.y - span.control_y / 16., t);
                pos += stamp(q, std::atan2(dy, dx), pos);
            }
            travelled += arc;
            until = pos - arc;
        }
        repeat(b);
        last = b;
    }
    static void add_pulses(std::uint32_t& current, std::uint32_t count) {
        check(count <= UINT32_MAX - current);
        current += count;
    }
    void merge_stationary(const Sample& a, const Sample& b, bool store) {
        if (!style.repeats_at_rest())
            return;
        if (taper ? path.keys.empty() : !last) {
            if (!leading_pulses)
                leading_pulses = a.pulses;
            add_pulses(*leading_pulses, b.pulses);
            return;
        }
        if (!b.pulses)
            return;
        if (store)
            add_pulses(path.keys.back().pulses, b.pulses);
        // A taper can leave pending spans to be rendered later. Replay
        // the additional dabs here only if the endpoint was already painted.
        if (taper && painted < path.geometry.spans.size())
            return;
        auto deposit_at_end = [&](State& state) {
            auto q = *state.last;
            q.pulses = b.pulses;
            state.repeat(q);
        };
        if (second)
            deposit_at_end(*second);
        deposit_at_end(*this);
    }
    void emit(Sample a, VectorPoint c, Sample b, bool store) {
        NativeSpan span{};
        // The live path is replayable before the DGA allocator assigns IDs.
        // Input samples always arrive in the forward direction.
        span.selector = 1;
        span.x0 = grid(a.x);
        span.y0 = grid(a.y);
        span.control_x = grid(c.x);
        span.control_y = grid(c.y);
        span.x1 = grid(b.x);
        span.y1 = grid(b.y);
        if (span.x0 == span.x1 && span.y0 == span.y1) {
            merge_stationary(a, b, store);
            return;
        }
        if (leading_pulses) {
            a.pulses = *leading_pulses;
            leading_pulses.reset();
        }
        span.width = {{0, 0, std::bit_cast<unsigned>(scale(a.width))},
                      {0, 0x3f800000u, std::bit_cast<unsigned>(scale(b.width))}};
        if (store) {
            if (path.keys.empty())
                path.keys.push_back(a);
            path.keys.push_back(b);
            path.geometry.spans.push_back(span);
        }
        if (taper) {
            cumulative.push_back(cumulative.back() + span_length(span));
        } else {
            // Several pen packets can land on a single native grid point.
            // Reuse the retained endpoint's axes, as a reopened path will.
            // The span itself still owns its two width values.
            if (last && last->x == span.x0 / 16. && last->y == span.y0 / 16.)
                a = *last;
            paint_span(span, a, b);
        }
    }
    void spline(std::size_t i, bool store) {
        const bool sharpen = source.revises() && style.sharpen;
        const double height = sharpen && style.correct ? .3 * revision::strength(style, source.input_zoom) : 0.;
        auto s = revision::spline(controls, i, sharpen, height, sharpen ? 1. / source.input_zoom : 1.);
        auto a = controls[i], b = controls[i + 1];
        auto m = lerp(a, b, .5);
        auto mid = csp504::evaluate(s, .5);
        m.x = mid.x;
        m.y = mid.y;
        m.time_ns = std::midpoint(a.time_ns, b.time_ns);
        auto control = [&](double t, Sample p, Sample q) {
            const auto k = csp504::evaluate(s, t);
            return VectorPoint{2 * k.x - .5 * (p.x + q.x), 2 * k.y - .5 * (p.y + q.y)};
        };
        emit(a, control(.25, a, m), m, store);
        emit(m, control(.75, m, b), b, store);
    }
    void assign_width(Sample& q, std::uint32_t& seed, double fallback) const {
        const auto velocity = q.velocity >= 0 ? q.velocity : fallback;
        q.width = scale(q.width * response.apply(Channel::Size, 1., q, velocity, seed));
    }
    bool short_flick() const { return controls.size() < flick + 2 || trailing_length <= std::max(source.diameter, 2.); }
    void accept(Sample q) {
        if (flick)
            peak = std::max(peak, q.pressure);
        if (!controls.empty() && distance(q, controls.back()) == 0)
            return;
        double velocity{};
        if (!controls.empty()) {
            const auto& prev = controls.back();
            const double len = distance(q, prev);
            if (flick && controls.size() > 1)
                trailing_length += len;
            velocity =
                q.time_ns > prev.time_ns ? unit(len * 1e6 / (8 * double(q.time_ns - prev.time_ns))) : unit(len / 20);
        }
        if (flick) {
            original_width.push_back({q.width, width_rng});
            if (controls.size() < flick)
                q.pressure *= std::sin(.5 * std::numbers::pi * double(controls.size()) / flick);
        }
        assign_width(q, width_rng, velocity);
        controls.push_back(q);
        // The interpolator depends on i-2 through i+3. A non-pressure
        // flick additionally owns the final pressure samples. For dots
        // and short marks its peak can still apply to the complete path.
        if (flick && short_flick())
            return;
        while (settled + 3 < controls.size() && (!flick || settled + 1 < controls.size() - flick)) {
            spline(settled++, true);
            if (flick)
                original_width.pop_front();
        }
    }
    void close_flick() {
        if (!flick || original_width.empty())
            return;
        auto tip_samples = std::span(controls).subspan(settled);
        if (short_flick()) {
            for (auto& sample : tip_samples)
                sample.pressure = peak;
        } else {
            input::finish_flick(tip_samples, flick);
        }
        // Replay the original pressure/width draws only where the width can
        // still change. Do not consume any additional random numbers.
        for (std::size_t i = settled; i < controls.size(); ++i) {
            auto state = original_width[i - settled];
            controls[i].width = state.size;
            assign_width(controls[i], state.seed, 0.);
        }
    }
    void tail(bool store) {
        for (auto i = settled; i + 1 < controls.size(); ++i)
            spline(i, store);
        if ((taper ? path.geometry.spans.empty() : !last) && !controls.empty()) {
            // A native LC needs two distinct grid vertices. A tap is the
            // shortest representable segment and deposits only the first dab.
            auto a = controls.front(), b = a;
            b.pulses = 0;
            b.x += grid(a.x) == INT32_MAX ? -1. / 16 : 1. / 16;
            emit(a, {a.x, a.y}, b, store);
        }
    }
    static double span_length(const NativeSpan& s) {
        const csp504::Point a{s.x0 / 16., s.y0 / 16.}, b{s.x1 / 16., s.y1 / 16.};
        if (s.linear)
            return csp504::length(csp504::Line{a, b});
        return csp504::length(csp504::Quadratic{a, {s.control_x / 16., s.control_y / 16.}, b});
    }
    void track(Sample s) {
        if (!controls.empty()) {
            const auto len = distance(s, controls.back());
            cumulative.push_back(cumulative.back() + len);
        }
        controls.push_back(s);
    }
    enum class Stage { Settle, Preview, Finish };
    void resolve(Stage stage) {
        taper->measure(cumulative);
        if (second && second->taper)
            second->taper->measure(cumulative);
        const bool settle = stage == Stage::Settle;
        if (second && second->taper)
            taper->stable_until = std::min(taper->stable_until, second->taper->stable_until);
        if (settle && taper->stable_until < 0)
            return;
        if (!vector && !last && !controls.empty() && (!settle || cumulative.back() > 0))
            segment(controls.front());
        auto i = painted;
        for (; i + 1 < cumulative.size(); ++i) {
            if (settle && cumulative[i + 1] > taper->stable_until)
                break;
            if (vector) {
                auto& span = path.geometry.spans[i];
                auto render = [&](NativeSpan& s) {
                    taper->widths(s, cumulative[i], cumulative[i + 1]);
                    paint_span(s, path.keys[i], path.keys[i + 1]);
                };
                if (stage == Stage::Preview) {
                    auto temp = span;
                    render(temp);
                } else
                    render(span);
            } else
                segment(controls[i + 1]);
        }
        if (stage != Stage::Preview)
            painted = i;
    }
    void preview() {
        if ((!vector && !taper && !any_strip()) || ended || tip)
            return;
        // The live endpoint uses exactly the same pressure as pen-up.
        // Leave settled knots intact and roll back only the pending ones.
        if (flick) {
            saved_tip.assign(controls.begin() + settled, controls.end());
            close_flick();
        }
        previewing = true;
        if (effects)
            effects->predicting(true);
        std::optional<Cursor> frozen_second;
        if (second)
            frozen_second.emplace(static_cast<const Cursor&>(*second));
        auto frozen = static_cast<const Cursor&>(*this);
        if (taper) {
            const auto spans = path.geometry.spans.size(), keys = path.keys.size();
            const auto pulses = keys ? path.keys.back().pulses : 0;
            if (vector)
                tail(true);
            resolve(Stage::Preview);
            if (vector) {
                path.geometry.spans.resize(spans);
                path.keys.resize(keys);
                if (keys)
                    path.keys.back().pulses = pulses;
                cumulative.resize(spans + 1);
            }
        } else if (vector)
            tail(false);
        close_strip();
        if (second) {
            second->tip.emplace(std::move(static_cast<Cursor&>(*second)));
            static_cast<Cursor&>(*second) = std::move(*frozen_second);
        }
        if (flick)
            std::copy(saved_tip.begin(), saved_tip.end(), controls.begin() + settled);
        previewing = false;
        if (effects)
            effects->predicting(false);
        tip.emplace(std::move(static_cast<Cursor&>(*this)));
        static_cast<Cursor&>(*this) = std::move(frozen);
    }
    void render_saved(const VectorStroke& saved, std::size_t start = 0, DryPrefix* cache = nullptr) {
        check(vector && !saved.geometry.spans.empty() && saved.keys.size() == saved.geometry.spans.size() + 1);
        path_width = saved.geometry.half_width_bits;
        check(std::isfinite(std::bit_cast<float>(path_width)) && std::bit_cast<float>(path_width) > 0);
        if (taper) {
            walk_path(saved, [&](std::size_t, std::size_t raw, bool) {
                cumulative.push_back(cumulative.back() + span_length(saved.geometry.spans[raw]));
            });
            taper->measure(cumulative);
            if (second && second->taper)
                second->taper->measure(cumulative);
        }
        walk_path(saved, [&](std::size_t i, std::size_t raw, bool backward) {
            if (i < start)
                return;
            if (cache && cache->count == i)
                cache->state = static_cast<const Cursor&>(*this);
            const auto& span = saved.geometry.spans[raw];
            auto a = saved.keys.at(i), b = saved.keys.at(i + 1);
            validate(a);
            validate(b);
            paint_span(span, a, b, backward);
        });
        close_strip();
        ended = true;
    }
    static void validate(Sample sample) {
        check(std::isfinite(sample.x) && std::isfinite(sample.y) && std::isfinite(sample.pressure) &&
              std::isfinite(sample.rotation) && std::isfinite(sample.tilt_x) && std::isfinite(sample.tilt_y) &&
              std::isfinite(sample.width) && sample.width >= 0 && sample.pressure >= 0 && sample.pressure <= 1 &&
              sample.opacity >= 0 && sample.opacity <= 1 &&
              (sample.velocity == -1. || (sample.velocity >= 0 && sample.velocity <= 1)) && sample.x >= INT32_MIN &&
              sample.x <= INT32_MAX && sample.y >= INT32_MIN && sample.y <= INT32_MAX);
    }
    void append(Sample sample) {
        check(!ended);
        validate(sample);
        discard_tip();
        if (sample.pulses) {
            check(sample.pulses == 1 && style.repeats_at_rest());
            if (vector || taper) {
                check(!controls.empty() && controls.back().pulses != UINT32_MAX);
                ++controls.back().pulses;
            } else {
                check(last.has_value());
                auto held = *last;
                held.pulses = 1;
                segment(held);
            }
            return;
        }
        consume(filter ? filter->feed(sample) : smooth(sample));
    }
    void consume(Sample sample) {
        if (vector)
            accept(sample);
        else if (taper)
            track(sample);
        else
            segment(sample);
        if (taper)
            resolve(Stage::Settle);
    }
    void finish() {
        if (ended)
            return;
        discard_tip();
        if (filter)
            for (const auto& sample : filter->release())
                consume(sample);
        if (vector) {
            if (!queue.empty())
                accept(queue.front());
            close_flick();
            tail(true);
        } else if (taper) {
            if (!queue.empty() && !controls.empty() && distance(controls.back(), queue.front()) > 0)
                track(queue.front());
        } else if (!queue.empty() && last && distance(*last, queue.front()) > 0)
            segment(queue.front());
        if (taper)
            resolve(Stage::Finish);
        close_strip();
        ended = true;
    }
};
bool DryCoverage::accepts(const Stroke& s) {
    if (!s.path || !s.style || !s.fixed_ink || s.keep_alpha || s.stencil || effective_sampler(s) == Sampler::Legacy)
        return false;
    const auto& style = *s.style;
    return style.blend == Composite::Normal && !style.dual_enabled && !style.mix && !style.edge && !style.vary_color &&
           !style.vary_stroke && (!style.paper || style.texture_each);
}
std::optional<DryCoverage> DryCoverage::prepare(const Raster& canvas, const Stroke& s, std::size_t limit,
                                                const Stroke* original, std::shared_ptr<DryPrefix>* cursor) {
    if (!limit || !accepts(s))
        return {};
    Engine::State state(canvas, s, true);
    if (!state.rasterizer)
        return {};
    state.rasterizer->coverage_limit = limit;
    std::size_t begin = 0;
    std::shared_ptr<DryPrefix> fresh;
    if (cursor && original && original->path && !state.taper && !s.style->ribbon &&
        !has_reversed_model(s.path->geometry) && !has_reversed_model(original->path->geometry) &&
        original->path->geometry.half_width_bits == s.path->geometry.half_width_bits) {
        // The edit preserves brush, clipping, initial color, seed and every
        // input axis of surviving vertices. Detect a control or width change
        // before trusting the prefix. Contraction invalidates old checkpoints.
        auto& first = original->path->geometry.spans;
        auto& revised = s.path->geometry.spans;
        auto limit = std::size_t(std::ranges::mismatch(first, revised).in1 - first.begin());
        auto& old = *cursor;
        if (old && old->original == original && old->count <= limit) {
            begin = old->count;
            static_cast<Cursor&>(state) = old->state;
        }
        if (limit && limit < revised.size() && limit > begin) {
            fresh = std::make_shared<DryPrefix>();
            fresh->original = original;
            fresh->count = limit;
        } else if (!begin)
            old.reset();
    }
    try {
        state.render_saved(*s.path, begin, fresh.get());
    } catch (const CoverageFull&) {
        return {};
    }
    if (fresh && fresh->state.masks.size() <= 16)
        *cursor = std::move(fresh);
    return DryCoverage{state.area, std::move(state.masks)};
}
Engine::Engine(const Raster& from, const Stroke& stroke, bool vector) {
    check(bool(stroke.style));
    state_ = std::make_unique<State>(from, stroke,
                                     vector || bool(stroke.path) || stroke.revises() || input::flick_points(stroke));
    if (stroke.path)
        state_->render_saved(*stroke.path);
}
Engine::~Engine() = default;
void Engine::append(Sample q) {
    state_->append(q);
}
void Engine::finish() {
    if (state_->ended)
        return;
    const auto& s = state_->source;
    if (!s.revises() || !s.style->correct || s.style->correction == 0) {
        state_->finish();
        return;
    }
    // Correction is explicitly a pen-up operation. Do it once on this
    // stroke's worker. A stored path has already been corrected and the
    // replay constructor goes directly to render_saved.
    const auto old = dirty();
    state_->finish();
    auto update = revision::apply(state_->controls, *s.style, s.input_zoom, s.diameter);
    if (!update || update->anchors.size() < 2)
        return;
    auto next = std::make_unique<State>(state_->base, s, true);
    next->controls = std::move(update->anchors);
    if (!update->handles.empty()) {
        check(update->handles.size() + 1 == next->controls.size());
        for (std::size_t i = 0; i < update->handles.size(); ++i)
            next->emit(next->controls[i], update->handles[i], next->controls[i + 1], true);
        next->settled = update->handles.size();
    }
    next->finish();
    if (next->path.geometry.spans.empty())
        return;
    next->displaced = old;
    const auto pending = take_damage();
    extend(next->displaced, pending.x, pending.y, pending.x + pending.width, pending.y + pending.height);
    state_ = std::move(next);
}
const VectorStroke& Engine::path() const {
    check(state_->vector && state_->ended);
    return state_->source.path ? *state_->source.path : state_->path;
}
Rect Engine::dirty() const {
    state_->preview();
    if (state_->effects)
        return state_->effects->area();
    return state_->tip ? state_->tip->area : state_->area;
}
Rect Engine::take_damage() {
    state_->result();
    state_->collect_damage();
    return std::exchange(state_->display_damage, {});
}
const Raster& Engine::result() const {
    auto& s = *state_;
    const auto& raw = s.result();
    if (s.source.keep_alpha) {
        s.protected_ink = raw;
        canvas::keep_alpha(*s.protected_ink, s.base);
    }
    const auto& visible = s.protected_ink ? *s.protected_ink : raw;
    if (!s.weighted_stencil)
        return visible;
    // The stroke's coverage can accumulate over many dabs. Apply its saved
    // stencil once per output sample, after mixing and before publication.
    if (!s.selected_ink)
        s.selected_ink = s.base;
    s.collect_damage();
    const auto box = s.source.clip;
    canvas::resolve_selection(*s.selected_ink, s.base, visible, s.stencil_damage, [&](int x, int y) {
        return box.contains(x, y) ? s.source.stencil->pixels[std::size_t(y - box.y) * box.width + x - box.x] : 0;
    });
    s.stencil_damage = {};
    return *s.selected_ink;
}
Raster replay(const Raster& base, std::span<const std::shared_ptr<const Stroke>> strokes) {
    auto output = base;
    for (const auto& stroke : strokes) {
        check(bool(stroke));
        Engine engine(output, *stroke);
        if (!stroke->path)
            for (auto sample : stroke->samples)
                engine.append(sample);
        engine.finish();
        output = engine.result();
    }
    return output;
}
}  // namespace retas::brush
