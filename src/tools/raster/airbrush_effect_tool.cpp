#include "retas/capacity.hpp"
#include "retas/airbrush_effect_tool.hpp"
#include "retas/fill.hpp"
#include "retas/numeric.hpp"
#include "retas/selection_wand.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace retas {
namespace {
struct Cancelled {};
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw Cancelled{};
}
int truncate(double value) {
    if (!std::isfinite(value) || value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max())
        throw std::invalid_argument("ABEF coordinate exceeds the integer domain");
    return int(value);  // __ftol2, not rtDouble2Int, at capture and finalization.
}
int margin_pixels(const Length& length, double dpi) {
    using numeric_detail::binary64;
    if (length.unit == 4)
        return 0;
    if (!std::isfinite(length.value))
        throw std::invalid_argument("Invalid ABEF page boundary");
    double value{};
    switch (length.unit) {
    case 0:
        if (!std::isfinite(length.reference) || length.reference <= 0)
            throw std::invalid_argument("Invalid ABEF page reference");
        value = binary64(binary64(length.value / length.reference) * dpi);
        break;
    case 1:
        value = binary64(binary64(dpi * length.value) * 0.3937007874015748);
        break;
    case 2:
        value = binary64(binary64(dpi * length.value) * 0.03937007874015748);
        break;
    case 3:
        value = binary64(dpi * length.value);
        break;
    case 5:
        value = binary64(binary64(dpi * length.value) * 0.01388888888888889);
        break;
    case 6:
        value = binary64(binary64(dpi * length.value) * 0.00984251968503937);
        break;
    default:
        throw std::invalid_argument("Unsupported ABEF page boundary unit");
    }
    const auto rounded = legacy_rt_double_to_int(value);
    if (!rounded)
        throw std::invalid_argument("ABEF page boundary overflow");
    return *rounded;
}
Rect seed_work(const DocumentData& data, const Raster& source, int x, int y) {
    const auto& owner = data.layers[std::size_t(data.current_layer)].common;
    const auto dpi = data.base.dpi;
    const std::int64_t left = std::int64_t(margin_pixels(data.base.lengths[6], dpi)) - owner.x;
    const std::int64_t top = std::int64_t(margin_pixels(data.base.lengths[7], dpi)) - owner.y;
    const std::int64_t right = std::int64_t(data.base.width()) - margin_pixels(data.base.lengths[8], dpi) - owner.x;
    const std::int64_t bottom = std::int64_t(data.base.height()) - margin_pixels(data.base.lengths[9], dpi) - owner.y;
    if (x < left || x >= right || y < top || y >= bottom)
        return {0, 0, source.width, source.height};
    const int l = int(std::clamp<std::int64_t>(left, 0, source.width));
    const int t = int(std::clamp<std::int64_t>(top, 0, source.height));
    const int r = int(std::clamp<std::int64_t>(right, 0, source.width));
    const int b = int(std::clamp<std::int64_t>(bottom, 0, source.height));
    return {l, t, r - l, b - t};
}
Rect united(Rect a, Rect b) {
    if (a.width <= 0 || a.height <= 0)
        return b;
    if (b.width <= 0 || b.height <= 0)
        return a;
    const int x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, std::max(a.x + a.width, b.x + b.width) - x, std::max(a.y + a.height, b.y + b.height) - y};
}
bool same_common(const CommonElement& a, const CommonElement& b) noexcept {
    return a.width == b.width && a.height == b.height && a.depth == b.depth && a.resolution == b.resolution &&
           a.flags == b.flags && a.x == b.x && a.y == b.y && a.position == b.position && a.opacity == b.opacity &&
           a.opacity_mode == b.opacity_mode;
}
int effective_size(const AirbrushEffectSettings& settings, bool metric, double scale) {
    if (!metric)
        return settings.effect_size_px;
    if (!std::isfinite(settings.effect_size_mm) || settings.effect_size_mm < 0)
        throw std::invalid_argument("Invalid ABEF physical size");
    using numeric_detail::binary64;
    const auto radius =
        legacy_rt_double_to_int(binary64(binary64(settings.effect_size_mm * scale) * 0.03937007874015748));
    if (!radius)
        throw std::invalid_argument("ABEF physical size exceeds the pixel domain");
    return *radius;
}
Rect damage(Rect q, const CommonElement& owner) {
    const auto x = std::int64_t(q.x) + owner.x, y = std::int64_t(q.y) + owner.y;
    if (x < std::numeric_limits<int>::min() || x > std::numeric_limits<int>::max() ||
        y < std::numeric_limits<int>::min() || y > std::numeric_limits<int>::max() ||
        x + q.width + 1 > std::numeric_limits<int>::max() || y + q.height + 1 > std::numeric_limits<int>::max())
        throw std::invalid_argument("ABEF document damage exceeds the integer domain");
    return {int(x), int(y), q.width + 1, q.height + 1};
}
}  // namespace

AirbrushEffectResult apply_airbrush_effect_points(DocumentData& data, std::span<const AirbrushEffectSamplePair> samples,
                                                  int radius, const std::optional<RasterSelection>& selection,
                                                  std::stop_token stop) {
    AirbrushEffectResult result;
    try {
        if (!can_apply_airbrush_effect(data))
            throw std::invalid_argument("ABEF requires a marked visible normal same-DPI 32/64-bit raster");
        if (radius < 0 || radius == std::numeric_limits<int>::max())
            throw std::invalid_argument("Invalid ABEF pixel size");
        const auto& source = *data.active_plane()->raster;
        if (source.depth == 32)
            for (const auto& sample : samples) {
                const auto& color = sample.color;
                if (color.r % 257 || color.g % 257 || color.b % 257 || color.a % 257)
                    throw std::invalid_argument("ABEF 32-bit captured colors require canonical byte-expanded lanes");
            }
        result.handled = true;
        poll(stop);
        if (!radius || samples.size() < 2)
            return result;
        if (samples.size() > retas::capacity::count)
            throw std::invalid_argument("ABEF sample count overflow");
        if (std::uint64_t(source.width) * source.height > retas::capacity::pixels)
            throw std::invalid_argument("ABEF seeded surface size overflow");
        auto mask = std::make_shared<BinaryMask>(source.width, source.height);
        Rect q;
        std::size_t visits{};
        for (const auto& sample : samples) {
            poll(stop);
            const int x = truncate(sample.point.x), y = truncate(sample.point.y);
            if (!source.contains(x, y) || mask->test(x, y))
                continue;
            // sub_5E2040 pushes literal zero for both close-gap and margin.
            // The ordinary normal family has no aligned reference surface.
            const auto solved = selection_wand_detail::solve_surface(source, nullptr, seed_work(data, source, x, y),
                                                                     {double(x), double(y)}, 1, 0, 0, stop);
            if (solved.cancelled)
                throw Cancelled{};
            if (!solved.handled)
                throw std::runtime_error(solved.error);
            if (!solved.solved)
                continue;
            q = united(q, solved.bounds);
            for (int yy = solved.bounds.y; yy < solved.bounds.y + solved.bounds.height; ++yy)
                for (int xx = solved.bounds.x; xx < solved.bounds.x + solved.bounds.width; ++xx) {
                    if (((++visits) & 2047u) == 0)
                        poll(stop);
                    if (solved.mask->test(xx, yy))
                        mask->set(xx, yy);
                }
        }
        if (q.width <= 0 || q.height <= 0)
            return result;
        // CAreaMaskOp follows the solve; holes do not become flood barriers.
        if (selection) {
            for (int y = q.y; y < q.y + q.height; ++y)
                for (int x = q.x; x < q.x + q.width; ++x) {
                    if (((++visits) & 2047u) == 0)
                        poll(stop);
                    if (!selection->contains(x, y))
                        mask->set(x, y, false);
                }
            q = mask->extent(q);
            if (q.width <= 0 || q.height <= 0)
                return result;
        }
        // Point-list op +0x54 is supplied color count, not unique pixel count.
        // The fast map matches only the ordered explicit Color64 classes.
        // The >250 direct scratch fallback instead uses every solved bit.
        if (samples.size() <= 250) {
            for (int y = q.y; y < q.y + q.height; ++y)
                for (int x = q.x; x < q.x + q.width; ++x) {
                    if (((++visits) & 2047u) == 0)
                        poll(stop);
                    if (mask->test(x, y)) {
                        const auto value = source.pixel(x, y);
                        if (std::none_of(samples.begin(), samples.end(),
                                         [&](const auto& s) { return value == s.color; }))
                            mask->set(x, y, false);
                    }
                }
        }
        RegionSelection temporary{SelectionLayerState::Mask, q, {}, std::move(mask), {source.width, source.height}};
        const auto coverage = project_selection(temporary, {}, source.width, source.height);
        AirbrushEffectSettings settings;
        settings.effect_size_px = radius;
        auto candidate = data;
        result = apply_airbrush_effect(candidate, settings, false, q, coverage, stop);
        if (result.performed) {
            result.dirty = q;
            poll(stop);
            static_assert(std::is_nothrow_swappable_v<DocumentData>);
            std::swap(data, candidate);
        }
    } catch (const Cancelled&) {
        result = {};
        result.handled = true;
        result.cancelled = true;
    } catch (const std::exception& e) {
        result = {};
        result.error = e.what();
    }
    return result;
}

AirbrushEffectToolSession::AirbrushEffectToolSession(Document& document, AirbrushEffectSettings settings, bool metric)
    : document_(&document), target_(document.data.active_plane()), captured_(document.data),
      selection_(document.region_selection), settings_(settings), metric_(metric),
      generation_(document.state_generation()), selection_generation_(document.region_selection_generation()) {
    if (document.has_floating_selection() || !can_apply_airbrush_effect(document.data))
        throw std::invalid_argument("ABEF requires a settled marked visible normal same-DPI 32/64-bit raster");
}
bool AirbrushEffectToolSession::current() const noexcept {
    if (!document_ || document_->state_generation() != generation_ ||
        document_->region_selection_generation() != selection_generation_ || document_->has_floating_selection() ||
        document_->region_selection != selection_ || document_->data.current_layer != captured_.current_layer ||
        document_->data.layers.size() != captured_.layers.size() || document_->data.active_plane() != target_ ||
        !can_apply_airbrush_effect(document_->data))
        return false;
    const auto& now = document_->data.layers[std::size_t(captured_.current_layer)];
    const auto& old = captured_.layers[std::size_t(captured_.current_layer)];
    const auto& raster = *target_->raster;
    const auto& before = *captured_.active_plane()->raster;
    return now.current_plane == old.current_plane && now.planes.size() == old.planes.size() &&
           same_common(now.common, old.common) && same_common(target_->common, captured_.active_plane()->common) &&
           raster.tiles == before.tiles && document_->data.base.dpi == captured_.base.dpi &&
           document_->data.base.lengths == captured_.base.lengths;
}
void AirbrushEffectToolSession::cancel() noexcept {
    std::vector<AirbrushEffectSamplePair>{}.swap(samples_);
    terminal_ = true;
    document_ = nullptr;
    target_ = nullptr;
    static_assert(std::is_nothrow_move_assignable_v<DocumentData>);
    captured_ = DocumentData{};
    selection_ = {};
}
AirbrushEffectToolResult AirbrushEffectToolSession::reject(const char* message, bool stale) {
    cancel();
    AirbrushEffectToolResult result;
    result.stale = stale;
    result.error = message;
    return result;
}
AirbrushEffectToolResult AirbrushEffectToolSession::append(Point point, std::stop_token stop) {
    try {
        if (terminal_)
            return reject("ABEF session has ended");
        if (!current())
            return reject("ABEF captured target or document state changed", true);
        poll(stop);
        const auto& owner = captured_.layers[std::size_t(captured_.current_layer)].common;
        const int x = truncate(point.x - owner.x), y = truncate(point.y - owner.y);
        AirbrushEffectToolResult result;
        result.handled = true;
        const auto& source = *captured_.active_plane()->raster;
        if (!source.contains(x, y))
            return result;
        if (samples_.size() >= retas::capacity::count)
            return reject("ABEF sample count overflow");
        const AirbrushEffectSamplePair pair{point, source.pixel(x, y)};
        samples_.push_back(pair);
        result.accepted = true;
        return result;
    } catch (const Cancelled&) {
        cancel();
        AirbrushEffectToolResult result;
        result.handled = true;
        result.cancelled = true;
        return result;
    } catch (const std::exception& e) {
        cancel();
        AirbrushEffectToolResult result;
        result.error = e.what();
        return result;
    }
}
AirbrushEffectToolResult AirbrushEffectToolSession::move(Point, std::stop_token stop) {
    if (terminal_)
        return reject("ABEF session has ended");
    if (!current())
        return reject("ABEF captured target or document state changed", true);
    AirbrushEffectToolResult result;
    result.handled = true;
    if (stop.stop_requested()) {
        cancel();
        result.cancelled = true;
    }
    return result;
}
AirbrushEffectToolResult AirbrushEffectToolSession::remove_last() {
    if (terminal_)
        return reject("ABEF session has ended");
    if (!current())
        return reject("ABEF captured target or document state changed", true);
    AirbrushEffectToolResult result;
    result.handled = true;
    if (samples_.size() <= 1) {
        cancel();
        result.cancelled = true;
    } else
        samples_.pop_back();
    return result;
}
AirbrushEffectToolResult AirbrushEffectToolSession::nudge(Point delta) {
    try {
        if (terminal_)
            return reject("ABEF session has ended");
        if (!current())
            return reject("ABEF captured target or document state changed", true);
        const auto& owner = captured_.layers[std::size_t(captured_.current_layer)].common;
        if (!std::isfinite(delta.x) || !std::isfinite(delta.y))
            throw std::invalid_argument("Invalid ABEF nudge");
        // Validate every resulting coordinate before the allocation-free move.
        for (const auto& pair : samples_) {
            (void)truncate(pair.point.x + delta.x - owner.x);
            (void)truncate(pair.point.y + delta.y - owner.y);
        }
        for (auto& pair : samples_) {
            pair.point.x += delta.x;
            pair.point.y += delta.y;
        }
        AirbrushEffectToolResult result;
        result.handled = true;
        return result;
    } catch (const std::exception& e) {
        cancel();
        AirbrushEffectToolResult result;
        result.error = e.what();
        return result;
    }
}
AirbrushEffectToolResult AirbrushEffectToolSession::finish(AirbrushEffectSettings settings, bool metric,
                                                           std::stop_token stop) {
    settings_ = settings;
    metric_ = metric;
    return finish(stop);
}
AirbrushEffectToolResult AirbrushEffectToolSession::finish(std::stop_token stop) {
    // Every terminal path, including allocation/history exceptions, releases
    // captured state and paired transient overlays. Publication is one swap.
    struct Cleanup {
        AirbrushEffectToolSession& session;
        ~Cleanup() { session.cancel(); }
    } cleanup{*this};
    AirbrushEffectToolResult result;
    try {
        if (terminal_)
            return reject("ABEF session has ended");
        if (!current())
            return reject("ABEF captured target or document state changed", true);
        result.handled = true;
        poll(stop);
        const auto& owner = captured_.layers[std::size_t(captured_.current_layer)].common;
        const int radius = effective_size(settings_, metric_, owner.resolution);
        if (radius < 0 || radius == std::numeric_limits<int>::max())
            throw std::invalid_argument("Invalid ABEF pixel size");
        if (!radius || samples_.size() < 2)
            return result;
        std::vector<AirbrushEffectSamplePair> local = samples_;
        for (auto& pair : local) {
            pair.point.x = truncate(pair.point.x - owner.x);
            pair.point.y = truncate(pair.point.y - owner.y);
        }
        // Active state 1 bypasses CAreaMaskOp, just like cleared state 0.
        const auto selection =
            selection_.state == SelectionLayerState::Cleared || selection_.state == SelectionLayerState::FullPlane
                ? std::optional<RasterSelection>{}
                : project_selection(selection_, {owner.x, owner.y}, target_->raster->width, target_->raster->height);
        auto staged = *document_;
        auto before = staged.data;
        static_cast<AirbrushEffectResult&>(result) =
            apply_airbrush_effect_points(staged.data, local, radius, selection, stop);
        if (!result.performed)
            return result;
        result.document_damage = damage(result.dirty, owner);
        staged.commit(std::move(before), "Airbrush Effect", HistorySelection::PreserveCurrent);
        poll(stop);
        if (!current())
            return reject("ABEF captured target changed before publication", true);
        static_assert(std::is_nothrow_swappable_v<Document>);
        std::swap(*document_, staged);
    } catch (const Cancelled&) {
        result = {};
        result.handled = true;
        result.cancelled = true;
    } catch (const std::exception& e) {
        result = {};
        result.error = e.what();
    }
    return result;
}
}  // namespace retas
