#pragma once
#include <cstdint>
namespace retas::studio {
// A gallery image can share the same pixels as a cel. The display decision
// belongs to the draw call, so the document profile never changes the gallery.
inline constexpr std::uint64_t gallery_source = UINT64_MAX;
}  // namespace retas::studio
