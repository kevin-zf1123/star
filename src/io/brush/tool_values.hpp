#pragma once
#include "../../tools/tool_parameters.hpp"
#include <nlohmann/json_fwd.hpp>

namespace retas::studio::parameters {
// The profile stores only changes from STAR defaults. A .sut instead
// includes the applicable settings, including disabled children.
void read(const nlohmann::ordered_json&, ToolParameters&);
nlohmann::ordered_json write(const ToolParameters&, const ToolRecipe* recipe = nullptr, Form form = Form::Brush);
}  // namespace retas::studio::parameters
