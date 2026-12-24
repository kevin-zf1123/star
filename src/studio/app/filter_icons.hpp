#pragma once
#include <spiderui/ui.hpp>
#include "retas/document.hpp"

namespace retas::studio::symbols {
// All symbols follow one optical grid. The original layer name remains the
// primary label and the full type is available to assistive clients.
enum class LayerKind {
    Image,
    Vector,
    LineBitmap,
    CorrectBitmap,
    CorrectVector,
    Trace,
    Shadow,
    Draft,
    Selection,
    Guide,
    Text,
    Note,
    Frame,
    Fill,
    Ramp,
    Material,
    Balloon,
    Focus,
    Speed,
    Paper,
    Adjustment,
    Other
};
struct LayerIcon {
    LayerKind kind;
    std::optional<fx::Op> correction;
};
LayerIcon describe(const Layer&);
void draw(spiderui::Painter&, spiderui::Rect, LayerIcon, spiderui::Color);
void draw(spiderui::Painter&, spiderui::Rect, fx::Op, spiderui::Color);
}  // namespace retas::studio::symbols
