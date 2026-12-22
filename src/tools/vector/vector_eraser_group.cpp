#include "retas/capacity.hpp"
#include "vector_eraser_group.hpp"
#include "../../vector/edit/vector_graph_edit.hpp"
#include "../../vector/geometry/vector_mask_contour.hpp"
#include "../../vector/geometry/vector_mask_region.hpp"
#include "../../vector/vector_tool_selection.hpp"
#include <limits>

namespace retas::vector_eraser_detail {
namespace {
int integer(std::int64_t n) {
    if (n < INT32_MIN || n > INT32_MAX)
        throw std::invalid_argument("Region Eraser coordinate exceeds signed32");
    return int(n);
}
bool positive(VectorBounds b) {
    return b.left < b.right && b.top < b.bottom;
}
VectorBounds intersection(VectorBounds a, VectorBounds b) {
    return {std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right), std::min(a.bottom, b.bottom)};
}
}  // namespace
bool region_target(const Layer& l) {
    return l.current_plane >= 0 && l.current_plane < int(l.planes.size()) &&
           (l.planes[std::size_t(l.current_plane)].family == 0x22100001 ||
            l.planes[std::size_t(l.current_plane)].family == 0x22100002);
}
void admit_region_target(const Layer& l, int mode) {
    if ((l.family != 0x21200000 && l.family != 0x20800000) || mode < 0 || mode > 2)
        throw std::invalid_argument("Grouped Region Eraser requires native Paint212/Select208 target and mode0..2");
    // 53B9B0 selects the current Paint child, not every child of its owner.
    // 5DB770 counts Paint children for ALL; Line siblings retain their own
    // intrusive lists and may protect the shared Border from dissolution.
    for (const auto& p : l.planes)
        if (p.opaque || p.raster ||
            (p.family != 0x22100001 && p.family != 0x22100002 && p.family != 0x21110001 && p.family != 0x21120001 &&
             p.family != 0x21210001 && p.family != 0x21220001))
            throw std::invalid_argument("Grouped Region Eraser requires typed Paint or Line children");
}
WholeRegionResult erase_point_regions(vector_boundary_detail::Integrator& context,
                                      const vector_probe_detail::Scope& scope, const std::vector<std::size_t>& planes,
                                      double document_dpi) {
    auto& target = context.geometry();
    const auto budget = target.budget;
    auto traced =
        vector_mask_detail::trace(scope, target.storage, budget, vector_mask_detail::ContourProfile::PolylineOutline);
    if (traced.lines.empty())
        return {};
    // Only numeric carrier metadata is consumed. Do not multiply arbitrary
    // source name/suffix blobs into four scratch CommonElement snapshots.
    Layer owner;
    owner.family = 0x21200000;
    owner.common.width = target.layer.common.width;
    owner.common.height = target.layer.common.height;
    owner.common.depth = target.layer.common.depth;
    owner.common.x = target.layer.common.x;
    owner.common.y = target.layer.common.y;
    owner.common.resolution = document_dpi;
    owner.current_plane = 0;
    VectorPaintArchive scratch;
    scratch.base = std::move(traced.graph);
    scratch.face_high_water.fill(-1);
    scratch.border.common = owner.common;
    scratch.border.common.width = scratch.border.common.height = scratch.border.common.depth = 0;
    scratch.border.common.resolution = numeric_detail::binary64(document_dpi * 16);
    scratch.border.vertices = std::move(traced.vertices);
    scratch.border.models = std::move(traced.models);
    Plane paint, line;
    paint.family = 0x22100001;
    paint.common = scratch.border.common;
    Writer empty;
    for (int i = 0; i < 3; ++i)
        empty.i32(0);
    paint.specific = empty.data;
    line.family = 0x21110001;
    line.common = paint.common;
    Writer ids;
    ids.i32(int(traced.lines.size()));
    for (int id : traced.lines)
        ids.i32(id);
    line.specific = ids.data;
    owner.planes = {paint, line};
    auto& a = scratch.base;
    std::uint64_t nodes = a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() +
                          a.crosspoints.size() + a.lines.size(),
                  refs = scratch.border.vertices.size() + scratch.border.models.size() + traced.lines.size();
    for (const auto& v : a.vertices)
        refs += v.value.subcurves.size();
    for (const auto& s : a.subcurves)
        refs += s.value.scales.size();
    for (const auto& m : a.models)
        refs += m.value.subcurves.size() + std::ranges::count_if(m.value.crosspoints, [](int id) { return id >= 0; });
    for (const auto& l : a.lines)
        refs += l.value.members.size();
    vector_material_detail::charge(nodes, 0, retas::capacity::counter, "Point Region scratch record limit");
    vector_material_detail::charge(refs, 0, retas::capacity::counter, "Point Region scratch reference limit");
    std::uint64_t wire = 8192 + 256 * nodes + 16 * refs;
    vector_material_detail::charge(target.storage, 4 * wire, vector_material_detail::max_bytes,
                                   "Point Region scratch storage limit");
    budget.charge(4 * wire);
    vector_graph_detail::Editor e(a, &scratch, owner, vector_graph_detail::BorderOwnerTag{}, wire, nodes, refs,
                                  target.storage, budget.work, budget.stop);
    e.owner.lines = traced.lines;
    vector_boundary_detail::Integrator temporary(e);
    if (temporary.create_region() != 0)
        throw std::invalid_argument("Point Region scratch exterior identity is not zero");
    std::map<int, std::size_t> line_planes;
    for (int id : traced.lines)
        line_planes.emplace(id, 1);
    const auto converted = vector_mask_detail::materialize_samples(temporary, traced.lines, line_planes, 0, 0, false);
    temporary.publish();
    const auto copied = vector_selection_detail::transfer_regions(context, scratch, owner, converted.selected_regions);
    const auto deleted = vector_grouped_face_detail::delete_region_faces(context, copied.selected_regions, planes);
    WholeRegionResult out{deleted.erased_faces, deleted.storage_changed, deleted.immediate_dirty,
                          copied.converter_dirty};
    vector_graph_detail::unite(out.context_dirty, deleted.immediate_dirty);
    vector_graph_detail::unite(out.context_dirty, context.materialize_regions(copied.selected_regions));
    context.publish();
    budget.charge();
    return out;
}
WholeRegionResult erase_whole_regions(vector_boundary_detail::Integrator& context,
                                      const vector_probe_detail::Scope& scope, const std::vector<std::size_t>& planes) {
    // 5DBAD0: Whole0x222 and Trim0x212 both clear bits0/2. In this
    // Paint-only domain bit0x10 has no consumer; both use Region ANY hits.
    auto& e = context.geometry();
    auto& paint = context.paint();
    const auto budget = e.budget;
    vector_probe_detail::PaintGraph graph(paint, budget);
    std::vector<int> pending;
    vector_material_detail::charge(e.storage, paint.border.regions.size() * sizeof(int),
                                   vector_material_detail::max_bytes, "Region Eraser staging size overflow");
    pending.reserve(paint.border.regions.size());
    for (int id : paint.border.regions) {
        budget.charge();
        const auto& r = e.value(paint.regions, id);
        if (graph.matches(r, scope, false, paint.border.common.resolution, e.storage, budget))
            pending.push_back(id);
    }
    const auto deleted = vector_grouped_face_detail::delete_region_faces(context, pending, planes);
    WholeRegionResult out{deleted.erased_faces, deleted.storage_changed, deleted.immediate_dirty,
                          deleted.immediate_dirty};
    // 5DB770 always consumes the ORIGINAL Region array, independently of BOOL.
    vector_graph_detail::unite(out.context_dirty, context.materialize_regions(pending));
    context.publish();
    budget.charge();
    return out;
}
bool cleanup_region_selection(BinaryMask& mask, const RegionSelection& selection, std::array<int, 2> size,
                              const CommonElement& owner, Rect working, int scale, vector_probe_detail::Budget budget,
                              double bitmap_dpi, double selection_dpi) {
    if (selection.state == SelectionLayerState::Cleared || selection.state == SelectionLayerState::FullPlane)
        return true;
    if (bitmap_dpi == 0)
        bitmap_dpi = numeric_detail::binary64(owner.resolution * scale);
    if (selection_dpi == 0)
        selection_dpi = selection_carrier_dpi(selection, owner.resolution);
    if (!std::isfinite(bitmap_dpi) || bitmap_dpi <= 0 || !std::isfinite(selection_dpi) || selection_dpi <= 0)
        throw std::invalid_argument("Invalid selection cleanup DPI");
    if (bitmap_dpi < selection_dpi)
        return false;
    const double ratio = std::trunc(numeric_detail::binary64(bitmap_dpi / selection_dpi));
    if (!std::isfinite(ratio) || ratio < 1 || ratio > INT32_MAX)
        throw std::invalid_argument("Selection cleanup integer scale exceeds bounded domain");
    scale = int(ratio);
    const auto dx = std::int64_t(selection.origin[0]) - owner.x, dy = std::int64_t(selection.origin[1]) - owner.y;
    const int ox = integer(dx * scale), oy = integer(dy * scale);
    VectorBounds requested{integer(std::int64_t(working.x) - dx), integer(std::int64_t(working.y) - dy),
                           integer(std::int64_t(working.x) + working.width - dx),
                           integer(std::int64_t(working.y) + working.height - dy)};
    const VectorBounds pullback{integer(-std::int64_t(ox) / scale), integer(-std::int64_t(oy) / scale),
                                integer((std::int64_t(mask.width()) - ox) / scale),
                                integer((std::int64_t(mask.height()) - oy) / scale)};
    requested = intersection(requested, pullback);
    if (!positive(requested))
        return false;
    const auto area = intersection(requested, {0, 0, size[0], size[1]});
    bool visited = false;
    if (positive(area))
        budget.charge(std::uint64_t(area.right - area.left) * (area.bottom - area.top) *
                      (1 + std::uint64_t(scale) * scale));
    const auto to_dst = [&](VectorBounds b) {
        return intersection({integer(std::int64_t(ox) + std::int64_t(scale) * b.left),
                             integer(std::int64_t(oy) + std::int64_t(scale) * b.top),
                             integer(std::int64_t(ox) + std::int64_t(scale) * b.right),
                             integer(std::int64_t(oy) + std::int64_t(scale) * b.bottom)},
                            {0, 0, mask.width(), mask.height()});
    };
    for (int sy = area.top / 256; positive(area) && sy <= (area.bottom - 1) / 256; ++sy) {
        for (int sx = area.left / 256; sx <= (area.right - 1) / 256; ++sx) {
            budget.charge();
            const auto block = intersection(area, {sx * 256, sy * 256, (sx + 1) * 256, (sy + 1) * 256});
            const bool source_block = selection.mask
                                          ? selection.mask->block_present(sx, sy)
                                          : std::int64_t(selection.bounds.x) < (sx + 1) * 256 &&
                                                std::int64_t(selection.bounds.x) + selection.bounds.width > sx * 256 &&
                                                std::int64_t(selection.bounds.y) < (sy + 1) * 256 &&
                                                std::int64_t(selection.bounds.y) + selection.bounds.height > sy * 256;
            const auto dest = to_dst(block);
            if (!source_block)
                visited = true;
            if (!positive(dest))
                continue;
            for (int ty = dest.top / 256; ty <= (dest.bottom - 1) / 256; ++ty)
                for (int tx = dest.left / 256; tx <= (dest.right - 1) / 256; ++tx) {
                    budget.charge();
                    if (!mask.block_present(tx, ty))
                        continue;
                    visited = true;
                    const auto tile = intersection(dest, {tx * 256, ty * 256, (tx + 1) * 256, (ty + 1) * 256});
                    if (!source_block) {
                        for (int y = tile.top; y < tile.bottom; ++y)
                            for (int x = tile.left; x < tile.right; ++x)
                                mask.set(x, y, false);
                        continue;
                    }
                    // 5E0B30 / 218A70 truncate the clipped edges anew for each
                    // destination tile. This matters when the scale does not divide 256.
                    const auto back = intersection(block, {integer((std::int64_t(tile.left) - ox) / scale),
                                                           integer((std::int64_t(tile.top) - oy) / scale),
                                                           integer((std::int64_t(tile.right) - ox) / scale),
                                                           integer((std::int64_t(tile.bottom) - oy) / scale)});
                    for (int y = back.top; y < back.bottom; ++y)
                        for (int x = back.left; x < back.right; ++x) {
                            if (selection.mask ? selection.mask->test(x, y) : selection.bounds.contains(x, y))
                                continue;
                            const auto clear = intersection(tile, to_dst({x, y, x + 1, y + 1}));
                            for (int yy = clear.top; yy < clear.bottom; ++yy)
                                for (int xx = clear.left; xx < clear.right; ++xx)
                                    mask.set(xx, yy, false);
                        }
                }
        }
    }
    // GetBlockArea(...,0) optimizes mapped blocks. Partial edge blocks are
    // clipped to the actual GetRect extent; no clear cursor allocates.
    const VectorBounds mapped{integer(std::int64_t(ox) + std::int64_t(scale) * requested.left),
                              integer(std::int64_t(oy) + std::int64_t(scale) * requested.top),
                              integer(std::int64_t(ox) + std::int64_t(scale) * requested.right),
                              integer(std::int64_t(oy) + std::int64_t(scale) * requested.bottom)};
    const auto clipped = intersection(mapped, {0, 0, mask.width(), mask.height()});
    if (!positive(clipped))
        return false;
    for (int ty = clipped.top / 256; ty <= (clipped.bottom - 1) / 256; ++ty)
        for (int tx = clipped.left / 256; tx <= (clipped.right - 1) / 256; ++tx) {
            budget.charge();
            if (!mask.block_present(tx, ty))
                continue;
            bool any = false;
            const int r = std::min(mask.width(), (tx + 1) * 256), b = std::min(mask.height(), (ty + 1) * 256);
            budget.charge(std::uint64_t(r - tx * 256) * (b - ty * 256));
            for (int y = ty * 256; y < b && !any; ++y)
                for (int x = tx * 256; x < r; ++x)
                    if (mask.test(x, y)) {
                        any = true;
                        break;
                    }
            if (!any)
                mask.release_block(tx, ty);
        }
    return visited;
}
void cleanup_region_selection_4x(BinaryMask& mask, const RegionSelection& selection, std::array<int, 2> size,
                                 const CommonElement& owner, Rect working, vector_probe_detail::Budget budget) {
    cleanup_region_selection(mask, selection, size, owner, working, 4, budget);
}
}  // namespace retas::vector_eraser_detail
