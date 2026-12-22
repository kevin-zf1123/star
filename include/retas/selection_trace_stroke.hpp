#pragma once
#include "fill.hpp"
#include "raster_stroke_session.hpp"

namespace retas {
// SLTR's detached one-bit material. Inputs are already quantized integer
// target-local points; the producer owns view/16x/native coordinate conversion.
// No previous selection is used to clip the new trace mask. Scope: unsampled
// mode2, H100, interval15, circle/square without AA, fixed renderer size pressure.
// Runtime pressure_on gates event input only.
class TraceStrokeSession {
    enum class State { Idle, Active, Finished, Cancelled };
    RasterStrokeRuntime runtime_;
    std::shared_ptr<BinaryMask> mask_;
    RasterStrokeProgress progress_;
    Point anchor_{};
    Rect dirty_{};
    State state_{State::Idle};
    RasterStrokeSessionResult advance(Point, double, bool finish, std::stop_token);

public:
    TraceStrokeSession(int width, int height, RasterStrokeRuntime runtime);
    TraceStrokeSession(const TraceStrokeSession&) = delete;
    TraceStrokeSession& operator=(const TraceStrokeSession&) = delete;
    TraceStrokeSession(TraceStrokeSession&&) noexcept = default;
    TraceStrokeSession& operator=(TraceStrokeSession&&) noexcept = default;
    RasterStrokeSessionResult begin(Point, double pressure = 1, std::stop_token stop = {});
    RasterStrokeSessionResult append(Point, double pressure = 1, std::stop_token stop = {});
    // SLTR releases with literal1 when PressureOn, literal0 otherwise. Supplied
    // release pressure is ignored; this differs from Brush/Pencil/ERAS.
    RasterStrokeSessionResult finish(Point, double pressure = 1, std::stop_token stop = {});
    void cancel() noexcept;
    const BinaryMask& mask() const noexcept { return *mask_; }
    // Geometric clipped dab rectangles, including already-set bits.
    Rect renderer_dirty() const noexcept { return dirty_; }
    // Only a successfully finished session may commit. Native right/bottom
    // increment is retained even for an entirely off-carrier trace (1x1 at0).
    Rect commit_bounds() const noexcept;
    const RasterStrokeProgress& progress() const noexcept { return progress_; }
    const RasterStrokeRuntime& runtime() const noexcept { return runtime_; }
    bool active() const noexcept { return state_ == State::Active; }
    bool finished() const noexcept { return state_ == State::Finished; }
};
}  // namespace retas
