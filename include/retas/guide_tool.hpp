#pragma once
#include "retas/document.hpp"
#include "retas/operations.hpp"
#include "retas/viewport.hpp"

namespace retas {
int guide_hit_tolerance(double zoom);
// The SLOB collector checks the shared support gate, not per-view visibility.
// Rounded pixels filter candidates; truncated inches*actual DPI ranks them.
// Each orientation keeps its own nearest distance, sharing the final index.
std::optional<std::size_t> hit_guide(const GuideState&, ViewPoint document_point, double document_dpi, double zoom);
enum class GuideRelease { Unchanged, Modified, Removed, KeepWithoutHistory };
GuideRelease guide_edit_release(ViewPoint client, Rect drawable, int orientation, bool moved);
}  // namespace retas
