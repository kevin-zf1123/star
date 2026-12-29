#pragma once
#include "retas/studio/project.hpp"

namespace retas::studio {
// Fold a stored pure rotation/scale/translation back into the numeric pose.
// Preserve a genuine skew, reflection or perspective map.
Reference registration_basis(Reference);
// Split the relative placement in common physical coordinates, independent
// of the editor handle or the sequence of gestures that placed the drawings.
std::array<Reference, 2> register_inbetween(const Project&, DrawingId owner, std::array<Reference, 2>, double fraction);
}  // namespace retas::studio
