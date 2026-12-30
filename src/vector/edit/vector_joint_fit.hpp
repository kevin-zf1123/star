#pragma once
#include "vector_graph_edit.hpp"
#include <map>
#include <vector>

namespace retas::vector_joint_detail {
// Special junctions must be local even with a long correction interval
// or a large endpoint pairing gap. Coordinates are in sixteenths of a pixel.
inline constexpr int junction_radius = 4 * 16;
// Paths run from each original tip to the exact retained anchor. Geometry
// is in document pixels so the overlay can share the canvas transform.
struct JoinPreview {
    std::vector<std::vector<VectorPoint>> ends;
};
struct JoinBoundary {
    int line{}, subcurve{};
    bool start{};
    float parameter{};
    VectorFaceVertex anchor{};
};
struct JoinArc {
    VectorFaceVertex control, end;
    struct Width {
        float parameter;
        double radius;
    };
    std::vector<Width> widths;
};
struct JoinFit {
    JoinBoundary left, right;
    std::vector<JoinArc> arcs;
    // Existing scale keys in a tapered tip that extends past the geometry cut.
    std::vector<std::pair<int, double>> tip_radii;
};
// Distances use the native 1/16-pixel grid. Plan both cuts before touching
// the graph so a degenerate pair can be skipped without consuming its tips.
std::optional<JoinFit> fit_tips(vector_graph_detail::Editor&, int first, bool first_start, int second,
                                bool second_start, double reach, double endpoint_weight,
                                JoinPreview* preview = nullptr);
// Cross-plane contacts retain two independent graph owners and materials.
// The tangent points from the fitted line into its neighbour, in raw units.
std::optional<JoinFit> fit_to_point(vector_graph_detail::Editor&, int line, bool start, VectorFaceVertex target,
                                    VectorPoint tangent, double reach, double weight, JoinPreview*);
std::optional<VectorFaceVertex> nearby_corner(VectorFaceVertex first, VectorPoint out, VectorFaceVertex second,
                                              VectorPoint in);
void splice_to_point(vector_graph_detail::Editor&, const JoinFit&, const std::map<int, std::size_t>& planes);
void splice_tips(vector_graph_detail::Editor&, const JoinFit&, const std::map<int, std::size_t>& planes);
}  // namespace retas::vector_joint_detail
