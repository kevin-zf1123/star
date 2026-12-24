#pragma once
#include "retas/studio/gesture.hpp"
#include "../../tools/vector/drawing_index.hpp"

namespace retas::vector_joint_detail {
struct JoinPreview;
}
namespace retas::studio {
struct JoinedLayer {
    std::size_t layer{};
    std::shared_ptr<const drawing_edit::Index> index;
    drawing_edit::Workspace patch;
};
using JoinIndices = std::map<std::size_t, std::shared_ptr<const drawing_edit::Index>>;
// Operate only on detached regional graphs. Both the feedback worker and
// release use the same scope, pairing and clipping decisions.
std::vector<JoinedLayer> join_planes(const Document&, const StrokeOptions&, Rect, const BinaryMask*, JoinIndices&,
                                     vector_joint_detail::JoinPreview* = nullptr);
}  // namespace retas::studio
