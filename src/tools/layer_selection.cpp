#include "layer_selection.hpp"
#include "../document/layer_groups.hpp"
#include "retas/fill.hpp"
#include "retas/preview.hpp"
#include <algorithm>
#include <stdexcept>

namespace retas::studio {
LayerSelection::LayerSelection(const DocumentData& data, std::size_t index, std::uint64_t folder, bool mask) {
    source_.base = data.base;
    source_.dga = data.dga;
    auto capture_mask = [&](const auto& style) {
        if (!style.mask || style.mask->depth != 8)
            throw std::invalid_argument("layers.invalid_mask");
        alpha_ = *style.mask;
        inverted_ = style.mask_inverted;
    };
    if (folder) {
        const folders::Tree tree(data);
        if (mask) {
            capture_mask(tree.at(folder).value);
            return;
        }
        for (const auto& g : data.groups)
            if (tree.contains(folder, g.id))
                source_.groups.push_back(g);
        auto root = std::ranges::find(source_.groups, folder, &LayerGroup::id);
        if (root == source_.groups.end())
            throw std::invalid_argument("layers.missing_group");
        root->parent = 0;
        root->mask.reset();
        root->opacity = 100;
        root->visible = true;
        root->clipped = false;
        root->effects = {};
        root->blend = 0;
        for (const auto& l : data.layers)
            if (tree.contains(folder, l.appearance.group))
                source_.layers.push_back(l);
        folders::rebuild_effects(source_);
        return;
    }
    const auto& layer = data.layers.at(index);
    left_ = layer.common.x;
    top_ = layer.common.y;
    if (mask) {
        capture_mask(layer.appearance);
        return;
    }
    if (layer.opaque)
        throw std::invalid_argument("layers.hiddenTarget");
    if (layer.family == 0x10000100 && layer.planes.size() == 1 && layer.planes[0].raster &&
        layer.planes[0].raster->can_edit() && !layer.appearance.material && layer.common.resolution == data.base.dpi) {
        alpha_ = *layer.planes[0].raster;
        return;
    }
    auto& isolated = source_.layers.emplace_back(layer);
    isolated.common.flags[1] = 1;
    isolated.common.opacity = 100;
    auto& style = isolated.appearance;
    style.group = 0;
    style.group_visible = true;
    style.group_opacity = 100;
    style.clipped = false;
    style.blend = 0;
    style.mask.reset();
    style.mask_source.reset();
    style.tone = {};
    style.effects = {};
}
bool LayerSelection::small() const {
    return std::int64_t(source_.base.width()) * source_.base.height() <= 256 * 256 && (alpha_ || !source_.dga);
}
RegionSelection LayerSelection::read(std::stop_token stop) const {
    const int w = source_.base.width(), h = source_.base.height();
    auto mask = std::make_shared<BinaryMask>(w, h);
    auto check = [&] {
        if (stop.stop_requested())
            throw std::runtime_error("fill.cancelled");
    };
    auto put = [&](int x, int y, unsigned level) {
        if (level)
            mask->set_coverage(x, y, std::uint8_t(level));
    };
    if (alpha_) {
        const auto& r = *alpha_;
        const auto clamp = [](std::int64_t n, int maximum) { return int(std::clamp<std::int64_t>(n, 0, maximum)); };
        const int l = clamp(-std::int64_t(left_), r.width), t = clamp(-std::int64_t(top_), r.height);
        const int right = clamp(std::int64_t(w) - left_, r.width), bottom = clamp(std::int64_t(h) - top_, r.height);
        constexpr int edge = Raster::tile_side;
        for (int y = t; y < bottom; ++y) {
            check();
            for (int x = l; x < right;) {
                const int count = std::min(edge - x % edge, right - x);
                if (r.depth == 8) {
                    const auto found = r.tiles.find({x / edge, y / edge});
                    if (found == r.tiles.end()) {
                        if (inverted_)
                            mask->set_span(y + top_, x + left_, x + left_ + count);
                    } else {
                        if (!found->second || found->second->size() != edge * edge)
                            throw std::invalid_argument("layers.invalid_mask");
                        auto row = found->second->data() + (y % edge) * edge + x % edge;
                        for (int i = 0; i < count; ++i)
                            put(left_ + x + i, top_ + y, inverted_ ? 255 - row[i] : row[i]);
                    }
                    x += count;
                } else if (r.depth == 32) {
                    const auto row = r.read_row8(x, y);
                    const int n = std::min(count, row.count);
                    if (row.a)
                        for (int i = 0; i < n; ++i)
                            put(left_ + x + i, top_ + y, row.a[i * row.stride]);
                    x += n;
                } else {
                    for (int i = 0; i < count; ++i)
                        put(left_ + x + i, top_ + y, (r.pixel(x + i, y).a + 128) / 257);
                    x += count;
                }
            }
        }
    } else if (!source_.layers.empty()) {
        PreviewOptions options;
        options.edit_stop = options.reference_stop = stop;
        options.reference_source = true;
        options.reference_direct_copy = false;
        options.drawing_vector_antialias = options.drawing_plane_inks = true;
        PreviewScene scene(source_, nullptr, {}, options);
        for (int top = 0; top < h;) {
            check();
            const int rows = std::min({128, h - top, std::max(1, 1048576 / w)});
            auto stripe = scene.render_layers({0, top, w, rows});
            auto& pixels = stripe.pixels();
            for (int y = 0; y < rows; ++y)
                for (int x = 0; x < w; ++x)
                    put(x, y + top, pixels[std::size_t(y) * w + x].a);
            top += rows;
        }
    }
    auto next = cleared_selection({}, {w, h});
    next.bounds = mask->extent({0, 0, w, h});
    if (next.bounds.width) {
        next.mask = std::move(mask);
        next.state = SelectionLayerState::Mask;
    }
    return next;
}
}  // namespace retas::studio
