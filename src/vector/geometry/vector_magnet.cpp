#include "retas/capacity.hpp"
#include "retas/vector_magnet.hpp"
#include "vector_curve_query.hpp"
#include "../../tools/vector/stylos_pen_magnet.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/vector_color_metadata.hpp"
#include <algorithm>
#include <map>
namespace retas {
namespace {
using P = VectorFaceVertex;
using namespace vector_probe_detail;
bool near(VectorBounds b, P p, int r) {
    return std::int64_t(b.left) - r <= p.x && std::int64_t(b.right) + r > p.x && std::int64_t(b.top) - r <= p.y &&
           std::int64_t(b.bottom) + r > p.y;
}
std::int64_t squared(P a, P b) {
    const auto x = std::int64_t(a.x) - b.x, y = std::int64_t(a.y) - b.y;
    if (std::abs(x) > INT32_MAX || std::abs(y) > INT32_MAX)
        return INT64_MAX;
    return x * x + y * y;
}
template <class T> const T& get(const std::map<int, const T*>& values, int id) {
    const auto it = values.find(id);
    if (it == values.end())
        throw std::invalid_argument("Magnet references missing vector geometry");
    return *it->second;
}
VectorBounds hull(const Curve& c) {
    const auto lo_x = std::min(c.start.x, c.end.x), lo_y = std::min(c.start.y, c.end.y),
               hi_x = std::max(c.start.x, c.end.x), hi_y = std::max(c.start.y, c.end.y);
    const auto right = c.linear ? hi_x : std::max(hi_x, c.control.x),
               bottom = c.linear ? hi_y : std::max(hi_y, c.control.y);
    if (right == INT32_MAX || bottom == INT32_MAX)
        throw std::invalid_argument("Magnet hull exceeds signed32");
    return {c.linear ? lo_x : std::min(lo_x, c.control.x), c.linear ? lo_y : std::min(lo_y, c.control.y), right + 1,
            bottom + 1};
}
struct Hit {
    int line;
    P point;
};
enum class Search { Body, Endpoints, EndpointsThenBody };
struct MagnetIndex {
    VectorLineArchive archive;
    Graph graph;
    std::map<int, const VectorLine*> by_id;
    std::vector<int> lines;
    MagnetIndex(const Layer& source, Budget budget)
        : archive((source.family == 0x21200000 || source.family == 0x20800000)
                      ? decode_vector_paint_archive(source).base
                      : decode_vector_line_archive(source)),
          graph(archive, budget) {
        for (const auto& r : archive.lines) {
            budget.charge();
            by_id.emplace(r.index, &r.value);
        }
        for (const auto& plane : source.planes) {
            if (!plane.common.flags[1])
                continue;
            if (plane.family != 0x21210001 && plane.family != 0x21220001 && plane.family != 0x21110001 &&
                plane.family != 0x21120001)
                continue;
            for (int id : vector_line_plane_references(plane)) {
                budget.charge();
                (void)get(by_id, id);
                lines.push_back(id);
            }
        }
    }
    std::optional<Hit> find(P query, int radius, Search mode, std::optional<int> locked, Budget budget,
                            StylosInputPlatform platform = StylosInputPlatform::Win32) const {
        std::int64_t best = std::int64_t(radius) * radius;
        std::optional<Hit> result;
        if (mode != Search::Body) {
            for (int id : lines) {
                budget.charge();
                const auto& line = get(by_id, id);
                if (line.members.empty() || !near(line.archived_bounds, query, radius))
                    continue;
                for (bool tail : {false, true}) {
                    const auto member = tail ? line.members.back() : line.members.front();
                    const auto& model = get(graph.models, member.model);
                    if (model.subcurves.empty())
                        throw std::invalid_argument("Magnet endpoint has no subcurve");
                    const bool last = tail ? (member.selector != 0) : (member.selector == 0);
                    const auto& sub = get(graph.subcurves, last ? model.subcurves.back() : model.subcurves.front());
                    const auto& vertex = get(graph.vertices, last ? sub.vertex_b : sub.vertex_a);
                    const P point{vertex.x, vertex.y};
                    const auto distance = squared(query, point);
                    if (distance < best) {
                        best = distance;
                        result = Hit{id, point};
                    }
                }
            }
        }
        if (result || mode == Search::Endpoints)
            return result;
        const auto body = [&](int line_id) {
            budget.charge();
            const auto& line = get(by_id, line_id);
            if (!near(line.archived_bounds, query, radius))
                return;
            for (const auto member : line.members) {
                budget.charge();
                const auto& model = get(graph.models, member.model);
                const auto& b = model.scalars;
                if (!near({b[0], b[1], b[2], b[3]}, query, radius))
                    continue;
                for (int id : model.subcurves) {
                    budget.charge(128);
                    const auto curve = graph.curve(model, get(graph.subcurves, id), budget);
                    if (!near(hull(curve), query, radius))
                        continue;
                    const auto point = vector_query_detail::nearest(curve, query, budget, platform).point;
                    const auto distance = squared(query, point);
                    if (distance <= best) {
                        best = distance;
                        result = Hit{line_id, point};
                    }
                }
            }
        };
        if (locked)
            body(*locked);
        else
            for (int id : lines)
                body(id);
        return result;
    }
};
int radius_for_power(int power) {
    return power == 1 ? 32 : power == 2 ? 48 : power == 3 ? 80 : 0;
}
void check_wire(const Layer& layer) {
    if (layer.planes.size() > retas::capacity::count || layer.specific.size() > retas::capacity::section)
        throw std::length_error("Magnet source exceeds limits");
    std::uint64_t wire = layer.specific.size();
    for (const auto& p : layer.planes) {
        wire += p.specific.size();
        if (wire > retas::capacity::section)
            throw std::length_error("Magnet source exceeds limits");
    }
}
}  // namespace
std::optional<VectorFaceVertex> vector_magnet(const Layer& layer, P query, std::int32_t power, std::stop_token stop) {
    return vector_magnet(layer, query, power, stop, StylosInputPlatform::Win32);
}
std::optional<VectorFaceVertex> vector_magnet(const Layer& layer, P query, std::int32_t power, std::stop_token stop,
                                              StylosInputPlatform platform) {
    if (stop.stop_requested())
        throw std::runtime_error("Magnet cancelled");
    const int radius = radius_for_power(power);
    if (!radius || !(layer.family & 0x20000000u))
        return {};
    check_wire(layer);
    std::uint64_t work{};
    Budget budget{work, stop};
    MagnetIndex index(layer, budget);
    const auto hit = index.find(query, radius, Search::EndpointsThenBody, {}, budget, platform);
    return hit ? std::optional{hit->point} : std::nullopt;
}
namespace vector_brush_detail {
namespace {
Layer magnet_snapshot(const Layer& layer) {
    Layer source;
    check_wire(layer);
    // Keep the native geometry and child order stable until the stroke ends.
    // Decode the snapshot only when the first magnetic query is actually used.
    source.family = layer.family;
    source.specific = layer.specific;
    source.planes.reserve(layer.planes.size());
    for (const auto& p : layer.planes) {
        Plane child;
        child.family = p.family;
        child.opaque = p.opaque;
        child.common.flags = p.common.flags;
        child.specific = p.specific;
        source.planes.push_back(std::move(child));
    }
    return source;
}
}  // namespace
struct LineMagnet::Index : MagnetIndex {
    using MagnetIndex::MagnetIndex;
};
LineMagnet::LineMagnet(const Layer& source, int power, StylosInputPlatform platform)
    : radius_((source.family & 0x20000000u) ? radius_for_power(power) : 0), platform_(platform) {
    if (radius_)
        source_ = magnet_snapshot(source);
}
LineMagnet::~LineMagnet() = default;
std::optional<P> LineMagnet::find(P point, std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("Magnet cancelled");
    if (!radius_)
        return {};
    std::uint64_t work{};
    Budget budget{work, stop};
    if (!index_)
        index_ = std::make_unique<Index>(source_, budget);
    const auto hit = index_->find(point, radius_, Search::EndpointsThenBody, {}, budget, platform_);
    return hit ? std::optional{hit->point} : std::nullopt;
}
struct PenMagnet::Index : MagnetIndex {
    using MagnetIndex::MagnetIndex;
};
PenMagnet::PenMagnet(const Layer& layer, bool enabled, int radius, StylosInputPlatform platform)
    : enabled_(enabled), platform_(platform), radius_(radius) {
    source_ = magnet_snapshot(layer);
}
PenMagnet::~PenMagnet() = default;
P PenMagnet::query(P point, bool press, Budget budget) {
    if (!index_) {
        index_ = std::make_unique<Index>(source_, budget);
        Bytes{}.swap(source_.specific);
        source_.planes.clear();
    }
    const bool body = press || locked_.has_value();
    const auto hit = index_->find(point, body ? radius_ : radius_ / 4, body ? Search::Body : Search::Endpoints, locked_,
                                  budget, platform_);
    if (hit) {
        locked_ = hit->line;
        return hit->point;
    }
    return point;
}
P PenMagnet::press(P point, Budget budget) {
    locked_.reset();
    return enabled_ ? query(point, true, budget) : point;
}
P PenMagnet::move(P point, bool shift, Budget budget) {
    return enabled_ != shift ? query(point, false, budget) : point;
}
}  // namespace vector_brush_detail
}  // namespace retas
