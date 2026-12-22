#include "vector_fill_menu_transfer.hpp"
namespace retas::vector_fill_menu_detail {
namespace {
VectorBounds source_bounds(const VectorPaintArchive& a, vector_probe_detail::Budget b) {
    for (int id : a.border.regions) {
        b.charge();
        b.charge(a.regions.size() + 1);
        const auto found = std::ranges::find(a.regions, id, &VectorPoolRecord<VectorArchiveRegion>::index);
        if (found == a.regions.end())
            throw std::invalid_argument("Fill selection dead Region");
        const auto& r = found->value;
        if (!r.outer.members.empty())
            continue;
        VectorBounds box;
        for (int h : r.holes) {
            b.charge(a.loops.size() + 1);
            const auto i = std::ranges::find(a.loops, h, &VectorPoolRecord<VectorArchiveLoop>::index);
            if (i == a.loops.end())
                throw std::invalid_argument("Fill selection dead hole");
            vector_graph_detail::unite(box, i->value.archived_bounds);
        }
        return box;
    }
    return {};
}
}  // namespace
TransferResult transfer(vector_boundary_detail::Integrator& target, const VectorPaintArchive& source,
                        const Layer& owner, const std::vector<int>& selected, std::array<int, 2> source_origin,
                        const std::map<std::size_t, std::size_t>& planes) {
    auto& e = target.geometry();
    e.budget.charge();
    auto from = owner.common;
    from.x = source_origin[0];
    from.y = source_origin[1];
    const auto matrix = vector_copy_detail::between(from, source.border.common.resolution, e.layer.common,
                                                    target.paint().border.common.resolution);
    TransferResult result;
    auto box = vector_copy_detail::bounds(source_bounds(source, e.budget), matrix);
    result.converter_dirty = box;
    auto affected = vector_boundary_detail::query_candidates(target, box);
    vector_boundary_detail::SourceCopySettings settings;
    settings.planes = planes;
    settings.matrix = matrix;
    settings.selected = selected;
    auto copied = vector_boundary_detail::copy_source(target, source, owner, settings);
    result.selected_regions = std::move(copied.selected_regions);
    if (!affected.regions.empty()) {
        auto repair =
            vector_boundary_detail::run(e, vector_boundary_detail::source_pointer_ordered_models(copied),
                                        affected.models, affected.regions, target.line_planes(), target.face_planes());
        vector_graph_detail::unite(
            result.converter_dirty,
            target.commit_regions(repair, copied.new_regions, affected.regions, false, &result.selected_regions));
    }
    target.merge_exteriors_once(result.converter_dirty);
    target.publish();
    return result;
}
}  // namespace retas::vector_fill_menu_detail
