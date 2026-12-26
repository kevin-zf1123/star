#pragma once
#include "session.hpp"

namespace retas::studio::sdk {
Json vector_paths(const DocumentData&, const Json&);
void edit_vector(Document&, const Json&);
void edit_layer_list(Project&, Document&, const Json&);
void select_region(Document&, const Json&);
Json group_list(const DocumentData&);
Json effect_list(const Layer&);
}  // namespace retas::studio::sdk
