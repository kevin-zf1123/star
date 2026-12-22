#include "retas/capacity.hpp"
#include "vector_polyline_paint.hpp"
#include "vector_polyline_outline.hpp"
#include "vector_tool_output_admission.hpp"
#include "edit/vector_line_paint_convert.hpp"
#include "edit/vector_fill_boundary.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../document/modal_document_guard.hpp"

namespace retas::vector_polyline_detail {
namespace {
using namespace vector_graph_detail;
using vector_boundary_detail::Integrator;
template <class T> const T& read(const std::vector<VectorPoolRecord<T>>& p, int id) {
    const auto i = std::ranges::find(p, id, &VectorPoolRecord<T>::index);
    if (i == p.end())
        throw std::invalid_argument("PLLN scratch reference is not live");
    return i->value;
}
void refs(Writer& w, const std::vector<int>& ids) {
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
}
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("PLLN vector fill cancelled");
}
bool line_tag(unsigned tag) {
    return tag == 0x21110001 || tag == 0x21120001;
}
bool face_tag(unsigned tag) {
    return tag == 0x22100001 || tag == 0x22100002;
}
std::uint64_t record_count(const VectorPaintArchive& a) {
    return a.base.vertices.size() + a.base.scales.size() + a.base.subcurves.size() + a.base.models.size() +
           a.base.crosspoints.size() + a.base.lines.size() + a.loops.size() + a.regions.size() + a.faces.size() +
           a.gradnodes.size() + a.gradations.size() + a.textures.size();
}
std::uint64_t reference_count(const VectorPaintArchive& a, const Layer& l) {
    std::uint64_t n = a.border.vertices.size() + a.border.models.size() + a.border.regions.size();
    for (const auto& v : a.base.vertices)
        n += v.value.subcurves.size();
    for (const auto& s : a.base.subcurves)
        n += s.value.scales.size();
    for (const auto& m : a.base.models) {
        n += m.value.subcurves.size();
        for (int cp : m.value.crosspoints)
            n += cp >= 0;
    }
    for (const auto& lc : a.base.lines)
        n += lc.value.members.size();
    for (const auto& r : a.regions)
        n += r.value.outer.members.size() + r.value.holes.size() + r.value.faces.size();
    for (const auto& loop : a.loops)
        n += loop.value.members.size();
    for (const auto& p : l.planes) {
        if (line_tag(p.family))
            n += vector_line_plane_references(p).size();
        else if (face_tag(p.family)) {
            vector_material_detail::PaintLists lists(p);
            for (const auto& ids : lists.ids)
                n += ids.size();
        }
    }
    return n;
}
struct Counters {
    std::uint64_t wire{}, nodes{}, references{};
};
Counters counts(const VectorPaintArchive& a, const Layer& l) {
    Counters c{l.specific.size(), record_count(a), reference_count(a, l)};
    for (const auto& p : l.planes)
        charge(c.wire, p.specific.size(), retas::capacity::section, "PLLN vector input wire limit");
    if (c.wire > retas::capacity::section || c.nodes > retas::capacity::count || c.references > retas::capacity::count)
        throw std::length_error("PLLN vector graph budget exceeded");
    return c;
}
void admit_metadata(const Layer& l, std::uint64_t& memory, std::uint64_t& work) {
    // Admission precedes every whole-owner clone, codec parse and sibling
    // ownership walk. In particular an opaque suffix must not be copied just
    // to discover that its serialized graph exceeds the edit budget.
    std::uint64_t wire{};
    charge(wire, l.specific.size(), retas::capacity::section, "PLLN vector input wire limit");
    std::uint64_t metadata = sizeof(Layer) + l.common.name.size() + l.common.suffix.size() + l.suffix.size() +
                             l.plane_suffix.size() + l.opaque_record.size();
    for (const auto& p : l.planes) {
        charge(wire, p.specific.size(), retas::capacity::section, "PLLN vector input wire limit");
        charge(metadata,
               sizeof(Plane) + p.common.name.size() + p.common.suffix.size() + p.suffix.size() + p.opaque_record.size(),
               retas::capacity::counter, "PLLN vector metadata limit");
    }
    if (metadata > retas::capacity::bytes)
        throw std::length_error("PLLN vector metadata limit");
    charge(memory, 4 * metadata + 16 * wire + 4096 * 512, retas::capacity::bytes, "PLLN vector staging storage limit");
    charge(work, 8 * wire, retas::capacity::counter, "PLLN vector parse work limit");
}
Layer line_source(const Layer& target, const VectorLineArchive& a) {
    // 43AD80 creates Doc+28C with621190(20000200).541250 binds that
    // actual TempLayer before55B4E0 emits its2121 source LC.
    Layer l;
    l.family = 0x20000200;
    l.common = target.common;
    l.current_plane = 0;
    Plane p;
    p.family = 0x21210001;
    p.common = target.common;
    p.common.resolution *= 16;
    p.common.width = p.common.height = p.common.depth = 0;
    std::vector<int> vertices, models;
    for (const auto& v : a.vertices)
        vertices.push_back(v.index);
    for (const auto& m : a.models)
        models.push_back(m.index);
    Writer top, lines, w;
    refs(top, vertices);
    refs(top, models);
    refs(lines, {0});
    w.section(top.data);
    w.section(lines.data);
    p.specific = w.data;
    l.planes = {p};
    l.specific = encode_vector_line_archive(a);
    return l;
}
std::pair<Layer, VectorPaintArchive> factory(const Layer& target, double resolution) {
    Layer l;
    l.family = 0x21200000;
    l.common = target.common;
    l.current_plane = 0;
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common = target.common;
    a.border.common.resolution = resolution;
    a.border.common.width = a.border.common.height = a.border.common.depth = 0;
    Plane p, line;
    p.family = 0x22100001;
    p.common = a.border.common;
    Writer pw;
    for (int i = 0; i < 3; ++i)
        pw.i32(0);
    p.specific = pw.data;
    line.family = 0x21110001;
    line.common = p.common;
    Writer lw;
    lw.i32(0);
    line.specific = lw.data;
    l.planes = {p, line};
    return {std::move(l), std::move(a)};
}
Rect source_damage(VectorBounds box) {
    if (box.left >= box.right || box.top >= box.bottom)
        return {};
    // 55D252 truncates source LC raw/16 before padding two pixels. The
    // selection and target converter's damage are independent native channels.
    const auto x = std::int64_t(box.left / 16) - 2, y = std::int64_t(box.top / 16) - 2;
    const auto r = std::int64_t(box.right / 16) + 3, b = std::int64_t(box.bottom / 16) + 3;
    return {integer(double(x)), integer(double(y)), integer(double(r - x)), integer(double(b - y))};
}
}  // namespace
bool paint_target(const DocumentData& d) noexcept {
    const auto* p = d.active_plane();
    if (!p || d.current_layer < 0 || d.current_layer >= int(d.layers.size()))
        return false;
    const auto& l = d.layers[std::size_t(d.current_layer)];
    return (l.family == 0x21200000 || l.family == 0x20800000) && face_tag(p->family);
}
void admit_capture(const DocumentData& d, const FrozenVectorToolSelection* selection) {
    if (!paint_target(d) && !vector_polyline_outline_detail::line_target(d))
        return;
    std::uint64_t memory{}, work{};
    admit_metadata(d.layers[std::size_t(d.current_layer)], memory, work);
    const auto& owner = d.layers[std::size_t(d.current_layer)];
    vector_tool_output_detail::admit_metadata(owner, d.dga && vector_graph_detail::drawing_owner(owner)
                                                         ? vector_tool_output_detail::PaintProfile::StylosDrawing
                                                         : vector_tool_output_detail::PaintProfile::Normal);
    reserve_document_snapshots(d, memory);
    if (selection)
        (void)vector_selection_detail::reserve_vector_tool_selection(*selection, memory, work);
}
void reserve_document_snapshots(const DocumentData& d, std::uint64_t& memory) {
    std::uint64_t bytes{};
    modal_detail::data_charge(d, bytes);
    if (bytes > retas::capacity::bytes / 4)
        throw std::length_error("PLLN document snapshot storage overflow");
    // Reserve live content, captured content, prepared candidate and transact
    // rollback together. Callers reserve encoded output/graph scratch beside
    // this amount in the same ledger;
    // existing Revision data stays in place and is never cloned by this path.
    charge(memory, 4 * bytes, retas::capacity::bytes, "PLLN document snapshot storage overflow");
}
PaintTargetStage prepare_paint_target(const DocumentData& d, std::uint64_t& memory, std::uint64_t& work,
                                      std::stop_token stop, vector_tool_output_detail::PaintProfile profile) {
    poll(stop);
    if (!paint_target(d))
        throw std::invalid_argument("PLLN requires native Paint/Select target");
    const auto& original = d.layers[std::size_t(d.current_layer)];
    const auto& p = *d.active_plane();
    // 55AB50/55DE30 check +28 visible and +20 unlocked, not +2C marked.
    if (original.opaque || p.opaque || p.raster || original.common.flags[0] || p.common.flags[0] ||
        !original.common.flags[1] || !p.common.flags[1])
        throw std::invalid_argument("PLLN requires visible unlocked Paint target");
    if ((original.common.depth != 32 && original.common.depth != 64) || original.common.width <= 0 ||
        original.common.height <= 0 || original.common.width > retas::capacity::extent ||
        original.common.height > retas::capacity::extent || !std::isfinite(d.base.dpi) || d.base.dpi <= 0 ||
        !std::isfinite(original.common.resolution) || original.common.resolution <= 0 ||
        p.common.resolution != numeric_detail::binary64(original.common.resolution * 16) || p.common.width ||
        p.common.height || p.common.depth)
        throw std::invalid_argument("PLLN vector fill requires bounded native16x32/64 target");
    if (original.planes.size() > retas::capacity::count)
        throw std::length_error("PLLN vector sibling limit");
    vector_tool_output_detail::admit_metadata(original, profile);
    admit_metadata(original, memory, work);
    Budget budget{work, stop};
    budget.charge();
    for (std::size_t i = 0; i < original.planes.size(); ++i) {
        poll(stop);
        const auto& child = original.planes[i];
        if (child.opaque || child.raster || (!line_tag(child.family) && !face_tag(child.family)) ||
            child.common.resolution != p.common.resolution || child.common.width || child.common.height ||
            child.common.depth)
            throw std::invalid_argument("PLLN vector fill unsupported sibling metadata");
        if (line_tag(child.family))
            (void)validated_vector_plane_line_references(original, i);
    }
    PaintTargetStage target;
    target.layer = original;
    target.archive = decode_vector_paint_archive(original);
    if (target.archive.border.common.resolution != p.common.resolution)
        throw std::invalid_argument("PLLN Border DPI does not match Paint plane");
    const auto c = counts(target.archive, target.layer);
    target.wire = c.wire;
    target.nodes = c.nodes;
    target.references = c.references;
    vector_fill_detail::validate_paint_owners(target.archive, target.layer, budget);
    return target;
}
PolylineToolResult copy_paint_patch(DocumentData& d, PaintTargetStage& stage, const VectorPaintArchive& scratch,
                                    const Layer& scratch_layer, VectorBounds source_box, std::uint64_t& memory,
                                    std::uint64_t& work, std::stop_token stop,
                                    const vector_selection_detail::FrozenNativeSelection* selection) {
    Budget budget{work, stop};
    PolylineToolResult result;
    result.handled = true;
    if (scratch.faces.empty())
        return result;
    auto& target = stage.archive;
    auto& target_layer = stage.layer;
    {
        Editor e(target.base, &target, target_layer, BorderOwnerTag{}, stage.wire, stage.nodes, stage.references,
                 memory, work, stop);
        Integrator destination(e);
        if (selection && !selection->bypass()) {
            // 55C6F0→5DBD80: selection into generated scratch with an empty
            // PlaneMap and nonNULL collector, then selected Regions into the
            // target Paint child through5D4770(rerun1). Only final converter
            // damage controls host history; source LC redraw is independent.
            const auto transferred = vector_selection_detail::transfer(destination, scratch, scratch_layer, *selection,
                                                                       {target_layer.common.x, target_layer.common.y},
                                                                       {{0, std::size_t(target_layer.current_plane)}});
            result.storage_changed = transferred.storage_changed;
            result.converter_dirty = transferred.converter_dirty;
            result.performed = result.converter_dirty.left < result.converter_dirty.right &&
                               result.converter_dirty.top < result.converter_dirty.bottom;
            if (!result.storage_changed && !result.performed)
                return result;
        } else {
            // 5D0680→643E60→5A1B70 queries the FIRST exterior's secondary
            // Loop bounds.55D252's original LC box remains the host damage source.
            VectorBounds transfer_box;
            for (int id : scratch.border.regions) {
                const auto& r = read(scratch.regions, id);
                if (!r.outer.members.empty())
                    continue;
                for (int hole : r.holes)
                    unite(transfer_box, read(scratch.loops, hole).archived_bounds);
                break;
            }
            auto affected = vector_boundary_detail::query_candidates(destination, transfer_box);
            vector_boundary_detail::SourceCopySettings settings;
            settings.planes = {{0, std::size_t(target_layer.current_plane)}};
            const auto copied = vector_boundary_detail::copy_source(destination, scratch, scratch_layer, settings);
            if (!affected.regions.empty()) {
                auto repair = vector_boundary_detail::run(
                    e, vector_boundary_detail::source_pointer_ordered_models(copied), affected.models, affected.regions,
                    destination.line_planes(), destination.face_planes());
                // 5D4440 loc5D4654: SETZ external-selected-pointer.55CE1E
                // passes NULL, so the native pending materializer MUST rerun.
                (void)destination.commit_regions(repair, copied.new_regions, affected.regions, true);
            }
            VectorBounds context_dirty;
            destination.merge_exteriors_once(context_dirty);
            destination.publish();
            result.storage_changed = result.performed = true;
        }
    }
    store_vector_paint_archive(target_layer, target);
    (void)counts(target, target_layer);
    // Modern current-consumer bounds and full-Paint costs join the same
    // staging ledger. The private archive may surrender texture leaves to
    // projection; its already encoded persistent bytes remain unchanged.
    vector_tool_output_detail::admit_output(target_layer, &target, memory, work, stop);
    budget.charge();
    result.dirty = source_damage(source_box);
    poll(stop);
    d.layers[std::size_t(d.current_layer)] = std::move(target_layer);
    return result;
}
PolylineToolResult fill(DocumentData& d, const VectorLineGeometry& center, std::uint64_t color, std::stop_token stop,
                        const FrozenVectorToolSelection* selection) {
    std::uint64_t memory{}, work{};
    reserve_document_snapshots(d, memory);
    const auto* native =
        selection ? &vector_selection_detail::reserve_vector_tool_selection(*selection, memory, work, stop) : nullptr;
    if (native && !native->available()) {
        PolylineToolResult result;
        result.handled = true;
        return result;
    }
    auto target = prepare_paint_target(d, memory, work, stop);
    Budget budget{work, stop};
    const auto& original = d.layers[std::size_t(d.current_layer)];
    const auto& p = *d.active_plane();
    PolylineToolResult result;
    result.handled = true;
    if (center.archive.lines.empty())
        return result;
    if (center.archive.lines.size() != 1)
        throw std::invalid_argument("PLLN centerline requires one source LC");
    const auto& base = center.archive;
    const auto source_nodes = base.vertices.size() + base.scales.size() + base.subcurves.size() + base.models.size() +
                              base.crosspoints.size() + base.lines.size();
    std::uint64_t source_refs{};
    for (const auto& v : base.vertices)
        source_refs += v.value.subcurves.size();
    for (const auto& m : base.models)
        source_refs += m.value.subcurves.size() + 2;
    for (const auto& lc : base.lines)
        source_refs += lc.value.members.size();
    charge(memory, source_nodes * 512 + source_refs * 32, retas::capacity::bytes, "PLLN centerline storage limit");
    budget.charge(source_nodes * 32 + source_refs);
    const auto source_box = center.archive.lines[0].value.archived_bounds;
    auto input = line_source(original, center.archive);
    auto [scratch_layer, scratch] = factory(original, p.common.resolution);
    auto sc = counts(scratch, scratch_layer);
    {
        Editor e(scratch.base, &scratch, scratch_layer, BorderOwnerTag{}, sc.wire, sc.nodes, sc.references, memory,
                 work, stop);
        Integrator temporary(e);
        (void)temporary.create_region();
        vector_line_paint_detail::ConversionSettings settings;
        settings.planes = {{0, 1}};
        (void)vector_line_paint_detail::convert_line(temporary, center.archive, input, 0, settings, true);
        // 55C430 visits native Region list order and creates only positive
        // Region Faces. It stamps the exact runtime Color64 with full flags1.
        const auto regions = scratch.border.regions;
        for (int id : regions)
            if (!record(scratch.regions, id).value.outer.members.empty())
                (void)temporary.create_face(0, id, {id, 1, color, -1});
        temporary.publish();
    }
    return copy_paint_patch(d, target, scratch, scratch_layer, source_box, memory, work, stop, native);
}
}  // namespace retas::vector_polyline_detail
