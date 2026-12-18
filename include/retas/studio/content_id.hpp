#pragma once
#include <array>
#include <cstdint>
#include <span>
namespace retas::studio {
using ContentId = std::array<std::uint8_t, 32>;
// Used only for locating disposable render results. Document identity, editing
// history and external-file conflict checks do not depend on this digest.
ContentId content_id(std::span<const std::uint8_t>);
} // namespace retas::studio
