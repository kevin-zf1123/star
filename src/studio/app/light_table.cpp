#include "panel_rows.hpp"
#include "app.hpp"
#include "../render/registration.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <locale>
#include <numbers>
#include <sstream>

namespace retas::studio {
namespace {
using ui::Id;
using Box = ui::Rect;
constexpr auto shared = ReferenceScope::Shared, local = ReferenceScope::Drawing;
constexpr Id opacity_text = 20403, opacity_slider = 20406;
Id reference_row(unsigned group, std::size_t index) {
    return (Id{1} << 40) + group * (Id{1} << 32) + index * 16;
}
std::string field_value(double v) {
    char value[48];
    std::snprintf(value, sizeof(value), "%.8g", v);
    return value;
}
std::string pose_caption(unsigned index, double v) {
    char value[48];
    std::snprintf(value, sizeof(value), "%.1f%s", v, index ? "%" : "°");
    return tr(index ? "align.scale" : "align.angle") + "  " + value;
}
}  // namespace
void App::sync_light_fields(std::span<const Reference> values) {
    if (values.empty())
        return;
    const auto p = registration_basis(values.front()).pose;
    sync_text(20420, pose_caption(0, std::atan2(p.b, p.a) * 180 / std::numbers::pi));
    sync_text(20421, pose_caption(1, 100 * std::hypot(p.a, p.b)));
    // Each panel can expand a different reference in either section.
    // Only touch the editors that are actually on screen.
    for (auto scope : {local, shared}) {
        const auto list = project.references(scope);
        for (std::size_t i = 0; i < list.size(); ++i) {
            const auto base = reference_row(scope == local ? 0 : 1, i);
            if (panels.all(base + 7).empty())
                continue;
            const auto pose = registration_basis(list[i]).pose;
            sync_text(base + 7, field_value(100 * std::hypot(pose.a, pose.b)));
            sync_text(base + 8, field_value(std::atan2(pose.b, pose.a) * 180 / std::numbers::pi));
            sync_text(base + 14, field_value(pose.x));
            sync_text(base + 15, field_value(pose.y));
        }
    }
}
void App::forget_light_checks() {
    checked_owner = project.active_id();
    checked_lights.clear();
    light_anchor.reset();
}
void App::check_light(const Reference& ref) {
    if (ref.id == project.active_id())
        return;
    if (checked_owner != project.active_id())
        forget_light_checks();
    const LightKey key{ref.scope, ref.key()};
    light_anchor = key;
    if (!checked_lights.erase(key)) {
        checked_lights.insert(key);
        choose_reference(ref);
    } else if (!checked_lights.empty() && !checked_lights.contains({selected_light, reference_to_move})) {
        const auto [scope, id] = *checked_lights.begin();
        if (auto next = project.reference_info(id, scope))
            choose_reference(*next);
    }
    rebuild = true;
}
void App::select_light_row(const Reference& ref, unsigned mods, Id view, bool checkbox) {
    if (ref.id == project.active_id() || !project.reference_info(ref.key(), ref.scope))
        return;
    if (checked_owner != project.active_id())
        forget_light_checks();
    mods |= liquid.modifiers.held;
    const bool extend = mods & ui::Shift;
    const bool add = mods & (ui::Control | ui::Command);
    const LightKey key{ref.scope, ref.key()}, current{selected_light, reference_to_move};
    if (!extend && !add) {
        if (checkbox)
            check_light(ref);
        else {
            forget_light_checks();
            light_anchor = key;
            choose_reference(ref);
        }
        return;
    }
    // Walk the visible stack, not drawing numbers. Repeated registrations
    // have independent keys and the working sheet is never a reference.
    std::vector<LightKey> order;
    const auto& folded = panels.layout.panels.at(view).light_folded;
    for (auto scope : {local, shared})
        if (!folded[scope == shared])
            for (const auto& row : project.light_rows(scope))
                if (row.id != project.active_id())
                    order.emplace_back(scope, row.key());
    auto last = std::ranges::find(order, key);
    if (last == order.end())
        return;
    auto first = std::ranges::find(order, light_anchor.value_or(current));
    if (first == order.end())
        first = std::ranges::find(order, current);
    if (first == order.end())
        first = last;
    if (add && checked_lights.empty() && std::ranges::find(order, current) != order.end())
        checked_lights.insert(current);
    if (!extend) {
        check_light(ref);
        return;
    }
    light_anchor = *first;
    if (!add)
        checked_lights.clear();
    if (last < first)
        std::swap(first, last);
    checked_lights.insert(first, std::next(last));
    choose_reference(ref);
}
std::vector<Reference> App::reference_group() const {
    std::vector<Reference> group;
    if (checked_owner == project.active_id() && !checked_lights.empty()) {
        for (auto scope : {local, shared}) {
            for (auto ref : project.references(scope)) {
                if (ref.id != project.active_id() && checked_lights.contains({scope, ref.key()}))
                    group.push_back(ref);
            }
        }
    }
    if (group.empty()) {
        if (auto ref = selected_reference(); ref && ref->id != project.active_id())
            group.push_back(*ref);
    } else {
        const auto primary = std::ranges::find_if(
            group, [this](const auto& ref) { return ref.key() == reference_to_move && ref.scope == selected_light; });
        if (primary != group.end())
            std::rotate(group.begin(), primary, std::next(primary));
    }
    return group;
}
void App::transform_lights(const Reference& anchor, double scale, double degrees) {
    if (!(scale > 0) || !std::isfinite(scale) || !std::isfinite(degrees))
        throw std::invalid_argument(tr("align.bad_pose"));
    const auto pose = registration_basis(anchor).pose;
    const auto delta = std::remainder(degrees, 360.) * std::numbers::pi / 180 - std::atan2(pose.b, pose.a);
    const auto ratio = scale / std::hypot(pose.a, pose.b);
    if (free_transform && free_transform->includes(anchor) && transform_current()) {
        // Keep the panel and the ring in one live session. Editing the rows
        // separately would invalidate the ring and reset the user's pivot.
        auto next = free_transform->box;
        const auto pivot = next.pivot;
        const auto turn = Homography::rotate(delta, pivot);
        const auto resize = Homography::translate(pivot.x, pivot.y) * Homography::scale(ratio, ratio) *
                            Homography::translate(-pivot.x, -pivot.y);
        next.content = turn * resize * next.content;
        for (auto& p : next.corners)
            p = turn.map(p);
        set_transform_box(next);
        refresh_light();
        return;
    }
    const auto& paper = project.drawing(anchor.id).document->data.base;
    const auto pivot = anchor.matrix().map({paper.width() * .5, paper.height() * .5});
    const auto a = ratio * std::cos(delta), b = ratio * std::sin(delta);
    auto group = reference_group();
    if (std::ranges::none_of(group,
                             [&](const Reference& ref) { return ref.key() == anchor.key() && ref.scope == anchor.scope; }))
        group = {anchor};
    for (auto& ref : group) {
        ref = registration_basis(ref);
        auto old = ref.pose;
        auto x = old.x - pivot.x, y = old.y - pivot.y;
        ref.pose = {a * old.a - b * old.b, b * old.a + a * old.b, pivot.x + a * x - b * y, pivot.y + b * x + a * y};
        (void)ref.pose.inverse();
    }
    project.configure_references(group);
    refresh_light();
}
std::optional<Reference> App::selected_reference() const {
    if (reference_to_move)
        if (auto r = project.reference_info(reference_to_move, selected_light))
            return r;
    for (auto scope : {local, shared}) {
        auto list = project.references(scope);
        if (!list.empty())
            return list.front();
    }
    return {};
}
void App::choose_reference(const Reference& ref) {
    reference_to_move = ref.key();
    selected_light = ref.scope;
    rebuild = true;
}
void App::refresh_light(std::optional<DrawingId> visibility) {
    visible_previews_dirty = true;
    if (free_transform && free_transform->placement)
        free_transform->placement->invalidate_preview();
    if (visibility) {
        autosave.check_edit = true;
        composition.switching = true;
        // Only hold a reference that was already displayed. Never ask
        // the renderer for the contents of a hidden registration.
        composition.retain = 0;
        if (*visibility && *visibility != project.active_id() && frames) {
            const auto limit = opts.cache_bytes.value_or(frames->limits().film);
            const auto item = cache.find(*visibility);
            if (item != cache.end() && item->second.picture && item->second.bytes() <= limit / 2)
                composition.retain = *visibility;
        }
    } else
        composition.clear();
    if (scene().contains(Canvas))
        scene().invalidate(Canvas);
    redraw(NavigatorImage);
    redraw(ThumbStart);
    rebuild = true;
}
void App::reset_light(const Reference& ref) {
    auto change = ref;
    change.pose = {};
    change.warp = {};
    change.flip_x = change.flip_y = false;
    project.configure_reference(change);
    refresh_light();
}
void App::light_opacity(unsigned amount) {
    if (all_opacity)
        project.table_opacity(amount);
    else if (auto row = selected_reference())
        project.set_reference_opacity(row->key(), amount, row->scope);
    else
        return;
    sync_text(opacity_text, std::to_string(amount) + "%");
    sync_value(opacity_slider, amount);
    refresh_light();
}
void App::change_reference(DrawingId id) {
    auto ref = selected_reference();
    if (!ref || id == ref->id)
        return;
    if (!project.replace_reference(ref->key(), id, ref->scope))
        return;
    const bool checked = checked_lights.erase({ref->scope, ref->key()});
    const bool anchored = light_anchor == LightKey{ref->scope, ref->key()};
    ref->id = id;
    if (anchored)
        light_anchor = LightKey{ref->scope, ref->key()};
    if (checked)
        checked_lights.insert({ref->scope, ref->key()});
    choose_reference(*ref);
    request(id, true);
    refresh_light();
}
void App::step_light(int direction) {
    auto ref = selected_reference();
    if (!ref)
        return;
    auto id = project.neighbor(ref->id, direction);
    while (id) {
        if (*id != project.active_id() && !project.drawing(*id).pinned)
            break;
        id = project.neighbor(*id, direction);
    }
    if (id)
        change_reference(*id);
    else
        message(tr("light.track_end"));
}
void App::remove_light(bool all) {
    if (all) {
        forget_light_checks();
        project.clear_references();
        reference_to_move = 0;
    } else if (auto ref = selected_reference()) {
        auto list = project.references(ref->scope);
        auto n = std::size_t(std::ranges::find(list, ref->key(), &Reference::key) - list.begin());
        checked_lights.erase({ref->scope, ref->key()});
        project.unreference(ref->key(), ref->scope);
        reference_to_move = 0;
        list = project.references(ref->scope);
        if (!list.empty())
            choose_reference(list[std::min(n, list.size() - 1)]);
    }
    refresh_light();
}
void App::clear_light_tables(bool restore) {
    if (motion || gesture || helper_drag || opening.valid() || alignment || file_view.organizing())
        return;
    if (free_transform && free_transform->lighting())
        cancel_transform();
    if (paging_source || preview_source)
        dispatch_shortcut("STUDIO_LIGHT_EXIT");
    if (restore ? !project.restore_cleared_references() : !project.clear_all_references())
        return;
    forget_light_checks();
    reference_to_move = 0;
    light_refs.clear();
    light_index = 0;
    liquid.pages.light_pages.clear();
    for (auto& [_, panel] : panels.layout.panels)
        if (panel.kind == Panel::LightTable) {
            panel.light_detail = {};
            panel.light_scroll = {};
        }
    autosave.check_edit = true;
    refresh_light();
    message(tr(restore ? "light.restored" : "light.cleared"));
}
void App::adjust_reference_opacity(ReferenceScope scope) {
    auto& cfg = preferences_.table;
    if (!cfg.automatic)
        return;
    auto n = cfg.initial;
    for (auto& ref : project.references(scope)) {
        // A tracked original is its own registration, separate from the
        // ordered list of manually added references.
        if (ref.tracked)
            continue;
        project.set_reference_opacity(ref.key(), n, scope);
        n = n > cfg.decrease ? n - cfg.decrease : 0u;
    }
}
void App::show_original(bool follow) {
    auto* sheet = project.sheet();
    if (!sheet)
        return;
    if (follow && project.following()) {
        project.follow_original(false);
        refresh_light();
        return;
    }
    auto notice = [&](const char* key) {
        if (xview.open)
            xview.error = tr(key);
        message(tr(key));
        refresh_light();
    };
    if (!project.active_id() || project.blank() || unbound || bank != ScoreBank::Derived ||
        project.resolve(ScoreBank::Derived, track, frame) != project.active_id()) {
        notice("light.need_animation");
        return;
    }
    const auto result = project.original_at(track, frame);
    if (follow) {
        project.set_original_opacity(preferences_.table.original_opacity());
        project.follow_original(true);
    }
    if (!result.id) {
        switch (result.status) {
        case OriginalStatus::Multiple:
            notice("light.match_multiple");
            break;
        case OriginalStatus::DuplicateNumber:
            notice("light.match_conflict");
            break;
        case OriginalStatus::NoKey:
            notice("light.match_no_key");
            break;
        default:
            notice("light.match_missing");
            break;
        }
        return;
    }
    auto id = *result.id;
    if (id == project.active_id()) {
        notice("light.same");
        return;
    }
    if (auto prior = project.reference_info(id, local)) {
        project.set_reference_visible(id, true, local);
        choose_reference(*prior);
        request(id, true);
        light_hidden = false;
        refresh_light();
    } else
        add_reference(id, local);
    if (xview.open)
        xview.error = tr("xsheet.registered") + "  " + project.drawing(id).name;
}
void App::register_neighbors() {
    if (!project.active_id() || project.blank())
        return;
    auto& cfg = preferences_.table;
    std::vector<std::pair<DrawingId, unsigned>> cells;
    std::array<std::optional<DrawingId>, 2> ends{project.active_id(), project.active_id()};
    auto opacity = cfg.initial;
    for (unsigned n = 0; n < cfg.neighbors; ++n) {
        for (unsigned side = 0; side < 2; ++side) {
            auto& edge = ends[side];
            if (edge)
                edge = project.neighbor(*edge, side ? 1 : -1);
            if (edge)
                cells.emplace_back(*edge, opacity);
        }
        opacity = opacity > cfg.decrease ? opacity - cfg.decrease : 0;
        if (!ends[0] && !ends[1])
            break;
    }
    if (cells.empty()) {
        message(tr("light.track_end"));
        return;
    }
    if (cfg.clear)
        for (auto ref : project.references(local))
            if (!ref.tracked)
                project.unreference(ref.key(), local);
    auto gap = project.working_sheet().above;
    for (auto [id, n] : cells) {
        auto existing = project.reference_info(id, local);
        if (!existing || !existing->tracked)
            project.reference(std::array{id}, local);
        if (!existing)
            project.move_reference(id, local, local, gap++);
        project.set_reference_opacity(id, cfg.automatic ? n : 100, local);
    }
    choose_reference(*project.reference_info(cells.front().first, local));
    light_hidden = false;
    refresh_light();
}
void App::toggle_page_others() {
    auto& show = project.light_display().show_all;
    show = !show;
    preferences_.table.through_on_flip = show;
    if (show)
        light_hidden = false;
    refresh_light();
    for (auto [_, widget] : liquid.pages.handles)
        if (scene().contains(widget))
            scene().invalidate(widget);
}
void App::open_light_settings() {
    close_popup_panel();
    auto& editor = light_editor.emplace();
    editor.options = preferences_.table;
    editor.options.through_on_flip = project.light_display().show_all;
    editor.fields = {std::to_string(editor.options.neighbors), std::to_string(editor.options.initial),
                     std::to_string(editor.options.decrease)};
    rebuild = true;
}
void App::light_preferences(Box area) {
    auto& editor = *light_editor;
    const float w = std::min(504.f, area.w - 20), h = std::min(478.f, area.h - 28);
    auto close = [this] {
        light_editor.reset();
        rebuild = true;
    };
    ui::Widget modal{Dlg, 0, ui::Kind::Modal, {(area.w - w) / 2, (area.h - h) / 2, w, h}, 45};
    modal.radius = ui::design::radius.dialog;
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    auto finish = [this, close](SettingsChoice choice) {
        if (choice == SettingsChoice::Discard) {
            close();
            return;
        }
        auto& editor = *light_editor;
        auto next = editor.options;
        auto parse = [&](unsigned i, unsigned& n) {
            auto& f = editor.fields[i];
            auto [end, err] = std::from_chars(f.data(), f.data() + f.size(), n);
            return err == std::errc{} && end == f.data() + f.size() && n <= 100;
        };
        if (!parse(0, next.neighbors) || (next.automatic && (!parse(1, next.initial) || !parse(2, next.decrease)))) {
            editor.error = tr("light.range");
            scene().set_text(20530, editor.error);
            return;
        }
        auto old = preferences_.table;
        auto prefs = preferences_;
        prefs.table = next;
        auto retained = project.light_version().display;
        apply_preferences(SettingsArea::Light, std::move(prefs), choice);
        project.light_display().show_all = next.through_on_flip;
        if (choice == SettingsChoice::Save) {
            retained.show_all = next.through_on_flip;
            project.set_original_opacity(next.original_opacity());
            for (auto& [_, parked_project] : parked)
                parked_project.project.set_original_opacity(next.original_opacity());
            if (next.automatic && (!old.automatic || old.initial != next.initial || old.decrease != next.decrease)) {
                adjust_reference_opacity(local);
                adjust_reference_opacity(shared);
            }
        }
        project.preview_light_display(retained);
        close();
        refresh_light();
    };
    settings_modal(std::move(modal), 20501,
                   [this, finish] {
                       const auto& e = *light_editor;
                       auto initial = preferences_.table;
                       initial.through_on_flip = project.light_display().show_all;
                       const bool changed = e.options != initial || e.fields[0] != std::to_string(initial.neighbors) ||
                                            e.fields[1] != std::to_string(initial.initial) ||
                                            e.fields[2] != std::to_string(initial.decrease);
                       request_settings_exit(SettingsArea::Light, changed, finish);
                   },
                   {w - 48, 10, 32, 32});
    label(20500, Dlg, {18, 12, w - 67, 30}, tr("light.settings"), 18);
    put({20502, Dlg, ui::Kind::Group, {13, 50, w - 24, h - 113}});
    auto item = [&](unsigned n, float x, float y, float width, const char* caption) {
        label(20504 + n, 20502, {x, y, width - 73, 32}, tr(caption), 13);
        ui::Widget value{20510 + n, 20502, ui::Kind::TextField, {x + width - 74, y, 61, 31}, 0, editor.fields[n]};
        value.accessible_name = tr(caption);
        value.enabled = !n || editor.options.automatic;
        value.on_event = [this, n](auto& s, Id id, const auto& e) {
            if (e.type == ui::Input::Change)
                light_editor->fields[n] = s.get(id).text;
        };
        put(value);
    };
    auto flag = [&](unsigned n, float y, const char* label, bool LightOptions::* field) {
        auto on = editor.options.*field;
        button(
            20520 + n, 20502, {5, y, w - 48, 31}, tr(label),
            [this, field] {
                auto& enabled = light_editor->options.*field;
                enabled = !enabled;
                rebuild = true;
            },
            on);
    };
    item(0, 9, 2, w - 45, "light.how_many");
    flag(0, 42, "light.clear_before", &LightOptions::clear);
    flag(1, 80, "light.auto_opacity", &LightOptions::automatic);
    item(1, 9, 119, (w - 45) / 2, "light.initial");
    item(2, 9 + (w - 45) / 2, 119, (w - 45) / 2, "light.step");
    flag(2, 160, "light.overlap", &LightOptions::see_through);
    flag(3, 198, "light.quality", &LightOptions::quality);
    flag(4, 236, "light.interleave", &LightOptions::original);
    flag(5, 274, "light.multiply", &LightOptions::multiply);
    flag(6, 312, "pager.through_setting", &LightOptions::through_on_flip);
    scene().set_vertical_scroll(20502, 350, 0);
    label(20530, Dlg, {18, h - 48, w - 226, 32}, editor.error, 12);
    button(20531, Dlg, {w - 207, h - 49, 90, 33}, tr("settings.close"), [this] { dismiss_settings(); });
    button(
        20532, Dlg, {w - 109, h - 49, 92, 33}, tr("xsheet.apply"),
        [this, finish] {
            finish(!opts.settings.empty() && !settings_error ? SettingsChoice::Save : SettingsChoice::Session);
        },
        true);
}
float App::light_toolbar(Box b) {
    const auto view = panels.building;
    auto& v = panels.layout.panels.at(view);
    const auto active = selected_reference();
    const bool has = bool(active);
    if (has) {
        reference_to_move = active->key();
        selected_light = active->scope;
    }
    const auto w = std::max(140.f, b.w - 12);
    const bool compact = panels.layout.liquid;
    const float primary = std::min(w, 355.f);
    float unit = std::min(35.f, (primary - 61) / 6);
    float pos = 6 + (w - primary) * .5f;
    auto slot = [&](float width, float y = 2) {
        auto box = Box{pos, y, width, 29};
        pos += width;
        return box;
    };
    icon(
        20427, PanelScroll, slot(unit), light_hidden ? Glyph::EyeOff : Glyph::Eye, tr("light.toggle"),
        [this] { dispatch_shortcut("STUDIO_LIGHT_TOGGLE"); }, !light_hidden);
    pos += 3;
    switch_row(20401, PanelScroll, slot(unit * 2),
               {{20401, tr("light.single"),
                 [this] {
                     all_opacity = false;
                     rebuild = true;
                 },
                 Glyph::File},
                {20402, tr("light.all"),
                 [this] {
                     all_opacity = true;
                     rebuild = true;
                 },
                 Glyph::Layers}},
               all_opacity ? 1 : 0);
    auto value = all_opacity ? project.table_opacity() : has ? active->opacity : 100u;
    pos += 5;
    ui::Widget scrub{opacity_text, PanelScroll, ui::Kind::Button, slot(primary - 6 * unit - 11), 0,
                     !has && !all_opacity ? "—" : std::to_string(value) + "%"};
    scrub.font_size = ui::design::type.caption.size;
    scrub.tip = tr("light.scrub");
    scrub.enabled = has || all_opacity;
    scrub.on_event = [this, value, down = std::make_shared<float>()](auto&, auto widget, const auto& e) {
        if (e.type == ui::Input::Down)
            *down = e.position.x;
        else if (((e.type == ui::Input::Move && scene().captured() == widget) || e.type == ui::Input::Up) &&
                 std::isfinite(e.position.x))
            light_opacity(unsigned(std::round(std::clamp(value + e.position.x - *down, 0.f, 100.f))));
        else if (e.type == ui::Input::Cancel)
            light_opacity(value);
    };
    put(std::move(scrub));
    pos += 3;
    icon(
        20404, PanelScroll, slot(unit), Glyph::Opacity, tr("light.slider"),
        [this, view] {
            auto& on = panels.layout.panels.at(view).light_slider;
            on = !on;
            rebuild = true;
        },
        v.light_slider, all_opacity || has);
    const bool restore = project.can_restore_references();
    icon(
        20426, PanelScroll, slot(unit), restore ? Glyph::Undo : Glyph::RemoveAll,
        tr(restore ? "light.restore_all" : "light.clear_all"), [this, restore] { clear_light_tables(restore); }, false,
        !motion && !alignment && (restore || project.has_light_tables()), 16);
    icon(
        20405, PanelScroll, slot(unit), v.light_expanded ? Glyph::Up : Glyph::Down, tr("light.expand"),
        [this, view] {
            auto& on = panels.layout.panels.at(view).light_expanded;
            on = !on;
            panels.changed = rebuild = true;
        },
        false, true);
    float y = 35;
    if (v.light_slider) {
        slider(opacity_slider, PanelScroll, {7, y, w - 3, 24}, 0, 100, value,
               [this](auto n) { light_opacity(unsigned(std::round(n))); });
        y += 27;
    }
    const bool ready = project.active_id() && !project.blank() && !motion;
    const auto group = reference_group();
    // Keep both switches reachable even with the detailed toolbar closed.
    const bool wrap_switches = w < 270;
    const auto strip = std::min(w, 300.f);
    const auto gap = strip >= 230 ? 6.f : 4.f;
    const auto cell = (strip - (wrap_switches ? 0 : 108) - 2 * gap) / 5;
    pos = 6 + (w - strip) * .5f;
    auto action = [&] {
        auto r = Box{pos, y, cell, 41};
        pos += cell;
        return r;
    };
    auto divider = [&] {
        ui::Widget rule{dynamic_id++, PanelScroll, ui::Kind::Label, {pos, y + 10, gap, 21}};
        rule.paint = [this](ui::Painter& p, Box r) {
            const float x = r.x + r.w / 2;
            p.line({x, r.y}, {x, r.y + r.h}, ui::palette(scene().theme()).edge, 1);
        };
        put(std::move(rule));
        pos += gap;
    };
    icon(
        18457, PanelScroll, action(), Glyph::FollowSheet, tr("light.original"), [this] { show_original(true); },
        project.following(), bool(project.sheet()), 18);
    icon(
        20418, PanelScroll, action(), Glyph::SelectCels, tr("pager.add_pair"), [this] { register_neighbors(); }, false,
        ready, 19);
    divider();
    icon(
        18456, PanelScroll, action(), Glyph::AlignCels,
        tr("light.align_action"),
        [this] {
            close_popup_panel();
            start_alignment();
        },
        false, ready, 22);
    icon(
        20422, PanelScroll, action(), Glyph::LightMove, tr("light.pose_action"),
        [this] { select_tool(Tool::LightMove); },
        free_transform && free_transform->lighting(), !motion && can_move_reference(), 22);
    divider();
    const auto pager = panels.layout.standard_pager;
    const bool shown = !compact && pager && panels.layout.orbs.at(pager).open &&
                       panels.layout.orbs.at(pager).role == OrbRole::LightPager;
    const auto toggle = [this, view, compact] {
        if (!compact) {
            menu_action("SHOW/light-pager");
            return;
        }
        auto parent = panels.layout.orbs.contains(view) ? view : 0;
        auto center =
            parent ? orb_point(liquid.free, displayed_orb(view)) : ui::Point{liquid.free.w * .5f, liquid.free.h * .5f};
        close_popup_panel();
        add_quick_orb(OrbRole::LightPager, center, parent);
    };
    const bool pager_enabled = (ready || shown) && !xview.open && !file_view.open;
    icon(20423, PanelScroll, action(), Glyph::LightPager, tr("pager.light"), toggle, shown, pager_enabled, 19);
    if (wrap_switches) {
        pos = 6 + (w - 108) / 2;
        y += 37;
    }
    glass_toggle(
        20424, PanelScroll, {pos, y + 6, 52, 29}, tr("pager.through"), project.light_display().show_all,
        [this] { toggle_page_others(); }, ready, tr("pager.through_hint"), view, Glyph::Layers);
    glass_toggle(
        20428, PanelScroll, {pos + 56, y + 6, 52, 29}, tr("light.multiply"), preferences_.table.multiply,
        [this] {
            auto next = preferences_;
            next.table.multiply = !next.table.multiply;
            if (!opts.settings.empty() && !settings_error)
                next.save(opts.settings);
            preferences_.table.multiply = next.table.multiply;
            refresh_light();
        },
        !motion, tr("light.multiply"), view, Glyph::Multiply);
    y += 45;
    if (!v.light_expanded)
        return y;
    const bool wrap = w < 256;
    unit = wrap ? std::min(36.f, w / 5) : std::min(34.f, (w - 74) / 7);
    pos = wrap ? 6 + (w - unit * 5) / 2 : 6;
    icon(
        18455, PanelScroll, slot(unit, y), Glyph::ImportIn, tr("light.file"), [this] { select_reference(); }, false,
        !checking.valid());
    icon(
        20407, PanelScroll, slot(unit, y), Glyph::Remove, tr("light.release"), [this] { remove_light(false); }, false,
        has);
    icon(
        20408, PanelScroll, slot(unit, y), Glyph::RemoveAll, tr("light.remove_all"), [this] { remove_light(true); },
        false, has);
    icon(20409, PanelScroll, slot(unit, y), Glyph::Settings, tr("light.settings"), [this] { open_light_settings(); });
    auto manage = [&] {
        icon(18452, PanelScroll, slot(unit, y), Glyph::More, tr("light.manage"), [this] {
            close_popup_panel();
            modal_references = rebuild = true;
        });
    };
    if (wrap) {
        manage();
        y += 34;
        pos = 6;
    }
    icon(20410, PanelScroll, slot(unit, y), Glyph::Back, tr("light.prev"), [this] { step_light(-1); }, false, has);
    std::vector<std::string> items{tr("light.pick")};
    std::vector<DrawingId> ids{0};
    std::size_t selected = 0;
    if (has) {
        auto& d = project.drawing(active->id);
        for (auto& candidate : project.drawings())
            if (candidate.bank == d.bank && candidate.track == d.track && !candidate.pinned &&
                candidate.id != project.active_id()) {
                if (candidate.id == active->id)
                    selected = items.size();
                items.push_back(utf8(path_of(candidate.name).stem()));
                ids.push_back(candidate.id);
            }
    }
    dropdown(20412, PanelScroll, slot(w - (wrap ? 2 : 7) * unit, y), items, selected, [this, ids = std::move(ids)](auto n) {
        if (n)
            change_reference(ids.at(n));
    });
    icon(20411, PanelScroll, slot(unit, y), Glyph::Forward, tr("light.next"), [this] { step_light(1); }, false, has);
    if (!wrap)
        manage();
    y += 34;
    pos = 6;
    unit = std::min(30.f, w / 8.f);
    icon(
        20414, PanelScroll, slot(unit, y), Glyph::Reset, tr("light.reset"),
        [this] {
            for (const auto& r : reference_group())
                reset_light(r);
        },
        false, has);
    for (unsigned i = 0; i < 2; ++i)
        icon(
            20415 + i, PanelScroll, slot(unit, y), i ? Glyph::UpFlip : Glyph::LeftFlip,
            tr(i ? "light.flip_y" : "light.flip_x"),
            [this, i] {
                for (auto r : reference_group()) {
                    auto& flag = i ? r.flip_y : r.flip_x;
                    flag = !flag;
                    project.configure_reference(r);
                    refresh_light();
                }
            },
            has && (i ? active->flip_y : active->flip_x), has);
    const bool inline_pose = w >= 442;
    const float color_width = inline_pose ? std::min(w - 215, 256.f) : w;
    auto available = color_width - 3 * unit;
    dropdown(
        20417, PanelScroll, slot(available - unit - 4, y), {tr("light.full_color"), tr("light.mono"), tr("light.half")},
        has ? std::size_t(active->mode) : 0,
        [this](auto n) {
            if (auto r = selected_reference()) {
                r->mode = PreviewReferenceMode(n);
                project.configure_reference(*r);
                if (free_transform)
                    free_transform->textures.erase(r->key());
                refresh_light();
            }
        },
        true);
    pos += 4;
    ui::Widget swatch{20425, PanelScroll, ui::Kind::Button, slot(unit, y)};
    swatch.tip = swatch.accessible_name = tr("light.tint");
    swatch.plain = true;
    swatch.enabled = has && !motion;
    swatch.paint = [this, active](auto& p, Box b) {
        const auto c = ui::palette(scene().theme());
        auto color = active ? ui::Color::rgb(active->tint) : c.panel;
        p.control(b.inset(1), c.background, 7, false, c.edge, 1);
        p.box(b.inset(4), color, 4, c.secondary, 1);
        if (active && active->mode == PreviewReferenceMode::Color) {
            p.line({b.x + 5, b.y + b.h - 5}, {b.x + b.w - 5, b.y + 5}, c.background, 3);
            p.line({b.x + 5, b.y + b.h - 5}, {b.x + b.w - 5, b.y + 5}, c.ink, 1);
        }
    };
    swatch.on_event = [this, active](auto&, Id, const ui::Event& e) {
        if (active && e.type == ui::Input::Action)
            open_light_tint(*active);
    };
    put(std::move(swatch));
    if (!inline_pose)
        y += 34;
    const auto pivot = group.empty() ? Reference{} : registration_basis(group.front());
    const auto scale = std::hypot(pivot.pose.a, pivot.pose.b);
    const auto angle = std::atan2(pivot.pose.b, pivot.pose.a) * 180 / std::numbers::pi;
    const auto pose_x = inline_pose ? color_width + 6 : 0.f;
    const auto field_width = (w - pose_x - 5) * .5f;
    for (unsigned n = 0; n < 2; ++n) {
        auto caption = tr(n ? "align.scale" : "align.angle");
        auto format = [n](double value) { return pose_caption(n, value); };
        const auto initial = n ? 100 * scale : angle;
        ui::Widget scrub{20420 + n, PanelScroll,    ui::Kind::Button, {6 + pose_x + n * (field_width + 5), y, field_width, 29},
                         0,         format(initial)};
        scrub.enabled = !group.empty();
        scrub.tip = tr("light.transform_scrub");
        scrub.accessible_name = caption;
        scrub.font_size = ui::design::type.caption.size;
        scrub.on_event = [this, n, group, pivot, view, initial, angle, scale, format,
                          start = std::make_shared<std::optional<TransformBox>>(),
                          down = std::make_shared<ui::Point>()](auto& s, ui::Id id, const ui::Event& e) mutable {
            if (group.empty())
                return;
            if (e.type == ui::Input::Down) {
                *down = e.position;
                start->reset();
                if (free_transform && free_transform->includes(pivot) && transform_current())
                    *start = free_transform->box;
            } else if (e.type == ui::Input::Cancel) {
                if (*start && free_transform && free_transform->includes(pivot) && transform_current())
                    set_transform_box(**start);
                else if (!*start)
                    for (const auto& ref : group)
                        project.configure_reference(ref);
                refresh_light();
            } else if ((e.type == ui::Input::Move && s.captured() == id) || e.type == ui::Input::Up) {
                const double dx = e.position.x - down->x;
                if (!std::isfinite(dx))
                    return;
                if (e.type == ui::Input::Up && std::abs(dx) < 1 && std::abs(e.position.y - down->y) < 1) {
                    auto& expanded = panels.layout.panels.at(view).light_detail[pivot.scope == local ? 0 : 1];
                    expanded = expanded == pivot.registration ? 0 : pivot.registration;
                    rebuild = true;
                    return;
                }
                auto now = project.reference_info(pivot.key(), pivot.scope);
                if (!now)
                    return;
                const auto value = n ? std::max(1., initial + dx) : std::remainder(initial + dx, 360.);
                transform_lights(*now, n ? value / 100. : scale, n ? angle : value);
                sync_text(20420 + n, format(value));
            }
        };
        put(std::move(scrub));
    }
    return y + 34;
}
void App::light_table_panel(ui::Rect b) {
    const auto view = panels.building;
    const auto ready = project.active_id() && !project.blank();
    const auto w = std::max(140.f, b.w - 12);
    auto& state = panels.layout.panels.at(view);
    const float toolbar = light_toolbar(b);
    constexpr float folded_height = 34;
    const auto folded = state.light_folded;
    const auto sections = unsigned(!folded[0]) + unsigned(!folded[1]);
    const auto expanded_height =
        sections ? std::max(80.f, (b.h - toolbar - 9 - (2 - sections) * folded_height) / sections) : folded_height;
    const std::array heights{folded[0] ? folded_height : expanded_height, folded[1] ? folded_height : expanded_height};
    auto rows = std::make_shared<PanelRows>();
    rows->cross_lanes = true;
    rows->drag_out = [this, rows = std::weak_ptr<PanelRows>(rows)](PanelRows::Slot from, const ui::Event& e,
                                                                   bool handled) {
        if (e.type == ui::Input::Cancel || rows.expired()) {
            close_deck();
            return;
        }
        auto scope = from.lane ? ReferenceScope::Shared : ReferenceScope::Drawing;
        auto list = project.light_rows(scope);
        if (from.gap >= list.size())
            return;
        const auto& ref = list[from.gap];
        if (handled || (scope == local && ref.id == project.active_id())) {
            close_deck();
            return;
        }
        drag_reference(e, e.type == ui::Input::Up, ref.key(), nullptr, {}, scope);
    };
    rows->move = [this, serial = project_serial, owner = project.active_id(), rev = project.light_revision(),
                  view](PanelRows::Slot from, PanelRows::Slot to) {
        if (serial != project_serial || project.active_id() != owner || rev != project.light_revision() ||
            opening.valid() || motion)
            return;
        auto before = from.lane ? shared : local;
        auto after = to.lane ? shared : local;
        auto ref = project.light_rows(before).at(from.gap);
        auto sheet = project.working_sheet();
        if (before == local && ref.id == owner) {
            if (after != local)
                return;
            sheet.above = to.gap - (to.gap > from.gap);
            if (project.set_working_sheet(owner, sheet))
                refresh_light();
            return;
        }
        const bool above = after == local && to.gap <= sheet.above;
        const auto gap = to.gap - (after == local && !above);
        if (!project.move_reference(ref.key(), before, after, gap, above))
            return;
        if (checked_lights.erase({before, ref.key()}))
            checked_lights.insert({after, ref.key()});
        if (light_anchor == LightKey{before, ref.key()})
            light_anchor = LightKey{after, ref.key()};
        auto& expanded = panels.layout.panels.at(view).light_detail;
        if (expanded[from.lane] == ref.registration && from.lane != to.lane) {
            expanded[from.lane] = 0;
            expanded[to.lane] = ref.registration;
        }
        ref.scope = after;
        choose_reference(ref);
        refresh_light();
    };
    for (unsigned group = 0; group < 2; ++group) {
        const bool local = group == 0;
        auto scope = local ? ReferenceScope::Drawing : ReferenceScope::Shared;
        auto refs = project.light_rows(scope);
        const auto sheet = project.working_sheet();
        const auto section = 18460u + group, body = 18466u + group;
        const float top = toolbar + group * (heights[0] + 5);
        const float height = heights[group];
        ui::Widget region{section, PanelScroll, ui::Kind::Panel, {6, top, w, height}};
        region.radius = ui::design::radius.panel;
        region.control_glass =
            preferences_.placement == GlassPlacement::Panels ||
            ((panels.layout.liquid || panels.floating) && preferences_.placement != GlassPlacement::Off);
        region.translucent = region.control_glass;
        put(region);
        auto target = *panels.control(view, section);
        light_drop_targets.emplace(target, std::pair{view, scope});
        table_gaps[target] = [this, rows, scope](ui::Point p) {
            if (auto gap = rows->locate(scene(), p, std::nullopt);
                gap && bool(gap->lane) == (scope == ReferenceScope::Shared))
                return gap->gap;
            if (scope == ReferenceScope::Drawing && project.active_id() && !project.blank())
                return project.working_sheet().above + 1;
            return project.references(scope).size();
        };
        std::string title = tr(local ? "light.local" : "light.common");
        if (local && ready && w > 283)
            title += "  ·  " + project.active().name;
        const bool show_key = local && w >= 219;
        icon(
            18474 + group, section, {2, 1, 28, 30}, folded[group] ? Glyph::Expand : Glyph::Down,
            tr(folded[group] ? "light.expandSection" : "light.foldSection") + " · " +
                tr(local ? "light.local" : "light.common"),
            [this, view, group] {
                auto& collapsed = panels.layout.panels.at(view).light_folded[group];
                collapsed = !collapsed;
                panels.changed = rebuild = true;
            },
            false, true, 15);
        label(18462 + group, section, {32, 1, std::max(1.f, w - (show_key ? 168 : 136)), 30},
              title + "  " + std::to_string(refs.size() - (local && ready)), 12);
        if (show_key)
            icon(
                18472, section, {w - 134, 1, 29, 29}, Glyph::Bulb, tr("light.show_original"),
                [this] { show_original(false); }, false, ready && bank == ScoreBank::Derived);
        std::vector<DrawingId> ids{0};
        std::vector<std::string> items{tr("light.add_short")};
        for (auto& d : project.drawings()) {
            if (local && d.id == project.active_id())
                continue;
            ids.push_back(d.id);
            std::string role =
                d.bank ? tr(*d.bank == ScoreBank::Primary ? "sheet_panels.key" : "sheet_panels.ib") + "  " : "";
            items.push_back(role + d.name);
        }
        icon(
            18470 + group, section, {w - 102, 1, 29, 29}, Glyph::AddLight, tr("light.from_selection"),
            [this, scope] {
                const auto added = project.reference(selection, scope);
                if (scope == ReferenceScope::Drawing) {
                    auto gap = project.working_sheet().above;
                    for (const auto& row : added)
                        project.move_reference(row.key(), scope, scope, gap++);
                }
                if (!added.empty()) {
                    forget_light_checks();
                    choose_reference(added.front());
                }
                adjust_reference_opacity(scope);
                selection.clear();
                composition.clear();
                light_hidden = false;
                refresh();
            },
            false, !selection.empty() && (!local || ready));
        dropdown(18464 + group, section, {w - 72, 2, 68, 26}, std::move(items), 0,
                 [this, ids = std::move(ids), scope](auto n) {
                     if (n)
                         add_reference(ids.at(n), scope);
                 });
        if (folded[group])
            continue;
        put({body, section, ui::Kind::Group, {1, 33, w - 2, height - 35}});
        auto& lane = rows->lanes[group];
        lane.port = *panels.control(view, body);
        lane.fill_port = true;
        const float line = w - 15;
        float y = 0;
        if (refs.empty()) {
            label(18468 + group, body, {3, 0, line - 3, height - 35},
                  tr(local && !ready ? "light.need_drawing" : "light.drop"), 12, ui::Align::Center);
        }
        std::map<DrawingId, std::size_t> copies, position;
        for (const auto& ref : refs)
            ++copies[ref.id];
        for (std::size_t i = 0; i < refs.size(); ++i) {
            lane.edges.push_back(y);
            auto ref = refs[i];
            auto& d = project.drawing(ref.id);
            const auto ordinal = i - (local && ready && i > sheet.above);
            auto base = reference_row(group, ordinal);
            if (local && ready && ref.id == project.active_id()) {
                base = reference_row(2, 0);
                const bool narrow = line < 206;
                auto current = [this, id = ref.id, serial = project_serial](auto edit) {
                    if (project_serial != serial || project.active_id() != id || project.blank())
                        return;
                    auto page = project.working_sheet();
                    const bool shown = page.visible;
                    edit(page);
                    if (project.set_working_sheet(id, page)) {
                        if (shown != page.visible)
                            refresh_light(id);
                        else
                            refresh_light();
                    }
                };
                icon(
                    base, body, {1, y + 5, 25, 29}, sheet.visible ? Glyph::Eye : Glyph::EyeOff,
                    tr(sheet.visible ? "light.hide" : "light.show"),
                    [current] { current([](auto& page) { page.visible = !page.visible; }); }, false, true, 15);
                ui::Widget self{
                    base + 1, body, ui::Kind::Button, {28, y + 2, std::max(34.f, line - 85), narrow ? 34.f : 20.f}};
                self.plain = true;
                self.selected = true;
                self.text = tr("light.working") + " · " + d.name;
                self.tip = tr("light.workingHint");
                self.accessible_name = self.text;
                self.font_size = ui::design::type.caption.size;
                rows->attach(self, {group, i}, true);
                put(std::move(self));
                button(
                    base + 2, body, {line - 55, y + 3, 55, 29}, tr("mix.half"),
                    [current] { current([](auto& page) { page.half = !page.half; }); }, sheet.half, true,
                    tr("light.half"));
                float sy = y + (narrow ? 35.f : 21.f);
                auto right = narrow ? line - 1 : line - 57;
                label(base + 3, body, {right - 41, sy, 41, 20}, std::to_string(sheet.opacity) + "%", 11,
                      ui::Align::Right);
                ui::Widget fade{base + 4,
                                body,
                                ui::Kind::Slider,
                                {narrow ? 3.f : 28.f, sy - 1, std::max(20.f, right - (narrow ? 47.f : 72.f)), 22}};
                fade.value = sheet.opacity;
                fade.maximum = 100;
                fade.tip = tr("light.working");
                fade.on_event = [this, base, current, sheet](auto& scene, Id id, const auto& e) {
                    if (e.type != ui::Input::Change && e.type != ui::Input::Cancel)
                        return;
                    unsigned value =
                        e.type == ui::Input::Cancel ? sheet.opacity : unsigned(std::lround(scene.get(id).value));
                    current([value](auto& page) { page.opacity = value; });
                    sync_text(base + 3, std::to_string(value) + "%");
                };
                put(std::move(fade));
                y += narrow ? 59.f : 44.f;
                continue;
            }
            const auto name_tag = copies[ref.id] > 1 ? std::to_string(++position[ref.id]) + " · " + d.name : d.name;
            bool expanded = state.light_detail[group] == ref.registration;
            icon(
                base, body, {1, y + 5, 25, 29}, ref.visible ? Glyph::Eye : Glyph::EyeOff,
                tr(ref.visible ? "light.hide" : "light.show"),
                [this, ref] {
                    if (project.set_reference_visible(ref.key(), !ref.visible, ref.scope))
                        refresh_light(ref.id);
                },
                false, true, 15);
            const bool checked = checked_owner == project.active_id() && checked_lights.contains({ref.scope, ref.key()});
            ui::Widget check{base + 13, body, ui::Kind::Button, {26, y + 3, 24, 34}};
            check.plain = true;
            check.selected = checked;
            check.enabled = ref.id != project.active_id();
            check.accessible_name = check.tip = tr("light.select_group") + "  " + name_tag;
            check.paint = [this, checked](auto& painter, ui::Rect r) {
                const auto colors = ui::palette(scene().theme());
                const ui::Rect box{r.x + (r.w - 16) * .5f, r.y + (r.h - 16) * .5f, 16, 16};
                painter.control(box, checked ? colors.accent : colors.background, 4, checked,
                                checked ? colors.accent : colors.secondary, 1);
                if (checked)
                    glyph(painter, box, Glyph::Check, colors.on_accent, 12);
            };
            check.on_event = [this, ref, view](auto&, auto, const auto& event) {
                if (event.type == ui::Input::Action)
                    select_light_row(ref, event.modifiers, view, true);
            };
            put(std::move(check));
            const auto name_x = line >= 260 ? 99.f : 77.f;
            ui::Widget pic{base + 1, body, ui::Kind::Button, {51, y + 4, name_x - 55, 34}};
            pic.plain = true;
            pic.selected = checked || (reference_to_move == ref.key() && ref.scope == selected_light);
            pic.tip = d.name + " · " + tr("light.drag");
            pic.accessible_name = d.name;
            pic.paint = [this, ref](auto& p, ui::Rect r) {
                auto c = ui::palette(scene().theme());
                p.control(r, c.background, 4);
                auto hint = preview_hint(ref.id);
                if (!hint)
                    return;
                auto fit = std::min((r.w - 2) / hint->width, (r.h - 2) / hint->height);
                auto w = hint->width * fit, h = hint->height * fit;
                p.image({r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, w, h}, hint, ref.visible ? 1.f : .44f);
            };
            auto select = [this, ref, view](auto&, auto, const auto& e) {
                if (e.type == ui::Input::Action)
                    select_light_row(ref, e.modifiers, view, false);
            };
            pic.on_event = select;
            rows->attach(pic, {group, i}, true);
            put(std::move(pic));
            const bool compact_row = line < 250;
            auto right = compact_row ? line : line - 50.f;
            ui::Widget name{base + 2,
                            body,
                            ui::Kind::Button,
                            {name_x, y, std::max(1.f, right - name_x - 52), 21},
                            0,
                            (ref.tracked ? tr("light.auto") + " · " : "") + name_tag};
            name.plain = true;
            name.font_size = ui::design::type.caption.size;
            name.align = ui::Align::Left;
            name.selected = checked || (ref.key() == reference_to_move && ref.scope == selected_light);
            name.on_event = select;
            rows->attach(name, {group, i});
            put(std::move(name));
            const auto mix_id = reference_row(3 + group, ordinal);
            const bool multiply = ref.multiply.value_or(preferences_.table.multiply);
            glass_toggle(
                mix_id, body, {compact_row ? line - 47 : line - 101, compact_row ? y + 40 : y + 5, 47, 27},
                tr("light.rowMultiply"), multiply,
                [this, ref, multiply] {
                    auto value = ref;
                    value.multiply = !multiply;
                    if (project.configure_reference(value))
                        refresh_light();
                },
                true, tr("light.rowMultiply"), view, Glyph::Multiply);
            float sy = y + (compact_row ? 42.f : 23.f), sx = compact_row ? 4.f : name_x;
            const auto end = compact_row ? line - 50.f : right - 54.f;
            label(base + 3, body, {end - 43, sy, 43, 20}, std::to_string(ref.opacity) + "%", 11, ui::Align::Right);
            ui::Widget fade{base + 4, body, ui::Kind::Slider, {sx, sy - 2, std::max(18.f, end - sx - 44), 24}};
            fade.maximum = 100;
            fade.value = ref.opacity;
            fade.tip = tr("layers.opacity");
            fade.on_event = [this, ref, base](auto& scene, Id id, const auto& e) {
                if (e.type != ui::Input::Change && e.type != ui::Input::Cancel)
                    return;
                auto value = e.type == ui::Input::Cancel ? ref.opacity : unsigned(std::lround(scene.get(id).value));
                if (project.set_reference_opacity(ref.key(), value, ref.scope)) {
                    sync_text(base + 3, std::to_string(value) + "%");
                    if (!all_opacity && reference_to_move == ref.key() && selected_light == ref.scope) {
                        sync_text(opacity_text, std::to_string(value) + "%");
                        sync_value(opacity_slider, value);
                    }
                    refresh_light();
                }
            };
            put(std::move(fade));
            icon(
                base + 5, body, {line - 52, y + 4, 26, 29}, Glyph::MovePaper, tr("light.transform"),
                [this, view, group, ref] {
                    choose_reference(ref);
                    auto& id = panels.layout.panels.at(view).light_detail[group];
                    id = id == ref.registration ? 0 : ref.registration;
                    rebuild = true;
                },
                expanded, true, 15);
            icon(
                base + 6, body, {line - 25, y + 4, 26, 29}, Glyph::Close, tr("light.release"),
                [this, ref] {
                    checked_lights.erase({ref.scope, ref.key()});
                    project.unreference(ref.key(), ref.scope);
                    composition.clear();
                    refresh();
                },
                false, true, 14);
            y += compact_row ? 70 : 46;
            if (!expanded)
                continue;
            const auto transform = registration_basis(ref).pose;
            const auto scalar = std::hypot(transform.a, transform.b);
            const auto angle = std::atan2(transform.b, transform.a) * 180 / std::numbers::pi;
            const float part = (line - 12) / 2;
            const std::array values{scalar * 100, angle, transform.x, transform.y};
            constexpr std::array fields{"align.scale", "align.angle", "light.x", "light.y"};
            for (unsigned k = 0; k < 4; ++k) {
                auto x = 4 + (k % 2) * (part + 4);
                auto top = y + 32 * (k / 2);
                const auto field = base + (k < 2 ? 7 + k : 12 + k);
                ui::Widget text{field,
                                body,
                                ui::Kind::TextField,
                                {x + (k >= 2 ? 20.f : 0.f), top, part - 20, 28},
                                0,
                                field_value(values[k])};
                text.accessible_name = tr(fields[k]);
                text.tip = text.accessible_name + tr("align.enter");
                text.on_event = [this, ref, k](auto& s, ui::Id id, const auto& e) {
                    if (e.type != ui::Input::KeyDown || e.key != ui::Key::Return)
                        return;
                    const auto& str = s.get(id).text;
                    double value{};
                    std::istringstream stream(str);
                    stream.imbue(std::locale::classic());
                    if (!(stream >> value) || !stream.eof() || !std::isfinite(value) || (!k && value <= 0)) {
                        message(tr("align.bad_pose"));
                        return;
                    }
                    const auto current = project.reference_info(ref.key(), ref.scope);
                    if (!current)
                        return;
                    const auto pose = registration_basis(*current).pose;
                    if (k < 2) {
                        transform_lights(*current, k ? std::hypot(pose.a, pose.b) : value / 100,
                                         k ? value : std::atan2(pose.b, pose.a) * 180 / std::numbers::pi);
                    } else {
                        auto targets = reference_group();
                        if (std::ranges::find(targets, *current) == targets.end())
                            targets = {*current};
                        const double change = value - (k == 2 ? pose.x : pose.y);
                        if (free_transform && free_transform->includes(*current) && transform_current()) {
                            const auto center = reference_values(*free_transform).center;
                            change_reference(k == 2 ? ReferenceChange::PositionX : ReferenceChange::PositionY,
                                             (k == 2 ? center.x : center.y) + change);
                            return;
                        }
                        for (auto& item : targets)
                            (k == 2 ? item.pose.x : item.pose.y) += change;
                        project.configure_references(targets);
                        refresh_light();
                    }
                };
                put(text);
                if (k < 2)
                    label(base + 9 + k, body, {x + part - 18, top, 18, 28}, k ? "°" : "%", 12, ui::Align::Center);
                else
                    label(dynamic_id++, body, {x, top, 18, 28}, k == 2 ? "X" : "Y", 12, ui::Align::Center);
            }
            y += 64;
            button(
                base + 11, body, {4, y, part, 26}, tr("align.move"),
                [this, ref] {
                    choose_reference(ref);
                    select_tool(Tool::LightMove);
                },
                keys.target(options.tool) == Tool::LightMove && reference_to_move == ref.key());
            if (d.available)
                button(base + 12, body, {8 + part, y, part, 26},
                       tr("references.update_v") + std::to_string(d.available->revision),
                       [this, ref] { update_pin(ref.id); });
            else if (!ref.tracked)
                button(
                    base + 12, body, {8 + part, y, part, 26}, tr(local ? "light.to_common" : "light.to_local"),
                    [rows, group, i, this, local] {
                        const auto target = local ? ReferenceScope::Shared : ReferenceScope::Drawing;
                        rows->move({group, i}, {1 - group, project.light_rows(target).size()});
                    },
                    false, local || (ready && ref.id != project.active_id()));
            y += 32;
        }
        lane.edges.push_back(y);
        scene().set_vertical_scroll(*panels.control(view, body), y, state.light_scroll[group], 43);
    }
    const float total = heights[0] + heights[1] + toolbar + 9;
    put(rows->overlay(scene(), dynamic_id++, PanelScroll, {0, 0, b.w, total}));
    if (total > b.h)
        scroll_panel(PanelScroll, total);
}
}  // namespace retas::studio
