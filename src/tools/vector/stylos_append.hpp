#pragma once
#include "stylos_ink.hpp"

namespace retas::ink_detail {
// A whole native line with no dependency on existing lines. Only valid for
// independent strokes and outlines without a magnet or selection.
std::unique_ptr<Document> isolated_owner(const DocumentData&);
bool append_line(Layer& target, const Layer& line);
}  // namespace retas::ink_detail
