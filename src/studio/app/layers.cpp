#include "../drawing_planes.hpp"
#include "../../document/layer_groups.hpp"
#include "panel_rows.hpp"
#include "layer_rows.hpp"
#include "filter_icons.hpp"
#include "../../tools/layer_actions.hpp"
#include "../../tools/layer_merge.hpp"
#include "app.hpp"
#include "retas/layer_plane.hpp"
#include "retas/stylos_vector_layer.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace retas::studio {
namespace {
using Box = ui::Rect;
using ui::Color;
using ui::Id;
using ui::Kind;
using ui::Widget;
// Layer rows span their child planes. Dropping in a folder's central
// band inserts at the top of that folder, even when it is collapsed.
struct StackDrag : std::enable_shared_from_this<StackDrag> {
    struct Row {
        folders::Item item;
        folders::Id parent;
        std::size_t index;
        std::size_t child_count;
        float top{}, bottom{};
    };
    struct Target {
        folders::Id group{};
        std::size_t gap{};
        float y{};
        bool inside{};
    };
    std::vector<Row> entries;
    std::optional<Target> hover;
    Id port{}, marker{};
    std::function<void(folders::Item, Target, unsigned)> drop;
    std::optional<Target> target(ui::Scene& scene, ui::Point at) const {
        const auto box = scene.bounds(port);
        if (!box.contains(at))
            return {};
        const auto y = at.y - box.y + scene.scroll_y(port);
        for (const auto& row : entries) {
            if (y >= row.bottom)
                continue;
            if (row.item.folder && y >= row.top + 6 && y < row.top + 24)
                return Target{row.item.folder, row.child_count, row.top, true};
            const bool above = y < row.top + std::min(15.f, (row.bottom - row.top) * .5f);
            return Target{row.parent, row.index + unsigned(above), above ? row.top : row.bottom, false};
        }
        return entries.empty() ? std::optional<Target>{} : Target{0, 0, entries.back().bottom, false};
    }
    void attach(Widget& button, folders::Item item) {
        struct Press {
            bool tracking{}, moved{};
            ui::Point down{};
        };
        auto state = std::make_shared<Press>();
        button.on_event = [self = shared_from_this(), state, item,
                           previous = std::move(button.on_event)](auto& scene, Id id, const ui::Event& e) {
            using enum ui::Input;
            if (e.type == Down) {
                auto b = scene.bounds(id);
                const bool grip = e.position.x >= b.x + b.w - 29;
                *state = {(e.device != ui::Device::Touch || grip) && (e.device != ui::Device::Mouse || e.button == 1),
                          false, e.position};
                if (grip)
                    scene.claim_drag();
            }
            if (state->tracking && (e.type == Move || e.type == Up || e.type == Cancel)) {
                if (std::hypot(e.position.x - state->down.x, e.position.y - state->down.y) >
                    ui::drag_threshold(e.device))
                    state->moved = true;
                self->hover = (state->moved && e.type != Cancel) ? self->target(scene, e.position) : std::nullopt;
                if (scene.contains(self->marker))
                    scene.invalidate(self->marker);
                if (e.type != Move) {
                    state->tracking = false;
                    auto landing = std::exchange(self->hover, {});
                    if (landing)
                        self->drop(item, *landing, e.modifiers);
                }
            }
            if (e.type == Action && std::exchange(state->moved, false))
                return;
            if (previous)
                previous(scene, id, e);
        };
    }
    Widget overlay(Id id, Id parent, float w, float h, ui::Scene& scene) {
        marker = id;
        Widget hint{id, parent, Kind::Group, {0, 0, w, h}, 5};
        hint.hit_test = [](auto, auto) { return false; };
        hint.paint = [self = shared_from_this(), &scene](auto& p, Box r) {
            if (auto& t = self->hover; t) {
                auto c = ui::palette(scene.theme()).accent;
                if (t->inside) {
                    auto fill = c;
                    fill.a = .25f;
                    p.box({r.x + 2, r.y + t->y, r.w - 4, 30}, fill, 5, c, 1.5f);
                } else
                    p.line({r.x + 2, r.y + t->y}, {r.x + r.w - 3, r.y + t->y}, c, 2.5f);
            }
        };
        return hint;
    }
};
ui::Picture mask_thumbnail(const std::shared_ptr<const Raster>& mask, bool inverted) {
    if (!mask)
        return {};
    const double ratio = 56. / std::max(mask->width, mask->height);
    auto tile = std::make_shared<ui::Image>(std::max(1, int(std::lround(mask->width * ratio))),
                                            std::max(1, int(std::lround(mask->height * ratio))));
    for (unsigned y = 0; y < tile->height; ++y) {
        for (unsigned x = 0; x < tile->width; ++x) {
            auto coverage = mask->pixel(std::min(mask->width - 1, int((x + .5) / ratio)),
                                        std::min(mask->height - 1, int((y + .5) / ratio)))
                                .a /
                            257;
            auto* dst = tile->rgba.data() + 4 * (std::size_t(y) * tile->width + x);
            dst[0] = dst[1] = dst[2] = std::uint8_t(inverted ? 255 - coverage : coverage);
            dst[3] = 255;
        }
    }
    return tile;
}
void draw_mask(ui::Painter& p, const ui::Picture& image, Box b, bool enabled, Color edge) {
    p.box(b, Color::rgb(0x333539), 2, edge, 1);
    const auto u = b.inset(2);
    const auto scale = std::min(u.w / image->width, u.h / image->height);
    const float w = image->width * scale, h = image->height * scale;
    p.image({u.x + (u.w - w) * .5f, u.y + (u.h - h) * .5f, w, h}, image);
    if (!enabled) {
        const auto red = Color::rgb(0xff4040);
        p.line({u.x, u.y}, {u.x + u.w, u.y + u.h}, red, 2);
        p.line({u.x + u.w, u.y}, {u.x, u.y + u.h}, red, 2);
    }
}
struct RowPreviews {
    Box art{}, mask{};
    float text{};
    RowPreviews(Box r, bool folder, bool has_mask) {
        text = r.x + (folder ? 7 : 8);
        if (folder) {
            art = {text, r.y, 23, r.h};
            text += 24;
            if (has_mask && r.w >= 80) {
                mask = {text, r.y + 3, 24, 24};
                text += 27;
            }
            return;
        }
        const float tile = std::min(r.h - 4, r.w * .25f);
        if (tile < 16)
            return;
        art = {text, r.y + (r.h - tile) / 2, tile, tile};
        text += tile + 5;
        if (has_mask && r.w >= 76) {
            mask = {text, art.y, tile, tile};
            text += tile + 5;
        }
    }
};

// Use the press point and modifiers, even when the pen drifts slightly
// before release. The row drag handler suppresses Action after a reorder.
void bind_previews(Widget& row, App& app, Id view, std::size_t layer, std::uint64_t folder, bool has_mask,
                   std::function<bool()> ready) {
    struct Press {
        ui::Point at{};
        unsigned mods{};
        bool active{};
    };
    auto press = std::make_shared<Press>();
    row.on_event = [&app, view, layer, folder, has_mask, ready = std::move(ready), press,
                    previous = std::move(row.on_event)](ui::Scene& scene, Id id, const ui::Event& event) {
        using enum ui::Input;
        if (event.type == Down)
            *press = {event.position, event.modifiers | app.liquid.modifiers.held, true};
        if (event.type == Cancel || event.type == Blur)
            *press = {};
        if (event.type == Action && event.device != ui::Device::Keyboard) {
            auto recorded = std::exchange(*press, {});
            const auto at = recorded.active ? recorded.at : event.position;
            auto action = event;
            action.modifiers |= recorded.mods | app.liquid.modifiers.held;
            const RowPreviews hit(scene.bounds(id), bool(folder), has_mask);
            const bool mask = !hit.mask.empty() && hit.mask.contains(at);
            if ((action.modifiers & (ui::Command | ui::Control)) &&
                (mask || (!hit.art.empty() && hit.art.contains(at)))) {
                if (ready())
                    app.read_layer_region(layer, folder, mask);
                return;
            }
            if (mask) {
                if (ready())
                    app.pick_mask(view, layer, folder, action.modifiers & ui::Shift);
                return;
            }
            previous(scene, id, action);
        } else
            previous(scene, id, event);
    };
}
std::string folder_title(const LayerGroup& group) {
    return group.name.empty() ? tr("layers.folder_name") + " " + std::to_string(group.id) : group.name;
}
unsigned color_word(std::uint64_t value) {
    return unsigned(((value >> 8) & 255) << 16 | ((value >> 24) & 255) << 8 | ((value >> 40) & 255));
}
std::string decoded(const Bytes& value, NativePreferenceEncoding encoding) {
    try {
        return decode_native_preference_text(value, encoding);
    } catch (const std::exception&) {
        return {};
    }
}
bool fixed_ink(const Plane& p) {
    return p.common.flags[4] && !p.opaque && p.family != 0x10000001;
}
bool line_plane(std::uint32_t type) {
    return is_line_bitmap(type) || type == 0x21210001 || type == 0x21220001;
}
std::string family_title(std::uint32_t type) {
    switch (type) {
    case 0x21210001:
        return tr("layers.vector_main");
    case 0x21220001:
        return tr("layers.vector_trace");
    case 0x11210001:
        return tr("layers.raster_main");
    case 0x11220001:
        return tr("layers.raster_trace");
    case 0x11240001:
        return tr("layers.detail");
    case 0x12400001:
        return tr("layers.shadow_fill");
    case 0x11410001:
        return tr("layers.shadow_edge");
    case 0x11110001:
        return tr("layers.tone_ink");
    case 0x11110002:
        return tr("layers.binary_ink");
    case 0x12100001:
        return tr("layers.flat_colour");
    case 0x10000001:
        return tr("inspector.raster");
    case 0x21110001:
        return tr("layers.vector_ink");
    case 0x21120001:
        return tr("layers.vector_tone");
    case 0x22100001:
        return tr("layers.vector_fill");
    case 0x40002008:
        return tr("layers.camera_frame");
    case 0x40000010:
        return tr("layers.adjustment");
    default:
        return tr("layers.unknown");
    }
}
std::string decorate(std::string role, const std::string& name) {
    if (name.empty() || name == role)
        return role;
    if (name.starts_with(role))
        return name;
    return role + " · " + name;
}
std::vector<unsigned> layer_choices(const DocumentData& data) {
    if (!data.dga)
        return {0x10000100};
    std::vector<unsigned> kinds{0x22100000, 0x10000100, 0x12000200, 0x14002000, 0x24400000};
    if (std::ranges::find(data.layers, 0x10040000u, &Layer::family) == data.layers.end())
        kinds.push_back(0x10040000);
    return kinds;
}
std::string layer_caption(unsigned family) {
    switch (family) {
    case 0x22100000:
        return tr("layers.vector");
    case 0x12000200:
        return tr("layers.drawing_raster");
    case 0x14002000:
        return tr("layers.raster_correction");
    case 0x24400000:
        return tr("key_manager.vector_correction");
    case 0x10040000:
        return tr("layers.shadow");
    case 0x10000400:
        return tr("layers.draft");
    case 0x10008000:
        return tr("layers.selection");
    case 0x18004000:
        return tr("layers.guide");
    default:
        return tr("layers.raster");
    }
}
bool correction_layer(unsigned type) {
    return type == 0x14002000 || type == 0x24400000;
}
std::uint64_t paper_tint(std::size_t index) {
    static const auto preset = default_application_preferences();
    return std::get<std::uint64_t>(preset.at("ModifyColor" + std::to_string(1 + index % 3)));
}
std::uint64_t next_paper(const DocumentData& data) {
    return paper_tint(std::ranges::count_if(data.layers, [](auto& l) { return (l.family & 0x04000000u) != 0; }));
}
Layer create_drawing_layer(const DocumentData& data, unsigned family, const Bytes& name) {
    const auto allowed = layer_choices(data);
    if (std::ranges::find(allowed, family) == allowed.end())
        throw std::invalid_argument("layers.missing_group");
    Layer layer;
    if (family == 0x10000100) {
        layer = make_layer(data.base, {});
    } else if (family == 0x10040000) {
        // The scene creates both planes together. The boundary is generated
        // from a snapshot by the same worker used after a vector edit.
        layer = make_layer(data.base, {});
        layer.family = family;
        layer.common.opacity = 50;
        layer.planes = {make_plane(layer, 0x12400001, ascii("Shadow Paint")),
                        make_plane(layer, 0x11410001, ascii("Shadow Boundary"))};
        for (auto& plane : layer.planes)
            plane.common.opacity_mode = 5;
        layer.current_plane = 0;
        layer.planes.front().common.flags[2] = 1;
    } else {
        layer = make_stylos_vector_drawing_layer(data.base, default_application_preferences());
        layer.family = family;
        if (family == 0x12000200 || family == 0x14002000) {
            layer.specific.clear();
            layer.common.depth = 1;
            for (auto& plane : layer.planes) {
                const bool main = plane.family == 0x21210001;
                plane = make_plane(layer, main ? 0x11210001 : 0x11220001, plane.common.name, plane.common.color);
                plane.common.flags[2] = main;
            }
        }
        if (correction_layer(family)) {
            layer.common.flags[4] = 1;
            layer.common.color = next_paper(data);
            layer.common.opacity = 50;
        }
    }
    layer.common.name = name;
    return layer;
}
std::size_t plane_position(const Layer& layer, std::uint32_t type) {
    if (type & 0x10000u)
        return layer.planes.size();
    if ((type & 0x20000u) || type == 0x22100001u || layer.current_plane < 0)
        return 0;
    return std::min(layer.planes.size(), std::size_t(layer.current_plane) + 1);
}
}  // namespace
void App::choose_shadow_tool() {
    if (!project.editable() || preferences_.shadow_tool.empty())
        return;
    const auto& d = project.active().document->data;
    if (!d.active_plane() || d.layers.at(d.current_layer).family != 0x10040000 ||
        d.active_plane()->family != 0x12400001)
        return;
    const auto& configured = preferences_.shadow_tool;
    auto* slot = keys.slot(configured);
    auto tool = slot ? std::optional{slot->tool} : native_tool(configured);
    const std::string id = slot ? slot->id : std::string{};
    if (!tool || !tool_choice(*tool, id))
        return;
    // This is a layer-specific choice. Returning to a drawing layer should
    // still resolve the user's previous drawing tool.
    auto preferred = preferred_tool;
    choose_tool(*tool, id);
    preferred_tool = preferred;
}
void App::select_art_plane(std::size_t layer, std::size_t plane) {
    // An explicit layer pick replaces the previous O-tool subject, even
    // when that subject came from the media strip or another exposure.
    if (free_transform && free_transform->material_frame)
        cancel_transform();
    art_checks.erase(project.active_id());
    mask_target = 0;
    mask_effect = {};
    for (auto& [_, panel] : panels.layout.panels)
        if (panel.kind == Panel::Layers && panel.group_document == project.active_id()) {
            panel.editing_group = 0;
            panel.check_anchor = {};
        }
    project.select_plane(layer, plane, false);
    media_selection = 0;
    resolve_tool();
    choose_shadow_tool();
    if (auto target = layer_move_target())
        begin_transform(true, target);
    refresh();
}
void App::insert_draft_layer() {
    if (!project.editable())
        throw std::invalid_argument("draft.notEditable");
    auto& doc = *project.active().document;
    const auto current = doc.data.current_layer;
    if (current < 0 || doc.data.unrestored_external_content || doc.has_floating_selection() ||
        doc.has_floating_transform() || doc.has_text_preview())
        throw std::invalid_argument("draft.notEditable");
    const auto family = doc.data.dga ? 0x22100000u : 0x10000100u;
    auto next = create_drawing_layer(
        doc.data, family,
        encode_native_preference_text(tr("layers.draft") + " " + std::to_string(doc.data.layers.size() + 1),
                                      project.encoding()));
    const bool on_paper = doc.data.layers.at(current).family == 0x40001000;
    doc.insert_layer(current + (on_paper ? 0 : 1), std::move(next), tr("draft.layer"));
    reset_art_checks();
    resolve_tool();
    refresh();
}
bool App::can_add_plane(const Document& doc) {
    const auto& d = doc.data;
    if (d.current_layer < 0 || std::size_t(d.current_layer) >= d.layers.size() || d.unrestored_external_content ||
        doc.has_floating_selection() || doc.has_floating_transform() || doc.has_frame_move() ||
        doc.has_text_preview() || doc.has_vanishing_point_move())
        return false;
    const auto& owner = d.layers[d.current_layer];
    return !owner.common.flags[0] && !new_plane_families(owner).empty();
}
void App::begin_plane(const Layer& layer) {
    const auto choices = new_plane_families(layer);
    auto type = layer.runtime_new_plane_type;
    if (std::ranges::find(choices, type) == choices.end()) {
        auto trace = std::ranges::find_if(choices, [](auto t) { return t == 0x21220001 || t == 0x11220001; });
        type = trace == choices.end() ? choices.front() : *trace;
    }
    cut.plane_family = type;
    cut.fields[0] = family_title(type);
    cut.plane_color = options.color;
    if (type & 0x10000u)
        cut.plane_color = pack_ink(0);
    else if (line_plane(type)) {
        for (auto color : drawing_colors) {
            if (color && std::ranges::none_of(layer.planes, [color](const Plane& p) {
                    return fixed_ink(p) && color_word(p.common.color) == color;
                })) {
                cut.plane_color = pack_ink(color);
                break;
            }
        }
    }
    cut.original_color = cut.plane_color;
    cut.plane_hue = hue;
    cut.color_page = 0;
}
std::string App::layer_title(std::size_t i) const {
    auto& l = project.active().document->data.layers.at(i);
    auto name = decoded(l.common.name, project.encoding());
    if (l.appearance.effects.adjustment)
        return decorate(tr(l.appearance.effects.nodes.empty() ? "layers.unknownCorrection" : "layers.correctionLayer"),
                        name);
    if (l.image_material())
        return decorate(tr("object.image"), name);
    if (l.appearance.purpose == LayerAppearance::Purpose::SolidFill)
        return decorate(tr("layers.flatFill"), name);
    if (l.appearance.purpose == LayerAppearance::Purpose::Gradient)
        return decorate(tr("layers.rampFill"), name);
    if (l.family == 0x40000800u || l.family == 0x48040800u)
        return tr(l.family == 0x40000800u ? "key_manager.text" : "type.note") + (name.empty() ? "" : " · " + name);
    if (l.family == 0x40001000)
        return tr("layers.frame") + (name.empty() ? "" : " · " + name);
    switch (l.family) {
    case 0x10000100:
    case 0x12000200:
    case 0x14002000:
    case 0x24400000:
    case 0x10040000:
    case 0x10000400:
    case 0x10008000:
    case 0x18004000:
        return decorate(layer_caption(l.family), name);
    }
    if (!name.empty())
        return name;
    return tr(l.family == 0x22100000   ? "layers.vector"
              : l.family == 0x24400000 ? "key_manager.vector_correction"
                                       : "palettes.layer") +
           " " + std::to_string(i + 1);
}
std::string App::plane_title(std::size_t i, std::size_t j) const {
    auto& l = project.active().document->data.layers.at(i);
    const auto& plane = l.planes.at(j);
    auto name = decoded(plane.common.name, project.encoding());
    if (plane.family == 0x40001008 || plane.family == 0x40002008)
        return tr(plane.family == 0x40001008 ? "layers.origin_frame" : "layers.camera_frame");
    if (is_line_bitmap(plane.family)) {
        auto kind = family_title(plane.family);
        if (l.family == 0x14002000 && plane.family != 0x11240001)
            kind = tr(plane.family == 0x11210001 ? "layers.mod_main" : "layers.mod_trace");
        if (auto scale = line_bitmap_scale(l, plane))
            kind += " " + std::to_string(scale) + "×";
        if (plane.raster && plane.raster->depth == 1)
            kind += " " + tr("layers.binary");
        return decorate(kind, name);
    }
    if (is_shadow_plane(l, plane) || plane.family == 0x12100001 || plane.family == 0x11110001 ||
        plane.family == 0x11110002)
        return decorate(family_title(plane.family), name);
    if (plane.family == 0x10000001) {
        if (l.family == 0x18004000 || l.family == 0x10000400 || l.family == 0x10008000)
            return decorate(layer_caption(l.family), name);
        return decorate(tr("inspector.raster"), name);
    }
    if (!name.empty())
        return name;
    return family_title(plane.family);
}
bool App::plane_properties_available(const Document& doc) {
    // Eligibility for opening the dialog only. Full line ownership validation
    // stays on the actual command, never on every panel or menu repaint.
    const auto* plane = doc.data.active_plane();
    return plane && !plane->opaque && !doc.data.layers.at(doc.data.current_layer).opaque && !doc.has_text_preview() &&
           !doc.has_floating_transform() && !doc.has_frame_move() && !doc.has_vanishing_point_move();
}
bool App::delete_available(const Document& doc, bool plane) {
    const auto& d = doc.data;
    if (!d.active_plane() || doc.has_floating_selection() || !plane_properties_available(doc))
        return false;
    const auto& owner = d.layers.at(d.current_layer);
    if (owner.common.flags[0] || owner.appearance.group_locked)
        return false;
    if (plane)
        return !d.active_plane()->common.flags[0] && doc.can_delete_selected_planes();
    return d.layers.size() > 1 && std::ranges::none_of(owner.planes, [](auto& p) { return p.common.flags[0] != 0; });
}
void App::layer_command(std::string_view command) {
    if (!project.editable() || gesture || helper_drag || motion || opening.valid())
        return;
    cancel();
    auto& doc = *project.active().document;
    const auto& data = doc.data;
    if (data.current_layer < 0 || std::size_t(data.current_layer) >= data.layers.size())
        return;
    auto i = std::size_t(data.current_layer);
    if (command == "STUDIO_MERGE_DOWN" || command == "STUDIO_MERGE_PLANE_DOWN") {
        const auto action = command == "STUDIO_MERGE_DOWN" ? LayerAction::MergeDown : LayerAction::MergePlaneDown;
        if (edit_layer(doc, action)) {
            reset_art_checks();
            mask_target = 0;
            mask_effect = {};
            resolve_tool();
            refresh();
        }
        return;
    }
    if (command == "STUDIO_NEW_SHADOW") {
        if (!data.dga || data.unrestored_external_content ||
            std::ranges::find(data.layers, 0x10040000u, &Layer::family) != data.layers.end())
            return;
        auto next = create_drawing_layer(data, 0x10040000,
                                         encode_native_preference_text(tr("layers.shadow"), project.encoding()));
        doc.insert_layer(i, std::move(next), tr("shadow.new"));
        reset_art_checks();
        mask_target = 0;
        request_shadow();
        resolve_tool();
        choose_shadow_tool();
        refresh();
        return;
    }
    if (command == "STUDIO_NEW_RASTER") {
        const auto insert = data.layers[i].family == 0x40001000 ? i : i + 1;
        doc.insert_layer(insert, make_layer(data.base, {}), tr("layers.new_raster"));
        resolve_tool();
        refresh();
        message(tr("layers.raster_ready") + std::to_string(insert + 1) + ".1");
        return;
    }
    if (command == "CEL_LAYER_NEW") {
        cut_page(CutPage::NewLayer);
        return;
    }
    if (command == "CEL_PLANE_NEW") {
        if (can_add_plane(doc))
            cut_page(CutPage::NewPlane);
        else
            message(tr("layers.no_plane"));
        return;
    }
    if (command == "STUDIO_LAYER") {
        cut_page(CutPage::Layer);
        return;
    }
    if (command == "STUDIO_PLANE") {
        if (doc.can_edit_current_plane_properties())
            cut_page(CutPage::Plane);
        return;
    }
    if (command == "CEL_LAYER_DELETE" || command == "CEL_PLANE_DELETE") {
        const bool child = command == "CEL_PLANE_DELETE";
        if (!delete_available(doc, child))
            return;
        const auto& owner = data.layers.at(i);
        if (child) {
            const auto selected = owner.current_plane;
            std::vector<int> marks;
            for (auto& p : owner.planes)
                marks.push_back(p.common.flags[2]);
            auto mark = [&](bool active) {
                auto& children = doc.data.layers.at(i).planes;
                for (std::size_t j = 0; j < children.size(); ++j)
                    children[j].common.flags[2] = active ? int(j) == selected : marks[j];
            };
            mark(true);
            try {
                if (!doc.delete_selected_planes(tr("layers.delete_plane"))) {
                    mark(false);
                    return;
                }
            } catch (...) {
                mark(false);
                throw;
            }
        } else if (!doc.delete_layers({i}, tr("layers.delete")))
            return;
        resolve_tool();
        refresh();
        return;
    }
    if (command == "STUDIO_USE_PLANE_INK") {
        if (!data.active_plane() || !fixed_ink(*data.active_plane()) || !doc.can_edit_current_plane_properties())
            return;
        auto j = std::size_t(data.layers[i].current_plane);
        auto properties = doc.plane_properties(i, j);
        properties.color = options.color;
        doc.set_plane_properties(i, j, std::move(properties), tr("layers.use_ink"));
    } else if (command == "STUDIO_COPY_PLANE") {
        if (!doc.copy_current_plane(tr("layers.copy_plane")))
            return;
    } else if (command == "STUDIO_LAYER_UP" || command == "STUDIO_LAYER_DOWN") {
        if ((!i && command == "STUDIO_LAYER_DOWN") || (i + 1 == data.layers.size() && command == "STUDIO_LAYER_UP"))
            return;
        const bool up = command == "STUDIO_LAYER_UP";
        if (data.groups.empty()) {
            std::vector<std::size_t> order(data.layers.size());
            std::iota(order.begin(), order.end(), 0);
            std::swap(order[i], order[up ? i + 1 : i - 1]);
            doc.order_layers(order, tr("layers.order"));
        } else {
            folders::Tree tree(data);
            const auto other = up ? i + 1 : i - 1;
            auto target = data.layers[other].appearance.group;
            const auto& children = tree.at(target).children;
            const auto dest = std::ranges::find(children, folders::Item{0, other});
            move_layer_entry(doc, 0, i, target, std::size_t(dest - children.begin()) + unsigned(up));
        }
    } else
        return;
    resolve_tool();
    refresh();
}
void App::layer_group_bar(Box b, Id view, float& y) {
    auto& state = panels.layout.panels.at(view);
    auto& doc = *project.active().document;
    const auto group = state.editing_group;
    const auto folder = std::ranges::find(doc.data.groups, group, &LayerGroup::id);
    if (!group || folder == doc.data.groups.end())
        return;
    const auto w = std::max(90.f, b.w - 12);
    const bool editable = project.editable() && !motion;
    auto run = [this, group, view, stamp = project.key(project.active_id()),
                serial = project_serial](FolderAction action, unsigned value = 0, std::string name = {}) {
        if (serial != project_serial || !project.current(stamp) || project.active_id() != stamp.id ||
            !project.editable() || motion || gesture || helper_drag)
            return;
        auto& d = *project.active().document;
        edit_folder(d, group, action, value, std::move(name));
        if (action == FolderAction::Ungroup)
            panels.layout.panels.at(view).editing_group = 0;
        resolve_tool();
        refresh();
    };
    auto rename = [this, view, run] {
        auto& v = panels.layout.panels.at(view);
        if (!v.group_name.empty())
            run(FolderAction::Rename, 0, v.group_name);
    };
    Widget title{27241, 27200, Kind::TextField, {5, y, w - 72, 31}, 0, state.group_name};
    title.accessible_name = tr("layers.rename_group");
    title.enabled = editable;
    title.on_event = [this, view, rename](auto& s, Id id, const ui::Event& e) {
        if (e.type == ui::Input::Change)
            panels.layout.panels.at(view).group_name = s.get(id).text;
        if (e.type == ui::Input::Action)
            rename();
    };
    put(std::move(title));
    icon(27242, 27200, {w - 64, y, 31, 31}, Glyph::RenameItem, tr("layers.rename_group"), rename, false, editable);
    icon(27243, 27200, {w - 30, y, 31, 31}, Glyph::Close, tr("layers.return_layer"), [this, view] {
        panels.layout.panels.at(view).editing_group = 0;
        mask_target = 0;
        mask_effect = {};
        reset_art_checks();
        resolve_tool();
    });
    y += 35;
    std::vector<unsigned> modes{255, 0,  1,  2,  3,  4,  5,  7, 8,  9,  10, 11, 12, 14, 15,
                                16,  21, 17, 18, 19, 20, 22, 6, 13, 36, 23, 24, 25, 26};
    std::vector<std::string> names;
    for (auto mode : modes)
        names.push_back(mode == 255 ? tr("layers.through") : tr("brush.blend." + std::to_string(mode)));
    auto active = std::ranges::find(modes, folder->blend);
    Widget blend{27244, 27200, Kind::Dropdown, {5, y, w, 30}};
    blend.items = std::move(names);
    blend.value = active - modes.begin();
    blend.flip_choices = true;
    blend.enabled = editable;
    blend.accessible_name = tr("layers.groupBlend");
    blend.on_event = [modes, run](auto& s, Id id, const auto& e) {
        if (e.type == ui::Input::Change)
            run(FolderAction::Blend, modes.at(std::size_t(s.get(id).value)));
    };
    put(std::move(blend));
    y += 34;
    Widget opacity{27245, 27200, Kind::Slider, {5, y, w - 51, 27}};
    opacity.enabled = editable;
    opacity.maximum = 100;
    opacity.value = folder->opacity;
    opacity.accessible_name = tr("layers.groupOpacity");
    bind_opacity(opacity, group, [run](unsigned n) { run(FolderAction::Opacity, n); }, true);
    put(std::move(opacity));
    label(27246, 27200, {w - 43, y, 47, 27}, std::to_string(folder->opacity) + "%", 12, ui::Align::Right);
    y += 30;
    const float cell = std::min(35.f, w / (folder->mask ? 5 : 3));
    const auto tag = folder->label;
    Widget choose_tag{27248, 27200, Kind::Button, {5, y, cell, 30}};
    choose_tag.enabled = editable;
    choose_tag.accessible_name = choose_tag.tip = tr("layers.tag");
    choose_tag.paint = [this, tag](auto& p, Box r) {
        const auto c = ui::palette(scene().theme());
        p.box(r.inset(5), tag ? Color::rgb(*tag) : c.background, 3, c.edge, 1);
        if (!tag)
            p.line({r.x + 6, r.y + r.h - 6}, {r.x + r.w - 6, r.y + 6}, c.secondary, 1.5f);
    };
    choose_tag.on_event = [this, tag, run](auto&, Id, const ui::Event& e) {
        if (e.type == ui::Input::Action)
            choose_color(tag.value_or(ink_colors[ink_index]), false,
                         [run](unsigned color) { run(FolderAction::Label, color & 0xffffffu); });
    };
    put(std::move(choose_tag));
    icon(
        27249, 27200, {5 + cell, y, cell, 30}, Glyph::Close, tr("layers.noTag"),
        [run] { run(FolderAction::Label, 0x1000000); }, false, editable && tag.has_value(), 15);
    icon(
        27250, 27200, {5 + 2 * cell, y, cell, 30}, Glyph::LayerLock, tr("layers.lock"),
        [run] { run(FolderAction::Lock); }, folder->locked, editable, 16);
    if (folder->mask) {
        icon(
            27251, 27200, {5 + 3 * cell, y, cell, 30}, Glyph::Mask, tr("layers.showMask"),
            [run] { run(FolderAction::MaskEnabled); }, folder->mask_enabled, editable, 16);
        icon(
            27252, 27200, {5 + 4 * cell, y, cell, 30}, Glyph::MaskInvert, tr("layers.invertMask"),
            [run] { run(FolderAction::InvertMask); }, folder->mask_inverted, editable, 16);
    }
    y += 34;
    button(27247, 27200, {5, y, w, 30}, tr("layers.ungroup"), [run] { run(FolderAction::Ungroup); }, false, editable);
    y += 35;
}
const ArtChecks& ProjectSession::checked_art() const {
    static const ArtChecks empty;
    auto found = art_checks.find(project.active_id());
    return found == art_checks.end() ? empty : found->second;
}
void App::toggle_group(std::uint64_t id) {
    if (!project.editable() || gesture || helper_drag || motion || (free_transform && free_transform->committing))
        return;
    cancel_transform();
    auto& selection = art_checks[project.active_id()].groups;
    if (!selection.erase(id))
        selection.insert(id);
    rebuild = true;
}
void App::toggle_art(std::size_t layer, std::optional<std::size_t> plane) {
    if (!project.editable() || gesture || helper_drag || motion || (free_transform && free_transform->committing))
        return;
    cancel_transform();
    auto& d = project.active().document->data;
    auto& owner = d.layers.at(layer);
    auto uid = owner.common.runtime_identity;
    auto& selected = art_checks[project.active_id()];
    if (plane) {
        auto item = std::pair{uid, owner.planes.at(*plane).common.runtime_identity};
        if (selected.layers.erase(uid)) {
            // Refining a checked layer to individual planes starts with
            // every sibling included, so only the tapped plane changes.
            for (const auto& p : owner.planes)
                selected.planes.emplace(uid, p.common.runtime_identity);
        }
        if (!selected.planes.erase(item))
            selected.planes.insert(item);
    } else {
        if (!selected.layers.erase(uid))
            selected.layers.insert(uid);
        std::erase_if(selected.planes, [uid](auto& key) { return key.first == uid; });
    }
    rebuild = true;
}
void App::reset_art_checks() {
    if (free_transform && free_transform->committing)
        return;
    cancel_transform();
    art_checks.erase(project.active_id());
    rebuild = true;
}
void App::layer_panel(Box b) {
    if (!project.active_id() || project.blank()) {
        label(835, PanelScroll, {10, 3, std::max(1.f, b.w - 15), 27}, tr("inspector.blank"));
        return;
    }
    const auto& document = *project.active().document;
    const auto& data = document.data;
    const auto view = panels.building;
    auto& state = panels.layout.panels.at(view);
    const bool compact = state.compact;
    const bool edit = project.editable() && !motion;
    if (state.group_document != project.active_id()) {
        state.group_document = project.active_id();
        state.check_anchor = {};
        state.editing_group = 0;
        state.folded_layers.clear();
        state.folded_groups.clear();
        for (const auto& g : data.groups)
            if (g.collapsed)
                state.folded_groups.insert(g.id);
        state.layer_tools_scroll = 0;
    }
    if (state.editing_group &&
        std::ranges::find(data.groups, state.editing_group, &LayerGroup::id) == data.groups.end())
        state.editing_group = 0;
    put({27200, PanelScroll, Kind::Group, {0, 0, b.w, b.h}});
    float y = 3;
    const auto width = std::max(1.f, b.w - 14.f);
#ifndef RETAS_MOBILE
    sdk_controls("star.panel.layers.header", 27200, y, b.w);
    if (!sdk_replace("star.panel.layers.header")) {
#endif
        if (state.editing_group)
            layer_group_bar(b, view, y);
        else if (data.active_plane() && width >= 72)
            appearance_controls(width, y, edit);
#ifndef RETAS_MOBILE
    }
    if (!sdk_replace("star.panel.layers.footer")) {
#endif
        const bool roomy = width >= 196;
        const bool order_arrows = width >= 237;
        const bool wrap_actions = width < 185;
        const int slots = wrap_actions ? 4 : order_arrows ? 9 : 7;
        const float step = std::clamp((width - 4) / slots, 1.f, 35.f);
        float x = 4;
        auto action = [&](Id id, Glyph image, const char* text, const char* cmd, bool enabled = true) {
            icon(
                id, 27200, {x, y, std::max(1.f, step), 31}, image, tr(text), [this, cmd] { layer_command(cmd); }, false,
                edit && enabled, 17);
            x += step;
        };
        action(15710, Glyph::Add, "layers.new", "CEL_LAYER_NEW");
        icon(
            LayerImport, 27200, {x, y, step, 31}, Glyph::ImportIn, tr("picture.addLayer"),
            [this] { pick_layer_images(); }, false, edit, 17);
        x += step;
        icon(
            27205, 27200, {x, y, step, 31}, Glyph::Folder, tr("layers.empty_group"),
            [this, view] {
                if (!project.editable() || motion || gesture || helper_drag)
                    return;
                auto& panel = panels.layout.panels.at(view);
                auto& d = *project.active().document;
                auto id = create_folder(d, {}, true, panel.editing_group);
                panel.folded_groups.erase(panel.editing_group);
                panel.editing_group = id;
                panel.group_name = tr("layers.folder_name") + " " + std::to_string(id);
                panel.layer_tools_scroll = 0;
                refresh();
            },
            false, edit, 17);
        x += step;
        if (wrap_actions) {
            y += 33;
            x = 4;
        }
        action(15711, Glyph::Layers, "layers.properties", "STUDIO_LAYER");
        action(15712, Glyph::PlaneStack, "layers.plane", "STUDIO_PLANE", plane_properties_available(document));
        action(15713, Glyph::Duplicate, "layers.copy_plane", "STUDIO_COPY_PLANE", document.can_copy_current_plane());
        if (order_arrows) {
            action(15714, Glyph::Up, "layers.up", "STUDIO_LAYER_UP",
                   data.current_layer >= 0 && std::size_t(data.current_layer + 1) < data.layers.size());
            action(15715, Glyph::Down, "layers.down", "STUDIO_LAYER_DOWN", data.current_layer > 0);
        }
        action(15717, Glyph::Remove, "layers.delete", "CEL_LAYER_DELETE", delete_available(document, false));
        y += 34;
        const bool guide = data.current_layer >= 0 && data.layers.at(data.current_layer).family == 0x40001000;
        if (guide) {
            label(15720, 27200, {5, y, std::max(1.f, width - 5), 25}, tr("layers.frame_help"), 12);
            y += 28;
        }
        const auto half = roomy ? (width - 10) / 2 : std::max(1.f, width - 5);
        const bool add_plane = edit && can_add_plane(document);
        button(
            15723, 27200, {5, y, half, 30}, tr("layers.new_plane"), [this] { layer_command("CEL_PLANE_NEW"); }, false,
            add_plane, tr(add_plane ? "layers.plane_tip" : "layers.no_plane"));
        if (!roomy)
            y += 34;
        button(
            15719, 27200, {roomy ? half + 10 : 5, y, half, 30}, tr("layers.new_raster"),
            [this] { layer_command("STUDIO_NEW_RASTER"); }, false, edit, tr("layers.raster_tip"));
        y += 35;
        const bool vectors = std::ranges::any_of(data.layers, [](const auto& layer) {
            return layer.family == 0x22100000 && layer.common.flags[1] && !layer.opaque;
        });
        // Keep the header height fixed when the last visible line layer is
        // hidden. The visibility icon must stay under the pointer.
        if (data.dga || vectors ||
            std::ranges::any_of(data.layers, [](const auto& layer) { return layer.family == 0x10040000; })) {
            const bool stack = width < 176;
            const auto span = std::max(1.f, width - (stack ? 5 : 81));
            button(
                15724, 27200, {5, y, span, 29},
                tr(shadows.contains(project.active_id()) ? "shadow.pending" : "shadow.apply"),
                [this] { request_shadow(true); }, false, edit && vectors && !shadows.contains(project.active_id()),
                tr("shadow.hint"));
            if (stack)
                y += 33;
            const float start = stack ? 5 : span + 9;
            icon(
                15725, 27200, {start, y, 32, 29}, Glyph::ShadeAuto, tr("shadow.auto"), [this] { toggle_shadow_sync(); },
                preferences_.auto_shadow, true, 16);
            icon(
                15726, 27200, {start + 36, y, 32, 29}, Glyph::ShadowLayer, tr("shadow.new"),
                [this] { layer_command("STUDIO_NEW_SHADOW"); }, false,
                edit && data.dga && !data.unrestored_external_content &&
                    std::ranges::find(data.layers, 0x10040000u, &Layer::family) == data.layers.end(),
                16);
            y += 33;
        }
#ifndef RETAS_MOBILE
    }
    sdk_controls("star.panel.layers.footer", 27200, y, b.w);
#endif
    const auto toolHeight = std::min(y + 3, std::max(49.f, b.h - 88));
    auto header = panels.control(view, 27200).value();
    scene().set_bounds(header, {0, 0, b.w, toolHeight});
    if (y + 3 > toolHeight)
        scene().set_vertical_scroll(header, y + 3, state.layer_tools_scroll, 30);
    put({27201, PanelScroll, Kind::Group, {0, toolHeight, b.w, std::max(8.f, b.h - toolHeight)}});
    const auto port = panels.control(view, 27201).value();
    layer_contents({0, 0, b.w, std::max(8.f, b.h - toolHeight)}, port, width, compact, edit);
}
void App::eye_button(Id id, Id parent, Box b, bool visible, std::string title, std::function<void(unsigned)> action,
                     bool enabled) {
    Widget eye{id, parent, Kind::Button, b};
    eye.plain = true;
    eye.enabled = enabled;
    eye.accessible_name = title;
    eye.tip = title + "  ·  " + tr("layers.eyeKeys");
    eye.paint = [this, visible, enabled](auto& p, Box area) {
        auto c = ui::palette(scene().theme());
        auto ink = visible ? c.ink : c.secondary;
        if (!enabled)
            ink.a *= .35f;
        glyph(p, area, visible ? Glyph::Eye : Glyph::EyeOff, ink, 16);
    };
    eye.on_event = [this, action = std::move(action), held = 0u](auto&, Id, const ui::Event& event) mutable {
        if (event.type == ui::Input::Down)
            held = event.modifiers | liquid.modifiers.held;
        if (event.type == ui::Input::Cancel || event.type == ui::Input::Blur)
            held = 0;
        if (event.type == ui::Input::Action)
            action(std::exchange(held, 0u) | event.modifiers | liquid.modifiers.held);
    };
    put(std::move(eye));
}

void App::layer_eye(std::optional<std::size_t> layer, std::optional<std::size_t> plane, std::uint64_t folder,
                    unsigned modifiers) {
    if (!project.editable() || motion || gesture || helper_drag)
        return;
    const bool all = modifiers & (ui::Command | ui::Control);
    const bool only = modifiers & ui::Alt;
    auto& doc = *project.active().document;
    cancel();
    if (!all && !only) {
        if (layer) {
            auto& selected = doc.data.layers.at(*layer);
            auto& flags = plane ? selected.planes.at(*plane).common.flags : selected.common.flags;
            doc.set_visibility(*layer, plane, !flags[1]);
        } else
            edit_folder(doc, folder, FolderAction::Visible);
    } else {
        doc.transact(tr("layers.eyeChange"), [&](DocumentData& data) {
            folders::Tree tree(data);
            auto parent = layer ? data.layers.at(*layer).appearance.group : folder;
            auto inside = [&](std::uint64_t key) { return !parent || tree.contains(parent, key); };
            for (auto& group : data.groups) {
                const bool ancestor = tree.contains(group.id, parent);
                if (all && !only)
                    group.visible = true;
                else if (!all)
                    group.visible = ancestor || (!layer && inside(group.id));
                else if (ancestor || (!plane && inside(group.id)))
                    group.visible = true;
            }
            for (std::size_t i = 0; i < data.layers.size(); ++i) {
                auto& owner = data.layers[i];
                // Project paper has its own controls. A clipboard drawing
                // can also have a locked paper raster as its first layer.
                if (i == 0 && owner.common.flags[0] && owner.common.name == ascii("Paper"))
                    continue;
                const bool selected = layer ? *layer == i : inside(owner.appearance.group);
                if (all && only && !(plane ? selected : inside(owner.appearance.group)))
                    continue;
                const bool show = all || selected;
                if (bool(owner.common.flags[1]) != show) {
                    owner.common.flags[1] = show;
                    owner.visibility_modified = true;
                }
                if (!show)
                    continue;
                for (std::size_t j = 0; j < owner.planes.size(); ++j) {
                    auto& part = owner.planes[j];
                    const bool on = all || !plane || j == *plane;
                    if (bool(part.common.flags[1]) != on) {
                        part.common.flags[1] = on;
                        part.visibility_modified = true;
                    }
                }
            }
            folders::rebuild_effects(data);
        });
    }
    resolve_tool();
    refresh();
}
void App::layer_contents(Box b, Id port, float width, bool compact, bool edit) {
    const auto view = panels.building;
    auto& state = panels.layout.panels.at(view);
    const auto& document = *project.active().document;
    auto& data = document.data;
    auto rows = std::make_shared<PanelRows>();
    auto stack = std::make_shared<StackDrag>();
    auto ready = [this, key = project.key(project.active_id()), serial = project_serial] {
        if (serial != project_serial || project.active_id() != key.id || !project.current(key) || !project.editable() ||
            motion || gesture || helper_drag || opening.valid())
            return false;
        auto& doc = *project.active().document;
        return !doc.has_floating_selection() && !doc.has_floating_transform() && !doc.has_text_preview() &&
               !doc.has_frame_move() && !doc.has_vanishing_point_move();
    };
    auto duplicate = [this](unsigned mods) {
        return keys.clone_mask && (surface_modifiers(mods) & keys.clone_mask) == keys.clone_mask;
    };
    auto checks = std::make_shared<LayerRows>(*this, view, port, ready);
    stack->port = port;
    stack->drop = [this, view, ready, duplicate](folders::Item from, StackDrag::Target to, unsigned mods) {
        if (!ready())
            return;
        cancel_transform();
        move_layer_entry(*project.active().document, from.folder, from.layer, to.group, to.gap, duplicate(mods));
        auto& panel = panels.layout.panels.at(view);
        if (to.inside)
            panel.folded_groups.erase(to.group);
        panel.editing_group = 0;
        mask_target = 0;
        resolve_tool();
        refresh();
    };
    rows->cross_lanes = data.dga;
    rows->drag_out = [this, ready, checks, weak = rows->weak_from_this()](auto, const ui::Event& e, bool) {
        if (e.type != ui::Input::Move || sweep_layer_checks)
            return;
        sweep_layer_checks = [this, ready, checks, weak, id = scene().captured(),
                              then = Clock::now()](auto now) mutable {
            auto list = weak.lock();
            if (!list || !list->press || scene().captured() != id || !ready())
                return false;
            const float dt = std::clamp(std::chrono::duration<float>(now - then).count(), 0.f, .06f);
            then = now;
            const auto point = list->press->point;
            if (checks->scroll_at(point, dt) && list->press) {
                list->target = list->locate(scene(), point, list->press->source);
                if (scene().contains(list->marker))
                    scene().invalidate(list->marker);
            }
            return true;
        };
    };
    rows->accepts = [this, ready](PanelRows::Slot from, std::size_t lane) {
        if (!ready() || !from.lane || !lane)
            return false;
        const auto& d = project.active().document->data;
        const auto& source = d.layers.at(from.lane - 1);
        return !d.unrestored_external_content && from.gap < source.planes.size() &&
               layer_merge::can_transfer_plane(source, source.planes.size() - 1 - from.gap, d.layers.at(lane - 1));
    };
    rows->copy = [this, view, ready, duplicate](PanelRows::Slot from, PanelRows::Slot to, unsigned flags) {
        if (!ready() || !from.lane || !to.lane)
            return false;
        const bool copy = duplicate(flags);
        if (from.lane == to.lane && !copy)
            return false;
        cancel_transform();
        auto& doc = *project.active().document;
        const auto count = doc.data.layers.at(from.lane - 1).planes.size();
        if (from.lane == to.lane)
            duplicate_plane_entry(doc, from.lane - 1, count - 1 - from.gap, count - to.gap);
        else {
            const auto& dest = doc.data.layers.at(to.lane - 1);
            const auto uid = dest.common.runtime_identity;
            transfer_plane_entry(doc, from.lane - 1, count - 1 - from.gap, to.lane - 1, dest.planes.size() - to.gap,
                                 copy);
            auto& panel = panels.layout.panels.at(view);
            panel.folded_layers.erase(uid);
            panel.editing_group = 0;
            reset_art_checks();
        }
        mask_target = 0;
        resolve_tool();
        refresh();
        return true;
    };
    rows->move = [this, ready](PanelRows::Slot from, PanelRows::Slot to) {
        if (!ready() || from.lane != to.lane || !from.lane)
            return;
        auto& doc = *project.active().document;
        const auto& layer = doc.data.layers.at(from.lane - 1);
        // List rows run front to back. A gap refers to the boundary before removal.
        from.gap = layer.planes.size() - 1 - from.gap;
        to.gap = layer.planes.size() - to.gap;
        if (layer.opaque || layer.common.flags[0] || layer.planes.at(from.gap).opaque ||
            layer.planes.at(from.gap).common.flags[0])
            throw std::invalid_argument("layers.reorder_locked");
        std::vector<std::size_t> order(layer.planes.size());
        std::iota(order.begin(), order.end(), 0);
        order.erase(order.begin() + from.gap);
        order.insert(order.begin() + to.gap - (to.gap > from.gap), from.gap);
        cancel_transform();
        doc.order_planes(from.lane - 1, order, tr("layers.reorder_plane"));
        resolve_tool();
        refresh();
    };
    float y = 2;
    const float eye = std::min(30.f, width * .2f);
    // Indent the artwork names only. Every row shares the same two
    // leading columns, even inside nested folders and on narrow panels.
    const float mark = std::min(24.f, width * .15f);
    const float check_x = 3 + eye + 1;
    const float content = check_x + mark + 2;
    const float disclosure = std::min(25.f, width * .17f);
    const float fold_x = width - disclosure;
    auto visibility = [&](std::size_t i, std::optional<std::size_t> j, bool on, float height) {
        eye_button(
            dynamic_id++, 27201, {3, y, eye, height}, on, tr(on ? "layers.hide" : "layers.show"),
            [this, i, j, ready](unsigned mask) {
                if (ready())
                    layer_eye(i, j, 0, mask);
            },
            edit);
    };
    folders::Tree tree(data);
    auto visit = [&](auto&& self, folders::Id parent, unsigned depth) -> void {
        const auto& members = tree.at(parent).children;
        const float indent = std::min({width * .25f, 12.f * depth, std::max(0.f, fold_x - content - 60)});
        const float left = content + indent;
        for (std::size_t pos = members.size(); pos-- > 0;) {
            auto entry = members[pos];
            if (entry.folder) {
                auto id = entry.folder;
                auto& f = tree.at(id);
                const auto& group = f.value;
                const bool closed = state.folded_groups.contains(id);
                stack->entries.push_back({entry, parent, pos, f.children.size(), y, y + 32});
                eye_button(
                    dynamic_id++, 27201, {3, y, eye, 30}, group.visible, tr("layers.groupVisible"),
                    [this, id, ready](unsigned mask) {
                        if (ready())
                            layer_eye({}, {}, id, mask);
                    },
                    edit);
                icon(
                    dynamic_id++, 27201, {fold_x, y, disclosure, 30}, closed ? Glyph::Expand : Glyph::Down,
                    tr(closed ? "layers.expand_group" : "layers.fold_group"),
                    [this, id, view] {
                        auto& folded = panels.layout.panels.at(view).folded_groups;
                        if (!folded.erase(id))
                            folded.insert(id);
                        // Disclosure is a view operation. Store it on the next
                        // CLIP save without adding a drawing undo step.
                        auto& groups = project.active().document->data.groups;
                        if (auto g = std::ranges::find(groups, id, &LayerGroup::id); g != groups.end())
                            g->collapsed = folded.contains(id);
                        rebuild = true;
                    },
                    false, true, 14);
                const auto choice = checks->add({check_x, y, mark, 30}, edit, 0, 0, id, state.editing_group == id);
                auto name = folder_title(group);
                Widget effect{dynamic_id++, 27201, Kind::Button, {fold_x - 26, y, 25, 30}, 0, "ƒx"};
                effect.plain = true;
                effect.radius = 8;
                effect.enabled = edit && can_filter(0, id);
                effect.selected = group.effects.active();
                effect.accessible_name = effect.tip = tr("fx.folder") + " · " + name;
                effect.on_event = [this, id, ready](auto& s, Id who, const auto& e) {
                    if (e.type == ui::Input::Action && ready())
                        open_filters(0, s.bounds(who), s.surface_of(who), {}, false, id);
                };
                put(std::move(effect));
                Widget folder{dynamic_id++, 27201, Kind::Button, {left, y, std::max(1.f, fold_x - left - 27), 30}};
                folder.selected = state.editing_group == id;
                folder.accessible_name = name;
                folder.tip = tr("layers.drag_group") + " · " + tr(group.mask ? "layers.maskKeys" : "layers.alphaKeys");
                folder.paint = [this, name, opacity = group.opacity, on = folder.selected, tag = group.label,
                                mask = mask_thumbnail(group.mask, group.mask_inverted), enabled = group.mask_enabled,
                                painting = mask_target && !mask_effect && mask_effect.group == id,
                                locked = group.locked](auto& p, Box r) {
                    const auto c = ui::palette(scene().theme());
                    auto ink = on ? c.on_accent : c.ink;
                    if (tag)
                        p.box({r.x + 1, r.y + 1, 5, r.h - 2}, Color::rgb(*tag), 2);
                    const RowPreviews previews(r, true, bool(mask));
                    const auto x = previews.text;
                    glyph(p, previews.art, locked ? Glyph::LayerLock : Glyph::Folder, ink, 16);
                    if (!previews.mask.empty())
                        draw_mask(p, mask, previews.mask, enabled, painting ? c.ink : c.edge);
                    const auto text = name + (opacity == 100 ? std::string{} : "  " + std::to_string(opacity) + "%");
                    p.text({x, r.y, std::max(1.f, r.x + r.w - x - 24), r.h}, text, ink, 13);
                    glyph(p, {r.x + r.w - 24, r.y, 24, r.h}, Glyph::Drag, on ? ink : c.secondary, 14);
                };
                folder.on_event = [this, id, view, name, checks, choice](auto&, Id, const ui::Event& e) {
                    if (e.type != ui::Input::Action || checks->select(choice, e.modifiers))
                        return;
                    reset_art_checks();
                    mask_target = 0;
                    mask_effect = {};
                    art_checks[project.active_id()].groups.insert(id);
                    panels.layout.panels.at(view).check_anchor = {};
                    auto& v = panels.layout.panels.at(view);
                    v.editing_group = id;
                    v.group_name = name;
                    v.layer_tools_scroll = 0;
                    if (auto header = panels.control(view, 27200); header && scene().contains(*header))
                        scene().set_vertical_scroll(*header, 0, 0);
                    rebuild = true;
                };
                if (edit) {
                    bind_previews(folder, *this, view, 0, id, bool(group.mask), ready);
                    stack->attach(folder, entry);
                }
                put(std::move(folder));
                y += 32;
                if (!closed)
                    self(self, id, depth + 1);
                continue;
            }
            const auto i = entry.layer;
            const auto& l = data.layers[i];
            const bool plain = l.family == 0x10000100 && l.planes.size() == 1 && l.planes.front().family == 0x10000001;
            const bool foldable = !plain && !l.planes.empty();
            const auto uid = l.common.runtime_identity;
            const bool folded = foldable && state.folded_layers.contains(uid);
            const float row_height = std::max(23.f, 29.f * appearance.layer_size / 100);
            stack->entries.push_back({entry, parent, pos, 0, y, y + row_height + 1});
            const auto title = layer_title(i);
            visibility(i, {}, bool(l.common.flags[1]), row_height);
            if (foldable) {
                icon(
                    dynamic_id++, 27201, {fold_x, y, disclosure, row_height}, folded ? Glyph::Expand : Glyph::Down,
                    tr(folded ? "layers.expand_planes" : "layers.fold_planes"),
                    [this, view, uid] {
                        auto& set = panels.layout.panels.at(view).folded_layers;
                        if (!set.erase(uid))
                            set.insert(uid);
                        rebuild = true;
                    },
                    false, true, 13);
            }
            const bool primary = !state.editing_group && int(i) == data.current_layer;
            const bool plane_target = primary && checks->brush_on_plane(l);
            const auto choice = checks->add({check_x, y, mark, row_height}, edit && !l.opaque, uid, 0, 0,
                                            primary && !plane_target, primary);
            auto line = decoded(l.common.name, project.encoding());
            const auto kind = symbols::describe(l);
            if (line.empty())
                line = title;
            if (l.common.opacity != 100)
                line += "  " + std::to_string(l.common.opacity) + "%";
            auto edit_layer = [this, view, i, ready](bool rename) {
                if (!ready())
                    return;
                auto& owner = project.active().document->data.layers.at(i);
                if (owner.current_plane < 0 || owner.planes.empty())
                    return;
                mask_target = 0;
                panels.layout.panels.at(view).editing_group = 0;
                select_art_plane(i, owner.current_plane);
                if (rename)
                    layer_command("STUDIO_LAYER");
            };
            float right = foldable ? fold_x : width;
            if (!l.opaque && right - left >= 56) {
                const auto button = dynamic_id++;
                right -= 26;
                Widget fx{button, 27201, Kind::Button, {right, y, 25, row_height}};
                fx.plain = true;
                fx.radius = 8;
                fx.enabled = edit && can_filter(i);
                fx.selected = l.appearance.effects.active();
                fx.accessible_name = fx.tip = tr("fx.stack") + " · " + title;
                fx.paint = [this, on = fx.selected, enabled = fx.enabled](auto& p, Box r) {
                    auto c = ui::palette(scene().theme());
                    auto ink = on ? c.on_accent : c.ink;
                    if (!enabled)
                        ink.a = .38f;
                    p.text(r, "ƒx", ink, 14, ui::Align::Center);
                };
                fx.on_event = [this, i, ready](auto& scene, Id id, const auto& e) {
                    if (e.type == ui::Input::Action && ready())
                        open_filters(i, scene.bounds(id), scene.surface_of(id));
                };
                put(std::move(fx));
            }
            const bool rename = right - left >= 124;
            if (rename)
                icon(
                    dynamic_id++, 27201, {right - 26, y, 26, row_height}, Glyph::RenameItem, tr("layers.rename"),
                    [edit_layer] { edit_layer(true); }, false, edit && !l.opaque, 14);
            Widget owner{dynamic_id++,
                         27201,
                         Kind::Button,
                         {left, y, std::max(1.f, right - left - (rename ? 27 : 0)), row_height}};
            owner.plain = true;
            owner.accessible_name = title + (l.common.flags[0] ? tr("palettes.locked") : "");
            owner.tip = title + " · " + tr(l.appearance.mask ? "layers.maskKeys" : "layers.alphaKeys") + "  ·  " +
                        tr("layers.drag_owner");
            owner.selected = primary;
            owner.paint = [this, i, line, kind, edit, tag = l.appearance.label, reference = l.appearance.reference,
                           draft = l.appearance.draft, active = owner.selected, plain,
                           painting = mask_target == uid && !mask_effect && !mask_effect.group,
                           mask = mask_thumbnail(l.appearance.mask, l.appearance.mask_inverted),
                           enabled = l.appearance.mask_enabled, clipped = l.appearance.clipped,
                           locked = l.common.flags[0] || l.appearance.group_locked](auto& p, Box r) {
                auto c = ui::palette(scene().theme());
                if (tag)
                    p.box({r.x + 1, r.y + 1, 5, r.h - 2}, Color::rgb(*tag), 2);
                const RowPreviews previews(r, false, bool(mask));
                float x = previews.text;
                auto ink = active ? c.on_accent : c.ink;
                auto mark = [&](Glyph icon) {
                    glyph(p, {x, r.y, 16, r.h}, icon, ink, 14);
                    x += 17;
                };
                if (!previews.art.empty()) {
                    const auto preview = previews.art;
                    p.box(preview, c.background, 3, c.edge, 1);
                    if (auto image = layer_tile(i))
                        p.image(fit(preview.inset(1), image->width, image->height), image);
                    else if (plain)
                        glyph(p, preview, Glyph::Grid, ink, 12);
                }
                if (!previews.mask.empty())
                    draw_mask(p, mask, previews.mask, enabled, painting ? c.ink : c.edge);
                symbols::draw(p, {x, r.y, 19, r.h}, kind, ink);
                x += 23;
                if (locked)
                    mark(Glyph::LayerLock);
                if (clipped) {
                    const auto y = r.y + .5f * r.h;
                    p.line({x + 3, y - 6}, {x + 3, y + 3}, ink, 1.5f);
                    p.line({x + 3, y + 3}, {x + 9, y + 3}, ink, 1.5f);
                    p.line({x + 6, y}, {x + 9, y + 3}, ink, 1.5f);
                    p.line({x + 6, y + 6}, {x + 9, y + 3}, ink, 1.5f);
                    x += 13;
                }
                if (reference)
                    mark(Glyph::ReferenceLayer);
                if (draft)
                    mark(Glyph::DraftLayer);
                p.text({x, r.y, std::max(1.f, r.x + r.w - x - 24), r.h}, line, ink, 12);
                if (edit)
                    glyph(p, {r.x + r.w - 24, r.y, 24, r.h}, Glyph::Drag, active ? ink : c.secondary, 14);
            };
            owner.context_menu = edit && !l.opaque && l.current_plane >= 0 && !l.planes.empty();
            owner.on_event = [this, i, ready, edit_layer, checks, choice](auto& s, Id row, const ui::Event& e) {
                if (e.type == ui::Input::Context && ready()) {
                    cancel();
                    edit_layer(false);
                    const auto& doc = *project.active().document;
                    s.context_menu(row, e.position,
                                   {{tr("layers.properties"), "STUDIO_LAYER"},
                                    {tr(merge_down_label(doc.data)), "STUDIO_MERGE_DOWN", {},
                                     can_edit_layer(doc, LayerAction::MergeDown)},
                                    {},
                                    {tr("layers.delete"), "CEL_LAYER_DELETE", {}, delete_available(doc, false)}},
                                   [this, i, ready](std::string_view command) {
                                       if (ready() && project.active().document->data.current_layer == int(i))
                                           layer_command(command);
                                   });
                    return;
                }
                if (e.type != ui::Input::Action)
                    return;
                if (!checks->select(choice, e.modifiers))
                    edit_layer(e.clicks >= 2);
            };
            if (edit) {
                bind_previews(owner, *this, view, i, 0, bool(l.appearance.mask), ready);
                stack->attach(owner, entry);
            }
            put(std::move(owner));
            y += row_height + 1;
            if (foldable)
                rows->lanes[i + 1] = {port, {y}, false, row_height + 1};
            if (folded || !foldable) {
                y += 3;
                stack->entries.back().bottom = y;
                continue;
            }
            for (std::size_t j = l.planes.size(); j-- > 0;) {
                const auto& plane = l.planes[j];
                const float child = left + std::clamp(width - left - 60, 0.f, 13.f);
                std::string name = plane_title(i, j);
                float height = std::max(22.f, (compact ? 28.f : 35.f) * appearance.layer_size / 100);
                visibility(i, j, bool(plane.common.flags[1]), height);
                const auto plane_choice =
                    checks->add({check_x, y, mark, height}, edit && !l.opaque && !plane.opaque, uid,
                                plane.common.runtime_identity, 0, plane_target && int(j) == l.current_plane);
                Widget w{dynamic_id++,
                         27201,
                         Kind::Button,
                         {child, y, std::max(1.f, width - child), height}};
                w.plain = true;
                w.selected = int(i) == data.current_layer && int(j) == l.current_plane;
                auto index = std::to_string(i + 1) + "." + std::to_string(j + 1);
                w.tip = title + " · " + name + "    " + index;
                const bool frame = l.family == 0x40001000;
                auto ink = Color::rgb(color_word(plane.common.color));
                bool hidden = !l.common.flags[1] || !plane.common.flags[1];
                w.accessible_name = index + "  " + name;
                w.paint = [this, ink, tag = plane_label(plane), index, name, hidden, on = w.selected, compact, frame,
                           edit](auto& p, Box r) {
                    auto c = ui::palette(scene().theme());
                    auto fg = on ? c.on_accent : c.ink;
                    if (hidden)
                        fg.a = .43f;
                    if (tag)
                        p.box({r.x, r.y + 1, 4, r.h - 2}, Color::rgb(*tag), 2);
                    const float sw = compact ? 13 : 19;
                    ui::Rect badge{r.x + 6, r.y + (r.h - sw) / 2, sw, sw};
                    if (frame)
                        glyph(p, badge, Glyph::Fit, fg, sw);
                    else
                        p.box(badge, ink, 4, on ? c.on_accent : c.edge, 1, 1);
                    p.text({r.x + 13 + sw, r.y, std::max(1.f, r.w - (edit ? 39 : 16) - sw), r.h},
                           (r.w > 150 ? index + "  " : "") + name, fg, 12);
                    if (edit)
                        glyph(p, {r.x + r.w - 24, r.y, 24, r.h}, Glyph::Drag, fg, 14);
                };
                w.context_menu = edit && !l.opaque && !plane.opaque;
                w.on_event = [this, i, j, view, ready, checks, plane_choice](auto& s, Id row, const auto& e) {
                    if (e.type == ui::Input::Context && ready()) {
                        cancel();
                        mask_target = 0;
                        panels.layout.panels.at(view).editing_group = 0;
                        select_art_plane(i, j);
                        const auto& doc = *project.active().document;
                        const auto& owner = doc.data.layers.at(i);
                        const auto plane_id = owner.planes.at(j).common.runtime_identity;
                        s.context_menu(row, e.position,
                                       {{tr("layers.plane"), "STUDIO_PLANE", {}, plane_properties_available(doc)},
                                        {tr("layers.copy_plane"), "STUDIO_COPY_PLANE", {},
                                         !owner.appearance.group_locked && doc.can_copy_current_plane()},
                                        {tr("layers.mergePlane"), "STUDIO_MERGE_PLANE_DOWN", {},
                                         can_edit_layer(doc, LayerAction::MergePlaneDown)},
                                        {},
                                        {tr("layers.deletePlane"), "CEL_PLANE_DELETE", {}, delete_available(doc, true)}},
                                       [this, i, j, plane_id, ready](std::string_view command) {
                                           if (!ready())
                                               return;
                                           const auto& data = project.active().document->data;
                                           if (data.current_layer != int(i) || !data.active_plane() ||
                                               data.layers[i].current_plane != int(j) ||
                                               data.active_plane()->common.runtime_identity != plane_id)
                                               return;
                                           layer_command(command);
                                       });
                        return;
                    }
                    if (e.type == ui::Input::Action) {
                        if (checks->select(plane_choice, e.modifiers | liquid.modifiers.held))
                            return;
                        cancel();
                        mask_target = 0;
                        panels.layout.panels.at(view).editing_group = 0;
                        select_art_plane(i, j);
                        if (e.clicks >= 2)
                            layer_command("STUDIO_PLANE");
                    }
                };
                if (edit)
                    rows->attach(w, {i + 1, l.planes.size() - 1 - j});
                put(w);
                y += height + 1;
                rows->lanes.at(i + 1).edges.push_back(y);
            }
            y += 4;
            stack->entries.back().bottom = y;
        }
    };
    visit(visit, 0, 0);
    if (edit) {
        put(rows->overlay(scene(), dynamic_id++, 27201, {0, 0, width, y}));
        put(stack->overlay(dynamic_id++, 27201, width, y, scene()));
    }
    if (data.active_plane() && fixed_ink(*data.active_plane())) {
        button(
            15716, 27201, {5, y, std::max(1.f, width - 5), 31}, tr("layers.use_ink"),
            [this] { layer_command("STUDIO_USE_PLANE_INK"); }, false, edit && plane_properties_available(document),
            tr("layers.ink_tip"));
        y += 37;
    }
    if (data.active_plane() && data.layers.at(data.current_layer).planes.size() > 1) {
        button(
            15718, 27201, {5, y, std::max(1.f, width - 5), 31}, tr("layers.delete_plane"),
            [this] { layer_command("CEL_PLANE_DELETE"); }, false, edit && delete_available(document, true));
        y += 37;
    }
    if (edit)
        checks->finish_column(y + 6, check_x, mark);
    scroll_panel(27201, y + 6);
}
void App::layer_dialog(Box v) {
    if (!project.editable()) {
        cut.page = CutPage::None;
        return;
    }
    auto& d = *project.active().document;
    auto i = std::size_t(d.data.current_layer);
    auto& l = d.data.layers.at(i);
    auto j = std::size_t(l.current_plane);
    bool creating = cut.page == CutPage::NewLayer;
    const bool adding = cut.page == CutPage::NewPlane;
    bool plane = cut.page == CutPage::Plane;
    const bool paper =
        (creating && correction_layer(cut.layer_family)) || (cut.page == CutPage::Layer && correction_layer(l.family));
    const bool color_picker = paper ? true : adding ? line_plane(cut.plane_family) : plane && fixed_ink(l.planes.at(j));
    const bool colors = creating && cut.layer_family == 0x22100000;
    const float w = std::min(v.w - 22, colors ? 560.f : color_picker ? 540.f : 462.f);
    const float h = std::min(v.h - 24, colors         ? 558.f
                                       : paper        ? 566.f
                                       : color_picker ? (adding ? 526.f : 478.f)
                                                      : 293.f);
    auto close = [this] {
        discard_slider();
        cut.page = CutPage::None;
        rebuild = true;
    };
    Widget modal{Dlg, 0, Kind::Modal, {(v.w - w) / 2, (v.h - h) * .4f, w, h}, 32};
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    modal.radius = 16;
    modal.on_event = [close](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            close();
    };
    put(modal);
    label(15600, Dlg, {19, 12, w - 42, 33},
          tr(adding     ? "layers.new_plane"
             : creating ? "layers.new"
             : plane    ? "layers.plane"
                        : "layers.properties"),
          18);
    label(15601, Dlg, {20, 60, 92, 32}, tr("layers.name"));
    Widget title{15602, Dlg, Kind::TextField, {114, 58, w - 136, 36}, 0, cut.fields[0]};
    title.accessible_name = tr("layers.name");
    title.on_event = [this](auto& s, auto id, const auto& e) {
        if (e.type == ui::Input::Change)
            cut.fields[0] = s.get(id).text;
    };
    put(title);
    if (adding) {
        auto types = new_plane_families(l);
        std::vector<std::string> choices;
        for (auto family : types)
            choices.push_back(family_title(family));
        const auto index = std::ranges::find(types, cut.plane_family) - types.begin();
        label(15603, Dlg, {20, 105, 92, 34}, tr("layers.kind"));
        dropdown(15630, Dlg, {114, 104, w - 136, 35}, std::move(choices), index, [this, types](auto n) {
            if (cut.fields[0] == family_title(cut.plane_family))
                cut.fields[0] = family_title(types.at(n));
            cut.plane_family = types.at(n);
            rebuild = true;
        });
        if (color_picker)
            plane_color_picker({20, 152, w - 40, h - 243});
        else
            label(15605, Dlg, {20, 151, w - 40, 40}, tr("layers.free_ink"), 12);
    } else if (creating) {
        label(15603, Dlg, {20, 110, 92, 31}, tr("layers.kind"));
        std::vector<std::string> choices;
        auto kinds = layer_choices(d.data);
        for (auto kind : kinds) {
            auto text = layer_caption(kind);
            if (kind == 0x12000200 || kind == 0x14002000)
                text += " 8× " + tr("layers.binary");
            choices.push_back(std::move(text));
        }
        const auto index = std::ranges::find(kinds, cut.layer_family) - kinds.begin();
        dropdown(15604, Dlg, {114, 108, w - 136, 36}, choices, index, [this, kinds](auto n) {
            const auto kind = kinds.at(n);
            if (!correction_layer(cut.layer_family) && correction_layer(kind)) {
                cut.original_color = cut.plane_color = next_paper(project.active().document->data);
                cut.correction_paper = true;
                cut.color_page = 0;
                cut.plane_hue = hue;
            }
            cut.layer_family = kind;
            rebuild = true;
        });
        if (colors)
            trace_planes({18, 150, w - 36, h - 237});
        if (cut.layer_family == 0x10040000 || cut.layer_family == 0x12000200)
            label(15605, Dlg, {20, 155, w - 40, 40},
                  tr(cut.layer_family == 0x10040000 ? "layers.shadow_info" : "layers.binary_info"), 12);
    } else if (plane) {
        if (l.family == 0x40001000)
            label(15605, Dlg, {20, 155, w - 40, 40}, tr("layers.frame_help"), 12);
        else if (color_picker)
            plane_color_picker({20, 104, w - 40, h - 195});
        else
            label(15605, Dlg, {20, 155, w - 40, 40}, tr("layers.free_ink"), 12);
    } else {
        auto caption = [this] { return tr("layers.opacity") + "  " + cut.fields[1] + "%"; };
        label(15603, Dlg, {20, 111, 145, 30}, caption(), 13);
        slider(15604, Dlg, {156, 111, w - 178, 32}, 0, 100, std::stoi(cut.fields[1]), [this, caption, i](auto value) {
            const int opacity = int(std::round(value));
            cut.fields[1] = std::to_string(opacity);
            scene().set_text(15603, caption());
            preview_slider(15604, [i, opacity](DocumentData& data) { data.layers.at(i).common.opacity = opacity; });
        });
    }
    if (paper) {
        button(
            15650, Dlg, {20, 151, 145, 32}, tr("layers.colorPaper"),
            [this] {
                cut.correction_paper = !cut.correction_paper;
                if (cut.correction_paper && !(cut.plane_color >> 48))
                    cut.plane_color = next_paper(project.active().document->data);
                rebuild = true;
            },
            cut.correction_paper, true, tr("layers.paperTip"));
        for (unsigned k = 0; k < 3; ++k) {
            auto tint = paper_tint(k);
            Widget chip{15651 + k, Dlg, Kind::Button, {174.f + k * 50.f, 150, 47, 34}};
            chip.tip = chip.accessible_name = tr("layers.colorPaper") + " " + std::to_string(k + 1);
            chip.selected = cut.correction_paper && color_word(tint) == color_word(cut.plane_color);
            chip.paint = [tint, selected = chip.selected, this](auto& p, Box r) {
                auto c = ui::palette(scene().theme());
                p.box(r.inset(1), c.background, 6, selected ? c.accent : c.edge, selected ? 2 : 1);
                p.box(r.inset(4), Color::rgb(color_word(tint)), 4, {}, 0, 1);
                if (selected)
                    glyph(p, r, Glyph::Check, Color::rgb(0x222937), 16);
            };
            chip.on_event = [this, tint](auto&, Id, const auto& e) {
                if (e.type != ui::Input::Action)
                    return;
                cut.correction_paper = true;
                cut.plane_color = tint;
                rebuild = true;
            };
            put(std::move(chip));
        }
        label(15654, Dlg, {329, 151, w - 348, 32}, tr("layers.paperPreview"), 12);
        if (cut.correction_paper && h >= 390)
            plane_color_picker({20, 191, w - 40, h - 282});
    }
    label(15606, Dlg, {20, h - 88, w - 40, 31},
          cut.error.empty() && paper          ? tr("layers.paperTip")
          : cut.error.empty() && color_picker ? tr(adding ? "layers.plane_tip" : "layers.ink_tip")
                                              : cut.error,
          12);
    button(15607, Dlg, {w - 232, h - 53, 94, 37}, tr("dialogs.cancel"), close);
    button(
        15608, Dlg, {w - 131, h - 53, 109, 37}, tr("key_manager.ok"),
        [this, i, j, adding, creating, plane, close] {
            try {
                auto& doc = *project.active().document;
                auto bytes = encode_native_preference_text(cut.fields[0], project.encoding());
                if (bytes.size() > 255 || cut.fields[0].find('\0') != std::string::npos)
                    throw std::invalid_argument(tr("layers.bad_name"));
                if (adding) {
                    auto& owner = doc.data.layers.at(i);
                    const auto types = new_plane_families(owner);
                    const auto type = cut.plane_family;
                    if (!can_add_plane(doc) || std::ranges::find(types, type) == types.end())
                        throw std::invalid_argument("layers.no_plane");
                    auto child =
                        make_plane(owner, type, std::move(bytes), line_plane(type) ? cut.plane_color : pack_ink(0));
                    auto position = plane_position(owner, type);
                    doc.insert_plane(i, position, std::move(child), tr("layers.new_plane"));
                    doc.data.layers[i].runtime_new_plane_type = type;
                } else if (creating) {
                    auto next = create_drawing_layer(doc.data, cut.layer_family, bytes);
                    if (cut.layer_family == 0x22100000)
                        setup_trace_planes(next);
                    if (correction_layer(cut.layer_family)) {
                        next.common.flags[4] = cut.correction_paper;
                        next.common.color = cut.plane_color;
                    }
                    const bool above = doc.data.layers.at(i).family == 0x40001000 || cut.layer_family == 0x10040000 ||
                                       cut.layer_family == 0x14002000 || cut.layer_family == 0x24400000;
                    const auto insert = above ? i : i + 1;
                    doc.insert_layer(insert, std::move(next), tr("layers.new"));
                    if (cut.layer_family == 0x22100000) {
                        preferences_.default_planes = cut.trace_colors;
                        preferences_.trace_palette = cut.trace_palette;
                        if (!opts.settings.empty() && !settings_error && !opts.demo) {
                            try {
                                preferences_.save(opts.settings);
                            } catch (const std::exception& e) {
                                message(tr(e.what()));
                            }
                        }
                    }
                    if (cut.layer_family == 0x10040000)
                        request_shadow();
                } else if (plane) {
                    auto fields = doc.plane_properties(i, j);
                    if (cut.fields[0] != cut.original_name) {
                        fields.name = bytes;
                        doc.set_plane_properties(i, j, fields, tr("layers.rename"));
                    }
                    if (fixed_ink(doc.data.layers.at(i).planes.at(j)) && fields.color != cut.plane_color) {
                        fields.color = cut.plane_color;
                        doc.set_plane_properties(i, j, fields, tr("layers.use_ink"));
                    }
                } else {
                    if (correction_layer(doc.data.layers.at(i).family)) {
                        const auto& stored = doc.data.layers.at(i).common;
                        if (stored.color != cut.plane_color || bool(stored.flags[4]) != cut.correction_paper)
                            doc.transact(
                                tr("layers.colorPaper"),
                                [&](DocumentData& data) {
                                    auto& common = data.layers.at(i).common;
                                    common.flags[4] = cut.correction_paper;
                                    common.color = cut.plane_color;
                                },
                                HistorySelection::PreserveCurrent);
                    }
                    auto fields = doc.layer_properties(i);
                    if (cut.fields[0] != cut.original_name) {
                        fields.name = bytes;
                        doc.set_layer_properties(i, fields, tr("layers.rename"));
                    }
                    fields.opacity = std::stoi(cut.fields[1]);
                    doc.set_layer_properties(i, fields, tr("layers.opacity"));
                }
                const bool shadow = creating && cut.layer_family == 0x10040000;
                close();
                resolve_tool();
                if (shadow)
                    choose_shadow_tool();
                refresh();
            } catch (const std::exception& e) {
                scene().set_text(15606, tr(e.what()));
            }
        },
        true);
}
}  // namespace retas::studio
