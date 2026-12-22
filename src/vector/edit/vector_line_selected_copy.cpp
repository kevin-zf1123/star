#include "vector_line_selected_copy.hpp"

namespace retas::vector_line_selection_detail {
SelectedPureLineResult replace_selected_pure_line(vector_graph_detail::Editor& source, std::size_t source_plane,
                                                  int source_line, vector_boundary_detail::Integrator& destination,
                                                  std::size_t destination_plane,
                                                  const vector_probe_detail::Scope& scope) {
    using namespace vector_graph_detail;
    auto& target = destination.geometry();
    source.budget.charge();
    target.budget.charge();
    const auto vertex = [](unsigned f) { return f == 0x21210001 || f == 0x21220001; };
    const auto pure = [](unsigned f) { return f == 0x21110001 || f == 0x21120001; };
    const auto& from = source.layer;
    const auto& to = target.layer;
    if (&source.a == &target.a || &source.storage != &target.storage || &source.budget.work != &target.budget.work ||
        source.paint || source.owner.border_owner || !source.owner.vertex_plane || from.opaque ||
        from.family != 0x20000200 || !target.paint || !target.owner.border_owner || to.opaque ||
        (to.family != 0x21200000 && to.family != 0x20800000) || source_plane >= from.planes.size() ||
        destination_plane >= to.planes.size() || from.planes[source_plane].opaque ||
        to.planes[destination_plane].opaque || !vertex(from.planes[source_plane].family) ||
        !pure(to.planes[destination_plane].family) || !std::isfinite(from.common.resolution) ||
        from.common.resolution <= 0 || !std::isfinite(from.planes[source_plane].common.resolution) ||
        from.planes[source_plane].common.resolution != numeric_detail::binary64(from.common.resolution * 16) ||
        !std::isfinite(to.common.resolution) || to.common.resolution <= 0 ||
        !std::isfinite(to.planes[destination_plane].common.resolution) ||
        to.planes[destination_plane].common.resolution != numeric_detail::binary64(to.common.resolution * 16) ||
        target.paint->border.common.resolution != to.planes[destination_plane].common.resolution ||
        std::ranges::count(source.owner.lines, source_line) != 1)
        throw std::invalid_argument(
            "Selected pure Line requires distinct native16 Temp/Paint owners and shared budgets");
    SelectedPureLineResult result;
    const auto& original = source.line(source_line);
    if (original.members.empty())
        return result;
    Graph graph(source.a, source.budget, source.platform);
    if (!graph.line_matches(original, scope, false, source.budget))
        return result;
    auto extracted = vector_eraser_detail::extract_point_selection(source, source_plane, source_line, scope);
    result.processed = true;
    result.source_dirty = extracted.immediate_dirty;
    result.context_dirty = extracted.context_dirty;
    result.source_lines = std::move(extracted.source_lines);
    result.temporary_lines = std::move(extracted.selected_lines);
    if (!result.temporary_lines.empty()) {
        vector_line_paint_detail::ConversionSettings settings;
        settings.planes = {{source_plane, destination_plane}};
        // The extractor publishes the live child lists. copy_line_occurrences
        // consumes those lists and this actual archive, never Layer.specific.
        auto converted = vector_line_paint_detail::convert_lines(destination, source.a, source.layer,
                                                                 result.temporary_lines, settings);
        result.destination_lines = std::move(converted.line_occurrences);
        result.destination_dirty = converted.context_dirty;
        unite(result.context_dirty, converted.context_dirty);
        // The physical argument is option 0. UnionRect pops both stack arguments.
        // 59C5A0 clears only LC membership/backpointers: the Temp graph survives
        // until its owning scratch layer is reset. Do not use deep erase_line.
        for (int id : result.temporary_lines) {
            source.budget.charge();
            auto& line = source.line(id);
            for (auto member : line.members) {
                source.budget.charge();
                auto& model = source.model(member.model);
                if (model.line != id)
                    throw std::invalid_argument("Selected temporary LC lost reciprocal MC ownership");
                model.line = -1;
            }
            line.members.clear();
            Editor::remove(source.owner.lines, id);
            source.erase(source.a.lines, 5, id);
        }
        source.owner.publish(source.layer.planes[source_plane], nullptr);
    }
    source.budget.charge();
    target.budget.charge();
    return result;
}
}  // namespace retas::vector_line_selection_detail
