#pragma once
#include "retas/document.hpp"
namespace retas::studio {
// Internal transient input, never a CEL save. Excludes thumbnails, undo
// stacks, paths and originals. Live vector pools bypass save/load normalization.
Bytes encode_render_input(const DocumentData&);
DocumentData decode_render_input(std::span<const std::uint8_t>);
}  // namespace retas::studio
