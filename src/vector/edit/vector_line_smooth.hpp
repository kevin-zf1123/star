#pragma once
#include "vector_graph_edit.hpp"
namespace retas::vector_smooth_detail {
// 5D0120/5CFEE0: caller has already admitted a live LC. Native processed
// semantics are independent of numerical delta. The same Scope is borrowed
// through corner, pair fitting and width pruning; WholeLine only skips those
// inner gates. General normalization owns final CP/cache repair.
void smooth(vector_graph_detail::Editor&, int line, int level, int selector, bool whole_line,
            const vector_probe_detail::Scope&, const std::map<int, std::size_t>& line_planes, VectorBounds& dirty);
// Join only the two spans incident to a single independent vertex.
bool join_at_vertex(vector_graph_detail::Editor&, int line, int vertex);
bool remove_point(vector_graph_detail::Editor&, int line, int vertex);
// 5CFC10 and5CEB20 are exposed internally for direct boundary contracts.
bool corner(vector_graph_detail::Editor&, int line, int selector, bool whole_line, const vector_probe_detail::Scope&);
bool propose(vector_graph_detail::Editor&, int left, int right, bool validate, int level, int selector,
             VectorFaceVertex& output);
}  // namespace retas::vector_smooth_detail
