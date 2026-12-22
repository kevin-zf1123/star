#pragma once
#include "retas/vector_line_smooth.hpp"
#include "retas/selection.hpp"

namespace retas::vector_smooth_detail {
// The caller has lowered670AA0's mode bits. Reuse the existing staged Smooth
// worker with5C77E0's selection binding; marked_only leaves Scope unconfigured.
// The actual immutable mask keeps its own carrier dimensions and selection
// origin. Return the kernel's native public dirty in owner-local pixels, with
// no extra expansion or document-origin addition at this private boundary.
VectorLineSmoothResult apply_command_scope(DocumentData&, const VectorLineSmoothSettings&, const RegionSelection&,
                                           std::stop_token stop = {});
}  // namespace retas::vector_smooth_detail
