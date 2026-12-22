#include "retas/capacity.hpp"
#include "retas/file_workflow.hpp"
#include "retas/score.hpp"
#include "../document/selection/selection_raster.hpp"
#include "../canvas/raster/native_raster_copy.hpp"
#include <algorithm>
#include <cmath>
#include <set>
#include <limits>

namespace retas {
CloseSaveDecision CloseSavePolicy::decide(FileDocumentKind kind, bool modified, bool last_view,
                                          bool eligible) const noexcept {
    if (!modified || !last_view)
        return CloseSaveDecision::Accept;
    const auto enabled = kind == FileDocumentKind::Cel ? cel : kind == FileDocumentKind::Score ? score : chart;
    return enabled && eligible ? CloseSaveDecision::Save : CloseSaveDecision::Prompt;
}
bool prepare_score_close(ScoreDocument& document, const CloseSavePolicy& policy, bool last_view,
                         const std::function<CloseSaveResponse()>& prompt) {
    const auto path = document.path();
    std::error_code error;
    const bool eligible = !path.empty() && std::filesystem::exists(path, error) && !error;
    const auto decision = policy.decide(FileDocumentKind::Score, document.modified(), last_view, eligible);
    if (decision == CloseSaveDecision::Accept)
        return true;
    if (decision == CloseSaveDecision::Prompt) {
        const auto generation = document.state_generation();
        const auto response = prompt();
        if (document.state_generation() != generation || document.path() != path ||
            response == CloseSaveResponse::Cancel)
            return false;
        if (response == CloseSaveResponse::Discard)
            return true;
    }
    if (path.empty())
        return false;
    document.save(path);
    return !document.modified();
}
SavedRasterBindings saved_raster_bindings(const DocumentData& data, bool canonical) {
    SavedRasterBindings result;
    result.reserve(data.layers.size());
    for (std::size_t i = 0; i < data.layers.size(); ++i) {
        const auto& layer = data.layers[i];
        SavedLayerBinding binding{layer.common.runtime_identity, canonical ? int(i) + 1 : layer.common.field_14, {}};
        for (std::size_t j = 0; j < layer.planes.size(); ++j)
            binding.planes.push_back(
                {layer.planes[j].common.runtime_identity, canonical ? int(j) + 1 : layer.planes[j].common.field_14});
        result.push_back(std::move(binding));
    }
    return result;
}
namespace {
bool eligible(const Layer& layer) noexcept {
    // sub_60DBB0: selected, visible, not locked (the native lock value is 1).
    return layer.common.flags[2] && layer.common.flags[1] && layer.common.flags[0] != 1;
}
template <class T, class Key> const T* unique_match(const std::vector<T>& values, Key key, const auto& id) {
    const T* found = nullptr;
    for (const auto& value : values)
        if (id(value) == key) {
            if (found)
                throw std::invalid_argument("恢复文件包含重复的图层或平面标识。");
            found = &value;
        }
    return found;
}
}  // namespace
bool can_revert_raster_selection(const Document& document) noexcept {
    if (!document.modified() || !document.region_selection.active() || document.has_floating_selection() ||
        document.has_floating_transform() || document.has_frame_move() || document.has_vanishing_point_move())
        return false;
    for (const auto& layer : document.data.layers)
        if (eligible(layer) && !layer.opaque && (layer.family & 0x10000000u))
            for (const auto& plane : layer.planes)
                if (!plane.opaque && plane.raster)
                    return true;
    return false;
}
bool revert_raster_selection(Document& document, const DocumentData& disk, const SavedRasterBindings& bindings,
                             bool native) {
    if (!can_revert_raster_selection(document))
        return false;
    auto candidate = document.data;
    bool performed = false;
    std::uint64_t work{};
    for (auto& live : candidate.layers) {
        if (!eligible(live))
            continue;
        const auto* binding =
            unique_match(bindings, live.common.runtime_identity, [](const auto& b) { return b.identity; });
        if (!binding)
            continue;
        const Layer* source = nullptr;
        if (native)
            source = unique_match(disk.layers, binding->file_id, [](const Layer& l) { return l.common.field_14; });
        else {
            const auto i = binding->file_id - 1;
            if (i >= 0 && std::size_t(i) < disk.layers.size())
                source = &disk.layers[i];
        }
        if (!source)
            continue;
        if (live.opaque || source->opaque || live.family != source->family || !(live.family & 0x10000000u))
            throw std::invalid_argument("磁盘与当前图层的类型不兼容。");
        for (auto& plane : live.planes) {
            const auto* plane_binding =
                unique_match(binding->planes, plane.common.runtime_identity, [](const auto& b) { return b.identity; });
            if (!plane_binding)
                continue;
            const Plane* saved = nullptr;
            if (native)
                saved = unique_match(source->planes, plane_binding->file_id,
                                     [](const Plane& p) { return p.common.field_14; });
            else {
                const auto i = plane_binding->file_id - 1;
                if (i >= 0 && std::size_t(i) < source->planes.size())
                    saved = &source->planes[i];
            }
            if (!saved || !(saved->family & 0x10000000u))
                continue;
            if (plane.opaque || saved->opaque || plane.family != saved->family || !plane.raster || !saved->raster)
                throw std::invalid_argument("磁盘与当前平面的类型不兼容。");
            auto& target = *plane.raster;
            const auto& input = *saved->raster;
            if (!raster_stroke_surface_supported(target) || !raster_stroke_surface_supported(input))
                throw std::invalid_argument("恢复选区需要已解码的标准光栅。");
            const auto dpi = [](double value) {
                if (!std::isfinite(value) || value <= 0)
                    throw std::invalid_argument("无效的恢复分辨率。");
                return value;
            };
            const auto scaled = [](std::int64_t value, double ratio) {
                const auto n = std::trunc(value * ratio);
                if (!std::isfinite(n) || n < INT32_MIN || n > INT32_MAX)
                    throw std::invalid_argument("恢复坐标溢出。");
                return int(n);
            };
            const auto& selected = document.region_selection;
            const auto size = selection_carrier_size(selected, document.data.base.width(), document.data.base.height());
            if ((selected.state == SelectionLayerState::Mask ||
                 selected.state == SelectionLayerState::VectorIndicated) &&
                !selected.mask)
                throw std::invalid_argument("恢复选区缺少掩码。");
            bool owner_overlap = true;
            const auto rect = [&](const Layer& owner, double plane_dpi, bool clip_owner) {
                const auto ratio = dpi(plane_dpi) / dpi(owner.common.resolution);
                std::int64_t l = std::int64_t(selected.bounds.x) + selected.origin[0] - owner.common.x,
                             t = std::int64_t(selected.bounds.y) + selected.origin[1] - owner.common.y;
                auto r = l + selected.bounds.width, b = t + selected.bounds.height;
                if (clip_owner) {
                    l = std::max<std::int64_t>(0, l);
                    t = std::max<std::int64_t>(0, t);
                    r = std::min<std::int64_t>(owner.common.width, r);
                    b = std::min<std::int64_t>(owner.common.height, b);
                    owner_overlap = l < r && t < b;
                }
                return std::array<int, 4>{scaled(l, ratio), scaled(t, ratio), scaled(r, ratio), scaled(b, ratio)};
            };
            // 61F770 scales each rectangle edge; CommonCopy3 then uses pixel
            // offsets without resampling. AreaMask independently expands only
            // integer-upscaled selection cells (5E8700's lower-DPI no-write).
            const auto source_rect = rect(*source, saved->common.resolution, true),
                       target_rect = rect(live, plane.common.resolution, false);
            if (!owner_overlap)
                continue;
            performed = true;
            bool plane_changed = false;
            const auto mask_state = [&](const Layer& owner, const Raster& pixels, int x, int y) -> std::optional<bool> {
                const auto ratio = dpi(pixels.resolution) / dpi(document.data.base.dpi);
                if (ratio < 1)
                    return {};
                const auto factor = std::trunc(ratio);
                if (!std::isfinite(factor) || factor > INT32_MAX)
                    throw std::length_error("恢复掩码比例过大。");
                if (x >= std::trunc(pixels.width / factor) * factor || y >= std::trunc(pixels.height / factor) * factor)
                    return {};
                const auto mx = std::int64_t(std::floor(x / factor)) + owner.common.x - selected.origin[0],
                           my = std::int64_t(std::floor(y / factor)) + owner.common.y - selected.origin[1];
                if (mx < 0 || my < 0 || mx >= size[0] || my >= size[1])
                    return {};
                if (!selected.bounds.contains(int(mx), int(my)))
                    return {};
                return selected.mask ? selected.mask->test(int(mx), int(my)) : true;
            };
            // The original copies into a fresh same-depth offscreen first.
            // A partial Copy materializes complete tiles (24-bit background is
            // opaque white), including samples beyond the requested rectangle.
            Raster staged(input.width, input.height, input.depth, input.resolution);
            staged.color_order = input.color_order;
            if (source_rect == std::array<int, 4>{0, 0, input.width, input.height})
                staged = input;
            else {
                const int l = std::clamp(source_rect[0], 0, input.width),
                          t = std::clamp(source_rect[1], 0, input.height),
                          r = std::clamp(source_rect[2], l, input.width),
                          b = std::clamp(source_rect[3], t, input.height);
                const auto count = std::uint64_t(r - l) * (b - t);
                if (count > retas::capacity::counter - work)
                    throw std::length_error("恢复选区超过处理范围。");
                work += count;
                for (int y = t; y < b; ++y)
                    for (int x = l; x < r; ++x) {
                        const TileCoord tile{x / 256, y / 256};
                        if (input.depth == 32 && !input.tiles.contains(tile) && l <= tile.x * 256 &&
                            t <= tile.y * 256 && r >= tile.x * 256 + 256 && b >= tile.y * 256 + 256)
                            continue;
                        selection_detail::store_raw_pixel(staged, x, y, selection_detail::raw_pixel(input, x, y));
                    }
            }
            // Source AreaMask clears only visited zero bits in existing backing;
            // outside its physical carrier/domain the temporary stays unchanged.
            const auto optimize_tile = [](Raster& raster, TileCoord tile) {
                const int l = tile.x * 256, t = tile.y * 256, r = std::min(raster.width, l + 256),
                          b = std::min(raster.height, t + 256);
                bool empty = true;
                if (raster.depth == 2 && r - l == 256 && b - t == 256) {
                    for (auto byte : *raster.tiles.at(tile))
                        if (byte & 0xaa) {
                            empty = false;
                            break;
                        }
                } else
                    for (int y = t; y < b && empty; ++y)
                        for (int x = l; x < r; ++x)
                            if (raster.depth == 24 ? selection_detail::raw_pixel(raster, x, y) != 0
                                                   : !selection_detail::transparent(raster, x, y, false)) {
                                empty = false;
                                break;
                            }
                return empty;
            };
            std::vector<TileCoord> empty_tiles;
            for (const auto& [tile, bytes] : staged.tiles) {
                const int l = tile.x * 256, t = tile.y * 256, r = std::min(input.width, l + 256),
                          b = std::min(input.height, t + 256);
                const auto count = std::uint64_t(r - l) * (b - t);
                if (count > retas::capacity::counter - work)
                    throw std::length_error("恢复选区超过处理范围。");
                work += count;
                bool visited = false;
                for (int y = t; y < b; ++y)
                    for (int x = l; x < r; ++x) {
                        const auto bit = mask_state(*source, input, x, y);
                        visited |= bit.has_value();
                        if (bit && !*bit)
                            selection_detail::store_raw_pixel(staged, x, y, selection_detail::clear_word(input.depth));
                    }
                if (visited && optimize_tile(staged, tile))
                    empty_tiles.push_back(tile);
            }
            for (const auto& tile : empty_tiles)
                staged.tiles.erase(tile);
            // AreaMask's destination domain is independent of the copy ROI.
            const auto factor = std::trunc(dpi(target.resolution) / dpi(document.data.base.dpi));
            if (factor >= 1) {
                if (!std::isfinite(factor) || factor > INT32_MAX)
                    throw std::length_error("恢复掩码比例过大。");
                const auto clip = [&](std::int64_t n, int limit) {
                    const auto value = static_cast<long double>(n) * factor;
                    return int(std::clamp(value, 0.L, static_cast<long double>(limit)));
                };
                const auto l = std::int64_t(selected.bounds.x) + selected.origin[0] - live.common.x,
                           t = std::int64_t(selected.bounds.y) + selected.origin[1] - live.common.y;
                const int ml = clip(l, target.width), mt = clip(t, target.height),
                          mr = clip(l + selected.bounds.width, target.width),
                          mb = clip(t + selected.bounds.height, target.height);
                const auto count = std::uint64_t(std::max(0, mr - ml)) * std::max(0, mb - mt);
                if (count > retas::capacity::counter - work)
                    throw std::length_error("恢复选区超过处理范围。");
                work += count;
                std::set<TileCoord> visited;
                for (int y = mt; y < mb; ++y)
                    for (int x = ml; x < mr; ++x) {
                        const auto bit = mask_state(live, target, x, y);
                        const TileCoord tile{x / 256, y / 256};
                        if (!bit || !target.tiles.contains(tile))
                            continue;
                        visited.insert(tile);
                        if (!*bit)
                            continue;
                        const auto clear = selection_detail::clear_word(target.depth);
                        plane_changed |= clear != selection_detail::raw_pixel(target, x, y);
                        selection_detail::store_raw_pixel(target, x, y, clear);
                    }
                // Both native AreaMask passes optimize every visited backed
                // tile, including its pixels outside the selection ROI.
                for (auto tile : visited)
                    if (optimize_tile(target, tile)) {
                        target.tiles.erase(tile);
                        plane_changed = true;
                    }
            }
            const int left = std::clamp(target_rect[0], 0, target.width),
                      top = std::clamp(target_rect[1], 0, target.height),
                      right = std::clamp(target_rect[2], left, target.width),
                      bottom = std::clamp(target_rect[3], top, target.height);
            if (left >= right || top >= bottom) {
                if (plane_changed)
                    plane.pixels_changed = true;
                continue;
            }
            const auto count = std::uint64_t(right - left) * (bottom - top);
            if (count > retas::capacity::counter - work)
                throw std::length_error("恢复选区超过处理范围。");
            work += count;
            for (int y = top; y < bottom; ++y)
                for (int x = left; x < right; ++x) {
                    auto old = selection_detail::raw_pixel(target, x, y);
                    const auto ix = std::int64_t(source_rect[0]) + x - target_rect[0],
                               iy = std::int64_t(source_rect[1]) + y - target_rect[1];
                    const bool present = ix >= 0 && iy >= 0 && ix < staged.width && iy < staged.height &&
                                         staged.tiles.contains({int(ix) / 256, int(iy) / 256});
                    if (target.depth >= 32) {
                        if (present) {
                            auto sample = raster_stroke_surface_pixel(staged, int(ix), int(iy));
                            if (input.depth <= 8)
                                sample = {0, 0, 0, 0};
                            if (sample.a >> 8)
                                target.set_pixel(x, y,
                                                 raster_copy_detail::writeback_pixel(target.pixel(x, y), sample,
                                                                                     target.depth, false));
                        }
                    } else {
                        auto value = selection_detail::clear_word(target.depth);
                        if (present) {
                            if (input.depth == target.depth)
                                value = selection_detail::raw_pixel(staged, int(ix), int(iy));
                            else {
                                const auto p = raster_stroke_surface_pixel(staged, int(ix), int(iy));
                                const unsigned r = p.r >> 8, g = p.g >> 8, b = p.b >> 8, a = p.a >> 8,
                                               l = (r + 4 * g + 2 * b) / 7, k = ((255 - l) * (a + 1)) >> 8;
                                value = target.depth == 1    ? std::uint64_t(k > 127)
                                        : target.depth == 2  ? std::uint64_t(a <= 127  ? 0
                                                                             : l < 127 ? 3
                                                                                       : 2)
                                        : target.depth == 8  ? std::uint64_t(k)
                                        : target.depth == 16 ? std::uint64_t(a) | (std::uint64_t(l) << 8)
                                        : input.depth == 8
                                            ? std::uint64_t(255 - a) * 0x010101ull
                                            : std::uint64_t(b) | (std::uint64_t(g) << 8) | (std::uint64_t(r) << 16);
                            }
                        }
                        value = raster_copy_detail::low_copy_pixel(value, selection_detail::raw_pixel(target, x, y),
                                                                   target.depth);
                        selection_detail::store_raw_pixel(target, x, y, value);
                    }
                    plane_changed |= old != selection_detail::raw_pixel(target, x, y);
                }
            if (plane_changed)
                plane.pixels_changed = true;
        }
    }
    if (!performed)
        return false;
    document.transact(
        "恢复已保存选区", [&](DocumentData& data) { data = std::move(candidate); }, HistorySelection::PreserveCurrent);
    return true;
}
}  // namespace retas
