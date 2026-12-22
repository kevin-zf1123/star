#pragma once
#include "retas/vector_geometry.hpp"
#include "retas/vector_face_render.hpp"
#include "retas/viewport.hpp"
#include <functional>
#include <memory>
#include <stop_token>

namespace retas {
enum class LinePushMode { FixedEnds, FixedFarEnd, FreeEnds, Translate };

struct LinePushSettings {
    LinePushMode mode{LinePushMode::FixedEnds};
    double area_mm{2};
    int area_px{20}, power{5};
    // A nonzero pinch level uses a fixed press origin and a continuous
    // pressure-weighted reach along the stroke. Zero keeps native push.
    int pinch_level{};
    bool pressure{}, sync_view_scale{}, add_vertex{}, connect{};
};

struct LinePushResult {
    bool hit{}, performed{}, history_recorded{};
    struct MovedEnd {
        int line;
        bool start;
        VectorFaceVertex point;
    };
    Rect document_damage{};
    std::vector<MovedEnd> moved_ends;
};

bool can_stylos_line_push(const DocumentData&) noexcept;

// Pointer samples are integral coordinates in the active drawing child's
// 16x space. The held candidate is private until release. The document must
// outlive the session. Destroying or cancelling it discards the candidate.
class StylosLinePushSession {
    struct State;
    std::unique_ptr<State> state_;

public:
    StylosLinePushSession(Document&, const LinePushSettings&, bool millimeters, VectorFaceVertex press,
                          StylosInputPlatform = StylosInputPlatform::Win32, std::stop_token = {});
    ~StylosLinePushSession();
    bool hit() const noexcept;
    Rect move(VectorFaceVertex, std::stop_token = {});
    Rect move_with_pressure(VectorFaceVertex, double pressure, std::stop_token = {});
    const DocumentData& preview_data();
    LinePushResult finish(VectorFaceVertex, std::stop_token = {},
                          const std::function<void(const DocumentData&)>& prepare_display = {});
    void cancel() noexcept;
};
}  // namespace retas
