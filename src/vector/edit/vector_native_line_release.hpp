#pragma once
#include <cstddef>
#include <span>
namespace retas {
struct VectorPaintArchive;
}
namespace retas::vector_graph_detail {
struct Editor;
}
namespace retas::vector_native_line_detail {
// Complete ordinary Vert owner/attachment admission precedes candidate edits.
// The explicit plane also proves that the Editor owns the requested child.
void preflight(vector_graph_detail::Editor&, std::size_t plane, const VectorPaintArchive* companions = nullptr,
               std::span<const std::size_t> resetting = {});
// 59C4E0 ->59CBF0 ->5A0D20, then545800. Releases MC slots before
// their start/end CPs and endpoint-first Vertex/SC/Scale destruction.
// The caller must first preflight the complete target and discard exceptions.
void erase_line(vector_graph_detail::Editor&, int line);
// 646640: physical MCs, residual owned Vertices, then physical LCs.
// Neither helper encodes the owner, publishes a plane, or owns history.
void reset_plane(vector_graph_detail::Editor&);
}  // namespace retas::vector_native_line_detail
