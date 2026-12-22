#include "retas/capacity.hpp"
#include "retas/eps_export.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/numeric.hpp"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <map>
#include <optional>
#include <set>

namespace retas {
namespace {
using numeric_detail::binary64;
constexpr std::uint64_t max_wire = retas::capacity::section, max_output = retas::capacity::section,
                        max_work = retas::capacity::counter;
constexpr std::uint64_t max_records = retas::capacity::count, max_refs = retas::capacity::count;
bool line(unsigned f) {
    return f == 0x21110001 || f == 0x21120001 || f == 0x21210001 || f == 0x21220001;
}
bool paint(unsigned f) {
    return f == 0x22100001 || f == 0x22100002;
}
const Layer* selected(const DocumentData& d) {
    for (const auto& l : d.layers)
        if (l.common.flags[1] && (l.family == 0x22100000 || l.family == 0x21200000))
            return &l;
    return nullptr;
}
struct Budget {
    std::stop_token stop;
    std::uint64_t work{};
    void step(std::uint64_t n = 1) {
        if (stop.stop_requested())
            throw std::runtime_error("EPS export cancelled");
        if (n > max_work - work)
            throw std::length_error("EPS work overflow");
        work += n;
    }
};
void add(std::uint64_t& count, std::uint64_t n, std::uint64_t limit, const char* why) {
    if (count > limit || n > limit - count)
        throw std::length_error(why);
    count += n;
}
// Borrowed framing bounds all owning decode allocations. H never allocates
// sparse slots; material payloads stay raw and are not expanded by EPS.
void prefix(const Layer& l, Budget& budget) {
    if (l.opaque || l.planes.size() > retas::capacity::count)
        throw std::invalid_argument("Unsupported EPS owner envelope");
    std::uint64_t wire = l.specific.size(), records{}, references{};
    add(wire, 0, max_wire, "EPS source wire size overflow");
    for (const auto& p : l.planes)
        add(wire, p.specific.size(), max_wire, "EPS source wire size overflow");
    budget.step(wire * 8);
    const auto list = [&](Reader& r, std::size_t stride) {
        budget.step();
        const auto n = r.i32();
        r.require_count(n, stride, max_refs);
        add(references, std::uint64_t(n), max_refs, "EPS references overflow");
        r.take(std::size_t(n) * stride);
    };
    Reader outer(l.specific);
    std::optional<Reader> base, face;
    if (l.family == 0x21200000) {
        auto core = outer.section();
        core.section();
        core.section();
        base = core.section();
        face = core.section();
    } else {
        outer.section();
        base = outer.section();
    }
    for (unsigned kind = 0; kind < (face ? 12u : 6u); ++kind) {
        auto pool = kind < 6 ? base->section() : face->section();
        while (pool.remaining()) {
            budget.step();
            add(records, 1, max_records, "EPS records overflow");
            pool.i32();
            auto body = pool.section();
            switch (kind) {
            case 0:
                body.take(8);
                list(body, 4);
                break;
            case 2:
                body.take(20);
                list(body, 4);
                break;
            case 3:
                list(body, 4);
                body.take(56);
                for (int lane = 0; lane < 2; ++lane)
                    if (body.i32() >= 0)
                        add(references, 1, max_refs, "EPS references overflow");
                break;
            case 5:
            case 6:
                list(body, 8);
                break;
            case 7: {
                auto loop = body.section();
                list(loop, 8);
                list(body, 4);
                list(body, 4);
                break;
            }
            default:
                break;
            }
        }
    }
    if (face) {
        auto border = outer.section();
        border.section();
        auto specific = border.section();
        auto topology = specific.section();
        list(topology, 4);
        list(topology, 4);
        list(specific, 4);
    }
    for (const auto& p : l.planes) {
        budget.step();
        if (!line(p.family) && !paint(p.family))
            continue;
        if (p.opaque || p.raster)
            throw std::invalid_argument("Opaque/raster EPS vector child");
        Reader r(p.specific);
        if (paint(p.family)) {
            for (int lane = 0; lane < 3; ++lane)
                list(r, 4);
        } else if (p.family == 0x21110001 || p.family == 0x21120001)
            list(r, 4);
        else {
            auto topology = r.section();
            list(topology, 4);
            list(topology, 4);
            auto lines = r.section();
            list(lines, 4);
        }
    }
}
template <class T> auto index(const std::vector<VectorPoolRecord<T>>& records, Budget& b) {
    std::map<int, const T*> out;
    for (const auto& r : records) {
        b.step(32);
        out.emplace(r.index, &r.value);
    }
    return out;
}
template <class T> const T& value(const std::map<int, const T*>& records, int id, Budget& b) {
    b.step(32);
    const auto i = records.find(id);
    if (i == records.end())
        throw std::invalid_argument("EPS has a dead consumed graph reference");
    return *i->second;
}
std::int32_t wrap(std::uint32_t n) {
    return std::bit_cast<std::int32_t>(n);
}
std::int32_t sum(std::int32_t a, std::int32_t b) {
    return wrap(std::uint32_t(a) + std::uint32_t(b));
}
std::int32_t sub(std::int32_t a, std::int32_t b) {
    return wrap(std::uint32_t(a) - std::uint32_t(b));
}
void unite(VectorBounds& a, VectorBounds b) {
    if (b.left >= b.right || b.top >= b.bottom)
        return;
    if (a.left >= a.right || a.top >= a.bottom)
        a = b;
    else {
        a.left = std::min(a.left, b.left);
        a.top = std::min(a.top, b.top);
        a.right = std::max(a.right, b.right);
        a.bottom = std::max(a.bottom, b.bottom);
    }
}
struct Output {
    Budget& budget;
    Bytes bytes;
    void text(std::string_view s) {
        budget.step(s.size());
        if (s.size() > max_output - bytes.size())
            throw std::length_error("EPS output size overflow");
        bytes.insert(bytes.end(), s.begin(), s.end());
    }
    void number(double v) {
        if (!std::isfinite(v))
            throw std::invalid_argument("EPS requires finite output numbers");
        char buffer[384];
        const auto r = std::to_chars(buffer, buffer + sizeof(buffer), v, std::chars_format::fixed, 3);
        if (r.ec != std::errc{})
            throw std::overflow_error("EPS number formatting overflow");
        text({buffer, std::size_t(r.ptr - buffer)});
    }
    void numbers(std::initializer_list<double> values, std::string_view op) {
        for (double v : values) {
            number(v);
            text(" ");
        }
        text(op);
        text("\n");
    }
};
struct Walker {
    Budget& budget;
    Output& out;
    const VectorLineArchive& archive;
    std::map<int, const VectorVertex*> vertices;
    std::map<int, const VectorLineScale*> scales;
    std::map<int, const VectorSubcurve*> curves;
    std::map<int, const VectorModelCurve*> models;
    VectorBounds page;
    std::int32_t sx{}, sy{};
    double scale{};
    Walker(Budget& b, Output& o, const VectorLineArchive& a, VectorBounds p, int x, int y, double factor)
        : budget(b), out(o), archive(a), vertices(index(a.vertices, b)), scales(index(a.scales, b)),
          curves(index(a.subcurves, b)), models(index(a.models, b)), page(p), sx(x), sy(y), scale(factor) {}
    VectorPoint integer(const VectorVertex& p) {
        return {binary64(double(sum(sx, p.x)) * scale),
                binary64(double(sum(sub(sub(page.bottom, sy), p.y), page.top)) * scale)};
    }
    VectorPoint control(VectorPoint p) {
        return {
            binary64(binary64(double(sx) + p.x) * scale),
            binary64(binary64(binary64(double(page.bottom) - binary64(double(sy) + p.y)) + double(page.top)) * scale)};
    }
    VectorPoint cubic(const VectorVertex& p, const VectorSubcurve& sc) {
        constexpr double third = std::bit_cast<double>(0x3fd5555555555555ull);
        return {binary64(double(wrap(std::uint32_t(p.x) + 2u * std::uint32_t(sc.control_x))) * third),
                binary64(double(wrap(std::uint32_t(p.y) + 2u * std::uint32_t(sc.control_y))) * third)};
    }
    void color(std::uint64_t c) {
        constexpr double reciprocal = std::bit_cast<double>(0x3ef0001000100010ull);
        out.numbers({binary64(double(c & 65535) * reciprocal), binary64(double((c >> 16) & 65535) * reciprocal),
                     binary64(double((c >> 32) & 65535) * reciprocal)},
                    "setrgbcolor");
    }
    void path(const std::vector<VectorLineMember>& members) {
        if (members.empty())
            return;
        const auto first = members.front();
        const auto& m = value(models, first.model, budget);
        if (m.subcurves.empty())
            throw std::invalid_argument("EPS first Model has no segment");
        const auto& sc = value(curves, first.selector ? m.subcurves.front() : m.subcurves.back(), budget);
        const auto start = integer(value(vertices, first.selector ? sc.vertex_a : sc.vertex_b, budget));
        out.numbers({start.x, start.y}, "moveto");
        for (auto member : members) {
            const auto& model = value(models, member.model, budget);
            const auto emit = [&](int id) {
                const auto& s = value(curves, id, budget);
                const auto endpoint = integer(value(vertices, member.selector ? s.vertex_b : s.vertex_a, budget));
                if (model.flags & 1)
                    out.numbers({endpoint.x, endpoint.y}, "lineto");
                else {
                    const auto& a = value(vertices, s.vertex_a, budget);
                    const auto& b = value(vertices, s.vertex_b, budget);
                    auto c1 = control(cubic(a, s)), c2 = control(cubic(b, s));
                    if (!member.selector)
                        std::swap(c1, c2);
                    out.numbers({c1.x, c1.y, c2.x, c2.y, endpoint.x, endpoint.y}, "curveto");
                }
            };
            if (member.selector)
                for (int id : model.subcurves)
                    emit(id);
            else
                for (auto i = model.subcurves.rbegin(); i != model.subcurves.rend(); ++i)
                    emit(*i);
        }
    }
    void stroke(const VectorLine& line) {
        if (!line.members.empty()) {
            color(line.color);
            const auto h = double(std::bit_cast<float>(line.half_width_bits));
            if (!std::isfinite(h))
                throw std::invalid_argument("EPS has a nonfinite stored width");
            double half = h;
            if (!(value(models, line.members.front().model, budget).flags & 2)) {
                double total{};
                std::uint64_t count{};
                for (auto member : line.members)
                    for (int id : value(models, member.model, budget).subcurves)
                        for (int node : value(curves, id, budget).scales) {
                            const auto s = double(std::bit_cast<float>(value(scales, node, budget).scale_bits));
                            if (!std::isfinite(s))
                                throw std::invalid_argument("EPS has a nonfinite width node");
                            total = binary64(total + s);
                            ++count;
                        }
                if (!count)
                    throw std::invalid_argument("EPS variable width has no width nodes");
                half = binary64(binary64(total * h) / double(count));
            }
            out.numbers({binary64(binary64(half + half) * scale)}, "setlinewidth");
            path(line.members);
        }
        out.text("stroke\n\n");
    }
};
}  // namespace
bool can_export_eps(const DocumentData& d) noexcept {
    return selected(d) != nullptr;
}
Bytes encode_eps(const DocumentData& d, std::stop_token stop) {
    Budget budget{stop};
    budget.step();
    const Layer* layer{};
    for (const auto& l : d.layers) {
        budget.step();
        if (l.common.flags[1] && (l.family == 0x22100000 || l.family == 0x21200000)) {
            layer = &l;
            break;
        }
    }
    if (!layer)
        return {};
    prefix(*layer, budget);
    std::optional<VectorPaintArchive> face;
    std::optional<VectorLineArchive> base;
    if (layer->family == 0x21200000)
        face = decode_vector_paint_archive(*layer);
    else
        base = decode_vector_line_archive(*layer);
    budget.step();
    const auto& a = face ? face->base : *base;
    const auto lines = index(a.lines, budget);
    std::map<int, const VectorArchiveFace*> faces;
    std::map<int, const VectorArchiveRegion*> regions;
    std::map<int, const VectorArchiveLoop*> loops;
    if (face) {
        faces = index(face->faces, budget);
        regions = index(face->regions, budget);
        loops = index(face->loops, budget);
    }
    struct Plane {
        bool line;
        std::vector<int> refs;
    };
    std::vector<Plane> planes;
    VectorBounds page;
    std::set<int> owned_lines, owned_faces;
    for (const auto& p : layer->planes) {
        budget.step();
        if (line(p.family)) {
            auto topology = vector_line_plane_topology(p);
            for (int id : topology.lines) {
                value(lines, id, budget);
                if (!owned_lines.insert(id).second)
                    throw std::invalid_argument("EPS has competing child LC ownership");
            }
            if (!p.common.flags[1])
                continue;
            for (int id : topology.lines)
                unite(page, value(lines, id, budget).archived_bounds);
            planes.push_back({true, std::move(topology.lines)});
        } else if (paint(p.family)) {
            if (!face)
                throw std::invalid_argument("EPS Paint child requires a Paint owner");
            Reader r(p.specific);
            const auto count = r.i32();
            r.require_count(count, 4, max_refs);
            std::vector<int> refs;
            refs.reserve(std::size_t(count));
            for (int i = 0; i < count; ++i) {
                const auto id = r.i32();
                const auto& f = value(faces, id, budget);
                if (!owned_faces.insert(id).second)
                    throw std::invalid_argument("EPS has competing child Face ownership");
                if (p.common.flags[1]) {
                    unite(page, value(regions, f.region, budget).outer.archived_bounds);
                    refs.push_back(id);
                }
            }
            if (p.common.flags[1])
                planes.push_back({false, std::move(refs)});
        }
    }
    std::int32_t sx{}, sy{};
    if (page.left < 0) {
        sx = sub(0, page.left);
        page.left = 0;
        page.right = sum(page.right, sx);
    }
    if (page.top < 0) {
        sy = sub(0, page.top);
        page.top = 0;
        page.bottom = sum(page.bottom, sy);
    }
    if (page.left >= page.right || page.top >= page.bottom)
        return {};
    const auto dpi = layer->common.resolution;
    if (!std::isfinite(dpi) || dpi <= 0)
        throw std::invalid_argument("EPS requires finite positive owner DPI");
    const auto scale = binary64(72.0 / binary64(dpi * 16.0));
    if (!std::isfinite(scale) || scale <= 0)
        throw std::invalid_argument("EPS point scale is not finite and positive");
    Output out{budget, {}};
    Walker walker{budget, out, a, page, sx, sy, scale};
    out.text("%!PS-Adobe-3.0 EPSF-3.0\n%Creator: PaintMan\n\n%%BoundingBox: ");
    out.number(binary64(double(page.left) * scale));
    out.text(" ");
    out.number(binary64(double(page.top) * scale));
    out.text(" ");
    out.number(binary64(double(page.right) * scale));
    out.text(" ");
    out.number(binary64(double(page.bottom) * scale));
    out.text("\n\n");
    for (const auto& p : planes) {
        for (int id : p.refs) {
            budget.step();
            if (p.line)
                walker.stroke(value(lines, id, budget));
            else {
                const auto& f = value(faces, id, budget);
                if (f.flags & 1) {
                    walker.color(f.color);
                    const auto& region = value(regions, f.region, budget);
                    if (!region.outer.members.empty()) {
                        walker.path(region.outer.members);
                        out.text("closepath\n");
                        for (int hole : region.holes) {
                            const auto& loop = value(loops, hole, budget);
                            if (!loop.members.empty()) {
                                walker.path(loop.members);
                                out.text("closepath\n");
                            }
                        }
                    }
                }
                out.text("fill\n\n");
            }
        }
    }
    out.text("%%EOF\n");
    budget.step();
    return std::move(out.bytes);
}
}  // namespace retas
