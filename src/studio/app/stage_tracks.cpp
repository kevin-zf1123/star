#include "app.hpp"
#include "film_catalog.hpp"
#include <algorithm>
#include <cmath>
#include <charconv>
#include <utility>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Rect;
using ui::Point;
using ui::Input;
std::vector<StageId> outer_selection(const TimelineStage& tree, const std::set<StageId>& selected, StageId target) {
    if (!selected.contains(target))
        return {target};
    std::vector<StageId> list;
    for (auto& node : tree.nodes)
        if (selected.contains(node.id)) {
            auto p = tree.find(node.parent);
            while (p && !selected.contains(p->id))
                p = tree.find(p->parent);
            if (!p)
                list.push_back(node.id);
        }
    return list;
}
}  // namespace
void App::apply_composition(TimelineStage stage) {
    project.set_stage(std::move(stage));
    auto& state = stage_display[project.current_timeline()];
    // Retire workspace folders once the authored tree owns the same
    // change. A later Ungroup must not recreate one on returning to Preview.
    if (!state.preview_folders.empty()) {
        const auto& saved = project.stage();
        std::erase_if(state.preview_folders, [&](const auto& change) {
            return change.second.has_value() == (saved.find(change.first) != nullptr);
        });
        std::erase_if(state.preview_parent, [&](const auto& change) {
            auto* node = saved.find(change.first);
            return node && node->parent == change.second;
        });
        std::erase_if(state.preview_order, [&](const auto& change) {
            auto ids = saved.children(change.first);
            if (project.clip_file())
                std::ranges::reverse(ids);
            return ids == change.second;
        });
    }
    state.selection.clear();
    state.focused = state.anchor = 0;
    invalidate_stage();
    refresh();
}
void App::commit_composition(TimelineStage stage) {
    if (!project.sheet() || project.stage() == stage)
        return;
    stage.validate();
    auto before = project.stage();
    apply_composition(stage);
    edits.add(EditKind::Composition, {project_serial, 0, project.current_timeline()},
              [prior = std::move(before), next = std::move(stage)](App& target, bool redo) {
                  target.apply_composition(redo ? next : prior);
              });
    if (project.active_id())
        edits.observe(project_serial, project.active(), true);
}
TimelineStage StageListing::in_paint_order(bool front_first) const {
    TimelineStage result;
    result.nodes.reserve(tree.nodes.size());
    // Sibling lists include hidden and folded rows. CLIP presents each list
    // front first, whereas the compositor keeps the bottom row first.
    auto append = [&](auto&& self, StageId parent) -> void {
        const auto& children = siblings.at(parent);
        auto add = [&](StageId id) {
            if (result.nodes.emplace_back(*tree.find(id)).group())
                self(self, id);
        };
        if (front_first)
            std::for_each(children.rbegin(), children.rend(), add);
        else
            std::ranges::for_each(children, add);
    };
    append(append, 0);
    return result;
}
void App::apply_workspace_stage() {
    if (!project.sheet() || motion || gesture || dragging || helper_drag || stage_editor || project.sheet_locked())
        return;
    try {
        const auto& layout = workspace_listing();
        auto next = layout.in_paint_order(project.clip_file());
        const auto& state = stage_options();
        if (state.included)
            for (auto& node : next.nodes) {
                if (node.group() ||
                    (node.kind == StageKind::Artwork && state.pager_eyes.contains({node.bank, node.row})))
                    continue;
                const bool on = state.included->contains(node.id) || layout.shown_paper.contains(node.id);
                node.look.visible = on && node.look.visible.value_or(true);
            }
        commit_composition(std::move(next));
        message(tr("timeline.applied"));
    } catch (const std::exception& e) {
        message(tr(e.what()));
    }
}
void App::apply_workspace_button(Id parent, Rect box) {
    icon(
        TimelineApply, parent, box, Glyph::Transfer, tr("timeline.applyWorkspace"), [this] { apply_workspace_stage(); },
        false, !motion && !gesture && !project.sheet_locked(), 16);
}
bool App::directory_groups_available() const {
    return project.sheet() && !project.clip_file() && !project.root().empty();
}
void App::rebuild_directory_groups() {
    if (!directory_groups_available() || motion || gesture || dragging || helper_drag || stage_editor)
        return;
    try {
        const auto& layout = stage_listing();
        auto next = directory_stage(project, layout);
        if (!next || *next == layout.tree) {
            message(tr(next ? "stage.groupsMatch" : "stage.noFolders"));
            return;
        }
        change_stage_groups(std::move(*next));
    } catch (const std::exception& e) {
        message(tr(e.what()));
    }
}
void App::ungroup_stage(StageId target) {
    if (!project.sheet() || motion || gesture || dragging || helper_drag || stage_editor)
        return;
    try {
        const auto& layout = stage_listing();
        const auto* node = layout.tree.find(target);
        if (!node || !node->group())
            return;
        // A workspace can have a different order even under a folded row.
        // Splice the complete list at the folder's gap, never its visible subset.
        auto next = layout.in_paint_order(project.clip_file());
        next.dissolve(target);
        change_stage_groups(std::move(next));
    } catch (const std::exception& e) {
        message(tr(e.what()));
    }
}
void App::change_stage_groups(TimelineStage next) {
    next.validate();
    if (timing_edit) {
        if (project.sheet_locked()) {
            message(tr("timing.lockedSheet"));
            return;
        }
        const auto& layout = stage_listing();
        for (const auto& node : layout.tree.nodes) {
            auto* changed = next.find(node.id);
            if (node.group() && !changed && stage_transfer(node.id, false).locked) {
                message(tr("timing.lockedTrack"));
                return;
            }
            if (node.kind == StageKind::Artwork && changed && changed->parent != node.parent &&
                project.track_locked(node.bank, node.row)) {
                message(tr("timing.lockedTrack"));
                return;
            }
        }
        commit_composition(std::move(next));
        return;
    }

    // Store only structural overrides. Reusing a whole preview tree here
    // would freeze exposure edits, keyframes, and appearance changes.
    const auto& base = stage_listing(true).tree;
    auto& state = stage_display[project.current_timeline()];
    state.preview_folders.clear();
    state.preview_parent.clear();
    state.preview_order.clear();
    for (const auto& node : base.nodes)
        if (node.group() && !next.find(node.id))
            state.preview_folders[node.id] = std::nullopt;
    for (const auto& node : next.nodes) {
        auto* original = base.find(node.id);
        if (!original && node.group()) {
            auto& added = state.preview_folders[node.id].emplace(node);
            added.parent = 0;
        }
        if (node.parent != (original ? original->parent : 0))
            state.preview_parent[node.id] = node.parent;
        state.preview_order[node.parent].push_back(node.id);
    }
    if (project.clip_file())
        for (auto& [_, ids] : state.preview_order)
            std::ranges::reverse(ids);
    state.selection.clear();
    state.anchor = state.focused = 0;
    invalidate_stage();
    message(tr("stage.previewGroups"));
}
void App::stage_group(std::span<const StageId> selection, bool camera) {
    if (!project.sheet() || !timing_edit || motion || selection.empty())
        return;
    try {
        auto stage = stage_listing().tree;
        std::string base = tr(camera ? "stage.newCamera" : "stage.newFolder");
        unsigned serial = 1;
        std::string name;
        do {
            name = base + " " + std::to_string(serial++);
        } while (std::ranges::find(stage.nodes, name, &StageNode::title) != stage.nodes.end());
        AnimationPaper::Box box;
        if (camera) {
            if (project.animation_paper())
                box = project.animation_paper()->base_box();
            else if (project.active_id()) {
                auto& paper = project.active().document->data.base;
                box = {0, 0, double(paper.width()), double(paper.height())};
            } else
                box = {0, 0, 1920, 1080};
        }
        auto id = stage.group(selection, name, int(std::lround(box.width)), int(std::lround(box.height)));
        if (camera) {
            auto& node = *stage.find(id);
            node.motion[StageAxis::PositionX].base = box.x + box.width * .5;
            node.motion[StageAxis::PositionY].base = box.y + box.height * .5;
        }
        commit_composition(std::move(stage));
        auto& view = stage_display[project.current_timeline()];
        view.focused = id;
        view.selection.insert(id);
        if (camera)
            edit_stage(id);
    } catch (const std::exception& e) {
        message(tr(e.what()));
    }
}
void App::stage_control(Id parent, Rect box) {
    const auto view = panels.building;
    icon(
        StageControls, parent, box, Glyph::CinemaCamera, tr("stage.title"),
        [this, view] {
            auto control = panels.control(view, StageControls);
            if (!control || !scene().contains(*control))
                return;
            auto b = scene().bounds(*control);
            auto& tree = stage_listing().tree;
            auto target = stage_options().focused;
            if (!tree.find(target)) {
                auto lane = tree.track(bank, timeline_row());
                target = lane ? lane->id : tree.nodes.empty() ? 0 : tree.nodes.front().id;
            }
            if (target)
                stage_menu(*control, {b.x, b.y + b.h}, target);
        },
        project.stage().animated(), !motion, 16);
}
StageTransfer App::stage_transfer(StageId target, bool multi) const {
    StageTransfer move;
    const auto& list = stage_listing();
    if (!list.tree.find(target))
        return move;
    move.items = multi ? outer_selection(list.tree, stage_options().selection, target) : std::vector{target};
    if (move.items.empty())
        return move;
    std::ranges::sort(move.items, {}, [&](auto id) { return list.rank.at(id); });
    move.common_parent = list.tree.find(move.items.front())->parent;
    auto visit = [&](auto&& self, StageId id) -> void {
        const auto& n = *list.tree.find(id);
        if (n.group()) {
            move.camera |= n.kind == StageKind::Camera;
            for (auto child : list.siblings.at(id))
                self(self, child);
        } else if (n.kind == StageKind::Video) {
            auto* clip = project.media().find(n.media);
            move.locked |= !clip || clip->locked;
        } else
            move.locked |= project.track_locked(n.bank, n.row);
    };
    for (auto id : move.items) {
        if (list.tree.find(id)->parent != move.common_parent)
            move.common_parent.reset();
        visit(visit, id);
    }
    return move;
}
std::string_view App::stage_target_problem(const StageTransfer& move, StageId parent) const {
    const auto& tree = stage_listing().tree;
    if (move.items.empty() || (parent && (!tree.find(parent) || !tree.find(parent)->group())))
        return "timing.stale";
    for (auto p = tree.find(parent); p; p = tree.find(p->parent)) {
        if (std::ranges::find(move.items, p->id) != move.items.end())
            return "stage.cycle";
        if (move.camera && p->kind == StageKind::Camera)
            return "stage.nestedCamera";
    }
    if (timing_edit && (move.locked || project.sheet_locked()))
        return "timing.lockedTrack";
    return {};
}
ui::MenuItem App::stage_destinations(const StageTransfer& move) const {
    ui::MenuItem menu{tr("stage.move"), "move"};
    const auto& tree = stage_listing().tree;
    auto add = [&](StageId id, std::string title) {
        const bool current = move.common_parent == id;
        const bool allowed = !motion && !current && stage_target_problem(move, id).empty();
        menu.children.push_back({std::move(title), "to:" + std::to_string(id), {}, allowed, current});
    };
    add(0, tr("stage.root"));
    for (const auto& n : tree.nodes)
        if (n.group() && std::ranges::find(move.items, n.id) == move.items.end()) {
            auto path = tree.path(n.id);
            add(n.id, (path.empty() ? "" : path + " / ") + n.title);
        }
    return menu;
}
void App::stage_destination(const StageTransfer& move, std::string_view cmd) {
    if (!cmd.starts_with("to:") || motion || !project.sheet())
        return;
    StageId parent{};
    const auto result = std::from_chars(cmd.data() + 3, cmd.data() + cmd.size(), parent);
    if (result.ec == std::errc{} && result.ptr == cmd.data() + cmd.size())
        move_stage_rows(move, parent);
}
void App::stage_menu(Id control, Point anchor, StageId target) {
    if (!project.sheet() || motion)
        return;
    const auto& tree = stage_listing().tree;
    const auto* item = tree.find(target);
    if (!item) {
        select_stage(control, anchor);
        return;
    }
    auto transfer = stage_transfer(target);
    const auto& list = transfer.items;
    const auto camera_ok = std::ranges::none_of(tree.nodes, [&](auto& n) {
        return n.kind == StageKind::Camera && std::ranges::any_of(list, [&](auto id) {
                   return id == n.id || tree.under(n.id, id) || tree.under(id, n.id);
               });
    });
    std::vector<ui::MenuItem> actions;
    if (item->kind == StageKind::Video) {
        auto clip = project.media().find(item->media);
        if (!clip)
            return;
        actions.push_back({tr(clip->locked ? "stage.mediaUnlock" : "stage.mediaLock"), "lock", {}, true, clip->locked});
        actions.push_back({tr("media.title"), "media"});
    }
    actions.push_back(
        {tr("stage.title") + "…",
         "edit",
         {},
         timing_edit && (item->kind != StageKind::Video || (project.media().find(item->media)->info.video() &&
                                                            !project.media().find(item->media)->locked))});
    actions.push_back({tr("stage.show") + "…", "show"});
    actions.push_back({tr("timeline.applyWorkspace"), "applyWorkspace", {}, !project.sheet_locked()});
    actions.push_back({tr("stage.group") + "  (" + std::to_string(list.size()) + ")", "group", {}, timing_edit});
    actions.push_back({tr("stage.createCamera"), "camera", {}, timing_edit && camera_ok});
    actions.push_back({tr("stage.selectGroup"), "pick", {}, timing_edit});
    if (item->group())
        actions.push_back({tr("stage.ungroup"), "ungroup", {}, !timing_edit || !project.sheet_locked()});
    if (directory_groups_available())
        actions.push_back({tr("stage.rebuildFolders"), "rebuildFolders", {}, !timing_edit || !project.sheet_locked()});
    auto move = stage_destinations(transfer);
    if (move.children.size() > 1 || item->parent)
        actions.push_back(std::move(move));
    if (item->kind == StageKind::Artwork)
        actions.push_back({tr("stage.settings"), "timing"});
    scene().context_menu(control, anchor, std::move(actions),
                         [this, control, anchor, target, transfer = std::move(transfer), serial = project_serial,
                          page = project.current_timeline(),
                          revision = project.timing_revision()](std::string_view cmd) {
                             if (serial != project_serial || page != project.current_timeline() || !project.sheet() ||
                                 motion || revision != project.timing_revision())
                                 return;
                             const auto& list = transfer.items;
                             try {
                                 const auto& tree = stage_listing().tree;
                                 const auto* node = tree.find(target);
                                 if (!node)
                                     return;
                                 if (cmd == "applyWorkspace")
                                     apply_workspace_stage();
                                 else if (cmd == "edit")
                                     edit_stage(target);
                                 else if (cmd == "media")
                                     open_media(node->media);
                                 else if (cmd == "lock") {
                                     if (auto t = project.media().find(node->media)) {
                                         auto draft = *t;
                                         draft.locked = !draft.locked;
                                         if (project.media().update(std::move(draft)))
                                             media_change();
                                     }
                                 } else if (cmd == "group" || cmd == "camera")
                                     stage_group(list, cmd == "camera");
                                 else if (cmd == "ungroup")
                                     ungroup_stage(target);
                                 else if (cmd == "rebuildFolders")
                                     rebuild_directory_groups();
                                 else if (cmd == "show" || cmd == "pick") {
                                     select_stage(control, anchor);
                                     if (stage_selector && cmd == "pick") {
                                         stage_selector->grouping = true;
                                         stage_selector->selection.clear();
                                         for (auto id : list)
                                             if (auto n = tree.find(id); n && !n->group())
                                                 stage_selector->selection.insert(id);
                                     }
                                 } else if (cmd == "timing") {
                                     focus_bank(node->bank, node->row);
                                     timing_menu(control, anchor, node->row, frame);
                                 } else if (cmd.starts_with("to:"))
                                     stage_destination(transfer, cmd);
                             } catch (const std::exception& e) {
                                 message(tr(e.what()));
                             }
                         });
}
bool App::focus_stage(std::size_t index, Id control, const ui::Event& e) {
    auto& rows = stage_listing().lines;
    if (index >= rows.size())
        return true;
    auto line = rows[index];
    if (!line.id) {
        select_stage(control, e.position);
        return true;
    }
    auto& view = stage_display[project.current_timeline()];
    const auto mask = surface_modifiers(e.modifiers);
    bool toggle = (mask & keys.select_mask) || (e.modifiers & (ui::Control | ui::Command));
    bool extend = (mask & keys.range_mask) || (e.modifiers & ui::Shift);
    view.focused = line.id;
    auto anchor = std::ranges::find(rows, view.anchor, &StageLine::id);
    if (extend && anchor != rows.end()) {
        if (!toggle)
            view.selection.clear();
        auto first = std::size_t(anchor - rows.begin());
        for (auto i = std::min(index, first); i <= std::max(index, first); ++i)
            view.selection.insert(rows[i].id);
    } else if (toggle) {
        if (!view.selection.erase(line.id))
            view.selection.insert(line.id);
        view.anchor = line.id;
    } else {
        if (!view.selection.contains(line.id) || e.type != Input::Context)
            view.selection = {line.id};
        view.anchor = line.id;
    }
    scene().invalidate(control);
    if (e.type == Input::Context) {
        if (line.kind == StageKind::Artwork && view.selection.size() == 1) {
            focus_bank(line.track.first, line.track.second);
            timing_menu(control, e.position, line.track.second, frame);
        } else
            stage_menu(control, e.position, line.id);
        return true;
    }
    if (toggle || extend)
        return true;
    if (e.clicks > 1) {
        edit_stage(line.id);
        return true;
    }
    if (line.kind == StageKind::Folder || line.kind == StageKind::Camera) {
        for (auto& [id, panel] : panels.layout.panels)
            if (panels.control(id, TimeStart) == control)
                panel.manual_page = true;
        if (!view.folded.erase(line.id))
            view.folded.insert(line.id);
        ++stage_epoch;
        rebuild = true;
        return true;
    }
    if (line.kind == StageKind::Video) {
        media_selection = line.media;
        open_media(line.media);
        return true;
    }
    return false;
}
void App::stage_line(ui::Painter& p, const StageLine& row, Rect box, bool vertical, bool active) {
    auto palette = ui::palette(scene().theme());
    const auto& opts = stage_options();
    auto ink = active ? palette.accent : palette.ink;
    auto selected = opts.selection.contains(row.id);
    if (selected || active)
        p.control(box, palette.hover, 4, true);
    else
        p.control(box, palette.elevated, 3);
    if (!row.id) {
        p.text(box, tr("stage.show"), palette.accent, 11, ui::Align::Center);
        return;
    }
    bool video = row.kind == StageKind::Video;
    auto t = video ? project.media().find(row.media) : nullptr;
    auto mark = video                          ? (t && t->locked ? Glyph::LayerLock
                                                  : row.audio    ? Glyph::Sound
                                                                 : Glyph::Movie)
                : opts.folded.contains(row.id) ? Glyph::Expand
                                               : Glyph::Down;
    if (!video) {
        glyph(p, {box.x, box.y, 18, box.h}, track_eye(row) ? Glyph::Eye : Glyph::EyeOff, ink, 14);
        box.x += 18;
        box.w -= 18;
    }
    float inset = vertical || video ? 0 : std::min(row.level * 8.f, box.w * .25f);
    box.x += inset;
    box.w -= inset;
    glyph(p, {box.x, box.y, 18, box.h}, mark, t && t->locked ? ui::Color::rgb(0xd99c41) : ink, 13);
    box.x += 18;
    box.w -= 18;
    if (t && !row.audio && t->view == MediaView::Underlay) {
        glyph(p, {box.x + 4, box.y, 18, box.h}, track_eye(row) ? Glyph::Eye : Glyph::EyeOff, ink, 14);
        box.x += 24;
        box.w -= 24;
    }
    if (!video && box.w > 74) {
        glyph(p, {box.x, box.y, 20, box.h}, row.kind == StageKind::Camera ? Glyph::Photo : Glyph::Folder, ink, 14);
        box.x += 21;
        box.w -= 21;
    }
    p.text(box, row.title, ink, 11, ui::Align::Left);
}
void App::stage_marker(ui::Painter& p, const StageLine& row, Rect strip, bool vertical, std::size_t first,
                       std::size_t count, double pan, double step) {
    auto c = ui::palette(scene().theme());
    float length = vertical ? strip.h : strip.w;
    auto piece = [&](float offset, float size) {
        auto r = strip;
        if (vertical) {
            r.y += offset;
            r.h = size;
        } else {
            r.x += offset;
            r.w = size;
        }
        return r;
    };
    auto viewer = p.clipped(strip);
    if (row.kind != StageKind::Artwork) {
        auto backdrop = c.panel;
        if (p.has_material())
            backdrop.a = .18f;
        viewer.box(strip, backdrop);
        if (row.kind == StageKind::Video) {
            auto t = project.media().find(row.media);
            if (!t)
                return;
            auto rate = project.frame_rate();
            auto start = row.audio ? t->sound_start.value_or(t->start) : t->start;
            if (media_drag && media_drag->id == row.media && media_drag->moved &&
                media_drag->sound == (row.audio && t->sound_start.has_value()))
                start =
                    int(std::clamp(double(media_drag->start) + media_drag->across, double(INT_MIN), double(INT_MAX)));
            auto duration = t->info.seconds - (t->trim + t->trim_fraction) / rate;
            if (t->duration)
                duration = std::min(duration, t->duration);
            auto last = start + std::max(1., std::ceil(duration * rate - 1e-8));
            float begin = std::clamp(float((start - double(first) - pan) * step), 0.f, length);
            float end = std::clamp(float((last - first - pan) * step), begin, length);
            bool enabled = row.audio ? !t->muted && t->gain > 0 : t->visible && t->opacity > 0;
            auto fill = ui::Color::rgb(row.audio ? 0x288875 : 0x4369a5, enabled ? .94f : .37f);
            const auto range = std::to_string(std::int64_t(start) + 1) + "–" + std::to_string(std::int64_t(last));
            auto caption = range + "   " + t->name;
            if (end > begin) {
                auto span = piece(begin, end - begin);
                viewer.box(span, fill, 3, c.accent, media_selection == row.media ? 1 : 0);
                auto label = span.inset(3);
                auto text = viewer.clipped(span);
                if (vertical)
                    text.vertical_text(label, caption, ui::Color::rgb(0xffffff), 11);
                else
                    text.text(label, caption, ui::Color::rgb(0xffffff), 11);
            }
            if (end - begin < 55 && length > 110) {
                auto space =
                    begin >= length - end ? piece(3, std::max(0.f, begin - 4)) : piece(end + 4, length - end - 4);
                if (vertical)
                    viewer.vertical_text(space, range, c.secondary, 11);
                else
                    viewer.text(space, range, c.secondary, 11);
            }
        } else {
            const bool camera = row.kind == StageKind::Camera;
            viewer.box(strip, ui::Color::rgb(camera ? 0x719df2 : 0x8595ae, camera ? .22f : .11f));
            if (!row.id) {
                viewer.text(strip, row.title, c.secondary, 12, ui::Align::Center);
                return;
            }
            for (auto f = first; f < first + count; ++f) {
                float pos = float((double(f - first) - pan) * step);
                if (f % 6 == 0)
                    viewer.box(piece(pos, 1), c.edge);
            }
        }
    }
    if (row.audio)
        return;
    const auto* node = project.stage().find(row.id);
    if (!node || !node->motion.keyed())
        return;
    float last = -100;
    std::set<double> times;
    for (auto& curve : node->motion.channels) {
        auto it = std::ranges::lower_bound(curve.keys, double(first) - .5, {}, &MotionKey::frame);
        for (; it != curve.keys.end() && it->frame < first + count + .5; ++it)
            times.insert(it->frame);
    }
    for (auto time : times) {
        float center = float((time - first + .5 - pan) * step);
        if (center - last < 3)
            continue;
        last = center;
        auto x = vertical ? strip.x + strip.w - 5 : strip.x + center;
        auto y = vertical ? strip.y + center : row.kind == StageKind::Artwork ? strip.y + 5 : strip.y + strip.h * .5f;
        auto fill = ui::Color::rgb(0xf3b340);
        for (int k = -4; k <= 4; ++k) {
            float half = 4 - std::abs(k);
            viewer.box({x - half - .5f, y + k - .5f, 2 * half + 1, 1}, std::abs(k) == 4 ? c.ink : fill);
        }
    }
}
}  // namespace retas::studio
