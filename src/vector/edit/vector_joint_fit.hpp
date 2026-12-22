#pragma once
#include "vector_graph_edit.hpp"
#include <map>
#include <vector>

namespace retas::vector_joint_detail {
struct JoinBoundary {
    int line{}, subcurve{};
    bool start{};
    float parameter{};
    VectorFaceVertex anchor{};
};
struct JoinArc {
    VectorFaceVertex control, end;
    double parameter{};
};
struct JoinFit {
    JoinBoundary left, right;
    std::vector<JoinArc> arcs;
};
// Distances use the native 1/16-pixel grid. Plan both cuts before touching
// the graph so a degenerate pair can be skipped without consuming its tips.
std::optional<JoinFit> fit_tips(vector_graph_detail::Editor&, int first, bool first_start, int second,
                                bool second_start, double reach, double endpoint_weight);
void splice_tips(vector_graph_detail::Editor&, const JoinFit&, const std::map<int, std::size_t>& planes);
}  // namespace retas::vector_joint_detail
