#pragma once
#include <cstdint>

namespace retas::studio {
// The ordinary eraser still uses the native plane filter. A through
// eraser addresses all editable planes within this boundary.
enum class EraseScope : std::uint8_t { Layer, Group, All };
}  // namespace retas::studio
