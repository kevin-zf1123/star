#pragma once
#include "../vector/render/vector_stored_line.hpp"
#include "retas/brush/engine.hpp"
#include <set>

namespace retas::vector_render_detail {
// The child mask keeps ordinary Stylos lines in their original order. The
// same child owns a material texture for the explicitly paired LC records.
inline void exclude_textured(StoredLinePlane& p, const brush::InkLayer& ink) {
    std::set<int> lines(ink.textured_lines.begin(), ink.textured_lines.end());
    if (lines.empty())
        return;
    std::size_t read{}, written{}, count{};
    for (std::size_t i = 0; i < p.lines.strokes.size(); ++i) {
        auto& line = p.lines.strokes[i];
        const auto n = line.spans.size();
        if (!lines.erase(line.line_index)) {
            if (!p.line_profiles.empty()) {
                if (written != read)
                    for (std::size_t j = 0; j < n; ++j)
                        p.line_profiles.at(written + j) = std::move(p.line_profiles.at(read + j));
                written += n;
            }
            if (count != i) {
                p.lines.strokes[count] = std::move(line);
                p.line_bounds.at(count) = p.line_bounds.at(i);
            }
            ++count;
        }
        read += n;
    }
    if (!lines.empty())
        throw std::invalid_argument("brush.stale");
    p.lines.strokes.resize(count);
    p.line_bounds.resize(count);
    p.line_profiles.resize(written);
}
}  // namespace retas::vector_render_detail
