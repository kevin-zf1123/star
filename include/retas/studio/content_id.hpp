#pragma once
#include <array>
#include <cstdint>
#include <span>
namespace retas::studio {
using ContentId = std::array<std::uint8_t, 32>;
// Also verifies the payload checksum in imported Stylos backups. Document
// identity, editing history and external-file conflicts use separate checks.
ContentId content_id(std::span<const std::uint8_t>);
}  // namespace retas::studio
