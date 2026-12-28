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
StudioLayout App::workspace_snapshot() {
    if (!panels.replaced)
        capture_scrolls();
    auto next = panels.layout;
    const auto* preview = temporary_environment ? &*temporary_environment
                          : environment_edit    ? &*environment_edit
                                                : nullptr;
    if (preview && vertical != preview->vertical) {
        if (preview->layout)
            next = *preview->layout;
        else
            next.move_timeline(preview->vertical);
    }
    auto& views = next.panels;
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
    next.metric = preview ? preview->before.physical_width : preferences_.physical_width;
    return next;
}
void App::remember_layout() {
    if (popup_view)
        close_popup_panel();
    if (opts.startup_check || settings_error || panels.saved.damaged || !opts.capture.empty())
        return;
    if (!opts.settings.empty())
        home.remember_drawing(*this);
    if (!panels.saved.automatic && panels.saved.session)
        return;
    try {
        panels.saved.capture(workspace_snapshot());
        if (!opts.settings.empty())
            panels.saved.save(opts.settings);
    } catch (const std::exception& e) {
        std::cerr << "Unable to save the current workspace: " << e.what() << '\n';
        message(tr("panel_menu.workspace_save_failed") + std::string(tr(e.what())));
    }
}
void App::open_workspace() {
    panels.menu_view = 0;
    panels.manager = true;
    panels.workspace_action = WorkspaceAction::Panels;
    panels.name.clear();
    panels.pending_workspace.reset();
    rebuild = true;
}
ui::MenuItem App::workspace_menu() const {
    const auto& saved = panels.saved;
    ui::MenuItem workspace{tr("workspace.menu")};
    auto& list = workspace.children;
    list.push_back({tr("workspace.base"), "WORKSPACE/use/", {}, true, saved.selected.empty()});
    for (const auto& [name, _] : saved.named)
        list.push_back({name, "WORKSPACE/use/" + name, {}, true, name == saved.selected});
    list.emplace_back();
    const bool writable = !settings_error && !saved.damaged;
    list.push_back({tr("workspace.automatic"), "WORKSPACE/auto", {}, writable, saved.automatic});
    list.push_back({tr("workspace.update"), "WORKSPACE/update", {}, writable && !saved.automatic});
    list.push_back({tr("workspace.reload"), "WORKSPACE/reload", {}, bool(saved.session)});
    list.push_back({tr("workspace.read"), "WORKSPACE/options", {}, writable});
    list.emplace_back();
    list.push_back({tr("workspace.create"), "WORKSPACE/create", {}, writable});
    list.push_back({tr("workspace.rename"), "WORKSPACE/rename", {}, writable && !saved.selected.empty()});
    list.push_back({tr("workspace.remove"), "WORKSPACE/remove", {}, writable && !saved.selected.empty()});
    list.emplace_back();
    list.push_back({tr("workspace.reset"), "WORKSPACE/reset", {}, writable});
    return workspace;
}
void App::workspace_action(std::string_view command) {
    if (command == "options" || command.starts_with("use/") || command == "reload") {
        const bool reload = command == "reload";
        std::string name = command.starts_with("use/") ? std::string(command.substr(4)) : panels.saved.selected;
        if (command != "options" &&
            ((!reload && name == panels.saved.selected) || (!name.empty() && !panels.saved.named.contains(name))))
            return;
        if (command == "options" || panels.saved.read_options.confirm) {
            open_workspace();
            panels.workspace_action = WorkspaceAction::Options;
            panels.reading = panels.saved.read_options;
            if (command != "options")
                panels.pending_workspace = std::move(name);
            return;
        }
        save_workspace(reload ? WorkspaceAction::Reload : WorkspaceAction::Switch, std::move(name));
        return;
    }
    if (settings_error || panels.saved.damaged)
        return;
    if (command == "auto" || command == "update") {
        save_workspace(command == "auto" ? WorkspaceAction::Auto : WorkspaceAction::Update, {});
        return;
    }
    if ((command == "rename" || command == "remove") && panels.saved.selected.empty())
        return;
    if (command != "create" && command != "rename" && command != "remove" && command != "reset")
        return;
    open_workspace();
    panels.workspace_action = command == "create"   ? WorkspaceAction::Create
                              : command == "rename" ? WorkspaceAction::Rename
                              : command == "remove" ? WorkspaceAction::Remove
                                                    : WorkspaceAction::Reset;
    if (command == "rename")
        panels.name = panels.saved.selected;
}
void App::save_workspace(WorkspaceAction action, std::string name) {
    // Flush the outgoing layout before changing the active key, even if
    // the last drag finished during the idle writer's debounce interval.
    const bool editing = action == WorkspaceAction::Create || action == WorkspaceAction::Rename;
    try {
        if (editing) {
            name = trim(std::move(name));
            if ((panels.saved.named.contains(name) &&
                 (action != WorkspaceAction::Rename || name != panels.saved.selected)) ||
                name == tr("workspace.base"))
                throw std::invalid_argument(tr("workspace.duplicate"));
        }
        const auto live = workspace_snapshot();
        auto next = panels.saved;
        const bool switch_now = action == WorkspaceAction::Switch || action == WorkspaceAction::Reload ||
                                action == WorkspaceAction::Remove || action == WorkspaceAction::Reset;
        if (action != WorkspaceAction::Reload)
            next.capture(live, action == WorkspaceAction::Update);
        if (action == WorkspaceAction::Options)
            next.read_options = panels.reading;
        if (action == WorkspaceAction::Auto) {
            next.automatic = !next.automatic;
            if (next.automatic)
                next.capture(live, true);
        } else if (action == WorkspaceAction::Create) {
            next.selected = std::move(name);
            next.named.emplace(next.selected, live);
            next.capture(live, true);
        } else if (action == WorkspaceAction::Rename) {
            if (next.selected != name) {
                auto item = next.named.extract(next.selected);
                if (item.empty())
                    return;
                item.key() = name;
                next.named.insert(std::move(item));
                next.selected = std::move(name);
            }
        } else if (action == WorkspaceAction::Reset) {
            auto base = StudioLayout::standard(preferences_.vertical);
            base.liquid = panels.layout.liquid;
            base.metric = live.metric;
            if (base.liquid)
                base.seed_orbs();
            next.capture(std::move(base), true);
        } else if (switch_now) {
            if (action == WorkspaceAction::Remove) {
                if (next.selected.empty())
                    return;
                next.named.erase(next.selected);
                name.clear();
            }
            if (panels.pending_workspace)
                next.read_options = panels.reading;
            if (action == WorkspaceAction::Reload)
                name = next.selected;
            if (!name.empty() && !next.named.contains(name))
                return;
            next.selected = std::move(name);
            if (!next.selected.empty())
                next.session = next.named.at(next.selected);
            else if (next.base)
                next.session = next.base;
            else {
                next.session = StudioLayout::standard(preferences_.vertical);
#ifdef RETAS_MOBILE
                next.session->liquid = true;
                next.session->seed_orbs();
#endif
            }
        }
        std::optional<StudioLayout> incoming;
        if (switch_now) {
            incoming = *next.session;
            next.inherited_bars.reset();
            next.inherited_unit.reset();
            if (action != WorkspaceAction::Reset && !next.read_options.bars) {
                next.inherited_bars = live.bars;
                incoming->bars = live.bars;
            }
            if (!next.read_options.units || !incoming->metric) {
                next.inherited_unit = live.metric;
                incoming->metric = live.metric;
            }
        }
        if (!opts.settings.empty() && !opts.startup_check && opts.capture.empty() && !settings_error && !next.damaged)
            next.save(opts.settings);
        edits.select_workspace(next.selected, action == WorkspaceAction::Rename, action == WorkspaceAction::Remove);
        panels.saved = std::move(next);
        if (incoming) {
            // View IDs belong to a layout. A delayed command, color menu
            // or resize contact must never address another layout's view.
            command_ui = {};
            const bool borderless = liquid.borderless;
            liquid = {};
            // The native window still has the previous layout's header state.
            liquid.borderless = borderless;
            if (incoming->metric) {
                options.physical_width = preferences_.physical_width = *incoming->metric;
                size_steps = {};
            }
            choose_layout(std::move(*incoming));
        }
        panels.pending_workspace.reset();
        panels.manager = false;
        liquid.layout_due.reset();
        panels.changed = false;
        rebuild = true;
        auto current = panels.saved.selected.empty() ? tr("workspace.base") : panels.saved.selected;
        message(tr("workspace.menu") + " · " + current);
    } catch (const std::exception& e) {
        if (panels.manager && scene().contains(809))
            scene().set_text(809, tr(e.what()));
        else
            message(tr("panel_menu.workspace_save_failed") + std::string(tr(e.what())));
    }
}
void App::workspace_options(Box screen) {
    auto r = centered(screen, 444, 257);
    auto w = r.w;
    auto cancel = [this] {
        panels.manager = false;
        panels.pending_workspace.reset();
        rebuild = true;
    };
    Widget modal{Dlg, 0, Kind::Modal, r, 30};
    modal.radius = 18;
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    settings_modal(std::move(modal), 791, cancel, {w - 44, 10, 30, 30});
    label(790, Dlg, {16, 10, w - 66, 32}, tr("workspace.read"), 16);
    label(809, Dlg, {16, 43, w - 32, 26}, tr("workspace.fixed"), 12);
    auto toggle = [this, w](Id id, float y, const char* key, bool WorkspaceRead::* field) {
        glass_toggle(id, Dlg, {16, y, w - 32, 32}, tr(key), panels.reading.*field, [this, field] {
            panels.reading.*field = !(panels.reading.*field);
            rebuild = true;
        });
    };
    toggle(41110, 74, "workspace.commands", &WorkspaceRead::bars);
    toggle(41111, 113, "workspace.units", &WorkspaceRead::units);
    toggle(41112, 152, "workspace.ask", &WorkspaceRead::confirm);
    button(807, Dlg, {w - 224, r.h - 49, 98, 32}, tr("dialogs.cancel"), cancel);
    button(
        804, Dlg, {w - 116, r.h - 49, 100, 32}, tr("workspace.accept"),
        [this] {
            if (panels.pending_workspace)
                save_workspace(*panels.pending_workspace == panels.saved.selected ? WorkspaceAction::Reload
                                                                                  : WorkspaceAction::Switch,
                               *panels.pending_workspace);
            else
                save_workspace(WorkspaceAction::Options, {});
        },
        true);
}
void App::workspace_prompt(Box screen) {
    if (panels.workspace_action == WorkspaceAction::Options) {
        workspace_options(screen);
        return;
    }
    const auto action = panels.workspace_action;
    const bool naming = action == WorkspaceAction::Create || action == WorkspaceAction::Rename;
    const auto title = tr(action == WorkspaceAction::Rename   ? "workspace.rename"
                          : action == WorkspaceAction::Create ? "workspace.create"
                          : action == WorkspaceAction::Reset  ? "workspace.reset"
                                                              : "workspace.remove");
    auto r = centered(screen, 424, 198);
    const auto w = r.w;
    const auto close = [this] {
        panels.manager = false;
        rebuild = true;
    };
    Widget modal{Dlg, 0, Kind::Modal, r, 30};
    modal.radius = 18;
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    settings_modal(std::move(modal), 791, close, {w - 45, 10, 30, 30});
    label(790, Dlg, {16, 10, w - 68, 30}, title, 16);
    auto accept = [this, action] { save_workspace(action, panels.name); };
    if (naming) {
        Widget name{803, Dlg, Kind::TextField, {16, 53, w - 32, 36}, 0, panels.name};
        name.tip = name.accessible_name = tr("panel_menu.enter_a_new_name");
        name.on_event = [this, accept](auto& scene, auto id, const auto& e) {
            if (e.type == ui::Input::Change)
                panels.name = scene.get(id).text;
            if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return)
                accept();
        };
        put(std::move(name));
    } else {
        auto current = panels.saved.selected.empty() ? tr("workspace.base") : panels.saved.selected;
        label(803, Dlg, {16, 53, w - 32, 36}, current, 15);
    }
    label(809, Dlg, {16, 95, w - 32, 34},
          tr(naming                             ? (panels.saved.automatic ? "workspace.auto" : "workspace.manual")
             : action == WorkspaceAction::Reset ? "workspace.resetHint"
                                                : "workspace.removeHint"),
          12);
    button(804, Dlg, {w - 124, r.h - 47, 108, 32},
           tr(action == WorkspaceAction::Create   ? "workspace.createButton"
              : action == WorkspaceAction::Rename ? "panel_menu.rename"
              : action == WorkspaceAction::Reset  ? "panel_menu.reset_layout"
                                                  : "panel_menu.confirm_deletion"),
           accept, naming);
    button(807, Dlg, {w - 236, r.h - 47, 104, 32}, tr("dialogs.cancel"), close, !naming);
    if (naming)
        scene().focus(803);
}
void App::position_panel(Id view, std::size_t position) {
    auto& desk = panels.layout;
    auto& p = desk.panels.at(view);
    const auto b = scene().viewport();
    if (position == 0 || position == separate_window) {
        auto s = desk.minimum(view);
        float w = std::max(s.x, 288.f), h = std::max(s.y, 326.f);
        if (p.kind == Panel::Commands) {
            w = p.vertical ? 46 : 578;
            h = p.vertical ? 578 : 46;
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
        if (p.kind == Panel::Timing || p.kind == Panel::Filmstrip || p.kind == Panel::Commands)
            p.vertical = side;
        auto min = desk.minimum(view);
        const auto size = side ? std::max(min.x, 197.f) : std::max(min.y, 126.f);
        if (p.kind == Panel::Commands) {
            const float span = side ? canvas_input.w : canvas_input.h;
            desk.dock.dock(view, ui::DockLayout::document, edge, std::clamp(46.f / std::max(1.f, span), .01f, .5f));
        } else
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
    if (type == Panel::Commands) {
        button(776, Dlg, {16, 124, 145, 30}, tr(settings.vertical ? "panel_menu.horizontal" : "panel_menu.vertical"),
               [this, view, close] {
                   turn_command_bar(view);
                   close();
               });
    } else if (type == Panel::Timing || type == Panel::Filmstrip) {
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
    if (panels.workspace_action != WorkspaceAction::Panels) {
        workspace_prompt(screen);
        return;
    }
    auto& u = panels;
    auto r = centered(screen, 574, 302);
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
    const float half = (w - 7) / 2;
    button(
        808, body, {16, 115, half, 31}, tr("panel_menu.drawing_tabs"),
        [this] {
            panels.layout.tabs = !panels.layout.tabs;
            panels.changed = rebuild = true;
        },
        u.layout.tabs);
    button(
        810, body, {23 + half, 115, half, 31}, tr("panel_menu.rulers"),
        [this] {
            panels.layout.rulers = !panels.layout.rulers;
            panels.changed = rebuild = true;
        },
        u.layout.rulers);
    auto tools = [&](int i, std::string name, auto fn) {
        button(811 + i, body, {16 + i * (w + 6) / 4, 158, (w - 18) / 4, 32}, std::move(name), [leave, fn] {
            leave();
            fn();
        });
    };
    tools(0, tr("key_manager.open_file"), [this] { pick_file(false); });
    tools(1, tr("key_manager.open_project"), [this] { pick_file(true); });
    tools(2, tr("panel_menu.extensions"), [this] { modal_plugins = true; });
    tools(3, tr("key_manager.settings"), [this] { modal_settings = true; });
    label(815, body, {16, 197, w, 25}, tr("panel_menu.drag_titles_to_move_or_merge_panels_drag"), 12);
    scene().set_vertical_scroll(body, 227, 0);
}
}  // namespace retas::studio
