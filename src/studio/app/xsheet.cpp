#include "app.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace retas::studio {
namespace {
using ui::Align;
using ui::Color;
using ui::Id;
using ui::Kind;
using ui::Widget;
using P = ui::Point;
using Box = ui::Rect;
constexpr float gutter = 56, head = 54;
constexpr auto keybank = ScoreBank::Primary, animation = ScoreBank::Derived;
struct Grid {
    float step{}, width{}, bank_width{}, cues{};
    std::size_t frames{}, tracks{};
    Grid(float w, float h, const ScoreGeneral& meta, bool touch, bool show_cues) {
        auto room = std::max(1.f, w - gutter - 8);
        if (show_cues && room >= 460)
            cues = std::clamp(room * .32f, 187.f, 325.f);
        bank_width = (room - cues) * .5f;
        frames = std::min<std::size_t>(meta.frame_count, std::max(1, int((h - head) / (touch ? 32.f : 24.f))));
        tracks = std::min<std::size_t>(meta.layer_count, std::max(1, int(bank_width / (touch ? 63.f : 49.f))));
        step = std::min(touch ? 40.f : 29.f, std::max(1.f, h - head) / frames);
        width = bank_width / tracks;
    }
    float left(ScoreBank bank) const { return gutter + (bank == keybank ? 0 : bank_width); }
    SheetAddress cell(P at, const SheetView& view, ScoreBank bank) const {
        auto column = std::clamp(int(std::floor((at.x - left(bank)) / width)), 0, int(tracks) - 1);
        auto row = std::clamp(int(std::floor((at.y - head) / step)), 0, int(frames) - 1);
        return {bank, view.first_track + column, view.first_frame + row};
    }
};
std::size_t page(std::size_t first, std::size_t selected, std::size_t visible, std::size_t count) {
    if (selected < first)
        first = selected;
    if (selected >= first + visible)
        first = selected + 1 - visible;
    return std::min(first, count > visible ? count - visible : 0);
}
std::size_t clip_index(double value, std::size_t length) {
    return std::size_t(std::clamp(std::round(value), 0., double(length - 1)));
}
bool between(std::size_t v, std::size_t a, std::size_t b) {
    return v >= std::min(a, b) && v <= std::max(a, b);
}
}  // namespace
void App::toggle_sheet() {
    cancel_transform();
    if (!project.has_sheet_view() || gesture || helper_drag || dragging || opening.valid() || file_view.organizing())
        return;
    if (motion)
        motion_stop();
    cancel();
    playing = false;
    liquid.ring.reset();
    liquid.tap.reset();
    file_view.open = false;
    xview.open = !xview.open;
    xview.dialog = false;
    xview.track_name.reset();
    xview.cue.reset();
    xview.drag.reset();
    xview.entry.clear();
    modal_mapping = false;
    film_assignment.reset();
    candidate.reset();
    if (xview.open) {
        xview.previous_tap.reset();
        if (project.sheet())
            focus_cell({bank, track, frame});
        else
            xview.display = SheetDisplay::Original;
    } else if (project.sheet()) {
        seek(frame);
        if (project.blank() && !modal_mapping)
            message(tr("commands.blank_exposure"));
    }
    rebuild = true;
}
void App::focus_cell(SheetAddress at, bool extend, bool reveal) {
    if (!project.sheet())
        return;
    auto& x = xview;
    auto& general = project.sheet()->data().general;
    at.frame = std::min(at.frame, std::size_t(general.frame_count - 1));
    at.track = std::min(at.track, std::size_t(general.layer_count - 1));
    if (!extend || x.anchor.bank != at.bank)
        x.anchor = at;
    x.cursor = at;
    x.entry.clear();
    x.error.clear();
    x.number_keys = false;
    if (reveal) {
        x.first_frame = page(x.first_frame, at.frame, x.visible_frames, general.frame_count);
        x.first_track = page(x.first_track, at.track, x.visible_tracks, general.layer_count);
    }
    bank = at.bank;
    track = at.track;
    frame = at.frame;
    draft_row.reset();
    project.seek_display(bank, track, frame);
    unbound = false;
    playing = false;
    timeline_selection.clear();
    edit_draft.reset();
    if (!project.blank())
        resolve_tool();
    if (scene().contains(SheetGrid))
        scene().invalidate(SheetGrid);
    if (scene().contains(SheetEntry))
        scene().set_text(SheetEntry, "");
    if (!x.drag)
        refresh();
}
void App::sheet_grid(Id parent, Box rect) {
    if (!project.sheet() || rect.h <= head + 4 || rect.w < 130)
        return;
    auto& general = project.sheet()->data().general;
    auto& x = xview;
    const Grid shape(rect.w, rect.h, general, panels.layout.liquid, x.show_cues);
    x.visible_frames = shape.frames;
    x.visible_tracks = shape.tracks;
    x.first_frame = std::min(x.first_frame, std::size_t(general.frame_count) - shape.frames);
    x.first_track = std::min(x.first_track, std::size_t(general.layer_count) - shape.tracks);
    Widget w{SheetGrid, parent, Kind::Canvas, rect};
    w.accessible_name = tr("workspace.timing_sheet");
    w.context_menu = true;
    w.paint = [this, shape](ui::Painter& p, Box area) {
        const auto& x = xview;
        if (!project.sheet())
            return;
        auto& data = project.sheet()->data();
        auto& general = data.general;
        auto c = sheet_colors();
        auto dark = sheet_theme() == ui::Theme::Dark;
        const auto from = x.first_frame;
        auto box = [&](float dx, float dy, float w, float h) { return Box{area.x + dx, area.y + dy, w, h}; };
        p.box(area, c.background, 8);
        p.box(box(0, 0, area.w, head - 1), c.elevated, 5);
        p.text(box(0, 0, gutter, 26), std::to_string(general.fps) + " fps", c.secondary, 11, Align::Center);
        p.text(box(0, 26, gutter, 27), tr("xsheet.frames"), c.ink, 12, Align::Center);
        auto current = x.cursor;
        for (std::size_t row = 0; row < shape.frames; ++row) {
            auto f = from + row;
            const float top = head + row * shape.step;
            bool second = f % general.fps == 0;
            bool guide = general.guide_line && f % general.guide_line == 0;
            auto rule = second ? c.accent : guide ? c.secondary : c.edge;
            if (f == current.frame)
                p.box(box(0, top, area.w - 8, shape.step), appearance.sheet == WorkspaceAppearance::Sheet::Custom
                                                               ? c.hover
                                                               : Color::rgb(dark ? 0x394c6e : 0xdce9ff));
            else if (((f / general.fps) & 1) != 0)
                p.box(box(0, top, area.w - 8, shape.step), c.panel);
            p.box(box(0, top, area.w - 8, second ? 2 : 1), rule);
            if (second)
                p.text(box(1, top + 1, 20, shape.step - 1), std::to_string(f / general.fps) + "″", c.accent, 10,
                       Align::Center);
            p.text(box(18, top, gutter - 23, shape.step), std::to_string(f + 1),
                   f == current.frame ? c.ink : c.secondary, 11, Align::Right);
        }
        auto lights = project.references();
        for (auto bank : {keybank, animation}) {
            auto& rows = layers(data, bank);
            float left = shape.left(bank);
            auto title = bank == keybank ? tr("inspector.key_animation") : tr("inspector.inbetween");
            auto ink = bank == keybank ? (dark ? Color::rgb(0xf9c586) : Color::rgb(0x8d4815)) : c.accent;
            p.text(box(left, 0, shape.bank_width, 25), title, ink, 13, Align::Center);
            p.box(box(left, 24, shape.bank_width - 1, 2), ink);
            for (std::size_t i = 0; i < shape.tracks; ++i) {
                auto t = x.first_track + i;
                if (t >= rows.size())
                    break;
                const float xpos = left + shape.width * i;
                const auto& l = rows[t];
                auto col = project.track_title(bank, t);
                auto header = box(xpos + 1, 27, shape.width - 2, 25);
                if (bank == current.bank && t == current.track)
                    p.box(header, c.accent, 4);
                p.text(header, col, bank == current.bank && t == current.track ? c.on_accent : c.ink, 13,
                       Align::Center);
                p.box(box(xpos, 26, i ? 1 : 2, area.h - 26), i ? c.edge : c.secondary);
                bool exposed = bool(held_label(data, bank, t, from, project.encoding()));
                for (std::size_t j = 0; j < shape.frames && from + j < l.cells.size(); ++j) {
                    auto f = from + j;
                    auto b = box(xpos + 1, head + j * shape.step + 1, shape.width - 1, shape.step - 1);
                    const auto& cell = l.cells[f];
                    auto mark = cell.marker & 15;
                    if (mark & 1)
                        exposed = true;
                    else if (mark & 8)
                        exposed = false;
                    bool selected = current.bank == bank && between(t, x.anchor.track, current.track) &&
                                    between(f, x.anchor.frame, current.frame);
                    bool active = current == SheetAddress{bank, t, f};
                    if (selected) {
                        auto tint = c.accent;
                        tint.a = active ? 1 : .27f;
                        p.box(b.inset(.5f), tint, 3);
                    }
                    Color text = active ? c.on_accent : mark == 1 ? c.ink : ink;
                    if (mark) {
                        p.text(b, exposure_marker(cell, project.encoding()), text, 14, Align::Center);
                        if (mark == 1) {
                            auto target = project.resolve(bank, t, f);
                            if (!target)
                                p.box({b.x + b.w - 8, b.y + 3, 5, 5}, Color::rgb(0xec8c3a), 3);
                            else {
                                paint_version_marks(p, b, project, *target);
                                if (std::ranges::find(lights, *target, &Reference::id) != lights.end())
                                    light_table_badge(p, {b.x + 2, b.y + (b.h - 16) / 2, 16, 16});
                                if (auto it = std::ranges::find(selection, *target); it != selection.end())
                                    p.text({b.x + b.w - 20, b.y + 1, 19, b.h - 2},
                                           std::to_string(it - selection.begin() + 1), active ? c.on_accent : c.accent,
                                           10, Align::Center);
                            }
                        }
                    } else if (exposed) {
                        p.box({b.x + b.w / 2 - .65f, b.y + b.h * .14f, 1.3f, b.h * .72f}, active ? text : c.secondary,
                              1);
                    }
                    if (bank == ScoreBank::Derived && exposed)
                        paint_completion(p, b, t, f, mark == 1);
                    if (active)
                        p.box({b.x + b.w - 9, b.y + b.h - 9, 10, 10}, c.accent, 3, c.on_accent, 1);
                }
                p.box(box(xpos + shape.width, 26, 1, area.h - 26), c.edge);
            }
        }
        if (shape.cues > 0)
            cue_columns(p, box(gutter + shape.bank_width * 2, 0, shape.cues, area.h), shape.step, from, shape.frames);
        const float height = area.h - head;
        const float thumb = std::min(height, std::max(25.f, height * shape.frames / general.frame_count));
        const float where =
            (height - thumb) * float(from) / std::max<std::size_t>(1, general.frame_count - shape.frames);
        p.box(box(area.w - 7, head + where, 5, thumb), c.secondary, 2.5f);
    };
    w.on_event = [this, shape](auto& s, Id id, const ui::Event& e) {
        using enum ui::Input;
        auto& x = xview;
        if (!project.sheet())
            return;
        if (e.type == Cancel || e.type == Blur) {
            x.drag.reset();
            return;
        }
        if (e.type != Down && e.type != Move && e.type != Up && e.type != Wheel && e.type != Context)
            return;
        const auto& g = project.sheet()->data().general;
        auto bounds = s.bounds(id);
        P at{e.position.x - bounds.x, e.position.y - bounds.y};
        auto limit_rows = std::size_t(g.frame_count) + 1 - shape.frames,
             limit_cols = std::size_t(g.layer_count) + 1 - shape.tracks;
        if (e.type == Wheel) {
            x.first_frame = clip_index(double(x.first_frame) - e.wheel.y * 3, limit_rows);
            x.first_track = clip_index(double(x.first_track) + e.wheel.x, limit_cols);
            s.invalidate(id);
            return;
        }
        auto b = at.x >= gutter + shape.bank_width ? animation : keybank;
        if (at.x < gutter)
            b = bank;
        if (e.type == Context) {
            x.drag.reset();
            x.previous_tap.reset();
            if (at.y >= 26 && at.y < head && at.x >= gutter && at.x < gutter + 2 * shape.bank_width) {
                assign_track_role(project.film_track(b, shape.cell(at, x, b).track));
                return;
            }
            if (at.x < gutter || at.x >= gutter + 2 * shape.bank_width || at.y < head ||
                at.y >= head + shape.step * shape.frames)
                return;
            const auto address = shape.cell(at, x, b);
            std::vector<ui::MenuItem> menu{cancel_exposure_item(b, address.track, address.frame, false),
                                           {tr("timing.assign"),
                                            "assign",
                                            {},
                                            !playing && !motion && !busy() && !project.track_locked(b, address.track) &&
                                                !project.drawings().empty()}};
            const auto owner = project.resolve(b, address.track, address.frame);
            if (owner) {
                const bool ready = !playing && !motion && !revisions.inserting.valid();
                menu.push_back({tr("versions.addSupervisor"), "supervisor", {}, ready});
                menu.push_back({tr("versions.addChief"), "chief", {}, ready});
                menu.push_back({tr("versions.title"), "versions", {}, ready});
            }
            s.context_menu(id, e.position, std::move(menu),
                           [this, address, owner, serial = project_serial](std::string_view action) {
                               if (project_serial != serial || !project.sheet() || !xview.open)
                                   return;
                               if (action == "cancelExposure")
                                   cancel_exposure(address.bank, address.track, address.frame);
                               else if (action == "assign") {
                                   focus_cell(address, false, false);
                                   assign_film(address.track, address.frame);
                               } else if (owner &&
                                          project.resolve(address.bank, address.track, address.frame) == owner) {
                                   focus_cell(address, false, false);
                                   if (action == "versions")
                                       show_versions(*owner);
                                   else if (action == "supervisor" || action == "chief")
                                       assign_version_at({address.bank, address.track, address.frame},
                                                         action == "chief" ? FilmStage::Chief : FilmStage::Supervisor);
                               }
                           });
            return;
        }
        if (e.type == Down) {
            auto address = shape.cell(at, x, b);
            const float firstCue = gutter + 2 * shape.bank_width;
            const bool isCue = shape.cues > 0 && at.x >= firstCue && at.x < bounds.w - 9;
            const auto lane = at.x < firstCue + shape.cues * .34f   ? CuePage::Dialogue
                              : at.x < firstCue + shape.cues * .78f ? CuePage::Camera
                                                                    : CuePage::Audio;
            if (isCue) {
                if (at.y < head) {
                    show_cue(lane);
                    return;
                }
                address.track = track;
                address.bank = bank;
            }
            if (at.x < gutter)
                address.track = track;
            if (at.y < head) {
                if (at.x >= gutter) {
                    if (at.y >= 26 && at.x < firstCue &&
                        double_exposure_tap(e, id, {b, address.track}, SIZE_MAX, e.clicks >= 2)) {
                        edit_track_name(MotionTrack{b, address.track});
                        return;
                    }
                    address.frame = 0;
                    focus_cell(address, false, false);
                    x.anchor.frame = g.frame_count - 1;
                }
                s.invalidate(id);
                return;
            }
            auto& d = x.drag.emplace(SheetView::Drag{});
            if (isCue)
                d.lane = lane;
            d.start = at;
            d.frame = x.first_frame;
            d.track = x.first_track;
            d.original = address;
            d.mark = x.select_references || bool(surface_modifiers(e.modifiers) & keys.select_mask);
            d.pan = isCue || d.mark || (e.device == ui::Device::Touch && !x.select_touch);
            d.extend = bool(surface_modifiers(e.modifiers) & keys.range_mask);
            if (at.x >= bounds.w - 9) {
                d.pan = true;
                d.handle = true;
            }
            if (!d.pan)
                focus_cell(address, d.extend, false);
            return;
        }
        if (!x.drag)
            return;
        auto& d = *x.drag;
        float dx = at.x - d.start.x, dy = at.y - d.start.y;
        d.moved |= std::hypot(dx, dy) > ui::drag_threshold(e.device);
        if (d.moved && e.device == ui::Device::Touch)
            s.cancel_context_press();
        if (d.handle)
            x.first_frame = clip_index(
                (at.y - head) / std::max(1.f, bounds.h - head) * double(g.frame_count) - shape.frames * .5, limit_rows);
        else if (d.pan && d.moved) {
            x.first_frame = clip_index(double(d.frame) - dy / shape.step, limit_rows);
            x.first_track = clip_index(double(d.track) - dx / shape.width, limit_cols);
        } else if (!d.pan && d.moved) {
            if (at.y < head && x.first_frame)
                --x.first_frame;
            if (at.y > bounds.h - 5 && x.first_frame + 1 < limit_rows)
                ++x.first_frame;
            const auto current = shape.cell(at, x, d.original.bank);
            if (current != x.cursor)
                focus_cell(current, true, false);
        }
        s.invalidate(id);
        if (e.type != Up)
            return;
        auto old = *x.drag;
        x.drag.reset();
        if (old.handle || old.moved) {
            x.previous_tap.reset();
            if (!old.pan)
                refresh();
            return;
        }
        if (old.lane) {
            focus_cell(old.original, false, false);
            show_cue(*old.lane);
            return;
        }
        if (old.mark) {
            auto target = project.resolve(old.original.bank, old.original.track, old.original.frame);
            if (target) {
                if (!std::erase(selection, *target))
                    selection.push_back(*target);
                x.error = selection.empty() ? std::string{} : tr("xsheet.marked") + std::to_string(selection.size());
            } else
                x.error = tr("xsheet.missing");
            x.previous_tap.reset();
            rebuild = true;
            return;
        }
        auto now = Clock::now();
        bool twice =
            e.clicks >= 2 || (x.previous_tap == old.original && now - x.tapped < std::chrono::milliseconds(325));
        if (old.pan)
            focus_cell(old.original, false, false);
        else
            refresh();
        x.previous_tap = old.original;
        x.tapped = now;
        if (twice)
            toggle_sheet();
    };
    put(std::move(w));
}
void App::sheet_workspace(Box area) {
    auto& x = xview;
    if (area.w < 227 || area.h < 159) {
        button(SheetToggle, 0, area, tr("xsheet.to_paper"), [this] { toggle_sheet(); });
        return;
    }
    if (!project.sheet()) {
        Widget panel{SheetCanvas, 0, Kind::Panel, area};
        panel.radius = 11;
        put(std::move(panel));
        std::vector<SwitchChoice> modes{{SheetToggle, tr("reference.drawing"), [this] { toggle_sheet(); }},
                                        {SheetOriginal, tr("sheet_pages.original"), [] {}}};
        if (file_mode_available())
            modes.push_back({FileMode, tr("files.tab"), [this] { show_files(); }});
        const auto width = std::min(70.f * modes.size(), area.w - 52);
        switch_row(20821, SheetCanvas, {6, 5, width, 36}, modes, 1, active_view);
        const auto add = [this] { cut_page(CutPage::Timeline); };
        const bool ready = project.can_add_timeline() && !motion && !writing() && !cut.job.valid();
        if (area.w >= width + 138)
            button(TimelineCreate, SheetCanvas, {width + 12, 6, 120, 34},
                   tr((project.clip_file() ? "timing.addClip" : "timing.newPage")), add, false, ready);
        else
            icon(TimelineCreate, SheetCanvas, {width + 10, 6, 34, 34}, Glyph::Add,
                 tr((project.clip_file() ? "timing.addClip" : "timing.newPage")), add, false, ready);
        sheet_image_view(0, SheetCanvas, {6, 45, area.w - 12, area.h - 51});
        return;
    }
    const auto& meta = project.sheet()->data().general;
    if (x.cursor.frame >= std::size_t(meta.frame_count) || x.cursor.track >= std::size_t(meta.layer_count))
        x.anchor = x.cursor = {bank, track, frame};
    Widget backdrop{SheetCanvas, 0, Kind::Panel, area};
    backdrop.radius = 11;
    put(backdrop);
    const float w = area.w;
    const float cell = w >= 382 ? 57 : 34;
    const bool pages = !project.sheet_images().empty();
    const bool split = pages && x.display == SheetDisplay::Compare && w >= 480;
    const bool image_only = pages && x.display != SheetDisplay::Grid && !split;
    std::vector<SwitchChoice> modes{{SheetToggle, tr("reference.drawing"), [this] { toggle_sheet(); }},
                                    {20821, tr("xsheet.title"), [this] { sheet_display(SheetDisplay::Grid); }}};
    if (file_mode_available() && w >= 366) {
        modes.push_back({FileMode, tr("files.tab"), [this] { show_files(); }});
    }
    std::size_t mode_index = 1;
    if (pages) {
        if (image_only)
            mode_index = modes.size();
        modes.push_back({SheetOriginal, tr("sheet_pages.original"), [this] { sheet_display(SheetDisplay::Original); }});
        if (w >= 480) {
            if (split)
                mode_index = modes.size();
            modes.push_back(
                {SheetCompare, tr("sheet_pages.compare"), [this] { sheet_display(SheetDisplay::Compare); }});
        }
    }
    const auto mode_width = (cell + 2) * modes.size();
    switch_row(20821, SheetCanvas, {6, 5, mode_width, 36}, std::move(modes), mode_index, active_view);
    // Keep every page reachable even when the scan, comparison and file
    // tabs leave too little room for editing commands on the first line.
    const bool narrow = !image_only && w < mode_width + 261;
    const bool overflow = narrow && area.h < 210;
    const bool wrap = narrow && !overflow;
    const float extra = wrap ? 39 : 0, actions_y = 6 + extra;
    const float width = std::min(158.f, w - mode_width - (overflow ? 64.f : wrap || image_only ? 18.f : 173.f));
    timeline_picker(27982, SheetCanvas, {mode_width + 12, 6, width, 34});
    if (image_only) {
        sheet_image_view(0, SheetCanvas, {6, 45, w - 12, area.h - 51});
        return;
    }
    auto action = [&](Id id, float left, float width, std::string title, std::function<void()> fn) {
        button(id, SheetCanvas, {left, actions_y, width, 34}, std::move(title), std::move(fn));
    };
    const float offset = wrap ? -72.f : mode_width + width - 63;
    if (!overflow) {
        icon(
            15009, SheetCanvas, {79 + offset, actions_y, 37, 34}, Glyph::Undo, tr("inspector.undo_sheet"),
            [this] { sheet_history(false); }, false,
            project.sheet()->can_undo() || (edits.accepts(EditKind::Timeline) && can_replay(false)));
        icon(
            15010, SheetCanvas, {117 + offset, actions_y, 37, 34}, Glyph::Redo, tr("inspector.redo_sheet"),
            [this] { sheet_history(true); }, false,
            project.sheet()->can_redo() || (edits.accepts(EditKind::Timeline) && can_replay(true)));
    }
    struct SheetAction {
        Id id;
        float width;
        const char* label;
        const char* command;
    };
    static constexpr SheetAction edits[]{{SheetAddTrack, 92, "track.add", "STUDIO_ADD_TRACK"},
                                         {15039, 74, "work.toggle", "STUDIO_COMPLETE"},
                                         {15040, 83, "cue.title", "STUDIO_CUES"},
                                         {15011, 76, "xsheet.batch", "STUDIO_FILL"},
                                         {15012, 76, "xsheet.between", "STUDIO_BETWEEN"},
                                         {15013, 76, "xsheet.repeat", "STUDIO_REPEAT"},
                                         {15014, 86, "xsheet.transfer", "STUDIO_TRANSFER"},
                                         {15015, 87, "cut.add", "STUDIO_ADD_DRAWING"},
                                         {15030, 99, "xsheet.make", "STUDIO_DRAWINGS"},
                                         {SheetCancelExposure, 124, "timing.cancel", "XS_CANCEL_EXPOSURE"}};
    constexpr float more_width = 68, gap = 4;
    const bool show_play = w >= 280 + offset, show_settings = w >= 330 + offset;
    const float right = w - (show_settings ? 90 : show_play ? 49 : 6);
    float next = overflow ? mode_width + width + 16 : 159 + offset;
    const bool collapse = right < next + std::accumulate(
                                             std::begin(edits), std::end(edits), -gap,
                                             [](float v, const SheetAction& action) { return v + action.width + gap; });
    std::vector<std::string> labels_extra{overflow ? "…" : tr("xsheet.more")};
    std::vector<std::string_view> commands;
    auto more = [&](const char* key, const char* command) {
        labels_extra.push_back(tr(key));
        commands.push_back(command);
    };
    if (overflow) {
        more("inspector.undo_sheet", "EDIT_UNDO");
        more("inspector.redo_sheet", "EDIT_REDO");
    }
    for (const auto& item : edits) {
        if (item.id == SheetAddTrack && next + item.width + gap + more_width > right && right - next >= 74) {
            icon(
                SheetAddTrack, SheetCanvas, {next, actions_y, 34, 34}, Glyph::AddTrack, tr("track.add"),
                [this] { edit_track_name(); }, false, can_edit_track(), 18);
            next += 34 + gap;
            continue;
        }
        if (collapse && next + item.width + gap + more_width > right) {
            more(item.label, item.command);
            continue;
        }
        if (item.id == SheetAddTrack)
            button(
                item.id, SheetCanvas, {next, actions_y, item.width, 34}, tr(item.label), [this] { edit_track_name(); },
                false, can_edit_track());
        else
            action(item.id, next, item.width, tr(item.label),
                   [this, command = item.command] { dispatch_shortcut(command); });
        next += item.width + gap;
    }
    if (show_settings)
        icon(15016, SheetCanvas, {w - 86, actions_y, 37, 34}, Glyph::Settings, tr("xsheet.format"),
             [this] { sheet_fill(FillMode::Format); });
    else
        more("xsheet.format", "SCORE_SET_GENERAL");
    if (show_play)
        icon(15017, SheetCanvas, {w - 45, actions_y, 37, 34}, Glyph::TunePlayback, tr("key_manager.playback_settings"),
             [this] { open_motion_options(); });
    else
        more("key_manager.playback_settings", "SCORE_MOTIONCHECK_SETTING");
    if (!commands.empty())
        dropdown(15037, SheetCanvas, {next, actions_y, std::min(97.f, right - next), 34}, std::move(labels_extra), 0,
                 [this, commands = std::move(commands)](std::size_t index) {
                     if (index && index <= commands.size())
                         dispatch_shortcut(commands[index - 1]);
                     rebuild = true;
                 });
    const float bar = 45 + extra;
    Widget field{SheetEntry, SheetCanvas, Kind::TextField, {7, bar, 69, 34}, 0, x.entry};
    field.tip = tr("xsheet.enter_tip");
    field.on_event = [this](auto& s, Id id, const ui::Event& e) {
        if (e.type == ui::Input::Change)
            xview.entry = s.get(id).text;
        if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return) {
            xview.focus_entry = true;
            edit_cells(Mark::Drawing);
        }
    };
    put(field);
    dropdown(15018, SheetCanvas, {81, bar, 89, 34},
             {tr("xsheet.ones"), tr("xsheet.twos"), tr("xsheet.threes"), tr("xsheet.fours"), tr("xsheet.sixes"),
              tr("xsheet.eights")},
             x.step <= 4   ? x.step - 1
             : x.step == 6 ? 4
                           : 5,
             [this](auto i) {
                 constexpr int steps[]{1, 2, 3, 4, 6, 8};
                 xview.step = steps[i];
             });
    const Mark marks[]{Mark::Drawing, Mark::Hold, Mark::Blank, Mark::Inbetween, Mark::Reverse};
    const char* labels[]{"xsheet.enter", "inspector.hold", "inspector.blank", "xsheet.tick", "xsheet.reverse"};
    float pos = 175;
    const int count = w >= 395 ? 5 : 4;
    float pitch = std::max(1.f, std::min(49.f, (w - pos - 5) / count));
    for (int i = 0; i < count; ++i) {
        auto mark = marks[i];
        auto label = i == 0 ? tr("xsheet.enter") : i == 1 ? "│" : i == 2 ? "×" : i == 3 ? "○" : "●";
        button(
            15020 + i, SheetCanvas, {pos, bar, pitch - std::min(pitch, 3.f), 34}, label,
            [this, mark] { edit_cells(mark); }, i == 0, true, tr(labels[i]));
        pos += pitch;
    }
    if (pos + 78 <= w) {
        button(
            15025, SheetCanvas, {pos, bar, 72, 34}, tr(x.select_touch ? "xsheet.select" : "xsheet.pan"),
            [this] {
                xview.select_touch = !xview.select_touch;
                rebuild = true;
            },
            x.select_touch, true, tr("xsheet.touch_help"));
        pos += 77;
    }
    if (pos + 65 < w) {
        button(15026, SheetCanvas, {pos, bar, 59, 34}, tr("key_manager.copy"),
               [this] { sheet_clipboard("EDIT_COPY"); });
        pos += 63;
    }
    if (pos + 65 < w) {
        button(
            15027, SheetCanvas, {pos, bar, 59, 34}, tr("drawing_tools.paste"),
            [this] { sheet_clipboard("EDIT_PASTE"); }, false, !x.clipboard.empty());
        pos += 63;
    }
    if (pos + 83 < w)
        button(15028, SheetCanvas, {pos, bar, 79, 34}, tr("cut.save"), [this] { save_all(); });
    const float info = area.h > 235 + extra ? 32 : 0;
    const float grid_width = split ? std::floor((w - 18) * .5f) : w - 12;
    sheet_grid(SheetCanvas, {6, 84 + extra, grid_width, area.h - 88 - extra - info});
    if (split)
        sheet_image_view(0, SheetCanvas,
                         {12 + grid_width, 84 + extra, w - 18 - grid_width, area.h - 88 - extra - info});
    if (info) {
        auto text = x.error.empty() ? tr("xsheet.info") : x.error;
        const float right = w >= 510 ? 271 : w >= 448 ? 235 : 112;
        label(SheetNotice, SheetCanvas, {12, area.h - 31, w - right - 15, 27}, text, 12);
        if (w >= 510)
            icon(
                15038, SheetCanvas, {w - 271, area.h - 32, 33, 31}, Glyph::LightMove, tr("light.show_original"),
                [this] { show_original(false); }, false,
                bank == ScoreBank::Derived && project.active_id() && !project.blank(), 17);
        if (w >= 448) {
            icon(
                15034, SheetCanvas, {w - 235, area.h - 32, 33, 31}, Glyph::SelectCels, tr("xsheet.select_refs"),
                [this] {
                    xview.select_references = !xview.select_references;
                    rebuild = true;
                },
                x.select_references, true, 17);
            icon(
                15035, SheetCanvas, {w - 199, area.h - 32, 33, 31}, Glyph::Bulb,
                tr("inspector.add_selection_to_light_table"),
                [this] {
                    if (selection.empty() && !project.blank() && project.active_id())
                        selection.push_back(project.active_id());
                    register_selection();
                    xview.select_references = false;
                    xview.error = tr("xsheet.registered");
                },
                false, !selection.empty() || (!project.blank() && project.active_id()), 17);
            icon(
                15036, SheetCanvas, {w - 162, area.h - 32, 33, 31}, Glyph::Light, tr("key_manager.light_table"),
                [this] {
                    modal_references = true;
                    reference_start = 0;
                    rebuild = true;
                },
                false, true, 18);
        }
        button(15029, SheetCanvas, {w - 112, area.h - 31, 104, 26}, tr("cut.project"),
               [this] { cut_page(CutPage::Menu); });
    }
    if (x.focus_entry && !x.dialog && !cut.visible()) {
        x.focus_entry = false;
        scene().focus(SheetEntry);
    }
}
}  // namespace retas::studio
