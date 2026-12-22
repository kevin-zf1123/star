#include "retas/capacity.hpp"
#include "retas/vector_ruler_render.hpp"
#include "retas/raster_stroke_constraints.hpp"
#include "../../vector/geometry/vector_temporary_coordinates.hpp"
#include "retas/vector_extension_archive.hpp"
#include "retas/vector_color_metadata.hpp"
#include "vector_line_projection.hpp"
#include <algorithm>
#include <map>
#include <cmath>
#include <set>
namespace retas {
namespace {
template <class T> auto index(const std::vector<VectorPoolRecord<T>>& records) {
    std::map<int, const T*> out;
    for (const auto& r : records)
        out.emplace(r.index, &r.value);
    return out;
}
template <class Map> void claim(const std::vector<int>& refs, const Map& live, std::set<int>& owned) {
    for (auto id : refs)
        if (id < 0 || !live.contains(id) || !owned.insert(id).second)
            throw FormatError(0, "Dead or competing Ruler plane intrusive member");
}
int coordinate(std::int64_t v) {
    if (v < std::numeric_limits<int>::min() || v > std::numeric_limits<int>::max())
        throw std::invalid_argument("Ruler circle bounds overflow");
    return int(v);
}
std::uint64_t ruler_wire(const Layer& layer) {
    if (layer.opaque || layer.family != 0x40004000 || layer.planes.size() > retas::capacity::count)
        throw std::invalid_argument("Unsupported Ruler render owner");
    constexpr std::uint64_t max_bytes = retas::capacity::bytes, max_work = retas::capacity::counter;
    std::uint64_t source = layer.specific.size();
    for (const auto& p : layer.planes) {
        if (p.opaque || p.raster || p.specific.size() > retas::capacity::section)
            throw std::invalid_argument("Unsupported Ruler render child");
        source += p.specific.size();
    }
    if (source > max_bytes / 16 || source > max_work / std::max<std::size_t>(layer.planes.size(), 1))
        throw std::length_error("Ruler projection wire work/storage exceeds limits");
    return source;
}
struct RulerSource {
    VectorRulerArchive archive;
    std::map<int, const VectorVertex*> vertices;
    std::map<int, const VectorSubcurve*> subcurves;
    std::map<int, const VectorModelCurve*> models;
    std::map<int, const VectorLine*> lines;
    std::map<int, const VectorArchiveRuler*> rulers;
    std::vector<VectorExtensionPlaneReferences> refs;
    explicit RulerSource(const Layer& layer)
        : archive(decode_vector_ruler_archive(layer)), vertices(index(archive.base.vertices)),
          subcurves(index(archive.base.subcurves)), models(index(archive.base.models)),
          lines(index(archive.base.lines)), rulers(index(archive.rulers)), refs(layer.planes.size()) {
        std::set<int> owned_vertices, owned_models, owned_lines, owned_rulers;
        for (std::size_t i = 0; i < layer.planes.size(); ++i) {
            const auto& p = layer.planes[i];
            auto& r = refs[i];
            if (p.family == 0x40000001)
                r = vector_extension_plane_references(p);
            else if (p.family == 0x21110001 || p.family == 0x21120001 || p.family == 0x21210001 ||
                     p.family == 0x21220001) {
                auto t = vector_line_plane_topology(p);
                r.vertices = std::move(t.vertices);
                r.models = std::move(t.models);
                r.lines = std::move(t.lines);
            } else
                throw std::invalid_argument("Unknown Ruler companion family");
            claim(r.vertices, vertices, owned_vertices);
            claim(r.models, models, owned_models);
            claim(r.lines, lines, owned_lines);
            claim(r.extensions, rulers, owned_rulers);
        }
    }
};
void append_stylos_ruler_paths(RasterStrokeConstraints& out, const Layer& layer, std::size_t layer_index,
                               ViewPoint temp_origin, std::size_t& spans, std::size_t& members) {
    if (layer.planes.empty() || layer.planes.front().family != 0x40000001u)
        return;
    (void)ruler_wire(layer);
    const RulerSource source(layer);
    const double units = layer.planes.front().common.resolution / layer.common.resolution;
    if (!std::isfinite(units) || units <= 0)
        throw std::invalid_argument("Invalid ruler resolution");
    const ViewPoint offset{coordinate(16 * (std::int64_t(layer.common.x) - int(out.owner_origin.x))),
                           coordinate(16 * (std::int64_t(layer.common.y) - int(out.owner_origin.y)))};
    const ViewPoint tracking{coordinate(16 * (std::int64_t(layer.common.x) - temp_origin.x)),
                             coordinate(16 * (std::int64_t(layer.common.y) - temp_origin.y))};
    for (std::size_t i = 0; i < layer.planes.size(); ++i) {
        if (!layer.planes[i].common.flags[1])
            continue;
        for (int id : source.refs[i].extensions) {
            const auto& ruler = *source.rulers.at(id);
            if ((ruler.flags & 4) || ruler.line < 0)
                continue;
            if (out.rulers.size() >= retas::capacity::count)
                throw std::length_error("Too many Stylos ruler paths");
            const auto& line = *source.lines.at(ruler.line);
            RasterStrokeRulerPath path;
            path.layer_index = layer_index;
            path.owner_offset = offset;
            path.tracking_offset = tracking;
            path.ruler_units = units;
            path.line.line_index = ruler.line;
            path.gate = line.archived_bounds;
            path.closed = (ruler.flags & 0x100000) != 0;
            if (line.members.size() > retas::capacity::counter - members)
                throw std::length_error("Too many Stylos ruler model references");
            members += line.members.size();
            for (const auto& member : line.members) {
                const auto& model = *source.models.at(member.model);
                const auto count = model.subcurves.size();
                if (count > retas::capacity::count - spans)
                    throw std::length_error("Too many Stylos ruler spans");
                spans += count;
                const auto& b = model.scalars;
                path.model_bounds.emplace(member.model, VectorBounds{b[4], b[5], b[6], b[7]});
                const auto first = path.line.spans.size();
                const bool reverse = member.selector == 0;
                for (std::size_t n = 0; n < count; ++n) {
                    const int sc = model.subcurves[reverse ? count - 1 - n : n];
                    const auto& sub = *source.subcurves.at(sc);
                    const auto& v = *source.vertices.at(sub.vertex_a);
                    const auto& w = *source.vertices.at(sub.vertex_b);
                    VectorLineSpan span;
                    span.model_index = member.model;
                    span.subcurve_index = sc;
                    span.linear = (model.flags & 1) != 0;
                    span.start = {double(v.x), double(v.y)};
                    span.end = {double(w.x), double(w.y)};
                    span.control = {double(sub.control_x), double(sub.control_y)};
                    path.line.spans.push_back(std::move(span));
                    path.reversed.push_back(reverse);
                    path.pick_order.push_back(first + (reverse ? count - 1 - n : n));
                }
            }
            out.rulers.push_back(std::move(path));
        }
    }
}
}  // namespace
StylosStrokeGuides capture_stylos_stroke_guides(const DocumentData& data, const GuideState& guide,
                                                const GridState& grid, SnapSettings settings,
                                                const CommonElement& owner, const NativeViewport& view) {
    const Point origin{double(owner.x), double(owner.y)};
    const auto temp = vector_temporary_detail::common(owner, data.base);
    RasterStrokeConstraints result{guide, grid, settings, data.base.dpi, double(view.zoom_units()) / 4096, origin, {}};
    if (settings.rulers) {
        std::size_t spans{}, members{};
        for (std::size_t i = 0; i < data.layers.size(); ++i) {
            const auto& layer = data.layers[i];
            if (layer.family == 0x40004000 && layer.common.flags[1])
                append_stylos_ruler_paths(result, layer, i, {temp.x, temp.y}, spans, members);
        }
    }
    return {std::move(result), view};
}
std::vector<VectorRulerPlaneGeometry> decode_vector_ruler_geometries(const Layer& layer) {
    constexpr std::uint64_t max_bytes = retas::capacity::bytes;
    const auto source = ruler_wire(layer);
    const RulerSource input(layer);
    const auto& a = input.archive;
    const auto& models = input.models;
    const auto& lines = input.lines;
    const auto& rulers = input.rulers;
    const auto& subcurves = input.subcurves;
    const auto& refs = input.refs;
    std::uint64_t spans{}, nodes{}, commands{}, storage = source * 16 + 2 * 512ull * 512 * sizeof(Pixel);
    if (storage > max_bytes)
        throw std::length_error("Ruler projected storage exceeds limits");
    const auto charge = [&](std::uint64_t& used, std::uint64_t n, std::uint64_t limit) {
        if (n > limit - used)
            throw std::length_error("Ruler projected graph exceeds aggregate limits");
        used += n;
    };
    std::vector<VectorRulerPlaneGeometry> result(layer.planes.size());
    for (std::size_t i = 0; i < layer.planes.size(); ++i) {
        auto& p = result[i];
        p.color = layer.planes[i].common.color;
        if (layer.planes[i].family != 0x40000001)
            continue;
        charge(commands, refs[i].extensions.size(), retas::capacity::count);
        charge(storage, refs[i].extensions.size() * sizeof(VectorRulerCommand), max_bytes);
        std::set<int> needed;
        for (auto id : refs[i].extensions) {
            const auto& r = *rulers.at(id);
            if (!(r.flags & 4)) {
                if (r.line < 0)
                    throw std::invalid_argument("Non-circle Ruler requires live Line");
                needed.insert(r.line);
            }
        }
        std::uint64_t plane_spans{};
        bool has_profiles = false;
        // Account for expanded copies before asking the strict Line projector
        // to allocate them. Repeated Ruler commands reuse one projected Line.
        for (auto id : needed)
            for (auto m : lines.at(id)->members) {
                const auto& model = *models.at(m.model);
                const auto& b = model.scalars;
                if (p.model_bounds.emplace(m.model, VectorBounds{b[4], b[5], b[6], b[7]}).second)
                    charge(storage, 64 + sizeof(std::pair<const int, VectorBounds>), max_bytes);
                charge(spans, model.subcurves.size(), retas::capacity::count);
                plane_spans += model.subcurves.size();
                has_profiles = has_profiles || model.crosspoints[0] >= 0 || model.crosspoints[1] >= 0;
                charge(storage, model.subcurves.size() * sizeof(VectorLineSpan), max_bytes);
                for (auto s : model.subcurves) {
                    const auto count = subcurves.at(s)->scales.size();
                    charge(nodes, count, retas::capacity::count);
                    charge(storage, count * sizeof(VectorWidthNode), max_bytes);
                }
            }
        if (has_profiles)
            charge(storage, plane_spans * sizeof(VectorSpanProfiles), max_bytes);
        const std::vector<int> selected(needed.begin(), needed.end());
        p.lines.strokes = vector_archive_detail::project_line_strokes(
            a.base, selected, vector_archive_detail::LineClosurePolicy::StoredProfiles, &p.line_profiles);
        std::map<int, int> stroke;
        for (std::size_t n = 0; n < p.lines.strokes.size(); ++n)
            stroke.emplace(p.lines.strokes[n].line_index, int(n));
        for (auto id : refs[i].extensions) {
            const auto& r = *rulers.at(id);
            VectorRulerCommand c;
            if (r.flags & 4) {
                c.center_x = r.x;
                c.center_y = r.y;
                c.radius = r.length_20;
                c.gate = {coordinate(std::int64_t(r.x) - c.radius), coordinate(std::int64_t(r.y) - c.radius),
                          coordinate(std::int64_t(r.x) + c.radius), coordinate(std::int64_t(r.y) + c.radius)};
            } else {
                c.stroke = stroke.at(r.line);
                c.gate = lines.at(r.line)->archived_bounds;
            }
            p.commands.push_back(c);
        }
    }
    if (!result.empty())
        result.front().reserved_storage = source * 16;
    return result;
}
}  // namespace retas
