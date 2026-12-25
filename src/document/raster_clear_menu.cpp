#include "retas/capacity.hpp"
#include "raster_clear_menu.hpp"
#include "../canvas/selection_mix.hpp"
#include "selection/selection_raster.hpp"
#include "retas/numeric.hpp"
#include <algorithm>
#include <cmath>

namespace retas::raster_clear_detail {
namespace {
struct Area {
    std::int64_t l{}, t{}, r{}, b{};
    bool empty() const { return l >= r || t >= b; }
};
Area intersection(Area a, Area b) {
    return {std::max(a.l, b.l), std::max(a.t, b.t), std::min(a.r, b.r), std::min(a.b, b.b)};
}
Area area(Rect b) {
    if (b.width < 0 || b.height < 0)
        throw std::invalid_argument("Invalid raster Clear rectangle");
    return {b.x, b.y, std::int64_t(b.x) + b.width, std::int64_t(b.y) + b.height};
}
Area page(const Raster& r) {
    return {0, 0, r.width, r.height};
}
void poll(Costs c) {
    if (c.stop.stop_requested())
        throw std::runtime_error("Raster Clear cancelled");
}
void charge(std::uint64_t& total, std::uint64_t n, std::uint64_t max) {
    if (total > max || n > max - total)
        throw std::length_error("Raster Clear cumulative resource limit");
    total += n;
}
void bytes(Costs c, std::uint64_t n) {
    poll(c);
    charge(c.storage, n, retas::capacity::bytes);
}
void visits(Costs c, std::uint64_t n) {
    poll(c);
    charge(c.work, n, retas::capacity::counter);
}
void validate(const Raster& r, Costs c) {
    poll(c);
    if (!raster_stroke_surface_supported(r) || r.width < 1 || r.height < 1 || r.width > retas::capacity::extent ||
        r.height > retas::capacity::extent || !std::isfinite(r.resolution) || r.resolution <= 0)
        throw std::invalid_argument("Raster Clear requires bounded canonical surface");
    visits(c, r.tiles.size());
    for (const auto& [key, data] : r.tiles)
        if (key.x < 0 || key.y < 0 || std::int64_t(key.x) * 256 >= r.width || std::int64_t(key.y) * 256 >= r.height ||
            !data || data->size() != r.tile_bytes())
            throw std::invalid_argument("Invalid raster Clear tile");
}
std::int64_t coordinate(double value) {
    if (!std::isfinite(value) || value < INT32_MIN || value > INT32_MAX)
        throw std::invalid_argument("Raster Clear DPI coordinate overflow");
    return std::int64_t(value);
}
std::uint64_t physical(const Bytes& bytes, int depth, std::int64_t sample) {
    if (sample < 0 || sample >= 65536)
        throw std::invalid_argument("Native AreaMask fastest cursor would leave its locked allocation");
    const auto p = std::size_t(sample);
    if (depth < 8)
        return (bytes[p * depth / 8] >> (8 - depth - (p * depth) % 8)) & ((1u << depth) - 1);
    std::uint64_t value{};
    for (int i = 0; i < depth / 8; ++i)
        value |= std::uint64_t(bytes[p * (depth / 8) + i]) << (8 * i);
    return value;
}
void physical_clear(Bytes& bytes, int depth, std::int64_t sample) {
    (void)physical(bytes, depth, sample);
    const auto p = std::size_t(sample);
    if (depth < 8) {
        const unsigned shift = 8 - depth - (p * depth) % 8, mask = ((1u << depth) - 1) << shift;
        bytes[p * depth / 8] &= std::uint8_t(~mask);
        return;
    }
    const auto clear = selection_detail::clear_word(depth);
    for (int i = 0; i < depth / 8; ++i)
        bytes[p * (depth / 8) + i] = std::uint8_t(clear >> (8 * i));
}
// A partially cleared color pixel keeps its straight RGB. Work on the
// same native alpha lane as a complete Clear, without a color conversion.
bool clear_coverage(Bytes& bytes, int depth, std::int64_t at, unsigned amount, int x, int y, int pitch) {
    const auto before = physical(bytes, depth, at);
    if (amount < 255) {
        if (depth == 32 || depth == 64 || depth == 8 || depth == 16) {
            const auto offset = std::size_t(at) * (depth / 8) + (depth == 32 ? 3 : depth == 64 ? 6 : 0);
            const unsigned alpha = bytes[offset] + (depth == 64 ? unsigned(bytes[offset + 1]) * 256 : 0);
            const auto next = (alpha * (255 - amount) + 127) / 255;
            if (next == alpha)
                return false;
            bytes[offset] = std::uint8_t(next);
            if (depth == 64)
                bytes[offset + 1] = std::uint8_t(next >> 8);
            return true;
        }
        if (depth == 24) {
            for (int c = 0; c < 3; ++c) {
                auto& v = bytes[std::size_t(at) * 3 + c];
                v = std::uint8_t((v * (255 - amount) + 255 * amount + 127) / 255);
            }
            return before != physical(bytes, depth, at);
        }
        if (amount <= canvas::selection_rank(x, y, pitch == 8 || pitch == 4 || pitch == 2 ? pitch : 1))
            return false;
    }
    physical_clear(bytes, depth, at);
    return before != selection_detail::clear_word(depth);
}

bool optimize(Raster& r, TileCoord key, Costs costs) {
    const auto at = r.tiles.find(key);
    if (at == r.tiles.end())
        return false;
    const int l = key.x * 256, t = key.y * 256, right = std::min(l + 256, r.width),
              bottom = std::min(t + 256, r.height);
    visits(costs, std::uint64_t(right - l) * (bottom - t));
    if (r.depth == 2 && right - l == 256 && bottom - t == 256) {
        for (auto byte : *at->second)
            if (byte & 0xaa)
                return false;
    } else
        for (int y = t; y < bottom; ++y)
            for (int x = l; x < right; ++x)
                if (r.depth == 24 ? selection_detail::raw_pixel(r, x, y) != 0
                                  : !selection_detail::transparent(r, x, y, false))
                    return false;
    r.tiles.erase(key);
    return true;
}
bool writable(Raster& r, int x, int y, Costs c) {
    const auto at = r.tiles.find({x / 256, y / 256});
    if (at != r.tiles.end() && at->second.use_count() == 1)
        return false;
    bytes(c, r.tile_bytes() + 128);
    const bool fresh = at == r.tiles.end();
    selection_detail::store_raw_pixel(r, x, y, selection_detail::raw_pixel(r, x, y));
    return fresh;
}
}  // namespace
Result rectangle(Raster& r, Rect requested, Costs costs) {
    validate(r, costs);
    const auto raw = area(requested), clip = intersection(raw, page(r));
    Result result;
    result.native_success = true;
    if (clip.empty())
        return result;
    visits(costs, std::uint64_t(clip.r - clip.l) * (clip.b - clip.t));
    for (int ty = int(clip.t / 256); ty * 256 < clip.b; ++ty)
        for (int tx = int(clip.l / 256); tx * 256 < clip.r; ++tx) {
            poll(costs);
            const TileCoord key{tx, ty};
            if (!r.tiles.contains(key))
                continue;
            const Area block{tx * 256, ty * 256, (tx + 1) * 256, (ty + 1) * 256};
            if (raw.l <= block.l && raw.t <= block.t && raw.r >= block.r && raw.b >= block.b) {
                r.tiles.erase(key);
                result.storage_changed = true;
                continue;
            }
            const auto q = intersection(clip, block);
            writable(r, int(q.l), int(q.t), costs);
            for (auto y = q.t; y < q.b; ++y)
                for (auto x = q.l; x < q.r; ++x) {
                    const auto clear = selection_detail::clear_word(r.depth);
                    result.storage_changed |= selection_detail::raw_pixel(r, int(x), int(y)) != clear;
                    selection_detail::store_raw_pixel(r, int(x), int(y), clear);
                }
        }
    poll(costs);
    return result;
}
Result alpha_copy(Raster& r, const BinaryMask& source, Rect bounds, std::array<std::int64_t, 2> delta, Costs costs) {
    validate(r, costs);
    const auto b = area(bounds);
    if (source.width() < 0 || source.height() < 0 || source.width() > retas::capacity::extent ||
        source.height() > retas::capacity::extent)
        throw std::invalid_argument("Invalid Clear selection carrier");
    auto dx = coordinate(double(b.l) + double(delta[0])), dy = coordinate(double(b.t) + double(delta[1])),
         width = b.r - b.l, height = b.b - b.t;
    Result result;
    if (dx < 0) {
        width += dx;
        dx = 0;
    }
    if (dy < 0) {
        height += dy;
        dy = 0;
    }
    width = std::min<std::int64_t>(width, r.width - dx);
    height = std::min<std::int64_t>(height, r.height - dy);
    if (width <= 0 || height <= 0)
        return result;
    const auto q = intersection({b.l, b.t, b.l + width, b.t + height}, {0, 0, source.width(), source.height()});
    if (q.empty())
        return result;
    const auto ox = dx - b.l, oy = dy - b.t;
    visits(costs, std::uint64_t(q.r - q.l) * (q.b - q.t) * 3);
    for (int ty = int(q.t / 256); ty * 256 < q.b; ++ty)
        for (int tx = int(q.l / 256); tx * 256 < q.r; ++tx) {
            poll(costs);
            if (!source.block_present(tx, ty))
                continue;
            const auto part = intersection(q, {tx * 256, ty * 256, (tx + 1) * 256, (ty + 1) * 256});
            for (auto y = part.t; y < part.b; ++y) {
                poll(costs);
                for (auto x = part.l; x < part.r; ++x) {
                    const int xx = int(x + ox), yy = int(y + oy);
                    result.storage_changed |= writable(r, xx, yy, costs);
                    if (!source.test(int(x), int(y)))
                        continue;
                    const auto old = selection_detail::raw_pixel(r, xx, yy);
                    std::uint64_t value{};
                    switch (r.depth) {
                    case 1:
                        value = 1;
                        break;
                    case 2:
                        value = 3;
                        break;
                    case 8:
                        value = 255;
                        break;
                    case 16:
                        value = 255;
                        break;
                    case 24:
                        value = 0;
                        break;
                    case 32:
                        value = old & 0xffffff;
                        break;
                    case 64:
                        value = old & 0xffffffffffffull;
                        break;
                    }
                    result.storage_changed |= old != value;
                    selection_detail::store_raw_pixel(r, xx, yy, value);
                }
                const auto terminal = part.r + ox, yy = y + oy;
                if (ox % 256 && terminal % 256 == 0 && terminal >= 0 && terminal < r.width && yy >= 0 && yy < r.height)
                    result.storage_changed |= writable(r, int(terminal), int(yy), costs);
            }
        }
    poll(costs);
    return result;
}
Result mask(Raster& r, const BinaryMask& source, Rect bounds, std::array<std::int64_t, 2> delta, double source_dpi,
            Costs costs, bool clear_zero) {
    validate(r, costs);
    if (!std::isfinite(source_dpi) || source_dpi <= 0 || source.width() < 0 || source.height() < 0 ||
        source.width() > retas::capacity::extent || source.height() > retas::capacity::extent)
        throw std::invalid_argument("Invalid Clear actual selection carrier");
    Result result;
    if (r.resolution < source_dpi)
        return result;
    const auto ratio = std::trunc(numeric_detail::binary64(r.resolution / source_dpi));
    if (!std::isfinite(ratio) || ratio < 1 || ratio > 100000)
        throw std::length_error("Raster Clear integer mask scale exceeds bounds");
    const auto n = std::int64_t(ratio);
    const auto ox = coordinate(double(delta[0]) * n), oy = coordinate(double(delta[1]) * n);
    const auto requested = intersection(area(bounds), {(-ox) / n, (-oy) / n, (r.width - ox) / n, (r.height - oy) / n});
    if (requested.empty())
        return result;
    const auto actual = intersection(requested, {0, 0, source.width(), source.height()});
    if (!actual.empty())
        for (int sy = int(actual.t / 256); sy * 256 < actual.b; ++sy)
            for (int sx = int(actual.l / 256); sx * 256 < actual.r; ++sx) {
                visits(costs, 1);
                const bool present = source.block_present(sx, sy);
                if (!present && !clear_zero)
                    continue;
                const auto e = intersection(actual, {sx * 256, sy * 256, (sx + 1) * 256, (sy + 1) * 256});
                const auto mapped = intersection({e.l * n + ox, e.t * n + oy, e.r * n + ox, e.b * n + oy}, page(r));
                if (mapped.empty())
                    continue;
                // 5E8860(Transmit,Transmit): an absent mask block matches zero and
                // takes ClrRect, whereas a backed zero block uses the locked cursor.
                if (!present) {
                    const auto changed = rectangle(
                        r, {int(mapped.l), int(mapped.t), int(mapped.r - mapped.l), int(mapped.b - mapped.t)}, costs);
                    result.native_success = true;
                    result.storage_changed |= changed.storage_changed;
                    continue;
                }
                for (int ty = int(mapped.t / 256); ty * 256 < mapped.b; ++ty)
                    for (int tx = int(mapped.l / 256); tx * 256 < mapped.r; ++tx) {
                        visits(costs, 1);
                        const TileCoord key{tx, ty};
                        if (!r.tiles.contains(key))
                            continue;
                        const auto f = intersection(mapped, {tx * 256, ty * 256, (tx + 1) * 256, (ty + 1) * 256});
                        // 5E7BD0 repeats idiv at each locked destination block, independently
                        // of the first source block mapping. Fastest cursors never switch tile.
                        const Area t{(f.l - ox) / n, (f.t - oy) / n, (f.r - ox) / n, (f.b - oy) / n};
                        visits(costs, std::uint64_t(std::max<std::int64_t>(0, t.r - t.l)) *
                                          std::max<std::int64_t>(0, t.b - t.t));
                        result.native_success = true;
                        for (auto y = t.t; y < t.b; ++y)
                            for (auto x = t.l; x < t.r; ++x) {
                                const auto level = source.coverage(int(x), int(y));
                                const auto amount = clear_zero ? 255u - level : unsigned(level);
                                if (!amount)
                                    continue;
                                visits(costs, std::uint64_t(n) * n);
                                const auto start = (oy + n * y - ty * 256) * 256 + (ox + n * x - tx * 256),
                                           last = start + (n - 1) * 256 + (n - 1);
                                if (start < 0 || last >= 65536)
                                    throw std::invalid_argument(
                                        "Native AreaMask fastest cursor would leave its locked allocation");
                                writable(r, tx * 256, ty * 256, costs);
                                auto& bytes = *r.tiles.at(key);
                                for (std::int64_t yy = 0; yy < n; ++yy)
                                    for (std::int64_t xx = 0; xx < n; ++xx) {
                                        const auto at = start + yy * 256 + xx;
                                        result.storage_changed |=
                                            clear_coverage(bytes, r.depth, at, amount, int(xx), int(yy), int(n));
                                    }
                            }
                    }
            }
    const auto cleanup =
        intersection({requested.l * n + ox, requested.t * n + oy, requested.r * n + ox, requested.b * n + oy}, page(r));
    if (!cleanup.empty())
        for (int ty = int(cleanup.t / 256); ty * 256 < cleanup.b; ++ty)
            for (int tx = int(cleanup.l / 256); tx * 256 < cleanup.r; ++tx)
                result.storage_changed |= optimize(r, {tx, ty}, costs);
    poll(costs);
    return result;
}

}  // namespace retas::raster_clear_detail
