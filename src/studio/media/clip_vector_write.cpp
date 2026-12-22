#include "clip_vector_write.hpp"
#include "clip_tiles.hpp"
#include "../../tools/brush/path_order.hpp"
#include <bit>
#include <numeric>
#include <numbers>
#include <algorithm>
#include <utility>
#include <vector>

namespace retas::studio::media::clip_detail {
namespace {
// A quadratic point carries the control point for the segment to its right.
// Coordinates are canvas pixels. The Stylos source uses sixteenths of a pixel.
struct Point {
    double x{}, y{}, scale{1.}, cx{}, cy{};
    float pressure{1}, altitude{1}, speed{}, rotation{}, opacity{1};
};
struct Bounds {
    int x0{INT_MAX}, y0{INT_MAX}, x1{INT_MIN}, y1{INT_MIN};
    void extend(double x, double y, double pad) {
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(pad) || std::abs(x) + pad > INT_MAX - 2 ||
            std::abs(y) + pad > INT_MAX - 2)
            throw std::invalid_argument("clip.invalidDocument");
        x0 = std::min(x0, static_cast<int>(std::floor(x - pad)));
        y0 = std::min(y0, static_cast<int>(std::floor(y - pad)));
        x1 = std::max(x1, static_cast<int>(std::ceil(x + pad)));
        y1 = std::max(y1, static_cast<int>(std::ceil(y + pad)));
    }
    void write(Writer& out) const {
        out.i32(x0);
        out.i32(y0);
        out.i32(x1);
        out.i32(y1);
    }
};
Bounds bounds(std::span<const Point> points, double radius) {
    Bounds result;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto& p = points[i];
        result.extend(p.x, p.y, radius * p.scale + 1);
        if (i + 1 != points.size())
            result.extend(p.cx, p.cy, radius * std::max(p.scale, points[i + 1].scale) + 1);
    }
    return result;
}
void line(Writer& out, std::span<const Point> points, std::uint64_t color, double radius, unsigned seed, unsigned style,
          const InkBinding* ink) {
    if (points.size() < 2)
        return;
    if (points.size() > INT_MAX || !(radius > 0.) || !std::isfinite(radius))
        throw std::invalid_argument("clip.invalidDocument");
    // CSP's quadratic records have the freehand point prefix followed by
    // two control doubles. The brush reference begins at header offset 76.
    for (auto n : {92u, 76u, 104u, 88u, unsigned(points.size()), 0x21u})
        out.u32(n);
    bounds(points, radius).write(out);
    for (unsigned shift : {0, 16, 32})
        out.u32(unsigned((color >> shift) & 0xffff) * 0x10001u);
    for (int i = 0; i < 3; ++i)
        out.u32(0xffffffffu);
    out.f64(ink ? ink->stroke->style->opacity : 1.);
    out.u32(0);
    out.u32(ink ? ink->style : style);
    out.f64(radius);
    if (ink)
        seed = ink->stroke->seed;
    out.u32(seed);
    auto rng = seed;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto& p = points[i];
        out.f64(p.x);
        out.f64(p.y);
        bounds(points.subspan(i, std::min<std::size_t>(points.size() - i, 2)), radius).write(out);
        // CSP treats point bit 0x1000 as an explicit size override. Leave it
        // clear for a pressure-driven stroke or the tip stays at full size.
        auto width = p.scale;
        const auto point_seed = rng;
        unsigned flags = 0;
        if (ink) {
            // The editable DGA width already includes pressure, tilt and
            // randomness. CSP reapplies the material at each point.
            const auto response =
                ink->material->control(brush::Channel::Size).apply(1., p.pressure, p.altitude, p.speed, rng);
            if (response > 1e-7)
                width /= response;
            else if (width > 0.)
                flags = 0x1000;  // An edited nonzero width at zero pressure.
        }
        out.u32(flags);
        for (auto f : {p.pressure, p.altitude, p.speed, p.rotation, 1.f, static_cast<float>(width), p.opacity})
            out.f32(f);
        for (int j = 0; j < 4; ++j)
            out.u32(0);
        out.u32(point_seed);
        out.u32(0);
        out.f64(p.cx);
        out.f64(p.cy);
    }
}
}  // namespace

void brush_records(ClipStore& file) {
    file.row("BrushStyleManager(MainId,CanvasId,FirstGraphData,FirstPatternImage,FirstPattern,FirstFixedSpray,"
             "FirstBrushStyle,FirstFillStyle)",
             1, 1, 0, 0, 0, 0, 1, 0);
    brush_style(file, 1, 0);
}
void brush_style(ClipStore& file, Id id, Id next) {
    // The size samples have already been resolved. Reapplying a pressure
    // curve to them would make the stroke thinner on a second import.
    // Use the hard-edged pen for line art. At integer diameters its coverage
    // follows the declared size even for a one-pixel line.
    const Bytes identity{0, 0, 0, 1}, zero{0, 0, 0, 0};
    file.row("BrushStyle(MainId,CanvasId,NextIndex,StyleFlag,PenRadius,SizeEffector,OpacityEffector,FlowBase,"
             "FlowEffector,AntiAlias,MipmapIndexToPlot,Hardness,IntervalBase,IntervalEffector,AutoIntervalType,"
             "ThicknessBase,ThicknessEffector,RotationBase,RotationEffector,RotationRandom,RotationRandomInSpray,"
             "CompositeMode,DualCompositeMode,TextureScale,TextureDensityBase,TextureDensityEffector,MixColorBase,"
             "MixColorEffector,MixAlphaBase,MixAlphaEffector,BlurEffector,SubColorEffector,HueChangeEffector,"
             "SaturationChangeEffector,ValueChangeEffector,ChangeDrawColorTarget,SpraySizeBase,SpraySizeEffector,"
             "SprayDensityBase,SprayDensityEffector,SprayBias,WaterEdgeRadius,WaterEdgeStrength)",
             id, 1, next, 0x1c000, 0., identity, identity, 1., identity, 0, 0, 1., 1., zero, 2, 1., identity, 0., 1, 1.,
             1., 0, 1, 1., 1., zero, 1., zero, 1., zero, zero, zero, zero, zero, zero, 1, 1., zero, 1., zero, 1., 1.,
             1.);
}
namespace {
Id head(ClipStore& file, std::string_view field, Id id) {
    Query q(file.db(), "SELECT * FROM BrushStyleManager WHERE CanvasId=1");
    if (!q.step())
        throw std::invalid_argument("clip.invalidDocument");
    const auto prior = q.integer(field);
    const auto owner = q.integer("MainId");
    if (q.step() ||
        file.change("UPDATE BrushStyleManager SET " + std::string(field) + "=? WHERE MainId=?", id, owner) != 1)
        throw std::invalid_argument("clip.invalidDocument");
    return prior;
}
}  // namespace
Id ClipBrushes::graph(const brush::Graph& g) {
    if (g.points.empty())
        return 0;
    Writer out;
    for (const auto& p : g.points) {
        out.f64(p.x);
        out.f64(p.y);
    }
    auto [it, inserted] = graphs_.try_emplace(std::move(out.data));
    if (inserted) {
        const auto id = it->second = file_.allocate("BrushEffectorGraphData");
        file_.row("BrushEffectorGraphData(MainId,CanvasId,NextIndex,ControlNumber,ControlDataSize,ControlPoints)", id,
                  1, head(file_, "FirstGraphData", id), g.points.size(), 16, it->first);
    }
    return it->second;
}
Bytes ClipBrushes::effect(const brush::Dynamics& d) {
    Writer out;
    const auto flags = (d.flags & 0x1f0u) | 1u | ((d.flags & 32) ? 0x100u : 0u);
    out.u32(flags);
    auto axis = [&](double base, const brush::Graph& curve) {
        out.f32(float(base));
        out.u32(unsigned(graph(curve)));
    };
    if (d.flags & 16)
        axis(d.minimum, d.pressure);
    if (d.flags & 32)
        axis(d.tilt_min, d.tilt);
    if (d.flags & 64)
        axis(d.speed_min, d.speed);
    if (d.flags & 128)
        out.f32(float(d.random_min));
    // CSP stores the taper minimum before the optional upper tilt bound.
    // The path already carries the taper in its per-point multipliers.
    if (flags & 0x100)
        out.f32(0);
    if (flags & 32)
        out.f32(float(d.tilt_max));
    return std::move(out.data);
}
Id ClipBrushes::image(const brush::Image& mask, std::string_view name) {
    if (!mask)
        return 0;
    auto [it, inserted] = images_.try_emplace(mask.get());
    if (inserted) {
        it->second = file_.allocate("BrushPatternImage");
        pending_.push_back({it->second, std::string(name), mask});
    }
    return it->second;
}
Id ClipBrushes::patterns(const brush::Style& style, std::string_view name) {
    if (style.tips.empty())
        return 0;
    Writer indices;
    for (const auto& tip : style.tips)
        indices.u32(unsigned(image(tip, name)));
    const auto id = file_.allocate("BrushPatternStyle");
    file_.row("BrushPatternStyle(MainId,CanvasId,NextIndex,ImageNumber,ImageIndex,OrderType,Reverse,Reverse2)", id, 1,
              head(file_, "FirstPattern", id), style.tips.size(), indices.data, style.pattern_order, style.mirror_x,
              style.mirror_y);
    return id;
}
unsigned ClipBrushes::add(const brush::Style& style, std::string_view name) {
    using enum brush::Channel;
    style.validate();
    const auto id = file_.allocate("BrushStyle");
    const auto texture = image(style.paper, name), pattern = patterns(style, name);
    brush_style(file_, id, head(file_, "FirstBrushStyle", id));
    auto drive = [&](brush::Channel channel) { return effect(style.control(channel)); };
    file_.change(
        "UPDATE BrushStyle SET StyleFlag=?,SizeEffector=?,OpacityEffector=?,FlowBase=?,FlowEffector=?,AntiAlias=?,"
        "Hardness=?,IntervalBase=?,IntervalEffector=?,AutoIntervalType=?,ThicknessBase=?,ThicknessEffector=?,"
        "RotationBase=?,RotationEffector=?,RotationRandom=?,PatternStyle=?,TexturePattern=?,TextureFlag=?,"
        "TextureComposite=?,TextureScale=?,TextureRotate=?,TextureBrightness=?,TextureContrast=?,"
        "TextureDensityBase=?,TextureDensityEffector=? WHERE MainId=?",
        0x1c600 | (pattern ? 0x10 : 0) | (style.adjust_flow ? 4 : 0), drive(Size), drive(Opacity), style.flow,
        drive(Flow), style.aa, style.hardness, style.interval, drive(Interval), style.spacing, style.thickness,
        drive(Thickness), style.angle, style.rotation_source | 3u, style.rotation_random, pattern, texture,
        texture ? (1 | (style.texture_each ? 16 : 0)) : 0, style.texture_mode, style.texture_scale, style.texture_angle,
        style.texture_brightness, style.texture_contrast, style.texture_strength, drive(Texture), id);
    return unsigned(id);
}
InkBinding ClipBrushes::bind(const brush::Stroke& stroke) {
    auto [it, inserted] = styles_.try_emplace(stroke.style.get());
    if (inserted)
        it->second = add(*stroke.style, stroke.name);
    return {it->second, &stroke, stroke.style};
}
void ClipBrushes::finish() {
    for (const auto& entry : pending_)
        file_.row("BrushPatternImage(MainId,CanvasId,NextIndex,Uuid,Name,Mipmap)", entry.id, 1,
                  head(file_, "FirstPatternImage", entry.id), make_uuid(), entry.name,
                  brush_mipmap(file_, *entry.mask));
}
bool line_plane(const retas::Layer& owner, std::size_t i) {
    const auto& p = owner.planes.at(i);
    if (owner.opaque || p.opaque || owner.appearance.mask || owner.appearance.tone.enabled ||
        (owner.family != 0x22100000 && owner.family != 0x24400000) ||
        (p.family != 0x21210001 && p.family != 0x21220001) || !(owner.common.resolution > 0.))
        return false;
    return true;
}
Bytes vector_records(const retas::Layer& owner, std::size_t plane, double dpi, unsigned style, int offset_x,
                     int offset_y, const PreservedLines& originals, const BoundInks& ink) {
    const double scale = dpi / owner.common.resolution / 16.;
    const auto color = owner.planes.at(plane).common.color;
    Writer output;
    unsigned seed = 1;
    auto strokes = brush::drawing_strokes(owner, plane);
    for (auto& stroke : strokes) {
        if (auto it = originals.find(stroke.line); it != originals.end()) {
            output.raw(it->second);
            ++seed;
            continue;
        }
        const double radius = std::bit_cast<float>(stroke.half_width_bits) * scale;
        auto found = ink.find(stroke.line);
        const auto* binding = found == ink.end() ? nullptr : &found->second;
        brush::VectorStroke path{std::move(stroke)};
        std::vector<Point> points;
        auto flush = [&] {
            line(output, points, color, radius, seed++, style, binding);
            points.clear();
        };
        brush::walk_path(path, [&](auto order, auto index, bool reverse) {
            const auto& span = path.geometry.spans.at(index);
            auto point = [&](double t, double width) {
                auto pos = brush::point_on_span(span, t);
                Point p{double(owner.common.x) - offset_x + pos.x * scale,
                        double(owner.common.y) - offset_y + pos.y * scale, width};
                if (binding) {
                    const auto& keys = binding->stroke->path->keys;
                    const auto& a = keys.at(order);
                    const auto& b = keys.at(order + 1);
                    auto axis = [&](double brush::Sample::* field) {
                        return std::lerp(a.*field, b.*field, reverse ? 1 - t : t);
                    };
                    p.pressure = float(std::clamp(axis(&brush::Sample::pressure), 0., 1.));
                    const auto tx = axis(&brush::Sample::tilt_x), ty = axis(&brush::Sample::tilt_y);
                    const auto tilt = std::max(std::abs(tx), std::abs(ty));
                    p.altitude = float(std::round(std::clamp(90. - tilt, 0., 90.)) / 90.);
                    p.speed = float(std::clamp(axis(&brush::Sample::velocity), 0., 1.));
                    p.opacity = float(std::clamp(axis(&brush::Sample::opacity), 0., 1.));
                    // A CSP point has one angle. Its meaning comes from the
                    // brush's enabled input, either azimuth or barrel rotation.
                    const auto source = binding->material->rotation_source;
                    const double u = reverse ? 1 - t : t;
                    auto direction = a.rotation + std::remainder(b.rotation - a.rotation, 360.) * u;
                    if (source & 16)
                        direction = 270. - std::round(std::atan2(-ty, tx) * 180. / std::numbers::pi);
                    else if (source & 32)
                        direction = -direction;
                    p.rotation = float(std::fmod(std::remainder(direction, 360.) + 360., 360.));
                }
                return p;
            };
            std::vector<std::pair<double, double>> knots;
            if (!span.fixed_width) {
                for (const auto& key : span.width) {
                    const auto t = std::bit_cast<float>(key.parameter_bits);
                    const auto width = std::bit_cast<float>(key.scale_bits);
                    if (!(t >= 0 && t <= 1) || !(width >= 0) || !std::isfinite(width))
                        throw std::invalid_argument("clip.invalidDocument");
                    if (knots.empty() || t > knots.back().first)
                        knots.emplace_back(t, width);
                }
            }
            if (knots.empty())
                knots.emplace_back(0., 1.);
            if (knots.front().first != 0)
                knots.insert(knots.begin(), {0., knots.front().second});
            if (knots.back().first != 1)
                knots.emplace_back(1., knots.back().second);
            if (reverse)
                std::ranges::reverse(knots);
            auto start = point(knots[0].first, knots[0].second);
            if (!points.empty() && (start.x != points.back().x || start.y != points.back().y))
                flush();
            if (points.empty())
                points.push_back(start);
            // Split the quadratic at pressure changes without introducing a
            // corner. The midpoint of each interval determines its control.
            for (std::size_t i = 1; i < knots.size(); ++i) {
                auto end = point(knots[i].first, knots[i].second);
                auto middle = point(std::midpoint(knots[i - 1].first, knots[i].first), 1.);
                auto& last = points.back();
                last.cx = 2 * middle.x - std::midpoint(last.x, end.x);
                last.cy = 2 * middle.y - std::midpoint(last.y, end.y);
                points.push_back(end);
            }
        });
        flush();
    }
    return std::move(output.data);
}
}  // namespace retas::studio::media::clip_detail
