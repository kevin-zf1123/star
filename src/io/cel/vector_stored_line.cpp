#include "retas/capacity.hpp"
#include "../../vector/render/vector_stored_line.hpp"
#include "retas/vector_color_metadata.hpp"
#include "vector_line_projection.hpp"
#include <algorithm>
#include <bit>
#include <map>
#include <set>
#include <stdexcept>

namespace retas::vector_render_detail {
namespace {
bool line_family(std::uint32_t f) {
    return f == 0x21110001 || f == 0x21120001 || f == 0x21210001 || f == 0x21220001;
}
std::vector<StoredLinePlane> project(const Layer& layer, const VectorLineArchive& archive, bool paint,
                                     bool encoded = false, bool ownership_verified = false, bool allow_detail = false) {
    constexpr std::uint64_t max_bytes = retas::capacity::bytes;
    std::uint64_t source = layer.specific.size();
    std::optional<std::size_t> first;
    for (std::size_t i = 0; i < layer.planes.size(); ++i) {
        const auto& p = layer.planes[i];
        // An encoded vector edit projects only line geometry. Raster detail
        // siblings have their own storage, history and preview compositor.
        if ((encoded || allow_detail) && !p.opaque && p.family == 0x11240001 && p.raster && p.raster->depth == 1)
            continue;
        if (p.opaque || p.raster || p.specific.size() > retas::capacity::section ||
            (!line_family(p.family) && !(paint && (p.family == 0x22100001 || p.family == 0x22100002))))
            throw std::invalid_argument("Unsupported stored Line sibling");
        if (line_family(p.family) && !first)
            first = i;
        source += p.specific.size();
    }
    if (source > max_bytes / 16)
        throw std::length_error("Stored Line wire storage exceeds limits");
    // Validate the entire shared graph once, even if every LC reference list
    // is empty. Per-model projection otherwise sees only consumed endpoints
    // and could miss an unrelated live Vertex claiming another SC's edge.
    vector_archive_detail::validate_stored_line_attachments(archive);
    // One complete ownership walk also validates hidden/empty siblings and
    // Paint Border/Vert topology. Retain later plane occurrence order directly.
    if (first && !encoded)
        (void)validated_vector_plane_line_references(layer, *first);
    std::uint64_t storage = source * 16, work = source - (encoded ? layer.specific.size() : 0), spans{}, nodes{},
                  commands{};
    const std::uint64_t records = archive.vertices.size() + archive.scales.size() + archive.subcurves.size() +
                                  archive.models.size() + archive.crosspoints.size() + archive.lines.size();
    const auto indexing = records * (1 + std::bit_width(records)) * 8;
    const auto charge = [](std::uint64_t& n, std::uint64_t more, std::uint64_t limit) {
        if (more > limit - n)
            throw std::length_error("Stored Line projected source exceeds limits");
        n += more;
    };
    charge(work, indexing, retas::capacity::counter);
    const vector_archive_detail::LineProjectionIndex index(archive);
    std::array<std::set<int>, 3> owned;
    const auto claim = [&](const auto& ids, const auto& live, auto& seen) {
        charge(storage, 64 * ids.size(), max_bytes);
        charge(work, ids.size() * (4 + std::bit_width(live.size()) + 2 * std::bit_width(seen.size() + ids.size())),
               retas::capacity::counter);
        for (int id : ids)
            if (!live.contains(id) || !seen.insert(id).second)
                throw FormatError(0, "Missing or shared encoded drawing plane reference");
    };
    std::vector<StoredLinePlane> result(layer.planes.size());
    for (std::size_t i = 0; i < result.size(); ++i) {
        auto& p = result[i];
        p.color = layer.planes[i].common.color;
        if (!line_family(layer.planes[i].family))
            continue;
        std::vector<int> refs;
        if (encoded && !ownership_verified) {
            auto topology = vector_line_plane_topology(layer.planes[i]);
            claim(topology.vertices, index.vertices, owned[0]);
            claim(topology.models, index.models, owned[1]);
            claim(topology.lines, index.lines, owned[2]);
            refs = std::move(topology.lines);
        } else
            refs = vector_line_plane_references(layer.planes[i]);
        if (refs.empty())
            continue;
        charge(commands, refs.size(), retas::capacity::count);
        charge(storage, refs.size() * (sizeof(VectorLineStroke) + sizeof(VectorBounds)), max_bytes);
        std::uint64_t plane_spans{};
        bool has_profiles = false;
        for (auto id : refs) {
            const auto& line = *index.lines.at(id);
            p.line_bounds.push_back(line.archived_bounds);
            for (const auto& member : line.members) {
                const auto& model = *index.models.at(member.model);
                const auto& b = model.scalars;
                if (p.model_bounds.emplace(member.model, VectorBounds{b[4], b[5], b[6], b[7]}).second)
                    charge(storage, 64 + sizeof(std::pair<const int, VectorBounds>), max_bytes);
                charge(spans, model.subcurves.size(), retas::capacity::count);
                plane_spans += model.subcurves.size();
                charge(storage, model.subcurves.size() * sizeof(VectorLineSpan), max_bytes);
                has_profiles = has_profiles || model.crosspoints[0] >= 0 || model.crosspoints[1] >= 0;
                for (auto sub : model.subcurves) {
                    const auto count = index.subcurves.at(sub)->scales.size();
                    charge(nodes, count, retas::capacity::count);
                    charge(storage, count * sizeof(VectorWidthNode), max_bytes);
                }
            }
        }
        if (has_profiles)
            charge(storage, plane_spans * sizeof(VectorSpanProfiles), max_bytes);
        p.lines.strokes = index.strokes(refs, vector_archive_detail::LineClosurePolicy::NativeStored, &p.line_profiles);
    }
    if (!result.empty()) {
        result.front().reserved_storage = source * 16;
        result.front().reserved_work = work;
    }
    return result;
}
}  // namespace
std::vector<StoredLinePlane> decode_stored_line_planes(const Layer& layer) {
    if (layer.opaque || (layer.family != 0x22100000 && layer.family != 0x24400000 && layer.family != 0x20000200) ||
        layer.planes.size() > retas::capacity::count)
        throw std::invalid_argument("Unsupported stored Line owner");
    return project(layer, decode_vector_line_archive(layer), false);
}
std::vector<StoredLinePlane> decode_drawing_output_planes(const Layer& layer) {
    if (layer.opaque || (layer.family != 0x22100000 && layer.family != 0x24400000) ||
        layer.planes.size() > retas::capacity::count)
        throw std::invalid_argument("Unsupported drawing output owner");
    return project(layer, decode_vector_line_archive(layer), false, false, false, true);
}
std::vector<StoredLinePlane> project_encoded_drawing(const Layer& layer, const VectorLineArchive& archive,
                                                     bool ownership_checked) {
    if (layer.opaque || (layer.family != 0x22100000 && layer.family != 0x24400000) ||
        layer.planes.size() > retas::capacity::count)
        throw std::invalid_argument("Unsupported verified drawing owner");
    return project(layer, archive, false, true, ownership_checked);
}
std::vector<StoredLinePlane> project_stored_paint_lines(const Layer& layer, const VectorLineArchive& archive) {
    if (layer.opaque || (layer.family != 0x21200000 && layer.family != 0x20800000) ||
        layer.planes.size() > retas::capacity::count)
        throw std::invalid_argument("Unsupported stored Paint owner");
    return project(layer, archive, true);
}
}  // namespace retas::vector_render_detail
