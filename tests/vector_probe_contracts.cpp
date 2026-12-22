#include "../src/vector/geometry/vector_probe.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <iostream>
#include <limits>

namespace {
using namespace retas;
using namespace retas::vector_probe_detail;
int checks{};
void check(bool b, const char* why) {
    ++checks;
    if (!b)
        throw std::runtime_error(why);
}
void probes() {
    std::uint64_t work{};
    Budget budget{work, {}};
    const auto roi = Scope::rectangle({256, 96, 768, 160});
    const Curve line{{0, 128}, {std::numeric_limits<int>::min(), std::numeric_limits<int>::max()}, {1024, 128}, true};
    check(curve_matches(line, roi, false, budget) && !curve_matches(line, roi, true, budget),
          "crossing linear SC is Any but not All, using geometry rather than endpoint-only tests");
    const auto cuts = rectangle_intersections(line, roi.bounds, budget);
    check(cuts.size() == 2 && cuts[0].point == VectorFaceVertex{256, 128} &&
              cuts[1].point == VectorFaceVertex{768, 128},
          "native linear intersections retain left/right order and both boundary points");
    check(roi.point({256, 96}, budget) && !roi.point({768, 128}, budget) && !roi.point({512, 160}, budget),
          "point rectangle is left/top inclusive and right/bottom exclusive");
    check(!Scope::rectangle({0, 0, 0, 0}).point({0, 0}, budget) &&
              Scope{}.point({std::numeric_limits<int>::max(), 0}, budget),
          "configured empty point scope differs from unrestricted");
    check(node_position(line, -.25f, budget) == line.start && node_position(line, 1.25f, budget) == line.end &&
              integer_position(line, 1.25f, budget) == VectorFaceVertex{1280, 128},
          "node clamp is separate from the unclamped native sample evaluator");
    const Curve negative{{-3, -3}, {0, 0}, {2, 2}, true};
    check(integer_position(negative, .25f, budget) == VectorFaceVertex{-2, -2},
          "native integer position floors negative fractions");
    const Curve tangent{{0, 0}, {5, 10}, {10, 0}, false};
    const auto roots = axis_roots(tangent, true, 5, false, budget);
    check(roots == std::vector<float>{.5f, .5f} && axis_roots(tangent, true, 5, true, budget).empty(),
          "zero discriminant keeps both roots and Region-only bias changes the queried axis");
    const Curve flat{{0, 5}, {123, 456}, {10, 5}, true};
    check(axis_roots(flat, true, 5, true, budget) == std::vector<float>{0, 1},
          "coincident linear axis emits endpoints and ignores bias");
    const Curve upper{{0, 0}, {0, 0}, {0, 134217727}, true};
    check(axis_roots(upper, true, 134217728, false, budget).empty(),
          "filter double root interval before narrowing a just-outside root to float1");
    const Curve loop{{0, 0}, {10, 10}, {0, 0}, false};
    const auto island = Scope::rectangle({4, 4, 6, 6});
    check(integer_position(loop, .5f, budget) == VectorFaceVertex{5, 5} && !curve_matches(loop, island, false, budget),
          "same-endpoint quadratic rectangle helper preserves native no-intersection branch");
    BinaryMask mask(96, 24);
    mask.set(32, 8);
    const auto selected = Scope::masked(mask, 16, {0, 0}, std::nullopt, budget);
    check(selected.bounds == VectorBounds{512, 128, 528, 144} && selected.point({512, 128}, budget) &&
              !selected.point({528, 128}, budget) && !selected.point({512, 144}, budget),
          "mask bind uses active-bit extent with native half-open raw mapping");
    check(curve_matches(line, selected, false, budget) && !curve_matches(line, selected, true, budget),
          "SC mask samples can hit an interior island while endpoints are outside");
    const Curve short_line{{0, 0}, {0, 0}, {15, 0}, true};
    BinaryMask little(2, 1);
    little.set(0, 0);
    const auto s = Scope::masked(little, 16, {0, 0}, {}, budget);
    check(curve_matches(short_line, s, true, budget),
          "n0 mask gate accepts All after endpoint checks without interior division or samples");
    BinaryMask empty(96, 24);
    empty.materialize_block(0, 0);
    const auto zero = Scope::masked(empty, 16, {0, 0}, {}, budget);
    check(zero.bounds == VectorBounds{} && !zero.point({0, 0}, budget) && !curve_matches(line, zero, false, budget),
          "allocated all-zero block does not invent active mask extent or unrestricted scope");
    BinaryMask translated(4, 4);
    translated.set(1, 2);
    const auto moved = Scope::masked(translated, 2.5, {-3, -6}, {}, budget);
    check(moved.bounds == VectorBounds{-1, -1, 2, 1} && moved.point({0, -1}, budget) && !moved.point({-1, -1}, budget),
          "noninteger forward scale and negative raw offsets use floor mapping in both directions");
    auto doc = retas_test::vector_line_fixture();
    auto archive = decode_vector_line_archive(decode_cel(doc).layers[0]);
    Graph graph(archive, budget);
    auto& lc = archive.lines[0].value;
    auto& mc = archive.models[0].value;
    const auto whole = Scope::rectangle({0, 0, 512, 384});
    check(graph.line_matches(lc, whole, true, budget) && graph.model_matches(mc, whole, false, budget),
          "LC and MC query use ordered graph geometry under saved gates");
    mc.scalars[0] = 1000;
    mc.scalars[2] = 1100;
    check(!graph.line_matches(lc, whole, false, budget),
          "stale saved MC center gate rejects even spatially visible SC");
    mc.scalars[0] = 0;
    mc.scalars[2] = 512;
    mc.subcurves.clear();
    check(!graph.model_matches(mc, whole, false, budget) && graph.model_matches(mc, whole, true, budget),
          "empty MC Any is false and All true after its saved bbox passes");
    lc.members.clear();
    check(!graph.line_matches(lc, whole, true, budget) && graph.line_matches(lc, Scope{}, false, budget),
          "configured empty LC differs from unrestricted LC short circuit");
    BinaryMask islands(12, 1);
    islands.set(0, 0);
    islands.set(10, 0);
    const auto gap = Scope::masked(islands, 16, {0, 0}, Rect{4, 0, 4, 1}, budget);
    mc.scalars = {64, 0, 128, 16, 64, 0, 128, 16};
    check(gap.bounds == VectorBounds{64, 0, 128, 16} && !gap.point({64, 0}, budget) &&
              graph.model_matches(mc, gap, true, budget),
          "native mask bind intersects its complete extent with the clip without rescanning clip-local active bits");
    BinaryMask accumulated(20001, 1);
    for (int x = 0; x < 20001; ++x)
        accumulated.set(x, 0);
    const auto overshoot = Scope::masked(accumulated, 16, {0, 0}, {}, budget);
    const Curve long_line{{0, 0}, {0, 0}, {320000, 0}, true};
    check(!curve_matches(long_line, overshoot, true, budget),
          "F32 accumulated mask samples extrapolate beyond t1 rather than using clamped node positions");
    std::stop_source stop;
    stop.request_stop();
    bool cancelled = false;
    try {
        (void)curve_matches(line, roi, false, {work, stop.get_token()});
    } catch (const std::runtime_error&) {
        cancelled = true;
    }
    check(cancelled, "probe cancellation rejects before further sampling");
    work = UINT64_MAX;
    bool limited = false;
    try {
        (void)roi.point({512, 128}, budget);
    } catch (const std::length_error&) {
        limited = true;
    }
    check(limited, "probe shares caller work cap and does not silently overrun it");
}
}  // namespace
int main() {
    try {
        probes();
        std::cout << checks << " vector scope probe behavior checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
