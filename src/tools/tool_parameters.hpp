#pragma once
#include "retas/studio/process.hpp"
#include <variant>

namespace retas::studio::parameters {
enum class Scope {
    Fixed,
    Corners,
    Snap,
    Line,
    Polyline,
    Paint,
    Color,
    Dust,
    DustSelect,
    Particles,
    Fill,
    Flood,
    BrushMove,
    Light,
    Frame,
    Cut,
    Balloon,
    Tone,
    Tail,
    Stream,
    Speed,
    Focus,
    Ruler,
    NormalRuler,
    SpecialRuler,
    AngleRuler,
    Perspective,
    Vector,
    Correction,
    Simplify,
    Redraw,
    Object,
    ObjectSnap,
    Text,
    TextObject,
    Symmetry,
    Internal
};
using Options = ToolParameters;
using Member = std::variant<bool Options::*, int Options::*, unsigned Options::*, double Options::*,
                            std::string Options::*, ToolColor Options::*, ToolMeasure Options::*>;
struct Field {
    const char* wire;
    Member member;
    Scope scope;
    const char* section;
    double lo{}, hi{}, step{};
    unsigned pin{};
    const char* choices{};
    bool Options::* gate{};
    bool negate{};
    bool applies(const ToolRecipe&, Form) const;
    bool enabled(const Options&) const;
    bool visible(const Options&) const;
};
std::span<const Field> fields();
}  // namespace retas::studio::parameters
