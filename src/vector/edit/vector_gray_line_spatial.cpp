#include "retas/capacity.hpp"
#include "vector_gray_line_spatial.hpp"
#include "vector_graph_edit.hpp"

namespace retas::vector_gray_detail {
GraySpatialResult gray_spatial(VectorLineArchive& graph, VectorPaintArchive* paint, Layer& layer, std::size_t plane,
                               const vector_probe_detail::Scope& scope, std::uint64_t color, std::uint64_t& wire,
                               std::uint64_t& nodes, std::uint64_t& references, std::uint64_t& storage,
                               std::uint64_t& work, std::stop_token stop) {
    using namespace vector_material_detail;
    vector_probe_detail::Budget budget{work, stop};
    budget.charge();
    if (!scope.configured)
        throw std::invalid_argument("GrayLine spatial edit requires an actual scope");
    if (paint && &paint->base != &graph)
        throw std::invalid_argument("GrayLine spatial edit requires its Paint base graph");
    // 5D8A00 saves the original last LC and next pointer before each cut.
    // Newly allocated selected/residual LC records are not visited again.
    const auto& child = layer.planes.at(plane);
    Reader source(child.specific);
    if ((child.family & 0x00f00000u) == 0x00200000u) {
        (void)source.section();  // Vertex/MC owner section is not copied here.
        source = source.section();
    } else if (!paint) {
        throw std::invalid_argument("GrayLine pure Line requires its Paint Border owner");
    }
    const auto count = source.i32();
    source.require_count(count, sizeof(int), retas::capacity::count);
    charge(storage, std::uint64_t(count) * sizeof(int), max_bytes, "GrayLine original LC snapshot size overflow");
    budget.charge(std::uint64_t(count));
    std::vector<int> original_lines;
    original_lines.reserve(std::size_t(count));
    for (int i = 0; i < count; ++i)
        original_lines.push_back(source.i32());
    const auto cut = vector_color_detail::cut_lines(graph, paint, layer, plane, original_lines, scope, wire, nodes,
                                                    references, storage, work, stop);
    GraySpatialResult result;
    result.context = cut.dirty;
    const auto opaque = color | 0xffff000000000000ull;
    for (const int id : cut.selected) {
        budget.charge(graph.lines.size());
        auto& line = vector_graph_detail::record(graph.lines, id).value;
        line.color = opaque;
        vector_graph_detail::unite(result.changed, line.archived_bounds);
        result.performed = true;  // Equal color still accepts this selected LC.
    }
    budget.charge();
    // Positive context is independent of selected-count BOOL, including
    // internal endpoint snaps that change topology without recoloring.
    return result;
}
}  // namespace retas::vector_gray_detail
