#include "clip_vectors.hpp"
#include "../../tools/brush/vector_ink.hpp"
#include "../../io/brush/sut_material.hpp"
#include "retas/brush/csp_path.hpp"
#include "retas/layer_plane.hpp"
#include <bit>
#include <numeric>
#include <numbers>

namespace retas::studio::media::clip_detail {
namespace {
using namespace brush;
namespace cp = brush::csp504;
int grid(double x) {
    const double raw = std::round(x * 16.);
    supports(std::isfinite(raw) && raw >= INT32_MIN && raw <= INT32_MAX);
    return int(raw);
}
std::uint32_t bits(double x) {
    const auto v = float(x);
    supports(std::isfinite(v) && v >= 0);
    return std::bit_cast<std::uint32_t>(v);
}
VectorStroke native_path(const Stroke& stroke, std::span<const unsigned> flags, std::span<const VectorPoint> controls) {
    VectorStroke path;
    path.geometry.half_width_bits = bits(stroke.diameter * 8.);
    const auto& samples = stroke.samples;
    auto at = [&](std::size_t index) { return VectorPoint{samples[index].x, samples[index].y}; };
    auto previous = [&](std::size_t i) { return i && !(flags[i] & 1) ? i - 1 : i; };
    auto next = [&](std::size_t i) { return i + 1 < flags.size() && !(flags[i] & 1) ? i + 1 : i; };
    auto emit = [&](Sample a, Sample b, VectorPoint through) {
        NativeSpan s;
        s.x0 = grid(a.x);
        s.y0 = grid(a.y);
        s.x1 = grid(b.x);
        s.y1 = grid(b.y);
        if (s.x0 == s.x1 && s.y0 == s.y1)
            return;
        s.control_x = grid(2 * through.x - std::midpoint(a.x, b.x));
        s.control_y = grid(2 * through.y - std::midpoint(a.y, b.y));
        auto append = [&](NativeSpan span, Sample from, Sample to) {
            span.width = {{0, 0, bits(from.width)}, {0, bits(1), bits(to.width)}};
            if (path.keys.empty())
                path.keys.push_back(from);
            path.keys.push_back(to);
            path.geometry.spans.push_back(std::move(span));
        };
        // Snapping a short spline to the DGA grid can move its control
        // beyond both endpoints. Retain the tip of a collinear reversal
        // as its own knot, so the editable span never has a zero tangent.
        const double ax = double(s.control_x) - s.x0, ay = double(s.control_y) - s.y0;
        const double bx = double(s.x1) - s.control_x, by = double(s.y1) - s.control_y;
        if (ax * by == ay * bx && ax * bx + ay * by < 0) {
            const double t = std::abs(ax) >= std::abs(ay) ? ax / (ax - bx) : ay / (ay - by);
            auto split = [&](double v, double delta) { return int(std::round(v + t * delta)); };
            auto x = split(s.x0, ax), y = split(s.y0, ay);
            if ((x != s.x0 || y != s.y0) && (x != s.x1 || y != s.y1)) {
                auto tip = a;
                tip.x = x / 16.;
                tip.y = y / 16.;
                tip.pressure = std::lerp(a.pressure, b.pressure, t);
                tip.tilt_x = std::lerp(a.tilt_x, b.tilt_x, t);
                tip.tilt_y = std::lerp(a.tilt_y, b.tilt_y, t);
                tip.rotation += t * std::remainder(b.rotation - a.rotation, 360.);
                tip.velocity = std::lerp(a.velocity, b.velocity, t);
                tip.opacity = std::lerp(a.opacity, b.opacity, t);
                tip.time_ns = std::uint64_t(std::lerp(double(a.time_ns), double(b.time_ns), t));
                tip.width = std::lerp(a.width, b.width, t);
                auto left = s;
                left.control_x = left.x1 = x;
                left.control_y = left.y1 = y;
                append(std::move(left), a, tip);
                a = tip;
                s.x0 = x;
                s.y0 = y;
            }
            s.control_x = s.x0;
            s.control_y = s.y0;
        }
        append(std::move(s), a, b);
    };
    for (std::size_t i = 0; i + 1 < samples.size(); ++i) {
        const auto j = i + 1, l = previous(i), ll = previous(l), r = next(j), rr = next(r);
        if (!controls.empty()) {
            const auto& a = samples[i];
            const auto& b = samples[j];
            emit(a, b,
                 {std::midpoint(controls[i].x, std::midpoint(a.x, b.x)),
                  std::midpoint(controls[i].y, std::midpoint(a.y, b.y))});
            continue;
        }
        cp::Spline spline{};
        auto& q = spline.neighbors;
        q[2] = at(i);
        q[3] = at(j);
        q[1] = cp::limit_neighbor(q[2], q[3], at(l));
        q[4] = cp::limit_neighbor(q[3], q[2], at(r));
        q[0] = l == ll ? q[1] : cp::limit_neighbor(q[1], q[2], at(ll));
        q[5] = r == rr ? q[4] : cp::limit_neighbor(q[4], q[3], at(rr));
        const auto m = cp::evaluate(spline, .5);
        const auto& a = samples[i];
        const auto& b = samples[j];
        Sample mid{m.x,
                   m.y,
                   std::midpoint(a.pressure, b.pressure),
                   std::midpoint(a.tilt_x, b.tilt_x),
                   std::midpoint(a.tilt_y, b.tilt_y),
                   a.rotation + .5 * std::remainder(b.rotation - a.rotation, 360.),
                   std::midpoint(a.time_ns, b.time_ns),
                   std::midpoint(a.width, b.width),
                   0,
                   std::midpoint(a.velocity, b.velocity),
                   std::midpoint(a.opacity, b.opacity)};
        emit(a, mid, cp::evaluate(spline, .25));
        emit(mid, b, cp::evaluate(spline, .75));
    }
    if (path.geometry.spans.empty()) {
        auto end = samples.front();
        end.x += 1. / 16;
        emit(samples.front(), end, at(0));
    }
    return path;
}
}  // namespace

brush::Graph VectorBank::curve(Id id) {
    if (!id)
        return {};
    if (auto it = curves_.find(id); it != curves_.end())
        return it->second;
    Query q(source_.db, "SELECT ControlPoints FROM BrushEffectorGraphData WHERE MainId=?");
    q.bind(1, id);
    supports(q.step());
    auto data = q.data("ControlPoints");
    Reader r(data);
    brush::Graph g;
    while (r.remaining()) {
        const auto x = r.f64(), y = r.f64();
        supports(std::isfinite(x) && std::isfinite(y));
        g.points.push_back({x, y});
    }
    return curves_.emplace(id, std::move(g)).first->second;
}
brush::Dynamics VectorBank::dynamics(const Bytes& bytes) {
    brush::Dynamics result;
    if (bytes.empty())
        return result;
    Reader r(bytes);
    result.flags = r.u32();
    auto field = [&](double& base, Graph& graph) {
        base = r.f32();
        graph = curve(r.u32());
    };
    if (result.flags & 16)
        field(result.minimum, result.pressure);
    if (result.flags & 32)
        field(result.tilt_min, result.tilt);
    if (result.flags & 64)
        field(result.speed_min, result.speed);
    if (result.flags & 128)
        result.random_min = r.f32();
    if ((result.flags & 256) && r.remaining() >= 4)
        r.f32();
    if ((result.flags & 32) && r.remaining() >= 4)
        result.tilt_max = r.f32();
    return result;
}
VectorBank::Tip VectorBank::pattern(Id id, bool tip) {
    if (!id)
        return {};
    const auto key = std::pair{id, tip};
    if (auto it = images_.find(key); it != images_.end())
        return it->second;
    Query q(source_.db, "SELECT p.Name,o.Attribute,o.BlockData FROM BrushPatternImage p "
                        "JOIN Mipmap m ON p.Mipmap=m.MainId JOIN MipmapInfo n ON m.BaseMipmapInfo=n.MainId "
                        "JOIN Offscreen o ON n.Offscreen=o.MainId WHERE p.MainId=?");
    q.bind(1, id);
    supports(q.step());
    const auto part = source_.chunks.items.find(q.text("BlockData"));
    supports(part != source_.chunks.items.end());
    auto attr = q.data("Attribute"), blocks = source_.chunks.read(part->second);
    attr.insert(attr.end(), blocks.begin(), blocks.end());
    auto mask = brush::sut::read_image_blocks(attr, tip);
    supports(bool(mask));
    return images_.emplace(key, Tip{q.text("Name"), std::move(mask)}).first->second;
}
std::shared_ptr<brush::Stroke> VectorBank::stroke(Id id, double diameter, double opacity) {
    const auto key = std::make_tuple(id, diameter, opacity);
    auto it = styles_.find(key);
    if (it == styles_.end()) {
        Query q(source_.db, "SELECT * FROM BrushStyle WHERE MainId=?");
        q.bind(1, id);
        supports(q.step());
        auto p = std::make_shared<brush::Style>();
        auto& s = *p;
        s.size = diameter;
        s.opacity = opacity;
        s.aa = int(q.integer("AntiAlias", 1));
        s.flow = q.real("FlowBase", 1.);
        s.hardness = q.real("Hardness", 1);
        s.thickness = q.real("ThicknessBase", 1);
        s.spacing = int(q.integer("AutoIntervalType", 3));
        s.interval = q.real("IntervalBase", .1);
        s.angle = q.real("RotationBase");
        s.rotation_random = q.real("RotationRandom", 1);
        s.rotation_source = unsigned(q.integer("RotationEffector"));
        s.adjust_flow = (q.integer("StyleFlag") & 4) != 0;
        s.control(Channel::Size) = dynamics(q.data("SizeEffector"));
        s.control(Channel::Opacity) = dynamics(q.data("OpacityEffector"));
        s.control(Channel::Flow) = dynamics(q.data("FlowEffector"));
        s.control(Channel::Thickness) = dynamics(q.data("ThicknessEffector"));
        s.control(Channel::Interval) = dynamics(q.data("IntervalEffector"));
        auto paper = pattern(q.integer("TexturePattern"), false);
        if (paper.mask) {
            s.paper = paper.mask;
            s.texture_strength = q.real("TextureDensityBase", 1.);
            s.texture_mode = int(q.integer("TextureComposite"));
            s.texture_scale = q.real("TextureScale", 1.);
            s.texture_angle = q.real("TextureRotate");
            s.texture_brightness = q.real("TextureBrightness");
            s.texture_contrast = q.real("TextureContrast");
            s.control(Channel::Texture) = dynamics(q.data("TextureDensityEffector"));
            s.texture_each = q.integer("TextureFlag") & 16;
        }
        if (const auto ids = q.integer("PatternStyle")) {
            Query group(source_.db, "SELECT * FROM BrushPatternStyle WHERE MainId=?");
            group.bind(1, ids);
            supports(group.step());
            s.pattern_order = unsigned(group.integer("OrderType"));
            s.mirror_x = unsigned(group.integer("Reverse"));
            s.mirror_y = unsigned(group.integer("Reverse2"));
            const auto count = group.integer("ImageNumber");
            auto bytes = group.data("ImageIndex");
            supports(count > 0 && count <= 65536 && bytes.size() == std::size_t(count) * 4);
            Reader indices(bytes);
            for (Id j = 0; j < count; ++j) {
                auto tip = pattern(indices.u32(), true);
                supports(bool(tip.mask));
                if (paper.name.empty())
                    paper.name = tip.name;
                s.tips.push_back(std::move(tip.mask));
            }
        }
        s.validate();
        it = styles_.emplace(key, std::make_pair(std::move(paper.name), std::move(p))).first;
    }
    auto out = std::make_shared<brush::Stroke>();
    out->style = it->second.second;
    out->diameter = diameter;
    out->name = it->second.first.empty() ? "@studioTools.draw" : it->second.first;
    out->sampler = brush::Sampler::Material;
    return out;
}
void VectorBank::draw(DocumentData& d, Id layer_id) {
    auto& l = source_.nodes.at(layer_id);
    if (!l.stroke)
        return;
    Query q(source_.db, "SELECT VectorData FROM VectorObjectList WHERE MainId=? AND LayerId=?");
    q.bind(1, l.stroke);
    q.bind(2, layer_id);
    supports(q.step());
    auto it = source_.chunks.items.find(q.text("VectorData"));
    supports(it != source_.chunks.items.end());
    auto bytes = source_.chunks.read(it->second);
    Reader r(bytes);
    auto& owner = d.layers.at(d.current_layer);
    std::shared_ptr<brush::InkLayer> ink;
    auto finish = [&] {
        if (ink) {
            vector_ink::update(*ink);
            owner.planes.at(owner.current_plane).ink = std::move(ink);
        }
    };
    auto use_color = [&](std::uint64_t color) {
        auto& current = owner.planes.at(owner.current_plane);
        if (ink && current.common.color != color) {
            // A CSP vector layer can change ink between strokes. Split only
            // at colour changes to keep the original drawing order intact.
            finish();
            auto child = make_plane(owner, 0x21220001, current.common.name, color);
            child.common.flags = current.common.flags;
            child.common.opacity = current.common.opacity;
            current.common.flags[2] = 0;
            owner.current_plane = int(owner.planes.size());
            owner.planes.push_back(std::move(child));
        }
        if (!ink) {
            auto& plane = owner.planes.at(owner.current_plane);
            plane.common.color = color;
            ink = std::make_shared<brush::InkLayer>();
            ink->owner = owner.common.runtime_identity;
            ink->plane = plane.common.runtime_identity;
            ink->vector = true;
            ink->base = retas::Raster(owner.common.width, owner.common.height, 32, owner.common.resolution);
        }
    };
    while (r.remaining()) {
        const auto size = r.u32();
        supports(size >= 88 && size - 4 <= r.remaining());
        Reader head(r.take(size - 4));
        const auto style_offset = head.u32();
        auto stride = head.u32();
        head.u32();
        auto n = head.u32(), encoding = head.u32();
        const auto shape = encoding & ~0x2000u;
        const bool curve = shape == 0x21 && stride >= 104;
        supports((shape == 0x81 || shape == 0x11 || (encoding & 0x2081u) == 0x2081u || curve) && stride >= 64 &&
                 n > 0 && n <= r.remaining() / stride);
        supports(style_offset >= 72 && style_offset <= size - 16);
        head.take(16);
        std::array<std::uint8_t, 3> rgb;
        for (auto& c : rgb)
            c = std::uint8_t(head.u32() >> 24);
        if (l.line_color)
            rgb = l.color;
        const auto color = 0xffff000000000000ull | (std::uint64_t(rgb[0]) * 257) |
                           ((std::uint64_t(rgb[1]) * 257) << 16) | ((std::uint64_t(rgb[2]) * 257) << 32);
        use_color(color);
        head.take(12);
        const auto opacity = head.f64();
        supports(opacity >= 0. && opacity <= 1.);
        head.take(style_offset - 72);
        const auto brush_id = head.u32();
        const auto radius = head.f64();
        supports(std::isfinite(radius) && radius > 0 && radius <= capacity::extent);
        auto line = stroke(brush_id, 2 * radius, opacity);
        auto random = line->seed = head.u32();
        line->color = Pixel::rgba8(rgb[0], rgb[1], rgb[2]);
        line->fixed_ink = true;
        std::vector<unsigned> flags;
        std::vector<VectorPoint> controls;
        for (unsigned i = 0; i < n; ++i) {
            Reader pt(r.take(stride));
            auto x = pt.f64() + l.offset_x, y = pt.f64() + l.offset_y;
            pt.take(16);
            flags.push_back(pt.u32());
            auto pressure = pt.f32(), altitude = pt.f32(), speed = pt.f32(), rotation = pt.f32();
            pt.f32();
            auto scale = pt.f32();
            const auto alpha = pt.f32();
            if (curve) {
                pt.take(24);
                auto cx = pt.f64() + l.offset_x, cy = pt.f64() + l.offset_y;
                supports(std::isfinite(cx) && std::isfinite(cy));
                controls.push_back({cx, cy});
            }
            supports(std::isfinite(x) && std::isfinite(y) && std::isfinite(speed) && std::isfinite(rotation) &&
                     std::isfinite(pressure) && std::isfinite(altitude) && std::isfinite(scale) &&
                     std::isfinite(alpha));
            const auto response = line->style->control(Channel::Size).apply(1., pressure, altitude, speed, random);
            const auto width = (flags.back() & 48u) ? 0. : scale * ((flags.back() & 0x1000) ? 1. : response);
            double tilt_x = std::clamp(90. * (1. - altitude), 0., 90.);
            double tilt_y = 0, roll = rotation;
            if (line->style->rotation_source & 16) {
                const auto angle = (270. - rotation) * std::numbers::pi / 180.;
                const auto dx = std::cos(angle), dy = -std::sin(angle);
                const auto extent = tilt_x / std::max(std::abs(dx), std::abs(dy));
                tilt_x = dx * extent;
                tilt_y = dy * extent;
                roll = 0;
            } else if (line->style->rotation_source & 32)
                roll = std::fmod(360. - std::remainder(double(rotation), 360.), 360.);
            line->samples.push_back({x, y, pressure, tilt_x, tilt_y, roll, std::uint64_t(i) * 1'000'000, width, 0,
                                     std::clamp(double(speed), 0., 1.), std::clamp(double(alpha), 0., 1.)});
        }
        auto path = std::make_shared<VectorStroke>(native_path(*line, flags, controls));
        vector_ink::insert(d, *path);
        line->path = std::move(path);
        ink->strokes.push_back(std::move(line));
    }
    finish();
}
}  // namespace retas::studio::media::clip_detail
