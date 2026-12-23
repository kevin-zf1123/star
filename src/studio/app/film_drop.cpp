#include "app.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
void App::add_reference(DrawingId id, ReferenceScope scope) {
    if (scope == ReferenceScope::Drawing && id == project.active_id()) {
        message(tr("light.same"));
        return;
    }
    const bool registered = project.reference_info(id, scope).has_value();
    project.reference(std::array{id}, scope);
    if (!registered && scope == ReferenceScope::Drawing)
        project.move_reference(id, scope, scope, project.working_sheet().above);
    if (!registered && preferences_.table.automatic)
        project.set_reference_opacity(id, preferences_.table.initial, scope);
    request(id, true);
    composition.clear();
    light_hidden = false;
    reference_to_move = id;
    selected_light = scope;
    refresh();
}
void App::film_ghosts() {
    auto make = [&](ui::Id surface) {
        deck_overlay(surface);
        ui::Widget w{dynamic_id++, 0, ui::Kind::Group, {}, 500};
        w.surface = surface;
        film_hints[surface] = w.id;
        w.hit_test = [](auto, auto) { return false; };
        w.paint = [this, surface](ui::Painter& p, ui::Rect r) {
            if (!film_drop || film_drop->surface != surface)
                return;
            const auto& drag = *film_drop;
            auto c = ui::palette(scene().theme());
            if (drag.target == FilmDrop::None) {
                p.box(r, c.elevated, 8, c.edge, 1);
                p.text(r.inset(4), project.drawing(drag.drawing).name, c.ink, 12, ui::Align::Center);
                return;
            }
            auto tint = c.accent;
            tint.a = .16f;
            p.box(r.inset(1), tint, 6, c.accent, 2);
            auto action = drag.target == FilmDrop::LocalLight    ? "light.local"
                          : drag.target == FilmDrop::SharedLight ? "light.common"
                                                                 : "film.open";
            if (drag.target == FilmDrop::TimelineCell) {
                p.box(r.inset(2), c.accent, 4);
                p.text(r, project.drawing(drag.drawing).number, c.on_accent, 12, ui::Align::Center);
            } else if (r.w > 116 && r.h > 32) {
                const float w = std::min(200.f, r.w - 14);
                auto label = ui::Rect{r.x + (r.w - w) / 2, r.y + r.h / 2 - 13, w, 26};
                p.box(label, c.accent, 13);
                p.text(label, tr(action), c.on_accent, 12, ui::Align::Center);
            }
        };
        put(std::move(w));
    };
    make(0);
    for (auto& [surface, _] : panels.detached)
        make(surface);
}
void App::clear_film_drop() {
    close_deck();
    if (!film_drop)
        return;
    if (auto it = film_hints.find(film_drop->surface); it != film_hints.end() && scene().contains(it->second))
        scene().set_bounds(it->second, {});
    film_drop.reset();
}
void App::drop_on_sheet(DrawingId id, std::size_t target_track, std::size_t target_frame) {
    if (!project.sheet() || motion)
        return;
    if (target_track >= layers(project.sheet()->data(), bank).size()) {
        project.set_draft(target_track, target_frame, id);
        timeline_selection.clear();
        seek_timeline(target_track, target_frame);
        return;
    }
    project.place_exposure(bank, target_track, target_frame, id);
    track = target_track;
    timeline_selection.clear();
    seek(target_frame);
    rebuild = true;
}
std::pair<ui::Id, ui::Point> App::drop_position(const ui::Event& event) {
    // Captured mouse and pen packets can stay in the source window's space
    // after crossing another display. Resolve the frontmost real destination.
    auto at = event.position;
    if (auto it = panels.detached.find(event.surface); it != panels.detached.end()) {
        const float factor = window->panel_scale(event.surface);
        at.x = it->second.x + at.x * factor;
        at.y = it->second.y + at.y * factor;
    }
    auto& floats = panels.layout.dock.state().floats;
    for (auto f = floats.rbegin(); f != floats.rend(); ++f) {
        auto it = panels.detached.find(f->root);
        if (it == panels.detached.end())
            continue;
        const float factor = window->panel_scale(f->root);
        ui::Point local{(at.x - it->second.x) / factor, (at.y - it->second.y) / factor};
        if (scene().viewport(f->root).contains(local)) {
            return {f->root, local};
        }
    }
    return {0, at};
}
void App::move_film(DrawingId id, const ui::Event& event, bool release) {
    auto [surface, at] = drop_position(event);
    FilmDrop drop;
    drop.drawing = id;
    drop.surface = surface;
    auto hit = scene().hit(at, drop.surface);
    if (auto it = passive_documents.find(hit); it != passive_documents.end()) {
        drop.view = it->second;
        drop.target = FilmDrop::CanvasView;
        drop.area = scene().bounds(hit);
    } else if (hit == Canvas) {
        drop.view = active_view;
        drop.target = FilmDrop::CanvasView;
        drop.area = scene().bounds(hit);
    } else
        for (auto parent = hit; parent; parent = scene().get(parent).parent) {
            if (auto it = light_drop_targets.find(parent); it != light_drop_targets.end()) {
                const auto [view, scope] = it->second;
                drop.view = view;
                drop.target = scope == ReferenceScope::Drawing ? FilmDrop::LocalLight : FilmDrop::SharedLight;
                drop.area = scene().bounds(parent);
                break;
            }
            bool found = false;
            for (auto& [view, v] : panels.layout.panels) {
                if (v.kind == Panel::Timing && panels.control(view, TimeStart) == parent &&
                    timeline_drop(drop, view, parent, at)) {
                    found = true;
                    break;
                }
            }
            if (found)
                break;
        }
    if (drop.target == FilmDrop::None)
        drop.area = {at.x + 9, at.y + 12, 112, 28};
    if ((drop.target == FilmDrop::CanvasView && hit == Canvas && !(event.modifiers & ui::Alt)) ||
        drop.target == FilmDrop::LocalLight || drop.target == FilmDrop::SharedLight || drop.target == FilmDrop::None) {
        if (drag_reference(event, release, id)) {
            if (auto it = film_hints.find(surface); it != film_hints.end() && scene().contains(it->second))
                scene().set_bounds(it->second, {});
            if (release)
                film_drop.reset();
            else
                film_drop = drop;
            return;
        }
    }
    clear_film_drop();
    if (!release) {
        film_drop = drop;
        if (auto i = film_hints.find(drop.surface); i != film_hints.end())
            scene().set_bounds(i->second, drop.area);
        return;
    }
    switch (drop.target) {
    case FilmDrop::CanvasView:
        if (active_view != drop.view) {
            if (documents.at(drop.view).serial != project_serial)
                documents[drop.view] = live_position();
            focus_document(drop.view);
        }
        if (xview.open)
            toggle_sheet();
        activate(id);
        break;
    case FilmDrop::TimelineCell:
        focus_bank(drop.bank, drop.track);
        drop_on_sheet(id, drop.track, drop.frame);
        break;
    case FilmDrop::LocalLight:
        add_reference(id, ReferenceScope::Drawing);
        if (auto it = panels.layout.orbs.find(drop.view);
            it != panels.layout.orbs.end() && it->second.role == OrbRole::LightPager) {
            liquid.pages.light_pages.clear();
            rebuild = true;
        }
        break;
    case FilmDrop::SharedLight:
        add_reference(id, ReferenceScope::Shared);
        break;
    default:
        break;
    }
}
}  // namespace retas::studio
