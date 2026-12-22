#pragma once
#include "vector_graph_edit.hpp"
namespace retas::vector_joint_detail {
// 5AFC70: merge the native sampled overlap corridor, retaining source material.
bool connect(vector_graph_detail::Editor&, int& line, std::size_t plane, const vector_probe_detail::Scope&, int gap,
             int smooth, std::map<int, std::size_t>& line_planes, std::map<int, int>& next_slots, VectorBounds& dirty);
// 57F0D0: plateau existing width nodes from the selected logical endpoint.
void smooth_width(vector_graph_detail::Editor&, int line, bool start, int distance);
// 581340 pass B: strict endpoint/chord gates, midpoint write, native normalizer.
bool close_loop(vector_graph_detail::Editor&, int line, const vector_probe_detail::Scope&, int gap,
                const std::map<int, std::size_t>& line_planes, VectorBounds& dirty);
}  // namespace retas::vector_joint_detail
