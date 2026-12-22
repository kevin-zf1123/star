#pragma once
#include "input_filter.hpp"
#include "response.hpp"
#include "retas/studio/gesture.hpp"
#include <algorithm>
#include <cmath>

namespace retas::brush {
// The spatial cutter takes a diameter times a unit scalar. Resolve the
// material's fractional size and nonlinear dynamics once per input packet,
// then share that scalar across vector cutters. Material contacts on colour
// and binary line planes use the original tablet data for texture sampling.
class EraserSize {
    std::shared_ptr<const Style> style;
    input::Filter filter;
    Response response;
    double diameter{}, carrier{};
    std::uint32_t seed{};
    static const Style& checked(const std::shared_ptr<const Style>& ptr) {
        if (!ptr)
            throw std::invalid_argument("brush.no_preset");
        ptr->validate();
        return *ptr;
    }

public:
    EraserSize(const studio::StrokeOptions& options, double dpi, std::uint64_t stamp)
        : style(options.ink_style), filter(checked(style),
                                           options.tablet  ? ContactSource::Tablet
                                           : options.touch ? ContactSource::Touch
                                                           : ContactSource::Pointer,
                                           options.view_scale),
          diameter(style->pixels(dpi, options.view_scale)), carrier(options.eraser.width_px),
          seed(std::uint32_t(stamp)) {
        if (!(carrier > 0 && diameter > 0 && std::isfinite(diameter)))
            throw std::invalid_argument("brush.invalid");
        response.prepare(*style, options.pressure_response.get());
    }
    double feed(const VectorBrushStrokeSample& p, studio::PenAxes axes) {
        // The device pressure curve has already run in the input thread.
        // Use the material's velocity window without delaying the swept tip.
        auto q =
            filter.feed({p.client.x, p.client.y, p.pressure, axes.tilt_x, axes.tilt_y, axes.rotation, axes.time_ns});
        const auto size = response.apply(Channel::Size, diameter, q, q.velocity, seed);
        const auto visible = style->minimum_pixel ? std::max(1.02, size) : size;
        return std::clamp(visible / carrier, 0., 1.);
    }
};
}  // namespace retas::brush
