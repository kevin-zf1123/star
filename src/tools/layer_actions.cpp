#include "../document/layer_plane_internal.hpp"
#include "../document/layer_groups.hpp"
#include <climits>
#include "layer_actions.hpp"
#include "process_area.hpp"
#include "layer_merge.hpp"
#include "../canvas/layer_composite.hpp"
#include "retas/layer_plane.hpp"
#include "retas/stylos_vector_layer.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace retas::studio {
std::vector<unsigned> layer_choices(const DocumentData& data) {
    if (!data.dga)
        return {0x10000100};
    std::vector<unsigned> kinds{0x22100000, 0x10000100, 0x12000200, 0x14002000, 0x24400000};
    if (std::ranges::find(data.layers, 0x10040000u, &Layer::family) == data.layers.end())
        kinds.push_back(0x10040000);
    return kinds;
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
namespace {
using enum LayerAction;
bool raster_only(const Layer& l) {
    return l.planes.size() == 1 && l.planes[0].raster && l.planes[0].raster->can_edit() &&
           l.planes[0].family == 0x10000001 && l.family == 0x10000100;
}
bool locked_child(const Layer& l) {
    return std::ranges::any_of(l.planes, [](auto& p) { return p.opaque || p.common.flags[0]; });
}
bool can_collapse(const DocumentData& d, const Layer& l) {
    // Never silently crop overhanging layers or discard hidden artwork.
    return !l.opaque && !l.common.flags[0] && l.common.flags[1] && !l.appearance.lock_alpha && !locked_child(l) &&
           l.common.x >= 0 && l.common.y >= 0 && std::int64_t(l.common.x) + l.common.width <= d.base.width() &&
           std::int64_t(l.common.y) + l.common.height <= d.base.height() &&
           std::ranges::all_of(l.planes, [](auto& p) { return p.common.flags[1]; }) &&
           (raster_only(l) || l.family == 0x22100000 || l.family == 0x24400000 || l.family == 0x10000100);
}
void set_mask(Raster& raster, int x, int y, std::uint8_t value) {
    constexpr int n = Raster::tile_side;
    TileCoord key{x / n, y / n};
    if (!value && !raster.tiles.contains(key))
        return;
    auto& tile = raster.tiles[key];
    if (!tile)
        tile = std::make_shared<Bytes>(n * n);
    else if (tile.use_count() != 1)
        tile = std::make_shared<Bytes>(*tile);
    (*tile)[(y % n) * n + x % n] = value;
}
void mask_from_selection(const RegionSelection& selection, Layer& l) {
    auto& a = l.appearance;
    auto& c = l.common;
    auto raster = std::make_shared<Raster>(c.width, c.height, 8, c.resolution);
    a.mask_source.reset();
    a.mask_enabled = true;
    a.mask_inverted = !selection.active();
    if (!a.mask_inverted) {
        auto local = project_selection(selection, {c.x, c.y}, c.width, c.height);
        if (local) {
            auto bounds = local->extent({0, 0, c.width, c.height});
            for (int y = bounds.y; y < bounds.y + bounds.height; ++y)
                for (int x = bounds.x; x < bounds.x + bounds.width; ++x)
                    if (const auto coverage = local->coverage(x, y))
                        set_mask(*raster, x, y, coverage);
        }
    }
    a.mask = std::move(raster);
}
void drop_mask(LayerAppearance& a) {
    a.mask_source.reset();
    a.mask.reset();
    a.mask_enabled = true;
    a.mask_inverted = false;
}
void ungroup(LayerAppearance& a) {
    a.group = 0;
    a.group_visible = true;
    a.group_opacity = 100;
    a.group_blend = LayerAppearance::pass_through;
}
Layer flatten(const DocumentData& d, std::size_t first, std::size_t last) {
    DocumentData part;
    part.base = d.base;
    part.dga = d.dga;
    part.current_layer = 0;
    for (auto i = first; i <= last; ++i) {
        auto& item = part.layers.emplace_back(d.layers.at(i));
        ungroup(item.appearance);
        if (first == last) {
            item.common.opacity = 100;
            item.appearance.blend = 0;
            item.appearance.monochrome = false;
        }
    }
    auto& prior = d.layers[first];
    LayerCreateOptions defaults;
    defaults.name = prior.common.name;
    auto result = make_layer(d.base, defaults);
    result.common.flags[2] = 1;
    result.appearance = prior.appearance;
    result.common.runtime_identity = prior.common.runtime_identity;
    drop_mask(result.appearance);
    // These effects are already present in the rendered pixels.
    result.appearance.material.reset();
    result.appearance.effects = {};
    result.appearance.tone = {};
    result.appearance.purpose = LayerAppearance::Purpose::Artwork;
    if (first == last)
        result.common.opacity = prior.common.opacity;
    else {
        result.appearance.blend = 0;
        result.appearance.monochrome = false;
    }
    PreviewOptions preview;
    preview.drawing_vector_antialias = true;
    preview.drawing_plane_inks = true;
    auto picture = PreviewScene(part, nullptr, {}, preview);
    auto& plane = result.planes.front();
    auto& image = *plane.raster;
    for (int y = 0; y < image.height; y += 256) {
        auto cache = picture.render_layers({0, y, image.width, std::min(256, image.height - y)});
        for (int j = y; j < y + cache.bounds().height; ++j)
            for (int x = 0; x < image.width; ++x) {
                auto sample = cache.pixel(x, j);
                if (sample.a)
                    image.set_pixel(x, j, canvas::straight_color(sample));
            }
    }
    plane.pixels_changed = plane.raster_modified = true;
    return result;
}
void apply_mask(DocumentData& d, std::size_t i) {
    auto& owner = d.layers[i];
    if (!raster_only(owner)) {
        owner = flatten(d, i, i);
        return;
    }
    auto& plane = owner.planes.front();
    auto& r = *plane.raster;
    auto& a = owner.appearance;
    for (auto& [key, tile] : r.tiles) {
        const auto tx = key.x * Raster::tile_side, ty = key.y * Raster::tile_side;
        for (int y = ty; y < std::min(ty + Raster::tile_side, r.height); ++y)
            for (int x = tx; x < std::min(tx + Raster::tile_side, r.width); ++x) {
                auto p = r.pixel(x, y);
                if (!p.a)
                    continue;
                const auto coverage = a.coverage(x, y);
                if (coverage == 255)
                    continue;
                p.a = std::uint16_t((unsigned(p.a) * coverage + 127) / 255);
                if (r.depth == 32)
                    p.a = std::uint16_t(((unsigned(p.a) + 128) / 257) * 257);
                r.set_pixel(x, y, p);
            }
    }
    plane.ink.reset();
    plane.pixels_changed = plane.raster_modified = true;
    drop_mask(a);
}
}  // namespace
std::optional<unsigned> plane_label(const Plane& p) {
    if (p.label)
        return p.label;
    if (p.common.flags[4] && (p.family == 0x21220001 || p.family == 0x11220001 || p.family == 0x21120001))
        return unsigned(((p.common.color >> 8) & 255) << 16 | ((p.common.color >> 24) & 255) << 8 |
                        ((p.common.color >> 40) & 255));
    return {};
}
const char* merge_down_label(const DocumentData& d) {
    if (d.current_layer > 0 && std::size_t(d.current_layer) < d.layers.size()) {
        const auto& lower = d.layers[d.current_layer - 1];
        const auto& upper = d.layers[d.current_layer];
        if ((upper.family == 0x22100000 || upper.family == 0x24400000) && (lower.family & 0x10000000))
            return "layers.rasterizeDown";
    }
    return "layers.merge";
}
bool can_edit_layer(const Document& doc, LayerAction action) {
    const auto& d = doc.data;
    if (doc.has_floating_selection() || doc.has_floating_transform() || doc.has_text_preview() ||
        doc.has_frame_move() || doc.has_vanishing_point_move() || !d.active_plane())
        return false;
    auto i = std::size_t(d.current_layer);
    const auto& l = d.layers.at(i);
    auto& a = l.appearance;
    if (l.opaque)
        return false;
    if (action == Lock || action == Label || action == PlaneLabel || action == LayerAction::Reference)
        return true;
    if (l.common.flags[0])
        return false;
    switch (action) {
    case LockAlpha:
        return d.active_plane()->raster && d.active_plane()->raster->can_edit();
    case AddMask:
        return !a.mask && l.common.resolution == d.base.dpi && l.common.width > 0 && l.common.height > 0;
    case EnableMask:
    case InvertMask:
    case DropMask:
        return bool(a.mask);
    case UpdateMask:
        return a.mask && !a.mask_source && doc.region_selection.active();
    case ApplyMask:
        return a.mask && a.mask_enabled && !locked_child(l) && !a.lock_alpha && (raster_only(l) || can_collapse(d, l));
    case MergePlaneDown:
        return !d.unrestored_external_content && layer_merge::can_merge_plane(l);
    case MergeDown:
        return layer_merge::mode(d) != layer_merge::Mode::Unsupported;
    case TransferDown:
        return raster_only(l) && layer_merge::mode(d) == layer_merge::Mode::Raster &&
               d.layers[i - 1].family == 0x10000100;
    case GroupBlend:
    case GroupVisible:
    case GroupOpacity:
        return a.group != 0;
    default:
        return true;
    }
}
bool set_layer_tone(Document& doc, ScreenTone tone) {
    if (!tone.valid())
        throw std::invalid_argument("layers.invalid_appearance");
    if (!can_edit_layer(doc, Monochrome))
        return false;
    auto& l = doc.data.layers.at(doc.data.current_layer);
    if (l.appearance.tone == tone)
        return false;
    doc.transact("@pattern.tone", [&](DocumentData& d) { d.layers.at(d.current_layer).appearance.tone = tone; });
    return true;
}
namespace {
void settled_folder_edit(const Document& doc) {
    if (doc.has_floating_selection() || doc.has_floating_transform() || doc.has_frame_move() ||
        doc.has_vanishing_point_move() || doc.has_text_preview() || doc.data.current_layer < 0)
        throw std::invalid_argument("layers.reorder_locked");
}
void require_movable(const Layer& layer) {
    if (layer.opaque || layer.common.flags[0])
        throw std::invalid_argument("layers.reorder_locked");
}
}  // namespace
std::uint64_t create_folder(Document& doc, std::string name, bool empty, std::uint64_t parent,
                            const ArtChecks* checked) {
    settled_folder_edit(doc);
    std::uint64_t made{};
    doc.transact("@layers.group", [&](DocumentData& d) {
        folders::Tree tree(d);
        auto current = std::size_t(d.current_layer);
        auto selected = [&](folders::Item item) {
            if (!checked)
                return !item.folder && (item.layer == current || d.layers[item.layer].common.flags[2]);
            return item.folder ? checked->groups.contains(item.folder)
                               : checked->layers.contains(d.layers[item.layer].common.runtime_identity);
        };
        if (!empty && checked) {
            // Checked subtrees stay intact. Never silently pull a neighbour
            // into the new group or turn an individual plane into a layer.
            if (!checked->planes.empty())
                throw std::invalid_argument("layers.groupWhole");
            std::optional<std::uint64_t> common;
            auto find_parent = [&](auto&& self, std::uint64_t id) -> void {
                for (auto item : tree.at(id).children) {
                    if (selected(item)) {
                        if (common && *common != id)
                            throw std::invalid_argument("layers.groupLevel");
                        common = id;
                    } else if (item.folder)
                        self(self, item.folder);
                }
            };
            find_parent(find_parent, 0);
            if (!common)
                throw std::invalid_argument("layers.groupWhole");
            parent = *common;
        } else if (!empty)
            parent = d.layers.at(current).appearance.group;
        auto& siblings = tree.at(parent).children;
        made = tree.add(parent, std::move(name));
        auto& children = tree.at(made).children;
        auto gap = siblings.size();
        if (!empty) {
            std::vector<folders::Item> keep;
            for (auto item : siblings) {
                if (selected(item)) {
                    if (!item.folder)
                        require_movable(d.layers[item.layer]);
                    children.push_back(item);
                    gap = keep.size();
                } else
                    keep.push_back(item);
            }
            siblings = std::move(keep);
        } else {
            auto where = std::ranges::find(siblings, folders::Item{0, current});
            if (where != siblings.end())
                gap = std::size_t(where - siblings.begin()) + 1;
        }
        siblings.insert(siblings.begin() + gap, {made, 0});
        tree.publish(d);
    });
    return made;
}
void edit_folder(Document& doc, std::uint64_t id, FolderAction action, unsigned value, std::string name) {
    settled_folder_edit(doc);
    if (!id || (action == FolderAction::Opacity && value > 100) ||
        (action == FolderAction::Blend && value > 26 && value != 36 && value != LayerAppearance::pass_through) ||
        (action == FolderAction::Rename && (name.empty() || !folders::valid_name(name))))
        throw std::invalid_argument("layers.invalid_appearance");
    doc.transact(action == FolderAction::Ungroup ? "@layers.ungroup" : "@layers.change", [&](DocumentData& d) {
        folders::Tree tree(d);
        auto& folder = tree.at(id).value;
        switch (action) {
        case FolderAction::Rename:
            folder.name = std::move(name);
            break;
        case FolderAction::Visible:
            folder.visible = !folder.visible;
            break;
        case FolderAction::Opacity:
            folder.opacity = std::uint8_t(value);
            break;
        case FolderAction::Blend:
            folder.blend = std::uint8_t(value);
            break;
        case FolderAction::Label:
            if (value > 0xffffff)
                folder.label.reset();
            else
                folder.label = value;
            break;
        case FolderAction::Lock:
            folder.locked = !folder.locked;
            break;
        case FolderAction::MaskEnabled:
            if (folder.mask)
                folder.mask_enabled = !folder.mask_enabled;
            break;
        case FolderAction::InvertMask:
            if (folder.mask)
                folder.mask_inverted = !folder.mask_inverted;
            break;
        case FolderAction::Ungroup:
            tree.ungroup(id);
            break;
        }
        tree.publish(d);
    });
}
void duplicate_plane_entry(Document& doc, std::size_t layer, std::size_t index, std::size_t gap) {
    settled_folder_edit(doc);
    auto& owner = doc.data.layers.at(layer);
    const auto& selected = owner.planes.at(index);
    if (gap > owner.planes.size() || owner.opaque || selected.opaque || selected.common.flags[0] ||
        owner.common.flags[0])
        throw std::invalid_argument("layers.reorder_locked");
    if (selected.raster && selected.family != 0x11210001 && selected.family != 0x11220001 &&
        selected.family != 0x11240001)
        throw std::invalid_argument("layers.copy_restricted");
    doc.transact("@layers.copy_plane", [&](DocumentData& d) {
        auto& l = d.layers.at(layer);
        auto clone = l.planes.at(index);
        clone.common.runtime_identity = next_element_identity();
        std::map<int, int> remap;
        if (!clone.raster)
            remap = stack_detail::duplicate_drawing_graph(l, clone);
        for (auto& p : l.planes)
            p.common.flags[2] = 0;
        clone.common.flags[2] = 1;
        l.planes.insert(l.planes.begin() + gap, std::move(clone));
        auto& copy = l.planes[gap];
        if (copy.ink) {
            auto binding = std::make_shared<brush::InkLayer>(*copy.ink);
            binding->plane = copy.common.runtime_identity;
            binding->owner = l.common.runtime_identity;
            if (binding->vector) {
                std::map<int, brush::NativeStroke> actual;
                for (auto& stroke : brush::drawing_strokes(l, gap))
                    actual.emplace(stroke.line, std::move(stroke));
                for (auto& line : binding->textured_lines)
                    line = remap.at(line);
                for (auto& stroke : binding->strokes)
                    if (stroke->path) {
                        auto path = std::make_shared<brush::VectorStroke>(*stroke->path);
                        path->geometry = actual.at(remap.at(path->geometry.line));
                        auto updated = std::make_shared<brush::Stroke>(*stroke);
                        updated->path = std::move(path);
                        stroke = std::move(updated);
                    }
            }
            copy.ink = std::move(binding);
        }
        l.current_plane = int(gap);
        for (auto& layer : d.layers)
            layer.common.flags[2] = 0;
        d.current_layer = int(layer);
        l.common.flags[2] = 1;
    });
}
void transfer_plane_entry(Document& doc, std::size_t layer, std::size_t index, std::size_t destination, std::size_t gap,
                          bool copy) {
    settled_folder_edit(doc);
    if (doc.data.unrestored_external_content || !doc.data.dga)
        throw std::invalid_argument("layers.reorder_locked");
    doc.transact(copy ? "@layers.copy_plane" : "@layers.transfer_plane", [&](DocumentData& d) {
        layer_merge::transfer_plane(d.layers.at(layer), index, d.layers.at(destination), gap, copy);
        for (std::size_t i = 0; i < d.layers.size(); ++i)
            d.layers[i].common.flags[2] = i == destination;
        d.current_layer = int(destination);
    });
}
void move_layer_entry(Document& doc, std::uint64_t folder, std::size_t layer, std::uint64_t destination,
                      std::size_t gap, bool copy) {
    settled_folder_edit(doc);
    folders::Tree tree(doc.data);
    const folders::Item source{folder, folder ? 0 : layer};
    auto from = tree.parent(source, doc.data);
    if (folder && tree.contains(folder, destination))
        throw std::invalid_argument("layers.folder_cycle");
    auto& previous = tree.at(from).children;
    auto& next = tree.at(destination).children;
    auto item = std::ranges::find(previous, source);
    if (item == previous.end() || gap > next.size())
        throw std::invalid_argument("layers.invalid_appearance");
    auto index = std::size_t(item - previous.begin());
    if (!copy && from == destination && (index == gap || index + 1 == gap))
        return;
    doc.transact(copy ? "@layers.copy_entry" : "@layers.order", [&](DocumentData& d) {
        // Directory membership and the underlying native stack must change
        // in the same history transaction, including independent selections.
        auto prepare = [&](auto&& self, folders::Item entry, std::uint64_t parent) -> folders::Item {
            if (entry.folder) {
                const auto& node = tree.at(entry.folder);
                if (!copy) {
                    for (auto child : node.children)
                        self(self, child, entry.folder);
                    return entry;
                }
                auto made = tree.add(parent, node.value.name);
                auto& clone = tree.at(made);
                clone.value.blend = node.value.blend;
                clone.value.visible = node.value.visible;
                clone.value.opacity = node.value.opacity;
                for (auto child : node.children)
                    clone.children.push_back(self(self, child, made));
                return {made, 0};
            }
            const auto& l = d.layers.at(entry.layer);
            require_movable(l);
            if (!copy)
                return entry;
            // Only duplicate independent artwork. A native singleton such as
            // the camera frame cannot be represented twice in a DGA.
            if (l.family != 0x22100000 && l.family != 0x24400000 && l.family != 0x10000100 && l.family != 0x12000200 &&
                l.family != 0x14002000 && l.family != 0x21200000)
                throw std::invalid_argument("layers.copy_restricted");
            auto clone = l;
            clone.appearance.source_id = 0;
            clone.provider_object.reset();
            clone.common.runtime_identity = next_element_identity();
            for (auto& plane : clone.planes) {
                plane.common.runtime_identity = next_element_identity();
                if (plane.ink) {
                    auto ink = std::make_shared<brush::InkLayer>(*plane.ink);
                    ink->owner = clone.common.runtime_identity;
                    ink->plane = plane.common.runtime_identity;
                    plane.ink = std::move(ink);
                }
            }
            if (d.layers.size() >= std::size_t(INT_MAX))
                throw std::length_error("layers.invalid_appearance");
            d.current_layer = int(d.layers.size());
            clone.common.flags[2] = 1;
            d.layers.push_back(std::move(clone));
            return {0, d.layers.size() - 1};
        };
        if (copy)
            for (auto& l : d.layers)
                l.common.flags[2] = 0;
        auto pushed = prepare(prepare, source, destination);
        if (!copy) {
            previous.erase(previous.begin() + index);
            if (from == destination && gap > index)
                --gap;
        }
        next.insert(next.begin() + gap, pushed);
        tree.publish(d);
    });
}
bool edit_layer(Document& doc, LayerAction action, std::uint32_t value) {
    if (!can_edit_layer(doc, action))
        return false;
    if (((action == Opacity || action == GroupOpacity) && value > 100) ||
        (action == Blend && value > 26 && value != 36) ||
        (action == GroupBlend && value > 26 && value != 36 && value != LayerAppearance::pass_through) ||
        (action == Tint && value > 0xffffff) || ((action == Label || action == PlaneLabel) && value > 0x1000000))
        throw std::invalid_argument("layers.invalid_appearance");
    const auto i = std::size_t(doc.data.current_layer);
    const auto& current = doc.data.layers.at(i);
    auto color = value > 0xffffff ? std::optional<unsigned>{} : std::optional<unsigned>{value};
    if ((action == Blend && current.appearance.blend == value) ||
        (action == Opacity && current.common.opacity == int(value)) ||
        (action == Label && current.appearance.label == color) ||
        (action == PlaneLabel && doc.data.active_plane()->label == color))
        return false;
    if (action == Opacity) {
        // Ordinary snapshot replay deliberately retains live layer fields.
        // Use the dedicated property record so undo can restore this field.
        auto fields = doc.layer_properties(i);
        fields.opacity = int(value);
        return doc.set_layer_properties(i, std::move(fields), "@layers.opacity");
    }
    const auto group = current.appearance.group;
    if (action == Group) {
        if (group)
            edit_folder(doc, group, FolderAction::Ungroup);
        else
            create_folder(doc, {});
        return true;
    }
    if (action == GroupBlend || action == GroupOpacity || action == GroupVisible) {
        edit_folder(doc, group,
                    action == GroupBlend     ? FolderAction::Blend
                    : action == GroupOpacity ? FolderAction::Opacity
                                             : FolderAction::Visible,
                    value);
        return true;
    }
    const bool reorder = action == MergeDown || action == MergePlaneDown || action == TransferDown || action == ApplyMask;
    doc.transact(
        action == MergePlaneDown ? "@layers.mergePlane" : action == MergeDown ? "@layers.merge" : "@layers.change",
        [&](DocumentData& d) {
            auto& l = d.layers[i];
            auto& a = l.appearance;
            switch (action) {
            case Lock:
                l.common.flags[0] = !l.common.flags[0];
                break;
            case LayerAction::Reference:
                a.reference = !a.reference;
                break;
            case Draft:
                a.draft = !a.draft;
                break;
            case LockAlpha:
                a.lock_alpha = !a.lock_alpha;
                break;
            case Monochrome:
                a.monochrome = !a.monochrome;
                break;
            case Tint:
                a.tint = value;
                a.monochrome = true;
                break;
            case Label:
                a.label = color;
                break;
            case PlaneLabel:
                d.active_plane()->label = color;
                break;
            case Blend:
                a.blend = std::uint8_t(value);
                break;
            case Opacity:
                throw std::logic_error("layers.invalid_appearance");
            case AddMask:
            case UpdateMask:
                mask_from_selection(doc.region_selection, l);
                break;
            case EnableMask:
                a.mask_enabled = !a.mask_enabled;
                break;
            case InvertMask:
                a.mask_inverted = !a.mask_inverted;
                break;
            case DropMask:
                drop_mask(a);
                break;
            case ApplyMask:
                apply_mask(d, i);
                break;
            case Group:
            case GroupBlend:
            case GroupOpacity:
            case GroupVisible:
                throw std::logic_error("layers.invalid_appearance");
            case MergePlaneDown:
                layer_merge::plane_down(l);
                break;
            case TransferDown:
            case MergeDown: {
                auto& lower = d.layers.at(i - 1);
                const auto mode = layer_merge::mode(d);
                if (mode == layer_merge::Mode::Raster)
                    lower = flatten(d, i - 1, i);
                else
                    layer_merge::layers_down(lower, l, mode);
                if (action == TransferDown) {
                    lower.common.flags[2] = 0;
                    auto& p = l.planes.front();
                    p.raster->tiles.clear();
                    p.ink.reset();
                    p.raster_modified = p.pixels_changed = true;
                } else {
                    d.layers.erase(d.layers.begin() + i);
                    d.current_layer = int(i - 1);
                    for (std::size_t j = 0; j < d.layers.size(); ++j)
                        d.layers[j].common.flags[2] = int(j) == d.current_layer;
                    for (auto& folder : d.groups)
                        if (folder.gap > i)
                            --folder.gap;
                    folders::rebuild_effects(d);
                }
                break;
            }
            }
        },
        reorder ? HistorySelection::RestoreSnapshot : HistorySelection::PreserveCurrent);
    return true;
}
void create_filter_mask(fx::Node& node, const Document& doc) {
    Layer destination;
    destination.common.width = doc.data.base.width();
    destination.common.height = doc.data.base.height();
    destination.common.resolution = doc.data.base.dpi;
    mask_from_selection(doc.region_selection, destination);
    node.mask = std::move(destination.appearance.mask);
    node.mask_enabled = true;
    node.mask_source.reset();
    node.mask_inverted = destination.appearance.mask_inverted;
}
struct MaskContact::State {
    const Document& owner;
    DocumentData display;
    Layer layer;
    fx::Target effect;
    std::unique_ptr<brush::Engine> engine;
    std::unique_ptr<StrokeOptions> region;
    bool conceal;
    State(const Document& doc, const StrokeOptions& o)
        : owner(doc), display(doc.data), layer(doc.data.layers.at(doc.data.current_layer)),
          conceal(o.tool == Tool::Eraser || !(o.color >> 48)) {
        effect = o.mask_effect;
        if (effect || effect.group) {
            auto bind = [&](const auto& subject) {
                if (!subject.mask || subject.mask->depth != 8 || subject.mask->width != display.base.width() ||
                    subject.mask->height != display.base.height())
                    throw std::invalid_argument("layers.invalid_mask");
                layer.appearance.mask = subject.mask;
                layer.appearance.mask_enabled = subject.mask_enabled;
                layer.appearance.mask_inverted = subject.mask_inverted;
                layer.appearance.mask_source.reset();
            };
            if (effect) {
                auto* node = effect_at(display, display.current_layer, effect);
                if (!node || node->mask_source)
                    throw std::invalid_argument("layers.invalid_mask");
                bind(*node);
            } else {
                const folders::Tree tree(display);
                for (auto id : tree.ancestors(effect.group)) {
                    const auto& f = tree.at(id).value;
                    if (!f.visible || !f.opacity || f.locked)
                        throw std::invalid_argument("layers.invalid_mask");
                }
                bind(tree.at(effect.group).value);
            }
            layer.common.x = layer.common.y = 0;
            layer.common.width = display.base.width();
            layer.common.height = display.base.height();
            layer.common.resolution = display.base.dpi;
        }
        if (!layer.appearance.mask || !layer.appearance.mask_enabled || layer.appearance.mask_source ||
            layer.common.flags[0] || layer.common.resolution != doc.data.base.dpi)
            throw std::invalid_argument("layers.invalid_mask");
        if (o.tool == Tool::FillRegion && o.input_path) {
            conceal |= o.process.erase || o.process.output == Output::EraseClosed;
            region = std::make_unique<StrokeOptions>(o);
            return;
        }
        auto style = std::make_shared<brush::Style>();
        if (o.tool == Tool::Ink && o.ink_style) {
            *style = *o.ink_style;
            conceal |= style->blend == brush::Composite::Erase || style->blend == brush::Composite::CompareErase;
        } else {
            auto width = [&](auto& settings) {
                return o.physical_width ? settings.width_mm * layer.common.resolution / 25.4
                                        : double(settings.width_px);
            };
            style->size = o.tool == Tool::Eraser ? width(o.eraser)
                          : o.tool == Tool::Pen  ? width(o.pen)
                                                 : width(o.brush);
            style->hardness = o.process.output == Output::SoftErase ? 0. : 1.;
            if ((o.tool == Tool::Eraser && o.eraser.pressure_on) || (o.tool == Tool::Pen && o.pen.pressure) ||
                (o.tool == Tool::Brush && o.brush.pressure_on)) {
                auto& pressure = style->control(brush::Channel::Size);
                pressure.flags = 16;
                pressure.pressure.points = {{0, 0}, {1, 1}};
            }
        }
        style->blend = brush::Composite::Normal;
        style->mix = false;
        brush::Stroke s;
        s.style = style;
        s.fixed_ink = true;
        s.input_zoom = o.view_scale;
        s.diameter = style->pixels(layer.common.resolution, o.view_scale);
        s.color = Pixel::rgba8(0, 0, 0);
        if (!conceal)
            s.color.a = std::uint16_t(o.color >> 48);
        engine = std::make_unique<brush::Engine>(
            Raster(layer.common.width, layer.common.height, 32, layer.common.resolution), s);
    }
    std::shared_ptr<const Raster>& destination(DocumentData& data) const {
        const auto i = data.current_layer;
        if (effect) {
            if (auto* node = effect_at(data, i, effect); node && node->mask_enabled && !node->mask_source)
                return node->mask;
        } else if (effect.group) {
            auto g = std::ranges::find(data.groups, effect.group, &LayerGroup::id);
            if (g != data.groups.end() && g->mask_enabled && !g->locked)
                return g->mask;
        } else {
            auto& owner = data.layers.at(i);
            if (owner.common.runtime_identity == layer.common.runtime_identity && owner.appearance.mask_enabled &&
                !owner.appearance.mask_source)
                return owner.appearance.mask;
        }
        throw std::invalid_argument("matte.stale");
    }
    void append(brush::Sample point) {
        if (region)
            return;
        point.x -= layer.common.x;
        point.y -= layer.common.y;
        engine->append(point);
    }
    void put(Raster& mask, int x, int y, unsigned alpha) const {
        const auto& prior = layer.appearance;
        const auto v = prior.coverage(x, y);
        const auto next = (v * (255 - alpha) + (conceal ? 0u : 255u) * alpha + 127) / 255;
        if (v != next)
            set_mask(mask, x, y, std::uint8_t(prior.mask_inverted ? 255 - next : next));
    }
    Rect flush(bool release) {
        if (region) {
            if (!release)
                return {};
            auto& target = destination(display);
            auto mask = std::make_shared<Raster>(*target);
            auto area =
                fill_mask_area(owner, *region, layer, [&](int x, int y, unsigned alpha) { put(*mask, x, y, alpha); });
            target = std::move(mask);
            return area;
        }
        if (release)
            engine->finish();
        const auto& ink = engine->result();
        auto b = engine->take_damage();
        if (!b.width || !b.height)
            return {};
        auto& target = destination(display);
        auto mask = std::make_shared<Raster>(*target);
        const int right = std::min(mask->width, b.x + b.width), bottom = std::min(mask->height, b.y + b.height);
        for (int y = std::max(b.y, 0); y < bottom; ++y)
            for (int x = std::max(b.x, 0); x < right; ++x) {
                const unsigned weight =
                    owner.region_selection.active()
                        ? owner.region_selection.coverage_document(x + layer.common.x, y + layer.common.y)
                        : 255;
                if (!weight)
                    continue;
                put(*mask, x, y, (unsigned(ink.pixel(x, y).a) * weight + 32767) / 65535);
            }
        target = std::move(mask);
        return b;
    }
};
MaskContact::MaskContact(const Document& d, const StrokeOptions& o) : s_(std::make_unique<State>(d, o)) {
}
MaskContact::~MaskContact() = default;
void MaskContact::append(brush::Sample p) {
    s_->append(p);
}
Rect MaskContact::flush(bool release) {
    return s_->flush(release);
}
const DocumentData& MaskContact::data() const {
    return s_->display;
}
bool MaskContact::commit(Document& doc) {
    auto mask = s_->destination(s_->display);
    if (mask->same_pixels(*s_->layer.appearance.mask))
        return false;
    doc.transact(
        "@layers.paint_mask",
        [&](auto& d) {
            auto& target = s_->destination(d);
            if (target != s_->layer.appearance.mask)
                throw std::invalid_argument("matte.stale");
            target = mask;
        },
        HistorySelection::PreserveCurrent);
    return true;
}
}  // namespace retas::studio
