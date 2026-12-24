#include "app.hpp"
#include "../../tools/layer_actions.hpp"
#include <algorithm>
#include <chrono>

namespace retas::studio {
namespace {
using MatteChannel = MaskSource::Channel;
using Source = MaskSource::Kind;
std::string channel_title(MatteChannel c) {
    constexpr const char* labels[]{"matte.alpha", "matte.luma", "matte.red", "matte.green", "matte.blue"};
    return tr(labels[unsigned(c)]);
}
std::string mask_name(App& app, const MaskChoice& source) {
    const auto& d = app.project.active().document->data;
    if (source.link.kind == Source::Layer) {
        for (std::size_t i = 0; i < d.layers.size(); ++i)
            if (d.layers[i].common.runtime_identity == source.layer)
                return std::to_string(i + 1) + "   " + app.layer_title(i);
    } else if (source.link.kind == Source::Group) {
        auto f = std::ranges::find(d.groups, source.link.id, &LayerGroup::id);
        if (f != d.groups.end())
            return f->name.empty() ? tr("layers.folder_name") + " " + std::to_string(f->id) : f->name;
    } else {
        const auto& drawing = app.project.drawing(source.drawing);
        const auto bank = drawing.bank ? tr(*drawing.bank == ScoreBank::Primary ? "film.key" : "film.inbetween") : "";
        return bank + "  " + drawing.track + " · " + drawing.name;
    }
    return tr("matte.unavailable");
}
}  // namespace
void App::choose_mask(fx::Target effect) {
    if (!project.editable() || gesture || helper_drag || free_transform || motion)
        return;
    if (masks.busy()) {
        message(tr("matte.busy"));
        return;
    }
    auto& d = project.active().document->data;
    if (d.current_layer < 0)
        return;
    auto& l = d.layers.at(d.current_layer);
    if (l.opaque || l.common.flags[0])
        return;
    MaskPicker pick;
    pick.choices = mask_choices(project, project.active_id(), d.current_layer, effect.group);
    if (pick.choices.empty()) {
        message(tr("matte.needSource"));
        return;
    }
    const auto* node = effect_at(d, d.current_layer, effect);
    if (effect && !node)
        return;
    const auto& stored = node ? node->mask_source : l.appearance.mask_source;
    auto index = std::size_t{};
    if (stored) {
        for (std::size_t i = 0; i < pick.choices.size(); ++i) {
            auto link = pick.choices[i].link;
            link.channel = stored->channel;
            if (link == *stored) {
                index = i;
                break;
            }
        }
    }
    pick.index = index;
    pick.edit = {project.key(project.active_id()),
                 l.common.runtime_identity,
                 pick.choices[index],
                 bool(stored && (node ? node->mask_inverted : l.appearance.mask_inverted)),
                 true,
                 effect};
    pick.type = unsigned(pick.edit.source.link.kind);
    if (stored)
        pick.edit.source.link.channel = stored->channel;
    close_popup_panel();
    mask_picker = std::move(pick);
    rebuild = true;
}
void App::mask_dialog(ui::Rect screen) {
    if (!mask_picker || !project.current(mask_picker->edit.target) ||
        project.active_id() != mask_picker->edit.target.id) {
        mask_picker.reset();
        return;
    }
    auto& m = *mask_picker;
    auto close = [this] {
        mask_picker.reset();
        rebuild = true;
    };
    const float w = std::min(492.f, screen.w - 20), h = std::min(387.f, screen.h - 14);
    ui::Widget box{Dlg, 0, ui::Kind::Modal, {screen.x + (screen.w - w) / 2, screen.y + (screen.h - h) / 2, w, h}, 35};
    box.on_event = [close](auto&, auto, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            close();
    };
    put(std::move(box));
    label(27400, Dlg, {15, 6, w - 30, 35}, tr("matte.title"), 17);
    put({27401, Dlg, ui::Kind::Group, {4, 45, w - 8, h - 99}});
    const float span = w - 41;
    std::vector<unsigned> types;
    std::vector<std::string> type_names, entries;
    std::vector<std::size_t> indices;
    unsigned selected_type{}, selected_row{};
    constexpr const char* names[]{"matte.layer", "matte.group", "matte.drawing"};
    for (std::size_t i = 0; i < m.choices.size(); ++i) {
        auto type = unsigned(m.choices[i].link.kind);
        if (std::ranges::find(types, type) == types.end()) {
            if (type == m.type)
                selected_type = unsigned(types.size());
            types.push_back(type);
            type_names.push_back(tr(names[type]));
        }
        if (type == m.type) {
            if (i == m.index)
                selected_row = unsigned(entries.size());
            entries.push_back(mask_name(*this, m.choices[i]));
            indices.push_back(i);
        }
    }
    auto select = [this](std::size_t i) {
        auto& draft = *mask_picker;
        auto c = draft.edit.source.link.channel;
        draft.index = i;
        draft.edit.source = draft.choices.at(i);
        draft.edit.source.link.channel = c;
        draft.type = unsigned(draft.edit.source.link.kind);
        rebuild = true;
    };
    label(27402, 27401, {11, 0, 94, 31}, tr("matte.source"));
    dropdown(
        27403, 27401, {104, 0, span - 93, 32}, std::move(type_names), selected_type,
        [this, select, types](auto index) {
            auto& choices = mask_picker->choices;
            for (std::size_t i = 0; i < choices.size(); ++i)
                if (unsigned(choices[i].link.kind) == types.at(index)) {
                    select(i);
                    break;
                }
        },
        true);
    dropdown(
        27404, 27401, {11, 40, span, 35}, std::move(entries), selected_row,
        [select, indices](auto index) { select(indices.at(index)); }, true);
    std::vector<std::string> channels;
    for (auto i : {MatteChannel::Alpha, MatteChannel::Luma, MatteChannel::Red, MatteChannel::Green, MatteChannel::Blue})
        channels.push_back(channel_title(i));
    label(27405, 27401, {11, 85, 94, 32}, tr("matte.channel"));
    dropdown(
        27406, 27401, {104, 85, span - 93, 32}, std::move(channels), unsigned(m.edit.source.link.channel),
        [this](auto i) {
            mask_picker->edit.source.link.channel = MatteChannel(i);
            rebuild = true;
        },
        true);
    button(
        27407, 27401, {11, 128, (span - 6) / 2, 34}, tr("matte.invert"),
        [this] {
            mask_picker->edit.invert = !mask_picker->edit.invert;
            rebuild = true;
        },
        m.edit.invert);
    button(
        27408, 27401, {14 + span / 2, 128, (span - 6) / 2, 34}, tr("matte.follow"),
        [this] {
            mask_picker->edit.live = !mask_picker->edit.live;
            rebuild = true;
        },
        m.edit.live);
    label(27409, 27401, {11, 173, span, 41}, tr(m.edit.live ? "matte.followHelp" : "matte.singleHelp"), 12);
    label(27410, 27401, {11, 211, span, 38}, tr("matte.lumaHelp"), 12);
    if (!m.edit.effect &&
        project.active().document->data.layers.at(project.active().document->data.current_layer).appearance.mask)
        label(27411, 27401, {11, 250, span, 28}, tr("matte.replace"), 12);
    scene().set_vertical_scroll(27401, 280, 0);
    button(27412, Dlg, {12, h - 46, (w - 30) / 2, 35}, tr("dialogs.cancel"), close);
    button(
        27413, Dlg, {w / 2 + 3, h - 46, (w - 30) / 2, 35}, tr(m.edit.live ? "matte.bind" : "matte.snapshot"),
        [this, close] {
            auto edit = mask_picker->edit;
            close();
            submit_mask(std::move(edit));
        },
        true, !masks.busy());
}
void App::submit_mask(MaskEdit edit) {
    if (masks.busy())
        return;
    masks.cancel = std::stop_source{};
    masks.work = prepare_masks(project, std::move(edit), masks.cancel.get_token());
    masks.enabled = true;
    masks.notice.clear();
    message(tr("matte.busy"));
    rebuild = true;
}
void App::poll_masks(ProjectSession& session) {
    using namespace std::chrono_literals;
    auto& sync = session.masks;
    if (!sync.enabled)
        return;
    const bool active = &session == static_cast<ProjectSession*>(this);
    if ((active && (gesture || helper_drag || dragging || free_transform || opening.valid())) || session.shadows.busy())
        return;
    auto& p = session.project;
    try {
        if (sync.work.valid()) {
            if (sync.work.wait_for(0s) != std::future_status::ready)
                return;
            auto result = sync.work.get();
            bool requested = result.edit.has_value();
            if (std::ranges::any_of(result.versions, [&](auto& k) { return !p.current(k); })) {
                if (requested && active)
                    message(tr("matte.stale"));
                sync.pending = true;
            } else {
                sync.missing = result.missing;
                auto updates = publish_masks(p, std::move(result));
                sync.remember(p);
                sync.pending = false;
                sync.notice = sync.missing ? tr("matte.missing") : std::string{};
                for (auto id : updates) {
                    session.prepared.erase(id);
                    session.requested.erase(id);
                    if (active && frames)
                        frames->observe(p.key(id));
                    if (active && id != p.active_id())
                        request(id, false);
                }
                if (!updates.empty()) {
                    session.autosave.check_edit = true;
                    if (active) {
                        mask_target = 0;
                        composition.clear();
                        refresh();
                    }
                }
                if (active) {
                    if (!sync.notice.empty())
                        message(sync.notice);
                    else if (requested)
                        message(tr("matte.done"));
                    rebuild = true;
                }
            }
        }
        if (sync.pending || sync.changed(p)) {
            sync.pending = false;
            sync.cancel = std::stop_source{};
            sync.work = prepare_masks(p, {}, sync.cancel.get_token());
        }
    } catch (const std::exception& e) {
        sync.pending = false;
        sync.remember(p);
        sync.notice = tr(e.what());
        if (active) {
            message(sync.notice);
            rebuild = true;
        }
    }
}
}  // namespace retas::studio
