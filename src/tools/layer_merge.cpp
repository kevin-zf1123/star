#include "layer_merge.hpp"
#include "brush/line_bitmap.hpp"
#include "../canvas/drawing_materials.hpp"
#include "brush/vector_ink.hpp"
#include "../document/layer_plane_internal.hpp"
#include "../document/selection/selection_vector_render.hpp"
#include "../studio/drawing_planes.hpp"
#include "retas/layer_plane.hpp"
#include "retas/vector_color_metadata.hpp"
#include <algorithm>
#include <climits>

namespace retas::studio::layer_merge {
namespace {
bool vector_owner(const Layer& l) {
    return l.family == 0x22100000 || l.family == 0x24400000;
}
bool line_bitmap(const Layer& l) {
    return l.family == 0x12000200 || l.family == 0x14002000;
}
bool editable(const Layer& l) {
    return !l.opaque && !l.common.flags[0] && l.common.flags[1] && l.common.opacity && l.appearance.visible() &&
           !l.appearance.group_locked && !l.appearance.lock_alpha && !l.appearance.effects.adjustment;
}
bool editable(const Plane& p) {
    return !p.opaque && !p.common.flags[0] && p.common.flags[1] && p.common.opacity;
}
bool complete(const Layer& l) {
    return editable(l) && !l.planes.empty() && std::ranges::all_of(l.planes, [&](const Plane& p) {
        if (!editable(p))
            return false;
        if (l.family == 0x10000100)
            return p.raster && p.raster->can_edit();
        return (vector_owner(l) && brush::vector_ink::supported(l, p) && !p.raster) || line_bitmap_scale(l, p);
    });
}
bool fits(const DocumentData& d, const Layer& l) {
    return l.common.x >= 0 && l.common.y >= 0 && std::int64_t(l.common.x) + l.common.width <= d.base.width() &&
           std::int64_t(l.common.y) + l.common.height <= d.base.height();
}
void select(Layer& layer, std::size_t slot) {
    layer.current_plane = int(slot);
    for (std::size_t i = 0; i < layer.planes.size(); ++i)
        layer.planes[i].common.flags[2] = i == slot;
}
int checked(std::int64_t n) {
    if (n < INT32_MIN || n > INT32_MAX)
        throw std::length_error("layers.invalid_appearance");
    return int(n);
}
// Reference samples were frozen at pen-down in owner coordinates. A moving
// origin affects the sampler, the clip and the recorded path in the same way.
void shift(brush::Stroke& stroke, brush::VectorStroke& path, int dx, int dy) {
    if (!dx && !dy)
        return;
    for (auto* samples : {&path.keys, &stroke.samples})
        for (auto& s : *samples) {
            s.x += dx;
            s.y += dy;
        }
    if (stroke.clip.width > 0) {
        stroke.clip.x = checked(std::int64_t(stroke.clip.x) + dx);
        stroke.clip.y = checked(std::int64_t(stroke.clip.y) + dy);
    }
    if (!stroke.references)
        return;
    auto result = std::make_shared<brush::ReferenceTiles>(*stroke.references);
    result->tiles.clear();
    result->load = {};
    constexpr auto side = brush::ReferenceTiles::side;
    std::map<TileCoord, std::shared_ptr<brush::Mask>> tiles;
    for (const auto& [key, tile] : stroke.references->tiles) {
        if (!tile)
            continue;
        for (int i = 0; i < side * side; ++i) {
            const int x = checked(std::int64_t(key.x) * side + i % side + dx);
            const int y = checked(std::int64_t(key.y) * side + i / side + dy);
            if (x < 0 || y < 0 || !tile->pixels.at(i))
                continue;
            auto& dst = tiles[{x / side, y / side}];
            if (!dst) {
                dst = std::make_shared<brush::Mask>();
                dst->width = dst->height = side;
                dst->pixels.resize(side * side);
                dst->tones.resize(side * side * 3);
            }
            const auto j = y % side * side + x % side;
            dst->pixels[j] = tile->pixels[i];
            for (int c = 0; c < 3; ++c)
                dst->tones[j * 3 + c] = tile->tones.at(i * 3 + c);
        }
    }
    result->tiles.insert(tiles.begin(), tiles.end());
    stroke.references = std::move(result);
}
struct Binding {
    std::shared_ptr<const brush::InkLayer> ink;
    int x{}, y{};
    const std::map<int, int>* remap{};
};
// Native curves and recorded material strokes share the same line IDs. Resolve
// the final geometry once per destination, in bottom-to-top paint order.
void publish_ink(Layer& l, std::size_t dest, std::span<const Binding> sources) {
    if (sources.empty())
        return;
    auto& p = l.planes.at(dest);
    auto ink = std::make_shared<brush::InkLayer>();
    ink->owner = l.common.runtime_identity;
    ink->plane = p.common.runtime_identity;
    ink->vector = true;
    ink->base = Raster(l.common.width, l.common.height, 32, l.common.resolution);
    std::map<int, brush::NativeStroke> actual;
    for (auto& line : brush::drawing_strokes(l, dest))
        actual.emplace(line.line, std::move(line));
    const auto color = p.common.color;
    for (auto& source : sources)
        for (auto& prior : source.ink->strokes) {
            if (!prior || !prior->path)
                throw std::invalid_argument("brush.stale");
            const auto id = prior->path->geometry.line;
            auto found = actual.find(source.remap ? source.remap->at(id) : id);
            if (found == actual.end())
                throw std::invalid_argument("brush.stale");
            auto next = std::make_shared<brush::Stroke>(*prior);
            auto path = std::make_shared<brush::VectorStroke>(*prior->path);
            path->geometry = std::move(found->second);
            actual.erase(found);
            shift(*next, *path, checked(std::int64_t(source.x) - l.common.x),
                  checked(std::int64_t(source.y) - l.common.y));
            next->path = std::move(path);
            next->fixed_ink = true;
            next->color = next->secondary = {std::uint16_t(color), std::uint16_t(color >> 16),
                                              std::uint16_t(color >> 32), 65535};
            ink->strokes.push_back(std::move(next));
        }
    brush::vector_ink::update(*ink);
    p.ink = std::move(ink);
}
void combine(Layer& l, std::size_t target, std::size_t source) {
    auto& dst = l.planes.at(target);
    auto& src = l.planes.at(source);
    if (src.raster) {
        stack_detail::transfer_raster(dst, l.common, src, l.common, false);
        dst.pixels_changed = dst.raster_modified = true;
    } else {
        stack_detail::merge_vector_planes(l, target, source);
        auto ids = vector_line_plane_references(dst);
        if (!ids.empty())
            set_vector_layer_line_colors(l, ids, dst.common.color);
    }
    l.planes.erase(l.planes.begin() + source);
}
void append_drawing(Layer& lower, const Layer& upper) {
    const auto original = lower.common;
    const auto first = lower.planes.size();
    // A cold owner can have no display cache. The merge must still include
    // every source pixel, including material and detail outside the paper.
    auto snapshot = upper;
    snapshot.runtime_vector_cache_present = true;
    snapshot.runtime_vector_cache_extent = {0, 0, upper.common.width, upper.common.height};
    auto remap = stack_detail::append_vector_layer(lower, snapshot);
    std::vector<std::vector<Binding>> ink;
    std::map<std::pair<unsigned, std::uint64_t>, std::size_t> by_role;
    std::size_t active = 0, j = 0;
    for (std::size_t i = 0; i < first + upper.planes.size(); ++i) {
        auto& p = lower.planes.at(j);
        const auto [found, inserted] = by_role.emplace(std::pair{p.family, p.common.color}, j);
        const auto slot = found->second;
        if (inserted)
            ink.emplace_back();
        if (i == first + std::size_t(upper.current_plane))
            active = slot;
        if (p.ink) {
            auto& origin = i < first ? original : upper.common;
            ink[slot].push_back({p.ink, origin.x, origin.y, i < first ? nullptr : &remap});
        }
        if (inserted)
            ++j;
        else
            combine(lower, slot, j);
    }
    for (std::size_t i = 0; i < ink.size(); ++i)
        publish_ink(lower, i, ink[i]);
    select(lower, active);
}
// Texture pixels already contain coverage at drawing resolution. Deposit each
// sample on the same ordered subpixel grid used by the 1-bit brush. Native
// paths take the direct line renderer instead, with no RGB intermediate.
void deposit(Raster& target, const Raster& texture, int dx, int dy) {
    constexpr auto side = Raster::tile_side;
    for (auto& [at, data] : texture.tiles) {
        if (!data)
            continue;
        const auto top = at.y * side, left = at.x * side;
        for (int y = top; y < std::min(texture.height, top + side); ++y)
            for (int x = left; x < std::min(texture.width, left + side); ++x) {
                const auto alpha = unsigned(texture.pixel(x, y).a >> 8);
                if (!alpha)
                    continue;
                const auto u = (x + dx) * 8, v = (y + dy) * 8;
                if (!target.contains(u, v))
                    continue;
                auto& tile = target.tiles[{u / side, v / side}];
                if (!tile)
                    tile = std::make_shared<Bytes>(target.tile_bytes(), 0);
                else if (tile.use_count() != 1)
                    tile = std::make_shared<Bytes>(*tile);
                for (int j = 0; j < 8; ++j) {
                    unsigned bits{};
                    for (int i = 0; i < 8; ++i)
                        bits = (bits << 1) | unsigned(alpha > brush::LineBitmap::threshold(i, j, 8));
                    tile->at((v % side + j) * (side / 8) + (u % side) / 8) |= std::uint8_t(bits);
                }
            }
    }
}
void append_bitmap(Layer& lower, const Layer& upper) {
    using namespace vector_render_detail;
    std::vector<StoredLinePlane> curves;
    if (vector_owner(upper)) {
        auto graph = upper;
        std::erase_if(graph.planes, [](auto& p) { return p.raster.has_value(); });
        if (!graph.planes.empty()) {
            curves = decode_stored_line_planes(graph);
            use_drawing_inks(curves);
        }
    }
    StoredLineCacheCosts costs{};
    std::size_t k = 0;
    const int dx = upper.common.x - lower.common.x, dy = upper.common.y - lower.common.y;
    for (std::size_t i = 0; i < upper.planes.size(); ++i) {
        const auto& src = upper.planes[i];
        const unsigned family = src.family == 0x21210001 ? 0x11210001 : src.family == 0x21220001 ? 0x11220001 : src.family;
        auto it = std::ranges::find_if(lower.planes, [&](const Plane& p) {
            return p.family == family && p.common.color == src.common.color;
        });
        const auto j = std::size_t(it - lower.planes.begin());
        if (it == lower.planes.end()) {
            auto& p = lower.planes.emplace_back(make_plane(lower, family, src.common.name, src.common.color));
            p.label = src.label;
        }
        auto& dest = lower.planes[j];
        if (src.raster)
            stack_detail::transfer_raster(dest, lower.common, src, upper.common, false);
        else {
            auto& line = curves.at(k++);
            if (src.ink)
                exclude_textured(line, *src.ink);
            auto& out = *dest.raster;
            if (!line.lines.strokes.empty()) {
                VectorRenderContext ctx{out.width, out.height, 32, out.resolution, 2, {-8. * dx, -8. * dy}};
                ctx.clipboard_affine = ctx.converter_fine_step = true;
                ctx.clipboard_matrix = {.5, 0, 8. * dx, 0, .5, 8. * dy};
                ctx.clipboard_inverse = {2, 0, -16. * dx, 0, 2, -16. * dy};
                out = render_direct_line_bits({&line, 1}, ctx, out, costs);
            }
            if (src.ink)
                deposit(out, src.ink->rendered, dx, dy);
        }
        dest.pixels_changed = dest.raster_modified = true;
        if (int(i) == upper.current_plane)
            select(lower, j);
    }
}
}  // namespace

Mode mode(const DocumentData& d) {
    if (d.unrestored_external_content || d.current_layer < 1 || !d.active_plane())
        return Mode::Unsupported;
    const auto i = std::size_t(d.current_layer);
    const auto& src = d.layers.at(i);
    const auto& dst = d.layers.at(i - 1);
    if (!complete(src) || !complete(dst) || src.appearance.group != dst.appearance.group ||
        std::ranges::any_of(d.groups, [&](const LayerGroup& g) {
            return g.parent == src.appearance.group && g.gap == i;
        }))
        return Mode::Unsupported;
    // A vector destination must stay editable. Never convert a bitmap into
    // pointer paths, nor silently replace the lower vector by a flat image.
    if (vector_owner(dst)) {
        auto& a = src.appearance;
        if (!vector_owner(src) || src.common.resolution != dst.common.resolution || a.mask ||
            a.effects.active() || a.tone.enabled || a.clipped || a.monochrome || a.blend)
            return Mode::Unsupported;
        if ((dst.appearance.mask || !dst.appearance.effects.nodes.empty()) &&
            (src.common.x != dst.common.x || src.common.y != dst.common.y || src.common.width != dst.common.width ||
             src.common.height != dst.common.height))
            return Mode::Unsupported;
        return Mode::Vector;
    }
    if (!fits(d, dst) || !fits(d, src))
        return Mode::Unsupported;
    if (line_bitmap(dst) && (line_bitmap(src) || vector_owner(src)) &&
        !src.appearance.mask && !src.appearance.effects.active() && !src.appearance.tone.enabled &&
        !src.appearance.clipped && !src.appearance.monochrome && !src.appearance.blend &&
        src.common.resolution == dst.common.resolution && src.common.x >= dst.common.x &&
        src.common.y >= dst.common.y && src.common.x + src.common.width <= dst.common.x + dst.common.width &&
        src.common.y + src.common.height <= dst.common.y + dst.common.height &&
        std::ranges::all_of(dst.planes, [&](const Plane& p) { return line_bitmap_scale(dst, p) == 8; }))
        return Mode::LineBitmap;
    if (dst.family == 0x10000100 || line_bitmap(dst))
        return Mode::Raster;
    return Mode::Unsupported;
}
bool can_merge_plane(const Layer& l) {
    if (!editable(l) || l.current_plane < 1 || std::size_t(l.current_plane) >= l.planes.size())
        return false;
    auto row = [&](std::size_t i) {
        const auto& p = l.planes.at(i);
        return editable(p) && !p.raster && brush::vector_ink::supported(l, p);
    };
    return row(l.current_plane) && row(l.current_plane - 1);
}
bool can_transfer_plane(const Layer& from, std::size_t index, const Layer& to) {
    const auto usable = [](const Layer& layer) {
        return vector_owner(layer) && !layer.opaque && !layer.common.flags[0] && layer.common.runtime_operable &&
               !layer.appearance.group_locked && !layer.appearance.lock_alpha && !layer.appearance.effects.adjustment &&
               !layer.provider_object && !layer.planes.empty();
    };
    if (&from == &to || !usable(from) || !usable(to) || index >= from.planes.size() ||
        from.common.resolution != to.common.resolution || from.common.depth != to.common.depth)
        return false;
    const auto& p = from.planes[index];
    return !p.opaque && !p.common.flags[0] && p.common.runtime_operable &&
           ((!p.raster && brush::vector_ink::supported(from, p)) ||
            (p.family == 0x11240001 && !p.ink && line_bitmap_scale(from, p)));
}
void transfer_plane(Layer& from, std::size_t index, Layer& to, std::size_t gap, bool copy) {
    if (!can_transfer_plane(from, index, to) || gap > to.planes.size() || to.planes.size() >= std::size_t(INT_MAX))
        throw std::invalid_argument("layers.reorder_locked");
    const auto prior = to.common;
    auto one = from;
    stack_detail::retain_drawing_planes(one, std::span{&index, 1});
    one.runtime_vector_cache_present = true;
    one.runtime_vector_cache_extent = {0, 0, one.common.width, one.common.height};
    const auto remap = stack_detail::append_vector_layer(to, one);
    auto& added = to.planes.back();
    const auto& original = from.planes[index];
    if (!copy)
        added.common.runtime_identity = original.common.runtime_identity;
    added.common.opacity_mode = original.common.opacity_mode;
    // A translated source can expand the receiving drawing. Its existing
    // material paths and frozen reference tiles follow the new origin too.
    for (std::size_t i = 0; i < to.planes.size(); ++i) {
        auto& p = to.planes[i];
        if (!p.ink)
            continue;
        const bool incoming = i + 1 == to.planes.size();
        if (!incoming && prior.x == to.common.x && prior.y == to.common.y && prior.width == to.common.width &&
            prior.height == to.common.height)
            continue;
        const auto& origin = incoming ? from.common : prior;
        const Binding binding{p.ink, origin.x, origin.y, incoming ? &remap : nullptr};
        publish_ink(to, i, std::span{&binding, 1});
    }
    std::rotate(to.planes.begin() + gap, to.planes.end() - 1, to.planes.end());
    select(to, gap);
    if (copy)
        return;
    const auto active = std::size_t(from.current_plane);
    if (!original.raster)
        stack_detail::clear_drawing_planes(from, std::span{&index, 1});
    // Native drawing owners must retain a drawable plane after the move.
    if (from.planes.size() == 1)
        from.planes.front() = make_plane(from, original.family, original.common.name, original.common.color);
    else
        from.planes.erase(from.planes.begin() + index);
    select(from, std::min(active - (active > index), from.planes.size() - 1));
}
void plane_down(Layer& layer) {
    const auto source = std::size_t(layer.current_plane), target = source - 1;
    std::vector<Binding> bindings;
    for (auto i : {target, source})
        if (auto& p = layer.planes[i]; p.ink)
            bindings.push_back({p.ink, layer.common.x, layer.common.y});
    combine(layer, target, source);
    publish_ink(layer, target, bindings);
    select(layer, target);
}
void layers_down(Layer& lower, const Layer& upper, Mode requested) {
    if (requested == Mode::Vector)
        append_drawing(lower, upper);
    else if (requested == Mode::LineBitmap)
        append_bitmap(lower, upper);
    else
        throw std::invalid_argument("layers.invalid_appearance");
}
}  // namespace retas::studio::layer_merge
