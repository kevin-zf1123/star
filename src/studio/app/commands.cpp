#include "../render/lettering.hpp"
#include "../drawing_planes.hpp"
#include "app.hpp"
#include "vector_target.hpp"
#include "retas/filter_tools.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
void App::move_frame(int direction) {
    if (motion) {
        motion_step(direction, false);
        return;
    }
    if (gesture || opening.valid() || !project.sheet())
        return;
    playing = false;
    const auto count = std::size_t(project.sheet()->data().general.frame_count);
    seek((frame + count + (direction > 0 ? 1 : count - 1)) % count);
}
void App::activate(DrawingId id) {
    if (motion)
        motion_stop();
    if (gesture || opening.valid())
        return;
    file_view.open = false;
    draft_row.reset();
    playing = false;
    for (auto& [id, v] : panels.layout.panels)
        if (v.kind == Panel::Filmstrip)
            v.manual_page = false;
    if (auto at = project.locate(id, bank); at && project.displayed(at->bank, at->track, at->frame) == id) {
        bank = at->bank;
        track = at->track;
        seek(at->frame);
    } else {
        project.activate(id);
        unbound = true;
        message(tr("commands.outside_the_current_sheet") + project.active().name);
        resolve_tool();
        refresh();
    }
}
void App::close_drawing() {
    if (gesture || helper_drag || dragging || dialog || opening.valid())
        return;
    if (file_view.open) {
        show_files(false);
        return;
    }
    if (xview.open) {
        toggle_sheet();
        return;
    }
    if (motion)
        motion_stop();
    if (!project.active_id() || project.blank())
        return;
    if (in_light_page())
        return_preview();
    auto id = project.active_id();
    const auto name = project.active().name;
    closed_tabs.insert(id);
    auto list = project.drawings();
    auto active = std::size_t(&project.active() - list.data());
    // Prefer the next open tab, then the closest open tab on the left.
    for (auto i = active + 1; i < list.size(); ++i)
        if (!closed_tabs.contains(list[i].id)) {
            activate(list[i].id);
            return;
        }
    for (auto i = active; i > 0; --i)
        if (!closed_tabs.contains(list[i - 1].id)) {
            activate(list[i - 1].id);
            return;
        }
    project.hide_drawing();
    update_caption();
    cancel();
    message(name + " · " + tr("tabs.reopen"));
    rebuild = true;
}
void App::step(int direction) {
    if (motion) {
        motion_step(direction, true);
        return;
    }
    if (gesture || opening.valid())
        return;
    playing = false;
    if (auto* sheet = project.sheet(); sheet && !unbound) {
        auto count = std::size_t(sheet->data().general.frame_count);
        for (std::size_t n = 1; n < count; ++n) {
            const auto f = (frame + (direction < 0 ? count - n : n)) % count;
            if (!(layers(sheet->data(), bank).at(track).cells.at(f).marker & 1))
                continue;
            auto id = project.displayed(bank, track, f);
            if (id && (project.blank() || *id != project.active_id())) {
                seek(f);
                return;
            }
        }
        return;
    }
    if (project.active_id())
        if (auto id = project.neighbor(project.active_id(), direction, true))
            activate(*id);
}
void App::seek(std::size_t f) {
    if (motion)
        motion_stop();
    if (gesture || !project.sheet())
        return;
    edit_draft.reset();
    draft_row.reset();
    if (xview.open) {
        focus_cell({bank, track, f});
        return;
    }
    if (frame != f)
        preload_direction = f > frame ? 1 : -1;
    const bool visible = project.seek_display(bank, track, f);
    frame = f;
    unbound = false;
    for (auto& [id, v] : panels.layout.panels)
        if (v.kind == Panel::Filmstrip)
            v.manual_page = false;
    if (!visible && project.unlinked(bank, track, frame)) {
        message(tr("files.relink_hint"));
    } else if (!visible) {
        message(held_label(project.sheet()->data(), bank, track, frame, project.encoding())
                    ? tr("commands.drawing_number_not_found_check_the_candidates")
                    : tr("commands.blank_exposure"));
        if (!playing && !suppress_mapping)
            offer_mapping();
    } else {
        message(tr("commands.frame") + std::to_string(frame + 1) + "  ·  " + project.active().name,
                !panels.layout.liquid || !project.production() || motion);
        resolve_tool();
    }
    refresh();
}
bool App::supports(const Subtool& slot) const {
    const auto target = slot.target();
    if (timeline_drag(slot.options.process.output) && !project.sheet())
        return false;
    if (target == Tool::Ink && !slot.options.ink_style)
        return false;
    return supports_output(target, &slot);
}
bool App::supports(Tool tool) const {
    if (auto* active = keys.slot(keys.current(tool)))
        return supports(*active);
    return (tool != Tool::Ink || options.ink_style) && supports_output(tool);
}
std::optional<std::string_view> App::tool_choice(Tool group, std::string_view id) const {
    if (!id.empty()) {
        // A named binding is exact, even when the group's last member used
        // a different output. A missing tip must never paint a substitute.
        auto* slot = keys.slot(id);
        if (slot && slot->tool == group && slot->selectable())
            return slot->id;
        return std::nullopt;
    }
    if (auto* selected = keys.slot(keys.current(group))) {
        if (selected->selectable())
            return std::string_view{};
    } else if (group != Tool::Ink || options.ink_style)
        return std::string_view{};
    for (auto& item : keys.subtools)
        if (item.tool == group && item.selectable())
            return item.id;
    return std::nullopt;
}
bool App::artwork_visible() const {
    if (!project.active_id() || project.blank())
        return false;
    const auto& data = project.active().document->data;
    const auto* plane = data.active_plane();
    if (!plane || !plane->common.flags[1] || !plane->common.opacity)
        return false;
    const auto& layer = data.layers.at(data.current_layer);
    if (!layer.common.flags[1] || !layer.common.opacity || !layer.appearance.visible())
        return false;
    if (project.sheet() && (!unbound || draft_row) && !paging_source && !preview_source) {
        auto which = draft_row ? ScoreBank::Derived : bank;
        const auto row = timeline_row();
        const auto& list = stage_listing();
        auto* node = list.tree.track(which, row);
        if (node && project.displayed(which, row, frame) == project.active_id()) {
            if (!stage_shown({which, row}) || !node->look.opacity || !node_eye(*node, frame))
                return false;
        }
    }
    return true;
}
bool App::supports_output(Tool tool, const Subtool* source) const {
    if (tool == Tool::LightMove)
        return can_move_reference();
    if (tool == Tool::Move && project.active_id() &&
        (!source || (source->output() && source->output()->output == Output::LayerMove)) &&
        std::ranges::any_of(placement_targets(),
                            [](const auto& t) { return t.first.kind != ReferenceTarget::Kind::LightTable; }))
        return true;
    if (!project.active_id() || project.blank())
        return false;
    const auto& d = project.active().document->data;
    auto plane = d.active_plane();
    if (tool == Tool::Hand || tool == Tool::Zoom || tool == Tool::Rotate || tool == Tool::Dropper)
        return true;
    if (tool == Tool::Move && source && source->options.process.output == Output::GridMove)
        return project.editable();
    if (tool == Tool::Rectangle)
        return project.editable();
    if (tool == Tool::Trace || tool == Tool::Ruler || tool == Tool::SelectRegion || tool == Tool::LayerPick)
        return project.editable();
    if (tool == Tool::Wand)
        return project.editable() && can_select_wand(d);
    if (!artwork_visible())
        return false;
    // Losing an edited mask on undo must not turn the next dab into paint
    // on the owner's original drawing.
    if (plane && mask_target && mask_target == d.layers.at(d.current_layer).common.runtime_identity &&
        !painting_mask(tool))
        return false;
    if (plane && d.layers.at(d.current_layer).appearance.effects.adjustment && !painting_mask(tool))
        return false;
    if (tool == Tool::Object || tool == Tool::Text)
        return project.editable();
    if (source && multiple_vectors(tool, source->options.process) && project.editable() && d.dga)
        return std::ranges::any_of(d.layers, [](const Layer& layer) {
            return std::ranges::any_of(layer.planes, [&](const Plane& plane) { return eligible_vector(layer, plane); });
        });
    if (!plane)
        return false;
    if (project.editable() && !checked_art().empty() && (tool == Tool::Transform || tool == Tool::Liquify))
        return !selected_art(d, checked_art(), tool == Tool::Transform ? ArtUse::Transform : ArtUse::Warp).empty();
    const auto& owner = d.layers.at(d.current_layer);
    if (owner.opaque || plane->opaque || !owner.common.flags[1] || !plane->common.flags[1])
        return false;
    const bool line = d.dga && (plane->family == 0x21210001 || plane->family == 0x21220001);
    if (tool == Tool::Inspect)
        return line && (owner.family == 0x22100000 || owner.family == 0x24400000);
    if (!project.editable() || owner.common.flags[0] || plane->common.flags[0] || owner.appearance.group_locked ||
        !owner.appearance.visible() ||
        (owner.appearance.lock_alpha && !painting_mask(tool) &&
         ((!plane->raster || !plane->raster->can_edit()) || tool == Tool::Eraser || tool == Tool::Bucket ||
          tool == Tool::Transform || tool == Tool::Move)))
        return false;
    if (tool == Tool::FillRegion && (painting_mask(tool) || line_bitmap_scale(owner, *plane))) {
        if (!painting_mask(tool) && owner.appearance.lock_alpha)
            return false;
        return !source ||
               (source->options.process.area != AreaRule::Particles && !contours(source->options.process.output));
    }
    if (painting_mask(tool))
        return true;
    if (tool == Tool::Ink && source && source->options.ink_style && owner.appearance.lock_alpha) {
        const auto op = source->options.ink_style->blend;
        if (op == brush::Composite::Erase || op == brush::Composite::CompareErase)
            return false;
    }
    if (tool == Tool::Redraw)
        return line;
    if (tool == Tool::Liquify)
        return line || (plane->raster && (plane->raster->can_edit() ||
                                          (owner.common.resolution == d.base.dpi && line_bitmap_scale(owner, *plane))));
    if (tool == Tool::Figure || tool == Tool::Effects || tool == Tool::Comic)
        return line || (plane->raster && plane->raster->can_edit());
    if (tool >= Tool::Mix)
        return plane->raster && plane->raster->can_edit();
    if (tool == Tool::Dust)
        return can_apply_filter_tool(d, FilterToolKind::Dust);
    if (tool == Tool::Transform)
        return true;
    if (tool == Tool::Ink)
        return line || (plane->raster && (plane->raster->can_edit() || line_bitmap_scale(owner, *plane)));
    if (tool == Tool::Smooth)
        return can_stylos_line_smooth(d);
    if (tool == Tool::Join)
        return line && can_apply_joint_line(d, source ? source->options.joint : keys.joint);
    if (tool == Tool::Line || tool == Tool::Curve || tool == Tool::Shape || tool == Tool::Polyline)
        return line || (plane->raster && plane->raster->can_edit());
    if (tool == Tool::Move)
        return true;
    if (tool == Tool::SelectLine)
        return line;
    const bool brushable = plane->raster && (plane->raster->can_edit() || line_bitmap_scale(owner, *plane));
    if (tool == Tool::Pen)
        return brushable || line;
    if (tool == Tool::Push)
        return line && can_stylos_line_push(d);
    if (tool == Tool::Width)
        return line && can_apply_line_volume(d, source ? source->options.width : options.width);
    if (tool == Tool::Eraser)
        return line || bool(plane->raster);
    if (tool == Tool::Bucket)
        return plane->raster || plane->family == 0x22100001 || plane->family == 0x22100002;
    return (tool == Tool::Brush || tool == Tool::Pencil) && brushable;
}
Tool App::drawing_tool() const {
    if (options.erase_ink && tool_choice(Tool::Ink))
        return Tool::Ink;
    return tool_choice(Tool::Pen) ? Tool::Pen : Tool::Ink;
}
void App::resolve_tool() {
    options.tool = preferred_tool;
    cursor_dirty = true;
}
void App::select_tool(Tool next) {
    if (motion && keys.target(next) != Tool::Hand && keys.target(next) != Tool::Zoom &&
        keys.target(next) != Tool::Rotate)
        leave_motion();
    size_preview.until = {};
    if (popup_view && panels.layout.panels.at(popup_view).kind != Panel::Subtools)
        close_popup_panel();
    auto choice = tool_choice(next);
    if (!choice) {
        message(tr("commands.tool_unavailable_for_this_drawing_or_mode"));
        return;
    }
    if (!choice->empty())
        keys.select(*choice, options);
    if (free_transform && free_transform->lighting() && transform_current() && keys.target(next) == Tool::LightMove &&
        keys.target(options.tool) == Tool::LightMove)
        return;
    cancel_transform();
    cancel();
    if (next == Tool::Pen || next == Tool::Ink || next == Tool::Pencil || next == Tool::Brush)
        options.erase_ink = next == Tool::Ink;
    if (next == Tool::Eraser && (options.tool == Tool::Pen || options.tool == Tool::Ink ||
                                 options.tool == Tool::Pencil || options.tool == Tool::Brush))
        liquid.last_brush = options.tool;
    if (next == Tool::Pen || next == Tool::Ink || next == Tool::Pencil || next == Tool::Brush)
        liquid.last_brush = next;
    const auto& group = tool_family(next);
    auto fixed = [this](const OrbGroup& candidate) {
        return std::ranges::any_of(panels.layout.orbs,
                                   [&](const auto& entry) { return entry.second.tool_group == candidate.tag; });
    };
    if (!fixed(group))
        liquid.unpinned_group = group.tag;
    else if (!fixed(tool_family(options.tool)))
        liquid.unpinned_group = tool_family(options.tool).tag;
    auto& last = liquid.last_member[group.tag];
    last = {next, std::string(keys.current(next)), {}};
    const auto* selected = keys.slot(last.slot);
    keys.last_choice[class_key(group.tag)] = last.key();
    keys.last_choice[toolbox_id(selected ? selected->shelf() : next,
                                selected ? std::string_view(selected->shelf_group) : std::string_view{})] = last.key();
    if (keys.target(next) == Tool::Liquify) {
        if (auto slot = keys.slot(keys.current(next)); slot && slot->options.process.gpu)
            strokes.warm_liquify();
    }
    options.tool = preferred_tool = next;
    cursor_dirty = true;
    if (keys.target(next) != Tool::Object)
        object_edit.reset();
    if (auto* slot = keys.slot(keys.current(next));
        slot && slot->options.process.output == Output::GridMove && project.active_id() && !project.blank())
        project.active().document->grid.enabled = true;
    if (!options.live_antialias)
        strokes.warm_fill(project, keys.target(next), options.process);
    if (keys.target(next) == Tool::Transform && keys.transform_mode == 4 && supports(next))
        begin_transform(false);
    if (keys.target(next) == Tool::LightMove && supports(next))
        begin_transform(true);
    if (layer_move_tool())
        if (auto target = layer_move_target())
            begin_transform(true, target);
    if (keys.target(next) == Tool::Inspect) {
        if (!panels.layout.liquid)
            show_panel(Panel::Properties);
        message(tr("commands.pick_a_segment_blue_endpoints_orange_control_purple"));
    }
    rebuild = true;
}
int App::command(unsigned op) {
    if (motion && op != RETAS_PREVIOUS && op != RETAS_NEXT)
        leave_motion();
    if ((op == RETAS_UNDO || op == RETAS_REDO) && !gesture && !dragging && !opening.valid() && !dialog &&
        !file_view.modal() && replay_edit(op == RETAS_REDO))
        return RETAS_OK;
    if (file_view.open && (op == RETAS_UNDO || op == RETAS_REDO))
        return RETAS_DENIED;
    if (gesture || dragging || opening.valid() || !project.active_id() || dialog)
        return RETAS_DENIED;
    if (op != RETAS_PREVIOUS && op != RETAS_NEXT && !project.editable())
        return RETAS_DENIED;
    playing = false;
    auto& d = *project.active().document;
    switch (op) {
    case RETAS_PREVIOUS:
        step(-1);
        break;
    case RETAS_NEXT:
        step(1);
        break;
    case RETAS_UNDO:
    case RETAS_REDO: {
        const bool redo = op == RETAS_REDO;
        if (!(redo ? d.can_redo() : d.can_undo()))
            return RETAS_DENIED;
        const auto before = project.key(project.active_id());
        strokes.history_step(project, redo ? StrokeQueue::HistoryStep::Redo : StrokeQueue::HistoryStep::Undo);
        while (d.has_floating_selection() && (redo ? d.can_redo() : d.can_undo())) {
            if (redo)
                d.redo();
            else
                d.undo();
        }
        lettering::prepare(d.data, project.encoding());
        replay_paint(before, redo);
        refresh();
        break;
    }
    case RETAS_SELECT_PEN:
    case RETAS_SELECT_ERASER:
    case RETAS_SELECT_BUCKET: {
        auto target = op == RETAS_SELECT_PEN ? Tool::Pen : op == RETAS_SELECT_BUCKET ? Tool::Bucket : Tool::Eraser;
        if (!tool_choice(target))
            return RETAS_DENIED;
        select_tool(target);
        break;
    }
    default:
        return RETAS_INVALID;
    }
    return RETAS_OK;
}
void App::choose_tool(Tool tool, std::string_view subtool) {
    auto pick = tool_choice(tool, subtool);
    if (!pick) {
        message(tr("commands.tool_unavailable_on_this_plane") + tool_name(tool));
        return;
    }
    if (!pick->empty())
        keys.select(*pick, options);
    select_tool(tool);
    if (auto* slot = keys.slot(keys.current(tool)))
        message(display_title(slot->title) + "   " + keys.shortcut(tool));
}
}  // namespace retas::studio
