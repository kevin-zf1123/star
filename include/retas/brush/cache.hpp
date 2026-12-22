#pragma once
#include "engine.hpp"
namespace retas::brush {
struct TipCacheStats {
    std::size_t entries{}, bytes{};
    std::uint64_t hits{}, misses{};
    bool saved{};
};
// These operations affect derived tip data only. Copies of a style may
// share hot masks. Rebuilding a preset creates a fresh cache for that copy.
TipCacheStats tip_cache_stats(const Style&);
void clear_tip_cache(Style&);
void bake_tip_cache(Style&, double dpi = 200.);
}  // namespace retas::brush
