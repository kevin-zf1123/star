#include "bake.hpp"
#include "../../document/layer_groups.hpp"
#include "../../io/cel/attached_effects.hpp"
#include "../../canvas/layer_composite.hpp"
#include "../../canvas/parallel.hpp"
#include "../drawing_planes.hpp"
#include "retas/native_preference_host.hpp"
#include "retas/layer_plane.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>
namespace retas::studio::media {
namespace {
using Group = std::uint64_t;
bool plain(const Layer& layer) {
    return layer.family == 0x10000100 && !layer.opaque && layer.planes.size() == 1 && layer.planes[0].raster &&
           !layer.planes[0].opaque && layer.planes[0].raster->can_edit() && !layer.planes[0].ink &&
           !layer.appearance.material && !layer.appearance.monochrome && !layer.appearance.tone.enabled;
}
Raster rendered(const DocumentData& page, std::stop_token stop) {
    const auto& b = page.base;
    PreviewOptions options;
    options.edit_stop = options.reference_stop = stop;
    options.drawing_plane_inks = true;
    options.drawing_vector_antialias = true;
    auto image = PreviewScene(page, nullptr, {}, options).render_layers({0, 0, b.width(), b.height()});
    Raster out(b.width(), b.height(), 32, b.dpi);
    constexpr auto side = Raster::tile_side;
    const auto nx = (out.width + side - 1) / side, ny = (out.height + side - 1) / side;
    std::vector<RasterTile> tiles(std::size_t(nx) * ny);
    canvas::parallel_tiles(tiles.size(), true, stop, [&](auto i) {
        const int x = int(i % nx) * side, y = int(i / nx) * side;
        std::shared_ptr<Bytes> rgba;
        for (int r = 0; r < std::min(side, out.height - y); ++r) {
            auto* src = image.pixels().data() + std::size_t(y + r) * out.width + x;
            for (int c = 0; c < std::min(side, out.width - x); ++c) {
                auto q = src[c];
                if (!q.a)
                    continue;
                if (!rgba)
                    rgba = std::make_shared<Bytes>(out.tile_bytes(), 0);
                if (q.a < 255) {
                    auto color = canvas::straight_color(q);
                    q = {std::uint8_t(color.r >> 8), std::uint8_t(color.g >> 8), std::uint8_t(color.b >> 8), q.a};
                }
                auto* dst = rgba->data() + 4 * (r * side + c);
                dst[0] = q.b;
                dst[1] = q.g;
                dst[2] = q.r;
                dst[3] = q.a;
            }
        }
        tiles[i] = std::move(rgba);
    });
    for (std::size_t i = 0; i < tiles.size(); ++i)
        if (tiles[i])
            out.tiles[{int(i % nx), int(i / nx)}] = std::move(tiles[i]);
    return out;
}
struct Output {
    const DocumentData& input;
    const folders::Tree tree;
    DeliveryKind kind;
    NativePreferenceEncoding code;
    std::stop_token stop;
    DocumentData result;
    Layer layer(DocumentData& subset, Bytes name, Group parent, bool visible, int opacity, unsigned blend, bool clipped,
                std::optional<unsigned> tag) {
        LayerCreateOptions opts;
        opts.name = std::move(name);
        auto target = make_layer(input.base, opts);
        auto& pixels = target.planes.front();
        pixels.raster = rendered(subset, stop);
        pixels.pixels_changed = true;
        target.appearance.group = parent;
        target.appearance.clipped = clipped;
        target.appearance.blend = blend == LayerAppearance::pass_through ? 0 : std::uint8_t(blend);
        target.appearance.label = tag;
        target.common.flags[1] = visible;
        target.common.opacity = opacity;
        return target;
    }
    DocumentData page() const {
        DocumentData copy;
        copy.base = input.base;
        copy.dga = input.dga;
        return copy;
    }
    Bytes name(const LayerGroup& folder) const {
        try {
            return encode_native_preference_text(folder.name, code);
        } catch (const std::exception&) {
            return ascii("Group");
        }
    }
    void visit(Group id, Group parent) {
        auto& children = tree.at(id).children;
        // A correction consumes the composite immediately underneath it.
        // Treat that dependent prefix as one output. Later siblings and
        // all independent folders keep their native layer boundaries.
        std::size_t first = 0;
        for (std::size_t j = 0; j < children.size(); ++j)
            if (!children[j].folder) {
                auto& l = input.layers.at(children[j].layer);
                if (l.appearance.effects.adjustment && l.common.flags[1] && l.appearance.effects.active())
                    first = j + 1;
            }
        if (first) {
            auto copy = page();
            copy.groups = input.groups;
            if (id) {
                auto& folder = *std::ranges::find(copy.groups, id, &LayerGroup::id);
                folder.visible = true;
                folder.parent = 0;
                folder.opacity = 100;
                folder.blend = 0;
                folder.mask.reset();
                folder.clipped = false;
                folder.effects = {};
            }
            for (std::size_t i = 0; i < first; ++i) {
                auto item = children[i];
                if (!item.folder)
                    copy.layers.push_back(input.layers.at(item.layer));
                else
                    for (auto& l : input.layers)
                        if (tree.contains(item.folder, l.appearance.group))
                            copy.layers.push_back(l);
            }
            folders::rebuild_effects(copy);
            auto& item = input.layers[children[first - 1].layer];
            result.layers.push_back(layer(copy, item.common.name, parent, true, 100, 0, false, item.appearance.label));
        }
        for (std::size_t k = first; k < children.size(); ++k) {
            if (stop.stop_requested())
                throw std::runtime_error("finish.cancelled");
            auto item = children[k];
            if (item.folder) {
                const auto& folder = tree.at(item.folder).value;
                if (folder.effects.active() || (kind == DeliveryKind::Photoshop && folder.mask) ||
                    (kind == DeliveryKind::Drawing &&
                     (folder.mask || folder.opacity != 100 || folder.blend != LayerAppearance::pass_through ||
                      !folder.visible))) {
                    auto copy = page();
                    copy.groups = input.groups;
                    for (auto& l : input.layers)
                        if (tree.contains(folder.id, l.appearance.group))
                            copy.layers.push_back(l);
                    auto& root = *std::ranges::find(copy.groups, folder.id, &LayerGroup::id);
                    root.visible = true;
                    root.parent = 0;
                    root.blend = 0;
                    root.clipped = false;
                    root.opacity = 100;
                    folders::rebuild_effects(copy);
                    result.layers.push_back(layer(copy, name(folder), parent, folder.visible, folder.opacity,
                                                  folder.effects.texture() ? 14 : folder.blend, folder.clipped,
                                                  folder.label));
                } else if (kind == DeliveryKind::Drawing)
                    visit(item.folder, parent);
                else {
                    auto& g = result.groups.emplace_back(folder);
                    g.parent = parent;
                    g.gap = result.layers.size();
                    g.effects = {};
                    visit(item.folder, folder.id);
                }
                continue;
            }
            const auto& l = input.layers.at(item.layer);
            const auto& style = l.appearance;
            if (!style.effects.nodes.empty() || style.effects.adjustment ||
                (kind == DeliveryKind::Photoshop && !plain(l)) ||
                (kind == DeliveryKind::Drawing && (style.mask || style.monochrome || style.tone.enabled))) {
                auto copy = page();
                auto& source = copy.layers.emplace_back(l);
                source.common.flags[1] = 1;
                source.appearance.blend = 0;
                source.appearance.clipped = false;
                source.appearance.group = 0;
                source.appearance.group_visible = true;
                source.appearance.group_opacity = 100;
                source.appearance.group_blend = LayerAppearance::pass_through;
                source.appearance.group_locked = false;
                result.layers.push_back(layer(copy, l.common.name, parent, l.common.flags[1], 100,
                                              style.effects.texture() ? 14 : style.blend, style.clipped, style.label));
            } else {
                auto& entry = result.layers.emplace_back(l);
                entry.appearance.group = parent;
                entry.appearance.effects = {};
            }
        }
    }
};
}  // namespace
DocumentData bake_export(DocumentData d, DeliveryKind kind, NativePreferenceEncoding code, std::stop_token stop) {
    if (d.encoded_reference)
        d = d.materialize_reference(stop);
    if (d.unrestored_external_content)
        throw std::invalid_argument("clip.invalidDocument");
    if (kind == DeliveryKind::Clip && !fx::attached(d))
        return d;
    Output out{d, folders::Tree(d), kind, code, stop, {}};
    out.result = out.page();
    out.visit(0, 0);
    auto& result = out.result;
    if (result.layers.empty())
        result.layers.push_back(make_layer(result.base, {}));
    result.current_layer = std::clamp(d.current_layer, 0, int(result.layers.size()) - 1);
    result.dga = kind == DeliveryKind::Drawing || (kind == DeliveryKind::Clip && d.dga);
    folders::rebuild_effects(result);
    return std::move(result);
}
void bake_clip(ImportedAnimation& book, NativePreferenceEncoding code) {
    auto apply = [&](DocumentData& data) {
        if (fx::attached(data))
            data = bake_export(std::move(data), DeliveryKind::Clip, code);
    };
    if (book.still)
        apply(*book.still);
    for (auto& track : book.tracks)
        for (auto& film : track.films)
            apply(film.drawing);
    for (auto& film : book.loose)
        apply(film.film.drawing);
}
}  // namespace retas::studio::media
