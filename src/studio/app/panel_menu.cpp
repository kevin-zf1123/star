#include "app.hpp"
#include <algorithm>
#include <iostream>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
using ui::DockEdge;
using ui::DockFold;
Box centered(Box r, float w, float h) {
    w = std::min(w, r.w - 24);
    h = std::min(h, r.h - 24);
    return {(r.w - w) * .5f, (r.h - h) * .5f, w, h};
}
std::string trim(std::string text) {
    auto start = text.find_first_not_of(" \t\r\n");
    if (start == text.npos)
        throw std::invalid_argument(tr("panel_menu.enter_a_workspace_name"));
    return text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1);
}
constexpr std::size_t separate_window = 5;
std::vector<std::string> positions(const ui::Desktop& desktop, bool placeholder) {
    std::vector<std::string> choices;
    if (placeholder)
        choices.emplace_back(tr("panel_menu.choose_position"));
    for (auto key : {"docking.float", "panel_menu.left", "panel_menu.right", "panel_menu.top", "panel_menu.bottom"})
        choices.emplace_back(tr(key));
    if (desktop.can_detach())
        choices.emplace_back(tr("panel_menu.native_window"));
    return choices;
}
constexpr auto doc = ui::DockLayout::document;
}  // namespace
void App::choose_layout(StudioLayout next) {
    liquid.modifiers = {};
    panels.layout = std::move(next);
    panels.expanded.clear();
    panels.menu_view = 0;
    panels.manager = false;
    panels.replaced = panels.changed = rebuild = true;
    if (auto id = panels.layout.first(Panel::Timing))
        vertical = panels.layout.panels.at(id).vertical;
    hide_panels = false;
}
void App::remember_layout() {
    if (popup_view)
        close_popup_panel();
    if (opts.startup_check || settings_error || panels.saved.damaged || opts.settings.empty() || !opts.capture.empty())
        return;
    home.remember_drawing(*this);
    try {
        capture_scrolls();
        panels.saved.session = panels.layout;
        const auto* preview = temporary_environment ? &*temporary_environment
                              : environment_edit    ? &*environment_edit
                                                    : nullptr;
        if (preview && vertical != preview->vertical) {
            if (preview->layout)
                panels.saved.session = *preview->layout;
            else
                panels.saved.session->move_timeline(preview->vertical);
        }
        auto& views = panels.saved.session->panels;
        if (temporary_timing && views.contains(temporary_timing->view)) {
            auto& stored = views.at(temporary_timing->view);
            stored.slider_left = temporary_timing->slider_left;
            stored.all_ticks = temporary_timing->all_ticks;
            stored.frame_span = temporary_timing->span;
            stored.play_visible = temporary_timing->visible;
        }
        if (temporary_playback)
            if (auto id = playback_timeline(); id && views.contains(id))
                views.at(id).play_visible = temporary_playback->visible;
        panels.saved.save(opts.settings);
    } catch (const std::exception& e) {
        std::cerr << "Unable to save the current workspace: " << e.what() << '\n';
        message(tr("panel_menu.workspace_save_failed") + std::string(tr(e.what())));
    }
}
void App::open_workspace() {
    panels.menu_view = 0;
    panels.manager = true;
    panels.confirm_delete = false;
    panels.choice = panels.saved.selected;
    if (!panels.saved.named.contains(panels.choice))
        panels.choice = panels.saved.named.empty() ? std::string{} : panels.saved.named.begin()->first;
    panels.name.clear();
    rebuild = true;
}
void App::position_panel(Id view, std::size_t position) {
    auto& desk = panels.layout;
    auto& p = desk.panels.at(view);
    const auto b = scene().viewport();
    if (position == 0 || position == separate_window) {
        auto s = desk.minimum(view);
        float w = std::max(s.x, 288.f), h = std::max(s.y, 326.f);
        if (p.kind == Panel::Commands) {
            w = 578;
            h = 46;
        }
        if (p.kind == Panel::Filmstrip || p.kind == Panel::Timing) {
            w = p.vertical ? 156 : 478;
            h = p.vertical ? 390 : 120;
        }
        if (p.kind == Panel::Assignments || p.kind == Panel::Versions || p.kind == Panel::LightTable ||
            p.kind == Panel::Batch) {
            w = std::min(390.f, b.w - 16);
            h = std::min(560.f, b.h - 16);
        }
        if (p.kind == Panel::ToolDetail) {
            w = std::min(566.f, b.w - 20);
            h = std::min(692.f, b.h - 20);
        }
        if (p.kind == Panel::PressureIR) {
            w = std::min(410.f, b.w - 16);
            h = std::min(594.f, b.h - 16);
        }
        if (p.kind == Panel::Tools) {
            w = 112;
            h = 435;
        }
        const auto& frames = desk.dock.state().floats;
        const auto delta = 22 * float(frames.size() % 6);
        const auto* canvas = panels.cell(doc);
        const auto r = canvas ? canvas->area : b;
        Box rect{r.x + (r.w - w) / 2 + delta, r.y + (r.h - h) / 2 + delta, w, h};
        if (p.kind == Panel::PressureIR) {
            rect.x = std::max(8.f, b.w - w - 12);
            rect.y = std::max(8.f, (b.h - h) * .25f);
        }
        if (p.kind == Panel::ToolDetail) {
            rect.x = std::clamp(rect.x, 8.f, std::max(8.f, b.w - w - 8));
            rect.y = std::clamp(rect.y, 8.f, std::max(8.f, b.h - h - 8));
        }
        auto root = desk.dock.float_view(view, rect);
        if (position == separate_window && panels.desktop.can_detach())
            desk.dock.move_float(root, rect,
                                 ui::Point{panels.desktop.origin.x + rect.x, panels.desktop.origin.y + rect.y});
    } else {
        constexpr DockEdge edges[] = {DockEdge::Left, DockEdge::Right, DockEdge::Above, DockEdge::Below};
        const auto edge = edges[position - 1];
        const bool side = position <= 2;
        if (p.kind == Panel::Timing || p.kind == Panel::Filmstrip)
            p.vertical = side;
        auto min = desk.minimum(view);
        const auto size = side ? std::max(min.x, 197.f) : std::max(min.y, 126.f);
        desk.dock.dock(view, desk.dock.state().root, edge, std::min(.5f, size / (side ? b.w : b.h)));
    }
    if (auto i = desk.first(Panel::Timing))
        vertical = desk.panels.at(i).vertical;
    panels.expanded.clear();
    hide_panels = false;
    panels.changed = rebuild = true;
}
void App::duplicate_panel(Id view) {
    capture_scrolls();
    auto id = panels.layout.duplicate(view);
    position_panel(id, 0);
    message(std::string(panel_type(panels.layout.panels.at(view).kind).title()) +
            tr("panel_menu.synchronized_view_added"));
}
void App::panel_dialog(Box screen) {
    auto& u = panels;
    const Id view = u.menu_view;
    const auto& settings = u.layout.panels.at(view);
    auto type = settings.kind;
    auto node = u.layout.dock.stack(view);
    const auto group = u.layout.group(node);
    const auto& stack = u.layout.dock.state().nodes.at(node);
    const auto close = [this] {
        panels.menu_view = 0;
        rebuild = true;
    };
    Box r = centered(screen, 330, 330);
    if (auto it = u.menus.find(view); it != u.menus.end() && !scene().surface_of(it->second)) {
        const auto origin = scene().bounds(it->second);
        r.x = std::clamp(origin.x + origin.w - r.w, 6.f, screen.w - 6 - r.w);
        r.y = std::clamp(origin.y + origin.h, 6.f, screen.h - 6 - r.h);
    }
    Widget modal{Dlg, 0, Kind::Modal, r, 30};
    modal.radius = 17;
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    modal.on_event = [close, r](auto&, auto, const auto& e) {
        if (e.type == ui::Input::Dismiss || (e.type == ui::Input::Down && !r.contains(e.position)))
            close();
    };
    put(modal);
    label(770, Dlg, {18, 12, 185, 29}, panel_type(type).title(), 16);
    const bool floating = std::ranges::find(u.layout.dock.state().floats, group, &ui::DockFloat::root) !=
                          u.layout.dock.state().floats.end();
    if (floating) {
        const bool pinned = u.layout.pinned(group);
        icon(
            787, Dlg, {r.w - 82, 10, 34, 32}, Glyph::Pin, tr(pinned ? "docking.release_focus" : "docking.keep_focus"),
            [this, group, close] {
                pin_window(group);
                close();
            },
            pinned);
    }
    icon(771, Dlg, {r.w - 43, 12, 28, 28}, Glyph::Close, tr("dialogs.back"), close);
    button(
        772, Dlg, {16, 50, 145, 30}, tr("panel_menu.duplicate_view"),
        [this, view, close] {
            duplicate_panel(view);
            close();
        },
        true);
    button(773, Dlg, {168, 50, 146, 30}, tr("panel_menu.close_this_view"), [this, view, close] {
        panels.layout.close(view);
        panels.changed = true;
        close();
    });
    button(774, Dlg, {16, 87, 145, 30}, tr("docking.collapse_to_icons"), [this, node, close] {
        fold(node, DockFold::Icons);
        close();
    });
    button(775, Dlg, {168, 87, 146, 30}, tr("panel_menu.hide_row_or_column"), [this, group, close] {
        fold(group, DockFold::Hidden);
        close();
    });
    if (type == Panel::Timing || type == Panel::Filmstrip) {
        button(776, Dlg, {16, 124, 145, 30},
               type == Panel::Timing && !floating
                   ? (settings.vertical ? tr("panel_menu.dock_at_bottom") : tr("panel_menu.dock_on_left"))
                   : (settings.vertical ? tr("panel_menu.horizontal") : tr("panel_menu.vertical")),
               [this, view, close, floating] {
                   auto& p = panels.layout.panels.at(view);
                   if (floating)
                       rotate_floating_panel(view);
                   else if (p.kind == Panel::Timing)
                       position_panel(view, p.vertical ? 4 : 1);
                   else
                       p.vertical = !p.vertical;
                   panels.changed = true;
                   close();
               });
    } else if (type == Panel::Tools || type == Panel::Layers || type == Panel::Palette || type == Panel::Recent ||
               type == Panel::Properties) {
        button(776, Dlg, {16, 124, 145, 30},
               settings.compact ? tr("panel_menu.regular_layout") : tr("panel_menu.compact_layout"),
               [this, view, close] {
                   auto& p = panels.layout.panels.at(view);
                   p.compact = !p.compact;
                   panels.changed = true;
                   close();
               });
    } else
        button(776, Dlg, {16, 124, 145, 30}, tr("panel_menu.new_instance"), [this, type, close] {
            position_panel(panels.layout.make(type), 0);
            close();
        });
    button(777, Dlg, {168, 124, 146, 30}, tr("panel_menu.workspaces"), [this] { open_workspace(); });
    label(778, Dlg, {17, 163, 68, 27}, tr("panel_menu.move_to"), 12);
    dropdown(779, Dlg, {76, 162, 238, 30}, positions(u.desktop, true), 0, [this, view, close](auto i) {
        if (i) {
            position_panel(view, i - 1);
            close();
        }
    });
    std::vector<std::string> titles;
    auto selected = std::size_t{};
    for (auto member : stack.tabs) {
        if (member == view)
            selected = titles.size();
        titles.push_back(std::string(panel_type(u.layout.panels.at(member).kind).title()) + "   #" +
                         std::to_string(member));
    }
    label(780, Dlg, {17, 201, 68, 27}, tr("panel_menu.tabs"), 12);
    dropdown(781, Dlg, {76, 200, 238, 30}, std::move(titles), selected, [this, tabs = stack.tabs, close](auto i) {
        panels.layout.dock.select(tabs.at(i));
        panels.changed = true;
        close();
    });
    button(785, Dlg, {16, 239, 145, 28}, tr("liquid.add_ball"), [this, view, type, close] {
        place_orb(type, {liquid.safe.x + liquid.safe.w * .75f, liquid.safe.y + liquid.safe.h * .78f}, view);
        close();
        set_compact(true);
    });
    button(786, Dlg, {168, 239, 146, 28}, tr("liquid.title"), [this, close] {
        close();
        liquid.settings = true;
    });
    label(783, Dlg, {17, 267, 302, 24}, keys.hint("panel_menu.use_the_float_or_duplicate_modifier_as_you"), 12);
    label(784, Dlg, {17, 291, 302, 24}, tr("panel_menu.views_share_edits_but_remember_separate_layouts"), 12);
}
void App::workspace_dialog(Box screen) {
    auto& u = panels;
    auto r = centered(screen, 574, 478);
    const auto leave = [this] {
        panels.manager = false;
        rebuild = true;
    };
    Widget win{Dlg, 0, Kind::Modal, r, 30};
    win.radius = 18;
    win.translucent = preferences_.placement != GlassPlacement::Off;
    settings_modal(std::move(win), 791, leave, {r.w - 48, 11, 31, 31});
    label(790, Dlg, {21, 11, r.w - 70, 34}, tr("panel_menu.workspace_layouts"), 19);
    constexpr Id body = 792;
    put({body, Dlg, Kind::Group, {4, 52, r.w - 8, r.h - 64}});
    const auto w = r.w - 56;
    label(793, body, {16, 0, w, 23}, tr("panel_menu.add_a_panel_copies_share_the_same_content"), 13);
    std::vector<std::string> types;
    for (auto& t : panel_types()) {
        auto count = std::ranges::count_if(u.layout.panels, [&](auto& pair) {
            return !u.layout.orbs.contains(pair.first) && pair.second.kind == t.kind;
        });
        types.emplace_back(std::string(t.title()) + (count ? "   ·   " + std::to_string(count) : ""));
    }
    dropdown(794, body, {16, 28, w * .42f, 32}, std::move(types), unsigned(u.add_kind),
             [this](auto i) { panels.add_kind = panel_types()[i].kind; });
    if (!u.desktop.can_detach() && u.placement == separate_window)
        u.placement = 0;
    dropdown(795, body, {24 + w * .42f, 28, w * .34f, 32}, positions(u.desktop, false), u.placement,
             [this](auto i) { panels.placement = i; });
    button(
        796, body, {32 + w * .76f, 28, w * .24f - 16, 32}, tr("panel_menu.add"),
        [this, leave] {
            position_panel(panels.layout.make(panels.add_kind), panels.placement);
            leave();
        },
        true);
    std::vector<Id> views;
    std::vector<std::string> titles;
    for (auto& [id, v] : u.layout.panels) {
        if (u.layout.orbs.contains(id))
            continue;
        views.push_back(id);
        auto visible = panels.shown(id);
        titles.push_back(std::string(panel_type(v.kind).title()) + "   #" + std::to_string(id) +
                         (visible ? "" : tr("panel_menu.collapsed_or_inactive")));
    }
    dropdown(797, body, {16, 69, w * .76f + 8, 31}, titles, 0, [this](auto) {});
    button(
        798, body, {32 + w * .76f, 69, w * .24f - 16, 31}, tr("panel_menu.reveal"),
        [this, views, leave] {
            auto view = views.at(std::size_t(scene().get(797).value));
            panels.layout.dock.select(view);
            for (auto i = panels.layout.dock.stack(view); i; i = panels.layout.dock.parent(i)) {
                panels.expanded.insert(i);
                if (std::ranges::find(panels.layout.dock.state().floats, i, &ui::DockFloat::root) !=
                    panels.layout.dock.state().floats.end())
                    panels.layout.dock.raise(i);
            }
            hide_panels = false;
            panels.changed = true;
            leave();
        },
        false, !views.empty());
    label(799, body, {16, 114, w, 23}, tr("panel_menu.save_and_switch_last_session_is_saved_separately"), 13);
    std::vector<std::string> names;
    for (auto& [name, _] : u.saved.named)
        names.push_back(name);
    auto at = std::ranges::find(names, u.choice);
    const auto choice = at == names.end() ? 0 : std::size_t(at - names.begin());
    bool exists = u.saved.named.contains(u.choice);
    const float half = (w - 7) / 2;
    dropdown(800, body, {16, 143, half, 33},
             names.empty() ? std::vector<std::string>{tr("panel_menu.no_saved_layouts")} : names, choice,
             [this, names](auto i) {
                 if (!names.empty()) {
                     panels.choice = names.at(i);
                     panels.confirm_delete = false;
                     rebuild = true;
                 }
             });
    button(
        801, body, {23 + half, 143, half * .5f - 3, 33}, tr("panel_menu.load"),
        [this] {
            panels.saved.selected = panels.choice;
            choose_layout(panels.saved.named.at(panels.choice));
            message(tr("panel_menu.layout_loaded") + panels.choice);
        },
        false, exists);
    button(
        802, body, {27 + 1.5f * half, 143, half * .5f - 4, 33}, tr("panel_menu.update"),
        [this, leave] {
            capture_scrolls();
            auto next = panels.saved;
            next.named.at(panels.choice) = panels.layout;
            next.session = panels.layout;
            next.selected = panels.choice;
            next.save(opts.settings);
            panels.saved = std::move(next);
            message(tr("panel_menu.layout_updated") + panels.choice);
            leave();
        },
        false, exists);
    Widget name{803, body, Kind::TextField, {16, 185, half, 33}, 0, u.name};
    name.tip = tr("panel_menu.enter_a_new_name");
    name.on_event = [this](auto& s, auto id, const auto& e) {
        if (e.type == ui::Input::Change)
            panels.name = s.get(id).text;
    };
    put(name);
    auto commit = [this, leave](bool rename) {
        capture_scrolls();
        auto desired = trim(scene().get(803).text);
        auto next = panels.saved;
        if (next.named.contains(desired)) {
            scene().set_text(809, tr("panel_menu.this_name_exists_use_update_to_replace_the"));
            return;
        }
        if (rename) {
            next.named.emplace(desired, next.named.at(panels.choice));
            next.named.erase(panels.choice);
            if (next.selected == panels.choice)
                next.selected = desired;
        } else {
            next.named.emplace(desired, panels.layout);
            next.selected = desired;
        }
        next.session = panels.layout;
        next.save(opts.settings);
        panels.saved = std::move(next);
        message(std::string(rename ? tr("panel_menu.renamed") : tr("panel_menu.layout_saved")) + desired);
        leave();
    };
    button(
        804, body, {23 + half, 185, half * .5f - 3, 33}, tr("panel_menu.save_as"), [commit] { commit(false); }, true);
    button(
        805, body, {27 + 1.5f * half, 185, half * .5f - 4, 33}, tr("panel_menu.rename"), [commit] { commit(true); },
        false, exists);
    label(809, body, {16, 221, w, 24}, tr("panel_menu.enter_a_name_above_loading_or_resetting_a"), 12);
    button(806, body, {16, 253, half, 31}, tr("panel_menu.reset_layout"), [this] {
        panels.saved.selected.clear();
        choose_layout(StudioLayout::standard(preferences_.vertical));
        message(tr("panel_menu.default_layout_restored"));
    });
    button(
        807, body, {23 + half, 253, half, 31},
        u.confirm_delete ? tr("panel_menu.confirm_deletion") : tr("panel_menu.delete_layout"),
        [this] {
            if (!panels.confirm_delete) {
                panels.confirm_delete = rebuild = true;
                return;
            }
            auto next = panels.saved;
            next.named.erase(panels.choice);
            if (next.selected == panels.choice)
                next.selected.clear();
            next.session = panels.layout;
            next.save(opts.settings);
            panels.saved = std::move(next);
            open_workspace();
        },
        false, exists);
    button(
        808, body, {16, 293, half, 31}, tr("panel_menu.drawing_tabs"),
        [this] {
            panels.layout.tabs = !panels.layout.tabs;
            panels.changed = rebuild = true;
        },
        u.layout.tabs);
    button(
        810, body, {23 + half, 293, half, 31}, tr("panel_menu.rulers"),
        [this] {
            panels.layout.rulers = !panels.layout.rulers;
            panels.changed = rebuild = true;
        },
        u.layout.rulers);
    auto tools = [&](int i, std::string name, auto fn) {
        button(811 + i, body, {16 + i * (w + 6) / 4, 336, (w - 18) / 4, 32}, std::move(name), [leave, fn] {
            leave();
            fn();
        });
    };
    tools(0, tr("key_manager.open_file"), [this] { pick_file(false); });
    tools(1, tr("key_manager.open_project"), [this] { pick_file(true); });
    tools(2, tr("panel_menu.extensions"), [this] { modal_plugins = true; });
    tools(3, tr("key_manager.settings"), [this] { modal_settings = true; });
    label(815, body, {16, 375, w, 25}, tr("panel_menu.drag_titles_to_move_or_merge_panels_drag"), 12);
    scene().set_vertical_scroll(body, 405, 0);
}
}  // namespace retas::studio
