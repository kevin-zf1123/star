#include "artwork.hpp"
#include "../../tools/layer_actions.hpp"
#include "../../document/selection/clipboard_stack.hpp"
#include "retas/layer_plane.hpp"
#include "retas/document_geometry.hpp"
#include "retas/clipboard.hpp"
#include "retas/selection.hpp"
#include "retas/clear_menu.hpp"
#include <numeric>

namespace retas::studio::sdk {
namespace {
Bytes name_of(const Project& p, const Json& name) {
    auto text = string(name, 255);
    auto value = encode_native_preference_text(text, p.encoding());
    require(value.size() <= 255 && decode_native_preference_text(value, p.encoding()) == text,
            "Name cannot be represented");
    return value;
}
size_t layer_index(const DocumentData& d, uint64_t id) {
    auto it = std::ranges::find_if(d.layers, [&](const auto& l) { return l.common.runtime_identity == id; });
    current(it != d.layers.end());
    return size_t(it - d.layers.begin());
}
bool available(const Layer& l) {
    return !l.opaque && !l.appearance.group_locked && l.common.runtime_operable && !l.common.flags[0];
}
void folder_access(const DocumentData& d, uint64_t id, bool allow_self = false) {
    for (size_t depth = 0; id; ++depth) {
        require(depth < d.groups.size(), "Invalid folder hierarchy");
        auto it = std::ranges::find(d.groups, id, &LayerGroup::id);
        current(it != d.groups.end());
        require((allow_self && depth == 0) || !it->locked, "Protected folder", RETAS_DENIED);
        id = it->parent;
    }
}
int coord(const Json& n) {
    require(n.is_number_integer(), "Expected an integer");
    return int(real(n, -1000000, 1000000));
}
}  // namespace
void protect_art(Document& doc, const Json& a) {
    auto& d = doc.data;
    require(!d.unrestored_external_content, "Unrestored content", RETAS_DENIED);
    fields(a, {"session", "target", "kind", "locked", "group"});
    bool on = boolean(a.at("locked"));
    const auto kind = identifier(a.at("kind"));
    const auto& l = d.layers.at(d.current_layer);
    if (kind == "group") {
        auto id = number(a.at("group"), UINT64_MAX, 1);
        folder_access(d, id, true);
        if (std::ranges::find(d.groups, id, &LayerGroup::id)->locked != on)
            edit_folder(doc, id, FolderAction::Lock);
        return;
    }
    require(!l.opaque && !l.appearance.group_locked && l.common.runtime_operable, "Invalid target", RETAS_DENIED);
    if (kind == "layer") {
        if (bool(l.common.flags[0]) != on)
            require(edit_layer(doc, LayerAction::Lock), "Unavailable", RETAS_DENIED);
    } else if (kind == "plane") {
        auto& plane = *d.active_plane();
        require(available(l) && !plane.opaque && plane.common.runtime_operable, "Protected parent", RETAS_DENIED);
        if (bool(plane.common.flags[0]) != on)
            doc.transact("@layers.change", [&](auto& data) { data.active_plane()->common.flags[0] = on; });
    } else
        throw Error(RETAS_INVALID, "Unknown lock kind");
}

void edit_group(Document& doc, const Json& a) {
    auto op = identifier(a.at("op"));
    auto& d = doc.data;
    require(!d.unrestored_external_content, "Unrestored content", RETAS_DENIED);
    if (op == "create") {
        fields(a, {"session", "target", "op", "name", "parent", "empty"});
        auto parent = a.contains("parent") ? number(a.at("parent")) : 0;
        folder_access(d, parent);
        const bool empty = a.contains("empty") && boolean(a.at("empty"));
        require(empty || available(d.layers.at(d.current_layer)), "Protected layer", RETAS_DENIED);
        (void)create_folder(doc, string(a.at("name"), 255), empty, parent);
        return;
    }
    auto id = number(a.at("id"), UINT64_MAX, 1);
    folder_access(d, id);
    const auto& folder = *std::ranges::find(d.groups, id, &LayerGroup::id);
    if (op == "move" || op == "duplicate") {
        fields(a, {"session", "target", "op", "id", "parent", "gap"});
        auto parent = number(a.at("parent"));
        folder_access(d, parent);
        move_layer_entry(doc, id, 0, parent, number(a.at("gap"), d.groups.size() + d.layers.size()), op == "duplicate");
        return;
    }
    fields(a, {"session", "target", "id", "op", "value"});
    using enum FolderAction;
    if (op == "rename")
        edit_folder(doc, id, Rename, 0, string(a.at("value"), 255));
    else if (op == "ungroup")
        edit_folder(doc, id, Ungroup);
    else if (op == "opacity")
        edit_folder(doc, id, Opacity, unsigned(number(a.at("value"), 100)));
    else if (op == "blend")
        edit_folder(doc, id, Blend, unsigned(number(a.at("value"), 255)));
    else if (op == "label")
        edit_folder(doc, id, Label, a.at("value").is_null() ? 0x1000000u : unsigned(number(a.at("value"), 0xffffff)));
    else if (op == "visible") {
        if (folder.visible != boolean(a.at("value")))
            edit_folder(doc, id, Visible);
    } else if (op == "mask.enabled" || op == "mask.inverted") {
        require(bool(folder.mask), "Missing folder mask", STAR_UNSUPPORTED);
        bool enable = op == "mask.enabled";
        if ((enable ? folder.mask_enabled : folder.mask_inverted) != boolean(a.at("value")))
            edit_folder(doc, id, enable ? MaskEnabled : InvertMask);
    } else
        throw Error(STAR_UNSUPPORTED, "Unknown group operation");
}

void edit_plane(Project& project, Document& doc, const Json& a) {
    auto op = identifier(a.at("op"));
    auto& data = doc.data;
    auto i = size_t(data.current_layer);
    auto& owner = data.layers.at(i);
    const auto j = size_t(owner.current_plane);
    auto& plane = owner.planes.at(j);
    require(available(owner) && !data.unrestored_external_content && !owner.provider_object, "Protected layer",
            RETAS_DENIED);
    if (op == "create") {
        fields(a, {"session", "target", "op", "name", "family", "color", "gap"});
        auto family = uint32_t(number(a.at("family"), UINT32_MAX));
        auto choices = new_plane_families(owner);
        require(std::ranges::find(choices, family) != choices.end(), "Incompatible plane", STAR_UNSUPPORTED);
        auto next = make_plane(owner, family, name_of(project, a.at("name")),
                               a.contains("color") ? number(a.at("color")) : 0xffff000000000000ull);
        auto gap = a.contains("gap") ? number(a.at("gap"), owner.planes.size()) : plane_position(owner, family);
        doc.insert_plane(i, gap, std::move(next), "@layers.new_plane");
        return;
    }
    require(!plane.opaque && plane.common.runtime_operable && !plane.common.flags[0], "Protected plane", RETAS_DENIED);
    if (op == "rename" || op == "color") {
        fields(a, {"session", "target", "op", "value"});
        require(doc.can_edit_current_plane_properties(), "Unsupported plane properties", STAR_UNSUPPORTED);
        auto fields = doc.plane_properties(i, j);
        if (op == "rename")
            fields.name = name_of(project, a.at("value"));
        else {
            require(plane.common.flags[4] && plane.family != 0x10000001, "Plane has no fixed ink", STAR_UNSUPPORTED);
            fields.color = number(a.at("value"));
        }
        doc.set_plane_properties(i, j, std::move(fields), "@layers.change");
    } else if (op == "visible" || op == "opacity") {
        fields(a, {"session", "target", "op", "value"});
        auto value = op == "visible" ? int(boolean(a.at("value"))) : int(number(a.at("value"), 100));
        if (value == (op == "visible" ? int(plane.common.flags[1]) : plane.common.opacity))
            return;
        doc.transact("@layers.change", [&](auto& next) {
            auto& p = *next.active_plane();
            if (op == "visible") {
                p.common.flags[1] = value;
                p.visibility_modified = true;
            } else
                p.common.opacity = value;
        });
    } else if (op == "label") {
        fields(a, {"session", "target", "op", "value"});
        const auto value = a.at("value").is_null() ? 0x1000000u : unsigned(number(a.at("value"), 0xffffff));
        edit_layer(doc, LayerAction::PlaneLabel, value);
    } else if (op == "move" || op == "duplicate") {
        fields(a, {"session", "target", "op", "destination", "gap"});
        const auto dst = a.contains("destination") ? layer_index(data, number(a.at("destination"))) : i;
        auto n = data.layers.at(dst).planes.size();
        size_t gap = a.contains("gap") ? number(a.at("gap"), n) : n;
        if (dst != i) {
            require(data.dga && available(data.layers.at(dst)), "Incompatible destination", RETAS_DENIED);
            transfer_plane_entry(doc, i, j, dst, gap, op == "duplicate");
        } else if (op == "duplicate")
            duplicate_plane_entry(doc, i, j, gap);
        else if (gap != j && gap != j + 1) {
            std::vector<size_t> order(n);
            std::iota(order.begin(), order.end(), 0);
            order.erase(order.begin() + j);
            order.insert(order.begin() + (gap > j ? gap - 1 : gap), j);
            doc.order_planes(i, order, "@layers.reorder_plane");
        }
    } else if (op == "delete") {
        fields(a, {"session", "target", "op"});
        require(doc.can_delete_selected_planes(), "Last or protected plane", RETAS_DENIED);
        auto staged = doc;
        for (size_t n = 0; n < owner.planes.size(); ++n)
            staged.data.layers[i].planes[n].common.flags[2] = n == j;
        require(staged.delete_selected_planes("@layers.delete"), "Plane cannot be deleted", RETAS_DENIED);
        std::swap(staged, doc);
    } else if (op == "mergeDown") {
        fields(a, {"session", "target", "op"});
        require(edit_layer(doc, LayerAction::MergePlaneDown), "Cannot merge these planes", RETAS_DENIED);
    } else if (op == "convert" || op == "mergeSame") {
        require(std::ranges::none_of(owner.planes, [](const auto& p) { return p.common.flags[0] || p.opaque; }),
                "Protected plane", RETAS_DENIED);
        ElementConvertOptions how;
        if (op == "convert") {
            fields(a, {"session", "target", "op", "family", "name", "keep", "depth"});
            how.family = uint32_t(number(a.at("family"), UINT32_MAX));
            if (a.contains("name"))
                how.name = name_of(project, a.at("name"));
            how.keep_source = a.contains("keep") && boolean(a.at("keep"));
            if (a.contains("depth"))
                how.depth = int(number(a.at("depth"), 64, 1));
            auto choices = convert_plane_families(owner);
            require(std::ranges::find(choices, how.family) != choices.end(), "Incompatible plane", STAR_UNSUPPORTED);
        } else
            fields(a, {"session", "target", "op"});
        require(
            doc.edit_layer_plane(op == "convert" ? LayerPlaneOperation::ConvertPlane : LayerPlaneOperation::MergePlanes,
                                 how, "@layers.change"),
            "No eligible plane", STAR_UNSUPPORTED);
    } else
        throw Error(STAR_UNSUPPORTED, "Unknown plane operation");
}

void Session::State::clipboard(Document& doc, const PluginCaller& c, const Json& a) {
    auto op = identifier(a.at("op"));
    auto key = std::pair{c.origin, c.activation};
    auto& data = doc.data;
    auto layer = size_t(data.current_layer);
    auto& owner = data.layers.at(layer);
    auto plane = size_t(owner.current_plane);
    auto label = a.contains("label") ? string(a.at("label"), 256) : "@layers.change";
    require(!data.unrestored_external_content, "Drawing not ready", RETAS_DENIED);
    if (op == "release") {
        fields(a, {"session", "target", "op"});
        clipboards.erase(key);
        return;
    }
    if (op == "paste" || op == "pasteHere" || op == "convertPaste") {
        const auto at = clipboards.find(key);
        require(at != clipboards.end() && at->second, "No clipboard for this caller", RETAS_DENIED);
        if (op == "convertPaste") {
            fields(a, {"session", "target", "op", "label", "family", "layer"});
            ConvertPasteOptions how;
            how.new_layer = boolean(a.at("layer"));
            how.family = uint32_t(number(a.at("family"), UINT32_MAX));
            require(doc.convert_paste(*at->second, how, label), "Incompatible clipboard", STAR_UNSUPPORTED);
        } else {
            fields(a, {"session", "target", "op", "label"});
            bool here = op == "pasteHere";
            require(!here || (!owner.provider_object && !owner.appearance.lock_alpha && owner.common.flags[1] &&
                              owner.appearance.visible() && data.active_plane()->common.flags[1]),
                    "Protected destination", RETAS_DENIED);
            FloatingTarget dest{layer, plane};
            require(doc.paste_settled(*at->second, label, here ? &dest : nullptr), "Incompatible clipboard",
                    STAR_UNSUPPORTED);
        }
        return;
    }
    fields(a, {"session", "target", "op", "label", "scope"});
    const bool copying = op == "copy" || op == "cut";
    const bool clearing = op == "clear" || op == "cut";
    require(copying || clearing, "Unknown clipboard action");
    if (copying)
        require(clipboards.contains(key) || clipboards.size() < 16, "Too many clipboard owners", STAR_LIMIT);
    auto scope = a.value("scope", "plane");
    ArtChecks checks;
    if (scope == "layer")
        checks.layers.insert(owner.common.runtime_identity);
    else
        require(scope == "plane", "Unsupported clipboard scope");
    const auto targets = selected_art(data, checks, clearing ? ArtUse::Clear : ArtUse::Clipboard);
    require(targets.size() == 1 && targets.contains(layer) && !targets.at(layer).empty() &&
                (!clearing || !owner.provider_object),
            "No eligible source", RETAS_DENIED);
    Document temp(share_artwork(data));
    temp.region_selection =
        doc.region_selection.active() ? doc.region_selection : full_selection(data.base.width(), data.base.height());
    const auto flags = temp.region_selection.vector_flags ? temp.region_selection.vector_flags : 0x321u;
    temp.region_selection.vector_flags = flags;
    temp.application_vector_selection_flags = flags;
    mark_art(temp.data, targets);
    std::shared_ptr<const SelectionCopyPacket> packet;
    if (copying) {
        if (temp.region_selection.state == SelectionLayerState::FullPlane &&
            temp.region_selection.origin == std::array<int, 2>{} &&
            temp.region_selection.bounds == Rect{0, 0, data.base.width(), data.base.height()})
            packet = selection_copy_detail::copy_stack(temp.data, targets, checks.layers, {});
        if (!packet) {
            SelectionCopyOptions options;
            options.explicit_planes = true;
            options.copy_paint_and_line = 0;
            packet = selection_copy_detail::bind_selection(temp.data, {}, temp.copy_selection(options, {}));
        }
        require(packet && packet->layers && !packet->layers->empty(), "Empty clipboard source", STAR_UNSUPPORTED);
    }
    if (clearing) {
        auto cleared = execute_clear_menu(temp, ClearMenuOptions{flags});
        require(cleared.handled && !cleared.cancelled && !cleared.stale && cleared.error.empty(),
                "Cannot clear selection", STAR_UNSUPPORTED);
        if (cleared.storage_changed) {
            restore_art_marks(temp.data, data);
            doc.transact(
                label, [&](auto& d) { d.layers.at(layer) = std::move(temp.data.layers.at(layer)); },
                HistorySelection::PreserveCurrent);
        }
    }
    if (copying)
        clipboards.insert_or_assign(std::move(key), std::move(packet));
}

Json guide_state(const Document& d) {
    auto& g = d.grid;
    auto items = Json::array();
    for (auto& r : d.guide.records)
        items.push_back({{"vertical", r.orientation == 1},
                         {"position", guide_coordinate(d.guide, r)},
                         {"selected", bool(r.marker)}});
    return {{"origin", g.origin},
            {"spacingCm", grid_spacing_cm(g)},
            {"subdivisions", g.subdivisions},
            {"enabled", g.enabled},
            {"guides", std::move(items)},
            {"guideOrigin", d.guide.origin},
            {"guidesEnabled", d.guide.enabled}};
}
void guide_edit(Document& doc, const Json& a) {
    auto op = identifier(a.at("op"));
    if (op == "grid") {
        fields(a, {"session", "target", "op", "spacingMm", "subdivisions", "origin"});
        auto before = doc.grid;
        auto next = before;
        auto cfg = grid_settings(next);
        if (a.contains("spacingMm"))
            cfg.spacing = {real(a.at("spacingMm"), .001, 100000.), 2, next.dpi};
        if (a.contains("subdivisions"))
            cfg.subdivisions = int(number(a.at("subdivisions"), 1000, 1));
        if (a.contains("origin")) {
            auto& pos = a.at("origin");
            require(pos.is_array() && pos.size() == 2, "Invalid grid origin");
            for (size_t k = 0; k < 2; ++k)
                cfg.position[k] = {double(coord(pos[k])), 0, next.dpi};
        }
        set_grid_settings(next, cfg, a.contains("origin"));
        doc.grid = next;
        try {
            doc.commit_grid_settings(before, "@pattern.grid");
        } catch (...) {
            doc.grid = before;
            throw;
        }
        return;
    }
    auto& list = doc.guide.records;
    if (op == "add") {
        fields(a, {"session", "target", "op", "vertical", "position"});
        require(list.size() < 4096, "Too many guides", STAR_LIMIT);
        list.push_back({{double(coord(a.at("position"))), 0, doc.guide.dpi}, int(boolean(a.at("vertical"))), 0});
        try {
            doc.commit_guide_created(list.size() - 1, "@selection.add_guide");
        } catch (...) {
            list.pop_back();
            throw;
        }
        return;
    }
    const auto index = number(a.at("index"));
    auto& r = list.at(index);
    std::vector<GuideSnapshot> old{{index, r}};
    if (op == "remove") {
        fields(a, {"session", "target", "op", "index"});
        doc.commit_guide_edit(old, GuideEditMode::Removed, "@selection.remove_guide");
        list.erase(list.begin() + index);
    } else {
        fields(a, {"session", "target", "op", "index", "position"});
        require(op == "move", "Unknown guide edit");
        r.position = {double(coord(a.at("position"))), 0, doc.guide.dpi};
        try {
            doc.commit_guide_edit(old, GuideEditMode::Modified, "@selection.move_guide");
        } catch (...) {
            r = old.front().record;
            throw;
        }
    }
}

void edit_canvas(Document& d, const Json& a) {
    auto op = identifier(a.at("op"));
    require(std::ranges::none_of(d.data.layers,
                                 [](const auto& l) {
                                     return l.common.flags[0] || l.appearance.group_locked || l.provider_object ||
                                            std::ranges::any_of(l.planes,
                                                                [](const auto& p) { return p.common.flags[0]; });
                                 }),
            "Protected content", RETAS_DENIED);
    static const std::map<std::string, int> transforms = {
        {"flipX", 28}, {"flipY", 29}, {"rotateLeft", 30}, {"rotateRight", 31}};
    if (auto it = transforms.find(op); it != transforms.end()) {
        fields(a, {"session", "target", "op"});
        d.transform_page(it->second);
        return;
    }
    require(a.contains("discardHistory") && boolean(a.at("discardHistory")), "Canvas changes require discardHistory",
            RETAS_DENIED);
    if (op == "trim" || op == "fitCamera") {
        fields(a, {"session", "target", "op", "discardHistory"});
        if (op == "trim")
            d.trim_document();
        else
            d.fit_camera_frame();
        return;
    }
    auto w = int(number(a.at("width"), 65535, 1)), h = int(number(a.at("height"), 65535, 1));
    require(uint64_t(w) * h <= 128u * 1024 * 1024, "Image too large", STAR_LIMIT);
    if (op == "resize") {
        fields(a, {"session", "target", "op", "width", "height", "anchor", "offset", "discardHistory"});
        auto dpi = d.data.base.dpi;
        ImageSizeRequest r{{double(w), 0, dpi}, {double(h), 0, dpi}};
        if (a.contains("anchor"))
            r.placement = int(number(a.at("anchor"), 9, 1));
        if (a.contains("offset")) {
            auto& pos = a.at("offset");
            require(pos.is_array() && pos.size() == 2 && !a.contains("anchor"), "Invalid custom placement");
            r.placement = 10;
            r.custom = {coord(pos[0]), coord(pos[1])};
        }
        d.change_image_size(r);
    } else {
        fields(a, {"session", "target", "op", "width", "height", "dpi", "resample", "discardHistory"});
        require(op == "resolution", "Unknown canvas edit");
        double dpi = real(a.at("dpi"), 1, 100000.);
        d.change_image_resolution({{double(w), 0, dpi}, {double(h), 0, dpi}, dpi, w, h, boolean(a.at("resample"))});
    }
}
}  // namespace retas::studio::sdk
