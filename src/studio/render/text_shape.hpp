#pragma once
#include "retas/studio/tool_parameters.hpp"
#include <spiderui/ui.hpp>
namespace retas::studio::lettering {
spiderui::Picture shape_run(std::string_view text, float em, std::string_view family, const ToolParameters&);
}  // namespace retas::studio::lettering
