#pragma once
#include "retas/brush/dga.hpp"

namespace retas::brush {
// These records already belong to the supplied plane topology. This private
// overload avoids reparsing bytes produced by the same native edit.
std::vector<NativeStroke> projected_strokes(const Layer&, std::size_t plane, const VectorLineArchive&);
}  // namespace retas::brush
