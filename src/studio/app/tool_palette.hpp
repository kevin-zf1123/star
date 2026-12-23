#pragma once
#include "icons.hpp"
#include "input.hpp"

namespace retas::studio {
inline ToolSymbol mark_for(const InputProfile& keys, std::string_view id) {
    if (auto style = keys.tool_symbols.find(id); style != keys.tool_symbols.end())
        return style->second;
    return {};
}
void tool_mark(ui::Painter&, ui::Rect, const ToolSymbol&, Glyph glyph, ui::Color, float size);
}  // namespace retas::studio
