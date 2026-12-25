#include "retas/capacity.hpp"
#include "../../canvas/selection_mix.hpp"
#include "retas/raster_stroke_session.hpp"
#include "retas/numeric.hpp"
#include "retas/eraser_pixels.hpp"
#include "raster_stroke_pixels_internal.hpp"
#include "retas/vector_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <type_traits>

namespace retas {
namespace {
Point grid_point(Point point, bool subpixel = false) {
    constexpr double coordinate_limit = retas::capacity::extent;
    if (!std::isfinite(point.x) || !std::isfinite(point.y) || std::abs(point.x) > coordinate_limit ||
        std::abs(point.y) > coordinate_limit)
        throw std::invalid_argument("Stroke point is outside the supported coordinate domain");
    if (subpixel)
        return {std::floor(point.x * 16) / 16, std::floor(point.y * 16) / 16};
    const auto x = legacy_rt_double_to_int(point.x), y = legacy_rt_double_to_int(point.y);
    if (!x || !y)
        throw std::invalid_argument("Invalid stroke point");
    return {double(*x), double(*y)};
}
Rect union_rect(Rect a, Rect b) {
    if (a.width <= 0 || a.height <= 0)
        return b;
    if (b.width <= 0 || b.height <= 0)
        return a;
    const auto right = std::max(std::int64_t(a.x) + a.width, std::int64_t(b.x) + b.width);
    const auto bottom = std::max(std::int64_t(a.y) + a.height, std::int64_t(b.y) + b.height);
    const auto x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, int(right - x), int(bottom - y)};
}
float binary32(float value) {
    volatile float stored = value;
    return stored;
}
}  // namespace

RasterStrokeSession::RasterStrokeSession(Raster source, RasterStrokeRuntime runtime, Pixel color,
                                         std::optional<RasterSelection> selection, RasterStrokeSink sink,
                                         std::optional<Pixel> writeback_color,
                                         std::optional<RasterStrokeConstraints> constraints)
    : source_(std::move(source)), scratch_(source_),
      coverage_(runtime.surface_width ? runtime.surface_width : source_.width,
                runtime.surface_height ? runtime.surface_height : source_.height, 8,
                runtime.surface_dpi ? runtime.surface_dpi : source_.resolution),
      runtime_(runtime), color_(color), writeback_color_(writeback_color.value_or(color)), sink_(sink),
      selection_(std::move(selection)) {
    if (!raster_stroke_surface_supported(source_))
        throw std::invalid_argument("Stroke session requires a canonical raster");
    if (runtime_.selection_pitch < 1 ||
        (runtime_.selection_pitch != 1 &&
         (runtime_.pencil_line_target || (sink_ == RasterStrokeSink::Eraser && runtime_.operation_mode != 2))))
        throw std::invalid_argument("Unsupported stroke selection grid");
    if (selection_)
        selection_ = selection_->frozen();
    constraints_ = std::move(constraints);
    if (source_.width <= 0 || source_.height <= 0 || source_.width > retas::capacity::extent ||
        source_.height > retas::capacity::extent ||
        std::int64_t(source_.width) * source_.height > retas::capacity::pixels || !std::isfinite(source_.resolution) ||
        source_.resolution <= 0)
        throw std::invalid_argument("Stroke source dimensions exceed the raster domain");
    for (const auto& [key, tile] : source_.tiles)
        if (key.x < 0 || key.y < 0 || std::int64_t(key.x) * 256 >= source_.width ||
            std::int64_t(key.y) * 256 >= source_.height || !tile || tile->size() != source_.tile_bytes())
            throw std::invalid_argument("Malformed stroke source tile");
    if ((runtime_.operation_mode != 2 && runtime_.operation_mode != 1 &&
         !(runtime_.operation_mode == 0 && (runtime_.pencil_line_target || sink_ == RasterStrokeSink::Eraser))) ||
        runtime_.target_flags > 3 || (runtime_.target_flags && (!constraints_ || runtime_.operation_mode == 2)))
        throw std::invalid_argument("Flagged stroke requires captured constraints and a material operation");
    if (runtime_.sampling_enabled && (runtime_.sampling_level < 1 || runtime_.sampling_level > 20))
        throw std::invalid_argument("Stroke sampling level must be in1..20");
    if (!std::isfinite(runtime_.copy_scale) || runtime_.copy_scale <= 0 || runtime_.view_scale_fixed <= 0)
        throw std::invalid_argument("Invalid stroke coordinate mapping");
    if (!std::isfinite(runtime_.radius_pixels) || runtime_.radius_pixels < 0 ||
        2 * runtime_.radius_pixels >= INT32_MAX || !std::isfinite(runtime_.spacing_factor) ||
        runtime_.spacing_factor < 0 || runtime_.hardness < 0 || runtime_.hardness > 100 || runtime_.fade_step < 0)
        throw std::invalid_argument("Invalid stroke session geometry");
    if (sink_ == RasterStrokeSink::Eraser) {
        if (runtime_.circle_antialias || runtime_.subpixel_coordinates || runtime_.hardness != 100 ||
            runtime_.fade_step || runtime_.stationary_repeat || runtime_.pressure_on_opacity ||
            (runtime_.terminal != RasterStrokeTerminal::Base && runtime_.terminal != RasterStrokeTerminal::AlphaCopy) ||
            runtime_.writeback != RasterStrokeWriteback::Base || runtime_.writeback_mode_raw != 0 ||
            (runtime_.pattern != RasterStrokePattern::Circle && runtime_.pattern != RasterStrokePattern::Square))
            throw std::invalid_argument(
                "Eraser sink requires hard integer geometry and Base mode without opacity pressure, fade or repeat");
    } else if (sink_ == RasterStrokeSink::Color) {
        (void)raster_stroke_mix_pixel({}, color_, source_.depth == 64 ? 64 : 32, runtime_.terminal, 0);
    } else
        throw std::invalid_argument("Unsupported raster stroke sink");
}

// Keep the unmasked accumulation for the next packet. Both preview and
// commit see the same interpolation, including a retracting sampled tail.
bool RasterStrokeSession::publish_stroke(Raster&& raw, const RasterStrokeSessionResult& result) {
    bool changed = changed_;
    if (result.changed && selection_ && selection_->fractional() && source_.can_edit()) {
        Raster preview = selected_result_ ? *selected_result_ : source_;
        canvas::resolve_selection(preview, source_, raw, result.dirty,
                                  [&](int x, int y) { return selection_->coverage(x, y); });
        changed = stroke_differs(source_, preview, result.dirty);
        selected_result_ = std::move(preview);
    } else if (result.changed)
        changed = stroke_differs(source_, raw, result.dirty);
    scratch_ = std::move(raw);
    return changed;
}

RasterStrokePixelResult RasterStrokeSession::composite(Raster& target, const Raster& coverage, Rect coverage_dirty,
                                                       std::stop_token stop, const Raster* previous_mask) const {
    auto color = sink_ == RasterStrokeSink::Eraser ? Pixel::rgba8(0, 0, 0) : writeback_color_;
    if (runtime_.writeback_mode_raw == 0 && color.a)
        color.a = 65535;
    const auto terminal = runtime_.writeback_mode_raw == 0   ? runtime_.terminal
                          : runtime_.writeback_mode_raw == 1 ? runtime_.terminal
                                                             : RasterStrokeTerminal::Base;
    const auto edge = [&](std::int64_t v) {
        const auto n = std::trunc(double(v) * runtime_.copy_scale);
        if (n < INT32_MIN || n > INT32_MAX)
            throw std::invalid_argument("Stroke copy rectangle exceeds int32");
        return int(n);
    };
    const int left = edge(coverage_dirty.x), top = edge(coverage_dirty.y),
              right = edge(std::int64_t(coverage_dirty.x) + coverage_dirty.width),
              bottom = edge(std::int64_t(coverage_dirty.y) + coverage_dirty.height);
    if (std::int64_t(right) - left > INT32_MAX || std::int64_t(bottom) - top > INT32_MAX)
        throw std::invalid_argument("Stroke copy extent exceeds int32");
    return runtime_.pencil_line_target && runtime_.terminal != RasterStrokeTerminal::AlphaCopy
               ? transfer_pencil_line(target, coverage, writeback_color_, coverage_dirty, stop)
               : transfer_raster_stroke_pixels(target, coverage, color, terminal,
                                               {left, top, right - left, bottom - top}, stop,
                                               previous_mask ? &source_ : nullptr, previous_mask);
}

RasterStrokeSessionResult RasterStrokeSession::begin(Point point, double pressure, std::stop_token stop) {
    RasterStrokeSessionResult result;
    try {
        if (state_ != State::Idle)
            throw std::logic_error("Stroke session has already begun");
        const auto first = grid_point(point, runtime_.subpixel_coordinates);
        const auto value = float(raster_stroke_sample_strength(runtime_, RasterStrokeEvent::Begin, pressure));
        if (stop.stop_requested()) {
            result.cancelled = true;
            return result;
        }
        const double rx = std::trunc(point.x * runtime_.copy_scale), ry = std::trunc(point.y * runtime_.copy_scale);
        if (rx < INT32_MIN || rx > INT32_MAX || ry < INT32_MIN || ry > INT32_MAX)
            throw std::invalid_argument("Stroke initial color coordinate exceeds int32");
        reference_color_ = raster_stroke_surface_pixel(source_, int(rx), int(ry));
        if (runtime_.operation_mode != 2)
            sampled_inputs_.push_back({point, value});
        progress_.previous = first;
        raw_previous_ = point;
        progress_.previous_strength = value;
        progress_.input_samples = 1;
        state_ = State::Active;
    } catch (const std::exception& error) {
        result.handled = false;
        result.error = error.what();
    }
    return result;
}

RasterStrokeSessionResult RasterStrokeSession::advance(Point point, double pressure, RasterStrokeEvent event,
                                                       std::stop_token stop, bool repeat, double repeat_ms,
                                                       bool material_pair) {
    RasterStrokeSessionResult result;
    try {
        if (state_ != State::Active)
            throw std::logic_error("Stroke session is not active");
        const auto raw_point = point;
        point = grid_point(point, runtime_.subpixel_coordinates);
        const auto value = float(raster_stroke_sample_strength(runtime_, event, pressure));
        if (stop.stop_requested()) {
            result.cancelled = true;
            return result;
        }
        if (runtime_.operation_mode != 2) {
            auto sampled = advance_sampled(raw_point, pressure, event, stop);
            if (repeat && sampled.handled && !sampled.cancelled)
                progress_.last_repeat_ms = repeat_ms;
            return sampled;
        }
        // 5379A0 walks raw model coordinates when style+4 is nonzero;
        // 536DD0 binds16 raw units/pixel for the native temporary surface.
        // Distance, pressure increments and spacing all use that same lattice.
        const double lattice = runtime_.subpixel_coordinates ? 16 : 1;
        const Point from{progress_.previous.x * lattice, progress_.previous.y * lattice};
        const Point to{point.x * lattice, point.y * lattice};
        if (std::abs(to.x - from.x) > INT32_MAX || std::abs(to.y - from.y) > INT32_MAX)
            throw std::invalid_argument("Stroke delta is not representable on the selected lattice");
        const int dx = int(std::abs(to.x - from.x)), dy = int(std::abs(to.y - from.y));
        // Color's direct-mode move rejects duplicate coordinates before
        // updating pressure. ERAS 53B340 instead finalizes every input pair
        // through 542E80 mode2, including same-point moves, then reseeds.
        if (sink_ == RasterStrokeSink::Color && !dx && !dy && event == RasterStrokeEvent::Move && !repeat &&
            !material_pair) {
            raw_previous_ = raw_point;
            return result;
        }
        auto candidate = progress_;
        // Only the private, provisional sampled renderer can relinquish
        // its mask. The outer session still owns rollback on any failure.
        Raster staged = sink_ == RasterStrokeSink::Color
                            ? (coverage_only_ ? std::move(coverage_) : coverage_)
                            : Raster(coverage_.width, coverage_.height, 8, coverage_.resolution);
        if (sink_ == RasterStrokeSink::Eraser) {
            // ERAS finalizes/transfers/clears/reseeds its temporary operation on
            // each input pair. A fresh renderer does not carry Brush spacing
            // or material count across those pairs; previous sample is retained.
            candidate.cumulative_distance = 0;
            candidate.last_dab_distance = 0;
            candidate.material_dabs = 0;
        }
        const bool x_major = dx >= dy;
        const int major = x_major ? dx : dy, minor = x_major ? dy : dx;
        // Include the largest possible hardness expansion and both clipped edges.
        const auto extent = 2 * runtime_.radius_pixels * 1.75 + 3;
        const auto footprint = std::uint64_t(std::min<double>(coverage_.width, extent)) *
                               std::uint64_t(std::min<double>(coverage_.height, extent));
        std::uint64_t pixel_visits = 0;
        const int sx = to.x > from.x ? 1 : -1, sy = to.y > from.y ? 1 : -1;
        int x = int(from.x), y = int(from.y);
        std::int64_t error = -major;
        float sample = candidate.previous_strength;
        const auto delta = major ? binary32(binary32(value - sample) / float(major)) : 0.0f;
        // sub_5379A0 511512–511588 initializes fade before its stationary
        // count reset. A repeat retains the prior fade seed and distance state.
        const bool fade_seed_blocked = runtime_.fade_step > 0 && !candidate.material_dabs && sample <= 0.01;
        if (runtime_.fade_step > 0 && !candidate.material_dabs && !fade_seed_blocked && !candidate.fade_exhausted)
            candidate.fade_initial_strength = runtime_.pressure_on_opacity ? sample : 1.0;
        if (repeat && runtime_.interval > 0 && !candidate.fade_exhausted)
            candidate.material_dabs = 0;
        for (int step = 0; step <= major && !candidate.fade_exhausted && !fade_seed_blocked; ++step) {
            if (stop.stop_requested()) {
                result.cancelled = true;
                result.changed = false;
                result.dirty = {};
                result.dabs_emitted = 0;
                return result;
            }
            // sub_5379A0, fixed ASM 511715–512035: radius/spacing candidate
            // precedes distance quantization; distance remains Euclidean even
            // though centers and value increments follow the major-axis grid.
            const auto distance = numeric_detail::binary64(candidate.cumulative_distance +
                                                           std::hypot(double(x) - from.x, double(y) - from.y));
            const auto since =
                legacy_rt_double_to_int(numeric_detail::binary64(distance - candidate.last_dab_distance));
            if (!since)
                throw std::invalid_argument("Stroke spacing distance overflow");
            auto dab = raster_stroke_dab(runtime_, std::clamp(double(sample), 0.0, 1.0));
            const double spacing = runtime_.subpixel_coordinates
                                       ? std::max(lattice, runtime_.interval > 0 ? dab.spacing_pixels * lattice : 0)
                                       : dab.spacing_pixels;
            if (!candidate.material_dabs || double(*since) >= spacing) {
                // Raw16 interpolation steps do not all emit a dab. Charge
                // only emitted footprints so spacing can bound actual work.
                if (footprint > retas::capacity::counter - pixel_visits)
                    throw std::length_error("Stroke event exceeds representable size pixel visits");
                pixel_visits += footprint;
                // renderer +0x178/+0x184/+0x1A8/+0x1AC, ASM 511869–511892:
                // positive FadeStep replaces opacity pressure by the saved
                // seed minus seed/step * already-emitted count (first is full).
                if (runtime_.fade_step > 0)
                    dab.strength = std::clamp(
                        numeric_detail::binary64(
                            candidate.fade_initial_strength -
                            numeric_detail::binary64(
                                numeric_detail::binary64(candidate.fade_initial_strength / runtime_.fade_step) *
                                double(candidate.material_dabs))),
                        0.0, 1.0);
                const RasterStrokeReferenceMask reference{source_, reference_color_, runtime_.mask_alpha_only,
                                                          runtime_.mask_white_key,
                                                          source_.resolution / coverage_.resolution};
                const auto output = stroke_coverage_pixels(staged, {double(x) / lattice, double(y) / lattice}, dab,
                                                           selection_, runtime_.selection_pitch, stop,
                                                           runtime_.mask_enabled ? &reference : nullptr);
                if (output.cancelled) {
                    result.cancelled = true;
                    result.changed = false;
                    result.dirty = {};
                    result.dabs_emitted = 0;
                    return result;
                }
                if (!output.handled)
                    throw std::runtime_error(output.error);
                result.changed |= output.changed;
                result.dirty = union_rect(result.dirty, output.dirty);
                ++result.dabs_emitted;
                ++candidate.dabs_emitted;
                ++candidate.material_dabs;
                candidate.last_dab_distance = distance;
                if (runtime_.fade_step > 0 && candidate.material_dabs >= std::uint64_t(runtime_.fade_step))
                    candidate.fade_exhausted = true;
            }
            if (step == major)
                break;
            if (x_major)
                x += sx;
            else
                y += sy;
            error += 2LL * minor;
            if (error >= 0) {
                error -= 2LL * major;
                if (x_major)
                    y += sy;
                else
                    x += sx;
            }
            sample = binary32(sample + delta);
        }
        if (!fade_seed_blocked && !progress_.fade_exhausted)
            candidate.cumulative_distance =
                numeric_detail::binary64(candidate.cumulative_distance + std::hypot(to.x - from.x, to.y - from.y));
        candidate.previous = point;
        candidate.previous_strength = value;
        ++candidate.input_samples;
        if (repeat)
            candidate.last_repeat_ms = repeat_ms;
        if (stop.stop_requested()) {
            result.cancelled = true;
            result.changed = false;
            result.dirty = {};
            result.dabs_emitted = 0;
            return result;
        }
        if (coverage_only_) {
            coverage_ = std::move(staged);
            coverage_dirty_ = union_rect(coverage_dirty_, result.dirty);
            progress_ = candidate;
            raw_previous_ = raw_point;
            return result;
        }
        Rect coverage_dirty = coverage_dirty_;
        Raster coverage = coverage_;
        if (sink_ == RasterStrokeSink::Color || runtime_.terminal == RasterStrokeTerminal::AlphaCopy) {
            coverage_dirty =
                sink_ == RasterStrokeSink::Color ? union_rect(coverage_dirty_, result.dirty) : result.dirty;
            coverage = std::move(staged);
            // Coverage is cumulative, but only this packet's changed samples
            // can change the drawing. Mix those against the immutable press
            // snapshot, never against the already composited stroke.
            const bool incremental = incremental_copy();
            staged = sink_ == RasterStrokeSink::Color && !incremental ? source_ : scratch_;
            const auto copied = composite(staged, coverage, incremental ? result.dirty : coverage_dirty, stop,
                                          incremental ? &coverage_ : nullptr);
            if (copied.cancelled) {
                result.cancelled = true;
                result.changed = false;
                result.dirty = {};
                return result;
            }
            result.changed = incremental ? copied.changed : !scratch_.same_pixels(staged);
            result.dirty = incremental ? copied.dirty : union_rect(dirty_, copied.dirty);
        } else {
            const auto mask_dirty = result.dirty;
            auto mask = std::move(staged);
            staged = scratch_;
            const auto copied = transfer_eraser_coverage(staged, mask, mask_dirty, stop);
            if (copied.cancelled) {
                result.cancelled = true;
                result.changed = false;
                result.dirty = {};
                return result;
            }
            result.changed = copied.changed;
            result.dirty = copied.dirty;
        }
        static_assert(std::is_nothrow_move_assignable_v<Raster>);
        const bool net_changed = publish_stroke(std::move(staged), result);
        coverage_ = std::move(coverage);
        coverage_dirty_ = coverage_dirty;
        progress_ = candidate;
        raw_previous_ = raw_point;
        dirty_ = union_rect(dirty_, result.dirty);
        changed_ = net_changed;
        if (event == RasterStrokeEvent::Release)
            state_ = State::Finished;
    } catch (const std::exception& error) {
        result.handled = false;
        result.changed = false;
        result.dirty = {};
        result.dabs_emitted = 0;
        result.error = error.what();
    }
    return result;
}

RasterStrokeSessionResult RasterStrokeSession::append(Point point, double pressure, std::stop_token stop) {
    return advance(point, pressure, RasterStrokeEvent::Move, stop);
}
RasterStrokeSessionResult RasterStrokeSession::repeat(Point point, double elapsed_ms, double pressure,
                                                      std::stop_token stop) {
    RasterStrokeSessionResult result;
    if (state_ != State::Active) {
        result.handled = false;
        result.error = "Stroke session is not active";
        return result;
    }
    if (!std::isfinite(elapsed_ms) || elapsed_ms < 0) {
        result.handled = false;
        result.error = "Invalid stationary stroke elapsed time";
        return result;
    }
    if (!runtime_.stationary_repeat || point.x != raw_previous_.x || point.y != raw_previous_.y ||
        elapsed_ms - progress_.last_repeat_ms <= 100.0)
        return result;
    return advance(point, pressure, RasterStrokeEvent::Move, stop, true, elapsed_ms);
}
RasterStrokeSessionResult RasterStrokeSession::finish(Point point, double pressure, std::stop_token stop) {
    return advance(point, pressure, RasterStrokeEvent::Release, stop);
}
void RasterStrokeSession::cancel() noexcept {
    state_ = State::Cancelled;
    sampled_prefix_.reset();
    changed_ = false;
    dirty_ = {};
}
AttachedTemporaryLayers make_attached_temporary_layers(int width, int height, double dpi, int vector_depth) {
    if (vector_depth != 1 && vector_depth != 8)
        throw std::invalid_argument("Invalid native temporary vector depth");
    AttachedTemporaryLayers result;
    Layer vector;
    vector.family = 0x20000200;
    vector.common.width = width;
    vector.common.height = height;
    vector.common.depth = vector_depth;
    vector.common.resolution = dpi;
    vector.common.flags[1] = 0;
    VectorLineArchive empty;
    empty.high_water.fill(-1);
    vector.specific = encode_vector_line_archive(empty);
    Plane line;
    line.family = 0x21210001;
    line.common.width = line.common.height = line.common.depth = 0;
    line.common.resolution = numeric_detail::binary64(dpi * 16);
    Writer topology, list, packet;
    topology.i32(0);
    topology.i32(0);
    list.i32(0);
    packet.section(topology.data);
    packet.section(list.data);
    line.specific = packet.data;
    vector.planes.push_back(std::move(line));
    // 62C460 creates a hidden8x1-bit sparse DetailLine descriptor.
    const auto w = std::int64_t(width) * 8, h = std::int64_t(height) * 8;
    const double detail_dpi = numeric_detail::binary64(dpi * 8);
    if (w <= 0 || h <= 0 || w > INT32_MAX || h > INT32_MAX || !std::isfinite(detail_dpi) || detail_dpi <= 0)
        throw std::invalid_argument("Temporary DetailLine descriptor exceeds bounded geometry");
    Plane detail;
    detail.family = 0x11240001;
    detail.common.width = int(w);
    detail.common.height = int(h);
    detail.common.depth = 1;
    detail.common.resolution = detail_dpi;
    detail.common.flags[1] = 0;
    detail.raster = Raster(1, 1, 1, detail_dpi);
    detail.raster->width = int(w);
    detail.raster->height = int(h);
    vector.planes.push_back(std::move(detail));
    result.vector = std::move(vector);
    Layer raster;
    raster.family = 0x10020000;
    raster.common.width = width;
    raster.common.height = height;
    raster.common.depth = 8;
    raster.common.resolution = dpi;
    raster.common.flags[1] = 0;
    Plane pixels;
    pixels.family = 0x10000001;
    pixels.common = raster.common;
    pixels.common.flags[1] = 1;
    pixels.raster = Raster(width, height, 8, dpi);
    raster.planes.push_back(std::move(pixels));
    result.raster = std::move(raster);
    return result;
}
void ensure_attached_temporary_layers(Document& doc, int depth) {
    if (doc.attached_temporary_layers())
        return;
    const auto generation = doc.attached_temporary_generation();
    auto layers = std::make_shared<AttachedTemporaryLayers>(
        make_attached_temporary_layers(doc.data.base.width(), doc.data.base.height(), doc.data.base.dpi, depth));
    if (doc.attached_temporary_generation() == generation)
        doc.publish_attached_temporary_layers(std::move(layers));
}
std::shared_ptr<const AttachedTemporaryLayers>
RasterStrokeSession::temporary_layers(std::array<int, 2> origin, const CommonElement* vector_geometry) const {
    if (!active())
        return {};
    CommonElement geometry;
    if (vector_geometry)
        geometry = *vector_geometry;
    else {
        geometry.width = coverage_.width;
        geometry.height = coverage_.height;
        geometry.depth = 1;
        geometry.resolution = coverage_.resolution;
    }
    auto result = std::make_shared<AttachedTemporaryLayers>(
        make_attached_temporary_layers(geometry.width, geometry.height, geometry.resolution, geometry.depth));
    // Ordinary raster binding changes Doc28c's origin without resizing it
    // (541250); Doc290's backing dimensions are independent (546520).
    if (temporary_vector_) {
        auto vector = *temporary_vector_;
        vector.planes.push_back(std::move(result->vector->planes.back()));
        result->vector = std::move(vector);
    }
    result->vector->common = geometry;
    result->vector->common.x = origin[0];
    result->vector->common.y = origin[1];
    result->vector->common.flags[1] = 0;
    auto& raster = *result->raster;
    raster.common.width = coverage_.width;
    raster.common.height = coverage_.height;
    raster.common.resolution = coverage_.resolution;
    raster.common.x = origin[0];
    raster.common.y = origin[1];
    raster.common.flags[1] = sink_ != RasterStrokeSink::Eraser && !runtime_.pencil_line_target;
    auto& pixels = raster.planes[0];
    pixels.common = raster.common;
    pixels.common.x = pixels.common.y = 0;
    pixels.common.flags[1] = 1;
    pixels.raster = sink_ == RasterStrokeSink::Eraser || runtime_.pencil_line_target
                        ? Raster(coverage_.width, coverage_.height, 8, coverage_.resolution)
                        : coverage_;
    return result;
}

}  // namespace retas
