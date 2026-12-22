#pragma once
#include "input.hpp"
#include "retas/brush/engine.hpp"
namespace retas::studio {
struct App;
struct PaperSource {
    std::string id, title;
    brush::Image image;
};
std::vector<PaperSource> paper_sources(const InputProfile&);
void eraser_controls(App&, const Subtool&, float width, float& y);
void apply_eraser_tip(const InputProfile&, StrokeOptions&);
}  // namespace retas::studio
