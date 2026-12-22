#include "retas/capacity.hpp"
#include "retas/swf_export.hpp"
#include "swf_movie.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/numeric.hpp"
#include "../canvas/overlay_lengths.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <optional>
#include <set>
namespace retas {
namespace {
using numeric_detail::binary64;
constexpr std::uint64_t max_wire = retas::capacity::section, max_output = retas::capacity::section;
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
using swf_detail::Budget;
void add(std::uint64_t& count, std::uint64_t n, std::uint64_t limit, const char* why) {
    if (count > limit || n > limit - count)
        throw std::length_error(why);
    count += n;
}
// Borrowed framing bounds all owning decode allocations. H never allocates
// sparse slots. Gradation stop links are checked globally: loading even an
// unused descriptor rewires the shared intrusive node bodies.
void prefix(const Layer& l, Budget& budget) {
    if (l.opaque || l.planes.size() > retas::capacity::count)
        throw std::invalid_argument("Unsupported SWF owner envelope");
    std::set<int> stop_nodes, linked_stops;
    std::uint64_t wire = l.specific.size(), records{}, references{};
    add(wire, 0, max_wire, "SWF source wire size overflow");
    for (const auto& p : l.planes)
        add(wire, p.specific.size(), max_wire, "SWF source wire size overflow");
    budget.step(wire * 8);
    const auto list = [&](Reader& r, std::size_t stride) {
        budget.step();
        const auto n = r.i32();
        r.require_count(n, stride, max_refs);
        add(references, std::uint64_t(n), max_refs, "SWF references overflow");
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
            add(records, 1, max_records, "SWF records overflow");
            const int identity = pool.i32();
            auto body = pool.section();
            if (kind == 9) {
                budget.step(32);
                stop_nodes.insert(identity);
            }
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
                        add(references, 1, max_refs, "SWF references overflow");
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
            case 10: {
                body.take(4);
                const auto n = body.i32();
                body.require_count(n, 4, max_refs);
                add(references, std::uint64_t(n), max_refs, "SWF references overflow");
                for (int i = 0; i < n; ++i) {
                    budget.step(32);
                    const auto id = body.i32();
                    if (id < 0 || !linked_stops.insert(id).second)
                        throw std::invalid_argument("SWF requires globally exclusive intrusive gradient stops");
                }
                list(body, 4);
                body.take(20);
                break;
            }
            default:
                break;
            }
        }
    }
    for (int id : linked_stops) {
        budget.step(32);
        if (!stop_nodes.contains(id))
            throw std::invalid_argument("SWF dead intrusive gradient stop");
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
            throw std::invalid_argument("Opaque/raster SWF vector child");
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
        throw std::invalid_argument("SWF has a dead consumed graph reference");
    return *i->second;
}
std::int32_t wrap(std::uint32_t n) {
    return std::bit_cast<std::int32_t>(n);
}
std::int32_t sum(int a, int b) {
    return wrap(std::uint32_t(a) + std::uint32_t(b));
}
std::int32_t sub(int a, int b) {
    return wrap(std::uint32_t(a) - std::uint32_t(b));
}
std::int32_t raw16(int n) {
    return wrap(std::uint32_t(n) << 4);
}
int integer(double v) {
    if (!std::isfinite(v) || v <= double(INT32_MIN) - 1 || v >= double(INT32_MAX) + 1)
        throw std::invalid_argument("SWF numeric conversion exceeds int32");
    return int(std::trunc(v));
}
unsigned width(std::initializer_list<int> values) {
    std::uint32_t maximum{};
    for (int v : values) {
        if (v == INT32_MIN)
            throw std::invalid_argument("SWF signed magnitude exceeds native bit domain");
        maximum = std::max(maximum, std::uint32_t(v < 0 ? -v : v));
    }
    return 1u + std::bit_width(maximum);
}
struct Bits {
    Budget& budget;
    Bytes bytes;
    unsigned used{};
    void bits(std::uint32_t v, unsigned n) {
        budget.step(n);
        if (n > 32)
            throw std::invalid_argument("SWF field exceeds32 bits");
        for (unsigned i = n; i; --i) {
            if (!used) {
                if (bytes.size() >= max_output)
                    throw std::length_error("SWF output size overflow");
                bytes.push_back(0);
            }
            bytes.back() |= std::uint8_t(((v >> (i - 1)) & 1) << (7 - used));
            used = (used + 1) % 8;
        }
    }
    void align() { used = 0; }
    void u8(unsigned v) {
        align();
        bits(v, 8);
    }
    void u16(unsigned v) {
        u8(v);
        u8(v >> 8);
    }
    void u32(std::uint32_t v) {
        u16(v);
        u16(v >> 16);
    }
    void append(const Bytes& b) {
        align();
        budget.step(b.size());
        if (b.size() > max_output - bytes.size())
            throw std::length_error("SWF output size overflow");
        bytes.insert(bytes.end(), b.begin(), b.end());
    }
    void rect(VectorBounds r) {
        align();
        const auto n = width({r.left, r.right, r.top, r.bottom});
        if (n > 31)
            throw std::invalid_argument("SWF RECT exceeds31 bits");
        bits(n, 5);
        for (int v : {r.left, r.right, r.top, r.bottom})
            bits(std::uint32_t(v), n);
        align();
    }
    void tag(unsigned code, const Bytes& payload) {
        u16((code << 6) | std::min<std::size_t>(payload.size(), 63));
        if (payload.size() >= 63)
            u32(std::uint32_t(payload.size()));
        append(payload);
    }
    void count(std::size_t n) {
        if (n > 32767)
            throw std::length_error("SWF shape styles exceed15 index bits");
        u8(unsigned(std::min<std::size_t>(n, 255)));
        if (n >= 255)
            u16(unsigned(n));
    }
};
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
std::uint32_t color32(std::uint64_t c) {
    return std::uint32_t((c >> 8) & 255) | std::uint32_t((c >> 24) & 255) << 8 | std::uint32_t((c >> 40) & 255) << 16 |
           std::uint32_t(c >> 56) << 24;
}
void rgba(Bits& out, std::uint32_t c) {
    for (unsigned shift : {0u, 8u, 16u, 24u})
        out.u8(c >> shift);
}
struct Point {
    int x{}, y{};
    bool operator==(const Point&) const = default;
};
struct Transform {
    int x{}, y{}, w{}, h{};
    double scale{};
    Point point(int px, int py) const {
        return {integer(binary64(double(sum(px, x)) * scale)), integer(binary64(double(sum(py, y)) * scale))};
    }
    VectorBounds bounds(VectorBounds b) const {
        const auto a = point(b.left, b.top), z = point(b.right, b.bottom);
        return {a.x, a.y, z.x, z.y};
    }
};
struct Records {
    Bits& out;
    unsigned fills{}, lines{};
    bool emitted{};
    void move(Point p, unsigned f0, unsigned f1, unsigned l, bool stroke) {
        out.bits(0, 1);
        out.bits(stroke ? 9u : 7u, 5);
        const auto n = width({p.x, p.y});
        if (n > 31)
            throw std::invalid_argument("SWF Move exceeds31 bits");
        out.bits(n, 5);
        out.bits(std::uint32_t(p.x), n);
        out.bits(std::uint32_t(p.y), n);
        if (stroke)
            out.bits(l, lines);
        else {
            out.bits(f0, fills);
            out.bits(f1, fills);
        }
    }
    void straight(Point a, Point b) {
        if (a == b)
            return;
        const int dx = sub(b.x, a.x), dy = sub(b.y, a.y);
        const auto n = std::max(2u, width({dx, dy}));
        if (n > 17)
            throw std::invalid_argument("SWF straight delta exceeds17 bits");
        out.bits(3, 2);
        out.bits(n - 2, 4);
        out.bits(dx && dy, 1);
        if (dx && dy) {
            out.bits(std::uint32_t(dx), n);
            out.bits(std::uint32_t(dy), n);
        } else {
            out.bits(!dx, 1);
            out.bits(std::uint32_t(dx ? dx : dy), n);
        }
        emitted = true;
    }
    void curve(Point a, Point q, Point b) {
        if (q == a || q == b) {
            straight(a, b);
            return;
        }
        const int dx = sub(q.x, a.x), dy = sub(q.y, a.y), ex = sub(b.x, q.x), ey = sub(b.y, q.y);
        const auto n = std::max(2u, width({dx, dy, ex, ey}));
        if (n > 17)
            throw std::invalid_argument("SWF quadratic delta exceeds17 bits");
        out.bits(2, 2);
        out.bits(n - 2, 4);
        for (int v : {dx, dy, ex, ey})
            out.bits(std::uint32_t(v), n);
        emitted = true;
    }
};
struct Walker {
    Budget& budget;
    Transform transform;
    std::map<int, const VectorVertex*> vertices;
    std::map<int, const VectorLineScale*> scales;
    std::map<int, const VectorSubcurve*> curves;
    std::map<int, const VectorModelCurve*> models;
    Walker(Budget& b, const VectorLineArchive& a, Transform t)
        : budget(b), transform(t), vertices(index(a.vertices, b)), scales(index(a.scales, b)),
          curves(index(a.subcurves, b)), models(index(a.models, b)) {}
    Point vertex(int id) {
        const auto& p = value(vertices, id, budget);
        return transform.point(p.x, p.y);
    }
    Point start(const VectorModelCurve& m, int selector) {
        if (m.subcurves.empty())
            throw std::invalid_argument("SWF consumed Model has no segment");
        const auto& s = value(curves, selector ? m.subcurves.front() : m.subcurves.back(), budget);
        return vertex(selector ? s.vertex_a : s.vertex_b);
    }
    void path(Records& out, const VectorModelCurve& m, int selector) {
        auto prior = start(m, selector);
        const auto emit = [&](int id) {
            const auto& s = value(curves, id, budget);
            const auto next = vertex(selector ? s.vertex_b : s.vertex_a);
            if (m.flags & 1)
                out.straight(prior, next);
            else
                out.curve(prior, transform.point(s.control_x, s.control_y), next);
            prior = next;
        };
        if (selector)
            for (int id : m.subcurves)
                emit(id);
        else
            for (auto i = m.subcurves.rbegin(); i != m.subcurves.rend(); ++i)
                emit(*i);
    }
    int line_width(const VectorLine& lc) {
        double h = double(std::bit_cast<float>(lc.half_width_bits));
        if (!std::isfinite(h))
            throw std::invalid_argument("SWF nonfinite line width");
        if (!(value(models, lc.members.front().model, budget).flags & 2)) {
            double total{};
            std::uint64_t n{};
            for (auto member : lc.members)
                for (int id : value(models, member.model, budget).subcurves)
                    for (int node : value(curves, id, budget).scales) {
                        const double s = double(std::bit_cast<float>(value(scales, node, budget).scale_bits));
                        if (!std::isfinite(s))
                            throw std::invalid_argument("SWF nonfinite width node");
                        total = binary64(total + s);
                        ++n;
                    }
            if (!n)
                throw std::invalid_argument("SWF variable width has no nodes");
            h = binary64(binary64(total * h) / double(n));
        }
        return integer(binary64(binary64(h + h) * transform.scale));
    }
};
Transform movie_transform(const DocumentData& d, const Layer& l, bool frame = false, bool initialize = true) {
    if (!std::isfinite(d.base.dpi) || d.base.dpi <= 0 || !std::isfinite(l.common.resolution) ||
        l.common.resolution <= 0)
        throw std::invalid_argument("SWF requires finite positive document/owner DPI");
    const auto px = [&](int id) { return overlay_detail::pixels(d.base.lengths[std::size_t(id)], d.base.dpi); };
    int left{}, top{}, right{}, bottom{};
    if (frame) {
        const int fw = px(4), fh = px(5);
        left = sub(px(2), fw / 2);
        top = sub(px(3), fh / 2);
        right = sum(left, fw);
        bottom = sum(top, fh);
    } else {
        left = px(6);
        top = px(7);
        right = sub(px(0), px(8));
        bottom = sub(px(1), px(9));
    }
    Transform t;
    t.x = raw16(sub(l.common.x, left));
    t.y = raw16(sub(l.common.y, top));
    t.scale = binary64(1440.0 / binary64(l.common.resolution * 16.0));
    if (!std::isfinite(t.scale) || t.scale <= 0)
        throw std::invalid_argument("SWF stage scale is not finite and positive");
    if (!initialize)
        return t;
    t.w = integer(binary64(double(raw16(sub(right, left))) * t.scale));
    t.h = integer(binary64(double(raw16(sub(bottom, top))) * t.scale));
    if (t.w <= 0 || t.h <= 0 || t.w > 32767 || t.h > 32767)
        throw std::invalid_argument("SWF fixed16 stage dimensions require1..32767 twips");
    return t;
}
void matrix(Bits& out, int a, int d, int b, int c, Point translation) {
    // 6877A0 always supplies both Scale and Rotate flags, even for zero terms.
    const auto s = width({a, d}), r = width({b, c}), t = width({translation.x, translation.y});
    if (s > 31 || r > 31 || t > 31)
        throw std::invalid_argument("SWF gradient MATRIX exceeds31 bits");
    out.bits(1, 1);
    out.bits(s, 5);
    out.bits(std::uint32_t(a), s);
    out.bits(std::uint32_t(d), s);
    out.bits(1, 1);
    out.bits(r, 5);
    out.bits(std::uint32_t(b), r);
    out.bits(std::uint32_t(c), r);
    out.bits(t, 5);
    out.bits(std::uint32_t(translation.x), t);
    out.bits(std::uint32_t(translation.y), t);
    out.align();
}
VectorArchiveGradation gradient_view(const Bytes& raw, Budget& budget) {
    // Consume the known descriptor without copying its unused face list or
    // opaque suffix. A bounded stop vector is the only material allocation.
    Reader r(raw);
    VectorArchiveGradation g;
    g.flags = r.u32();
    const auto n = r.i32();
    r.require_count(n, 4, 255);
    budget.step(std::uint64_t(n));
    g.stops.reserve(std::size_t(n));
    for (int i = 0; i < n; ++i)
        g.stops.push_back(r.i32());
    const auto faces = r.i32();
    r.require_count(faces, 4, max_refs);
    budget.step(std::uint64_t(faces));
    r.take(std::size_t(faces) * 4);
    g.start_x = r.i32();
    g.start_y = r.i32();
    g.end_x = r.i32();
    g.end_y = r.i32();
    g.minor_ratio_bits = r.u32();
    return g;
}
Bytes gradient(Budget& budget, Transform t, const VectorArchiveGradation& g, const std::map<int, const Bytes*>& nodes) {
    if (g.stops.size() > 255)
        throw std::length_error("SWF gradient stop count exceeds byte domain");
    Bits out{budget, {}};
    const bool linear = g.flags & 1;
    out.u8(linear ? 0x10 : 0x12);
    const int dx = sub(g.end_x, g.start_x), dy = sub(g.end_y, g.start_y);
    const auto squared = binary64(binary64(double(dx) * dx) + binary64(double(dy) * dy));
    const auto axis = binary64(binary64(std::sqrt(squared) * t.scale) * (linear ? 1.0 / 32768 : 1.0 / 16384));
    double angle;
    constexpr double degrees = double(std::bit_cast<float>(std::uint32_t(0x42652ee0)));
    const auto ax = binary64(double(g.end_x) - g.start_x), ay = binary64(double(g.end_y) - g.start_y);
    if (ax > 0) {
        angle = binary64(std::atan(binary64(ay / ax)) * degrees);
        if (angle < 0)
            angle = binary64(angle + 360);
    } else if (ax < 0)
        angle = binary64(binary64(std::atan(binary64(ay / ax)) * degrees) + 180);
    else
        angle = ay < 0 ? 270 : 90;
    const auto theta = binary64(double(float(angle)) * std::bit_cast<double>(0x3f91df46a2529d39ull));
    const auto cosine = binary64(std::cos(theta)), sine = binary64(std::sin(theta));
    const double ratio = linear ? 1.0 : double(std::bit_cast<float>(g.minor_ratio_bits));
    if (!std::isfinite(ratio))
        throw std::invalid_argument("SWF gradient ratio is nonfinite");
    const auto minor = binary64(axis * ratio);
    // Native signed wrapped midpoint is SAR1 (floor), unlike C++ division.
    const auto half = [](int n) { return int(std::int64_t(n) >= 0 ? std::int64_t(n) / 2 : (std::int64_t(n) - 1) / 2); };
    const auto origin =
        linear ? t.point(half(sum(g.start_x, g.end_x)), half(sum(g.start_y, g.end_y))) : t.point(g.start_x, g.start_y);
    const auto fixed = [](double v) { return integer(binary64(v * 65536)); };
    matrix(out, fixed(binary64(axis * cosine)), fixed(binary64(minor * cosine)), fixed(binary64(axis * sine)),
           fixed(binary64(-minor * sine)), origin);
    out.u8(unsigned(g.stops.size()));
    for (int id : g.stops) {
        Reader node(value(nodes, id, budget));
        std::array<unsigned, 4> color;
        for (auto& c : color)
            c = node.u16();
        const auto p = double(std::bit_cast<float>(node.u32()));
        out.u8(unsigned(integer(binary64(p * 255))));
        for (auto c : color)
            out.u8(c / 257);
    }
    return std::move(out.bytes);
}
struct PlaneRefs {
    bool stroke{};
    std::size_t index{};
    std::vector<int> refs;
    VectorBounds bounds;
};
Bytes shape_line(Budget& budget, Walker& walker, const PlaneRefs& plane, const std::map<int, const VectorLine*>& lines,
                 unsigned id) {
    std::vector<std::pair<int, std::uint32_t>> styles;
    std::vector<unsigned> assigned;
    std::map<std::pair<std::uint32_t, std::uint32_t>, unsigned> dedupe;
    for (int ref : plane.refs) {
        const auto& lc = value(lines, ref, budget);
        if (lc.members.empty())
            continue;
        const int w = walker.line_width(lc);
        const auto color = color32(lc.color);
        const auto key = std::pair{std::uint32_t(w), color};
        auto [i, new_style] = dedupe.emplace(key, unsigned(styles.size() + 1));
        if (new_style)
            styles.emplace_back(w, color | 0xff000000u);
        assigned.push_back(i->second);
    }
    Bits out{budget, {}};
    out.u16(id);
    out.rect(walker.transform.bounds(plane.bounds));
    out.count(0);
    out.count(styles.size());
    for (auto [w, c] : styles) {
        out.u16(unsigned(w));
        rgba(out, c);
    }
    const unsigned line_bits = std::bit_width(unsigned(styles.size()));
    out.bits(0, 4);
    out.bits(line_bits, 4);
    Records records{out, 0, line_bits};
    std::size_t cursor{};
    for (int ref : plane.refs) {
        const auto& lc = value(lines, ref, budget);
        if (lc.members.empty())
            continue;
        const auto first = lc.members.front();
        records.move(walker.start(value(walker.models, first.model, budget), first.selector), 0, 0, assigned[cursor++],
                     true);
        for (auto member : lc.members)
            walker.path(records, value(walker.models, member.model, budget), member.selector);
    }
    if (!records.emitted)
        return {};
    out.bits(0, 6);
    out.align();
    return std::move(out.bytes);
}
Bytes shape_paint(Budget& budget, Walker& walker, const PlaneRefs& plane, const VectorPaintArchive& archive,
                  const std::map<int, const VectorArchiveFace*>& faces,
                  const std::map<int, const VectorArchiveRegion*>& regions,
                  const std::map<int, const VectorArchiveLoop*>& loops, const std::map<int, std::size_t>& face_planes,
                  unsigned id) {
    const auto gradients = index(archive.gradations, budget), nodes = index(archive.gradnodes, budget);
    std::vector<Bytes> styles;
    std::map<std::uint32_t, unsigned> solids;
    std::map<int, unsigned> grad_ids, assigned;
    for (int ref : plane.refs) {
        const auto& face = value(faces, ref, budget);
        unsigned style{};
        if (face.flags & 1) {
            const auto color = color32(face.color);
            auto [i, fresh] = solids.emplace(color, unsigned(styles.size() + 1));
            if (fresh) {
                Bits fill{budget, {}};
                fill.u8(0);
                rgba(fill, color);
                styles.push_back(std::move(fill.bytes));
            }
            style = i->second;
        } else if (face.flags & 2) {
            if ((face.flags & 15) != 2)
                throw std::invalid_argument("SWF loaded unknown Face has no gradient pointer");
            auto [i, fresh] = grad_ids.emplace(face.material, unsigned(styles.size() + 1));
            if (fresh) {
                const auto g = gradient_view(value(gradients, face.material, budget), budget);
                styles.push_back(gradient(budget, walker.transform, g, nodes));
            }
            style = i->second;
        }
        if (style)
            assigned.emplace(ref, style);
    }
    Bits out{budget, {}};
    out.u16(id);
    out.rect(walker.transform.bounds(plane.bounds));
    out.count(styles.size());
    for (const auto& s : styles)
        out.append(s);
    out.count(0);
    const unsigned fill_bits = std::bit_width(unsigned(styles.size()));
    out.bits(fill_bits, 4);
    out.bits(0, 4);
    Records records{out, fill_bits, 0};
    const auto fill = [&](const VectorModelCurve& m, int side) {
        const auto lane = std::size_t(side);
        if (m.targets[lane] < 0)
            throw std::invalid_argument("SWF consumed Model has a NULL side Loop");
        int region = m.targets[lane];
        if (!m.target_kinds[lane])
            region = value(loops, region, budget).region;
        if (region < 0)
            throw std::invalid_argument("SWF consumed Loop has no Region");
        for (int ref : value(regions, region, budget).faces) {
            budget.step();
            if (ref < 0)
                throw std::invalid_argument("SWF consumed Region has a NULL Face");
            const auto owner = face_planes.find(ref);
            if (owner == face_planes.end() || owner->second != plane.index)
                continue;
            const auto& f = value(faces, ref, budget);
            if (f.flags & 4)
                return 0u;
            const auto i = assigned.find(ref);
            return i == assigned.end() ? 0u : i->second;
        }
        return 0u;
    };
    for (int ref : archive.border.models) {
        const auto& m = value(walker.models, ref, budget);
        const auto f0 = fill(m, 0), f1 = fill(m, 1);
        if (f0 == f1)
            continue;
        records.move(walker.start(m, 1), f0, f1, 0, false);
        walker.path(records, m, 1);
    }
    if (!records.emitted)
        return {};
    out.bits(0, 6);
    out.align();
    return std::move(out.bytes);
}
const Layer* selected(const DocumentData& d, Budget& budget) {
    for (const auto& l : d.layers) {
        budget.step();
        if (l.common.flags[1] && (l.family == 0x22100000 || l.family == 0x21200000))
            return &l;
    }
    return nullptr;
}
void place(Bits& movie, unsigned depth, unsigned character) {
    Bits payload{movie.budget, {}};
    payload.u8(2);
    payload.u16(depth);
    payload.u16(character);
    movie.tag(26, payload.bytes);
}
void flush(Bits& movie, unsigned& depth) {
    for (unsigned at = 1; at < depth; ++at) {
        Bits payload{movie.budget, {}};
        payload.u16(at);
        movie.tag(28, payload.bytes);
    }
    depth = 1;
}
unsigned emit_document(const Layer& layer, Transform t, Budget& budget, Bits& movie, unsigned& character,
                       unsigned& depth) {
    prefix(layer, budget);
    std::optional<VectorPaintArchive> paint_archive;
    std::optional<VectorLineArchive> line_archive;
    if (layer.family == 0x21200000)
        paint_archive = decode_vector_paint_archive(layer);
    else
        line_archive = decode_vector_line_archive(layer);
    budget.step();
    const auto& a = paint_archive ? paint_archive->base : *line_archive;
    Walker walker{budget, a, t};
    const auto lines = index(a.lines, budget);
    std::map<int, const VectorArchiveFace*> faces;
    std::map<int, const VectorArchiveRegion*> regions;
    std::map<int, const VectorArchiveLoop*> loops;
    if (paint_archive) {
        faces = index(paint_archive->faces, budget);
        regions = index(paint_archive->regions, budget);
        loops = index(paint_archive->loops, budget);
    }
    std::vector<PlaneRefs> planes;
    std::map<int, std::size_t> face_planes;
    std::set<int> owned_lines;
    for (std::size_t slot = 0; slot < layer.planes.size(); ++slot) {
        const auto& p = layer.planes[slot];
        budget.step();
        if (!line(p.family) && !paint(p.family))
            continue;
        PlaneRefs target{line(p.family), slot, {}, {}};
        if (target.stroke) {
            target.refs = vector_line_plane_topology(p).lines;
            for (int id : target.refs) {
                const auto& lc = value(lines, id, budget);
                if (!owned_lines.insert(id).second)
                    throw std::invalid_argument("SWF competing child LC ownership");
                unite(target.bounds, lc.archived_bounds);
            }
        } else {
            if (!paint_archive)
                throw std::invalid_argument("SWF Paint child needs Paint owner");
            Reader r(p.specific);
            const auto n = r.i32();
            r.require_count(n, 4, max_refs);
            for (int i = 0; i < n; ++i) {
                const int id = r.i32();
                const auto& f = value(faces, id, budget);
                if (!face_planes.emplace(id, slot).second)
                    throw std::invalid_argument("SWF competing child Face ownership");
                target.refs.push_back(id);
                unite(target.bounds, value(regions, f.region, budget).outer.archived_bounds);
            }
        }
        if (p.common.flags[1])
            planes.push_back(std::move(target));
    }
    unsigned first{};
    for (const auto& plane : planes) {
        budget.step();
        if (plane.bounds.left >= plane.bounds.right || plane.bounds.top >= plane.bounds.bottom)
            continue;
        if (character == 65535)
            throw std::length_error("SWF character IDs exhausted");
        ++character;
        const auto shape = plane.stroke ? shape_line(budget, walker, plane, lines, character)
                                        : shape_paint(budget, walker, plane, *paint_archive, faces, regions, loops,
                                                      face_planes, character);
        if (shape.empty())
            continue;
        movie.tag(32, shape);
        place(movie, depth++, character);
        if (!first)
            first = character;
    }
    return first;
}
Bytes finish_movie(Bits& movie, Transform t, unsigned fps, unsigned frames) {
    movie.tag(0, {});
    constexpr std::size_t header_size = 21;
    if (movie.bytes.size() > max_output - header_size)
        throw std::length_error("SWF file length exceeds its 32-bit field");
    movie.budget.published(header_size + movie.bytes.size());
    Bits out{movie.budget, {}};
    out.u8('F');
    out.u8('W');
    out.u8('S');
    out.u8(4);
    out.u32(std::uint32_t(header_size + movie.bytes.size()));
    out.bits(16, 5);
    for (unsigned v : {0u, unsigned(t.w), 0u, unsigned(t.h)})
        out.bits(v, 16);
    out.align();
    out.u8(0);
    out.u8(fps);
    out.u16(frames);
    out.append(movie.bytes);
    movie.budget.step();
    return std::move(out.bytes);
}
}  // namespace
bool can_export_swf(const DocumentData& d) noexcept {
    return selected(d) != nullptr;
}
Bytes encode_swf(const DocumentData& d, std::stop_token stop) {
    Budget budget{stop};
    budget.step();
    const auto* layer = selected(d, budget);
    if (!layer)
        return {};
    const auto t = movie_transform(d, *layer);
    Bits movie{budget, {}};
    movie.tag(9, Bytes{255, 255, 255});
    unsigned character{}, depth = 1;
    emit_document(*layer, t, budget, movie, character, depth);
    movie.tag(1, {});
    return finish_movie(movie, t, 12, 1);
}
swf_detail::SequenceMovie swf_detail::encode_sequence(std::size_t count, const CelLoader& load, Budget& budget) {
    budget.step();
    if (count > retas::capacity::count)
        throw std::length_error("SWF source sequence count overflow");
    Bits movie{budget, {}};
    movie.tag(9, Bytes{255, 255, 255});
    unsigned character{}, depth = 1, frames{};
    Transform stage;
    bool initialized{};
    for (std::size_t at = 0; at < count; ++at) {
        budget.step();
        const auto data = load(at);
        const auto* layer = data ? selected(*data, budget) : nullptr;
        if (!layer)
            continue;
        const auto t = movie_transform(*data, *layer, true, !initialized);
        if (!initialized) {
            stage = t;
            initialized = true;
        } else
            flush(movie, depth);
        emit_document(*layer, t, budget, movie, character, depth);
        if (frames == 65535)
            throw std::length_error("SWF sequence exceeds65535 emitted frames");
        ++frames;
        movie.tag(1, {});
    }
    if (!initialized)
        return {};
    return {finish_movie(movie, stage, 12, frames), frames};
}
Bytes swf_detail::encode_column(std::span<const ScoreCell> cells, std::uint16_t fps, const CelLoader& load,
                                Budget& budget) {
    budget.step();
    if (cells.empty() || cells.size() > 65535 || !fps || fps > 255)
        throw std::invalid_argument("SWF timeline requires1..65535 frames and1..255 FPS");
    struct Entry {
        unsigned first{}, depth{};
    };
    std::map<std::string, Entry> cache;
    Bits movie{budget, {}};
    movie.tag(9, Bytes{255, 255, 255});
    unsigned character{}, depth = 1;
    Transform stage;
    bool initialized{};
    for (std::size_t frame = 0; frame < cells.size(); ++frame) {
        budget.step();
        const auto& cell = cells[frame];
        if (cell.marker == 1) {
            const std::string label(cell.label.begin(), std::find(cell.label.begin(), cell.label.end(), 0));
            const auto found = cache.find(label);
            if (found != cache.end()) {
                flush(movie, depth);
                depth = found->second.depth;
                for (unsigned at = 1; at < depth; ++at)
                    place(movie, at, found->second.first + at - 1);
            } else {
                const auto data = load(frame);
                const auto* layer = data ? selected(*data, budget) : nullptr;
                if (!layer) {
                    flush(movie, depth);
                    cache.emplace(label, Entry{});
                } else {
                    const auto t = movie_transform(*data, *layer, true, !initialized);
                    if (!initialized) {
                        stage = t;
                        depth = 1;
                        initialized = true;
                    } else
                        flush(movie, depth);
                    const auto first = emit_document(*layer, t, budget, movie, character, depth);
                    cache.emplace(label, Entry{first, depth});
                }
            }
        } else if (cell.marker == 8)
            flush(movie, depth);
        movie.tag(1, {});
    }
    if (!initialized)
        return {};
    return finish_movie(movie, stage, fps, unsigned(cells.size()));
}
}  // namespace retas
