#include "vector_line_color_face_cut.hpp"
#include "../geometry/vector_boundary_source_copy.hpp"
#include "../geometry/vector_mask_region.hpp"
#include "../vector_material_edit.hpp"
#include <algorithm>
#include <map>

namespace retas::vector_color_detail {
namespace {
using namespace vector_probe_detail;
using vector_graph_detail::Editor;
using vector_boundary_detail::Integrator;
using vector_material_detail::PaintLists;
using vector_material_detail::charge;
template <class T> const T& read(const std::vector<VectorPoolRecord<T>>& pool, int id, Budget b) {
    b.charge(pool.size() + 1);
    const auto found = std::ranges::find(pool, id, &VectorPoolRecord<T>::index);
    if (found == pool.end())
        throw std::invalid_argument("Partial Face has a dead graph reference");
    return found->value;
}
void references(Writer& w, const std::vector<int>& ids) {
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
}
struct Scratch {
    VectorPaintArchive archive;
    Layer owner;
    std::vector<int> lines;
    vector_mask_detail::RegionConversion converted;
    std::uint64_t wire{}, nodes{}, refs{};
    Scratch(vector_mask_detail::ContourGraph traced, const Layer& target, std::size_t plane, Budget b) {
        owner.family = 0x21200000;
        owner.common = target.common;
        owner.current_plane = 0;
        archive.base = std::move(traced.graph);
        archive.face_high_water.fill(-1);
        archive.border.common = owner.common;
        archive.border.common.resolution = target.planes.at(plane).common.resolution;
        archive.border.common.width = archive.border.common.height = archive.border.common.depth = 0;
        archive.border.vertices = std::move(traced.vertices);
        archive.border.models = std::move(traced.models);
        lines = std::move(traced.lines);
        // 43AD80/62BAE0: ordinary scratch Paint0 and Line1, with separately
        // owned Border geometry. Its reset creates the first exterior below.
        Plane paint, line;
        paint.family = 0x22100001;
        paint.common = archive.border.common;
        Writer p;
        for (int i = 0; i < 3; ++i)
            p.i32(0);
        paint.specific = p.data;
        line.family = 0x21110001;
        line.common = paint.common;
        Writer l;
        references(l, lines);
        line.specific = l.data;
        owner.planes = {paint, line};
        const auto& a = archive.base;
        nodes = a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() + a.crosspoints.size() +
                a.lines.size();
        refs = archive.border.vertices.size() + archive.border.models.size() + lines.size();
        for (const auto& v : a.vertices) {
            b.charge();
            refs += v.value.subcurves.size();
        }
        for (const auto& s : a.subcurves) {
            b.charge();
            refs += s.value.scales.size();
        }
        for (const auto& m : a.models) {
            b.charge();
            refs += m.value.subcurves.size();
            for (int cp : m.value.crosspoints)
                refs += cp >= 0;
        }
        for (const auto& lc : a.lines) {
            b.charge();
            refs += lc.value.members.size();
        }
    }
};
// 643E60 chooses the FIRST zero-outer-member Region, then5A1B70 unions
// its saved secondary Loop bounds. It does not union every MC or selected Face.
VectorBounds source_bounds(const VectorPaintArchive& a, Budget b) {
    for (int id : a.border.regions) {
        const auto& region = read(a.regions, id, b);
        if (!region.outer.members.empty())
            continue;
        VectorBounds result;
        for (int hole : region.holes)
            vector_graph_detail::unite(result, read(a.loops, hole, b).archived_bounds);
        return result;
    }
    return {};
}
void rectangle_regions(Integrator& scratch, const std::vector<int>& models, std::uint64_t color,
                       vector_mask_detail::RegionConversion& out) {
    if (models.size() != 4)
        throw std::invalid_argument("Partial Face rectangle requires four native models");
    // 5C95E0/5CE0C0: fixed linear geometry already has four shared corner
    // identities. Positive main members append0..3; exterior inverse3..0.
    const int patch = scratch.create_region();
    std::vector<VectorLineMember> forward, inverse;
    for (int id : models)
        forward.push_back({id, 1});
    for (auto i = models.rbegin(); i != models.rend(); ++i)
        inverse.push_back({*i, 0});
    scratch.populate_loop(true, patch, forward);
    const int hole = scratch.create_hole(0);
    scratch.populate_loop(false, hole, inverse);
    out.selected_regions = {patch};
    out.faces = {scratch.create_face(0, patch, {patch, 1, color, -1})};
    out.regions = scratch.paint().border.regions;
    scratch.publish();
}
void color_regions(VectorPaintArchive& a, Layer& layer, std::size_t target, std::uint64_t color,
                   const std::vector<int>& selected, FaceCutResult& result, std::uint64_t& nodes, std::uint64_t& refs,
                   std::uint64_t& memory, Budget b) {
    std::map<std::size_t, PaintLists> planes;
    std::map<int, std::size_t> owners;
    for (std::size_t i = 0; i < layer.planes.size(); ++i) {
        b.charge();
        const auto& p = layer.planes[i];
        if (p.family != 0x22100001 && p.family != 0x22100002)
            continue;
        auto& list = planes.emplace(i, PaintLists(p)).first->second;
        for (int id : list.ids[0])
            if (!owners.emplace(id, i).second)
                throw std::invalid_argument("Partial Face has competing Paint-plane owners");
    }
    vector_material_detail::MaterialDetach detach{
        a, planes.at(target), layer, nodes, refs, memory, b.work, b.stop, {}, {}, false};
    for (int id : selected) {
        b.charge();
        const auto& region = read(a.regions, id, b);
        for (int face_id : region.faces) {
            b.charge();
            const auto found = owners.find(face_id);
            if (found == owners.end())
                throw std::invalid_argument("Partial Face has an unowned inherited Face");
            if (found->second != target)
                continue;
            auto& face = vector_graph_detail::record(a.faces, face_id).value;
            const auto before = face;
            auto value = color;
            if (face.flags & 1) {
                if ((face.flags & 15) != 1)
                    throw std::invalid_argument("Partial Face cannot recover color from an opaque Face tag");
                if ((face.color >> 48) != 0xffff)
                    value = (color & 0x0000ffffffffffffull) | (face.color & 0xffff000000000000ull);
            } else {
                detach.detach(face_id, face);
                face.flags = (face.flags & 0xfffffff1u) | 1;
            }
            face.color = value;
            result.changed_records +=
                face.flags != before.flags || face.material != before.material || face.color != before.color;
            // 5F0588: capture direct saved Region dirty before the independent
            // pending materializer, even when the requested color was already set.
            vector_graph_detail::unite(result.dirty, region.outer.archived_bounds);
            result.performed = true;
            break;
        }
    }
    if (detach.plane_changed)
        planes.at(target).publish(layer.planes[target]);
}
}  // namespace
FaceCutResult cut_faces(VectorPaintArchive& a, Layer& layer, std::size_t plane, std::uint64_t color, const Scope& scope,
                        std::uint64_t& wire, std::uint64_t& nodes, std::uint64_t& refs, std::uint64_t& memory,
                        std::uint64_t& work, std::stop_token stop) {
    const Budget budget{work, stop};
    budget.charge();
    if (a.border.common.resolution != layer.planes.at(plane).common.resolution)
        throw std::invalid_argument("Partial Face requires same-DPI Border topology");
    auto traced = vector_mask_detail::trace(scope, memory, budget);
    if (traced.graph.models.empty())
        return {};
    const bool rectangle = traced.rectangle;
    Scratch source(std::move(traced), layer, plane, budget);
    {
        Editor e(source.archive.base, &source.archive, source.owner, vector_graph_detail::BorderOwnerTag{}, source.wire,
                 source.nodes, source.refs, memory, work, stop);
        e.owner.lines = source.lines;
        Integrator scratch(e);
        if (scratch.create_region() != 0)
            throw std::invalid_argument("Partial Face scratch factory exterior identity is not zero");
        if (rectangle)
            rectangle_regions(scratch, e.owner.models, color, source.converted);
        else {
            std::map<int, std::size_t> line_planes;
            for (int id : source.lines)
                line_planes.emplace(id, 1);
            source.converted = vector_mask_detail::materialize_samples(scratch, source.lines, line_planes, 0, color);
        }
    }
    // 5F0240 checks the scratch Paint Face head before copying any geometry.
    // The raw temporary LC header remains alive beside the modern immutable
    // carrier until the after-copy scratch reset; EmptyPlaneMap never reads it.
    if (source.converted.faces.empty())
        return {};
    const auto bounds = source_bounds(source.archive, budget);
    std::vector<int> selected;
    Editor e(a.base, &a, layer, vector_graph_detail::BorderOwnerTag{}, wire, nodes, refs, memory, work, stop);
    FaceCutResult result;
    {
        Integrator destination(e);
        auto affected = vector_boundary_detail::query_candidates(destination, bounds);
        vector_boundary_detail::SourceCopySettings settings;
        settings.selected = source.converted.selected_regions;
        // 5830F0 passes wholeBOOL1 to5F0240: no Paint or Line plane mapping.
        // Scratch origin was set to the target origin; the native matrix is null.
        const auto copied = vector_boundary_detail::copy_source(destination, source.archive, source.owner, settings);
        selected = copied.selected_regions;
        if (!affected.regions.empty()) {
            auto repair = vector_boundary_detail::run(e, vector_boundary_detail::source_pointer_ordered_models(copied),
                                                      affected.models, affected.regions, destination.line_planes(),
                                                      destination.face_planes());
            destination.commit_regions(repair, copied.new_regions, affected.regions, false, &selected, nullptr);
        }
        VectorBounds converter_dirty;
        destination.merge_exteriors_once(converter_dirty);
        destination.publish();
    }
    result.topology_changed = e.topology_changed;
    color_regions(a, layer, plane, color, selected, result, nodes, refs, memory, budget);
    // 5F0677 constructs a NEW modifier after color/material detachment. Reload
    // actual Paint lists so released payloads cannot be resurrected by an old
    // Integrator snapshot. Geometry allocation cursors stay in the same Editor.
    {
        Integrator materializer(e);
        (void)materializer.materialize_regions(selected);
        materializer.publish();
    }
    budget.charge();
    return result;
}
}  // namespace retas::vector_color_detail
