#include "app.hpp"
#include "../../tools/layer_actions.hpp"
#include "../../document/layer_groups.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace retas::studio {
namespace {
using A = LayerAction;
using ui::Id;
std::string hex_color(unsigned rgb) {
    std::string text = "#000000";
    for (int k = 6; k > 0; --k) {
        text[k] = "0123456789ABCDEF"[rgb & 15];
        rgb >>= 4;
    }
    return text;
}
}  // namespace
bool App::painting_mask(Tool t) const {
    if (!mask_target || !project.active_id() || project.blank() ||
        (t != Tool::Pen && t != Tool::Ink && t != Tool::Brush && t != Tool::Eraser && t != Tool::Pencil &&
         t != Tool::FillRegion))
        return false;
    auto& d = project.active().document->data;
    if (!d.active_plane())
        return false;
    auto& l = d.layers[d.current_layer];
    if (mask_effect || mask_effect.group) {
        for (auto id = mask_effect.group; id;) {
            auto g = std::ranges::find(d.groups, id, &LayerGroup::id);
            if (g == d.groups.end() || !g->visible || !g->opacity || g->locked)
                return false;
            if (!mask_effect && id == mask_effect.group && (!g->mask || !g->mask_enabled))
                return false;
            id = g->parent;
        }
        if (!mask_effect)
            return l.common.runtime_identity == mask_target;
        auto* node = effect_at(d, d.current_layer, mask_effect);
        return l.common.runtime_identity == mask_target && node && node->mask && !node->mask_source &&
               node->mask_enabled;
    }
    return l.common.runtime_identity == mask_target && l.appearance.mask && !l.appearance.mask_source &&
           l.appearance.mask_enabled;
}
void App::bind_opacity(ui::Widget& node, std::uint64_t folder, std::function<void(unsigned)> apply, bool percent) {
    node.on_event = [this, folder, apply = std::move(apply), percent,
                     initial = unsigned(node.value)](auto& s, Id id, const ui::Event& e) {
        using ui::Input;
        if (e.type != Input::Change && e.type != Input::Up && e.type != Input::Cancel)
            return;
        const auto n = e.type == Input::Cancel ? initial : unsigned(std::clamp(std::lround(s.get(id).value), 0l, 100l));
        s.set_value(id, n);
        if (percent)
            sync_text(27246, std::to_string(n) + "%");
        if (e.type == Input::Change && s.captured() == id) {
            preview_slider(id, [folder, n](DocumentData& data) {
                if (folder) {
                    folders::Tree tree(data);
                    tree.at(folder).value.opacity = std::uint8_t(n);
                    tree.publish(data);
                } else
                    data.layers.at(data.current_layer).common.opacity = int(n);
            });
            return;
        }
        discard_slider();
        if (e.type != Input::Cancel && n != initial)
            apply(n);
    };
}
void App::appearance_controls(float width, float& y, bool editable) {
    const auto& doc = *project.active().document;
    const auto& data = doc.data;
    const auto& layer = data.layers.at(data.current_layer);
    const auto& style = layer.appearance;
    auto identity = layer.common.runtime_identity;
    auto current = [this, identity] {
        if (!project.active_id() || project.blank() || !project.editable() || motion || gesture || helper_drag ||
            opening.valid() || free_transform)
            return false;
        const auto& d = project.active().document->data;
        return d.active_plane() && d.layers.at(d.current_layer).common.runtime_identity == identity;
    };
    auto execute = [this, current, identity](A action, unsigned value = 0u) {
        if (!current())
            return;
        auto& doc = *project.active().document;
        if (action == A::MergeDown) {
            layer_command("STUDIO_MERGE_DOWN");
            return;
        }
        if (action == A::Group && !checked_art().empty()) {
            try {
                create_folder(doc, {}, false, 0, &checked_art());
                reset_art_checks();
            } catch (const std::exception& e) {
                message(tr(e.what()));
                return;
            }
        } else if (!edit_layer(doc, action, value))
            return;
        if (action == A::AddMask) {
            mask_effect = {};
            mask_target = identity;
        }
        if (action == A::DropMask || action == A::ApplyMask || action == A::EnableMask || action == A::Lock ||
            action == A::MergeDown || action == A::TransferDown)
            mask_target = 0;
        resolve_tool();
        refresh();
    };
    const float w = std::max(1.f, width - 5);
    auto choose = [&](Id id, ui::Rect b, A action, const char* title, std::vector<std::string> names,
                      std::vector<unsigned> values, unsigned selected, bool swatches = false) {
        ui::Widget node{id, 27200, ui::Kind::Dropdown, b};
        node.accessible_name = node.tip = tr(title);
        node.items = std::move(names);
        node.enabled = editable && can_edit_layer(doc, action);
        node.flip_choices = true;
        if (swatches) {
            node.swatch_only = true;
            node.swatch_color_space = action == A::Tint;
            node.items.push_back(tr("picker.choose"));
            for (auto rgb : values)
                node.swatches.push_back(ui::Color::rgb(rgb & 0xffffff, rgb > 0xffffff ? 0.f : 1.f));
        }
        auto found = std::ranges::find(values, selected);
        if (found != values.end())
            node.value = double(found - values.begin());
        node.on_event = [this, execute, action, selected, swatches, values = std::move(values)](auto& s, Id id,
                                                                                                const auto& e) {
            if (e.type != ui::Input::Change)
                return;
            const auto n = std::size_t(s.get(id).value);
            if (swatches && n == values.size()) {
                choose_color(selected > 0xffffff ? ink_colors[ink_index] : selected, action == A::Tint,
                             [execute, action](unsigned rgb) { execute(action, rgb); });
            } else
                execute(action, values.at(n));
        };
        put(std::move(node));
    };
    auto colors = [&](Id id, ui::Rect b, A action, unsigned selected, const char* name) {
        std::vector<unsigned> list;
        std::vector<std::string> names;
        auto add = [&](unsigned color, std::string_view text) {
            if (std::ranges::find(list, color) != list.end())
                return;
            list.push_back(color);
            names.emplace_back(text);
        };
        if (action != A::Tint)
            add(0x1000000u, tr("layers.noTag"));
        add(ink_colors[ink_index], tr("layers.currentInk"));
        for (auto color : {0xff5b5b, 0xff9e60, 0xffd956, 0x72ce63, 0x3dc4b9, 0x45cce8, 0x4286d4, 0x785bec, 0xbc6ed9,
                           0xff87b5, 0x986a52, 0x838892, 0x000000, 0xffffff})
            add(color, hex_color(color));
        add(selected, hex_color(selected));
        choose(id, b, action, name, std::move(names), std::move(list), selected, true);
    };
    auto modes = [&](Id id, ui::Rect b, bool group) {
        std::vector<unsigned> list{0,  1,  2,  3,  4,  5,  7,  8, 9,  10, 11, 12, 14, 15,
                                   16, 21, 17, 18, 19, 20, 22, 6, 13, 36, 23, 24, 25, 26};
        std::vector<std::string> names;
        for (unsigned mode : list)
            names.push_back(tr("brush.blend." + std::to_string(mode)));
        if (group) {
            list.insert(list.begin(), LayerAppearance::pass_through);
            names.insert(names.begin(), tr("layers.through"));
        }
        choose(id, b, group ? A::GroupBlend : A::Blend, group ? "layers.groupBlend" : "layers.blend", std::move(names),
               std::move(list), group ? style.group_blend : style.blend);
    };
    auto opacity = [&](Id id, ui::Rect b, bool group) {
        auto action = group ? A::GroupOpacity : A::Opacity;
        ui::Widget node{id, 27200, ui::Kind::Slider, b};
        node.value = group ? style.group_opacity : layer.common.opacity;
        node.enabled = editable && can_edit_layer(doc, action);
        node.minimum = 0;
        node.maximum = 100;
        node.accessible_name = node.tip = tr(group ? "layers.groupOpacity" : "layers.opacity");
        bind_opacity(node, group ? style.group : 0, [execute, action](unsigned n) { execute(action, n); });
        put(std::move(node));
    };
    auto tool = [&](Id id, ui::Rect b, A action, Glyph symbol, const char* name, bool active = false) {
        icon(
            id, 27200, b, symbol, tr(name), [execute, action] { execute(action); }, active,
            editable && can_edit_layer(doc, action), 18);
    };
    float swatch = std::min(w * .32f, 48.f);
    if (mask_target == identity && mask_effect) {
        auto* n = effect_at(data, data.current_layer, mask_effect);
        auto title = tr("fx.maskDone");
        if (n && n->mask)
            title += " · " + tr("fx.op." + std::string(fx::describe(n->op).key));
        button(
            25632, 27200, {5, y, w, 31}, title,
            [this] {
                mask_effect = {};
                mask_target = 0;
                resolve_tool();
                rebuild = true;
            },
            true);
        y += 35;
    }
    bool wide = w >= 236;
    colors(25601, {5, y, swatch, 30}, A::Label, style.label.value_or(0x1000000), "layers.tag");
    float length = wide ? w * .43f : w - swatch - 4;
    modes(25602, {swatch + 9, y, length, 30}, false);
    if (!wide)
        y += 32;
    const float left = wide ? swatch + length + 13 : 5;
    opacity(25603, {left, y, width - left, 30}, false);
    y += 33;
    // Keep the layer actions and their color picker together. Below six
    // usable targets per line, wrap the related actions instead of shrinking.
    const bool wrap = w - swatch - 5 < 6 * 26;
    const float pitch = std::min(37.f, (w - swatch - 5) / (wrap ? 3 : 6));
    const auto cell = [&](int n) {
        const bool first = wrap && n < 3;
        const auto step = first ? std::min(37.f, w / 3) : pitch;
        return ui::Rect{5 + (wrap ? n % 3 : n) * step, y + (wrap && !first ? 33 : 0), step, 31};
    };
    const auto picker = [&] { return ui::Rect{width - swatch, y + (wrap ? 33 : 0), swatch, 30}; };
    tool(25604, cell(0), A::Reference, Glyph::ReferenceLayer, "layers.reference", style.reference);
    tool(25605, cell(1), A::Draft, Glyph::DraftLayer, "layers.draft", style.draft);
    tool(25606, cell(2), A::Lock, Glyph::LayerLock, "layers.lock", layer.common.flags[0]);
    tool(25607, cell(3), A::LockAlpha, Glyph::AlphaLock, "layers.lockAlpha", style.lock_alpha);
    tool(25608, cell(4), A::Monochrome, Glyph::Tint, "layers.monochrome", style.monochrome);
    icon(
        25624, 27200, cell(5), Glyph::Grid, tr("pattern.toggle"),
        [this, current] {
            if (!current())
                return;
            auto& doc = *project.active().document;
            auto t = doc.data.layers.at(doc.data.current_layer).appearance.tone;
            t.enabled = !t.enabled;
            if (set_layer_tone(doc, t))
                refresh();
        },
        style.tone.enabled, editable && can_edit_layer(doc, A::Monochrome), 18);
    colors(25609, picker(), A::Tint, style.tint, "layers.tint");
    y += wrap ? 66 : 33;
    const bool ungroup = style.group && checked_art().empty();
    tool(25610, cell(0), A::Group, Glyph::Folder, ungroup ? "layers.ungroup" : "layers.group", ungroup);
    tool(25611, cell(1), A::TransferDown, Glyph::Transfer, "layers.transfer");
    tool(25612, cell(2), A::MergeDown, Glyph::Merge, merge_down_label(data));
    tool(25613, cell(3), A::AddMask, Glyph::Mask, "layers.createMask");
    tool(25614, cell(4), A::ApplyMask, Glyph::MaskBake,
         layer.planes.size() == 1 && layer.planes.front().raster ? "layers.applyMask" : "layers.rasterMask");
    icon(
        25628, 27200, cell(5), Glyph::Link, tr("matte.title"), [this] { choose_mask(); }, bool(style.mask_source),
        editable && !layer.common.flags[0] && !masks.busy(), 17);
    colors(25615, picker(), A::PlaneLabel, plane_label(*data.active_plane()).value_or(0x1000000), "layers.planeTag");
    y += wrap ? 66 : 33;
    if (style.tone.enabled) {
        auto* target = keys.slot("view/tone");
        if (target && target->options.process.output == Output::ToneMove) {
            button(
                25625, 27200, {5, y, w, 30}, tr("pattern.move") + " · " + std::to_string(style.tone.frequency) + " lpi",
                [this, current] {
                    if (current())
                        choose_tool(Tool::Move, "view/tone");
                },
                keys.current(options.tool) == "view/tone", editable && supports(*target));
            y += 34;
        }
    }
    if (style.mask) {
        const bool split_mask = w < 205;
        const float size = std::min(33.f, w / (split_mask ? 4 : 6));
        const auto caption = split_mask ? w : w - size * 4 - 3;
        auto box = [&](int n) { return ui::Rect{width - (4 - n) * size, y + (split_mask ? 33 : 0), size, 30}; };
        if (style.mask_source) {
            button(
                25629, 27200, {5, y, caption, 30}, tr("matte.bake"),
                [this, current] {
                    if (!current() || masks.busy())
                        return;
                    auto& d = *project.active().document;
                    if (bake_mask(d, d.data.current_layer)) {
                        mask_target = 0;
                        refresh();
                    }
                },
                false, editable && !layer.common.flags[0] && !masks.busy(), tr("matte.bakeHelp"));
        } else
            button(
                25616, 27200, {5, y, caption, 30}, tr("layers.editMask"),
                [this, current, identity] {
                    if (!current())
                        return;
                    mask_target = !mask_effect && !mask_effect.group && mask_target == identity ? 0 : identity;
                    mask_effect = {};
                    if (mask_target && !painting_mask(options.tool))
                        select_tool(drawing_tool());
                    rebuild = true;
                },
                !mask_effect && !mask_effect.group && identity == mask_target,
                editable && style.mask_enabled && !layer.common.flags[0], tr("layers.maskTip"));
        tool(25617, box(0), A::EnableMask, style.mask_enabled ? Glyph::Eye : Glyph::EyeOff, "layers.showMask",
             style.mask_enabled);
        tool(25618, box(1), A::InvertMask, Glyph::MaskInvert, "layers.invertMask", style.mask_inverted);
        tool(25619, box(2), A::UpdateMask, Glyph::Lasso, "layers.replaceMask");
        tool(25620, box(3), A::DropMask, Glyph::Remove, "layers.removeMask");
        y += split_mask ? 67 : 34;
        if (style.mask_source) {
            const auto& link = *style.mask_source;
            constexpr const char* channels[]{"matte.alpha", "matte.luma", "matte.red", "matte.green", "matte.blue"};
            auto description = link.kind == MaskSource::Kind::Drawing
                                   ? link.drawing
                                   : tr(link.kind == MaskSource::Kind::Group ? "matte.group" : "matte.layer");
            auto label = tr(channels[unsigned(link.channel)]) + "  ·  " + description;
            if (!masks.notice.empty())
                label = masks.notice;
            button(
                25630, 27200, {5, y, w, 28}, label, [this] { choose_mask(); }, true, editable && !masks.busy(),
                tr("matte.title"));
            y += 32;
        }
    }
}
}  // namespace retas::studio
