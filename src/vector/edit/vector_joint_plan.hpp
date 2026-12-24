#pragma once
#include "retas/joint_line.hpp"
#include "../geometry/vector_probe.hpp"
#include <set>
#include <span>

namespace retas::brush {
struct Stroke;
}
namespace retas::vector_joint_detail {
// Each layer has its own pool ids. A native weld may reference two vertices
// only within one plane. Across planes we carry a position and direction, never
// a foreign vertex id.
struct Contact {
    int vertex{}, other{-1};
    VectorFaceVertex target{};
    VectorPoint tangent{};
    bool junction{};
};
struct JoinLayer {
    Layer* owner{};
    std::set<std::size_t> write, read;
    vector_probe_detail::Scope scope;
    std::map<std::size_t, std::vector<Contact>> contacts;
    // Offset to the active layer in sixteenths of a document pixel.
    VectorFaceVertex offset{};
};
struct Tip {
    std::size_t layer{}, plane{};
    int line{}, vertex{};
    VectorFaceVertex point{};
    VectorPoint inward{};
    std::uint64_t color{};
    const brush::Stroke* ink{};
    bool can_edit{}, reference{}, moved{};
};
std::vector<std::pair<std::size_t, std::size_t>> match_tips(std::span<const Tip>, int gap, const JointLineSettings&,
                                                            bool snap_moved, vector_probe_detail::Budget);
void plan_joins(std::span<JoinLayer>, int gap, const JointLineSettings&, StylosInputPlatform,
                vector_probe_detail::Budget);
bool transverse(VectorPoint, const vector_probe_detail::Curve&, double parameter);
}  // namespace retas::vector_joint_detail
