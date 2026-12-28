#pragma once
#include "app.hpp"

namespace retas::studio::plane_pick {
inline std::vector<std::string> scopes() {
    return {tr("pickPlane.current"), tr("pickPlane.visible"), tr("studioTools.references"),
            tr("studioTools.checked"), tr("studioTools.group"), tr("pickPlane.all")};
}
inline std::vector<std::string> modes() { return {tr("pickPlane.cover"), tr("pickPlane.near")}; }
inline unsigned scope(const ProcessSettings& p) {
    return !p.all_layers ? 0 : p.plane_hidden ? 5 : unsigned(p.source) + 1;
}
inline void set_scope(ProcessSettings& p, unsigned n) {
    p.all_layers = n != 0;
    p.plane_hidden = n == 5;
    p.source = n >= 1 && n <= 4 ? FillSource(n - 1) : FillSource::All;
}
inline ProcessSettings popup(const HoverOptions& options) {
    ProcessSettings p;
    p.input = Form::Point;
    p.output = Output::PickPlane;
    p.diameter = options.diameter;
    set_scope(p, options.scope);
    p.plane_light = options.light;
    p.plane_nearest = options.nearest;
    p.omit_self = options.omit_self;
    p.omit_locked = options.omit_locked;
    p.omit_draft = options.omit_draft;
    p.omit_text = options.omit_text;
    p.omit_paper = options.omit_paper;
    p.omit_balloons = options.omit_balloons;
    return p;
}
inline bool exact_probe(const ProcessSettings& p) {
    return p.all_layers || p.plane_nearest || p.diameter != HoverOptions::default_diameter;
}
struct Target {
    std::size_t owner{}, child{};
    unsigned rgb{};
    bool ink{};
};
// A query is valid for one immutable drawing revision. Hovering can reuse
// prepared plane geometry while the pointer moves. Only commit on release.
struct Query {
    enum Mode { Tool, Hover, LightOnly };
    std::vector<Target> targets;
    std::map<std::size_t, PreviewScene> prepared;
    std::optional<PreviewScene> drawing;
    std::size_t drawing_owner{};
    void collect(const App&, const ProcessSettings&, bool lines_only);
    std::optional<std::size_t> match(const App&, std::span<const ToolPoint>, const ProcessSettings&, Mode);
};
}  // namespace retas::studio::plane_pick
