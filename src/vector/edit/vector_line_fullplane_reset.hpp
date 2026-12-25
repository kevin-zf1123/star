#pragma once
#include "retas/vector_geometry.hpp"
#include <cstddef>
#include <span>
namespace retas {
struct VectorPaintArchive;
}
namespace retas::vector_graph_detail {
struct Editor;
}
namespace retas::vector_clear_detail {
struct ResetResult {
    bool performed{};
    std::uint64_t erased_lines{};
    VectorBounds context{};
};
// Ordinary646BA0/646640 Vert2121/2122 reset. Saved positive LC boxes
// contribute context only; eligible empty children still perform the reset.
// No Common flags, persistent Raster, history, or Document publication changes.
ResetResult reset_full_plane(vector_graph_detail::Editor&, std::size_t plane,
                             const VectorPaintArchive* companions = nullptr);
// The ordinary siblings share one graph and must pass admission before
// publishing any plane. Their physical order determines the live pool H.
ResetResult reset_full_planes(vector_graph_detail::Editor&, std::span<const std::size_t> planes);
}  // namespace retas::vector_clear_detail
