#include "../src/vector/geometry/vector_region_probe.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "vector_region_stencil_fixture.hpp"
#include <iostream>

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
    auto a = decode_vector_paint_archive(decode_cel(retas_test::vector_paint_fixture()).layers[0]);
    std::uint64_t work{};
    Budget budget{work, {}};
    PaintGraph g(a, budget);
    auto& outer = a.regions[0].value;
    check(g.axis_values(outer, 256, true, budget) == std::vector<int>{384, 128},
          "axis query preserves original SC order instead of sorting crossings");
    check(g.axis_values(outer, 128, true, budget) == std::vector<int>{128, 384, 384, 128},
          "coincident horizontal span keeps endpoint roots and duplicate occurrences");
    check(g.axis_values(outer, 385, true, budget).empty(),
          "saved Loop upper gate is half open before original span evaluation");
    check(g.classify(outer.outer, {256, 256}, budget) == 1 && g.classify(outer.outer, {127, 256}, budget) == 0,
          "native original-span parity classifies the interior and saved-bbox exterior");
    check(g.classify(outer.outer, {128, 128}, budget) == 2,
          "orthogonal equality fallback returns native boundary code2");
    check(g.contains(outer, {128, 128}, budget) && g.contains(outer, {384, 256}, budget) &&
              !g.contains(outer, {385, 256}, budget),
          "Region accepts both nonzero boundary classifiers while the saved upper bbox remains exclusive");
    const auto inside = Scope::rectangle({200, 200, 210, 210});
    check(g.rectangle_matches(outer, inside, false, budget) && !g.rectangle_matches(outer, inside, true, budget),
          "ROI center inside Region selects Any while saved-bbox containment controls All");
    check(g.rectangle_matches(outer, Scope::rectangle({128, 128, 385, 385}), true, budget),
          "All accepts saved Region bbox containment without geometry scanning");
    check(g.rectangle_matches(outer, Scope::rectangle({120, 120, 129, 129}), false, budget),
          "directed first head endpoint can accept a clipped Region query");
    check(g.rectangle_matches(outer, Scope::rectangle({240, 120, 250, 140}), false, budget),
          "axis crossing accepts when first head and ROI center are outside");
    check(!g.rectangle_matches(outer, Scope::rectangle({0, 0, 128, 128}), false, budget),
          "strict saved Region overlap rejects edge touching work rectangles");
    a.base.models[0].value.scalars[1] = 257;
    check(g.axis_values(outer, 256, true, budget).empty() && !g.contains(outer, {256, 256}, budget),
          "stale MC saved axis gate suppresses otherwise visible spans");
    a.base.models[0].value.scalars[1] = 128;
    // A separate native hole keeps original lane topology and saved gates.
    for (int i = 0; i < 4; ++i) {
        const std::array<VectorFaceVertex, 4> xy{{{192, 192}, {320, 192}, {320, 320}, {192, 320}}};
        a.base.vertices.push_back({4 + i, {xy[i].x, xy[i].y, {4 + i, 4 + (i + 3) % 4}}, {}});
        a.base.subcurves.push_back({4 + i, {4 + i, 4 + (i + 1) % 4, 0, 0, 1, {}}, {}});
    }
    auto model = a.base.models[0];
    model.index = 1;
    model.value.subcurves = {4, 5, 6, 7};
    model.value.scalars = {192, 192, 321, 321, 0, 0, 0, 0};
    a.base.models.push_back(model);
    a.loops.push_back({1, {{{1, 1}}, 0, {192, 192, 321, 321}, {}}, {}});
    a.regions[0].value.holes = {1};
    PaintGraph hole(a, budget);
    const auto& region = a.regions[0].value;
    check(hole.axis_values(region, 256, true, budget) == std::vector<int>{384, 128, 320, 192},
          "Region appends hole crossings after outer occurrences");
    check(!hole.contains(region, {256, 256}, budget) && hole.contains(region, {160, 256}, budget),
          "Region excludes hole interior while retaining the enclosing ring");
    check(!hole.rectangle_matches(region, inside, false, budget),
          "ROI completely inside a hole does not falsely accept by outer bbox");
    check(!hole.contains(region, {192, 192}, budget), "hole boundary nonzero classifier excludes the point");
    a.base.models[0].value.scalars[1] = 257;
    check(hole.axis_values(region, 256, true, budget).empty(),
          "nonempty outer bbox with zero outer roots returns before inspecting holes");
    a.base.models[0].value.scalars[1] = 128;
    a.regions[0].value.outer.archived_bounds = {};
    check(hole.axis_values(region, 256, true, budget) == std::vector<int>{320, 192},
          "empty saved outer bbox skips outer roots but retains hole roots");
    check(hole.contains(region, {-1024, -1024}, budget) && !hole.contains(region, {256, 256}, budget),
          "empty saved outer bbox denotes the exterior complement of holes");
    check(!hole.rectangle_matches(region, inside, false, budget) &&
              !hole.rectangle_matches(region, inside, true, budget) &&
              hole.rectangle_matches(region, Scope{}, false, budget),
          "configured empty Region query rejects while unconfigured context short circuits true");
    a.regions[0].value.outer.archived_bounds = {-128, -128, 513, 513};
    for (auto& v : a.base.vertices) {
        if (v.index < 4) {
            v.value.x -= 256;
            v.value.y -= 256;
        }
    }
    a.base.models[0].value.scalars = {-128, -128, 129, 129, 0, 0, 0, 0};
    a.regions[0].value.holes.clear();
    PaintGraph zero(a, budget);
    check(zero.rectangle_matches(region, Scope::rectangle({0, 0, 0, 0}), false, budget),
          "native Any retains zero-ROI center query when saved Region straddles origin");
    BinaryMask mask(32, 24);
    mask.set(8, 8);
    bool masked = false;
    try {
        (void)zero.rectangle_matches(region, Scope::masked(mask, 16, {0, 0}, {}, budget), false, budget);
    } catch (const std::invalid_argument&) {
        masked = true;
    }
    check(masked, "rectangle kernel rejects masks rather than substituting pixel containment for native stencil");
    std::stop_source stop;
    stop.request_stop();
    bool cancelled = false;
    try {
        (void)zero.contains(region, {0, 0}, {work, stop.get_token()});
    } catch (const std::runtime_error&) {
        cancelled = true;
    }
    check(cancelled, "Region queries observe caller cancellation before graph work");
    work = UINT64_MAX;
    bool limited = false;
    try {
        (void)zero.contains(region, {0, 0}, budget);
    } catch (const std::length_error&) {
        limited = true;
    }
    check(limited, "Region queries reject cumulative work overflow");
}
VectorPaintArchive square() {
    auto a = decode_vector_paint_archive(decode_cel(retas_test::vector_paint_fixture()).layers[0]);
    const std::array<VectorFaceVertex, 4> xy{{{0, 0}, {4095, 0}, {4095, 4095}, {0, 4095}}};
    for (int i = 0; i < 4; ++i) {
        a.base.vertices[i].value.x = xy[i].x;
        a.base.vertices[i].value.y = xy[i].y;
    }
    a.base.models[0].value.scalars = {0, 0, 4096, 4096, 0, 0, 0, 0};
    a.loops[0].value.archived_bounds = a.regions[0].value.outer.archived_bounds = {0, 0, 4096, 4096};
    return a;
}
void masked_probes() {
    auto a = square();
    std::uint64_t work{}, storage{};
    Budget budget{work, {}};
    PaintGraph graph(a, budget);
    const auto& region = a.regions[0].value;
    BinaryMask source(512, 512);
    for (int y = 0; y < 256; ++y)
        for (int x = 0; x < 256; ++x)
            source.set(x, y);
    const auto scope = Scope::masked(source, 16, {0, 0}, {}, budget);
    const auto stencil = graph.stencil(region, scope, 2304, storage, budget);
    check(stencil.block_present(0, 0) && stencil.block_present(0, 1) && !stencil.block_present(1, 0) &&
              !stencil.block_present(1, 1),
          "native polygon empty maxY row advances cursor and retains a present-zero bottom block");
    bool literal = true;
    std::uint64_t count{};
    for (int y = 0; y < 512; ++y)
        for (int x = 0; x < 512; ++x) {
            const bool bit = stencil.test(x, y);
            count += bit;
            literal = literal && (bit == (x < 255 && y < 255));
        }
    check(literal && count == 65025, "edgeFlag0 original-span stencil has exact half-open255 squared selected pixels");
    check(graph.matches(region, scope, false, 2304, storage, budget) &&
              !graph.matches(region, scope, true, 2304, storage, budget),
          "native All tests allocated envelopes before logical subset, unlike Any bit intersection");
    source.materialize_block(0, 1);
    const auto complete = Scope::masked(source, 16, {0, 0}, {}, budget);
    check(graph.matches(region, complete, true, 2304, storage, budget),
          "covering the zero tail's physical envelope makes native All accept without selecting more pixels");
    const auto shifted = Scope::masked(source, 16, {16, 32}, {}, budget);
    const auto moved = graph.stencil(region, shifted, 2304, storage, budget);
    literal = true;
    count = 0;
    for (int y = 0; y < 512; ++y)
        for (int x = 0; x < 512; ++x) {
            const bool bit = moved.test(x, y);
            count += bit;
            literal = literal && (bit == (x < 254 && y < 253));
        }
    check(literal && count == 64262,
          "integer raw offset maps clipped original-span stencil with exact negative floor domain");
    auto triangle = square();
    triangle.base.models[0].value.subcurves = {0, 1, 2};
    triangle.base.subcurves[2].value.vertex_b = 0;
    PaintGraph tri(triangle, budget);
    BinaryMask stray(512, 512);
    stray.set(0, 200);
    stray.set(200, 0);
    const auto clipped = Scope::masked(stray, 16, {0, 0}, Rect{0, 200, 1, 1}, budget);
    check(clipped.bounds == VectorBounds{0, 3200, 16, 3216} &&
              tri.matches(triangle.regions[0].value, clipped, false, 2304, storage, budget),
          "selection optional clip is only a coarse bbox gate and does not erase original mask bits outside it");
    stray.set(200, 0, false);
    const auto inside_hole = Scope::masked(stray, 16, {0, 0}, Rect{0, 200, 1, 1}, budget);
    check(!tri.matches(triangle.regions[0].value, inside_hole, false, 2304, storage, budget),
          "remaining mask bit outside triangular stencil yields no Any hit");
    auto stale = square();
    stale.base.models[0].value.scalars = {10000, 10000, 10001, 10001, 0, 0, 0, 0};
    PaintGraph missing(stale, budget);
    const auto no = missing.stencil(stale.regions[0].value, scope, 2304, storage, budget);
    check(!no.block_present(0, 0) && !missing.matches(stale.regions[0].value, scope, true, 2304, storage, budget),
          "saved MC gates suppress geometry and absent stencil All remains nonvacuously false");
    // Oversized cached bbox permits a center-confirmed no-point RectFill block.
    auto enclosing = square();
    for (auto& v : enclosing.base.vertices) {
        v.value.x = v.value.x ? 5000 : -100;
        v.value.y = v.value.y ? 5000 : -100;
    }
    enclosing.base.models[0].value.scalars = {-100, -100, 5001, 5001, 0, 0, 0, 0};
    enclosing.loops[0].value.archived_bounds = {-100, -100, 5001, 5001};
    enclosing.regions[0].value.outer.archived_bounds = {0, 0, 4096, 4096};
    PaintGraph fallback(enclosing, budget);
    BinaryMask carrier(512, 512);
    for (int y = 0; y < 256; ++y)
        for (int x = 0; x < 256; ++x)
            carrier.set(x, y);
    const auto carrier_scope = Scope::masked(carrier, 16, {0, 0}, {}, budget);
    const auto full = fallback.stencil(enclosing.regions[0].value, carrier_scope, 2304, storage, budget);
    check(full.block_present(0, 0) && !full.block_present(1, 0) && !full.block_present(0, 1) &&
              !full.block_present(1, 1) && full.test(255, 255) && full.test(0, 0) &&
              fallback.matches(enclosing.regions[0].value, carrier_scope, true, 2304, storage, budget),
          "center-confirmed no-point RectFill uses its own full-block writer including right/bottom pixels");
    {
        auto wrapped = square();
        for (auto& v : wrapped.base.vertices) {
            v.value.x = v.value.x ? 134217720 : 134217680;
            v.value.y = v.value.y ? 134217720 : 134217680;
        }
        wrapped.base.models[0].value.scalars = {134217680, 134217680, 134217721, 134217721, 0, 0, 0, 0};
        wrapped.loops[0].value.archived_bounds =
            wrapped.regions[0].value.outer.archived_bounds = {INT32_MIN, INT32_MIN, 134217721, 134217721};
        PaintGraph wrapped_graph(wrapped, budget);
        BinaryMask tiny(1, 1);
        tiny.set(0, 0);
        const auto translated = Scope::masked(tiny, 16, {134217696, 134217696}, {}, budget);
        const auto empty = wrapped_graph.stencil(wrapped.regions[0].value, translated, 2304, storage, budget);
        check(
            !empty.block_present(0, 0) &&
                !wrapped_graph.matches(wrapped.regions[0].value, translated, false, 2304, storage, budget),
            "saved bbox inverse subtraction wraps32 before floor and can yield empty native draw rather than false RectFill acceptance");
    }
    {
        auto wrapped = square();
        for (auto& v : wrapped.base.vertices) {
            v.value.x = v.value.x ? -24 : -56;
            v.value.y = v.value.y ? -24 : -56;
        }
        wrapped.base.models[0].value.scalars = {-56, -56, -23, -23, 0, 0, 0, 0};
        wrapped.loops[0].value.archived_bounds =
            wrapped.regions[0].value.outer.archived_bounds = {-40, -40, 2147483617, 2147483617};
        PaintGraph wrapped_graph(wrapped, budget);
        BinaryMask tiny(1, 1);
        tiny.set(0, 0);
        const auto translated = Scope::masked(tiny, 16, {2147483600, 2147483600}, {}, budget);
        const auto candidate = wrapped_graph.stencil(wrapped.regions[0].value, translated, 2304, storage, budget);
        check(
            candidate.block_present(0, 0) && candidate.test(0, 0) &&
                wrapped_graph.matches(wrapped.regions[0].value, translated, false, 2304, storage, budget),
            "native RectFill center wraps DWORD addition before signed division, preserving original-span acceptance under large integer transfer");
    }
    std::stop_source stop;
    stop.request_stop();
    bool cancelled = false;
    try {
        (void)graph.stencil(region, scope, 2304, storage, {work, stop.get_token()});
    } catch (const std::runtime_error&) {
        cancelled = true;
    }
    check(cancelled, "stencil queries honor caller stop token before scratch allocation");
    bool transfer = false;
    auto fractional = scope;
    fractional.offset = {1, 0};
    try {
        (void)graph.stencil(region, fractional, 2304, storage, budget);
    } catch (const std::invalid_argument&) {
        transfer = true;
    }
    check(transfer, "unclosed fractional matrix transfer refuses rather than assuming integer floor equivalence");
    bool limited = false;
    storage = std::uint64_t(PTRDIFF_MAX);
    try {
        (void)graph.stencil(region, scope, 2304, storage, budget);
    } catch (const std::length_error&) {
        limited = true;
    }
    check(limited, "stencil storage overflow includes the caller’s live allocation");
}

void literal_stencils() {
    for (const auto& c : retas_test::region_stencil::cases) {
        auto a = retas_test::region_stencil::fixture(c);
        const auto before = encode_vector_paint_archive(a);
        std::uint64_t work{}, storage{};
        Budget budget{work, {}};
        PaintGraph graph(a, budget);
        BinaryMask carrier(c.width, c.height);
        for (int y = 0; y < c.height; ++y)
            for (int x = 0; x < c.width; ++x)
                carrier.set(x, y);
        const auto scope = Scope::masked(carrier, 16, c.offset, {}, budget);
        const auto out = graph.stencil(a.regions[0].value, scope, 2304, storage, budget);
        std::vector<int> bits;
        std::vector<std::array<int, 2>> blocks;
        for (int y = 0; y < c.height; ++y)
            for (int x = 0; x < c.width; ++x)
                if (out.test(x, y))
                    bits.push_back(y * c.width + x);
        for (int ty = 0; ty * 256 < c.height; ++ty)
            for (int tx = 0; tx * 256 < c.width; ++tx)
                if (out.block_present(tx, ty))
                    blocks.push_back({tx, ty});
        check(bits == c.bits,
              "complete quadratic/lens/hole selected-bit list matches independent native step72 literals");
        check(blocks == c.blocks, "cross-block integer-offset physical stencil ownership matches independent literals");
        check(graph.matches(a.regions[0].value, scope, false, 2304, storage, budget) == c.any,
              "native masked Region Any matches independent original-span stencil");
        check(graph.matches(a.regions[0].value, scope, true, 2304, storage, budget) == c.all,
              "native masked Region All matches independent saved/physical containment gates");
        check(encode_vector_paint_archive(a) == before,
              "raw Region stencil does not modify any archived scalar, flags, topology or opaque suffix");
    }
}

}  // namespace
int main() {
    try {
        probes();
        masked_probes();
        literal_stencils();
        std::cout << checks << " raw Region query checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
