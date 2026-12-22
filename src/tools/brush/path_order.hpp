#pragma once
#include "retas/brush/engine.hpp"
#include <algorithm>

namespace retas::brush {
inline bool has_reversed_model(const NativeStroke& line) {
    return std::ranges::any_of(line.spans, [](const NativeSpan& span) { return !span.selector; });
}
// The native line stores its members in path order, but a reversed member
// still serializes its subcurves in the original model's order. Keys and
// brush spacing follow the drawn curve. Width parameters stay in native t.
template <class Visit> void walk_path(const VectorStroke& path, Visit visit) {
    const auto& spans = path.geometry.spans;
    for (std::size_t begin = 0; begin < spans.size();) {
        if (path.storage_order || spans[begin].selector) {
            visit(begin, begin, false);
            ++begin;
            continue;
        }
        auto end = begin + 1;
        while (end < spans.size() && spans[end].model == spans[begin].model && !spans[end].selector)
            ++end;
        for (auto index = begin; index < end; ++index)
            visit(index, end - 1 - (index - begin), true);
        begin = end;
    }
}
}  // namespace retas::brush
