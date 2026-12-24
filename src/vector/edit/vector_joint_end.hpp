#pragma once
#include "vector_graph_edit.hpp"

namespace retas::vector_joint_detail {
using vector_graph_detail::Editor;
using vector_graph_detail::P;
inline P pos(Editor& e, int id) {
    const auto& v = e.vertex(id);
    return {v.x, v.y};
}
struct End {
    int line, model, sub, vertex;
    bool start, physical_start;
    std::size_t plane;
};
inline End endpoint(Editor& e, int lc, bool start, std::size_t plane) {
    const auto& l = e.line(lc);
    if (l.members.empty())
        throw std::invalid_argument("JointLine requires nonempty LC members");
    const auto member = start ? l.members.front() : l.members.back();
    const auto& m = e.model(member.model);
    if (m.subcurves.empty())
        throw std::invalid_argument("JointLine requires nonempty MC subcurves");
    const bool physical = (member.selector != 0) == start;
    const int sc = physical ? m.subcurves.front() : m.subcurves.back();
    return {lc, member.model, sc, physical ? e.sub(sc).vertex_a : e.sub(sc).vertex_b, start, physical, plane};
}

inline P inward_handle(Editor& e, const End& end, bool tangent) {
    const auto& sub = e.sub(end.sub);
    if (tangent && !(e.model(end.model).flags & 1)) {
        const P handle{sub.control_x, sub.control_y};
        if (handle != pos(e, end.vertex))
            return handle;
    }
    return pos(e, end.physical_start ? sub.vertex_b : sub.vertex_a);
}

}  // namespace retas::vector_joint_detail
