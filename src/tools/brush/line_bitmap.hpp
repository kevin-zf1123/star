#pragma once
#include "reference.hpp"
#include "../../canvas/selection_mix.hpp"
#include "../../document/selection/selection_raster.hpp"
#include <algorithm>
#include <array>
#include <memory>
#include <set>
#include <utility>

namespace retas::brush {
// A Stylos line bitmap is one bit per subpixel. Keep the brush coverage
// separate until publication so a moving, provisional tip can be withdrawn.
class LineBitmap {
    Raster before_;
    std::optional<RasterSelection> selected_;
    std::set<TileCoord> cleared_;
    Rect pending_{};
    std::array<unsigned, 64> ranks_{};
    bool erasing_{};

    static std::shared_ptr<Style> scaled(const Style& source, int pitch) {
        auto s = std::make_shared<Style>(source);
        auto adjust = [pitch](double& value, int unit) {
            if (unit == 0)
                value *= pitch;
        };
        adjust(s->size, s->unit);
        adjust(s->link_size, s->link_unit);
        adjust(s->start_length, s->start_unit);
        adjust(s->end_length, s->end_unit);
        adjust(s->particle_size, s->particle_unit);
        adjust(s->edge_radius, s->edge_unit);
        adjust(s->edge_blur, s->edge_blur_unit);
        adjust(s->blur, s->blur_unit);
        s->texture_scale *= pitch;
        if (s->dual)
            s->dual = scaled(*s->dual, pitch);
        return s;
    }

    // At 8x, one byte covers exactly one document column. Read both
    // snapshots once per tile. Only detach when a byte actually changes.
    void paint_bits(Raster& raster, const Raster& coverage, Rect dirty) {
        constexpr int side = Raster::tile_side;
        const int x0 = std::max(0, dirty.x), y0 = std::max(0, dirty.y);
        const int x1 = std::min(raster.width, dirty.x + dirty.width);
        const int y1 = std::min(raster.height, dirty.y + dirty.height);
        for (int top = y0 / side * side; top < y1; top += side) {
            for (int left = x0 / side * side; left < x1; left += side) {
                const TileCoord key{left / side, top / side};
                auto read = [&](const Raster& image) -> const std::uint8_t* {
                    auto it = image.tiles.find(key);
                    if (it == image.tiles.end())
                        return nullptr;
                    if (!it->second || it->second->size() != side * side / 8)
                        throw std::invalid_argument("Invalid line bitmap tile");
                    return it->second->data();
                };
                const auto* original = read(before_);
                const auto* current = read(raster);
                std::uint8_t* edit = nullptr;
                bool cleared = false;
                const int from = std::max(x0, left), to = std::min(x1, left + side);
                const int first = from & ~7;
                for (int y = std::max(y0, top); y < std::min(y1, top + side); ++y) {
                    ColorRead8 row{};
                    int origin = first;
                    const auto* ranks = ranks_.data() + (y & 7) * 8;
                    for (int x = first; x < to; x += 8) {
                        if (x + 8 > origin + row.count) {
                            origin = x;
                            row = coverage.read_row8(x, y);
                            if (row.count < 8)
                                throw std::invalid_argument("Truncated 8x brush row");
                        }
                        const unsigned weight = selected_ ? selected_->coverage(x / 8, y / 8) : 255;
                        if (!weight)
                            continue;
                        const auto i = (y - top) * (side / 8) + (x - left) / 8;
                        const unsigned prior = current ? current[i] : 0;
                        const unsigned base = original ? original[i] : 0;
                        unsigned bits = 0;
                        if (row.a) {
                            const auto* a = row.a + (x - origin) * row.stride;
                            for (unsigned bit = 0; bit != 8; ++bit)
                                bits = (bits << 1) | unsigned((a[bit * row.stride] * weight + 127) / 255 > ranks[bit]);
                        }
                        const unsigned keep = (255u >> std::max(0, from - x)) & (255u << std::max(0, x + 8 - to));
                        const auto value = erasing_ ? base & ~bits : base | bits;
                        const auto next = (prior & ~keep) | (value & keep);
                        if (prior == next)
                            continue;
                        if (!edit) {
                            auto& tile = raster.tiles[key];
                            if (!tile)
                                tile = std::make_shared<Bytes>(side * side / 8, 0);
                            else if (tile.use_count() != 1)
                                tile = std::make_shared<Bytes>(*tile);
                            edit = tile->data();
                            current = edit;
                        }
                        edit[i] = std::uint8_t(next);
                        cleared |= (prior & ~next) != 0;
                    }
                }
                if (cleared)
                    cleared_.insert(key);
            }
        }
    }

public:
    const int pitch;
    static constexpr unsigned threshold(int x, int y, int pitch) { return canvas::selection_rank(x, y, pitch); }
    LineBitmap(const Layer& owner, const Raster& target, const RegionSelection& selection, int scale, Stroke& line)
        : before_(target), pitch(scale) {
        if (selection.active() && selection.state != SelectionLayerState::FullPlane) {
            selected_ =
                project_selection(selection, {owner.common.x, owner.common.y}, owner.common.width, owner.common.height);
            if (!selected_ || !selected_->has_materialized_mask())
                throw std::invalid_argument("brush.selection");
            const auto area = selected_->extent({0, 0, owner.common.width, owner.common.height});
            if (area.width <= 0 || area.height <= 0)
                throw std::invalid_argument("brush.selection");
            line.clip = {area.x * pitch, area.y * pitch, area.width * pitch, area.height * pitch};
        }
        // A stable ordered mask preserves partial opacity on the native
        // subpixel grid without introducing frame-dependent noise.
        for (int y = 0; y < pitch; ++y)
            for (int x = 0; x < pitch; ++x)
                ranks_[y * pitch + x] = threshold(x, y, pitch);
        line.style->validate();
        auto style = scaled(*line.style, pitch);
        erasing_ = style->blend == Composite::Erase || style->blend == Composite::CompareErase;
        // A single-ink plane stores coverage. Its owner supplies the colour.
        style->blend = Composite::Normal;
        line.style = std::move(style);
        line.coverage_only = true;
        line.diameter *= pitch;
        line.input_zoom /= pitch;
    }
    std::shared_ptr<ReferenceTiles> references(std::shared_ptr<ReferenceTiles> source) const {
        if (pitch == 1)
            return source;
        auto out = std::make_shared<ReferenceTiles>(*source);
        out->tiles.clear();
        out->growth *= pitch;
        out->load = [source = std::move(source), scale = pitch](TileCoord key) -> Image {
            constexpr int side = ReferenceTiles::side;
            if (key.x < 0 || key.y < 0)
                return {};
            const auto* region = source->get({key.x / scale, key.y / scale});
            if (!region)
                return {};
            auto tile = std::make_shared<Mask>();
            tile->width = tile->height = side;
            tile->pixels.resize(side * side);
            tile->tones.resize(3 * side * side);
            for (int y = 0; y < side; ++y)
                for (int x = 0; x < side; ++x) {
                    const auto i = ((key.y % scale * side + y) / scale) * side + (key.x % scale * side + x) / scale;
                    const auto j = y * side + x;
                    tile->pixels[j] = region->pixels[i];
                    std::copy_n(region->tones.data() + 3 * i, 3, tile->tones.data() + 3 * j);
                }
            return tile;
        };
        return out;
    }
    Rect to_page(Rect r) const {
        if (r.width <= 0 || r.height <= 0)
            return {};
        return {r.x / pitch, r.y / pitch, (r.x + r.width + pitch - 1) / pitch - r.x / pitch,
                (r.y + r.height + pitch - 1) / pitch - r.y / pitch};
    }
    Rect take_damage() { return std::exchange(pending_, {}); }
    void paint(Engine& engine, Plane& target) {
        auto& raster = *target.raster;
        const auto& coverage = engine.result();
        const auto area = engine.take_damage();
        if (area.width <= 0 || area.height <= 0)
            return;
        auto r = to_page(area);
        if (pending_.width) {
            const int right = std::max(pending_.x + pending_.width, r.x + r.width);
            const int bottom = std::max(pending_.y + pending_.height, r.y + r.height);
            r.x = std::min(r.x, pending_.x);
            r.y = std::min(r.y, pending_.y);
            r.width = right - r.x;
            r.height = bottom - r.y;
        }
        pending_ = r;
        if (pitch == 8) {
            paint_bits(raster, coverage, area);
            target.pixels_changed = target.raster_modified = true;
            target.ink.reset();
            return;
        }
        constexpr int side = Raster::tile_side;
        const int right = std::min(raster.width, area.x + area.width);
        const int bottom = std::min(raster.height, area.y + area.height);
        for (int y = std::max(0, area.y); y < bottom; ++y) {
            for (int left = std::max(0, area.x); left < right;) {
                const auto row = coverage.read_row8(left, y);
                const int length = std::min({row.count, right - left, side - left % side});
                bool cleared = false;
                for (int i = 0; i < length; ++i) {
                    const int x = left + i;
                    const unsigned weight = selected_ ? selected_->coverage(x / pitch, y / pitch) : 255;
                    if (!weight)
                        continue;
                    const bool covered =
                        row.a && (row.a[i * row.stride] * weight + 127) / 255 > ranks_[(y % pitch) * pitch + x % pitch];
                    const auto value = covered ? !erasing_ : selection_detail::raw_pixel(before_, x, y);
                    if (selection_detail::raw_pixel(raster, x, y) != value) {
                        selection_detail::store_raw_pixel(raster, x, y, value);
                        cleared |= !value;
                    }
                }
                if (cleared)
                    cleared_.insert({left / side, y / side});
                left += length;
            }
        }
        target.pixels_changed = target.raster_modified = true;
        target.ink.reset();
    }
    bool finish(Engine& engine, Plane& target) {
        paint(engine, target);
        auto& raster = *target.raster;
        // An eraser or a withdrawn preview tip may clear the last bit of a
        // tile. Apply the native edge rules only to those candidate tiles.
        if (!cleared_.empty()) {
            Raster affected(raster.width, raster.height, raster.depth, raster.resolution);
            for (const auto& key : cleared_)
                affected.tiles.insert(raster.tiles.extract(key));
            affected.prune_empty();
            raster.tiles.merge(affected.tiles);
        }
        return !before_.same_pixels(raster);
    }
};
}  // namespace retas::brush
