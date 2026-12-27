#include "app.hpp"
#include "studio_design.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Rect;
using ui::Kind;
using ui::Widget;
using ui::Input;
using ui::Switch;
using ui::Color;

auto obtain(LiquidUI& ui, Id owner, Id key, Id widget, std::size_t count, std::size_t selected, Switch::Style kind,
            bool reduced) {
    auto& slot = ui.switches[{owner, key}];
    if (!slot)
        slot = std::make_shared<SwitchView>();
    slot->widget = widget;
    slot->control.advance(Clock::now());
    slot->control.configure(count, selected, kind, reduced);
    return slot;
}
Color label_color(const ui::Palette& theme, float weight, bool enabled) {
    const auto a = theme.ink, b = theme.on_accent;
    return {std::lerp(a.r, b.r, weight), std::lerp(a.g, b.g, weight), std::lerp(a.b, b.b, weight),
            enabled ? 1.f : ui::design::interaction.disabled_alpha};
}
}  // namespace

void App::advance_switches(Clock::time_point now) {
    std::erase_if(liquid.switches, [&](const auto& item) {
        auto& state = *item.second;
        if (!state.widget || !scene().contains(state.widget))
            return true;
        // A playback endpoint edit can change a switch without rebuilding
        // the dialog. Follow the live widget and keep the text field focused.
        const auto& w = scene().get(state.widget);
        if (w.kind == Kind::Canvas && !state.control.pressed())
            state.control.configure(2, w.selected, Switch::Style::Toggle, preferences_.liquid.reduce_motion);
        if (state.control.moving() && state.control.advance(now))
            scene().invalidate(state.widget);
        return false;
    });
}

void App::glass_toggle(Id id, Id parent, Rect bounds, std::string label, bool value, std::function<void()> fn,
                       bool enabled, std::string tip, Id owner, std::optional<Glyph> mark,
                       std::optional<std::array<Glyph, 2>> thumb_icons) {
    const auto panel = panels.building;
    // The rail has a predictable travel distance even in a wide inspector.
    // Keep task names next to the switch and expose icon names to VoiceOver.
    const float rail = std::min(bounds.w, chrome::workspace.switch_width);
    if (!mark && !thumb_icons && !label.empty() && bounds.w >= rail + 38) {
        this->label(dynamic_id++, parent, {bounds.x, bounds.y, bounds.w - rail - ui::design::space.small, bounds.h},
                    label, ui::design::type.caption.size);
        bounds.x += bounds.w - rail;
    } else
        bounds.x += (bounds.w - rail) * .5f;
    bounds.w = rail;
    auto state = obtain(liquid, owner ? owner : panel, id, id, 2, value, Switch::Style::Toggle,
                        preferences_.liquid.reduce_motion);
    Widget w{id, parent, Kind::Canvas, bounds};
    if (!panel && scene().contains(id))
        w.id = dynamic_id++;
    const auto actual = w.id;
    w.enabled = enabled;
    w.selected = value;
    w.text = label;
    w.tip = tip.empty() ? label : std::move(tip);
    w.accessible_name = label.empty() ? w.tip : label;
    w.paint = [this, state, enabled, mark, thumb_icons](auto& painter, Rect box) {
        const auto colors = ui::palette(scene().theme());
        const auto optics = scene().glass();
        auto& control = state->control;
        control.paint(painter, box, colors, preferences_.placement == GlassPlacement::Off ? nullptr : &optics, enabled,
                      !mark && !thumb_icons);
        if (thumb_icons) {
            const auto area = control.geometry(box).thumb;
            auto ink = ui::design::colors(ui::Theme::Light).base.ink;
            if (!enabled)
                ink.a = ui::design::interaction.disabled_alpha;
            if (control.expansion() > .6f && control.position() < .5f && colors.background.r < .5f)
                ink = colors.ink;
            const auto icon = (*thumb_icons)[control.position() >= .5f];
            const auto size = std::min(18.f, area.h - 1);
            if (icon == Glyph::Play)
                playback_icon(painter, area, ink, size, false);
            else
                glyph(painter, area, icon, ink, size);
            return;
        }
        if (!mark)
            return;
        auto part = control.geometry(box);
        float f = std::clamp(control.position(), 0.f, 1.f);
        bool left = f >= .5f;
        auto region = part.track;
        if (left)
            region.w = std::max(0.f, part.thumb.x - region.x);
        else {
            auto end = region.x + region.w;
            region.x = part.thumb.x + part.thumb.w;
            region.w = std::max(0.f, end - region.x);
        }
        if (region.w < 9)
            return;
        auto ink = label_color(colors, f, enabled);
        ink.a *= std::min(1.f, std::abs(f - .5f) * 3.f);
        glyph(painter, region, *mark, ink, std::min(16.f, region.w - 2));
    };
    w.on_event = [this, state, fn = std::move(fn)](auto& s, Id control, const ui::Event& e) {
        if (e.type == Input::Action) {
            fn();
            return;
        }
        auto& model = state->control;
        if (e.type != Input::Down && e.type != Input::KeyDown && !model.pressed())
            return;
        const bool value = s.get(control).selected;
        if (e.type == Input::Down || e.type == Input::KeyDown)
            model.configure(2, value, Switch::Style::Toggle, preferences_.liquid.reduce_motion);
        auto selected = model.input(e, s.bounds(control));
        s.invalidate(control);
        if (selected && bool(*selected) != value)
            fn();
    };
    put(std::move(w));
    state->widget = panel ? panels.control(panel, id).value_or(0) : actual;
    if (thumb_icons && (*thumb_icons)[value] == Glyph::Play && state->widget)
        paper_loop.controls.push_back(state->widget);
}

void App::switch_row(Id key, Id parent, Rect bounds, std::vector<SwitchChoice> options, std::size_t selected, Id view,
                     std::optional<SwitchTint> tint) {
    if (options.empty() || selected >= options.size() || bounds.empty())
        return;
    const Id group = dynamic_id++;
    auto state = obtain(liquid, view ? view : panels.building, key, group, options.size(), selected,
                        Switch::Style::Segments, preferences_.liquid.reduce_motion);
    struct Choices {
        std::vector<SwitchChoice> list;
        std::optional<ui::Point> tap;
    };
    auto choices = std::make_shared<Choices>(std::move(options));
    Widget row{group, parent, Kind::Group, bounds};
    row.paint = [this, state, choices, tint](auto& p, Rect box) {
        const auto& list = choices->list;
        auto colors = ui::palette(scene().theme());
        if (tint) {
            colors.accent = tint->accent;
            colors.on_accent = tint->ink;
        }
        auto optics = scene().glass();
        auto& sw = state->control;
        sw.paint(p, box, colors, preferences_.placement == GlassPlacement::Off ? nullptr : &optics);
        const float step = box.w / list.size();
        for (std::size_t i = 0; i < list.size(); ++i) {
            const auto& option = list[i];
            const Rect cell{box.x + step * i, box.y, step, box.h};
            const auto highlight = std::max(0.f, 1.f - std::abs(sw.position() - float(i)));
            const auto ink = label_color(colors, highlight, option.enabled);
            if (option.icon)
                glyph(p, cell, *option.icon, ink, std::min(17.f, cell.h - 7.f));
            else
                p.text(cell, option.name, ink, step < 49 ? ui::design::type.micro.size : ui::design::type.caption.size,
                       ui::Align::Center);
        }
    };
    put(std::move(row));
    const auto width = bounds.w / choices->list.size();
    for (std::size_t i = 0; i < choices->list.size(); ++i) {
        const auto& option = choices->list[i];
        Widget item{option.id, group, Kind::Canvas, {i * width, 0, width, bounds.h}};
        item.accessible_name = item.text = option.name;
        item.tip = option.tip.empty() ? option.name : option.tip;
        item.selected = i == selected;
        item.enabled = option.enabled;
        item.on_event = [state, choices, i, selected](auto& s, Id id, const ui::Event& e) {
            auto& model = state->control;
            if (e.type != Input::Action && e.type != Input::Down && e.type != Input::KeyDown && !model.pressed())
                return;
            // A reselect can have its own action. Dragging out and back to
            // the original segment must not turn that action into a tap.
            auto& tap = choices->tap;
            if (e.type == Input::Down)
                tap = e.position;
            else if (tap && (e.type == Input::Move || e.type == Input::Up) &&
                     std::hypot(e.position.x - tap->x, e.position.y - tap->y) > ui::drag_threshold(e.device))
                tap.reset();
            const auto track = s.get(id).parent;
            auto chosen = e.type == Input::Action ? std::optional(i) : model.input(e, s.bounds(track));
            s.invalidate(track);
            if (chosen && *chosen == selected && e.type != Input::Action &&
                (e.type != Input::Up || i != selected || !tap))
                return;
            if (chosen && *chosen < choices->list.size()) {
                auto& option = choices->list[*chosen];
                if (option.enabled && option.choose)
                    option.choose();
            }
        };
        put(std::move(item));
    }
}
}  // namespace retas::studio
