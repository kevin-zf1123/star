#include "app.hpp"
#include "tool_palette.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace retas::studio {
namespace {
using ui::Color;
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
using P = ui::Point;
constexpr float tau = 2 * std::numbers::pi_v<float>;
P polar(P c, float r, float angle) {
    return {c.x + std::cos(angle) * r, c.y + std::sin(angle) * r};
}
Box spot(P p, float r) {
    return {p.x - r, p.y - r, 2 * r, 2 * r};
}
float slot_angle(std::size_t n, std::size_t size) {
    return -tau * .25f + tau * n / size;
}
constexpr std::size_t colors_per_page = 12;
void position_picker(Ring& r, Box safe) {
    float dx = safe.x + safe.w - r.center.x, dy = safe.y + safe.h - r.center.y;
    bool left = dx < safe.w * .5f, up = dy < safe.h * .5f;
    dx = std::max(dx, r.center.x - safe.x);
    dy = std::max(dy, r.center.y - safe.y);
    bool vertical = dy > 342 || dy >= dx;
    const float sx = left ? -1.f : 1.f, sy = up ? -1.f : 1.f;
    r.axis = vertical ? P{0, sy} : P{sx, 0};
    r.inward = vertical ? P{sx, 0} : P{0, sy};
    const auto extent = vertical ? dy : dx;
    const auto available = std::clamp(int((extent - 29) / 53), 1, 5);
    r.visible = std::min(std::size_t(available), r.items.size());
    r.pitch = std::min(63.f, (extent - 29) / std::max<std::size_t>(1, r.visible));
    auto selected = std::ranges::find(r.items, true, &RingItem::selected);
    r.focus = selected == r.items.end() ? 0 : float(selected - r.items.begin());
    r.center_focus();
}
}  // namespace
void App::show_ring(Id view, P origin, RingKind kind) {
    const bool open_selected = kind == RingKind::Subtool;
    if (open_selected)
        kind = RingKind::Tool;
    auto& l = liquid;
    l.tap.reset();
    auto& desk = panels.layout;
    Ring ring;
    ring.kind = kind;
    ring.view = view;
    ring.origin = origin;
    ring.started = Clock::now();
    ring.nub_radius = 28;
    ring.center = origin;
    if (desk.orbs.contains(view) && l.handles.contains(view) && scene().contains(l.handles.at(view))) {
        auto b = scene().bounds(l.handles.at(view));
        ring.center = {b.x + b.w * .5f, b.y + b.h * .5f};
        ring.nub_radius = b.w * .5f;
    }
    auto& list = ring.items;
    auto add = [&](Glyph icon, std::string name, std::function<void()> fn, bool selected = false) -> RingItem& {
        return list.emplace_back(RingItem{icon, std::move(name), std::move(fn), selected});
    };
    auto type = desk.panels.contains(view) ? desk.panels.at(view).kind : Panel::Tools;
    const auto c = ring.center;
    auto top = [this] {
        if (!panels.layout.liquid)
            set_compact(true);
        liquid.menu = true;
        liquid.fold_edges = false;
        rebuild = true;
    };
    auto more = [this, view, c] { show_ring(view, c, RingKind::Orb); };
    if (kind == RingKind::Panel) {
        add(Glyph::Add, tr("liquid.plus_ball"), [this, type, view, origin] {
            place_orb(type, origin, view);
            set_compact(true);
        });
        add(Glyph::Focus, tr("liquid.to_ball"), [this, type, view, origin] {
            place_orb(type, origin, view);
            panels.layout.close(view);
            set_compact(true);
        });
        add(Glyph::Duplicate, tr("panel_menu.duplicate_view"), [this, view] { duplicate_panel(view); });
        add(Glyph::Keyboard, tr("liquid.top"), top);
        add(Glyph::More, tr("layout.manage_layout_restore_panels"), [this, view] {
            panels.menu_view = view;
            rebuild = true;
        });
        add(Glyph::Settings, tr("liquid.title"), [this] { liquid.settings = rebuild = true; });
    } else if (kind == RingKind::Tool) {
        for (auto* family : palette_groups()) {
            auto members = orb_choices(*family);
            if (members.empty())
                continue;
            auto selected = orb_member(*family);
            RingItem group{family->icon, family->label(),
                           [this, view, selected] { choose_orb_member(view, selected); },
                           orb_family(view).tag == family->tag};
            group.tool = family->tools.front();
            const auto style = mark_for(keys, class_key(family->tag));
            if (style.icon)
                group.glyph = symbol(*style.icon);
            group.background = style.background;
            for (auto& item : members) {
                RingItem member{symbol(item.tool), item.title, [this, view, item] { choose_orb_member(view, item); },
                                item.key() == selected.key()};
                auto mark = mark_for(keys, item.key());
                if (mark.icon)
                    member.glyph = symbol(*mark.icon);
                member.background = mark.background;
                member.slot = item.slot;
                member.tool = item.tool;
                group.choices.push_back(std::move(member));
            }
            list.push_back(std::move(group));
        }
        add(Glyph::More, tr("liquid.others"), more);
    } else if (kind == RingKind::Presets) {
        for (const auto& slot : keys.subtools) {
            if ((slot.tool != Tool::Ink && slot.tool != Tool::Pen) || !slot.selectable())
                continue;
            auto& item = add(
                symbol(slot.tool), display_title(slot.title),
                [this, t = slot.tool, id = slot.id] { choose_tool(t, id); },
                slot.tool == options.tool && keys.current(slot.tool) == slot.id);
            item.slot = slot.id;
            item.tool = slot.tool;
        }
        add(Glyph::More, tr("liquid.tools"), [this, view, c] { show_ring(view, c, RingKind::Tool); });
    } else if (kind == RingKind::Timing) {
        const auto [row, frame] = timeline_point;
        add(Glyph::RangeStart, tr("key_manager.set_playback_start"),
            [this, row, frame] { timeline_action("in", row, frame); });
        add(Glyph::RangeEnd, tr("key_manager.set_playback_end"),
            [this, row, frame] { timeline_action("out", row, frame); });
        if (timing_edit) {
            add(Glyph::AddCel, tr("timeline.new_here"), [this, row, frame] { timeline_action("new", row, frame); });
            add(Glyph::Pencil, tr("draft.quick"), [this, frame] { quick_draft(frame); });
            add(Glyph::Close, tr("timing.blank"), [this, row, frame] { timeline_action("blank", row, frame); });
        }
        if (timing_edit && can_cancel_exposure(bank, row, frame))
            add(Glyph::Remove, tr("timing.cancel"),
                [this, row, frame] { timeline_action("cancelExposure", row, frame); });
        add(Glyph::LayerLock, tr("timing.trackOptions"), [this, row, frame] { timeline_action("tracks", row, frame); });
        add(Glyph::Check, tr("work.toggle_tip"), [this, row, frame] { timeline_action("done", row, frame); });
        add(Glyph::Movie, tr("media.title"), [this] { open_media(); });
    } else if (kind == RingKind::PinGroup) {
        for (auto* family : palette_groups())
            add(family->icon, family->label(), [this, family, c] { pin_orb(*family, c); });
    } else if (kind == RingKind::Add) {
        add(Glyph::CelPager, tr("pager.track"), [this, c] { add_quick_orb(OrbRole::TrackPager, c); });
        add(Glyph::Pencil, tr("draft.quick"), [this, c] { add_quick_orb(OrbRole::Draft, c); });
        add(Glyph::LightPager, tr("pager.light"), [this, c] { add_quick_orb(OrbRole::LightPager, c); });
        add(Glyph::Dropper, tr("pager.pick"), [this, c] { add_quick_orb(OrbRole::ColorPick, c); });
        add(Glyph::Play, tr("pager.play"), [this, c] { add_quick_orb(OrbRole::Playback, c); });
        add(Glyph::Keyboard, tr("orb.modifiers"), [this, c] { add_quick_orb(OrbRole::Modifiers, c); });
        add(Glyph::Pin, tr("orb.pin_group"), [this, c] { show_ring(0, c, RingKind::PinGroup); });
        for (auto t :
             {Panel::Tools,    Panel::Subtools, Panel::Properties,  Panel::ToolDetail, Panel::Wheel,   Panel::Channels,
              Panel::Palette,  Panel::Recent,   Panel::Drawing,     Panel::Navigator,  Panel::Subview, Panel::Layers,
              Panel::Exposure, Panel::Timing,   Panel::Filmstrip,   Panel::LightTable, Panel::Tasks,   Panel::Chart,
              Panel::Batch,    Panel::Versions, Panel::Assignments, Panel::Commands}) {
            auto where = c;
            add(t == Panel::Drawing ? Glyph::Info : symbol(t),
                t == Panel::Drawing ? tr("liquid.info") : panel_type(t).title(),
                [this, t, where] { place_orb(t, where); });
        }
    } else if (kind == RingKind::Clipboard) {
        add(Glyph::CommandCopy, tr("key_manager.copy"), [this] { dispatch_shortcut("EDIT_COPY"); });
        add(Glyph::Scissors, tr("drawing_tools.cut"), [this] { dispatch_shortcut("EDIT_CUT"); });
        add(Glyph::PasteImage, tr("drawing_tools.paste"), [this] { dispatch_shortcut("EDIT_PASTE"); });
        add(Glyph::PasteImage, tr("drawing_tools.paste_to_current_plane"),
            [this] { dispatch_shortcut("EDIT_SELECTPASTE"); });
        add(Glyph::Rectangle, tr("drawing_tools.select_all"), [this] { dispatch_shortcut("EDIT_SELECTALL"); });
    } else if (kind == RingKind::Color) {
        ring.radius = std::min({150.f, (l.safe.w - 12) / 2, (l.safe.h - 76) / 2});
        auto s = l.safe.inset(ring.radius + 4);
        ring.center = {std::clamp(origin.x, s.x, s.x + s.w), std::clamp(origin.y, s.y, s.y + s.h - 59)};
        const auto& saved = preferences_.liquid.favorites;
        const auto pages = (saved.size() + colors_per_page - 1) / colors_per_page;
        ring.color_page = l.color_page = std::min(l.color_page, pages);
        for (std::size_t i = 0; i < colors_per_page; ++i) {
            unsigned rgb;
            if (!l.color_page)
                rgb = color_rgb(ColorModel::HSV, {30. * i, 90., 95.});
            else {
                std::size_t index = (l.color_page - 1) * colors_per_page + i;
                if (index >= saved.size())
                    break;
                rgb = saved[index];
            }
            add(Glyph::Palette, {}, [this, rgb] { set_color(rgb); }, ink_colors[ink_index] == rgb).color = rgb;
        }
    } else {
        add(symbol(options.tool), tr("liquid.groups"), [this, view, c] { show_ring(view, c, RingKind::Tool); }, true);
        add(Glyph::Keyboard, tr("liquid.top"), top);
        add(Glyph::Add, tr("liquid.add_ball"), [this, c] { show_ring(0, c, RingKind::Add); });
        add(Glyph::Palette, tr("liquid.colors"), [this, view, c] { show_ring(view, c, RingKind::Color); });
        add(Glyph::Settings, tr("liquid.title"), [this] { liquid.settings = rebuild = true; });
        add(Glyph::Light, tr("key_manager.light_table"), [this] {
            modal_references = true;
            reference_start = 0;
            rebuild = true;
        });
        if (type == Panel::Tools)
            add(Glyph::Settings, tr("toolIO.title"), [this] { open_tool_manager(); });
        add(Glyph::Brush, tr("key_manager.sub_tool"), [this, view, c] { show_ring(view, c, RingKind::Subtool); });
        if (type == Panel::LightTable && desk.orbs.contains(view)) {
            add(Glyph::LightPager, tr("pager.light"), [this, c, view] { add_quick_orb(OrbRole::LightPager, c, view); });
            add(Glyph::AddLight, tr("pager.add_pair"), [this] { register_neighbors(); });
        }
        if (type == Panel::Timing && desk.orbs.contains(view))
            add(Glyph::CelPager, tr("pager.track"), [this, view, c] { add_quick_orb(OrbRole::TrackPager, c, view); });
        if (type == Panel::Tools && desk.orbs.contains(view)) {
            bool pinned = !desk.orbs.at(view).tool_group.empty();
            add(Glyph::Pin, tr(pinned ? "orb.unpin" : "orb.pin"), [this, view, pinned] {
                if (auto entry = panels.layout.orbs.find(view); entry != panels.layout.orbs.end()) {
                    entry->second.tool_group = pinned ? std::string{} : tool_family(options.tool).tag;
                    panels.changed = rebuild = true;
                }
            });
        }
        if (desk.orbs.contains(view)) {
            add(symbol(type), tr("liquid.pin"), [this, type] {
                if (type == Panel::Commands)
                    toggle_top_menu();
                else
                    show_popup_panel(type);
            });
            add(Glyph::Close, tr("liquid.close_ball"), [this, view] {
                panels.layout.close(view);
                if (!panels.layout.has_compact_orbs())
                    liquid.menu = true;
                panels.changed = rebuild = true;
            });
        }
    }
    if (list.empty())
        return;
    position_picker(ring, l.safe);
    if (preferences_.liquid.reduce_motion)
        ring.expansion = ring.progress = 1;
    l.ring = std::move(ring);
    if (open_selected)
        expand_group(std::size_t(std::round(l.ring->focus)));
    if (scene().captured()) {
        ring_overlay();
        scene().invalidate();
    } else
        rebuild = true;
}
void App::ring_overlay() {
    Widget overlay{LiquidRing, 0, Kind::Canvas, scene().viewport(), 100000};
    if (auto& r = liquid.ring; r) {
        overlay.accessible_name = tr(r->kind == RingKind::Add       ? "liquid.add_ball"
                                     : r->kind == RingKind::Color   ? "liquid.colors"
                                     : r->kind == RingKind::Timing  ? "liquid.timing"
                                     : r->kind == RingKind::Presets ? "brush.library"
                                     : r->kind == RingKind::Tool    ? "liquid.tools_tab"
                                                                    : "liquid.menu");
    }
    overlay.paint = [this](auto& p, auto r) { ring_paint(p, r); };
    overlay.on_event = [this](auto&, auto, const auto& e) { ring_input(e); };
    put(std::move(overlay));
    if (liquid.ring && liquid.ring->kind == RingKind::Add)
        paper_loop.controls.push_back(LiquidRing);
}
namespace {
Box favorite_button(const Ring& r, bool next) {
    const auto w = r.radius * .98f;
    return {r.center.x + (next ? 3 : -w - 3), r.center.y + r.radius + 8, w, 43};
}
}  // namespace
void App::toggle_favorite() {
    auto& saved = preferences_.liquid.favorites;
    unsigned color = ink_colors[ink_index];
    if (!std::erase(saved, color)) {
        saved.push_back(color);
        liquid.color_page = (saved.size() - 1) / colors_per_page + 1;
    } else
        liquid.color_page = std::min(liquid.color_page, (saved.size() + colors_per_page - 1) / colors_per_page);
    if (!opts.settings.empty() && !settings_error && opts.capture.empty())
        preferences_.save_colors(opts.settings);
    if (liquid.ring && liquid.ring->kind == RingKind::Color)
        show_ring(liquid.ring->view, liquid.ring->origin, RingKind::Color);
    rebuild = true;
}
void App::ring_input(const ui::Event& e, bool captured) {
    if (!liquid.ring)
        return;
    if (liquid.ring->kind != RingKind::Color) {
        bubble_input(e, captured);
        return;
    }
    if (e.type == ui::Input::Cancel) {
        liquid.ring.reset();
        rebuild = true;
        return;
    }
    if (e.type != ui::Input::Move && e.type != ui::Input::Up && e.type != ui::Input::Down)
        return;
    auto& r = *liquid.ring;
    if (e.type == ui::Input::Down)
        r.down = e.position;
    if (!captured && e.type == ui::Input::Move && scene().captured() != LiquidRing)
        return;
    const float x = e.position.x - r.center.x, y = e.position.y - r.center.y;
    float f = std::hypot(x, y) / r.radius;
    r.hovered.reset();
    if (f > .42f && f < 1.05f) {
        float angle = std::atan2(y, x) / tau + .25f;
        if (angle < 0)
            angle += 1;
        r.hovered = std::size_t(std::round(angle * r.items.size())) % r.items.size();
    }
    scene().invalidate(LiquidRing);
    if (e.type != ui::Input::Up)
        return;
    if (favorite_button(r, false).contains(e.position) && favorite_button(r, false).contains(r.down)) {
        toggle_favorite();
        return;
    }
    const auto pages = (preferences_.liquid.favorites.size() + colors_per_page - 1) / colors_per_page + 1;
    if (favorite_button(r, true).contains(e.position) && favorite_button(r, true).contains(r.down)) {
        if (pages == 1) {
            auto anchor = r.center;
            liquid.ring.reset();
            show_popup_panel(Panel::Palette, anchor);
            return;
        }
        liquid.color_page = (r.color_page + 1) % pages;
        show_ring(r.view, r.origin, RingKind::Color);
        return;
    }
    if (r.hovered) {
        r.items.at(*r.hovered).action();
        r.hovered.reset();
        rebuild = true;
        return;
    }
    auto anchor = r.center;
    liquid.ring.reset();
    rebuild = true;
    if (f <= .42f)
        show_popup_panel(Panel::Wheel, anchor);
}
void App::ring_paint(ui::Painter& p, Box) {
    if (!liquid.ring)
        return;
    if (liquid.ring->kind != RingKind::Color) {
        bubble_paint(p);
        return;
    }
    const auto& r = *liquid.ring;
    auto theme = ui::palette(scene().theme());
    auto c = r.center;
    float outer = r.radius;
    auto tint = theme.panel;
    tint.a = .75f;
    const bool glass = preferences_.placement != GlassPlacement::Off;
    if (glass)
        p.glass(spot(c, outer), tint, outer, scene().glass());
    else
        p.box(spot(c, outer), theme.panel, outer, theme.edge, 1);
    const auto count = std::max(r.items.size(), std::size_t(6));
    const float iconRadius = std::min(26.f, outer * .72f * std::sin(tau / (2 * count)) * .96f);
    const auto ink = ink_colors[ink_index];
    for (std::size_t i = 0; i < r.items.size(); ++i) {
        auto a = slot_angle(i, r.items.size());
        auto pt = polar(c, outer * .77f, a);
        const auto rgb = *r.items[i].color;
        p.box(spot(pt, iconRadius), Color::rgb(rgb), iconRadius, theme.ink, (r.hovered == i || ink == rgb) ? 3 : 0, 1);
    }
    p.box(spot(c, outer * .427f), theme.panel, outer * .427f, theme.edge, 1);
    p.box(spot(c, outer * .31f), Color::rgb(ink), outer * .31f, theme.secondary, 1, 1);
    glyph(p, spot(c, 12), Glyph::Sliders, Color::rgb((ink >> 8 & 255) > 142 ? 0 : 0xffffff), 20);
    const auto& saved = preferences_.liquid.favorites;
    const bool pinned = std::ranges::find(saved, ink) != saved.end();
    for (bool next : {false, true}) {
        auto b = favorite_button(r, next);
        if (glass)
            p.glass(b, tint, 21, scene().glass());
        else
            p.box(b, theme.panel, 21, theme.edge, 1);
        auto text = next ? (saved.empty()  ? tr("workspace.palette")
                            : r.color_page ? (r.color_page * colors_per_page < saved.size() ? tr("liquid.next_colors")
                                                                                            : tr("liquid.hues"))
                                           : tr("liquid.favorites"))
                         : tr(pinned ? "liquid.remove_color" : "liquid.save_color");
        p.text(b, text, theme.ink, 13, ui::Align::Center);
    }
}
void App::top_menu() {
    auto area = liquid.safe;
    const bool custom =
        panels.layout.bars.main.has_value() || (command_ui.editor && command_ui.editor->bar == BarTarget::Main);
    constexpr int count = 17;
    const float pitch = std::clamp((area.w - 18) / count, 46.f, 65.f);
    const float width = std::min(area.w, pitch * count + 18);
    Widget pane{TopMenu, 0, Kind::Panel, {area.x + (area.w - width) / 2, area.y, width, 62}, 18};
    pane.translucent = preferences_.placement != GlassPlacement::Off;
    pane.radius = 27;
    put(pane);
    // The exit and retract controls stay reachable even at phone widths.
    // All other actions keep their touch targets and can scroll under them.
    int n = 0;
    Id track = TopMenu;
    const float length = std::max(1.f, width - 18 - 2 * pitch);
    if (!custom) {
        BarInteraction::Rail rail;
        rail.fixed = true;
        rail.step = pitch;
        track = bar_scroller(rail, TopMenu, {9, 4, length, 54}, pitch * (count - 2));
        command_ui.rails.push_back(std::move(rail));
    }
    auto tool = [&](Id id, Glyph image, std::string caption, auto cmd, bool enabled = true, bool selected = false) {
        const bool pinned = id == LiquidExit || id == 110;
        float x = pinned ? width - 9 - (id == 110 ? 1 : 2) * pitch : (custom ? 9.f : 0.f) + pitch * n++;
        Widget w{id, pinned ? TopMenu : track, Kind::Button, {x, (pinned || custom) ? 4.f : 0.f, pitch - 2, 54}};
        w.accessible_name = w.tip = caption;
        w.plain = true;
        w.radius = 20;
        w.enabled = enabled;
        w.selected = selected;
        w.on_event = [this, cmd = std::move(cmd)](auto& s, Id owner, const auto& e) {
            if (e.type == ui::Input::Action) {
                cmd();
                // Clearing the scene also closes a menu anchored to this button.
                if (s.popup() != owner)
                    rebuild = true;
            }
        };
        w.paint = [this, image, caption, enabled, selected](auto& p, Box b) {
            auto c = ui::palette(scene().theme());
            auto ink = selected ? c.on_accent : c.ink;
            if (!enabled)
                ink.a = .35f;
            const Box icon{b.x, b.y + 1, b.w, 30};
            if (image == Glyph::Play)
                playback_icon(p, icon, ink, 21);
            else
                glyph(p, icon, image, ink, 21);
            p.text({b.x + 1, b.y + 30, b.w - 2, 19}, caption, ink, 11, ui::Align::Center);
        };
        put(std::move(w));
        if (image == Glyph::Play)
            paper_loop.controls.push_back(id);
    };
    const auto* d = !file_view.open && project.editable() ? project.active().document.get() : nullptr;
    auto* sheet = project.sheet();
    bool writing = cut.job.valid() || opening.valid() || this->writing();
    const bool editing = xview.open && !motion;
    tool(HomeButton, Glyph::Home, tr("home.title"), [this] { show_home(); }, !opening.valid());
    if (custom) {
        command_strip(BarTarget::Main, TopMenu, {9 + pitch, 4, std::max(1.f, length - pitch), 54});
    } else {
        tool(
            23718, Glyph::File, tr("files.tab"), [this] { show_files(!file_view.open); }, file_mode_available(),
            file_view.open);
        tool(ProjectMenu, Glyph::Folder, tr("cut.project"), [this] { cut_page(CutPage::Menu); });
        tool(104, Glyph::Save, tr("top.save"), [this] { save_all(); }, !writing);
        {
            auto menu = export_menu(!writing);
            tool(
                CompactExport, Glyph::ExportOut, tr("top.export"),
                [this, items = std::move(menu.children)] { command_menu(CompactExport, items); }, menu.enabled);
        }
        tool(
            105, Glyph::Undo, tr("top.undo"),
            [this, editing] {
                if (editing)
                    sheet_history(false);
                else
                    command(RETAS_UNDO);
            },
            !motion && (editing ? sheet && sheet->can_undo() : can_replay(false)));
        tool(
            106, Glyph::Redo, tr("top.redo"),
            [this, editing] {
                if (editing)
                    sheet_history(true);
                else
                    command(RETAS_REDO);
            },
            !motion && (editing ? sheet && sheet->can_redo() : can_replay(true)));
        {
            tool(14811, Glyph::Back, tr("top.previous"), [this] { step(-1); }, sheet);
            tool(14812, Glyph::Forward, tr("top.next"), [this] { step(1); }, sheet);
        }
        tool(
            14813, Glyph::Sheet, tr(editing ? "xsheet.to_paper" : "xsheet.title"), [this] { toggle_sheet(); },
            project.has_sheet_view(), editing);
        tool(
            14814, Glyph::Timeline, tr("dialogs.timeline"), [this] { show_panel(Panel::Timing, true); },
            sheet && !editing);
        tool(14815, Glyph::Play, tr(playing ? "top.pause" : "top.play"), [this] { motion_toggle(); }, sheet, motion);
        tool(
            108, Glyph::Add, tr("top.add"),
            [this] {
                auto s = liquid.safe;
                show_ring(0, {s.x + s.w * .5f, s.y + 76}, RingKind::Add);
            },
            !editing);
        tool(25808, Glyph::Brush, tr("toolIO.short"), [this] { open_tool_manager(); }, !motion);
        tool(109, Glyph::Settings, tr("top.settings"), [this] { modal_settings = true; });
    }
    tool(LiquidExit, Glyph::Layout, tr("top.workspace"), [this] { set_compact(false); });
    tool(110, Glyph::Close, tr("liquid.retract"), [this] {
        liquid.menu = false;
        panels.layout.seed_orbs();
    });
}
}  // namespace retas::studio
