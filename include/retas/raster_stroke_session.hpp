#pragma once

#include "raster_stroke_pixels.hpp"
#include "raster_stroke_constraints.hpp"
#include "document.hpp"
#include <vector>

namespace retas {
struct PressureSetting;
enum class PressureInputSource;
// Native document bootstrap: Doc28c depth is PNCL=8, otherwise1; both
// empty carriers persist independently of later tool bindings and CEL data.
AttachedTemporaryLayers make_attached_temporary_layers(int width, int height, double dpi, int vector_depth = 1);
void ensure_attached_temporary_layers(Document&, int vector_depth);

enum class RasterStrokeSink { Color, Eraser };

struct RasterStrokeSessionResult {
    bool handled{true}, changed{}, cancelled{};
    Rect dirty{};
    std::size_t dabs_emitted{};
    std::string error;
};
struct RasterStrokeProgress {
    Point previous{};
    float previous_strength{1};
    double cumulative_distance{}, last_dab_distance{};  // raw16 units with subpixel_coordinates, otherwise pixels
    std::uint64_t input_samples{}, dabs_emitted{};
    std::uint64_t material_dabs{};  // renderer +0x1A8, reset by stationary repeat
    double fade_initial_strength{1}, last_repeat_ms{};
    bool fade_exhausted{};
};

// Captured, detached raster gesture. Color dabs accumulate in an independent
// 8-bit coverage surface; copyback uses the captured original destination and
// the final color. Sampling materializes the native temporary RV graph before
// rasterization. Provider reference-color MaskMode and frozen RasterSelection
// are separate predicates. Optional captured view constraints are resolved at
// the native raw-packet stage, before the temporary graph is materialized.
// Eraser mode2 resets geometry for each accepted input pair; mode1 accumulates
// a temporary graph and transfers its completed1-bit Circle/Square mask. The
// native direct16/24 no-write and area-mask downsampling no-write paths remain.
// Integer profiles use legacy_rt_double_to_int; subpixel profiles preserve
// floor(local*16) until dab emission. The document/view adapter is outside this class. Eraser
// callers prequantize same-DPI local points as trunc(floor(local*16)/16); the
// shared walker does not replace Color's established rounding behavior.
class RasterStrokeSession {
    enum class State { Idle, Active, Finished, Cancelled };
    Raster source_, scratch_, coverage_;
    std::optional<Raster> selected_result_;
    bool publish_stroke(Raster&&, const RasterStrokeSessionResult&);
    RasterStrokeRuntime runtime_;
    Pixel color_;
    Pixel writeback_color_;
    Pixel reference_color_;
    RasterStrokeSink sink_{RasterStrokeSink::Color};
    std::optional<RasterSelection> selection_;
    std::optional<RasterStrokeConstraints> constraints_;
    RasterStrokeProgress progress_;
    Point raw_previous_{};
    Rect dirty_{};
    Rect coverage_dirty_{};
    bool changed_{};
    bool coverage_only_{};
    struct Input {
        Point point;
        double pressure;
    };
    struct SampledPrefix;
    std::shared_ptr<const SampledPrefix> sampled_prefix_;
    std::vector<Input> sampled_inputs_;
    std::optional<Layer> temporary_vector_;
    State state_{State::Idle};
    RasterStrokeSessionResult advance(Point, double, RasterStrokeEvent, std::stop_token, bool repeat = false,
                                      double repeat_ms = 0, bool material_pair = false);
    RasterStrokeSessionResult advance_sampled(Point, double, RasterStrokeEvent, std::stop_token);
    bool incremental_copy() const {
        return sink_ == RasterStrokeSink::Color && runtime_.copy_scale == 1 && source_.depth != 2 &&
               !runtime_.pencil_line_target;
    }
    RasterStrokePixelResult composite(Raster&, const Raster&, Rect, std::stop_token,
                                      const Raster* previous_mask = nullptr) const;

public:
    RasterStrokeSession(Raster source, RasterStrokeRuntime runtime, Pixel color,
                        std::optional<RasterSelection> selection = {}, RasterStrokeSink sink = RasterStrokeSink::Color,
                        std::optional<Pixel> writeback_color = {},
                        std::optional<RasterStrokeConstraints> constraints = {});
    // Begin seeds the native stream; it does not immediately emit a dab.
    RasterStrokeSessionResult begin(Point, double remapped_pressure = 1, std::stop_token stop = {});
    RasterStrokeSessionResult append(Point, double remapped_pressure = 1, std::stop_token stop = {});
    // Explicit stationary input event, not a timer-driven autonomous emission.
    // elapsed_ms is measured from begin; accepted repeats restart the threshold.
    RasterStrokeSessionResult repeat(Point raw_point, double elapsed_ms, double remapped_pressure = 1,
                                     std::stop_token stop = {});
    // Release chooses literal zero with pressure enabled, otherwise one. Direct
    // mode has no forced final dab; sampled mode flushes its native pending tail.
    RasterStrokeSessionResult finish(Point, double remapped_pressure = 1, std::stop_token stop = {});
    // Explicit raw-input adapter. Each call uses the supplied current app curve;
    // there is no implicit frozen curve or OS/device access. Mapping failures
    // leave the previously accepted stroke state unchanged.
    RasterStrokeSessionResult begin_raw_pressure(Point, double, const PressureSetting&, PressureInputSource,
                                                 std::stop_token = {});
    RasterStrokeSessionResult append_raw_pressure(Point, double, const PressureSetting&, PressureInputSource,
                                                  std::stop_token = {});
    RasterStrokeSessionResult repeat_raw_pressure(Point, double elapsed_ms, double, const PressureSetting&,
                                                  PressureInputSource, std::stop_token = {});
    RasterStrokeSessionResult finish_raw_pressure(Point, double, const PressureSetting&, PressureInputSource,
                                                  std::stop_token = {});
    // Allocation-free rollback. raster() immediately exposes the source.
    void cancel() noexcept;
    const Raster& raster() const noexcept {
        return state_ == State::Cancelled ? source_ : selected_result_ ? *selected_result_ : scratch_;
    }
    const Raster& source() const noexcept { return source_; }
    const RasterStrokeRuntime& runtime() const noexcept { return runtime_; }
    const RasterStrokeProgress& progress() const noexcept { return progress_; }
    bool active() const noexcept { return state_ == State::Active; }
    bool finished() const noexcept { return state_ == State::Finished; }
    bool changed() const noexcept { return changed_; }
    Rect dirty() const noexcept { return dirty_; }
    // The actual sampled RV graph and8-bit coverage become Document's native
    // Temp carriers. These detached snapshots are not artwork or CEL layers.
    std::shared_ptr<const AttachedTemporaryLayers>
    temporary_layers(std::array<int, 2> origin = {}, const CommonElement* vector_geometry = nullptr) const;
};

}  // namespace retas
