#include "retas/capacity.hpp"
#include "vector_shape_paint.hpp"
#include "vector_shape_line.hpp"
#include "vector_tool_output_admission.hpp"
#include "vector_tool_selection_binding.hpp"
#include "geometry/vector_boundary_source_copy.hpp"
#include "edit/vector_fill_boundary.hpp"
#include "retas/vector_color_metadata.hpp"
#include "vector_polyline_paint.hpp"

namespace retas::vector_shape_detail {
namespace {
using namespace vector_graph_detail;
using vector_boundary_detail::Integrator;
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("SHAP vector fill cancelled");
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
        charge(c.wire, p.specific.size(), retas::capacity::section, "SHAP vector input wire limit");
    if (c.wire > retas::capacity::section || c.nodes > retas::capacity::count || c.references > retas::capacity::count)
        throw std::length_error("SHAP vector graph budget exceeded");
    return c;
}
void admit_metadata(const Layer& l, std::uint64_t& memory, std::uint64_t& work) {
    // Admission precedes every whole-owner clone, codec parse and sibling
    // ownership walk. In particular an opaque suffix must not be copied just
    // to discover that its serialized graph exceeds the edit budget.
    std::uint64_t wire{};
    charge(wire, l.specific.size(), retas::capacity::section, "SHAP vector input wire limit");
    std::uint64_t metadata = sizeof(Layer) + l.common.name.size() + l.common.suffix.size() + l.suffix.size() +
                             l.plane_suffix.size() + l.opaque_record.size();
    for (const auto& p : l.planes) {
        charge(wire, p.specific.size(), retas::capacity::section, "SHAP vector input wire limit");
        charge(metadata,
               sizeof(Plane) + p.common.name.size() + p.common.suffix.size() + p.suffix.size() + p.opaque_record.size(),
               retas::capacity::counter, "SHAP vector metadata limit");
    }
    if (metadata > retas::capacity::bytes)
        throw std::length_error("SHAP vector metadata limit");
    charge(memory, 4 * metadata + 16 * wire + 4096 * 512, retas::capacity::bytes, "SHAP vector staging storage limit");
    charge(work, 8 * wire, retas::capacity::counter, "SHAP vector parse work limit");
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
    // 5620EB scales the original5603E0 secondary-Loop box by1/16,
    // truncates toward zero and adds one only to the right/bottom edges.
    const auto x = box.left / 16, y = box.top / 16, r = box.right / 16 + 1, b = box.bottom / 16 + 1;
    return {x, y, r - x, b - y};
}
}  // namespace
bool paint_target(const DocumentData& d) noexcept {
    const auto* p = d.active_plane();
    if (!p || d.current_layer < 0 || d.current_layer >= int(d.layers.size()))
        return false;
    const auto& l = d.layers[std::size_t(d.current_layer)];
    return (l.family == 0x21200000 || l.family == 0x20800000) && face_tag(p->family);
}
void admit_capture(const DocumentData& d, const FrozenVectorToolSelection* selection, std::uint64_t witness_storage,
                   std::uint64_t witness_work) {
    if (!paint_target(d) && !vector_shape_line_detail::line_target(d))
        return;
    vector_tool_output_detail::admit_metadata(d.layers[std::size_t(d.current_layer)]);
    std::uint64_t memory = witness_storage, work = witness_work;
    admit_metadata(d.layers[std::size_t(d.current_layer)], memory, work);
    reserve_document_snapshots(d, memory);
    if (selection)
        (void)vector_selection_detail::reserve_vector_tool_selection(*selection, memory, work);
}
void reserve_document_snapshots(const DocumentData& d, std::uint64_t& memory) {
    vector_polyline_detail::reserve_document_snapshots(d, memory);
}
ShapeToolResult paint_contours(DocumentData& d, const VectorFaceGeometry& geometry, const VectorFaceGeometry* inner,
                               bool color_inner, std::stop_token stop, const FrozenVectorToolSelection* selection,
                               std::uint64_t witness_storage, std::uint64_t witness_work) {
    poll(stop);
    if (!paint_target(d))
        throw std::invalid_argument("SHAP requires native Paint/Select target");
    const auto& original = d.layers[std::size_t(d.current_layer)];
    const auto& p = *d.active_plane();
    if (original.opaque || p.opaque || p.raster || original.common.flags[0] || p.common.flags[0] ||
        !original.common.flags[1] || !p.common.flags[1])
        throw std::invalid_argument("SHAP requires visible unlocked Paint target");
    if ((original.common.depth != 32 && original.common.depth != 64) || original.common.width <= 0 ||
        original.common.height <= 0 || original.common.width > retas::capacity::extent ||
        original.common.height > retas::capacity::extent || !std::isfinite(d.base.dpi) || d.base.dpi <= 0 ||
        !std::isfinite(original.common.resolution) || original.common.resolution <= 0 ||
        !std::isfinite(p.common.resolution) ||
        p.common.resolution != numeric_detail::binary64(original.common.resolution * 16) || p.common.width ||
        p.common.height || p.common.depth)
        throw std::invalid_argument("SHAP vector fill requires bounded native16x32/64 target");
    if (original.planes.size() > retas::capacity::count)
        throw std::length_error("SHAP vector sibling limit");
    std::uint64_t memory = witness_storage, work = witness_work;
    admit_metadata(original, memory, work);
    reserve_document_snapshots(d, memory);
    Budget budget{work, stop};
    budget.charge();
    const auto* selected =
        selection ? &vector_selection_detail::reserve_vector_tool_selection(*selection, memory, work, stop) : nullptr;
    for (std::size_t i = 0; i < original.planes.size(); ++i) {
        poll(stop);
        const auto& child = original.planes[i];
        if (child.opaque || child.raster || (!line_tag(child.family) && !face_tag(child.family)) ||
            child.common.resolution != p.common.resolution || child.common.width || child.common.height ||
            child.common.depth)
            throw std::invalid_argument("SHAP vector fill unsupported sibling metadata");
        if (line_tag(child.family))
            (void)validated_vector_plane_line_references(original, i);
    }
    std::uint64_t vertices{}, models{}, spans{};
    const auto admit_geometry = [&](const VectorFaceGeometry& g) {
        if (g.vertices.size() > retas::capacity::count || g.models.size() > retas::capacity::count ||
            g.loops.size() != 2 || g.outer_loop != 1)
            throw std::length_error("SHAP scratch geometry exceeds native edit bounds");
        vertices += g.vertices.size();
        models += g.models.size();
        for (const auto& m : g.models) {
            budget.charge();
            spans += m.spans.size();
        }
    };
    admit_geometry(geometry);
    if (inner)
        admit_geometry(*inner);
    if (vertices + models + spans + (inner ? (color_inner ? 8 : 7) : 4) > retas::capacity::count ||
        spans * 5 + vertices + models * 3 > retas::capacity::count)
        throw std::length_error("SHAP scratch geometry exceeds native edit bounds");
    auto target_layer = original;
    auto target = decode_vector_paint_archive(original);
    if (target.border.common.resolution != p.common.resolution)
        throw std::invalid_argument("SHAP Border DPI does not match Paint plane");
    auto tc = counts(target, target_layer);
    vector_fill_detail::validate_paint_owners(target, target_layer, budget);
    auto [scratch_layer, scratch] = factory(original, p.common.resolution);
    auto sc = counts(scratch, scratch_layer);
    VectorBounds source_box;
    {
        Editor e(scratch.base, &scratch, scratch_layer, BorderOwnerTag{}, sc.wire, sc.nodes, sc.references, memory,
                 work, stop);
        Integrator temporary(e);
        // 43AD80/62BAE0 reset allocates the empty exterior BEFORE5603E0.
        if (temporary.create_region() != 0)
            throw std::invalid_argument("SHAP scratch exterior identity is not zero");
        const auto emit = [&](const VectorFaceGeometry& g) {
            std::vector<int> vertices, models;
            for (const auto& v : g.vertices) {
                budget.charge();
                if (std::abs(std::int64_t(v.x)) > 134217727 || std::abs(std::int64_t(v.y)) > 134217727)
                    throw std::invalid_argument("SHAP vector point exceeds bounded raw domain");
                const int id = e.create(scratch.base.vertices, 0, VectorVertex{v.x, v.y, {}});
                vertices.push_back(id);
                e.owner.vertices.push_back(id);
                e.reference();
            }
            for (const auto& m : g.models) {
                VectorModelCurve model;
                model.flags = m.flags;
                model.line = -1;
                model.targets = {-1, -1};
                model.crosspoints = {-1, -1};
                const int id = e.create(scratch.base.models, 3, model);
                models.push_back(id);
                e.owner.models.push_back(id);
                e.reference();
                for (const auto& span : m.spans) {
                    budget.charge();
                    if (span.start >= vertices.size() || span.end >= vertices.size() ||
                        std::abs(std::int64_t(span.control_x)) > 134217727 ||
                        std::abs(std::int64_t(span.control_y)) > 134217727)
                        throw std::invalid_argument("SHAP vector span exceeds bounded raw domain");
                    const int first = vertices[span.start], last = vertices[span.end];
                    const int sub = e.create(scratch.base.subcurves, 2,
                                             VectorSubcurve{first, last, span.control_x, span.control_y, id, {}});
                    e.model(id).subcurves.push_back(sub);
                    e.vertex(first).subcurves.push_back(sub);
                    e.vertex(last).subcurves.push_back(sub);
                    e.reference(3);
                }
            }
            vector_geometry_detail::rebuild_models(scratch.base, models, work, stop);
            return models;
        };
        const auto populate = [&](const std::vector<int>& models, int outside) {
            std::vector<VectorLineMember> inverse, forward;
            for (auto i = models.rbegin(); i != models.rend(); ++i)
                inverse.push_back({*i, 0});
            for (int id : models)
                forward.push_back({id, 1});
            const int hole = temporary.create_hole(outside);
            temporary.populate_loop(false, hole, inverse);
            const int region = temporary.create_region();
            temporary.populate_loop(true, region, forward);
            return std::pair{region, hole};
        };
        // 5603E0/560880: inverse secondary precedes positive main Loop.
        // 560880 appends the Pen Face before allocating any inner primitive.
        const auto outer_models = emit(geometry);
        const auto [region, hole] = populate(outer_models, 0);
        source_box = record(scratch.loops, hole).value.archived_bounds;
        temporary.create_face(0, region, {region, 1, geometry.color, -1});
        if (inner) {
            const auto inner_models = emit(*inner);
            const auto [inside, inner_hole] = populate(inner_models, region);
            (void)inner_hole;
            if (color_inner)
                temporary.create_face(0, inside, {inside, 1, inner->color, -1});
        }
        temporary.publish();
    }
    VectorBounds converter_dirty;
    bool converted_storage{};
    if (selected && !selected->available()) {
        ShapeToolResult result;
        result.handled = true;
        result.dirty = source_damage(source_box);
        poll(stop);
        return result;
    }
    {
        Editor e(target.base, &target, target_layer, BorderOwnerTag{}, tc.wire, tc.nodes, tc.references, memory, work,
                 stop);
        Integrator destination(e);
        if (selected && !selected->bypass()) {
            // 561C92: EMPTY map/nonNULL selected into generated Scratch,
            // then actual selected-region copy to current Paint, rerun1.
            // The shared bridge owns collector-returned identities and keeps
            // first-copy/prepass dirty distinct from final history dirty.
            const auto copied = vector_selection_detail::transfer(destination, scratch, scratch_layer, *selected,
                                                                  {original.common.x, original.common.y},
                                                                  {{0, std::size_t(original.current_plane)}});
            converter_dirty = copied.converter_dirty;
            converted_storage = copied.storage_changed;
        } else {
            auto affected = vector_boundary_detail::query_candidates(destination, source_box);
            vector_boundary_detail::SourceCopySettings settings;
            settings.planes = {{0, std::size_t(original.current_plane)}};
            const auto copied = vector_boundary_detail::copy_source(destination, scratch, scratch_layer, settings);
            if (!affected.regions.empty()) {
                auto repair = vector_boundary_detail::run(
                    e, vector_boundary_detail::source_pointer_ordered_models(copied), affected.models, affected.regions,
                    destination.line_planes(), destination.face_planes());
                // 5D4654 passes SETZ(external selected pointer).561CE7 supplies
                // NULL, so the pending Region materializer runs inside5C2410.
                unite(converter_dirty, destination.commit_regions(repair, copied.new_regions, affected.regions, true));
            }
            destination.merge_exteriors_once(converter_dirty);
            destination.publish();
        }
    }
    store_vector_paint_archive(target_layer, target);
    (void)counts(target, target_layer);
    budget.charge();
    // Prepare the actual Face-only or mixed stored consumer before publishing.
    // Texture recipes may move from this private archive; encoded bytes are
    // already final and must not be regenerated after this preparation.
    vector_tool_output_detail::admit_output(target_layer, &target, memory, work, stop);
    ShapeToolResult result;
    result.handled = true;
    result.performed = target_layer.specific != original.specific;
    if (!result.performed)
        for (std::size_t i = 0; i < original.planes.size(); ++i)
            result.performed |= target_layer.planes[i].specific != original.planes[i].specific;
    result.storage_changed = result.performed || converted_storage ||
                             target_layer.runtime_vector_high_water != original.runtime_vector_high_water ||
                             !vector_runtime_detail::face_colors_equal(target_layer, original);
    result.converter_dirty = converter_dirty;
    result.dirty = source_damage(source_box);
    poll(stop);
    d.layers[std::size_t(d.current_layer)] = std::move(target_layer);
    return result;
}
ShapeToolResult fill(DocumentData& data, const VectorFaceGeometry& geometry, std::stop_token stop,
                     const FrozenVectorToolSelection* selection) {
    return paint_contours(data, geometry, nullptr, false, stop, selection);
}

}  // namespace retas::vector_shape_detail
