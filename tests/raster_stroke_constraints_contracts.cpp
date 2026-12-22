#include "retas/raster_stroke_session.hpp"
#include "retas/pencil_stroke.hpp"
#include "retas/eraser_stroke.hpp"
#include "../src/tools/raster/raster_stroke_constraints.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <bit>
#include <iostream>

namespace {
using namespace retas;
int checks{};
void check(bool p, const char* message) {
    ++checks;
    if (!p)
        throw std::runtime_error(message);
}
RasterStrokeRulerPath line(bool curved = false) {
    VectorLineSpan s;
    s.start = {64, 128};
    s.control = curved ? VectorPoint{512, 1024} : VectorPoint{512, 128};
    s.end = {960, 128};
    s.linear = !curved;
    s.fixed_width = true;
    RasterStrokeRulerPath path;
    path.line.spans = {s};
    path.gate = {64, 128, 961, 1025};
    return path;
}
auto packets(const RasterStrokeConstraints& c, unsigned flags, std::initializer_list<VectorBrushStrokeSample> points,
             bool pressure = false, bool average = false) {
    std::uint64_t work = 0;
    return raster_constraint_detail::packets(c, flags, {points.begin(), points.size()}, pressure, average, {work, {}});
}
RasterStrokeRuntime configure(int tool, unsigned flags) {
    RasterStrokeTargetContext t;
    t.target_state_4b0 = flags & 1;
    t.target_state_4a8 = flags & 2;
    if (tool == 0)
        return configure_pencil_stroke(t);
    if (tool == 3) {
        EraserSettings s;
        s.width_px = 1;
        return configure_eraser_stroke(s, t);
    }
    BrushToolSettings b;
    b.width_px = 1;
    AirbrushToolSettings a;
    a.width_px = 3;
    return configure_raster_stroke(
        tool == 1 ? static_cast<const RasterStrokeSettings&>(b) : static_cast<const RasterStrokeSettings&>(a), t);
}
}  // namespace
int main() {
    try {
        RasterStrokeConstraints c;
        c.guide = make_guide(144);
        c.grid = make_grid(144);
        c.overlays = {true, false};
        c.guide.records = {{{10, 0, 144}, 1, 0}};
        const auto hit = packets(c, 2, {{{12, 4}, 1}, {{12, 12}, 1}, {{12, 20}, 1}, {{12, 28}, 1}});
        check(hit.size() >= 2, "latched Guide produces real material packets");
        for (const auto& p : hit)
            check(p.point.x == 160, "Guide projects every accepted packet including release");
        const auto miss = packets(c, 2, {{{50, 4}, 1}, {{12, 12}, 1}, {{12, 20}, 1}, {{12, 28}, 1}});
        check(miss.back().point.x == 192, "begin miss never starts snapping on later Guide proximity");
        c.owner_origin = {10, 0};
        c.guide.records[0].position.value = 20;
        const auto translated = packets(c, 2, {{{12, 4}, 1}, {{12, 12}, 1}, {{12, 20}, 1}, {{12, 28}, 1}});
        check(translated.back().point == hit.back().point,
              "Guide projection accounts for the target owner origin exactly once");
        c.owner_origin = {};
        c.guide.records[0].position.value = 10;
        c.rulers = {line()};
        const auto ruler = packets(c, 3, {{{4, 10}, 1}, {{20, 10}, 1}, {{40, 10}, 1}, {{60, 10}, 1}});
        for (const auto& p : ruler)
            check(p.point.y == 128, "Ruler hit takes precedence over simultaneous Guide snapping");
        c.rulers = {line(true)};
        const auto bowed = packets(c, 1, {{{4, 8}, 1}, {{60, 8}, 1}, {{60, 8}, 1}});
        check(std::ranges::any_of(bowed, [](const auto& p) { return p.point.x == 512 && p.point.y == 576; }),
              "ruler traversal emits curve midpoint rather than the endpoint chord");
        const auto reverse = packets(c, 1, {{{60, 8}, 1}, {{4, 8}, 1}, {{4, 8}, 1}});
        check(std::ranges::any_of(reverse, [](const auto& p) { return p.point.x == 512 && p.point.y == 576; }),
              "reverse traversal follows the same quadratic ruler");
        const auto weighted = packets(c, 1, {{{4, 8}, .8}, {{60, 8}, .2}, {{60, 8}, .2}}, true);
        const auto middle =
            std::ranges::find_if(weighted, [](const auto& p) { return p.point.x == 512 && p.point.y == 576; });
        // Four increments between .8f and .2f, with a binary32 store after every addition.
        check(middle != weighted.end() && std::bit_cast<std::uint32_t>(middle->pressure) == 0x3effffffu,
              "curve path interpolates pressure across generated intermediate packets");
        {
            auto path = line();
            path.line.spans.clear();
            const std::array<VectorPoint, 5> corners{{{64, 128}, {960, 128}, {960, 1024}, {64, 1024}, {64, 128}}};
            for (int i = 0; i < 4; ++i) {
                VectorLineSpan span;
                span.start = corners[i];
                span.end = corners[i + 1];
                span.control = span.start;
                span.linear = span.fixed_width = true;
                path.line.spans.push_back(span);
            }
            path.gate = {64, 128, 961, 1025};
            path.closed = true;
            c.rulers = {path};
            const auto across = packets(c, 1, {{{4, 8}, 1}, {{60, 64}, 1}, {{60, 64}, 1}});
            check(std::ranges::any_of(across,
                                      [](const auto& p) {
                                          return p.point == VectorFaceVertex{64, 1024} ||
                                                 p.point == VectorFaceVertex{960, 128};
                                      }),
                  "multi-span ruler traversal retains a corner instead of cutting a diagonal");
            const auto seam = packets(c, 1, {{{8, 8}, 1}, {{4, 12}, 1}, {{4, 12}, 1}});
            check(!seam.empty() &&
                      std::ranges::all_of(seam, [](const auto& p) { return p.point.x <= 128 && p.point.y <= 192; }),
                  "closed ruler takes the short reverse route across its seam");
            const auto back = packets(c, 1, {{{4, 12}, 1}, {{8, 8}, 1}, {{8, 8}, 1}});
            check(!back.empty() &&
                      std::ranges::all_of(back, [](const auto& p) { return p.point.x <= 128 && p.point.y <= 192; }),
                  "closed ruler short route also works in the opposite direction");
        }
        {
            auto g = c;
            g.rulers.clear();
            g.overlays = {false, true};
            g.grid.enabled = true;
            g.grid.spacing = {20, 0, 144};
            g.grid.subdivisions = 1;
            const auto grid = packets(g, 2, {{{22, 22}, 1}, {{22, 42}, 1}, {{22, 62}, 1}});
            check(!grid.empty() && grid.back().point == VectorFaceVertex{320, 960},
                  "Grid projects both axes through captured typed lengths");
            g.overlays = {true, false};
            g.document_dpi = 288;
            const auto dpi = packets(g, 3, {{{22, 4}, 1}, {{22, 12}, 1}, {{22, 20}, 1}});
            check(dpi.back().point.x == 320, "missing Ruler falls back to Guide with captured document DPI");
        }
        auto doc = decode_cel(retas_test::vector_ruler_render_fixture());
        const auto captured =
            capture_raster_stroke_constraints(doc, make_guide(144), make_grid(144), {false, false, true}, {}, 1);
        check(captured.rulers.size() == 1,
              "drawing captures Line rulers and excludes circle-only records as native5A2D80 does");
        doc.layers[0].common.flags[1] = 0;
        check(capture_raster_stroke_constraints(doc, make_guide(144), make_grid(144), {false, false, true}, {}, 1)
                  .rulers.empty(),
              "hidden ruler owner does not participate in begin query");
        {
            auto ruler_doc = decode_cel(retas_test::vector_ruler_profile_fixture(32, 0, false, true));
            auto& owner = ruler_doc.layers.front();
            auto archive = decode_vector_ruler_archive(owner);
            for (bool closed : {false, true}) {
                auto& ruler = archive.rulers.at(1).value;
                ruler.flags = closed ? 0x100000u : 0;
                owner.specific = encode_vector_ruler_archive(archive);
                auto guide = std::make_shared<const StylosStrokeGuides>(
                    capture_stylos_stroke_guides(ruler_doc, make_guide(144), make_grid(144), {false, false, true},
                                                 owner.common, NativeViewport({64, 32}, {64, 32})));
                raster_constraint_detail::StrokeConstraint constraint(guide, StylosInputPlatform::Win32);
                std::uint64_t work{};
                check(constraint.press({10, 8}, {160, 128}, {work, {}}) == VectorFaceVertex{160, 128},
                      "stored ruler press");
                const auto seam = constraint.trace({128, 160}, {work, {}});
                const bool far = std::ranges::any_of(seam, [](auto p) { return p.x == 384 || p.y == 384; });
                check(!seam.empty() && far != closed,
                      "archived RVRuler flag controls whether the stroke crosses the seam");
            }
        }
        c.rulers = {line()};
        for (int tool = 0; tool < 4; ++tool)
            for (unsigned flags : {1u, 2u, 3u}) {
                auto runtime = configure(tool, flags);
                check(runtime.target_flags == flags && runtime.operation_mode != 2,
                      "each tool preserves requested constraints and selects material mode");
                Raster source(64, 40);
                if (tool == 3)
                    for (int y = 0; y < 40; ++y)
                        for (int x = 0; x < 64; ++x)
                            source.set_pixel(x, y, Pixel::rgba8(0, 0, 0));
                RasterStrokeSession s(source, runtime, Pixel::rgba8(255, 0, 0), {},
                                      tool == 3 ? RasterStrokeSink::Eraser : RasterStrokeSink::Color, {}, c);
                check(s.begin({12, 9}).handled && s.append({20, 15}).handled && s.finish({30, 20}).handled &&
                          s.finished() && s.changed(),
                      "constraint packets reach actual raster output for all four tools");
                if (flags & 1)
                    check(s.raster().pixel(24, 8) != source.pixel(24, 8) &&
                              s.raster().pixel(24, 25) == source.pixel(24, 25),
                          "ruler changes only the constrained path");
                s.cancel();
                check(s.raster().same_pixels(source), "constraint session cancellation restores original pixels");
            }
        {
            auto runtime = configure(1, 2);
            Raster source(64, 40);
            RasterStrokeSession s(source, runtime, Pixel::rgba8(255, 0, 0), {}, RasterStrokeSink::Color, {}, c);
            s.begin({12, 4});
            s.append({12, 12});
            const auto before = s.raster();
            std::stop_source stop;
            stop.request_stop();
            check(s.finish({12, 24}, 1, stop.get_token()).cancelled && s.raster().same_pixels(before),
                  "cancelled constrained release leaves the previous private candidate intact");
            check(!s.append({10000000, 12}).handled && s.raster().same_pixels(before),
                  "failed constraint mapping preserves all prior candidate pixels");
            c.guide.records.clear();
            check(s.finish({12, 24}).handled && s.raster().pixel(10, 20).a && !s.raster().pixel(12, 20).a,
                  "session freezes constraint backing independently of caller edits");
        }
        std::cout << checks << " raster constraint checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
