#pragma once
#include "retas/effect_stack.hpp"

namespace retas::fx {
struct Statistics {
    std::array<std::array<std::uint64_t, 256>, 3> histogram{};
    std::array<std::uint64_t, 3> sum{};
    std::uint64_t count{};
};
Statistics analyze(std::span<const std::uint8_t> rgba);
Plan prepare(Grid, const Stack&, const Statistics*);
}  // namespace retas::fx
