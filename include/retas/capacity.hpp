#pragma once
#include <cstddef>
#include <cstdint>
#include <limits>

// Representability of existing counters, contiguous buffers and archive fields.
// Actual allocations and caller-supplied budgets are handled by their owners.
namespace retas::capacity {
inline constexpr std::uint64_t counter = (std::numeric_limits<std::uint64_t>::max)();
inline constexpr std::uint64_t bytes = (std::numeric_limits<std::ptrdiff_t>::max)();
inline constexpr std::uint64_t pixels = bytes / sizeof(std::uint64_t);
// A document coordinate is stored in sixteenths of a pixel in a signed word.
inline constexpr std::int32_t extent = (std::numeric_limits<std::int32_t>::max)() / 16;
inline constexpr std::int32_t count = (std::numeric_limits<std::int32_t>::max)();
inline constexpr std::uint64_t section = (std::numeric_limits<std::uint32_t>::max)();
}  // namespace retas::capacity
