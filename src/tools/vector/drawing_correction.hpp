#pragma once
#include "retas/studio/gesture.hpp"
namespace retas::drawing_edit {
// Post-process only the working graph for the current edit. The caller
// publishes matching material attachments and one history entry.
bool correct_curves(Document&, const studio::StrokeOptions&, Rect, const BinaryMask*);
}  // namespace retas::drawing_edit
