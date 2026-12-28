#pragma once
#include "stylos_ink.hpp"

namespace retas::ink_detail {
// A whole native line with no dependency on existing lines. Only valid for
// independent strokes and outlines without a magnet or selection.
std::unique_ptr<Document> isolated_owner(const DocumentData&);
bool append_line(Layer& target, const Layer& line);
// Append the independent graph of a copied drawing plane. Existing target
// records retain their IDs. Return the offsets for material brush bindings.
using PoolOffsets = std::array<std::int64_t, 6>;
bool append_plane_graph(Layer& target, const Layer& source, PoolOffsets& offsets, bool target_ink = false);
}  // namespace retas::ink_detail
