#include "../src/vector/render/vector_stored_render_costs.hpp"

#include <array>
#include <cstdio>
#include <stdexcept>

int main() {
    using namespace retas;
    using namespace retas::vector_render_detail;
    constexpr auto sampling = StoredLineOutputSampling::AA2;
    VectorRenderContext context{32, 32};
    StoredLinePlane plane;
    VectorLineSpan span{};
    span.start = {160000, 160000};
    span.control = span.start;
    span.end = {160160, 160000};
    span.linear = span.fixed_width = true;
    span.half_width = 65536;
    // Wide off-page strokes have a high estimated point count but leave
    // only the short, visible stroke on the output surface.
    plane.lines.strokes.push_back({0, ~0ull, std::vector<VectorLineSpan>(130, span)});
    plane.model_bounds[0] = {90000, 90000, 230000, 230000};
    plane.line_bounds.push_back(plane.model_bounds[0]);
    span.start = {32, 80};
    span.control = span.start;
    span.end = {320, 80};
    span.half_width = 16;
    span.model_index = 1;
    plane.lines.strokes.push_back({1, ~0ull, {span}});
    plane.model_bounds[1] = {16, 64, 336, 96};
    plane.line_bounds.push_back(plane.model_bounds[1]);
    const std::array planes{plane, plane, plane, plane};
    try {
        const StoredLineCacheCosts prior{600ull << 20, 9ull << 30};
        stored_line_output_costs(planes, context, sampling, prior);
        auto image = render_stored_line_output(planes, context, sampling);
        if (!image.pixel(6, 5).a || image.pixel(6, 20).a)
            return 2;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 3;
    }
    plane.model_bounds.erase(1);
    if (can_render_stored_line_output({&plane, 1}, context, sampling))
        return 4;
    std::stop_source cancel;
    cancel.request_stop();
    try {
        render_stored_line_output(planes, context, sampling, cancel.get_token());
        return 5;
    } catch (const std::runtime_error&) {
    }
    return 0;
}
