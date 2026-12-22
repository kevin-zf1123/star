#pragma once
#include "vector_ordinary_vert_clear.hpp"

namespace retas::vector_clear_detail {
// 5D8C80 after the caller's LC admission: actual Scope supplies raster
// transitions; visible Vert peers supply code2 boundaries regardless of
// their marks/busy state. Caller preflights every selected owner and discards
// the complete candidate after any exception. No encoding/history/publication.
void trim_ordinary_vert_line(vector_graph_detail::Editor&, std::size_t plane, int source,
                             const vector_probe_detail::Scope&, ClearResult&);
}  // namespace retas::vector_clear_detail
