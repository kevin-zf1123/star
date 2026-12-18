#pragma once
#include <cstddef>
#include <functional>
#include <stop_token>

namespace retas::canvas {
// A synchronous batch, called only by an image worker. Disjoint jobs read
// immutable pixels and each own their destination. Exceptions travel back to
// the owner before it can publish or free any of those destinations.
void parallel_tiles(std::size_t count, bool enabled, std::stop_token,
                    const std::function<void(std::size_t)>&);
} // namespace retas::canvas
