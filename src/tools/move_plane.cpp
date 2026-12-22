#include "retas/capacity.hpp"
#include "retas/move_plane.hpp"
#include "retas/numeric.hpp"
#include "../document/raster_history.hpp"
#include "../document/raster_clear_menu.hpp"
#include "../document/layer_plane_internal.hpp"
#include "../canvas/raster/native_raster_copy.hpp"
#include "../vector/vector_indication.hpp"
#include <algorithm>
#include <cmath>

namespace retas {
namespace {
using Budget = resolution_detail::Budget;
bool owner_family(std::uint32_t f) {
    return f == 0x11000800u || f == 0x11001000u;
}
bool child_family(std::uint32_t f) {
    switch (f) {
    case 0x11110001:
    case 0x11110002:
    case 0x11410001:
    case 0x12100001:
    case 0x12400001:
    case 0x11210001:
    case 0x11220001:
    case 0x11240001:
        return true;
    default:
        return false;
    }
}
int integer(double n) {
    if (!std::isfinite(n) || n < INT32_MIN || n > INT32_MAX)
        throw std::invalid_argument("MovePlane coordinate exceeds signed32");
    return int(n);
}
void validate(const Layer& l, const Plane& p, Budget& b) {
    b.visit(1);
    if (l.opaque || p.opaque || !child_family(p.family) || !p.raster || !raster_stroke_surface_supported(*p.raster))
        throw std::invalid_argument("MovePlane requires decoded native raster planes");
    const auto& r = *p.raster;
    if (!std::isfinite(p.common.resolution) || p.common.resolution <= 0 || r.resolution != p.common.resolution ||
        r.width != p.common.width || r.height != p.common.height || r.depth != p.common.depth)
        throw std::invalid_argument("MovePlane plane geometry differs from its offscreen");
    raster_history_detail::validate(r);
    b.visit(r.tiles.size());
}
Raster capture_surface(const Layer& l, const Plane& p, Budget& b) {
    // 63C010 (DrawLine) scales dimensions by the truncated child/owner DPI;
    // 63C1A0 (Paint/LineMono/LineGrad) keeps the owner's logical dimensions.
    const int n = (p.family & 0x00f00000u) == 0x00200000u
                      ? integer(numeric_detail::binary64(p.common.resolution / l.common.resolution))
                      : 1;
    const int w = integer(double(l.common.width) * n), h = integer(double(l.common.height) * n);
    if (w <= 0 || h <= 0 || w > retas::capacity::extent || h > retas::capacity::extent ||
        std::int64_t(w) * h > retas::capacity::pixels)
        throw std::invalid_argument("MovePlane capture factory dimensions unsupported");
    b.allocate(sizeof(Raster));
    return Raster(w, h, p.common.depth, p.common.resolution);
}
void copy_all(const Raster& source, Raster& target, Budget& b) {
    // RCVOffscreen::CopyAll ignores DPI and silently skips dimension/depth mismatch.
    if (source.width != target.width || source.height != target.height || source.depth != target.depth)
        return;
    auto copy = raster_history_detail::copy_all(source, b);
    target.tiles = std::move(copy.tiles);
}
void copy_patch(const Raster& source, Raster& target, Rect r, Budget& b) {
    if (source.depth == target.depth) {
        raster_history_detail::copy_roi(source, target, r, b);
        return;
    }
    r = raster_history_detail::clipped(raster_history_detail::clipped(r, source), target);
    b.visit(std::uint64_t(r.width) * r.height);
    const auto writable = [&](int x, int y) {
        const auto it = target.tiles.find({x / 256, y / 256});
        if (it == target.tiles.end() || it->second.use_count() != 1) {
            b.allocate(target.tile_bytes() + 128);
            b.visit(65536);
            selection_detail::store_raw_pixel(target, x, y, selection_detail::raw_pixel(target, x, y));
        }
    };
    for (int y = r.y; y < r.y + r.height; ++y) {
        b.poll();
        for (int x = r.x; x < r.x + r.width; ++x) {
            const bool present = source.tiles.contains({x / 256, y / 256});
            std::uint64_t value = selection_detail::clear_word(target.depth);
            if (present) {
                const auto p = raster_stroke_surface_pixel(source, x, y);
                const unsigned red = p.r >> 8, green = p.g >> 8, blue = p.b >> 8, alpha = p.a >> 8;
                // SDK Color32 is AABBGGRR; canonical backing is BGRA.
                const unsigned gray = (red + 4 * green + 2 * blue) / 7, coverage = ((255 - gray) * (alpha + 1)) >> 8;
                switch (target.depth) {
                case 1:
                    value = coverage > 127;
                    break;
                case 2:
                    value = alpha <= 127 ? 0 : gray < 127 ? 3 : 2;
                    break;
                case 8:
                    value = coverage;
                    break;
                case 16:
                    value = alpha | (gray << 8);
                    break;
                case 24:
                    if (source.depth == 8) {
                        const auto g = 255 - selection_detail::raw_pixel(source, x, y);
                        value = g | (g << 8) | (g << 16);
                    } else
                        value = blue | (green << 8) | (red << 16);
                    break;
                case 32:
                    value = blue | (green << 8) | (red << 16) | (std::uint64_t(alpha) << 24);
                    break;
                case 64:
                    value = std::uint64_t(blue * 257) | (std::uint64_t(green * 257) << 16) |
                            (std::uint64_t(red * 257) << 32) | (std::uint64_t(alpha * 257) << 48);
                    break;
                }
            }
            writable(x, y);
            selection_detail::store_raw_pixel(target, x, y, value);
            // Copy64's absent-source loop advances a normal cursor after its last
            // pixel; CommonCopy uses FastestNextX for this aligned displacement.
            if (!present && target.depth == 64 && x + 1 == std::min(r.x + r.width, (x / 256 + 1) * 256) &&
                target.contains(x + 1, y))
                writable(x + 1, y);
        }
    }
}
void white_to_trans(Raster& r, Rect rect, Budget& b) {
    if (r.depth != 32)
        return;
    rect = raster_history_detail::clipped(rect, r);
    b.visit(std::uint64_t(rect.width) * rect.height);
    for (auto& [key, bytes] : r.tiles) {
        b.poll();
        const int l = std::max(rect.x, key.x * 256), t = std::max(rect.y, key.y * 256),
                  rr = std::min(rect.x + rect.width, (key.x + 1) * 256),
                  bb = std::min(rect.y + rect.height, (key.y + 1) * 256);
        if (l >= rr || t >= bb)
            continue;
        if (bytes.use_count() != 1) {
            b.allocate(bytes->size());
            bytes = std::make_shared<Bytes>(*bytes);
        }
        for (int y = t; y < bb; ++y)
            for (int x = l; x < rr; ++x) {
                const auto at = (std::size_t(y % 256) * 256 + x % 256) * 4;
                if ((*bytes)[at] == 255 && (*bytes)[at + 1] == 255 && (*bytes)[at + 2] == 255)
                    (*bytes)[at + 3] = 0;
            }
    }
}
void writable(Raster& r, int x, int y, Budget& b) {
    const auto at = r.tiles.find({x / 256, y / 256});
    if (at == r.tiles.end() || at->second.use_count() != 1) {
        b.allocate(r.tile_bytes() + 128);
        b.visit(65536);
        selection_detail::store_raw_pixel(r, x, y, selection_detail::raw_pixel(r, x, y));
    }
}
void shifted_copy(const Raster& source, Raster& target, Rect request, int dx, int dy, Budget& budget) {
    if (!dx && !dy) {
        raster_history_detail::copy_roi(source, target, request, budget);
        return;
    }
    // Native Copy(flag1), with identical depths and translated cursors. Source
    // and destination clipping restrict the copied rectangle, not the backing.
    auto clip = raster_history_detail::clipped(request, source);
    const int l = int(std::max<std::int64_t>(clip.x, -std::int64_t(dx))),
              t = int(std::max<std::int64_t>(clip.y, -std::int64_t(dy)));
    const int r = int(std::min<std::int64_t>(std::int64_t(clip.x) + clip.width, std::int64_t(target.width) - dx)),
              b = int(std::min<std::int64_t>(std::int64_t(clip.y) + clip.height, std::int64_t(target.height) - dy));
    if (l >= r || t >= b)
        return;
    budget.visit(std::uint64_t(r - l) * (b - t));
    for (int ty = t / 256; ty * 256 < b; ++ty)
        for (int tx = l / 256; tx * 256 < r; ++tx) {
            budget.poll();
            const int sl = std::max(l, tx * 256), st = std::max(t, ty * 256), sr = std::min(r, (tx + 1) * 256),
                      sb = std::min(b, (ty + 1) * 256);
            const auto found = source.tiles.find({tx, ty});
            const bool present = found != source.tiles.end();
            if (source.depth <= 8 && dx % 256 == 0 && dy % 256 == 0 && sr - sl == 256 && sb - st == 256) {
                const TileCoord key{(sl + dx) / 256, (st + dy) / 256};
                if (present) {
                    budget.allocate(source.tile_bytes() + 128);
                    target.tiles[key] = std::make_shared<Bytes>(*found->second);
                } else
                    target.tiles.erase(key);
                continue;
            }
            for (int y = st; y < sb; ++y) {
                budget.poll();
                for (int x = sl; x < sr; ++x) {
                    auto value = present ? selection_detail::raw_pixel(source, x, y)
                                         : selection_detail::clear_word(source.depth);
                    if (source.depth == 2 && dx % 256 && value == 1)
                        value = 0;
                    writable(target, x + dx, y + dy, budget);
                    selection_detail::store_raw_pixel(target, x + dx, y + dy, value);
                }
            }
            if (source.depth <= 2 && sr - sl < 256 && target.contains(sl + dx, sb + dy))
                writable(target, sl + dx, sb + dy, budget);
        }
}
void low_writeback(Raster& target, const Raster& payload, Rect source_request, int dx, int dy, Budget& budget) {
    budget.allocate(sizeof(Raster));
    Raster temp(target.width, target.height, target.depth, target.resolution);
    shifted_copy(payload, temp, source_request, dx, dy, budget);
    const Rect roi{integer(double(source_request.x) + dx), integer(double(source_request.y) + dy), source_request.width,
                   source_request.height};
    const auto clipped = raster_history_detail::clipped(roi, target);
    // 5EAC70's second stage uses the OLD destination as source, flag0/extra1.
    // Absent source blocks skip; backed zero blocks still acquire a temp cursor.
    for (const auto& [q, backing] : target.tiles) {
        budget.visit(1);
        (void)backing;
        const int l = std::max(clipped.x, q.x * 256), t = std::max(clipped.y, q.y * 256),
                  r = std::min(clipped.x + clipped.width, (q.x + 1) * 256),
                  b = std::min(clipped.y + clipped.height, (q.y + 1) * 256);
        if (l >= r || t >= b)
            continue;
        budget.visit(std::uint64_t(r - l) * (b - t));
        for (int y = t; y < b; ++y) {
            budget.poll();
            for (int x = l; x < r; ++x) {
                writable(temp, x, y, budget);
                auto old = selection_detail::raw_pixel(target, x, y);
                if (target.depth == 2 && old == 1)
                    old = 0;
                const auto captured = selection_detail::raw_pixel(temp, x, y);
                selection_detail::store_raw_pixel(temp, x, y,
                                                  raster_copy_detail::low_copy_pixel(captured, old, target.depth));
            }
        }
    }
    raster_history_detail::copy_roi(temp, target, roi, budget);
}
void writeback(Raster& target, const Raster& payload, const Layer& owner, int mode, Budget& budget) {
    if (payload.tiles.empty())
        return;
    int l = payload.width, t = payload.height, r = 0, b = 0;
    for (const auto& [q, tile] : payload.tiles) {
        budget.visit(1);
        (void)tile;
        l = std::min(l, q.x * 256);
        t = std::min(t, q.y * 256);
        r = std::max(r, std::min(payload.width, (q.x + 1) * 256));
        b = std::max(b, std::min(payload.height, (q.y + 1) * 256));
    }
    using numeric_detail::binary64;
    const double to_owner = binary64(owner.common.resolution / payload.resolution),
                 to_plane = binary64(target.resolution / owner.common.resolution);
    const auto mapped = [&](int v) { return binary64(binary64(double(v) * to_owner) * to_plane); };
    const int x = integer(std::floor(mapped(l))), y = integer(std::floor(mapped(t))),
              right = integer(std::ceil(mapped(r))), bottom = integer(std::ceil(mapped(b)));
    // Two stored double conversions can expand/shift even a same-child-DPI
    // transfer.63EF00 keeps source E.left/top and uses the rounded target size.
    if (target.depth < 32)
        low_writeback(target, payload, {l, t, right - x, bottom - y}, x - l, y - t, budget);
    else
        stack_detail::merge_raster(target, payload, x - l, y - t, mode, 1, false, &budget,
                                   Rect{l, t, right - x, bottom - y});
}
bool prepare(DocumentData& data, const RegionSelection& s, MovePlaneOutcome& result, BatchContentTarget& history,
             Budget& budget) {
    const auto found = std::ranges::find_if(data.layers, [](const Layer& l) { return owner_family(l.family); });
    if (found == data.layers.end() || s.state == SelectionLayerState::Cleared)
        return false;
    auto& l = *found;
    const auto index = std::size_t(found - data.layers.begin());
    if (l.opaque || l.common.width <= 0 || l.common.height <= 0 || l.common.width > retas::capacity::extent ||
        l.common.height > retas::capacity::extent || !std::isfinite(l.common.resolution) || l.common.resolution <= 0)
        throw std::invalid_argument("MovePlane owner geometry unsupported");
    std::optional<std::size_t> current, other;
    budget.allocate(l.planes.size() * (sizeof(std::size_t) + sizeof(Rect)));
    for (std::size_t p = 0; p < l.planes.size(); ++p) {
        budget.visit(1);
        if (!(l.planes[p].family & 0x03000000u))
            continue;
        validate(l, l.planes[p], budget);
        (void)capture_surface(l, l.planes[p], budget);
        history.raster_planes.push_back(p);
        if (int(p) == l.current_plane)
            current = p;
        else
            other = p;
    }
    if (!current || !other)
        throw std::invalid_argument("MovePlane requires a current and another captured raster plane");
    if (!(l.planes[*current].family & 0x10000000u))
        return false;
    if (int(s.state) < 0 || int(s.state) > 4 || s.bounds.width < 0 || s.bounds.height < 0)
        throw std::invalid_argument("MovePlane selection state unsupported");
    const auto dx = std::int64_t(s.origin[0]) - l.common.x, dy = std::int64_t(s.origin[1]) - l.common.y;
    const auto left = std::clamp<std::int64_t>(std::int64_t(s.bounds.x) + dx, 0, l.common.width),
               top = std::clamp<std::int64_t>(std::int64_t(s.bounds.y) + dy, 0, l.common.height);
    const auto right = std::clamp<std::int64_t>(std::int64_t(s.bounds.x) + s.bounds.width + dx, left, l.common.width),
               bottom = std::clamp<std::int64_t>(std::int64_t(s.bounds.y) + s.bounds.height + dy, top, l.common.height);
    if (left >= right || top >= bottom)
        return false;
    auto& source = l.planes[*current];
    auto& dest = l.planes[*other];
    auto working = capture_surface(l, source, budget), payload = capture_surface(l, dest, budget);
    copy_all(*source.raster, working, budget);
    if (s.state == SelectionLayerState::FullPlane) {
        copy_all(working, payload, budget);
        working.tiles.clear();
    } else {
        const double ratio = numeric_detail::binary64(source.common.resolution / l.common.resolution);
        const int x = integer(numeric_detail::binary64(double(left) * ratio)),
                  y = integer(numeric_detail::binary64(double(top) * ratio));
        const Rect mapped{x, y, integer(numeric_detail::binary64(double(right) * ratio)) - x,
                          integer(numeric_detail::binary64(double(bottom) * ratio)) - y};
        copy_patch(working, payload, mapped, budget);
        if (source.common.opacity_mode == 5)
            white_to_trans(payload, mapped, budget);
        if (s.state == SelectionLayerState::Rectangle)
            raster_clear_detail::rectangle(working, mapped, {budget.bytes, budget.work, budget.stop});
        else {
            if (!s.mask)
                throw std::invalid_argument("MovePlane mask state requires actual bitmap backing");
            const auto size = selection_carrier_size(s, data.base.width(), data.base.height());
            if (size != std::array<int, 2>{s.mask->width(), s.mask->height()})
                throw std::invalid_argument("MovePlane mask carrier size mismatch");
            const double dpi = selection_carrier_dpi(s, data.base.dpi);
            raster_clear_detail::mask(payload, *s.mask, s.bounds, {dx, dy}, dpi,
                                      {budget.bytes, budget.work, budget.stop}, true);
            raster_clear_detail::mask(working, *s.mask, s.bounds, {dx, dy}, dpi,
                                      {budget.bytes, budget.work, budget.stop});
        }
    }
    result.history_region = {integer(double(s.bounds.x) + s.origin[0]), integer(double(s.bounds.y) + s.origin[1]),
                             s.bounds.width, s.bounds.height};
    (void)integer(double(result.history_region.x) + result.history_region.width);
    (void)integer(double(result.history_region.y) + result.history_region.height);
    history.layer = index;
    for (auto p : history.raster_planes)
        history.raster_regions.push_back(raster_history_detail::clipped(result.history_region, *l.planes[p].raster));
    // The companion capture has the original child DPI and owner origin.
    // Its constructor's mode survives60D840: live alpha-edit mode is not copied.
    writeback(*dest.raster, payload, l, dest.common.opacity_mode, budget);
    copy_all(working, *source.raster, budget);
    source.pixels_changed = dest.pixels_changed = true;
    result.performed = true;
    result.layer = index;
    result.source_plane = *current;
    result.destination_plane = *other;
    result.raster_items = history.raster_planes.size();
    return true;
}
}  // namespace
bool can_move_plane(const DocumentData& d, const RegionSelection& s) noexcept {
    if (s.state == SelectionLayerState::Cleared || d.current_layer < 0 ||
        std::size_t(d.current_layer) >= d.layers.size())
        return false;
    const auto& l = d.layers[std::size_t(d.current_layer)];
    return owner_family(l.family) && !l.opaque && l.current_plane >= 0 &&
           std::size_t(l.current_plane) < l.planes.size() && !l.planes[std::size_t(l.current_plane)].opaque &&
           l.planes[std::size_t(l.current_plane)].family != 0x10000001u;
}
MovePlaneOutcome Document::move_plane(std::stop_token stop) {
    MovePlaneOutcome outcome;
    prepare_selection_command("Move Plane", stop, [&](Document& staged, std::uint64_t& bytes, std::uint64_t& work) {
        outcome.floating_settled = staged.has_floating_selection();
        staged.finalize_floating(std::nullopt, "Floating selection", true);
        vector_indication_detail::clear_marks(staged.data, staged.vector_indication_active, bytes, work, stop);
        staged.vector_indication_active = false;
        modal_detail::data_charge(staged.data, bytes);
        auto prepared = staged.data;
        Budget budget{bytes, work, stop};
        BatchContentTarget history;
        const bool performed = prepare(prepared, staged.region_selection, outcome, history, budget);
        bytes = budget.bytes;
        work = budget.work;
        if (performed) {
            staged.publish_batch_content(std::move(prepared), std::span{&history, 1}, true, "Move Plane", stop);
            for (auto p : history.raster_planes)
                staged.data.layers[history.layer].planes[p].raster_modified = true;
        }
    });
    return outcome;
}
}  // namespace retas
