#include "retas/capacity.hpp"
#include "vector_joint_region.hpp"
#include "../geometry/vector_boundary_gap.hpp"
#include "vector_fill_boundary.hpp"
#include "../vector_polyline_paint.hpp"
#include "../vector_tool_output_admission.hpp"
#include "retas/numeric.hpp"
#include "retas/vector_color_metadata.hpp"
#include <bit>
#include <cmath>

namespace retas::vector_joint_region_detail {
namespace {
using namespace vector_probe_detail;
using namespace vector_graph_detail;
using numeric_detail::binary64;
bool child(unsigned f) {
    return f == 0x21110001 || f == 0x21120001 || f == 0x22100001 || f == 0x22100002;
}
bool selected(const Plane& p) {
    return p.common.flags[1] && p.common.flags[2] && !p.common.flags[0];
}
bool positive(VectorBounds b) {
    return b.left < b.right && b.top < b.bottom;
}
Rect damage(VectorBounds b) {
    const auto floor16 = [](int n) { return n >= 0 ? n / 16 : -int((-(std::int64_t)n + 15) / 16); };
    const auto l = floor16(b.left), t = floor16(b.top);
    return {l, t, integer(double(std::int64_t(floor16(b.right)) + 1 - l)),
            integer(double(std::int64_t(floor16(b.bottom)) + 1 - t))};
}
void count(const VectorPaintArchive& a, const Layer& layer, std::uint64_t& nodes, std::uint64_t& refs) {
    nodes = a.base.vertices.size() + a.base.scales.size() + a.base.subcurves.size() + a.base.models.size() +
            a.base.crosspoints.size() + a.base.lines.size() + a.loops.size() + a.regions.size() + a.faces.size() +
            a.gradnodes.size() + a.gradations.size() + a.textures.size();
    refs = a.border.vertices.size() + a.border.models.size() + a.border.regions.size();
    for (const auto& v : a.base.vertices)
        refs += v.value.subcurves.size();
    for (const auto& v : a.base.subcurves)
        refs += v.value.scales.size();
    for (const auto& v : a.base.models)
        refs += v.value.subcurves.size() + std::ranges::count_if(v.value.crosspoints, [](int id) { return id >= 0; });
    for (const auto& v : a.base.lines)
        refs += v.value.members.size();
    for (const auto& r : a.regions)
        refs += r.value.outer.members.size() + r.value.holes.size() + r.value.faces.size();
    for (const auto& l : a.loops)
        refs += l.value.members.size();
    for (const auto& p : layer.planes) {
        if (p.family == 0x21110001 || p.family == 0x21120001)
            refs += vector_line_plane_references(p).size();
        else {
            vector_material_detail::PaintLists list(p);
            for (const auto& ids : list.ids)
                refs += ids.size();
        }
    }
}
}  // namespace
bool owner(const DocumentData& d, LineEditCaller caller) {
    if (d.current_layer < 0 || d.current_layer >= int(d.layers.size()))
        return false;
    const auto& l = d.layers[std::size_t(d.current_layer)];
    const auto* p = d.active_plane();
    const bool tool = caller == LineEditCaller::Tool;
    return !l.opaque && family(l.family) && l.common.flags[1] && (!tool || !l.common.flags[0]) && p && !p->opaque &&
           !p->raster && child(p->family) && p->common.opacity_mode != 4 &&
           (!tool || (!p->common.flags[0] && p->common.flags[1]));
}
void reserve_capture(const DocumentData& d, std::uint64_t& storage) {
    if (d.current_layer < 0 || d.current_layer >= int(d.layers.size()))
        throw std::invalid_argument("JointLine capture lacks its Paint owner");
    const auto& l = d.layers[std::size_t(d.current_layer)];
    if (l.planes.size() > retas::capacity::count)
        throw std::length_error("JointLine capture plane limit");
    std::uint64_t wire{}, metadata{};
    const auto meta = [&](std::uint64_t bytes) {
        charge(metadata, bytes, retas::capacity::counter, "JointLine owner metadata limit");
    };
    const auto common = [&](const CommonElement& c) {
        meta(c.name.size());
        meta(c.suffix.size());
    };
    meta(sizeof(Layer));
    common(l.common);
    meta(l.suffix.size());
    meta(l.plane_suffix.size());
    meta(l.opaque_record.size());
    charge(wire, l.specific.size(), retas::capacity::section, "JointLine capture wire limit");
    for (const auto& p : l.planes) {
        meta(sizeof(Plane));
        common(p.common);
        meta(p.suffix.size());
        meta(p.opaque_record.size());
        charge(wire, p.specific.size(), retas::capacity::section, "JointLine capture wire limit");
    }
    charge(storage, 4 * metadata + 16 * wire + 4096 * 512, retas::capacity::bytes, "JointLine staging storage limit");
    // This helper is independent of the current child family. In particular,
    // pure211 callers cannot enter PLLN's Paint-child-gated admit_capture.
    vector_polyline_detail::reserve_document_snapshots(d, storage);
}

JointLineResult apply(DocumentData& d, const JointLineSettings& s, bool metric, const std::optional<Rect>& bounds,
                      const BinaryMask* mask, const std::optional<Rect>& endpoint_bounds, std::stop_token stop,
                      LineEditCaller caller, const std::optional<RasterSelection>& selection, const Scope* native_scope,
                      std::uint64_t setup_work, std::uint64_t setup_storage) {
    if (!owner(d, caller))
        throw std::invalid_argument("JointLine requires a visible native Paint212/Select208 owner");
    const auto& original = d.layers.at(std::size_t(d.current_layer));
    const auto& c = original.common;
    if ((c.depth != 32 && c.depth != 64) || c.width <= 0 || c.height <= 0 || c.width > retas::capacity::extent ||
        c.height > retas::capacity::extent || !std::isfinite(d.base.dpi) || d.base.dpi <= 0 ||
        !std::isfinite(c.resolution) || c.resolution <= 0)
        throw std::invalid_argument("JointLine Paint requires bounded native16x32/64 owner");
    vector_tool_output_detail::admit_metadata(original);
    const double gap = metric ? binary64(binary64(c.resolution * s.gap_mm) * 0.03937007874015748) : double(s.gap_px);
    if (!std::isfinite(gap) || gap < 0 || gap > 4096)
        throw std::invalid_argument("JointLine Paint gap exceeds bounded domain");
    const int radius = integer(std::trunc(binary64(gap * 16)));
    JointLineResult result;
    if (!radius)
        return result;
    if (radius > 46340)
        throw std::invalid_argument("JointLine Paint squared gap exceeds signed32");
    std::uint64_t wire = original.specific.size(), storage = setup_storage, work = setup_work, nodes{}, refs{};
    if (original.planes.size() > retas::capacity::count)
        throw std::length_error("JointLine Paint plane limit");
    bool targets{};
    for (const auto& p : original.planes) {
        if (!child(p.family) || p.opaque || p.raster || p.common.resolution != binary64(c.resolution * 16) ||
            p.common.width || p.common.height || p.common.depth)
            throw std::invalid_argument("JointLine Paint requires native pure-Line/Paint children");
        charge(wire, p.specific.size(), retas::capacity::section, "JointLine Paint input wire limit");
        targets |= selected(p);
    }
    if (wire > retas::capacity::section)
        throw std::length_error("JointLine Paint input wire limit");
    reserve_capture(d, storage);
    charge(work, wire * 8, retas::capacity::counter, "JointLine Paint parse work limit");
    Budget budget{work, stop};
    budget.charge();
    if (!targets)
        return result;
    auto layer = original;
    auto a = decode_vector_paint_archive(layer);
    vector_fill_detail::validate_paint_owners(a, layer, budget);
    count(a, layer, nodes, refs);
    const Rect roi = endpoint_bounds.value_or(bounds.value_or(Rect{0, 0, c.width, c.height}));
    if (roi.width < 0 || roi.height < 0)
        throw std::invalid_argument("JointLine Paint invalid scope");
    const auto raw = [](std::int64_t n) { return integer(double(n) * 16); };
    Scope scope;
    std::optional<BinaryMask> merged;
    if (mask && (mask->width() != c.width || mask->height() != c.height))
        throw std::invalid_argument("JointLine Paint mask dimensions mismatch");
    if (native_scope)
        scope = *native_scope;
    else if (selection) {
        if (!selection->has_materialized_mask())
            throw std::invalid_argument("JointLine Paint missing selection carrier");
        charge(storage,
               ((std::uint64_t(c.width) + 31) / 32) * c.height * 4 +
                   ((std::uint64_t(c.width) + 255) / 256) * ((std::uint64_t(c.height) + 255) / 256),
               retas::capacity::bytes, "JointLine Paint selection storage limit");
        const auto sb = selection->bounds();
        const auto left = std::max<std::int64_t>({0, roi.x, sb.x}), top = std::max<std::int64_t>({0, roi.y, sb.y}),
                   right = std::min<std::int64_t>(
                       {c.width, std::int64_t(roi.x) + roi.width, std::int64_t(sb.x) + sb.width}),
                   bottom = std::min<std::int64_t>(
                       {c.height, std::int64_t(roi.y) + roi.height, std::int64_t(sb.y) + sb.height});
        if (left < right && top < bottom)
            budget.charge(std::uint64_t(right - left) * std::uint64_t(bottom - top));
        merged.emplace(c.width, c.height);
        for (auto y = top; y < bottom; ++y) {
            budget.charge();
            for (auto x = left; x < right; ++x)
                if (selection->contains(int(x), int(y)) && (!mask || mask->test(int(x), int(y))))
                    merged->set(int(x), int(y));
        }
        scope = Scope::masked(*merged, 16, {0, 0}, roi, budget);
    } else
        scope = mask ? Scope::masked(*mask, 16, {0, 0}, roi, budget)
                     : Scope::rectangle({raw(roi.x), raw(roi.y), raw(std::int64_t(roi.x) + roi.width),
                                         raw(std::int64_t(roi.y) + roi.height)});
    Editor e(a.base, &a, layer, BorderOwnerTag{}, wire, nodes, refs, storage, work, stop);
    vector_boundary_detail::Integrator context(e);
    const auto regions = a.border.regions;
    VectorBounds context_dirty, caller_dirty;
    // 57F310 freezes physical Region occurrence order. A retired snapshot
    // entry is skipped; a reused live slot is consumed like the native pointer.
    for (int id : regions) {
        budget.charge(128);
        const auto found = std::ranges::find(a.regions, id, &VectorPoolRecord<VectorArchiveRegion>::index);
        if (found == a.regions.end())
            continue;
        auto box = found->value.outer.archived_bounds;
        // 5A1B70 keys on member count, not saved outer-box positivity.
        if (found->value.outer.members.empty()) {
            box = {};
            for (int hole : found->value.holes)
                unite(box, e.value(a.loops, hole).archived_bounds);
        }
        if (positive(box) && !overlap(box, {raw(roi.x), raw(roi.y), raw(std::int64_t(roi.x) + roi.width),
                                            raw(std::int64_t(roi.y) + roi.height)}))
            continue;
        const auto closed = vector_boundary_detail::close_gaps(context, id, radius, scope, true);
        unite(context_dirty, closed.context_dirty);
        result.storage_changed |= closed.storage_changed;
        if (closed.processed) {
            result.performed = true;
            ++result.connectors;
            unite(caller_dirty, box);
        }
    }
    context.publish();
    if (!result.storage_changed && !result.performed)
        return result;
    store_vector_paint_archive(layer, a);
    std::uint64_t output = layer.specific.size();
    for (const auto& p : layer.planes)
        charge(output, p.specific.size(), retas::capacity::section, "JointLine Paint output wire limit");
    if (output > retas::capacity::section)
        throw std::length_error("JointLine Paint output wire limit");
    // 6043B0 captures the converter's damage independently of5B22C0 BOOL.
    unite(context_dirty, caller_dirty);
    if (positive(context_dirty))
        result.dirty = damage(context_dirty);
    vector_tool_output_detail::admit_output(layer, &a, storage, work, stop);
    budget.charge();
    d.layers[std::size_t(d.current_layer)] = std::move(layer);
    return result;
}
}  // namespace retas::vector_joint_region_detail
