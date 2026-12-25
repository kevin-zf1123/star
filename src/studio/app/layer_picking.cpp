#include "app.hpp"
#include "../../document/layer_groups.hpp"
#include "../../tools/layer_actions.hpp"
#include "../../tools/layer_selection.hpp"
#include <algorithm>
#include <chrono>

namespace retas::studio {
// A pen can reach the canvas while a large thumbnail's full-resolution
// coverage is still being read. Replay that contact (or a following edit
// shortcut) only after its selection has been published on this drawing.
bool App::defer_layer_input(const ui::Event& e, bool shortcut) {
    auto& read = layer_read;
    if (!read.job.valid() || project_serial != read.serial || project.active_id() != read.key.id || dialog ||
        scene().modal() || scene().popup() || in_panel_context)
        return false;
    if (read.input.empty()) {
        if (shortcut) {
            if (e.type != ui::Input::KeyDown ||
                (scene().focused() && scene().get(scene().focused()).kind == ui::Kind::TextField))
                return false;
        } else if (e.type != ui::Input::Down || scene().hit(e.position, e.surface) != Canvas)
            return false;
    }
    read.input.emplace_back(e, shortcut);
    return true;
}

void App::read_layer_region(std::size_t layer, std::uint64_t group, bool mask) {
    if (!project.editable() || gesture || helper_drag || motion || opening.valid())
        return;
    auto& read = layer_read;
    const auto key = project.key(project.active_id());
    if (read.job.valid()) {
        read.stop.request_stop();
        read.next = [this, serial = project_serial, key, layer, group, mask] {
            if (serial == project_serial && project.active_id() == key.id && project.current(key))
                read_layer_region(layer, group, mask);
        };
        return;
    }
    auto& doc = *project.active().document;
    LayerSelection source(doc.data, layer, group, mask);
    read.label = tr(mask ? "layers.maskSelection" : "layers.alphaSelection");
    if (source.small()) {
        select_region(source.read(), read.label);
        refresh();
        return;
    }
    read.serial = project_serial;
    read.key = key;
    read.selection = doc.region_selection_generation();
    read.stop = {};
    read.job = std::async(std::launch::async,
                          [source = std::move(source), stop = read.stop.get_token(), wake = window->waker()] {
                              auto result = source.read(stop);
                              if (wake)
                                  wake();
                              return result;
                          });
}

void App::poll_layer_region() {
    using namespace std::chrono_literals;
    auto& read = layer_read;
    if (!read.job.valid())
        return;
    const bool current = project_serial == read.serial && project.active_id() == read.key.id &&
                         project.current(read.key) && project.editable() && !gesture && !helper_drag && !motion &&
                         !opening.valid() && project.active().document->region_selection_generation() == read.selection;
    if (!current)
        read.stop.request_stop();
    if (read.job.wait_for(0s) != std::future_status::ready)
        return;
    auto input = std::exchange(read.input, {});
    try {
        auto area = read.job.get();
        if (current && !read.stop.stop_requested()) {
            select_region(std::move(area), read.label);
            refresh();
            for (auto& [event, shortcut] : input) {
                deferred.emplace_back(
                    [this, serial = read.serial, id = read.key.id, e = std::move(event), key = shortcut] {
                        if (serial == project_serial && project.active_id() == id && (!key || !keyboard(e)))
                            scene().dispatch(e);
                    });
            }
        }
    } catch (const std::exception& e) {
        if (current && !read.stop.stop_requested())
            message(tr(e.what()));
    }
    if (auto next = std::exchange(read.next, {})) {
        next();
        if (read.job.valid())
            read.input = std::move(input);
    }
}

void App::pick_mask(ui::Id view, std::size_t layer, std::uint64_t group, bool toggle) {
    if (!project.editable() || gesture || helper_drag || motion || opening.valid())
        return;
    auto& doc = *project.active().document;
    auto& d = doc.data;
    auto& panel = panels.layout.panels.at(view);
    auto changed = [this] {
        resolve_tool();
        refresh();
    };
    if (group) {
        auto at = std::ranges::find(d.groups, group, &LayerGroup::id);
        if (at == d.groups.end() || !at->mask || at->locked)
            return;
        const auto name = at->name;
        if (toggle || !at->mask_enabled)
            edit_folder(doc, group, FolderAction::MaskEnabled);
        if (toggle)
            return changed();
        cancel_transform();
        // A folder has page coordinates. Reuse an editable child for the
        // stroke queue's drawing token without exposing hidden children.
        const folders::Tree tree(d);
        auto member = std::ranges::find_if(d.layers, [&](const Layer& l) {
            if (!tree.contains(group, l.appearance.group) || l.opaque || !l.common.flags[1] || l.common.flags[0] ||
                !l.common.opacity || !l.appearance.visible() || l.appearance.group_locked || l.current_plane < 0 ||
                std::size_t(l.current_plane) >= l.planes.size())
                return false;
            const auto& p = l.planes[l.current_plane];
            return !p.opaque && !p.common.flags[0] && p.common.flags[1] && p.common.opacity;
        });
        if (member != d.layers.end())
            project.select_plane(std::size_t(member - d.layers.begin()), member->current_plane, false);
        panel.editing_group = group;
        panel.group_name = name.empty() ? tr("layers.folder_name") + " " + std::to_string(group) : name;
    } else {
        const auto& owner = d.layers.at(layer);
        const auto& a = owner.appearance;
        if (owner.opaque || !a.mask || owner.common.flags[0] || a.group_locked)
            return;
        const bool linked = a.mask_source.has_value();
        if (toggle || !a.mask_enabled)
            doc.transact(
                "@layers.showMask",
                [layer](auto& data) {
                    auto& style = data.layers.at(layer).appearance;
                    style.mask_enabled = !style.mask_enabled;
                },
                HistorySelection::PreserveCurrent);
        if (toggle || linked)
            return changed();
        cancel_transform();
        const auto index = d.layers.at(layer).current_plane;
        if (index < 0 || std::size_t(index) >= d.layers.at(layer).planes.size())
            return changed();
        project.select_plane(layer, index, false);
        panel.editing_group = 0;
    }
    reset_art_checks();
    panel.check_anchor = {};
    if (group)
        art_checks[project.active_id()].groups.insert(group);
    media_selection = 0;
    mask_target = d.layers.at(d.current_layer).common.runtime_identity;
    mask_effect = {group, 0};
    if (!painting_mask(options.tool))
        select_tool(drawing_tool());
    changed();
}
}  // namespace retas::studio
