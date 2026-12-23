#include "retas/capacity.hpp"
#include "retas/raster_stroke_session.hpp"
#include "../vector/vector_brush_stroke.hpp"
#include "../vector/vector_eraser_stroke.hpp"
#include "../../vector/render/vector_square_mask_render.hpp"
#include "raster_stroke_pixels_internal.hpp"
#include "raster_stroke_constraints.hpp"
#include "retas/numeric.hpp"
#include <algorithm>
#include <cmath>

namespace retas {
namespace {
using numeric_detail::binary64;
float f32(double x) {
    return float(binary64(x));
}
VectorPoint position(const VectorLineSpan& s, float t) {
    const double u = binary64(1 - double(t));
    if (s.linear)
        return {binary64(binary64(s.start.x * u) + binary64(s.end.x * t)),
                binary64(binary64(s.start.y * u) + binary64(s.end.y * t))};
    const double uf = f32(u), uu = binary64(u * uf), tt = binary64(double(t) * t),
                 middle = binary64(2 * binary64(uf * t));
    const auto at = [&](double a, double c, double z) {
        return binary64(binary64(binary64(z * tt) + binary64(c * middle)) + binary64(a * uu));
    };
    return {at(s.start.x, s.control.x, s.end.x), at(s.start.y, s.control.y, s.end.y)};
}
double length(const VectorLineSpan& s) {
    auto previous = s.start;
    double sum = 0;
    for (float t : {.25f, .5f, .75f, 1.f}) {
        const auto p = t == 1 ? s.end : position(s, t);
        const double x = binary64(previous.x - p.x), y = binary64(previous.y - p.y);
        sum = binary64(sum + std::sqrt(binary64(binary64(x * x) + binary64(y * y))));
        previous = p;
    }
    return sum;
}
float pressure(const VectorLineSpan& s, float t) {
    if (s.fixed_width)
        return 1;
    if (s.width_nodes.size() < 2)
        throw std::invalid_argument("Sampled stroke has an incomplete pressure chain");
    std::size_t right = 1;
    while (right + 1 < s.width_nodes.size() && t > s.width_nodes[right].parameter)
        ++right;
    const auto& a = s.width_nodes[right - 1];
    const auto& z = s.width_nodes[right];
    const double den = binary64(z.parameter - a.parameter);
    return den == 0 ? float(a.scale)
                    : f32(binary64(binary64(binary64(binary64(z.parameter - t) * a.scale) +
                                            binary64(binary64(double(t) - a.parameter) * z.scale)) /
                                   den));
}
Rect unite(Rect a, Rect b) {
    if (a.width <= 0 || a.height <= 0)
        return b;
    if (b.width <= 0 || b.height <= 0)
        return a;
    const int x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, std::max(a.x + a.width, b.x + b.width) - x, std::max(a.y + a.height, b.y + b.height) - y};
}
}  // namespace
// Only an exact geometric prefix can reuse dab spacing, fade and coverage.
// Keep a few recent span boundaries, never one mask per input packet.
struct RasterStrokeSession::SampledPrefix {
    struct Boundary {
        std::size_t spans{};
        RasterStrokeProgress progress;
        Raster mask;
        Rect area;
    };
    std::vector<VectorLineSpan> path;
    std::vector<Boundary> boundaries;
    const Boundary* reusable(const std::vector<VectorLineSpan>& next) const {
        auto equal = [](const auto& a, const auto& b) {
            return a.linear == b.linear && a.fixed_width == b.fixed_width && a.start == b.start && a.end == b.end &&
                   a.control == b.control &&
                   std::ranges::equal(a.width_nodes, b.width_nodes, [](const auto& x, const auto& y) {
                       return x.parameter == y.parameter && x.scale == y.scale;
                   });
        };
        const auto common = std::size_t(std::ranges::mismatch(path, next, equal).in1 - path.begin());
        for (auto it = boundaries.rbegin(); it != boundaries.rend(); ++it)
            if (it->spans <= common)
                return &*it;
        return nullptr;
    }
};

RasterStrokeSessionResult RasterStrokeSession::advance_sampled(Point point, double value, RasterStrokeEvent event,
                                                               std::stop_token stop) {
    RasterStrokeSessionResult result;
    try {
        if (sampled_inputs_.size() >= retas::capacity::count - 2)
            throw std::length_error("Sampled stroke event count overflow");
        const double strength = raster_stroke_sample_strength(runtime_, event, value);
        auto inputs = sampled_inputs_;
        inputs.push_back({point, strength});
        std::vector<VectorBrushStrokeSample> packets;
        packets.reserve(inputs.size() + 1);
        for (const auto& input : inputs)
            packets.push_back({{input.point.x, input.point.y}, input.pressure});
        // A move preview is a detached provisional tail. Release rebuilds the
        // complete native stream, so provisional taper never enters history.
        if (event != RasterStrokeEvent::Release)
            packets.push_back(packets.back());
        Layer owner;
        owner.common.width = coverage_.width;
        owner.common.height = coverage_.height;
        owner.common.resolution = coverage_.resolution;
        std::uint64_t work{};
        const bool variable = runtime_.pressure_on || runtime_.pressure_on_opacity;
        std::vector<vector_mask_detail::StrokeSample> accepted;
        if (runtime_.target_flags) {
            accepted = raster_constraint_detail::packets(*constraints_, runtime_.target_flags, packets, variable,
                                                         sink_ == RasterStrokeSink::Eraser || runtime_.sampling_enabled,
                                                         {work, stop});
        } else if (sink_ == RasterStrokeSink::Eraser) {
            std::vector<VectorEraserStrokeSample> erase;
            for (const auto& p : packets)
                erase.push_back({p.client, p.pressure});
            EraserSettings settings;
            settings.pressure_on = runtime_.pressure_on;
            accepted = vector_eraser_stroke_detail::accepted_packets(owner, settings, erase, {}, {work, stop});
        } else
            accepted = vector_brush_detail::accepted_packets(owner, packets, {}, {work, stop}, variable,
                                                             runtime_.sampling_enabled);
        const float accuracy =
            runtime_.sampling_enabled ? f32(double(runtime_.sampling_level * runtime_.sampling_level)) : 0;
        auto sampling = sink_ == RasterStrokeSink::Eraser
                            ? vector_mask_detail::StrokeSamplingSettings{}
                            : vector_mask_detail::StrokeSamplingSettings{accuracy, f32(binary64(64 + 8. * accuracy))};
        if (runtime_.view_scale_fixed < 4096)
            sampling.max_perpendicular = f32(double(sampling.max_perpendicular) * 4096 / runtime_.view_scale_fixed);
        auto temporary = vector_eraser_stroke_detail::temporary_stroke(owner, runtime_.radius16, variable, accepted,
                                                                       sampling, {0, work}, stop, true);
        auto planes = vector_render_detail::decode_stored_line_planes(temporary.owner);
        // The provisional sampled curve may retreat as well as grow. Keep
        // the new mask and restore removed samples from the press snapshot.
        const bool incremental = incremental_copy();
        bool copied_delta = false;
        std::shared_ptr<SampledPrefix> prefix;
        Raster output = source_;
        Raster temporary_coverage(coverage_.width, coverage_.height, 8, coverage_.resolution);
        Rect dirty, next_coverage;
        RasterStrokeProgress progress;
        progress.last_repeat_ms = progress_.last_repeat_ms;
        if (sink_ == RasterStrokeSink::Eraser || runtime_.pencil_line_target) {
            const auto b = temporary.dirty;
            VectorRenderContext context{
                coverage_.width,
                coverage_.height,
                1,
                coverage_.resolution,
                16,
                {},
                VectorBounds{int(std::floor(b.left / 16.)) - 1, int(std::floor(b.top / 16.)) - 1,
                             int(std::floor(b.right / 16.)) + 1, int(std::floor(b.bottom / 16.)) + 1},
                1};
            for (const auto& plane : planes) {
                auto mask = runtime_.pencil_line_target || runtime_.pattern == RasterStrokePattern::Circle
                                ? vector_render_detail::render_stored_line_circle_mask_1x(plane, context, {},
                                                                                          temporary.costs, stop)
                                : vector_render_detail::render_stored_line_square_mask_1x(plane, context,
                                                                                          temporary.costs, stop);
                RasterStrokePixelResult r;
                if (runtime_.pencil_line_target) {
                    Raster bits(coverage_.width, coverage_.height, 8, coverage_.resolution);
                    if (std::uint64_t(bits.width) * bits.height > retas::capacity::pixels)
                        throw std::length_error("Pencil mask exceeds representable size pixel visits");
                    for (int y = 0; y < bits.height; ++y) {
                        if (stop.stop_requested()) {
                            result.cancelled = true;
                            return result;
                        }
                        for (int x = 0; x < bits.width; ++x)
                            if (mask.mask.test(x, y) && (!selection_ || selection_->contains(x, y))) {
                                auto& tile = bits.tiles[{x / 256, y / 256}];
                                if (!tile)
                                    tile = std::make_shared<Bytes>(bits.tile_bytes(), 0);
                                (*tile)[std::size_t(y % 256) * 256 + x % 256] = 255;
                            }
                    }
                    r = runtime_.terminal == RasterStrokeTerminal::AlphaCopy
                            ? composite(output, bits, {0, 0, bits.width, bits.height}, stop)
                            : transfer_pencil_line(output, bits, writeback_color_, {0, 0, bits.width, bits.height},
                                                   stop);
                } else
                    r = transfer_eraser_mask(output, mask.mask, selection_, stop, coverage_.resolution);
                if (r.cancelled) {
                    result.cancelled = true;
                    return result;
                }
                if (!r.handled)
                    throw std::runtime_error(r.error);
                dirty = unite(dirty, r.dirty);
                progress.dabs_emitted += r.changed_pixels;
            }
        } else {
            auto direct = runtime_;
            direct.operation_mode = 2;
            direct.sampling_enabled = false;
            direct.target_flags = 0;
            const double sampling_basis =
                std::max(1., std::trunc(binary64(binary64(coverage_.resolution * 16) * (1. / 31.75))));
            std::size_t coverage_lines{};
            for (auto& plane : planes)
                for (auto& line : plane.lines.strokes) {
                    if (++coverage_lines > 1)
                        throw std::invalid_argument("Sampled Temp coverage requires its single actual main LC");
                    RasterStrokeSession renderer(output, direct, color_, selection_, sink_, writeback_color_);
                    renderer.reference_color_ = reference_color_;
                    renderer.state_ = State::Active;
                    renderer.coverage_only_ = true;
                    prefix = std::make_shared<SampledPrefix>();
                    const auto& spans = line.spans;
                    std::size_t first = 0;
                    if (sampled_prefix_)
                        if (auto saved = sampled_prefix_->reusable(spans)) {
                            first = saved->spans;
                            renderer.progress_ = saved->progress;
                            renderer.coverage_ = saved->mask;
                            renderer.coverage_dirty_ = saved->area;
                            if (first + 4 >= spans.size())
                                prefix->boundaries.push_back(*saved);
                        }
                    // Each LC is one native material, owning its own distance/fade.
                    for (auto index = first; index < spans.size(); ++index) {
                        const auto& span = spans[index];
                        struct Sample {
                            Point point;
                            float value;
                        };
                        std::vector<Sample> points;
                        const auto add = [&](VectorPoint p, float w, bool rounded) {
                            if (rounded) {
                                p.x = std::trunc(binary64(p.x + .5));
                                p.y = std::trunc(binary64(p.y + .5));
                            }
                            points.push_back({runtime_.subpixel_coordinates
                                                  ? Point{p.x / 16, p.y / 16}
                                                  : Point{std::trunc(p.x / 16), std::trunc(p.y / 16)},
                                              w});
                        };
                        if (span.linear && span.fixed_width) {
                            add(span.start, 1, false);
                            add(span.end, 1, false);
                        } else if (span.linear) {
                            for (const auto& knot : span.width_nodes)
                                add(position(span, float(knot.parameter)), float(knot.scale), true);
                        } else {
                            const double segments = std::max(2., std::trunc(binary64(length(span) / sampling_basis)));
                            if (!std::isfinite(segments) || segments >= double(points.max_size()))
                                throw std::length_error("Sampled curve vertex count overflow");
                            const auto n = std::size_t(segments);
                            const float delta = f32(1. / n);
                            for (std::size_t i = 0; i <= n; ++i) {
                                const float t = f32(binary64(double(i) * delta));
                                add(position(span, t), pressure(span, t), true);
                            }
                        }
                        if (points.empty())
                            continue;
                        renderer.progress_.previous = points.front().point;
                        renderer.progress_.previous_strength = points.front().value;
                        for (std::size_t i = 1; i < points.size(); ++i) {
                            const auto r = renderer.advance(points[i].point, points[i].value, RasterStrokeEvent::Move,
                                                            stop, false, 0, true);
                            if (r.cancelled) {
                                result.cancelled = true;
                                return result;
                            }
                            if (!r.handled)
                                throw std::runtime_error(r.error);
                        }
                        const auto trailing = spans.size() - index - 1;
                        if (trailing == 4 || trailing == 1 || trailing == 0)
                            prefix->boundaries.push_back(
                                {index + 1, renderer.progress_, renderer.coverage_, renderer.coverage_dirty_});
                    }
                    prefix->path = std::move(line.spans);
                    if (incremental)
                        output = scratch_;
                    const auto copied = renderer.composite(
                        output, renderer.coverage_,
                        incremental ? unite(coverage_dirty_, renderer.coverage_dirty_) : renderer.coverage_dirty_, stop,
                        incremental ? &coverage_ : nullptr);
                    copied_delta = incremental;
                    if (!copied.cancelled && !stop.stop_requested())
                        next_coverage = renderer.coverage_dirty_;
                    if (copied.cancelled) {
                        result.cancelled = true;
                        return result;
                    }
                    dirty = unite(dirty, copied.dirty);
                    progress.dabs_emitted += renderer.progress().dabs_emitted;
                    temporary_coverage = std::move(renderer.coverage_);
                }
        }
        if (stop.stop_requested()) {
            result.cancelled = true;
            return result;
        }
        // Dirty must also cover pixels removed from an earlier provisional tail.
        result.dirty = copied_delta ? dirty : unite(dirty_, dirty);
        result.changed = copied_delta ? dirty.width > 0 : !scratch_.same_pixels(output);
        result.dabs_emitted = std::size_t(progress.dabs_emitted);
        progress.input_samples = inputs.size();
        progress.previous = point;
        progress.previous_strength = float(strength);
        const bool changed = result.changed ? stroke_differs(source_, output, result.dirty) : changed_;
        scratch_ = std::move(output);
        sampled_inputs_ = std::move(inputs);
        sampled_prefix_ = event == RasterStrokeEvent::Release ? nullptr : std::move(prefix);
        progress_ = progress;
        dirty_ = unite(dirty_, result.dirty);
        coverage_dirty_ = next_coverage;
        changed_ = changed;
        raw_previous_ = point;
        coverage_ = std::move(temporary_coverage);
        temporary_vector_ = std::move(temporary.owner);
        if (event == RasterStrokeEvent::Release)
            state_ = State::Finished;
    } catch (const std::exception& e) {
        result.cancelled = stop.stop_requested();
        result.handled = result.cancelled;
        if (!result.cancelled)
            result.error = e.what();
    }
    return result;
}
}  // namespace retas
