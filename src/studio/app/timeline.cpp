#include "app.hpp"
#include <algorithm>
#include <iomanip>
#include <charconv>
#include <utility>
#include <cmath>
#include "retas/native_preference_host.hpp"
#include <sstream>

namespace retas::studio {
using ui::Align;
using ui::Color;
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
namespace {
std::string digits(std::size_t n, unsigned width = 2) {
    std::ostringstream s;
    s << std::setfill('0') << std::setw(width) << n;
    return s.str();
}
}  // namespace
namespace {
struct Grid {
    bool portrait{};
    Box ruler, rows, slider, cells;
    float frame_step{}, track_step{};
    std::size_t frames{}, tracks{};
    Grid(Box b, const PanelView& view, std::size_t frame_count, std::size_t track_count, unsigned size)
        : portrait(view.vertical) {
        const float scale = size / 100.f;
        const float header = portrait ? 23 : 20;
        const float label = portrait ? 35 : std::min(view.track_label, std::max(60.f, b.w * .34f));
        const float bar = 13;
        auto left = portrait && view.slider_left ? bar : 0.f;
        cells = {left + label, header, std::max(0.f, b.w - label - (portrait ? bar : 0)),
                 std::max(0.f, b.h - header - (portrait ? 0 : bar))};
        ruler = portrait ? Box{left, header, label, cells.h} : Box{cells.x, 0, cells.w, header};
        rows = portrait ? Box{cells.x, 0, cells.w, header} : Box{0, header, label, cells.h};
        slider = portrait ? Box{left ? 0 : b.w - bar, header, bar, cells.h} : Box{cells.x, b.h - bar, cells.w, bar};
        const float space = portrait ? cells.h : cells.w, layers = portrait ? cells.w : cells.h;
        const auto requested = std::clamp((portrait ? 26. : 39.) * view.zoom, 14., double(std::max(space, 14.f)));
        frames = std::max<std::size_t>(1, std::min(frame_count, std::size_t(space / requested)));
        tracks = std::max<std::size_t>(1, std::min(track_count, std::size_t(layers / ((portrait ? 46 : 25) * scale))));
        frame_step = std::min(std::max(14.f, float((portrait ? 36. : 59.) * view.zoom)), space / frames);
        if (view.frame_span) {
            frames = std::clamp(view.frame_span, std::size_t(1), frame_count);
            frame_step = space / frames;
        }
        track_step = std::min((portrait ? 85.f : 34.f) * scale, layers / tracks);
    }
    Box cell(long f, long track, ui::Point fraction) const {
        const float along = (float(f) - fraction.x) * frame_step;
        const float across = (float(track) - fraction.y) * track_step;
        return portrait ? Box{cells.x + across, cells.y + along, track_step, frame_step}
                        : Box{cells.x + along, cells.y + across, frame_step, track_step};
    }
    Box segment(std::size_t first, std::size_t count, std::size_t row, const PanelView& view) const {
        auto r = cell(long(first) - long(view.page), long(row) - long(view.track_page), view.pan);
        if (portrait)
            r.h = frame_step * count;
        else
            r.w = frame_step * count;
        return r;
    }
    std::size_t frame_at(ui::Point p, ui::Point fraction) const {
        auto delta = portrait ? p.y - cells.y : p.x - cells.x;
        return std::size_t(
            std::clamp(std::floor(delta / frame_step + fraction.x), 0.f, float(frames - 1 + (fraction.x > 0))));
    }
    std::size_t row_at(ui::Point p, ui::Point fraction) const {
        auto delta = portrait ? p.x - cells.x : p.y - cells.y;
        return std::size_t(
            std::clamp(std::floor(delta / track_step + fraction.y), 0.f, float(tracks - 1 + (fraction.y > 0))));
    }
    std::size_t scrub(ui::Point p, std::size_t start, std::size_t end) const {
        auto x = portrait ? p.y - slider.y : p.x - slider.x, length = portrait ? slider.h : slider.w;
        return start +
               std::size_t(std::round(std::clamp((x - 5) / std::max(1.f, length - 10), 0.f, 1.f) * (end - start)));
    }
};
// Leave room for the entire label, including a line box on high DPI displays.
// A narrow frame may borrow its own holds but never a neighboring key or gap.
float label_units(std::string_view text) {
    float units = 0;
    for (const unsigned char ch : text) {
        if ((ch & 0xc0) == 0x80)
            continue;
        units += ch >= '0' && ch <= '9' ? .68f : 1.08f;
    }
    return units;
}
float label_size(Box box, float units) {
    return std::min({12.f, (box.w - 1.25f) / std::max(.1f, units), box.h / 1.42f});
}
struct HoldLabel {
    Box bounds;
    std::string text;
    Color ink, fill;
    float size;
};
// Clip the two diagonals in the coordinate space of the whole hold. Using
// the visible rectangle as the endpoints would slide the X while panning.
void paint_gap(ui::Painter& p, Box full, Box visible, bool portrait, bool dark) {
    const float pixel = 1.f / p.scale();
    full = p.pixel_bounds(full);
    full.w -= pixel;
    full.h -= pixel;
    auto piece = full.clipped(visible);
    if (piece.empty() || full.w <= 0 || full.h <= 0)
        return;
    p.box(piece, Color::rgb(dark ? 0x181c24 : 0xd6dee9, p.has_material() ? .29f : 1.f));
    auto ink = Color::rgb(dark ? 0x4c5564 : 0x9daec1);
    auto d = full.inset(std::min(3.f, std::min(full.w, full.h) * .15f));
    auto r = d.clipped(visible);
    if (r.empty())
        return;
    if (portrait) {
        const auto top = (r.y - d.y) / d.h, bottom = (r.y + r.h - d.y) / d.h;
        for (int i = 0; i < 2; ++i)
            p.line({d.x + d.w * (i ? top : 1 - top), r.y}, {d.x + d.w * (i ? bottom : 1 - bottom), r.y + r.h}, ink, 1);
    } else {
        const auto left = (r.x - d.x) / d.w, right = (r.x + r.w - d.x) / d.w;
        for (int i = 0; i < 2; ++i)
            p.line({r.x, d.y + d.h * (i ? left : 1 - left)}, {r.x + r.w, d.y + d.h * (i ? right : 1 - right)}, ink, 1);
    }
}
void set_scroll(double index, std::size_t count, std::size_t shown, std::size_t& page, float& fraction) {
    if (!std::isfinite(index))
        return;
    index = std::clamp(index, 0., double(count - shown));
    page = std::size_t(index);
    fraction = float(index - double(page));
}
std::size_t follow(std::size_t index, std::size_t page, std::size_t span, std::size_t count) {
    if (index < page)
        page = index;
    else if (index - page >= span)
        page = index - span + 1;
    return std::min(page, count > span ? count - span : 0);
}
}  // namespace
void App::pick_range(bool first, std::size_t f) {
    if (!project.sheet() || f >= std::size_t(project.sheet()->data().general.frame_count))
        return;
    manual_range();
    if (motion)
        motion_stop();
    if (first) {
        range_begin = f;
        range_end = std::max(f, range_end);
    } else {
        range_end = f;
        range_begin = std::min(f, range_begin);
    }
    message(tr("shortcuts.playback_range") + std::to_string(range_begin + 1) + " – " + std::to_string(range_end + 1));
    rebuild = true;
}
void App::timeline_action(std::string_view action, std::size_t row, std::size_t f) {
    if (!timing_edit && (action == "new" || action == "assign" || action == "blank" || action == "draft" ||
                         action == "draft.remove" || action == "draft.show" || action == "quickDraft")) {
        message(tr("timeline.editHint"));
        return;
    }
    if (action == "quickDraft") {
        quick_draft(f);
        return;
    }
    if (!project.sheet() || row >= project.timeline_tracks() ||
        f >= std::size_t(project.sheet()->data().general.frame_count))
        return;
    const auto count = layers(project.sheet()->data(), bank).size();
    if (action == "assign") {
        assign_film(row, f);
        return;
    }
    if (action == "cancelExposure") {
        if (timing_edit)
            cancel_exposure(bank, row, f);
        return;
    }
    if (action == "tracks") {
        auto owner = panels.control(active_timeline, TimeStart);
        if (owner && scene().contains(*owner))
            timing_menu(*owner, last_pointer.value_or(ui::Point{}), row, f);
        return;
    }
    if (action == "single") {
        toggle_single_stage();
        return;
    }
    if (action == "bindings") {
        show_versions((row < count ? project.resolve(bank, row, f) : project.displayed(bank, row, f)).value_or(0));
        return;
    }
    if (action == "trackRole" && row < count) {
        assign_track_role(project.film_track(bank, row));
        return;
    }
    if (action == "supervisor" || action == "chief") {
        assign_version_at({bank, row, f}, action == "chief" ? FilmStage::Chief : FilmStage::Supervisor);
        return;
    }
    if (action == "lock" || action == "board" || action == "edit" || action == "draft" || action == "draft.remove" ||
        action == "draft.show" || action == "blank") {
        if (motion || gesture || cut.job.valid() || xview.adding.valid())
            return;
        try {
            if (action == "board")
                project.lock_sheet(!project.sheet_locked());
            else if (action == "edit")
                set_timeline_edit(!timing_edit);
            else if (action == "lock")
                project.lock_track(bank, row, !project.track_locked(bank, row));
            else if (action == "draft") {
                std::string label;
                unsigned i = 0;
                do {
                    label = tr("timing.draftNameLabel") + " " + std::to_string(++i);
                } while (std::ranges::any_of(project.draft_tracks(), [&](auto& d) { return d.name == label; }));
                const auto added = project.add_draft(label);
                for (auto& [_, v] : panels.layout.panels)
                    if (v.kind == Panel::Timing) {
                        v.manual_page = true;
                        v.track_page = added + 1 > v.visible_tracks ? added + 1 - v.visible_tracks : 0;
                    }
                solo_track = false;
                message(tr("timing.newDraft"));
            } else if (action == "draft.remove" && row >= count) {
                project.remove_draft(row);
                draft_row.reset();
                timeline_selection.clear();
                timeline_anchor.reset();
                seek(frame);
            } else if (action == "draft.show" && row >= count)
                project.show_draft(row, !project.draft_tracks()[row - count].visible);
            else if (action == "blank") {
                project.mark_blank(bank, row, f);
                timeline_selection = {{row, f}};
                timeline_anchor = TimelineCell{row, f};
                seek_timeline(row, f);
                message(tr("timing.blankSet"));
            }
            clear_exposures();
            composition.clear();
            rebuild = true;
        } catch (const std::exception& e) {
            message(tr(e.what()));
        }
        return;
    }
    if (action == "in" || action == "out") {
        pick_range(action == "in", f);
    } else if (action == "new") {
        if (row >= count || project.track_locked(bank, row))
            return;
        if (busy()) {
            message(tr("app.wait_for_background_saves_to_finish"));
            return;
        }
        if (motion)
            motion_stop();
        timeline_selection = {{row, f}};
        track = row;
        auto before = std::exchange(suppress_mapping, true);
        seek(f);
        suppress_mapping = before;
        cut_page(CutPage::Add);
    } else if (action == "done") {
        if (!timeline_selection.contains({row, f}))
            timeline_selection = {{row, f}};
        mark_complete();
    } else if (action == "media")
        open_media();
}
void App::timeline_menu(Id view, Id owner, const ui::Event& e, std::size_t row, std::size_t f) {
    active_timeline = view;
    timeline_focus = true;
    if (panels.layout.liquid && e.device == ui::Device::Touch) {
        timeline_point = {row, f};
        show_ring(0, e.position, RingKind::Timing);
        return;
    }
    auto number = "  ·  " + std::to_string(f + 1);
    std::vector<ui::MenuItem> items{
        {tr("key_manager.set_playback_start") + number, "in", keys.key_for("STUDIO_SELECTION_IN")},
        {tr("key_manager.set_playback_end") + number, "out", keys.key_for("STUDIO_SELECTION_OUT")},
        {tr("timeline.new_here") + number, "new", "",
         timing_edit && !busy() && row < layers(project.sheet()->data(), bank).size() &&
             !project.track_locked(bank, row)},
        {tr("timing.assign") + number, "assign", "", can_assign_film(row)},
        {tr("timing.blank") + number, "blank", "", timing_edit && !motion && !project.track_locked(bank, row)},
        cancel_exposure_item(bank, row, f, true),
        {tr("timing.draft"), "draft", "", timing_edit && !motion && !project.sheet_locked()},
        {tr("timing.lockTrack"), "lock", "", !motion && !project.sheet_locked(), project.track_locked(bank, row)},
        {tr("timing.lockSheet"), "board", "", !motion, project.sheet_locked()},
        {tr("versions.title"), "bindings"},
        {tr("work.toggle_tip"), "done", "", bank == ScoreBank::Derived && !motion && !busy()},
        {tr("media.title"), "media"}};
    if (row < layers(project.sheet()->data(), bank).size() && project.resolve(bank, row, f)) {
        items.push_back(
            {tr("versions.addSupervisor"), "supervisor", {}, !motion && !playing && !revisions.inserting.valid()});
        items.push_back({tr("versions.addChief"), "chief", {}, !motion && !playing && !revisions.inserting.valid()});
    }
    if (row < layers(project.sheet()->data(), bank).size())
        items.push_back({tr("roles.assign"), "trackRole", {}, !motion});
    scene().context_menu(owner, e.position, std::move(items), [this, row, f, serial = project_serial](auto key) {
        if (serial == project_serial)
            timeline_action(key, row, f);
    });
}
std::size_t App::visual_tracks() const {
    return project.sheet() ? stage_listing().lines.size() : 0;
}
std::size_t App::visual_row(ScoreBank which, std::size_t row) const {
    auto& list = stage_listing();
    if (auto it = list.slots.find({which, row}); it != list.slots.end())
        return it->second;
    auto n = list.tree.track(which, row);
    while (n && n->parent) {
        auto group = std::ranges::find(list.lines, n->parent, &StageLine::id);
        if (group != list.lines.end())
            return std::size_t(group - list.lines.begin());
        n = list.tree.find(n->parent);
    }
    return 0;
}
MotionTrack App::logical_row(std::size_t visible) const {
    auto& rows = stage_listing().lines;
    if (visible < rows.size() && rows[visible].kind == StageKind::Artwork)
        return rows[visible].track;
    return {bank, timeline_row()};
}
void App::focus_bank(ScoreBank next, std::size_t row) {
    if (bank == next || motion || gesture || !project.sheet())
        return;
    bank = next;
    timeline_selection.clear();
    timeline_anchor.reset();
    const auto before = std::exchange(suppress_mapping, true);
    seek_timeline(row, frame);
    suppress_mapping = before;
    rebuild = true;
}
void App::show_banks(ScoreBank next, bool both) {
    if (!project.sheet() || gesture || motion || opening.valid())
        return;
    grid_drag.reset();
    track_popover.reset();
    timeline_selection.clear();
    timeline_anchor.reset();
    auto& state = stage_display[project.current_timeline()];
    state.filter(timing_edit).reset();
    if (!timing_edit) {
        state.pager_eyes.clear();
        state.last_opened.reset();
    }
    reset_stage_display();
    both_banks = both;
    if (both) {
        solo_track = false;
        preferences_.all_tracks = true;
    }
    focus_bank(next, track);
    for (auto& [_, panel] : panels.layout.panels)
        if (panel.kind == Panel::Timing) {
            panel.manual_page = false;
            panel.pan.y = 0;
            panel.track_page = 0;
        }
    if (!both_banks) {
        clear_exposures();
        preloaded_at.reset();
    }
    if (!timing_options)
        home.remember_drawing(*this);
    invalidate_tracks(false);
    rebuild = true;
}
void App::bank_menu(Id id, ui::Point where) {
    if (motion || !project.sheet())
        return;
    select_stage(id, where);
}
void App::timeline_zoom_changed(Id view, std::size_t count) {
    auto& v = panels.layout.panels.at(view);
    v.shown = count;
    v.manual_page = true;
    active_timeline = view;
    panels.changed = rebuild = true;
    // A slider owns pointer capture until release. Rebuilding the entire
    // scene would destroy that capture. Repaint the dependent canvases now.
    auto& s = scene();
    for (auto local : {Id(TimeStart), Id(20703)})
        if (auto id = panels.control(view, local); id && s.contains(*id))
            s.invalidate(*id);
    const auto total = project.sheet()->data().general.frame_count;
    auto update = [&](Id slider, Id field) {
        if (field && s.contains(field))
            s.set_text(field, std::to_string(count));
        if (total > 1 && slider && s.contains(slider) && s.captured() != slider)
            s.set_value(slider, 1 - std::log(double(count)) / std::log(double(total)));
    };
    update(panels.control(view, 20740).value_or(0), panels.control(view, 20741).value_or(0));
    if (timing_options && timing_view == view)
        update(20750, 20751);
}
void App::timeline_span(Id view, std::size_t count) {
    if (!project.sheet() || !panels.layout.panels.contains(view))
        return;
    auto& v = panels.layout.panels.at(view);
    auto total = std::size_t(project.sheet()->data().general.frame_count);
    if (!total)
        return;
    count = std::clamp<std::size_t>(count, 1, total);
    const double center = double(motion ? motion_frame : frame) + .5;
    v.frame_span = count;
    set_scroll(center - .5 * double(count), total, count, v.page, v.pan.x);
    timeline_zoom_changed(view, count);
}
bool App::touch_timeline(const ui::TouchGesture& event) {
    using enum ui::Input;
    if (event.phase == Down) {
        timeline_touch.reset();
        if (!project.sheet() || event.start.size() != 2 || scene().modal() || scene().popup())
            return false;
        auto first = scene().hit(event.start[0], event.surface);
        if (!first || scene().hit(event.start[1], event.surface) != first)
            return false;
        for (auto& [id, v] : panels.layout.panels) {
            if (v.kind != Panel::Timing || panels.control(id, TimeStart) != first)
                continue;
            auto b = scene().bounds(first);
            auto g = Grid(b, v, project.sheet()->data().general.frame_count, 1, appearance.timeline_size);
            auto from = event.start[0], to = event.start[1];
            auto center =
                v.vertical ? (from.y + to.y) * .5f - b.y - g.cells.y : (from.x + to.x) * .5f - b.x - g.cells.x;
            if (g.frame_step <= 0)
                return false;
            timeline_touch = TimelineTouch{id, v.page + v.pan.x + center / g.frame_step, double(g.frames)};
            grid_drag.reset();
            liquid.navigation.reset();
            liquid.suppress_touch_tap = true;
            active_timeline = id;
            return true;
        }
    }
    if (!timeline_touch)
        return false;
    auto hand = *timeline_touch;
    if (event.phase == Cancel || event.phase == Up || event.current.size() != 2 || !project.sheet()) {
        timeline_touch.reset();
        return true;
    }
    auto target = panels.control(hand.view, TimeStart);
    if (!target || !scene().contains(*target)) {
        timeline_touch.reset();
        return true;
    }
    auto& v = panels.layout.panels.at(hand.view);
    auto b = scene().bounds(*target);
    auto total = std::size_t(project.sheet()->data().general.frame_count);
    auto g = Grid(b, v, total, 1, appearance.timeline_size);
    auto size = [](auto s) { return std::max(1.f, std::hypot(s[0].x - s[1].x, s[0].y - s[1].y)); };
    const auto count =
        std::size_t(std::clamp(std::round(hand.span * size(event.start) / size(event.current)), 1., double(total)));
    auto a = event.current[0], c = event.current[1];
    auto length = v.vertical ? g.cells.h : g.cells.w;
    float center = v.vertical ? (a.y + c.y) * .5f - b.y - g.cells.y : (a.x + c.x) * .5f - b.x - g.cells.x;
    if (length > 0) {
        v.frame_span = count;
        set_scroll(hand.start - center * count / length, total, count, v.page, v.pan.x);
        timeline_zoom_changed(hand.view, count);
    }
    return true;
}
void App::timeline_controls(Id view, Id parent, Box b) {
    auto& v = panels.layout.panels.at(view);
    auto total = std::size_t(project.sheet()->data().general.frame_count);
    auto shown = std::clamp(v.shown, std::size_t(1), total);
    const Id base = parent == PanelScroll ? 20740 : 20750;
    glass_toggle(
        base + 2, parent, {b.x, b.y, 46, b.h}, tr("timeline.visible"), v.play_visible,
        [this, view] { play_visible_range(view, !panels.layout.panels.at(view).play_visible); }, true,
        tr("timeline.visible_tip"), view, Glyph::ReelSize);
    if (b.w < 107)
        return;
    Widget field{base + 1, parent, Kind::TextField, {b.x + b.w - 47, b.y, 47, b.h}, 0, std::to_string(shown)};
    field.tip = field.accessible_name = tr("timeline.span");
    field.on_event = [this, view](auto& s, Id id, const auto& e) {
        if (!(e.type == ui::Input::KeyDown && e.key == ui::Key::Return) && e.type != ui::Input::Blur)
            return;
        if (!s.contains(id) || !panels.layout.panels.contains(view))
            return;
        auto& panel = panels.layout.panels.at(view);
        const auto text = s.get(id).text;
        std::size_t count{};
        auto [end, err] = std::from_chars(text.data(), text.data() + text.size(), count);
        if (err == std::errc{} && end == text.data() + text.size() && count) {
            if (count != panel.shown)
                timeline_span(view, count);
        } else
            s.set_text(id, std::to_string(panel.shown));
    };
    put(field);
    if (b.w < 141 || total == 1)
        return;
    Widget scale{base, parent, Kind::Slider, {b.x + 49, b.y, b.w - 100, b.h}};
    scale.tip = scale.accessible_name = tr("timeline.zoom");
    scale.value = 1 - std::log(double(shown)) / std::log(double(total));
    scale.on_event = [this, view, total](auto& s, Id id, const auto& e) {
        if (e.type != ui::Input::Change)
            return;
        auto count = std::size_t(std::lround(std::pow(double(total), 1 - s.get(id).value)));
        timeline_span(view, count);
    };
    put(std::move(scale));
}
void App::seek_grid(std::size_t next, bool final) {
    if (motion)
        motion_stop();
    if (next == frame && !unbound && !final)
        return;
    playing = false;
    auto before = std::exchange(suppress_mapping, !final);
    try {
        if (draft_row)
            seek_timeline(timeline_row(), next);
        else
            seek(next);
    } catch (...) {
        suppress_mapping = before;
        throw;
    }
    suppress_mapping = before;
    redraw(Timeline);
    redraw(Film);
}
bool App::panel_hand(unsigned mask) const {
    const auto& app = *this;
    unsigned layer = 0;
    if (app.project.active_id() && app.project.active().document->data.active_plane()) {
        const auto& data = app.project.active().document->data;
        layer = data.layers.at(data.current_layer).family;
    }
    auto tool = app.options.tool;
    const auto* rule = app.keys.resolve(tool_tag(tool), layer, mask, app.keys.current(tool));
    if (rule) {
        if (auto alt = native_tool(rule->action))
            return app.keys.target(*alt, rule->target) == Tool::Hand;
        if (rule->action == Disable)
            return false;
    }
    return app.keys.target(tool) == Tool::Hand;
}
namespace {
struct TrimHit {
    TimelineEdge edge;
    std::size_t frame;
};
std::optional<TrimHit> trim_hit(App& app, const Grid& grid, const PanelView& view, ui::Point pt, ui::Device device,
                                unsigned mask, std::size_t row, std::size_t frame) {
    if (row >= app.stage_listing().lines.size() || app.stage_listing().lines[row].kind != StageKind::Artwork)
        return {};
    const auto [which, logical] = app.logical_row(row);
    if (!app.timing_edit || app.motion || app.playing || grid.frame_step < 4 ||
        (mask & (app.keys.clone_mask | app.keys.select_mask | app.keys.range_mask)) ||
        app.project.track_locked(which, logical))
        return {};
    const auto cell = grid.cell(frame - view.page, row - view.track_page, view.pan);
    const auto at = grid.portrait ? pt.y - cell.y : pt.x - cell.x;
    const auto reach = device == ui::Device::Touch ? 11.f : 6.f;
    if (at > reach && at < grid.frame_step - reach)
        return {};
    auto span = app.project.timeline_span(which, {logical, frame});
    if (!span)
        return {};
    const auto extent = grid.frame_step * span->count;
    if (extent < 8)
        return {};
    const auto handle = std::min(extent * .25f, grid.frame_step < 8 ? reach : std::min(reach, grid.frame_step * .4f));
    const auto along = (frame - span->source.second) * grid.frame_step + at;
    if (along <= handle)
        return TrimHit{TimelineEdge::First, span->source.second};
    if (extent - along <= handle)
        return TrimHit{TimelineEdge::Last, span->source.second + span->count - 1};
    return {};
}
void preview_drop(App& app, App::GridDrag& g, const Grid& grid, const PanelView& view) {
    g.preview.reset();
    g.problem.clear();
    if (!grid.cells.contains(g.pointer))
        return;
    const auto count = std::size_t(app.project.sheet()->data().general.frame_count);
    const auto rows = app.visual_tracks();
    if (!rows || !count)
        return;
    auto to = std::min(rows - 1, view.track_page + grid.row_at(g.pointer, view.pan));
    if (app.stage_listing().lines.at(to).kind != StageKind::Artwork)
        return;
    const auto [destination, logical] = app.logical_row(to);
    g.target = {logical, std::min(count - 1, view.page + grid.frame_at(g.pointer, view.pan))};
    if (!g.edge && destination != g.bank) {
        g.problem = "timeline.crossBank";
        return;
    }
    try {
        if (g.edge) {
            if (g.bank != app.bank || g.sheet_revision != app.project.sheet()->content_revision() ||
                g.mapping_revision != app.project.mapping_revision() ||
                g.timing_revision != app.project.timing_revision())
                throw std::invalid_argument("timing.stale");
            const auto delta = grid.portrait ? g.pointer.y - g.start.y : g.pointer.x - g.start.x;
            const auto f =
                double(g.edge_frame) + delta / grid.frame_step + (double(view.page) - g.page) + view.pan.x - g.offset.x;
            g.target = {g.track, std::size_t(std::clamp(std::round(f), 0., double(count - 1)))};
            g.preview = app.project.plan_resize(app.bank, {g.track, g.frame}, *g.edge, g.target.second);
        } else
            g.preview =
                app.project.plan_move(app.bank, app.timeline_selection, {g.track, g.frame}, g.target, g.copy_on_drop);
    } catch (const std::exception& error) {
        g.problem = error.what();
    }
}
float edge_speed(float at, float length, float pitch, float rate) {
    const auto zone = std::min({18.f, pitch * .36f, length * .25f});
    if (zone <= 0 || at < 0 || at > length)
        return 0;
    return rate * (std::max(0.f, 1 - (length - at) / zone) - std::max(0.f, 1 - at / zone));
}
}  // namespace
std::optional<ui::Axis> App::timeline_resize_direction(const ResizeHover& h) {
    if (!project.sheet() || !panels.layout.panels.contains(h.view) || panels.control(h.view, TimeStart) != h.control)
        return {};
    const auto total = std::size_t(project.sheet()->data().general.frame_count), rows = visual_tracks();
    if (!total || !rows)
        return {};
    auto bounds = scene().bounds(h.control);
    const auto& state = panels.layout.panels.at(h.view);
    const Grid grid(bounds, state, total, solo_track ? 1 : rows, appearance.timeline_size);
    const ui::Point pt{h.at.x - bounds.x, h.at.y - bounds.y};
    if (grid.cells.empty() || !grid.cells.contains(pt))
        return {};
    const auto mask = surface_modifiers(h.modifiers);
    if (panel_hand(mask))
        return {};
    const auto row = std::min(rows - 1, state.track_page + grid.row_at(pt, state.pan));
    const auto f = std::min(total - 1, state.page + grid.frame_at(pt, state.pan));
    if (!trim_hit(*this, grid, state, pt, h.device, mask, row, f))
        return {};
    return grid.portrait ? ui::Axis::Vertical : ui::Axis::Horizontal;
}
namespace {
struct RowTargets {
    Box up, root;
    RowTargets(const Grid& grid, const App::RowDrag& drag) {
        // These live over the exposure cells, never over a track header.
        // A user can leave a deep tree without first scrolling to its parent.
        if (drag.transfer.common_parent == 0 || grid.cells.w < 58 || grid.cells.h < 25)
            return;
        const auto& b = grid.cells;
        const bool pair = drag.transfer.common_parent && b.w >= 128;
        const float width = std::min(100.f, (b.w - 12) / (pair ? 2.f : 1.f));
        const float h = std::min(34.f, b.h - 4);
        root = {b.x + b.w - width - 4, b.y + b.h - h - 2, width, h};
        if (pair)
            up = {root.x - width - 4, root.y, width, h};
    }
};
StageDrop row_target(const App& app, const App::RowDrag& drag, const Grid& grid, const PanelView& panel) {
    const auto& list = app.stage_listing();
    const auto& rows = list.lines;
    const auto point = drag.pointer;
    const auto& move = drag.transfer;
    if (rows.empty() || move.items.empty())
        return {};
    RowTargets zones(grid, drag);
    StageDrop drop;
    if (!zones.up.empty() && zones.up.contains(point)) {
        const auto* owner = list.tree.find(*move.common_parent);
        if (!owner)
            return {};
        drop = {StageDrop::Up, owner->parent, owner->id};
    } else if ((!zones.root.empty() && zones.root.contains(point)) ||
               (move.common_parent != 0 &&
                Box{grid.ruler.x == 0 ? 0.f
                    : grid.portrait   ? grid.ruler.x
                                      : 0.f,
                    0, grid.portrait ? grid.ruler.w : grid.rows.w, grid.portrait ? grid.rows.h : grid.ruler.h}
                    .contains(point))) {
        drop.kind = StageDrop::Root;
    } else {
        if (!grid.rows.contains(point) && !grid.cells.contains(point))
            return {};
        const float across = grid.portrait ? point.x - grid.rows.x : point.y - grid.rows.y;
        const float position = across / grid.track_step + panel.pan.y;
        auto index = panel.track_page + std::size_t(std::max(0.f, std::floor(position)));
        if (index >= rows.size()) {
            if (move.common_parent == 0)
                return {};
            drop.kind = StageDrop::Root;
        } else {
            const auto* target = list.tree.find(rows[index].id);
            if (!target || std::ranges::find(move.items, target->id) != move.items.end())
                return {};
            const auto fraction = position - std::floor(position);
            if (target->group() && fraction >= .22f && fraction <= .78f) {
                drop = {StageDrop::Inside, target->id, 0, index};
            } else {
                // The middle of an ordinary label retains the familiar
                // move-past behavior. Its edges give an exact insertion gap.
                const bool after = fraction > .78f || (fraction >= .22f && index > drag.origin);
                auto gap = index;
                if (after) {
                    ++gap;
                    while (gap < rows.size() && (rows[gap].level > rows[index].level || rows[gap].id == target->id))
                        ++gap;
                } else
                    while (gap && rows[gap - 1].id == target->id)
                        --gap;
                drop = {after ? StageDrop::After : StageDrop::Before, target->parent, target->id, gap};
            }
        }
    }
    drop.problem = app.stage_target_problem(move, drop.parent);
    return drop;
}
void draw_row_target(App& app, ui::Painter& painter, Box box, const Grid& grid, const PanelView& v,
                     const App::RowDrag& drag) {
    const auto& drop = drag.drop;
    const auto c = ui::palette(app.scene().theme());
    auto layer = painter.clipped(box);
    const auto valid = drop.problem.empty();
    const auto tone = valid ? c.accent : Color::rgb(0xc33434);
    const auto place = [&](Box r) { return Box{box.x + r.x, box.y + r.y, r.w, r.h}; };
    auto chip = [&](Box local, const char* title, StageDrop::Kind type) {
        if (local.empty())
            return;
        const bool selected = drop.kind == type;
        auto r = place(local);
        layer.box(r, selected ? tone : c.elevated, 7, selected ? c.on_accent : c.accent, 1.5f);
        layer.text(r.inset(2), tr(title), selected ? (valid ? c.on_accent : Color::rgb(0xffffff)) : c.ink, 12,
                   Align::Center);
    };
    const RowTargets targets(grid, drag);
    if (drop.kind == StageDrop::Inside || drop.edge()) {
        auto lane = place(grid.cell(0, long(drop.marker) - long(v.track_page), v.pan));
        if (drop.kind == StageDrop::Inside) {
            auto span = grid.portrait ? Box{lane.x, box.y, lane.w, grid.cells.h + grid.cells.y}
                                      : Box{box.x, lane.y, box.w, lane.h};
            auto wash = tone;
            wash.a = .2f;
            layer.box(span.inset(1), wash, 5, tone, 2);
        } else if (grid.portrait) {
            auto x = std::clamp(lane.x, box.x + grid.rows.x, box.x + grid.rows.x + grid.rows.w);
            layer.line({x, box.y}, {x, box.y + box.h}, tone, 3);
        } else {
            auto y = std::clamp(lane.y, box.y + grid.rows.y, box.y + grid.rows.y + grid.rows.h);
            layer.line({box.x, y}, {box.x + box.w, y}, tone, 3);
        }
    }
    if (drop.kind != StageDrop::None) {
        const auto* parent = app.stage_listing().tree.find(drop.parent);
        const auto title = parent ? parent->title : tr("stage.root");
        const auto text =
            !valid ? tr(drop.problem)
            : drop.edge()
                ? (drag.transfer.common_parent == drop.parent ? tr("stage.sort") : tr("stage.insert") + " · " + title)
                : tr("stage.into") + " · " + title;
        auto tag = grid.portrait ? Box{grid.cells.x, grid.cells.y + 3, grid.cells.w, 23} : grid.ruler;
        tag.w = std::min(tag.w, 298.f);
        auto badge = place(tag);
        layer.box(badge, tone, 5);
        layer.text(badge.inset(2), text, valid ? c.on_accent : Color::rgb(0xffffff), 11, Align::Center);
    }
    chip(targets.up, "stage.up", StageDrop::Up);
    chip(targets.root, "stage.root", StageDrop::Root);
}
}  // namespace
void App::scroll_display_row(Clock::time_point now) {
    auto& g = *row_drag;
    if (!project.sheet() || g.project != project_serial || g.timeline != project.current_timeline() ||
        g.epoch != stage_epoch || g.timing != project.timing_revision() || g.media != project.media().revision() ||
        !scene().contains(g.control) || scene().captured() != g.control || !panels.layout.panels.contains(g.view)) {
        if (scene().contains(g.control))
            scene().invalidate(g.control);
        row_drag.reset();
        return;
    }
    if (!g.moved || g.drop.kind == StageDrop::Up || g.drop.kind == StageDrop::Root ||
        now - g.scroll < std::chrono::milliseconds(105))
        return;
    auto& panel = panels.layout.panels.at(g.view);
    auto rows = visual_tracks();
    Grid grid(scene().bounds(g.control), panel, project.sheet()->data().general.frame_count, rows,
              appearance.timeline_size);
    if (!rows || grid.cells.empty())
        return;
    auto delta = grid.portrait ? g.pointer.x - grid.rows.x : g.pointer.y - grid.rows.y;
    auto length = grid.portrait ? grid.rows.w : grid.rows.h;
    auto margin = std::min(12.f, grid.track_step * .33f);
    if (delta < margin && panel.track_page > 0)
        --panel.track_page;
    else if (delta > length - margin && panel.track_page + grid.tracks < rows)
        ++panel.track_page;
    else
        return;
    g.scroll = now;
    panel.pan.y = 0;
    panel.manual_page = true;
    g.drop = row_target(*this, g, grid, panel);
    scene().invalidate(g.control);
}
void App::scroll_playhead(Clock::time_point now) {
    if (row_drag)
        scroll_display_row(now);
    if (!grid_drag)
        return;
    const auto& drag = *grid_drag;
    if (!(drag.type == GridDrag::Ruler && drag.speed) &&
        !(drag.type == GridDrag::Cell && (drag.edge_velocity.x || drag.edge_velocity.y)))
        return;
    auto& g = *grid_drag;
    if (!project.sheet() || !scene().contains(g.control) || !panels.layout.panels.contains(g.view) ||
        scene().captured() != g.control) {
        grid_drag.reset();
        return;
    }
    auto& view = panels.layout.panels.at(g.view);
    const auto count = std::size_t(project.sheet()->data().general.frame_count);
    if (g.type == GridDrag::Cell) {
        if (!timing_edit || motion || now <= g.last_tick)
            return;
        const auto rows = visual_tracks();
        if (!rows || !count)
            return;
        Grid grid(scene().bounds(g.control), view, count, solo_track ? 1 : rows, appearance.timeline_size);
        if (grid.cells.empty())
            return;
        auto elapsed = std::min(.1, std::chrono::duration<double>(now - g.last_tick).count());
        g.last_tick = now;
        auto x = double(view.page) + view.pan.x, y = double(view.track_page) + view.pan.y;
        set_scroll(x + elapsed * g.edge_velocity.x, count, grid.frames, view.page, view.pan.x);
        if (!solo_track)
            set_scroll(y + elapsed * g.edge_velocity.y, rows, grid.tracks, view.track_page, view.pan.y);
        if (x == double(view.page) + view.pan.x && y == double(view.track_page) + view.pan.y)
            return;
        view.manual_page = true;
        preview_drop(*this, g, grid, view);
        scene().invalidate(g.control);
        return;
    }
    if (!view.shown || view.shown >= count || now <= g.last_tick)
        return;
    g.remainder += std::chrono::duration<double>(now - g.last_tick).count() * g.speed;
    g.last_tick = now;
    const double move = std::trunc(g.remainder);
    if (!move)
        return;
    g.remainder -= move;
    const auto first = motion ? playback_first() : 0, last = motion ? playback_last() : count - 1;
    const auto current = motion ? motion_frame : frame;
    auto next = std::size_t(std::clamp(double(current) + move, double(first), double(last)));
    if (current == next)
        return;
    g.page = view.page = follow(next, view.page, view.shown, count);
    view.manual_page = false;
    view.pan.x = 0;
    seek_grid(next, false);
    scene().invalidate(g.control);
}
bool App::timeline_drop(FilmDrop& drop, Id view, Id widget, ui::Point at) {
    if (!project.sheet() || motion)
        return false;
    const auto& v = panels.layout.panels.at(view);
    auto b = scene().bounds(widget);
    const auto& data = project.sheet()->data();
    auto rows = visual_tracks();
    auto length = std::size_t(data.general.frame_count);
    Grid grid({0, 0, b.w, b.h}, v, length, solo_track ? 1 : rows, appearance.timeline_size);
    ui::Point local{at.x - b.x, at.y - b.y};
    if (!grid.cells.contains(local))
        return false;
    auto f = grid.frame_at(local, v.pan), t = grid.row_at(local, v.pan);
    if (v.page + f >= length || v.track_page + t >= rows ||
        stage_listing().lines.at(v.track_page + t).kind != StageKind::Artwork)
        return false;
    auto cell = grid.cell(f, t, v.pan).clipped(grid.cells);
    if (!cell.contains(local))
        return false;
    cell.x += b.x;
    cell.y += b.y;
    drop.target = FilmDrop::TimelineCell;
    drop.view = view;
    drop.frame = v.page + f;
    std::tie(drop.bank, drop.track) = logical_row(v.track_page + t);
    drop.area = cell;
    return true;
}
void App::follow_playhead(PanelView& panel, std::size_t at, std::size_t count, std::size_t first, std::size_t last) {
    if (!count || !panel.shown || last < first || first >= count)
        return;
    last = std::min(count - 1, last);
    const auto visible = std::min(count, panel.shown);
    const auto shown = std::min(visible, last - first + 1);
    const double t = double(std::clamp(at, first, last) - first) / std::max<std::size_t>(1, last - first);
    panel.page = std::min(count - visible, first + std::size_t(std::llround(t * (last - first + 1 - shown))));
    panel.page = follow(std::min(at, count - 1), panel.page, visible, count);
    panel.pan.x = 0;
    panel.followed_frame = at;
}
void App::change_paper_color(unsigned rgb) {
    auto paper = project.clip_paper().value_or(ClipPaper{});
    for (int i = 0; i < 3; ++i)
        paper.color[i] = ((rgb >> (16 - 8 * i)) & 255u) * 0x01010101u;
    change_paper(paper);
}
void App::change_paper(std::optional<ClipPaper> page, bool record) {
    if (!project.sheet() || motion || gesture)
        return;
    auto before = project.clip_paper();
    if (!project.set_paper(page))
        return;
    if (record)
        edits.add(EditKind::Composition, {project_serial, 0, project.current_timeline()},
                  [before, page](App& a, bool redo) { a.change_paper(redo ? page : before, false); });
    // Ink and native drawing revisions are unchanged. Retire just the
    // display products that may have been matted against the old paper.
    for (auto& [id, entry] : cache) {
        entry.key = {};
        entry.updated_key = {};
        entry.updates.clear();
        entry.thumb.reset();
        entry.detail.reset();
        entry.sizes.clear();
        entry.hint.reset();
    }
    requested.clear();
    prepared.clear();
    preloaded_at.reset();
    composition.clear();
    assembled.reset();
    clear_exposures();
    paint_history.reset();
    visible_previews_dirty = true;
    refresh();
    scene().invalidate();
}
void App::time_grid(Box b) {
    if (b.w < 80 || b.h < 43)
        return;
    auto view = panels.building;
    auto& v = panels.layout.panels.at(view);
    const auto& data = project.sheet()->data();
    auto rows = visual_tracks();
    const std::size_t total = data.general.frame_count;
    if (!rows || !total)
        return;
    v.track_label = project.clip_file() || !project.media().tracks().empty() ||
                            std::ranges::any_of(stage_listing().tree.nodes, [](const auto& n) { return n.group(); })
                        ? 130.f
                        : 60.f;
    auto grid = Grid({0, 0, b.w, b.h}, v, total, solo_track ? 1 : rows, appearance.timeline_size);
    if (grid.cells.empty())
        return;
    const auto now = motion ? motion_frame : frame;
    v.shown = grid.frames;
    v.visible_tracks = grid.tracks;
    if (panels.layout.liquid && v.followed_frame != now &&
        (!grid_drag || grid_drag->view != view || grid_drag->type == GridDrag::Slider)) {
        const bool full = !motion && v.play_visible;
        follow_playhead(v, now, total, full ? 0 : playback_first(), full ? total - 1 : playback_last());
    } else if (!panels.layout.liquid)
        v.followed_frame.reset();
    if (!v.manual_page) {
        v.page = follow(now, v.page, grid.frames, total);
        auto focus = visual_row(bank, timeline_row());
        const auto& list = stage_listing().lines;
        if (auto id = stage_options().focused)
            if (auto at = std::ranges::find(list, id, &StageLine::id);
                at != list.end() && at->kind != StageKind::Artwork)
                focus = std::size_t(at - list.begin());
        v.track_page = follow(focus, v.track_page, grid.tracks, rows);
    }
    v.page = std::min(v.page, total - grid.frames);
    v.track_page = solo_track ? visual_row(bank, timeline_row()) : std::min(v.track_page, rows - grid.tracks);
    if (v.page == total - grid.frames || !v.manual_page)
        v.pan.x = 0;
    if (solo_track || v.track_page == rows - grid.tracks || !v.manual_page)
        v.pan.y = 0;
    Widget grid_widget{TimeStart, PanelScroll, Kind::Canvas, b};
    grid_widget.accepts_trackpad = true;
    grid_widget.context_menu = true;
    grid_widget.tip = tr("timeline.drag_ruler_or_scrubber_pan_with_the_hand");
    // While choosing a visible interval, the scrubber must still reach
    // frames outside the last manually saved in/out points.
    auto scrub_range = [this, total, view] {
        if (!motion && panels.layout.panels.at(view).play_visible)
            return std::pair{std::size_t{}, total - 1};
        return std::pair{playback_first(), playback_last()};
    };
    grid_widget.paint = [this, view, scrub_range](ui::Painter& p, Box box) {
        if (!project.sheet() || !panels.layout.panels.contains(view))
            return;
        const auto& v = panels.layout.panels.at(view);
        const auto& data = project.sheet()->data();
        const Grid grid(box, v, data.general.frame_count, solo_track ? 1 : visual_tracks(), appearance.timeline_size);
        if (grid.cells.empty())
            return;
        const auto [seek_first, seek_last] = scrub_range();
        const auto marks = !motion && v.play_visible ? viewport_range(view) : std::nullopt;
        const auto [marker_first, marker_last] = marks.value_or(std::pair{seek_first, seek_last});
        const auto current = motion ? motion_frame : frame;
        const auto c = ui::palette(scene().theme());
        const bool glass = p.has_material();
        const auto head = ui::Color::rgb(scene().theme() == ui::Theme::Dark ? 0x343943 : 0xe4e9f1, glass ? .32f : 1.f);
        auto red = Color::rgb(scene().theme() == ui::Theme::Dark ? 0xff7982 : 0xc42c3f);
        auto offset = [&](Box r) {
            r.x += box.x;
            r.y += box.y;
            return r;
        };
        auto bar = offset(grid.slider);
        // One shared material pass for the whole grid. Per-cell glass
        // would resample the backdrop thousands of times on a dense sheet.
        auto backdrop = c.background;
        if (glass)
            backdrop.a = .48f;
        p.control(box, backdrop, 5);
        p.box(offset(grid.ruler), head);
        p.box(offset(grid.rows), head);
        const auto pixel = 1.f / p.scale();
        auto cells = p.pixel_bounds(offset(grid.cells));
        if (!glass)
            p.box(cells, c.edge);
        auto separator = c.ink;
        separator.a = .21f;
        auto lights = project.references();
        const auto num_frames = grid.frames + (v.pan.x > 0);
        const auto num_tracks = grid.tracks + (v.pan.y > 0);
        auto row_head = p.clipped(offset(grid.rows));
        auto content = p.clipped(cells);
        auto ruler = p.clipped(offset(grid.ruler));
        const auto length = std::size_t(data.general.frame_count);
        std::vector<HoldLabel> expanded;
        for (std::size_t j = 0; j < num_tracks && v.track_page + j < visual_tracks(); ++j) {
            const auto line = v.track_page + j;
            const auto& stage = stage_listing().lines.at(line);
            auto lane = offset(grid.cell(0, j, v.pan));
            Box strip = grid.portrait ? Box{lane.x, cells.y, lane.w - pixel, cells.h}
                                      : Box{cells.x, lane.y, cells.w, lane.h - pixel};
            if (stage.kind != StageKind::Artwork) {
                Box label = grid.portrait ? Box{lane.x, box.y, lane.w - pixel, grid.rows.h - pixel}
                                          : Box{box.x, lane.y, grid.rows.w - pixel, lane.h - pixel};
                stage_line(row_head, stage, label, grid.portrait, stage_options().focused == stage.id);
                stage_marker(content, stage, strip, grid.portrait, v.page, num_frames, v.pan.x, grid.frame_step);
                continue;
            }
            const auto [which, row] = logical_row(line);
            const auto& tracks = layers(data, which);
            const bool focused = line == visual_row(bank, timeline_row());
            const auto* draft = row >= tracks.size() ? &project.draft_tracks()[row - tracks.size()] : nullptr;
            auto mark = [&](std::size_t f) -> unsigned {
                if (!draft)
                    return tracks[row].cells[f].marker & 15;
                auto at = draft->keys.find(f);
                return at == draft->keys.end() ? 0 : at->second ? 1 : 8;
            };
            auto bounds = grid.cell(0, j, v.pan);
            Box r = grid.portrait ? Box{bounds.x, 0, bounds.w - 1, grid.rows.h - 1}
                                  : Box{0, bounds.y, grid.rows.w - 1, bounds.h - 1};
            r = offset(r);
            if (focused || stage_options().selection.contains(stage.id))
                row_head.control(r, c.hover, 4, true);
            else if (draft)
                row_head.box(r, Color::rgb(0x598180, .2f), 3);
            std::string name;
            try {
                name = draft ? draft->name : decode_native_preference_text(tracks[row].name, project.encoding());
            } catch (const std::exception&) {
            }
            if (project.clip_file() && !stage.title.empty())
                name = stage.title;
            const bool shown = track_eye(stage);
            glyph(row_head, {r.x, r.y, 18, r.h}, shown ? Glyph::Eye : Glyph::EyeOff, shown ? c.ink : c.secondary, 14);
            r.x += 18;
            r.w -= 18;
            if (!grid.portrait && stage.level) {
                auto margin = std::min(stage.level * 8.f, r.w * .24f);
                row_head.box({r.x + margin - 2, r.y, 1, r.h}, c.edge);
                r.x += margin;
                r.w -= margin;
            }
            const bool locked = project.track_locked(which, row);
            auto lead = Box{r.x, r.y, 17, r.h};
            glyph(row_head, lead, locked ? Glyph::LayerLock : Glyph::More, locked ? Color::rgb(0xeea35b) : c.secondary,
                  13);
            r.x += 16;
            r.w -= 17;
            if (name.empty())
                name = std::to_string(row + 1);
            if (both_banks && !draft) {
                const bool key = which == ScoreBank::Primary;
                const auto tag = tr(key ? "timeline.keyTag" : "timeline.animationTag");
                row_head.text({r.x, r.y, 14, r.h}, tag, Color::rgb(key ? 0xdc9659 : 0x749fed), 10, Align::Center);
                r.x += 14;
                r.w -= 14;
            }
            if (!draft && !project.track_roles().empty()) {
                auto it = project.track_roles().find(project.film_track(which, row));
                if (it != project.track_roles().end()) {
                    const auto title = stage_title(it->second.stage);
                    const auto shade = Color::rgb(stage_color(it->second.stage));
                    if (r.h >= 24 && r.w >= label_units(title) * 9 + 2) {
                        row_head.text({r.x, r.y + r.h - 12, r.w, 12}, title, shade, 9, Align::Center);
                        r.h -= 12;
                    } else if (r.w >= label_units(name + " " + title) * 11 + 2)
                        name += " " + title;
                    else
                        row_head.box({r.x, r.y + r.h - 3, r.w, 2}, shade, 1);
                }
            }
            row_head.text(r, name, focused ? c.ink : draft ? c.accent : c.secondary, 11, Align::Center);
            auto first = v.page;
            while (first && !mark(first))
                --first;
            bool blank = (mark(first) & 7) == 0;
            // Round the two ends of a whole run, not every cell. A hold
            // crosses the separator even at fractional zoom or pan.
            std::optional<std::size_t> hold_start;
            Color hold_ink;
            auto finish_hold = [&](std::size_t end) {
                if (!hold_start)
                    return;
                auto run = offset(grid.segment(*hold_start, end - *hold_start, line, v));
                if (grid.portrait) {
                    run.x += (run.w - 1.f) * .5f;
                    run.w = 1;
                } else {
                    run.y += (run.h - 1.f) * .5f;
                    run.h = 1;
                }
                content.box(p.pixel_bounds(run), hold_ink);
                hold_start.reset();
            };
            for (std::size_t i = 0; i < num_frames && i + v.page < length; ++i) {
                const auto f = v.page + i;
                auto marker = mark(f);
                if (marker)
                    finish_hold(f);
                if (marker & 7)
                    blank = false;
                else if (marker & 8) {
                    blank = true;
                    first = f;
                }
                if (blank) {
                    auto left = first;
                    while (left && (mark(left) & 8)) {
                        auto prev = left - 1;
                        while (prev && !mark(prev))
                            --prev;
                        if (mark(prev) & 7)
                            break;
                        left = prev;
                    }
                    auto end = f + 1;
                    while (end < length && !(mark(end) & 7))
                        ++end;
                    paint_gap(content, offset(grid.segment(left, end - left, line, v)), cells, grid.portrait,
                              scene().theme() == ui::Theme::Dark);
                    for (auto k = f; k < end && k < v.page + num_frames; ++k) {
                        if (which == bank && timeline_selection.contains({row, k}))
                            content.box(offset(grid.cell(k - v.page, j, v.pan)).inset(1), Color::rgb(0x678fe2, .28f), 3,
                                        c.accent, 1);
                    }
                    i = end - v.page - 1;
                    continue;
                }
                auto r = offset(grid.cell(i, j, v.pan));
                // A single device-pixel separator belongs to the shared edge.
                // Never composite two independently rounded hairlines.
                auto area = p.pixel_bounds(r);
                area.w -= pixel;
                area.h -= pixel;
                const bool on = f == current && focused,
                           selected = which == bank && timeline_selection.contains({row, f});
                const bool held = !marker;
                const bool anchor = marker & 1;
                const auto* substitution = project.display_at(which, row, f);
                const bool alternate = substitution && substitution->stage != FilmStage::Animation;
                const auto tone = alternate ? Color::rgb(stage_color(substitution->stage)) : c.ink;
                const bool tinted = alternate && (substitution->stage == FilmStage::Supervisor ||
                                                  substitution->stage == FilmStage::Chief ||
                                                  substitution->stage == FilmStage::Direction);
                const auto text_ink = tinted ? Color::rgb(0x19212c) : selected ? c.on_accent : c.ink;
                auto fill = tinted ? tone : selected ? c.accent : held ? c.panel : c.elevated;
                if (glass) {
                    fill.a = tinted || selected ? .88f : held ? .2f : .39f;
                    if (!area.empty()) {
                        content.box({area.x + area.w, area.y, pixel, area.h}, separator);
                        content.box({area.x, area.y + area.h, area.w + pixel, pixel}, separator);
                    }
                }
                content.box(area, fill, pixel, on ? red : c.edge, on ? std::round(1.6f * p.scale()) * pixel : 0.f);
                if (alternate && area.w >= 5 && area.h >= 6) {
                    const auto border = on || selected ? 2.f : 1.f;
                    content.box(area.inset(border), Color::rgb(0, 0), 2, tinted ? Color::rgb(0x26364d, .86f) : tone,
                                std::max(pixel, 1.f));
                    if (selected)
                        content.box({area.x, area.y + area.h - 3, area.w, 3}, c.accent, 1);
                }
                if (anchor) {
                    content.box(p.pixel_bounds(grid.portrait ? Box{area.x, area.y, area.w, 1.8f}
                                                             : Box{area.x, area.y, 1.8f, area.h}),
                                selected ? c.on_accent
                                : on     ? red
                                         : c.secondary);
                }
                Box number = area;
                const bool last = f + 1 == length || (mark(f + 1) & 9);
                const bool can_resize = timing_edit && !motion && !playing && !locked &&
                                        (grid.frame_step >= 8 || (grid.frame_step >= 4 && !(anchor && last)));
                if (can_resize && (anchor || last) && (grid.frame_step >= 12 || on || selected)) {
                    const auto grip = selected ? c.on_accent : on ? red : c.secondary;
                    auto handle = [&](bool end) {
                        const auto pos = end ? grid.frame_step - 3.5f : 1.5f;
                        if (grid.portrait)
                            content.box({r.x + r.w * .3f, r.y + pos, r.w * .4f, 2}, grip, 1);
                        else
                            content.box({r.x + pos, r.y + r.h * .27f, 2, r.h * .46f}, grip, 1);
                    };
                    if (anchor)
                        handle(false);
                    if (last)
                        handle(true);
                }
                if (grid.portrait) {
                    number.y += anchor ? 3 : 0;
                    number.h -= (anchor ? 3 : 0) + (can_resize && last ? 3 : 0);
                } else {
                    number.x += anchor ? 3 : 0;
                    number.w -= (anchor ? 3 : 0) + (can_resize && last ? 3 : 0);
                }
                const auto before_thumbnail = number.x;
                if (anchor && preferences_.timeline_thumbnails && area.w >= 35 && area.h >= 18) {
                    if (auto source = project.displayed(which, row, f)) {
                        auto c = cache.find(*source);
                        if (c != cache.end() && c->second.thumb && project.current(c->second.key)) {
                            const auto width = std::min(area.w * .48f, area.h * 1.5f);
                            auto image =
                                preview_hint(*source, appearance.crop_timeline,
                                             unsigned(std::max(1.f, std::max(width, area.h) * content.scale())));
                            auto thumb =
                                fit({area.x + 3, area.y + 3, width - 3, area.h - 6}, image->width, image->height);
                            content.image(thumb, image);
                            number.x += width;
                            number.w -= width;
                        }
                    }
                }
                if (anchor && !lights.empty()) {
                    const auto target = draft ? std::optional{draft->at(f)} : project.displayed(which, row, f);
                    if (target && std::ranges::find(lights, *target, &Reference::id) != lights.end()) {
                        // Draw over the thumbnail, reserving number space when there is no image.
                        const auto side = std::min({13.f, area.w - 3, area.h - 3});
                        const auto x = area.x + (grid.portrait ? 1.f : 3.f);
                        const bool narrow = number.x == before_thumbnail && number.w < side + 10;
                        light_table_badge(content,
                                          {x, narrow ? area.y + 1 : area.y + (area.h - side) * .5f, side, side});
                        if (number.x == before_thumbnail && !narrow) {
                            number.x += side;
                            number.w -= side;
                        } else if (narrow && number.h > side + 9) {
                            number.y += side;
                            number.h -= side;
                        }
                    }
                }
                if (anchor && !draft && which == ScoreBank::Derived && area.w >= 34 && area.h >= 18 && !motion &&
                    (on || selected || alternate)) {
                    auto arrow = Box{area.x + area.w - 13, area.y + area.h - 13, 12, 12};
                    glyph(content, arrow, Glyph::Down, text_ink, 10);
                    if (number.w > 25)
                        number.w -= 8;
                }
                if (!held) {
                    auto value = draft ? project.drawing(draft->at(f)).number
                                       : exposure_marker(tracks[row].cells[f], project.encoding());
                    if (substitution) {
                        const auto& image = project.drawing(substitution->image);
                        if (!image.number.empty())
                            value = image.number;
                        else if (number.w >= 38)
                            value = stage_title(substitution->stage);
                    }
                    const auto units = label_units(value);
                    auto visible = number.clipped(cells);
                    auto size = label_size(visible, units);
                    if (size >= 9.f)
                        content.text(visible, value, text_ink, size, Align::Center);
                    else if (anchor) {
                        const auto visible_end = std::min(length, v.page + num_frames);
                        auto end = f + 1;
                        while (end < visible_end && !mark(end))
                            ++end;
                        if (end > f + 1) {
                            auto span = offset(grid.segment(f, end - f, line, v)).clipped(cells);
                            // Paint after the individual hold strokes and the playhead.
                            // Otherwise the following frames paint over their number.
                            size = label_size(span, units);
                            if (size >= 9.f) {
                                const auto w = units * size + 1.25f, h = size * 1.42f;
                                auto label = Box{span.x + (span.w - w) / 2, span.y + (span.h - h) / 2, w, h};
                                expanded.push_back({label, std::move(value), text_ink, fill, size});
                            }
                        }
                    }
                } else {
                    auto stroke = tinted ? text_ink : selected ? c.on_accent : c.secondary;
                    if (hold_start && hold_ink != stroke)
                        finish_hold(f);
                    if (!hold_start) {
                        hold_start = f;
                        hold_ink = stroke;
                    }
                }
                if (!draft && which == ScoreBank::Derived)
                    paint_completion(content, area, row, f, anchor);
            }
            finish_hold(std::min(length, v.page + num_frames));
            stage_marker(content, stage, strip, grid.portrait, v.page, num_frames, v.pan.x, grid.frame_step);
        }
        if (current >= v.page && current - v.page < num_frames) {
            auto active = offset(grid.cell(current - v.page, 0, v.pan));
            if (grid.portrait) {
                active.x = cells.x;
                active.w = cells.w;
            } else {
                active.y = cells.y;
                active.h = cells.h;
            }
            content.box(p.pixel_bounds(active), Color::rgb(0, 0), 1, red, 1);
        }
        for (const auto& label : expanded) {
            auto plate = label.fill;
            if (glass)
                plate.a = std::max(plate.a, .83f);
            content.box(label.bounds, plate, 2);
            content.text(label.bounds, label.text, label.ink, label.size, Align::Center);
        }
        if (grid_drag && grid_drag->view == view && grid_drag->moved && grid_drag->type == GridDrag::Cell) {
            const auto& drag = *grid_drag;
            if (drag.preview) {
                const auto color = drag.preview->overwrite ? Color::rgb(0xf59f57) : c.accent;
                auto tint = color;
                tint.a = .38f;
                for (auto& block : drag.preview->spans) {
                    auto r = offset(
                        grid.segment(block.target.second, block.count, visual_row(drag.bank, block.target.first), v));
                    if (!r.clipped(cells).empty()) {
                        content.box(r.inset(1), tint, 3, color, 1.5f);
                        auto text = drag.edge ? std::to_string(block.target.second + 1) + " – " +
                                                    std::to_string(block.target.second + block.count)
                                    : block.drawing
                                        ? (drag.preview->copy ? "+ " : "") + project.drawing(block.drawing).number
                                        : "";
                        auto visible = r.clipped(cells).inset(2);
                        auto size = label_size(visible, label_units(text));
                        if (!text.empty() && size >= 9)
                            content.text(visible, text, c.ink, size, Align::Center);
                    }
                }
            } else if (!drag.problem.empty()) {
                auto r = offset(grid.segment(drag.target.second, 1, visual_row(drag.bank, drag.target.first), v));
                content.box(r.inset(1), Color::rgb(0xff5566, .25f), 3, red, 2);
            }
        }
        const auto ticks = offset(grid.ruler);
        const auto tick_size = grid.portrait ? 16.f : std::to_string(length).size() * 7.6f + 3;
        const auto stride = std::max(1.f, std::ceil(tick_size / grid.frame_step));
        const auto every = v.all_ticks && stride <= 1 ? 1u : 6u * unsigned(std::ceil(stride / 6));
        std::array<std::vector<HoldLabel>, 3> captions;
        for (std::size_t n = 0; n < num_frames && n + v.page < std::size_t(data.general.frame_count); ++n) {
            const auto f = n + v.page;
            auto pos = grid.cell(n, 0, v.pan);
            Box r = offset(grid.portrait ? Box{grid.ruler.x, pos.y, grid.ruler.w, pos.h}
                                         : Box{pos.x, 0, pos.w, grid.ruler.h});
            bool at = f == current;
            bool edge = f == marker_first || f == marker_last;
            auto ink = at ? Color::rgb(0xffffff) : edge ? c.on_accent : c.secondary;
            if ((at || edge) && grid.frame_step >= 2)
                ruler.control(r.inset(.5f), at ? Color::rgb(0xc33b4b) : c.accent, 3, true);
            if (at || edge || f % every == 0) {
                auto label = r;
                if (grid.portrait) {
                    label.h = std::min(ticks.h, std::max(r.h, tick_size));
                    label.y =
                        std::clamp(r.y + (r.h - label.h) * .5f, ticks.y, ticks.y + std::max(0.f, ticks.h - label.h));
                } else {
                    label.w = std::min(ticks.w, std::max(r.w, tick_size));
                    label.x =
                        std::clamp(r.x + (r.w - label.w) * .5f, ticks.x, ticks.x + std::max(0.f, ticks.w - label.w));
                }
                auto value = digits(f + 1, 1);
                auto size = std::min(11.f, label_size(label, label_units(value)));
                if (size >= 9)
                    captions[at     ? 0
                             : edge ? 1
                                    : 2]
                        .push_back({label, std::move(value), ink,
                                    at     ? Color::rgb(0xc33b4b)
                                    : edge ? c.accent
                                           : head,
                                    size});
            } else {
                float d = f % 6 == 3 ? 11 : 6;
                ruler.box(p.pixel_bounds(grid.portrait ? Box{r.x + r.w - d, r.y + r.h / 2, d, 1}
                                                       : Box{r.x + r.w / 2, r.y + r.h - d, 1, d}),
                          ink);
            }
        }
        // Reserve the playhead and range labels first. Adjacent ticks can
        // then be suppressed without ever slicing a multi-digit frame number.
        std::map<float, float> occupied;
        for (const auto& group : captions)
            for (const auto& item : group) {
                const auto& b = item.bounds;
                const auto start = grid.portrait ? b.y : b.x, end = start + (grid.portrait ? b.h : b.w);
                auto next = occupied.lower_bound(start);
                if ((next != occupied.end() && next->first < end - .01f) ||
                    (next != occupied.begin() && std::prev(next)->second > start + .01f))
                    continue;
                occupied.emplace_hint(next, start, end);
                if (stride > 1)
                    ruler.box(b.inset(.25f), item.fill, 3);
                ruler.text(b, item.text, item.ink, item.size, Align::Center);
            }
        float fraction = float(std::clamp(current, seek_first, seek_last) - seek_first) /
                         std::max<std::size_t>(1, seek_last - seek_first);
        if (grid.portrait) {
            p.box({bar.x + 5, bar.y, 3, bar.h}, c.edge, 2);
            p.box({bar.x + 2, bar.y + fraction * (bar.h - 12), 9, 12}, c.accent, 4);
        } else {
            p.box({bar.x, bar.y + 5, bar.w, 3}, c.edge, 2);
            p.box({bar.x + fraction * (bar.w - 12), bar.y + 2, 12, 9}, c.accent, 4);
        }
        if (row_drag && row_drag->view == view && row_drag->moved)
            draw_row_target(*this, p, box, grid, v, *row_drag);
        auto bankBox =
            offset({grid.ruler.x == 0 ? 0.f
                    : grid.portrait   ? grid.ruler.x
                                      : 0.f,
                    0, grid.portrait ? grid.ruler.w : grid.rows.w, grid.portrait ? grid.rows.h : grid.ruler.h});
        const auto caption = tr(stage_filtered() || project.clip_file() ? "stage.show"
                                : both_banks                            ? "timeline.bothTag"
                                : bank == ScoreBank::Primary            ? "sheet_panels.key"
                                                                        : "sheet_panels.ib");
        if (preview_ordered() && !grid.portrait && !motion) {
            glyph(p, {bankBox.x + bankBox.w - 20, bankBox.y, 20, bankBox.h}, Glyph::Reset, c.accent, 14);
            bankBox.w -= 20;
        }
        p.text(bankBox, caption, both_banks ? c.accent : c.secondary, grid.portrait ? 10 : 11, Align::Center);
    };
    grid_widget.on_event = [this, view, total, rows, scrub_range](auto& s, Id id, const ui::Event& e) {
        resize_input(id, view, e);
        // Scene can deliver focus loss after removing the old widget.
        // Release the drag before looking up any of its layout geometry.
        if (e.type == ui::Input::Cancel || e.type == ui::Input::Blur) {
            if (row_drag && row_drag->control == id) {
                row_drag.reset();
                if (s.contains(id))
                    s.invalidate(id);
            }
            if (media_drag && media_drag->control == id)
                media_drag.reset();
            if (grid_drag && grid_drag->control == id) {
                grid_drag.reset();
                if (s.contains(id))
                    s.invalidate(id);
            }
            return;
        }
        if (!s.contains(id) || !panels.layout.panels.contains(view))
            return;
        const Grid grid(s.bounds(id), panels.layout.panels.at(view), total, solo_track ? 1 : rows,
                        appearance.timeline_size);
        if (grid.cells.empty())
            return;
        if (e.type == ui::Input::Context) {
            row_drag.reset();
            auto& v = panels.layout.panels.at(view);
            auto box = s.bounds(id);
            ui::Point pt{e.position.x - box.x, e.position.y - box.y};
            auto index = std::min(rows - 1, v.track_page + grid.row_at(pt, v.pan));
            if (grid.rows.contains(pt) ||
                (grid.cells.contains(pt) && stage_listing().lines.at(index).kind != StageKind::Artwork)) {
                focus_stage(index, id, e);
            } else if (grid.cells.contains(pt) || grid.ruler.contains(pt)) {
                auto f = std::min(total - 1, v.page + grid.frame_at(pt, v.pan));
                const auto [which, row] = grid.ruler.contains(pt)
                                              ? MotionTrack{bank, timeline_row()}
                                              : logical_row(std::min(rows - 1, v.track_page + grid.row_at(pt, v.pan)));
                if (grid.cells.contains(pt) && (bank != which || !timeline_selection.contains({row, f}))) {
                    focus_bank(which, row);
                    timeline_selection = {{row, f}};
                    timeline_anchor = TimelineCell{row, f};
                    // Context clicks select a cell without moving the playhead.
                    // Rebuilding the canvas here would dismiss its menu.
                    s.invalidate(id);
                }
                timeline_menu(view, id, e, row, f);
            } else if (!grid.slider.contains(pt))
                bank_menu(id, e.position);
            return;
        }
        if (e.type != ui::Input::Down && e.type != ui::Input::Up && e.type != ui::Input::Move &&
            e.type != ui::Input::Wheel && e.type != ui::Input::Pan && e.type != ui::Input::Magnify &&
            e.type != ui::Input::SmartMagnify)
            return;
        auto& v = panels.layout.panels.at(view);
        auto bounds = s.bounds(id);
        ui::Point pt{e.position.x - bounds.x, e.position.y - bounds.y};
        if (e.type == ui::Input::Down || e.type == ui::Input::Pan || e.type == ui::Input::Magnify ||
            e.type == ui::Input::Wheel) {
            active_timeline = view;
            timeline_focus = true;
        }
        auto pan_grid = [&](double x, double y) {
            set_scroll(x, total, grid.frames, v.page, v.pan.x);
            if (!solo_track)
                set_scroll(y, rows, grid.tracks, v.track_page, v.pan.y);
            v.manual_page = true;
            s.invalidate(id);
        };
        if (e.device == ui::Device::Trackpad && e.type == ui::Input::Pan) {
            if (preferences_.trackpad_pan)
                pan_grid(double(v.page) + v.pan.x - (grid.portrait ? e.wheel.y : e.wheel.x) / grid.frame_step,
                         double(v.track_page) + v.pan.y - (grid.portrait ? e.wheel.x : e.wheel.y) / grid.track_step);
            return;
        }
        if (e.type == ui::Input::Magnify || e.type == ui::Input::SmartMagnify) {
            if (!preferences_.trackpad_zoom || !std::isfinite(e.wheel.y))
                return;
            const auto along = std::max(0.f, grid.portrait ? pt.y - grid.cells.y : pt.x - grid.cells.x);
            const auto length = grid.portrait ? grid.cells.h : grid.cells.w;
            if (!(length > 0))
                return;
            auto anchor = double(v.page) + v.pan.x + along / grid.frame_step;
            if (e.type == ui::Input::SmartMagnify) {
                v.zoom = 1.;
                v.frame_span = 0;
            } else if (e.wheel.y > 0) {
                v.zoom = std::clamp(v.zoom * e.wheel.y, 1. / double(total), double(length));
                const auto span = v.frame_span ? double(v.frame_span) : double(grid.frames);
                v.frame_span = std::size_t(std::clamp(std::round(span / e.wheel.y), 1., double(total)));
            }
            auto updated = Grid({0, 0, bounds.w, bounds.h}, v, total, solo_track ? 1 : rows, appearance.timeline_size);
            set_scroll(anchor - along / updated.frame_step, total, updated.frames, v.page, v.pan.x);
            timeline_zoom_changed(view, updated.frames);
            return;
        }
        if (e.type == ui::Input::Wheel) {
            // Wheel deltas move the viewport. Keep both components of a
            // diagonal gesture and respect the actual orientation of the grid.
            double dx = e.wheel.x, dy = -e.wheel.y;
            if (!dx && (surface_modifiers(e.modifiers) & keys.track_scroll_mask))
                std::swap(dx, dy);
            pan_grid(double(v.page) + v.pan.x + (grid.portrait ? dy : dx),
                     double(v.track_page) + v.pan.y + (grid.portrait ? dx : dy));
            return;
        }
        // Capture navigation before dispatching to a row, lock button,
        // media clip, camera, ruler or scrubber. Keep ownership on release
        // even if Space was released first.
        const bool direct =
            e.device == ui::Device::Touch || e.device == ui::Device::Pen || e.device == ui::Device::Eraser;
        // Direct contacts on the narrow scrubber keep their destination
        // until release. A tap in a cel still seeks with Hand selected.
        // Explicit navigation chords and the middle button pan anywhere.
        const bool scrub =
            grid.slider.contains(pt) || (direct && grid.slider.inset(-4).contains(pt) &&
                                         (grid.portrait ? pt.y >= grid.slider.y : pt.x >= grid.slider.x));
        const auto modifiers = surface_modifiers(e.modifiers);
        const bool hand = panel_hand(modifiers);
        const bool direct_seek =
            (direct || e.clicks >= 2) && !modifiers && e.type == ui::Input::Down &&
            (scrub || grid.ruler.contains(pt) ||
             (grid.cells.contains(pt) &&
              stage_listing().lines.at(std::min(rows - 1, v.track_page + grid.row_at(pt, v.pan))).kind ==
                  StageKind::Artwork));
        if (e.type == ui::Input::Down) {
            // A new contact cannot inherit a drag from a grid that was
            // rebuilt, moved between surfaces or cancelled by the OS.
            grid_drag.reset();
            row_drag.reset();
            media_drag.reset();
        }
        if (e.type == ui::Input::Down && (e.button == 2 || (hand && !direct_seek))) {
            s.claim_drag();
            auto& pan = grid_drag.emplace(GridDrag{});
            pan.type = GridDrag::Hand;
            pan.view = view;
            pan.control = id;
            pan.start = pt;
            pan.page = v.page;
            pan.row = v.track_page;
            pan.offset = v.pan;
            return;
        }
        if (grid_drag && grid_drag->control == id && grid_drag->type == GridDrag::Hand) {
            if (e.type == ui::Input::Move || e.type == ui::Input::Up) {
                const auto& g = *grid_drag;
                const float dx = pt.x - g.start.x, dy = pt.y - g.start.y;
                if (g.moved || std::hypot(dx, dy) > ui::drag_threshold(e.device)) {
                    grid_drag->moved = true;
                    pan_grid(double(g.page) + g.offset.x - (grid.portrait ? dy : dx) / grid.frame_step,
                             double(g.row) + g.offset.y - (grid.portrait ? dx : dy) / grid.track_step);
                }
                if (e.type == ui::Input::Up)
                    grid_drag.reset();
            }
            return;
        }
        if (row_drag && row_drag->control == id && (e.type == ui::Input::Move || e.type == ui::Input::Up)) {
            auto& drag = *row_drag;
            if (drag.project != project_serial || drag.timeline != project.current_timeline() ||
                drag.epoch != stage_epoch || drag.timing != project.timing_revision() ||
                drag.media != project.media().revision() || motion || drag.origin >= stage_listing().lines.size() ||
                stage_listing().lines[drag.origin].id != drag.source) {
                row_drag.reset();
                s.invalidate(id);
                return;
            }
            drag.pointer = pt;
            if (!drag.moved && std::hypot(pt.x - drag.press.x, pt.y - drag.press.y) > ui::drag_threshold(e.device)) {
                drag.transfer = stage_transfer(drag.source);
                drag.moved = true;
                s.claim_drag();
            }
            if (drag.moved) {
                drag.drop = row_target(*this, drag, grid, v);
                s.invalidate(id);
            }
            if (e.type == ui::Input::Up) {
                auto done = std::move(*row_drag);
                row_drag.reset();
                if (done.moved) {
                    const auto& drop = done.drop;
                    if (!drop.problem.empty())
                        message(tr(drop.problem));
                    else if (drop.kind != StageDrop::None) {
                        const auto page = v.track_page;
                        move_stage_rows(done.transfer, drop.parent, drop.neighbor,
                                        drop.kind == StageDrop::After || drop.kind == StageDrop::Up);
                        const auto& lines = stage_listing().lines;
                        auto pos = std::ranges::find(lines, done.transfer.items.front(), &StageLine::id);
                        if (pos != lines.end()) {
                            auto& panel = panels.layout.panels.at(view);
                            panel.track_page = follow(std::size_t(pos - lines.begin()), page,
                                                      std::min(grid.tracks, lines.size()), lines.size());
                            panel.manual_page = true;
                            panel.pan.y = 0;
                        }
                    }
                } else if (!focus_stage(done.origin, id, e)) {
                    auto [which, row] = logical_row(done.origin);
                    focus_bank(which, row);
                    timeline_selection.clear();
                    seek_timeline(row, frame);
                }
                s.invalidate(id);
            }
            return;
        }
        if (media_drag && media_drag->control == id && (e.type == ui::Input::Move || e.type == ui::Input::Up)) {
            auto& drag = *media_drag;
            auto t = project.media().find(drag.id);
            if (!t || t->locked || motion) {
                media_drag.reset();
                return;
            }
            const auto along = grid.portrait ? pt.y : pt.x, across = grid.portrait ? pt.x : pt.y;
            const auto shift = along - drag.axis;
            if (!drag.moved && std::abs(across - drag.across) > std::max(ui::drag_threshold(e.device), std::abs(shift)))
                drag.scrolling = true;
            if (drag.scrolling) {
                pan_grid(double(v.page) + v.pan.x, double(drag.page) - (across - drag.across) / grid.track_step);
                if (e.type == ui::Input::Up)
                    media_drag.reset();
                return;
            }
            // Keep an unlocked drag provisional until release. Cancelling a
            // touch or opening a context menu cannot leave a slipped movie.
            if (std::abs(shift) > ui::drag_threshold(e.device) && std::abs(shift) / grid.frame_step >= .5f) {
                drag.moved = true;
                s.cancel_context_press();
            }
            if (drag.moved)
                drag.across = std::round(shift / grid.frame_step);
            s.invalidate(id);
            if (e.type == ui::Input::Up) {
                auto pending = *media_drag;
                media_drag.reset();
                if (!pending.moved) {
                    open_media(pending.id);
                    return;
                }
                auto c = *t;
                auto position =
                    int(std::clamp(double(pending.start) + pending.across, double(INT_MIN), double(INT_MAX)));
                if (pending.sound)
                    c.sound_start = position;
                else
                    c.start = position;
                if (project.media().update(std::move(c)))
                    media_change();
            }
            return;
        }
        if (e.type == ui::Input::Down) {
            const auto index = std::min(rows - 1, v.track_page + grid.row_at(pt, v.pan));
            const auto stage = stage_listing().lines.at(index);
            if (!grid.portrait && preview_ordered() && !motion && pt.y < grid.rows.y && pt.x >= grid.rows.w - 20 &&
                pt.x < grid.rows.w) {
                reset_display_order();
                return;
            }
            if (grid.rows.contains(pt)) {
                const float leading =
                    grid.portrait ? pt.x - grid.cell(0, long(index) - long(v.track_page), v.pan).x : pt.x - grid.rows.x;
                if (stage.id && stage.kind != StageKind::Video && leading < 18) {
                    timeline_eye(stage.id, e.modifiers | liquid.modifiers.held);
                    return;
                }
                if (stage.kind == StageKind::Video && !stage.audio && leading >= 23 && leading < 43) {
                    if (auto* t = project.media().find(stage.media); t && t->view == MediaView::Underlay) {
                        timeline_eye(stage.id, e.modifiers | liquid.modifiers.held);
                        return;
                    }
                }
                if (stage.kind == StageKind::Video && leading < 23) {
                    if (auto clip = project.media().find(stage.media); clip && !motion) {
                        media_selection = clip->id;
                        auto change = *clip;
                        change.locked = !change.locked;
                        if (project.media().update(std::move(change)))
                            media_change();
                    }
                    return;
                }
                const bool menu = stage.kind == StageKind::Artwork &&
                                  leading < 35 + (grid.portrait ? 0 : std::min(stage.level * 8.f, grid.rows.w * .24f));
                const auto mask = surface_modifiers(e.modifiers);
                if (stage.id && !menu && !solo_track && !motion && !gesture && !helper_drag && e.clicks < 2 &&
                    !(mask & (keys.select_mask | keys.range_mask)) &&
                    !(e.modifiers & (ui::Control | ui::Command | ui::Shift))) {
                    row_drag = RowDrag{id,
                                       view,
                                       project_serial,
                                       stage_epoch,
                                       project.current_timeline(),
                                       index,
                                       stage.id,
                                       pt,
                                       pt,
                                       false,
                                       Clock::now(),
                                       {},
                                       {},
                                       project.timing_revision(),
                                       project.media().revision()};
                    return;
                }
                if (focus_stage(index, id, e))
                    return;
                const auto [which, row] = stage.track;
                if (motion)
                    motion_stop();
                focus_bank(which, row);
                if (menu) {
                    timing_menu(id, e.position, row, frame);
                    return;
                }
                timeline_selection.clear();
                seek_timeline(row, frame);
                return;
            }
            if (!scrub && grid.cells.contains(pt) && stage.kind != StageKind::Artwork) {
                if (!stage.id) {
                    select_stage(id, e.position);
                    return;
                }
                auto& options = stage_display[project.current_timeline()];
                options.focused = stage.id;
                if (stage.kind == StageKind::Video) {
                    auto t = project.media().find(stage.media);
                    if (!t)
                        return;
                    media_selection = stage.media;
                    if (!timing_edit || motion || t->locked) {
                        if (e.clicks >= 2)
                            open_media(t->id);
                        else
                            seek_grid(std::min(total - 1, v.page + grid.frame_at(pt, v.pan)), true);
                    } else {
                        bool sound = stage.audio && t->sound_start.has_value();
                        media_drag = MediaDrag{id,
                                               t->id,
                                               sound,
                                               grid.portrait ? pt.y : pt.x,
                                               sound ? *t->sound_start : t->start,
                                               false,
                                               grid.portrait ? pt.x : pt.y,
                                               v.track_page};
                    }
                } else {
                    auto f = std::min(total - 1, v.page + grid.frame_at(pt, v.pan));
                    seek_grid(f, true);
                    if (e.clicks >= 2)
                        edit_stage(stage.id);
                }
                s.invalidate(id);
                return;
            }
            auto& g = grid_drag.emplace(GridDrag{});
            g.start = pt;
            g.twice = e.clicks >= 2;
            g.offset = v.pan;
            g.view = view;
            g.control = id;
            g.page = v.page;
            g.row = v.track_page;
            g.frame = std::min(total - 1, v.page + grid.frame_at(pt, v.pan));
            const auto line = std::min(rows - 1, v.track_page + grid.row_at(pt, v.pan));
            std::tie(g.bank, g.track) = logical_row(line);
            g.clone = bool(surface_modifiers(e.modifiers) & keys.clone_mask);
            g.multiple = bool(surface_modifiers(e.modifiers) & keys.select_mask);
            g.extend = bool(surface_modifiers(e.modifiers) & keys.range_mask);
            if (scrub || grid.ruler.contains(pt)) {
                g.type = scrub ? GridDrag::Slider : GridDrag::Ruler;
                s.claim_drag();
            } else if (grid.cells.contains(pt)) {
                const auto mask = surface_modifiers(e.modifiers);
                const bool selected = g.bank == bank && timeline_selection.contains({g.track, g.frame});
                g.type = (direct_seek && hand) || (!g.clone && e.device == ui::Device::Touch && !selected)
                             ? GridDrag::Pan
                             : GridDrag::Cell;
                if (g.type == GridDrag::Cell) {
                    focus_bank(g.bank, g.track);
                    if (auto hit = trim_hit(*this, grid, v, pt, e.device, mask, line, g.frame)) {
                        g.edge = hit->edge;
                        g.edge_frame = hit->frame;
                        g.sheet_revision = project.sheet()->content_revision();
                        g.mapping_revision = project.mapping_revision();
                        g.timing_revision = project.timing_revision();
                    }
                }
            } else {
                grid_drag.reset();
                bank_menu(id, e.position);
                return;
            }
        }
        if (!grid_drag || grid_drag->control != id)
            return;
        auto& g = *grid_drag;
        auto delta = ui::Point{pt.x - g.start.x, pt.y - g.start.y};
        const bool final = e.type == ui::Input::Up;
        // At high timeline density one frame can be narrower than a mouse
        // click's travel tolerance. Allow a one-frame trim at a real edge.
        const auto threshold = g.edge && e.device == ui::Device::Mouse
                                   ? std::min(ui::drag_threshold(e.device), grid.frame_step * .75f)
                               : e.device == ui::Device::Touch && (g.type == GridDrag::Pan || g.type == GridDrag::Cell)
                                   ? ui::TapOptions{}.travel
                                   : ui::drag_threshold(e.device);
        if (!g.moved && std::hypot(delta.x, delta.y) > threshold) {
            g.moved = true;
            if (e.device == ui::Device::Touch)
                s.cancel_context_press();
        }
        const auto frame_at = std::min(total - 1, g.page + grid.frame_at(pt, v.pan));
        if (g.type == GridDrag::Ruler || g.type == GridDrag::Slider) {
            const auto [first, last] = scrub_range();
            auto f = g.type == GridDrag::Ruler ? frame_at : grid.scrub(pt, first, last);
            if (g.type == GridDrag::Ruler && g.moved && !final) {
                // Start within the outer half-cell, so it works against a
                // screen edge too. Continue from idle while the pointer rests.
                const double cell = (grid.portrait ? pt.y - grid.cells.y : pt.x - grid.cells.x) / grid.frame_step;
                const double edge = cell < .5 ? cell - .5 : std::max(0., cell - double(grid.frames) + .5);
                const double speed =
                    std::clamp(edge, -double(grid.frames), double(grid.frames)) * project.sheet()->data().general.fps;
                if (!speed || speed * g.speed <= 0) {
                    g.last_tick = Clock::now();
                    g.remainder = 0;
                }
                g.speed = speed;
            }
            if (g.type == GridDrag::Slider) {
                v.shown = grid.frames;
                follow_playhead(v, f, total, first, last);
                v.manual_page = false;
            }
            seek_grid(f, final);
            s.invalidate(id);
        } else if (g.type == GridDrag::Pan && g.moved) {
            pan_grid(double(g.page) + g.offset.x - (grid.portrait ? delta.y : delta.x) / grid.frame_step,
                     double(g.row) + g.offset.y - (grid.portrait ? delta.x : delta.y) / grid.track_step);
        } else if (g.type == GridDrag::Cell && g.moved && timing_edit && !motion) {
            g.pointer = pt;
            g.copy_on_drop = !g.edge && (g.clone || bool(surface_modifiers(e.modifiers) & keys.clone_mask));
            g.edge_velocity = {};
            if (!final && grid.cells.contains(pt)) {
                auto along = grid.portrait ? pt.y - grid.cells.y : pt.x - grid.cells.x;
                auto across = grid.portrait ? pt.x - grid.cells.x : pt.y - grid.cells.y;
                auto length = grid.portrait ? grid.cells.h : grid.cells.w;
                auto height = grid.portrait ? grid.cells.w : grid.cells.h;
                g.edge_velocity.x =
                    edge_speed(along, length, grid.frame_step, std::clamp(float(grid.frames), 8.f, 48.f));
                if (!solo_track && !g.edge)
                    g.edge_velocity.y = edge_speed(across, height, grid.track_step, 7.f);
                g.last_tick = Clock::now();
            }
            preview_drop(*this, g, grid, v);
            s.cancel_context_press();
            s.invalidate(id);
            if (final) {
                auto last = std::move(g);
                grid_drag.reset();
                if (last.preview)
                    timing_apply(std::move(*last.preview));
                else if (!last.problem.empty())
                    message(tr(last.problem));
                return;
            }
        } else if (final) {
            if (g.moved)
                last_exposure_tap.reset();
            else {
                // Activating a hidden track can change the display tree,
                // invalidate grid capture and open a freshly editable sheet.
                const auto press = std::move(g);
                grid_drag.reset();
                const auto& g = press;
                const auto where = std::pair{g.track, g.frame};
                focus_bank(g.bank, g.track);
                const bool twice =
                    !g.extend && !g.multiple && double_exposure_tap(e, view, {g.bank, g.track}, g.frame, g.twice);
                if (g.extend && !timeline_selection.empty()) {
                    auto anchor = timeline_anchor && timeline_selection.contains(*timeline_anchor)
                                      ? *timeline_anchor
                                      : *timeline_selection.begin();
                    timeline_anchor = anchor;
                    if (!g.multiple)
                        timeline_selection.clear();
                    auto [r0, r1] = std::minmax(anchor.first, where.first);
                    auto [f0, f1] = std::minmax(anchor.second, where.second);
                    for (auto r = r0; r <= r1 && r < rows; ++r)
                        for (auto f = f0; f <= f1 && f < total; ++f)
                            timeline_selection.emplace(r, f);
                } else if (g.multiple) {
                    if (!timeline_selection.erase(where)) {
                        timeline_selection.insert(where);
                        timeline_anchor = where;
                    }
                } else {
                    const bool already = timeline_selection.size() == 1 && timeline_selection.contains(where);
                    timeline_selection = {where};
                    timeline_anchor = where;
                    const auto cell =
                        grid.cell(long(g.frame) - long(g.page), long(visual_row(g.bank, g.track)) - long(g.row), v.pan);
                    const auto arrow = Box{cell.x + cell.w - 17, cell.y + cell.h - 18, 17, 18};
                    if (!motion && twice && project.displayed(g.bank, g.track, g.frame))
                        show_exposure({g.bank, g.track}, g.frame);
                    const bool menu = !motion && !twice && bank == ScoreBank::Derived && arrow.contains(pt) &&
                                      cell.w >= 34 && cell.h >= 18 &&
                                      (already || (frame == g.frame && track == g.track) ||
                                       project.display_at(bank, g.track, g.frame));
                    if (menu && g.track < layers(project.sheet()->data(), bank).size() &&
                        project.resolve(bank, g.track, g.frame)) {
                        display_menu(id, e.position, g.track, g.frame);
                    } else if (twice || e.device == ui::Device::Pen || e.device == ui::Device::Touch) {
                        if (motion)
                            seek_grid(g.frame, true);
                        else
                            seek_timeline(g.track, g.frame);
                    } else
                        message(tr("timeline.selected_track") + std::to_string(g.track + 1) + tr("motion.frame") +
                                std::to_string(g.frame + 1) + tr("timeline.double_click_to_jump"));
                }
                redraw(Timeline);
                redraw(20604);
                rebuild = true;
            }
        }
        if (final)
            grid_drag.reset();
    };
    put(grid_widget);
}
bool App::register_onion(int sign, Id input, Id error) {
    auto text = scene().get(input).text;
    int n{};
    auto [last, ec] = std::from_chars(text.data(), text.data() + text.size(), n);
    if (ec != std::errc{} || last != text.data() + text.size() || n < 1) {
        scene().set_text(error, tr("timeline.enter_a_positive_number"));
        return false;
    }
    n *= sign;
    if (std::abs(n) > 5 && !onion_steps.contains(n) &&
        std::ranges::count_if(onion_steps, [sign](int step) { return step * sign > 5; }) >= preferences_.extra_onions) {
        scene().set_text(error, tr("onion.full"));
        return false;
    }
    onion_steps.insert(n);
    preferences_.onion_steps = onion_steps;
    onion = true;
    composition.clear();
    rebuild = true;
    return true;
}
void App::onion_editor(Box screen) {
    const auto width = std::min(370.f, screen.w - 24), height = 204.f;
    const auto close = [this] {
        onion_side = 0;
        timing_options = false;
        rebuild = true;
    };
    Widget modal{Dlg, 0, Kind::Modal, {(screen.w - width) / 2, (screen.h - height) / 2, width, height}, 32};
    modal.radius = 17;
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    modal.on_event = [close](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            close();
    };
    put(modal);
    auto name = tr(onion_side < 0 ? "onion.before" : "onion.after");
    label(894, Dlg, {17, 10, width - 66, 32}, name, 16);
    icon(895, Dlg, {width - 46, 10, 30, 30}, Glyph::Close, tr("dialogs.cancel"), close);
    auto add = [this, close] {
        if (register_onion(onion_side, 896, 898))
            close();
    };
    Widget input{896, Dlg, Kind::TextField, {17, 51, width - 154, 35}};
    input.accessible_name = name;
    input.on_event = [add](auto&, Id, const auto& e) {
        if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return && !e.repeat)
            add();
    };
    put(input);
    button(897, Dlg, {width - 129, 51, 112, 35}, tr(onion_side < 0 ? "timeline.add_prev" : "timeline.add_next"), add,
           true);
    label(898, Dlg, {17, 94, width - 34, 32}, tr("onion.help"), 12);
    float x = 17;
    for (auto n : onion_steps)
        if (n * onion_side > 5) {
            const auto step = (width - 28) / 5;
            button(
                dynamic_id++, Dlg, {x, 141, step - 5, 34}, (n > 0 ? "+" : std::string{}) + std::to_string(n),
                [this, n] { set_onion(n); }, true, true, tr("timeline.remove_selected_offset"));
            x += step;
        }
    scene().focus(896);
}
void App::set_onion(int n) {
    if (n == 0)
        onion = !onion;
    else {
        if (!onion_steps.erase(n)) {
            onion_steps.insert(n);
            onion = true;
        }
        preferences_.onion_steps = onion_steps;
    }
    composition.clear();
    rebuild = true;
}
void App::onion_controls(Box b) {
    const auto view = panels.building;
    const auto vertical = panels.layout.panels.at(view).vertical;
    std::vector<int> offsets;
    for (int n : onion_steps)
        if (n < -5)
            offsets.push_back(n);
    for (int n = -5; n <= 5; ++n)
        offsets.push_back(n);
    for (int n : onion_steps)
        if (n > 5)
            offsets.push_back(n);
    const float span = vertical ? b.h : b.w;
    if (span < 66)
        return;
    const auto visible = std::min<std::size_t>(offsets.size(), std::size_t(span / 22) - 2);
    if (visible < offsets.size()) {
        std::ranges::stable_sort(offsets, [this](int a, int b) {
            auto rank = [this](int n) { return n == 0 ? 0 : std::abs(n) > 5 ? 1 : onion_steps.contains(n) ? 2 : 3; };
            return std::pair(rank(a), std::abs(a)) < std::pair(rank(b), std::abs(b));
        });
        offsets.resize(visible);
        std::ranges::sort(offsets);
    }
    const float step = std::min(34.f, span / (offsets.size() + 2));
    float start = (span - step * (offsets.size() + 2)) * .5f;
    auto box = [&] {
        const Box r = vertical ? Box{b.x, b.y + start, b.w, step - 1} : Box{b.x + start, b.y, step - 1, b.h};
        start += step;
        return r;
    };
    auto more = [this, view, &box](int sign) {
        icon(
            sign < 0 ? 892 : 893, PanelScroll, box(), Glyph::More, tr(sign < 0 ? "onion.before" : "onion.after"),
            [this, view, sign] {
                timing_view = view;
                onion_side = sign;
                timing_options = rebuild = true;
            },
            false, true, 15);
    };
    more(-1);
    for (auto offset : offsets) {
        Widget w{dynamic_id++, PanelScroll, Kind::Button, box()};
        w.radius = 6;
        w.plain = true;
        w.tip = offset == 0 ? tr("timeline.toggle_onion_skin")
                            : std::string(offset < 0 ? tr("timeline.previous") : tr("timeline.next")) +
                                  tr("inspector.frame") + std::to_string(std::abs(offset)) + tr("previews.drawings");
        w.paint = [this, offset](auto& p, Box r) {
            const auto c = ui::palette(scene().theme());
            const auto ink = offset < 0 ? earlier_ink : later_ink;
            const bool on = onion && (offset == 0 || onion_steps.contains(offset));
            if (on)
                p.box(r.inset(.6f), offset ? Color::rgb(ink, .26f) : c.accent, 5,
                      offset ? Color::rgb(ink, .76f) : c.accent, 1);
            auto label = (offset > 0 ? "+" : std::string{}) + std::to_string(offset);
            p.text(r, label, on ? (offset ? c.ink : c.on_accent) : c.secondary, 11, Align::Center);
        };
        w.on_event = [this, offset](auto&, Id, const auto& e) {
            if (e.type == ui::Input::Action)
                set_onion(offset);
        };
        put(w);
    }
    more(1);
}
void App::timing_command(bool add) {
    if (!project.sheet() || motion || !timing_edit)
        return;
    if (timeline_selection.size() > 1) {
        message(tr("timeline.choose_a_single_exposure_cell"));
        return;
    }
    auto [row, f] = timeline_selection.empty() ? std::pair{track, frame} : *timeline_selection.begin();
    if (row >= layers(project.sheet()->data(), bank).size() || project.track_locked(bank, row))
        return;
    if (add && insert_exposure(*project.sheet(), bank, row, f, project.encoding())) {
        track = row;
        seek(f);
        message(tr("timeline.exposure_inserted_drawing_filenames_are_unchanged"));
    }
}
void App::track_display(Id parent, Box b) {
    const bool all = preferences_.all_tracks;
    auto x = b.x;
    const auto at = motion ? motion_frame : frame;
    auto row = timeline_row();
    auto exposure = at;
    if (!motion && !xview.open && timeline_selection.size() == 1) {
        row = timeline_selection.begin()->first;
        exposure = timeline_selection.begin()->second;
    }
    if (b.w >= 221 && preferences_.timeline_thumbnails) {
        Widget preview{20604, parent, Kind::Canvas, {x, b.y, 40, b.h}};
        preview.tip = tr(bank == ScoreBank::Derived ? "versions.thumbTip" : "pager.drag_thumbnail");
        preview.accessible_name = preview.tip;
        preview.on_event = [this, serial = project_serial, down = ui::Point{}, source = DrawingId{},
                            moved = false](auto&, Id id, const ui::Event& e) mutable {
            using enum ui::Input;
            if (e.type == Cancel || e.type == Blur || serial != project_serial || motion || !project.sheet()) {
                if (source)
                    clear_film_drop();
                source = 0;
                moved = false;
                return;
            }
            if (e.type == Down) {
                auto cell = std::pair{timeline_row(), frame};
                if (!xview.open && timeline_selection.size() == 1)
                    cell = *timeline_selection.begin();
                if (cell.first >= project.timeline_tracks() ||
                    cell.second >= std::size_t(project.sheet()->data().general.frame_count))
                    return;
                down = e.position;
                source = project.displayed(bank, cell.first, cell.second).value_or(0);
                moved = false;
            }
            if (!source || (e.type != Move && e.type != Up))
                return;
            moved |= std::hypot(e.position.x - down.x, e.position.y - down.y) > ui::TapOptions{}.travel;
            if (moved)
                move_film(source, e, e.type == Up);
            if (e.type == Up) {
                if (!moved && bank == ScoreBank::Derived) {
                    auto cell = !xview.open && timeline_selection.size() == 1 ? *timeline_selection.begin()
                                                                              : TimelineCell{timeline_row(), frame};
                    display_menu(id, e.position, cell.first, cell.second);
                }
                source = 0;
                moved = false;
            }
        };
        preview.paint = [this](auto& p, Box r) {
            if (!project.sheet())
                return;
            std::pair<std::size_t, std::size_t> cell{timeline_row(), motion ? motion_frame : frame};
            if (!motion && !xview.open && timeline_selection.size() == 1)
                cell = *timeline_selection.begin();
            if (cell.first >= project.timeline_tracks() ||
                cell.second >= std::size_t(project.sheet()->data().general.frame_count))
                return;
            auto source = project.displayed(bank, cell.first, cell.second);
            if (source) {
                auto image = preview_hint(*source, appearance.crop_timeline);
                if (image)
                    p.image(fit(r.inset(1), image->width, image->height), image);
            }
        };
        put(std::move(preview));
        x += 44;
    }
    const auto done = bank == ScoreBank::Derived && row < project.sheet()->data().derived_layers.size()
                          ? completion_at(row, exposure)
                          : nullptr;
    icon(
        20600, parent, {x, b.y, 26, b.h}, Glyph::Check, tr("work.toggle_tip"), [this] { mark_complete(); },
        done && done->complete, !motion && bank == ScoreBank::Derived && !busy(), 15);
    x += 29;
    const auto label_width = std::clamp(b.w - 62.f, 36.f, 49.f);
    glass_toggle(
        20601, parent, {x, b.y, label_width, b.h}, tr(all ? "track.all" : "track.solo"), all,
        [this] { change_tracks(!preferences_.all_tracks, preferences_.background_opacity, true); }, !motion,
        tr(both_banks ? "mix.combinedHint" : "track.edit"), 0, all ? Glyph::Layers : Glyph::File);
    x += label_width + 5;
    const bool room = b.w >= 172;
    const auto edge = b.x + b.w - (room ? 79 : 29);
    if (room)
        timeline_background_button(parent, {edge + 31, b.y, 48, b.h});
    track_preview_button(parent, {edge + 2, b.y, 27, b.h});
    if (bank == ScoreBank::Derived && row < project.sheet()->data().derived_layers.size() && edge - x >= 70) {
        const auto view = panels.building;
        const auto* chosen = project.display_at(bank, row, exposure);
        auto width = std::min(68.f, std::max(38.f, edge - x - 36));
        Widget stage{20608, parent, Kind::Canvas, {x, b.y, width, b.h}};
        stage.enabled = !motion;
        stage.accessible_name = stage.tip = tr("versions.menu");
        auto role = chosen ? chosen->stage : FilmStage::Animation;
        if (!chosen && !project.track_roles().empty())
            if (auto it = project.track_roles().find(project.film_track(bank, row)); it != project.track_roles().end())
                role = it->second.stage;
        stage.paint = [this, role](auto& p, Box r) {
            const auto c = ui::palette(scene().theme());
            bool alt = role != FilmStage::Animation;
            auto ink = alt ? Color::rgb(0x1b2335) : c.ink;
            p.box(r.inset(1), alt ? Color::rgb(stage_color(role)) : c.elevated, 5, c.edge, 1);
            p.text({r.x + 1, r.y, r.w - 13, r.h}, stage_title(role), ink, 11, Align::Center);
            glyph(p, {r.x + r.w - 14, r.y, 13, r.h}, Glyph::Down, ink, 11);
        };
        stage.on_event = [this, row, exposure](auto& s, Id id, const auto& e) {
            if (e.type == ui::Input::Up && s.bounds(id).contains(e.position))
                display_menu(id, e.position, row, exposure);
        };
        put(std::move(stage));
        x += width + 3;
    }
    const auto available = edge - x;
    if (available < 26)
        return;
    const auto text_width = available >= 74 ? 34.f : 0.f;
    Widget s{20602, parent, Kind::Slider, {x, b.y, available - text_width, b.h}};
    s.minimum = 0;
    s.maximum = 100;
    s.value = preferences_.background_opacity;
    s.enabled = all && !motion;
    s.accessible_name = s.tip = tr(both_banks ? "mix.allOpacity" : "track.alpha");
    s.on_event = [this, initial = preferences_.background_opacity](auto& scene, Id id, const ui::Event& e) {
        if (e.type == ui::Input::Change) {
            const auto opacity = unsigned(std::round(scene.get(id).value));
            change_tracks(true, opacity, !scene.captured());
            sync_text(20603, std::to_string(opacity) + "%");
            sync_value(20602, opacity);
        } else if (e.type == ui::Input::Up) {
            change_tracks(true, preferences_.background_opacity, true);
        } else if (e.type == ui::Input::Cancel) {
            change_tracks(true, initial, false);
        }
    };
    put(std::move(s));
    if (text_width)
        label(20603, parent, {edge - text_width, b.y, text_width, b.h},
              std::to_string(preferences_.background_opacity) + "%", 11, Align::Right);
}
void App::select_timeline(std::size_t index, bool added) {
    if (index >= project.timeline_count() || (!added && index == project.current_timeline()))
        return;
    if (gesture || helper_drag || opening.valid() || xview.adding.valid() || writing_files() || cut.job.valid()) {
        message(tr("app.wait_for_background_saves_to_finish"));
        rebuild = true;
        return;
    }
    motion_stop();
    playing = false;
    if (!added) {
        project.remember_timeline(bank, track, frame);
        project.select_timeline(index);
    }
    if (xview.open && xview.display == SheetDisplay::Original)
        sheet_display(scene().contains(SheetCanvas) && scene().bounds(SheetCanvas).w >= 480 ? SheetDisplay::Compare
                                                                                            : SheetDisplay::Grid);
    const auto& g = project.sheet()->data().general;
    bank = project.timeline_info(index).bank;
    track = std::size_t(g.current_layer);
    frame = std::size_t(g.current_frame);
    range_begin = 0;
    range_end = std::size_t(project.frame_count() - 1);
    media_selection = 0;
    media_error.clear();
    video_frame.reset();
    pending_video.reset();
    visible_playback.reset();
    temporary_playback.reset();
    track_popover.reset();
    motion_selection = {};
    playback = {};
    motion_cancel.request_stop();
    warmed.reset();
    preloaded_at.reset();
    playback_store.reset();
    grid_drag.reset();
    draft_row.reset();
    timeline_selection.clear();
    replace_exposures.reset();
    film_assignment.reset();
    xview.drag.reset();
    xview.previous_tap.reset();
    xview.cue.reset();
    xview.first_track = xview.first_frame = 0;
    for (auto& [id, panel] : panels.layout.panels)
        if (panel.kind == Panel::Timing || panel.kind == Panel::Filmstrip) {
            panel.manual_page = false;
            panel.page = panel.track_page = 0;
            panel.pan = {};
        }
    focus_cell({bank, track, frame});
    rebuild = true;
}
std::string App::frame_rate_text() const {
    char buffer[32];
    const auto [end, error] =
        std::to_chars(buffer, buffer + sizeof(buffer), project.frame_rate(), std::chars_format::general, 6);
    return error == std::errc{} ? std::string(buffer, end) : std::string{};
}
void App::timeline_picker(Id id, Id parent, Box area) {
    std::vector<std::string> items;
    for (std::size_t i = 0; i < project.timeline_count(); ++i) {
        const auto& name = project.timeline_info(i).name;
        items.push_back(name == std::to_string(i + 1) ? tr("timing.page") + " " + name : name);
    }
    items.push_back("+ " + tr((project.clip_file() ? "timing.addClip" : "timing.newPage")));
    dropdown(id, parent, area, std::move(items), project.current_timeline(), [this](auto index) {
        if (index == project.timeline_count())
            cut_page(CutPage::Timeline);
        else
            select_timeline(index);
        rebuild = true;
    });
}
void App::timeline(Box b) {
    if (!project.sheet()) {
        linked_timeline(b);
        return;
    }
    auto view = panels.building;
    const bool portrait = panels.layout.panels.at(view).vertical;
    if (b.w < 110 || b.h < 68)
        return;
    // Reserve space for scope before adding navigation and the readouts.
    // A narrow vertical timeline can use its height for a full zoom row.
    const bool inline_controls = !portrait && b.w >= 845;
    // Two header rows, bottom padding, a ruler, a scrubber and room for a thumbnail.
    constexpr float two_rows = 60 + 4 + 20 + 13 + 20;
    const auto& footage = project.media().tracks();
    const auto reserve = portrait || footage.empty()                                                ? 0.f
                         : footage.size() > 1 || (footage[0].info.video() && footage[0].info.audio) ? 35.f
                                                                                                    : 18.f;
    const bool second_row = !inline_controls && b.h >= two_rows + reserve;
    const bool stacked = second_row && b.w < 395 && b.h >= 155 + reserve;
    const bool short_controls = !inline_controls && !second_row;
    const float row_width = b.w - (short_controls ? 52 : 0);
    const bool more = row_width >= 92;
    const bool add = row_width >= 280;
    const bool media = row_width >= 342;
    const float settings = b.w - (more ? 57 : 30);
    const bool track_controls = row_width >= 144;
    const float button_left = media ? b.w - 116 : add ? b.w - 87 : settings;
    const bool stage_button = row_width >= 460;
    const float left_limit = button_left - (track_controls ? 29.f : 0.f) - (stage_button ? 30.f : 0.f);
    const auto navigation = footage.empty() ? 169 : 169 + 136;
    const float short_width = left_limit >= navigation + 174 ? 170 : left_limit >= navigation + 112 ? 108 : 48;
    const float scope_left = short_controls ? std::max(33.f, left_limit - short_width - 4) : left_limit;
    const bool direct_preview = short_controls && scope_left >= 65;
    const bool direct_toggles = direct_preview && scope_left >= 221 && !footage.empty();
    const float available = inline_controls ? b.w - 596 : scope_left - (direct_toggles ? 136 : direct_preview ? 32 : 3);
    // The same fixed-width switch is used in horizontal and vertical strips.
    const float mode_width = available >= 117 ? 84.f : available >= 80 ? std::min(55.f, available - 33) : 0.f;
    const float header_end = available - mode_width;
    auto mode_switch = [&](Box area) {
        const bool can_switch = !motion && !gesture && !helper_drag && !stage_editor;
        const bool apply = area.w >= 77;
        const float rail = std::min(52.f, area.w - (apply ? 29.f : 0.f));
        const float start = area.x + std::max(0.f, area.w - rail - (apply ? 29.f : 0.f));
        if (apply)
            apply_workspace_button(PanelScroll, {start + rail + 2, area.y, 27, area.h});
        const auto name = tr(timing_edit ? "timeline.enable_timing_edits" : "timeline.previewMode");
        glass_toggle(
            TimelineMode, PanelScroll, {start, area.y, rail, area.h}, name, timing_edit,
            [this] { set_timeline_edit(!timing_edit); }, can_switch,
            name + " · " + tr(timing_edit ? "timeline.authoredHint" : "timeline.previewHint"), view, {},
            std::array{Glyph::Play, Glyph::StandCamera});
    };
    if (mode_width)
        mode_switch({header_end, 1, mode_width - 3, 27});
    const bool in_title = panels.control(view, TimelineChoice).has_value();
    auto count = project.frame_count();
    icon(
        210, PanelScroll, {4, 0, 29, 29}, Glyph::Play,
        motion ? tr("timeline.pause_playback") : tr("key_manager.start_playback"),
        [this, view] {
            active_timeline = view;
            motion_toggle();
        },
        playing, true, 21);
    if (header_end >= 83 && !(second_row && !stacked && b.w < 150)) {
        icon(
            215, PanelScroll, {35, 0, 24, 29}, Glyph::Back, tr("key_manager.previous_drawing"),
            [this] { cycle_reference(-1); }, false, true, 15);
        icon(
            216, PanelScroll, {59, 0, 24, 29}, Glyph::Forward, tr("key_manager.next_drawing"),
            [this] { cycle_reference(1); }, false, true, 15);
    }
    icon(
        214, PanelScroll, {settings, 0, 26, 29}, Glyph::TimelineSettings, tr("timeline.set_playback_range_and_tracks"),
        [this, view] {
            active_timeline = view;
            open_motion_options();
        },
        false, true, 16);
    if (more)
        icon(
            217, PanelScroll, {b.w - 30, 0, 26, 29}, Glyph::More, tr("timeline.onion_skin_and_timeline_settings"),
            [this, view] {
                onion_side = 0;
                active_timeline = timing_view = view;
                timing_options = rebuild = true;
            },
            false, true, 16);
    if (header_end >= 169) {
        label(211, PanelScroll, {84, 0, 85, 29},
              digits((motion ? motion_frame : frame) + 1, 3) + " / " + digits(count, 3), 12, Align::Center);
        const bool short_onion = !portrait && header_end >= 235 && header_end < 288;
        if (header_end >= 220 && !short_onion) {
            const auto rate = frame_rate_text();
            label(212, PanelScroll, {169, 0, 51, 29}, rate + " fps", rate.size() > 4 ? 9 : 11, Align::Center);
        }
        if (!in_title && header_end >= 506) {
            const float width = std::min(162.f, header_end - 396);
            timeline_picker(TimelineChoice, PanelScroll, {222, 1, width, 27});
            if (!portrait && header_end - width > 253)
                onion_controls({226 + width, 2, header_end - 226 - width, 25});
        } else if (short_onion)
            onion_controls({169, 2, header_end - 169, 25});
        else if (!portrait && header_end >= 288)
            onion_controls({222, 2, header_end - 222, 25});
    } else if (!portrait && header_end >= 149)
        onion_controls({83, 2, header_end - 83, 25});
    if (track_controls)
        icon(
            27900, PanelScroll, {button_left - 29.f, 0, 27, 29},
            project.sheet_locked() ? Glyph::LayerLock : Glyph::Sheet, tr("timing.trackOptions"),
            [this, view] {
                auto id = panels.control(view, 27900);
                if (!id || !scene().contains(*id))
                    return;
                auto r = scene().bounds(*id);
                auto pos =
                    timeline_selection.size() == 1 ? *timeline_selection.begin() : TimelineCell{timeline_row(), frame};
                timing_menu(*id, {r.x, r.y + r.h}, pos.first, pos.second);
            },
            project.sheet_locked(), !motion, 16);
    if (stage_button)
        stage_control(PanelScroll, {left_limit, 0, 28, 29});
    if (media)
        icon(
            20701, PanelScroll, {b.w - 116, 0, 26, 29}, Glyph::Movie, tr("media.title"), [this] { open_media(); },
            !project.media().tracks().empty(), true, 18);
    if (add) {
        icon(
            218, PanelScroll, {b.w - 87, 0, 26, 29}, Glyph::Add,
            tr("timeline.insert_a_drawing_number_enable_timeline_edits_first"), [this] { timing_command(true); }, false,
            timing_edit && !motion, 16);
    }
    const bool separate = stacked || (second_row && b.w < 150);
    const auto scope_width = separate ? b.w - 10 : b.w >= 395 ? 172.f : 48.f;
    if (direct_preview)
        track_preview_button(PanelScroll, {scope_left - 31, 0, 28, 29});
    if (direct_toggles) {
        const bool all = preferences_.all_tracks;
        glass_toggle(
            20601, PanelScroll, {scope_left - 134, 1, 49, 27}, tr(all ? "track.all" : "track.solo"), all,
            [this] { change_tracks(!preferences_.all_tracks, preferences_.background_opacity, true); }, !motion,
            tr(both_banks ? "mix.combinedHint" : "track.edit"), 0, all ? Glyph::Layers : Glyph::File);
        timeline_background_button(PanelScroll, {scope_left - 82, 1, 48, 27});
    }
    if (inline_controls)
        track_display(PanelScroll, {b.w - 414, 1, 233, 27});
    else if (stacked)
        track_display(PanelScroll, {5, 32, b.w - 10, 26});
    else if (second_row && !separate)
        track_display(PanelScroll, {5, 32, b.w - 16 - scope_width, 26});
    else if (second_row)
        track_preview_button(PanelScroll, {33, 0, 26, 29});
    float top = stacked ? 92 : second_row ? 60 : 32;
    if (!mode_width && b.h - top >= 72) {
        mode_switch({5, top, b.w - 10, 26});
        top += 29;
    }
    if (!in_title && header_end < 506 && project.timeline_count() > 1 && b.h >= top + 81 + reserve) {
        timeline_picker(TimelineChoice, PanelScroll, {5, top, b.w - 10, 27});
        top += 31;
    }
#ifndef RETAS_MOBILE
    if (b.h > top + 100)
        sdk_controls("star.panel.timeline.header", PanelScroll, top, b.w);
#endif
    const bool onions = portrait && b.h > 135 && b.w >= 117;
    if (onions)
        onion_controls({3, top + 3, 26, b.h - top - 11});
    const float x = onions ? 32 : 5;
    const bool full_paper_row = b.h - top >= 78;
    const float footer = full_paper_row ? 24.f : 0.f;
    time_grid({x, top, b.w - x - 5, b.h - top - 4 - footer});
    const Box row = full_paper_row ? Box{x, b.h - 26, b.w - x - 5, 22}
                    : portrait     ? Box{x, b.h - 26, 30, 22}
                                   : Box{x, b.h - 17, 55, 13};
    paper_controls(row, full_paper_row);
    if (inline_controls)
        timeline_controls(view, PanelScroll, {b.w - 590, 1, 170, 27});
    else if (short_controls)
        timeline_controls(view, PanelScroll, {scope_left, 1, short_width, 27});
    else
        timeline_controls(view, PanelScroll, {b.w - 5 - scope_width, stacked ? 62.f : 32.f, scope_width, 26});
}
void App::paper_controls(Box row, bool full) {
    const auto tint = project.paper_color();
    auto pick = [this] {
        choose_color(project.paper_color(), true, [this](unsigned value) { change_paper_color(value); });
    };
    if (full && row.w >= 70) {
        auto page = project.clip_paper().value_or(ClipPaper{});
        const bool on = project.clip_paper() && page.visible;
        const auto view = panels.building;
        icon(
            TimelinePaperEye, PanelScroll, {row.x, row.y, 23, row.h}, on ? Glyph::Eye : Glyph::EyeOff,
            tr(on ? "layers.hide" : "layers.show") + " · " + tr("timeline.paperColor"),
            [this, on] {
                auto page = project.clip_paper().value_or(ClipPaper{});
                page.visible = !on;
                change_paper(page);
            },
            false, !motion && !gesture, 15);
        row.x += 25;
        row.w -= 25;
        const float suffix = row.w >= 135 ? 42 : 0;
        const float slider = std::clamp((row.w - suffix) * .54f, 25.f, 190.f);
        const float start = row.x + row.w - slider - suffix;
        row.w = std::max(16.f, start - row.x - 4);
        const auto percent = unsigned((page.opacity * 100 + 128) / 256);
        Widget level{TimelinePaperOpacity, PanelScroll, Kind::Slider, {start, row.y, slider, row.h}};
        level.accessible_name = level.tip = tr("timeline.paperOpacity");
        level.maximum = 100;
        level.value = percent;
        level.enabled = !motion && !gesture;
        level.on_event = [this, view, percent](auto& s, Id id, const ui::Event& e) {
            using enum ui::Input;
            if (e.type != Change && e.type != Up && e.type != Cancel && e.type != Blur)
                return;
            const bool abort = e.type == Cancel || e.type == Blur;
            if (!s.contains(id) && !abort)
                return;
            const auto value = abort ? percent : unsigned(std::clamp(std::lround(s.get(id).value), 0l, 100l));
            if (s.contains(id))
                s.set_value(id, value);
            if (auto field = panels.control(view, TimelinePaperPercent); field && s.contains(*field))
                s.set_text(*field, std::to_string(value) + "%");
            auto next = project.clip_paper().value_or(ClipPaper{});
            next.opacity = (value * 256 + 50) / 100;
            const bool commit = e.type == Up || (e.type == Change && !s.captured());
            if (abort || commit)
                preview_paper.reset();
            else
                preview_paper = next;
            composition.clear();
            if (s.contains(Canvas))
                s.invalidate(Canvas);
            if (commit && value != percent)
                change_paper(next);
        };
        put(std::move(level));
        if (suffix)
            label(TimelinePaperPercent, PanelScroll, {start + slider, row.y, suffix, row.h},
                  std::to_string(percent) + "%", 11, Align::Center);
    }
    Widget chip{TimelinePaper, PanelScroll, Kind::Button, row};
    chip.enabled = !motion && !gesture;
    chip.plain = true;
    chip.accessible_name = tr("timeline.paperColor");
    chip.tip = tr("timeline.paperHint");
    chip.paint = [this, tint](ui::Painter& p, Box area) {
        const auto theme = ui::palette(scene().theme());
        float label = area.w >= 90 ? std::min(82.f, area.w * .34f) : 0;
        if (label)
            p.text({area.x + 3, area.y, label - 5, area.h}, tr("timeline.paperColor"), theme.ink, 12);
        auto swatch = Box{area.x + label + 1, area.y + 2, area.w - label - 2, area.h - 4};
        p.box(swatch, Color::rgb(tint), 3, theme.edge, 1, true);
        if (swatch.w > 108) {
            std::ostringstream text;
            text << "#" << std::uppercase << std::hex << std::setw(6) << std::setfill('0') << tint;
            const auto lum = ((tint >> 16) * 299 + ((tint >> 8) & 255) * 587 + (tint & 255) * 114);
            p.text(swatch, text.str(), Color::rgb(lum > 145000 ? 0x20242d : 0xf8f8fa), 11, Align::Center);
        }
    };
    chip.on_event = [pick](auto&, Id, const ui::Event& e) {
        if (e.type == ui::Input::Action)
            pick();
    };
    put(std::move(chip));
}

App::TimingView App::timing_values(Id view) const {
    const auto& v = panels.layout.panels.at(view);
    return {view,        project_serial, v.all_ticks,  v.slider_left, v.play_visible, color_onion,
            earlier_ink, later_ink,      v.frame_span, bank,          both_banks};
}
void App::restore_timing(const TimingView& value) {
    visible_previews_dirty = true;
    if (auto it = panels.layout.panels.find(value.view); it != panels.layout.panels.end()) {
        auto& v = it->second;
        v.all_ticks = value.all_ticks;
        v.slider_left = value.slider_left;
        v.play_visible = value.visible;
        v.frame_span = value.span;
        panels.changed = true;
    }
    if (project_serial == value.project) {
        if (bank != value.bank || both_banks != value.both) {
            both_banks = value.both;
            focus_bank(value.bank, track);
            clear_exposures();
        }
        color_onion = value.tint;
        earlier_ink = value.earlier;
        later_ink = value.later;
    }
    composition.clear();
    rebuild = true;
}
void App::exit_timing(std::function<void()> after) {
    if (!timing_edit_start)
        return;
    const auto& start = *timing_edit_start;
    const auto& old = start.before;
    const bool dirty = timing_values(start.view.view) != start.view || old.timeline_edits != timing_edit ||
                       old.timeline_solo != solo_track || old.timeline_thumbnails != preferences_.timeline_thumbnails ||
                       old.all_tracks != preferences_.all_tracks ||
                       old.background_opacity != preferences_.background_opacity || start.light.steps != onion_steps ||
                       old.liquid.show_background != preferences_.liquid.show_background;
    request_settings_exit(SettingsArea::Timeline, dirty, [this, after](SettingsChoice choice) {
        const auto& start = *timing_edit_start;
        auto& before = start.before;
        if (choice == SettingsChoice::Discard) {
            set_timeline_edit(before.timeline_edits);
            solo_track = before.timeline_solo;
            preferences_.restore(SettingsArea::Timeline, before);
            preferences_.liquid.show_background = before.liquid.show_background;
            onion_steps = start.light.steps;
            onion = start.light.onion;
            restore_timing(start.view);
        } else {
            auto next = preferences_;
            next.timeline_edits = timing_edit;
            next.timeline_solo = solo_track;
            if (onion_steps != start.light.steps)
                next.onion_steps = onion_steps;
            if (choice == SettingsChoice::Session) {
                next.protect(SettingsArea::Timeline, before);
                if (!temporary_timing)
                    temporary_timing = start.view;
                if (next.liquid.show_background != before.liquid.show_background) {
                    next.protect(SettingsArea::Pager, before);
                    temporary_settings.insert(SettingsArea::Pager);
                }
            }
            apply_preferences(SettingsArea::Timeline, std::move(next), choice);
            auto display = start.retained;
            if (choice == SettingsChoice::Save) {
                temporary_timing.reset();
                display.color_onion = color_onion;
                display.earlier = earlier_ink;
                display.later = later_ink;
                display.onion = onion;
                display.steps = onion_steps;
                remember_layout();
            }
            project.preview_light_display(display);
        }
        timing_edit_start.reset();
        timing_options = false;
        home.remember_drawing(*this);
        rebuild = true;
        if (after)
            after();
    });
}
void App::timing_settings(Box screen) {
    if (onion_side) {
        onion_editor(screen);
        return;
    }
    auto& desk = panels.layout;
    auto view = timing_view;
    if (!desk.panels.contains(view))
        view = desk.first(Panel::Timing);
    if (!view) {
        timing_options = false;
        return;
    }
    auto& v = desk.panels.at(view);
    if (!timing_edit_start || timing_edit_start->view.view != view ||
        timing_edit_start->view.project != project_serial) {
        timing_edit_start.emplace(
            TimingEdit{timing_values(view), preferences_, project.light_display(), project.light_version().display});
        timing_edit_start->before.timeline_edits = timing_edit;
        timing_edit_start->before.timeline_solo = solo_track;
    }
    float width = std::min(502.f, screen.w - 24), height = std::min(564.f, screen.h - 24);
    Widget w{Dlg, 0, Kind::Modal, {(screen.w - width) / 2, (screen.h - height) / 2, width, height}, 32};
    w.radius = 17;
    w.translucent = preferences_.placement != GlassPlacement::Off;
    settings_modal(std::move(w), 872, [this] { exit_timing(); }, {width - 45, 10, 30, 30});
    const bool narrow = width < 423;
    label(871, Dlg, {19, 12, width - (narrow ? 70 : 256), 30}, tr("timeline.timeline_onion_skin"), 17);
    const auto half = (width - 46) / 2;
    put({873, Dlg, Kind::Group, {0, 49, width, height - 57}});
    auto toggle = [this, half](Id id, float column, float row, std::string text, bool& flag) {
        button(
            id, 873, {15 + (half + 6) * column, 4 + 37 * row, half, 30}, text,
            [this, &flag, id] {
                flag = !flag;
                scene().set_selected(id, flag);
                composition.clear();
                panels.changed = true;
            },
            flag);
    };
    const auto mode_name = tr(timing_edit ? "timeline.enable_timing_edits" : "timeline.previewMode");
    glass_toggle(
        874, 873, {15, 4, 52, 30}, mode_name, timing_edit, [this] { set_timeline_edit(!timing_edit); },
        !motion && !gesture && !helper_drag && !stage_editor,
        mode_name + " · " + tr(timing_edit ? "timeline.authoredHint" : "timeline.previewHint"), view, {},
        std::array{Glyph::Play, Glyph::StandCamera});
    if (half >= 130)
        label(dynamic_id++, 873, {73, 4, half - 58, 30}, mode_name, 12);
    toggle(875, 1, 0, tr("timeline.only_current_track"), solo_track);
    toggle(876, 0, 1, tr("timeline.number_every_frame"), v.all_ticks);
    toggle(877, 1, 1, tr("timeline.vertical_slider_on_left"), v.slider_left);
    toggle(878, 0, 2, tr("timeline.tint_onion_skins"), color_onion);
    button(879, 873, {21 + half, 78, half, 30}, tr("timeline.playback_range_tracks"),
           [this] { exit_timing([this] { open_motion_options(); }); });
    label(880, 873, {16, 116, width - 45, 24}, tr("timeline.add_a_previous_or_next_exposure_by_distance"), 13);
    auto add = [this](int sign, Id id) { register_onion(sign, id, 891); };
    for (int i = 0; i < 2; ++i) {
        float x = 15 + (half + 6) * i;
        Widget field{Id(881 + i), 873, Kind::TextField, {x, 144, half - 88, 31}};
        field.on_event = [i, add](auto&, auto id, const auto& e) {
            if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return)
                add(i ? 1 : -1, id);
        };
        put(field);
        button(883 + i, 873, {x + half - 82, 144, 82, 31}, i ? tr("timeline.add_next") : tr("timeline.add_prev"),
               [add, i] { add(i ? 1 : -1, 881 + i); });
    }
    std::vector<int> values(onion_steps.begin(), onion_steps.end());
    std::vector<std::string> labels;
    for (auto n : values)
        labels.push_back(std::string(n < 0 ? tr("timeline.previous") : tr("timeline.next")) + tr("inspector.frame") +
                         std::to_string(std::abs(n)) + tr("previews.drawings"));
    dropdown(885, 873, {15, 186, half, 31}, std::move(labels), 0, [](auto) {});
    button(
        886, 873, {21 + half, 186, half, 31}, tr("timeline.remove_selected_offset"),
        [this, values] { set_onion(values.at(std::size_t(scene().get(885).value))); }, false, !values.empty());
    auto set_ink = [this](unsigned& ink) {
        ink = unsigned(((options.color >> 8) & 255) << 16 | ((options.color >> 24) & 255) << 8 |
                       ((options.color >> 40) & 255));
        composition.clear();
        rebuild = true;
    };
    button(887, 873, {15, 227, half, 30}, tr("timeline.use_current_color_for_previous"),
           [this, set_ink] { set_ink(earlier_ink); });
    button(888, 873, {half + 21, 227, half, 30}, tr("timeline.use_current_color_for_next"),
           [this, set_ink] { set_ink(later_ink); });
    label(891, 873, {16, 264, width - 39, 28}, tr("timeline.click_to_select_double_click_to_jump_timing"), 12);
    button(889, 873, {15, 305, half, 31}, tr("timeline.show_timing_sheet"), [this] {
        exit_timing([this] {
            if (!xview.open)
                toggle_sheet();
        });
    });
    button(890, 873, {21 + half, 305, half, 31}, tr("dialogs.done"), [this] { exit_timing(); }, true);
    track_display(873, {15, 345, width - 40, 28});
    button(
        20605, 873, {15, 382, width - 40, 31}, tr("track.thumbs"),
        [this] {
            preferences_.timeline_thumbnails = !preferences_.timeline_thumbnails;
            rebuild = true;
        },
        preferences_.timeline_thumbnails);
    timeline_controls(view, 873, {15, 423, width - 40, 31});
    button(20754, 873, {15, 462, width - 40, 31}, tr("media.title"), [this] { exit_timing([this] { open_media(); }); });
    button(
        20755, narrow ? 873 : Dlg, narrow ? Box{15, 501, width - 40, 31} : Box{width - 232, 10, 180, 31},
        tr("stage.show") + "…",
        [this] {
            auto b = scene().bounds(20755);
            select_stage(20755, {b.x, b.y + b.h});
        },
        stage_filtered());
    scene().set_vertical_scroll(873, narrow ? 540 : 501, 0);
}
}  // namespace retas::studio
