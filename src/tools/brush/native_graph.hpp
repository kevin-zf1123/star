#pragma once
#include "../../vector/edit/vector_graph_edit.hpp"

namespace retas::brush::vector_ink {
// The editable owner is a candidate. Publish only after the graph and
// child lists agree and the new geometry caches have been rebuilt.
struct Mutation {
    Layer& layer;
    VectorLineArchive graph;
    std::uint64_t wire{}, nodes{}, refs{}, storage{}, work{};
    vector_graph_detail::Editor edit;
    explicit Mutation(Layer& l)
        : layer(l), graph(decode_vector_line_archive(layer)),
          edit(graph, nullptr, layer, layer.current_plane, wire, nodes, refs, storage, work, {}) {
        // Releasing an old key before creating its successor must not
        // underflow the live-node budget. Some owners have raster helpers
        // alongside the editable vector children.
        wire = vector_graph_detail::drawing_wire_size(layer);
        nodes = graph.vertices.size() + graph.scales.size() + graph.subcurves.size() + graph.models.size() +
                graph.crosspoints.size() + graph.lines.size();
        for (const auto& entry : graph.vertices)
            refs += entry.value.subcurves.size();
        for (const auto& entry : graph.subcurves)
            refs += entry.value.scales.size();
        for (const auto& entry : graph.models) {
            refs += entry.value.subcurves.size();
            for (auto id : entry.value.crosspoints)
                refs += id >= 0;
        }
        for (const auto& entry : graph.lines)
            refs += entry.value.members.size();
        refs += edit.owner.vertices.size() + edit.owner.models.size() + edit.owner.lines.size();
        edit.use_drawing_limits();
        edit.indexed_lookup = true;
    }
    void publish() {
        edit.owner.publish(layer.planes.at(layer.current_plane), nullptr);
        layer.specific = encode_vector_line_archive(graph);
        for (std::size_t k = 0; k < graph.high_water.size(); ++k)
            layer.runtime_vector_high_water[k] =
                std::max(layer.runtime_vector_high_water[k].value_or(-1), graph.high_water[k]);
    }
};
}  // namespace retas::brush::vector_ink
