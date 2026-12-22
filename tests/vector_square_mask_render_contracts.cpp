#include "../src/vector/render/vector_square_mask_render.hpp"
#include "retas/vector_color_metadata.hpp"
#include <bit>
#include <cstdlib>
#include <iostream>
#include <new>

namespace allocation_watch {
bool enabled{};
std::size_t count{};
std::stop_source* stop{};
}  // namespace allocation_watch
void* operator new(std::size_t n) {
    if (allocation_watch::enabled && n >= 16384) {
        ++allocation_watch::count;
        if (allocation_watch::stop)
            allocation_watch::stop->request_stop();
    }
    if (void* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}

namespace {
using namespace retas;
using namespace retas::vector_render_detail;
int checks{};
void check(bool pass, const char* reason) {
    ++checks;
    if (!pass)
        throw std::runtime_error(reason);
}
template <class F> bool exact(const BinaryMask& mask, F expected) {
    bool match = true;
    for (int y = 0; y < mask.height(); ++y)
        for (int x = 0; x < mask.width(); ++x)
            match &= mask.test(x, y) == expected(x, y);
    return match;
}
VectorRenderContext context(int width = 64, int height = 32) {
    VectorRenderContext out;
    out.width = width;
    out.height = height;
    out.depth = 1;
    out.resolution = 72;
    out.clip = VectorBounds{0, 0, width, height};
    return out;
}
StoredLinePlane source(VectorLineSpan span) {
    StoredLinePlane out;
    out.lines.strokes = {{0, 0, {std::move(span)}}};
    out.line_bounds = {{-65536, -65536, 65536, 65536}};
    out.model_bounds = {{0, out.line_bounds[0]}};
    return out;
}
VectorLineSpan baseline(float radius = 32) {
    VectorLineSpan out;
    out.model_index = 0;
    out.subcurve_index = 0;
    out.start = {192, 128};
    out.control = {352, 128};
    out.end = {512, 128};
    out.linear = false;
    out.fixed_width = true;
    out.half_width = radius;
    return out;
}
Layer actual_source(bool pressure) {
    Layer owner;
    owner.family = 0x20000200;
    owner.common = make_document(64, 32, 32, 72).layers[0].common;
    VectorLineArchive a;
    a.high_water.fill(-1);
    a.vertices = {{0, {192, 128, {0}}, {0xa0}}, {1, {512, 128, {0}}, {0xa1}}};
    VectorSubcurve sc{0, 1, 352, 128, 0, {}};
    const std::array<unsigned, 6> scales{0x3f000000, 0x3ecccccd, 0x3eb851ec, 0x3e8f5c29, 0x3e23d70a, 0};
    const std::array<unsigned, 6> parameters{0, 0x3e4ccccd, 0x3f04cccd, 0x3f426666, 0x3f6b3333, 0x3f800000};
    if (pressure)
        for (int i = 0; i < 6; ++i) {
            sc.scales.push_back(i);
            a.scales.push_back({i, {scales[std::size_t(i)], parameters[std::size_t(i)]}, {}});
        }
    a.subcurves = {{0, sc, {0xb0}}};
    VectorModelCurve m;
    m.flags = pressure ? 0u : 2u;
    m.line = 0;
    m.targets = {-1, -1};
    m.crosspoints = {-1, -1};
    m.subcurves = {0};
    m.scalars = {192, 128, 513, 129, 159, 95, 546, 162};
    a.models = {{0, m, {0xc0}}};
    VectorLine lc;
    lc.members = {{0, 1}};
    lc.half_width_bits = 0x42000000;
    lc.color = 0;
    lc.archived_bounds = {159, 95, 546, 162};
    a.lines = {{0, lc, {0xd0}}};
    a.high_water = {1, pressure ? 5 : -1, 0, 0, -1, 0};
    owner.specific = encode_vector_line_archive(a);
    Plane p;
    p.family = 0x21210001;
    p.common = owner.common;
    p.common.resolution *= 16;
    p.common.width = p.common.height = p.common.depth = 0;
    Writer t, l, w;
    t.i32(2);
    t.i32(0);
    t.i32(1);
    t.i32(1);
    t.i32(0);
    t.u8(0xe0);
    l.i32(1);
    l.i32(0);
    l.u8(0xe1);
    w.section(t.data);
    w.section(l.data);
    w.u8(0xe2);
    p.specific = w.data;
    owner.planes = {p};
    return owner;
}
void full_baselines() {
    for (bool variable : {false, true}) {
        const auto owner = actual_source(variable);
        const auto wire = owner.specific, plane = owner.planes[0].specific;
        const auto projected = decode_stored_line_planes(owner).front();
        const auto r = render_stored_line_square_mask_1x(projected, context());
        check(exact(r.mask,
                    [&](int x, int y) {
                        return variable ? ((y == 7 && x >= 11 && x <= 12) || (y == 8 && x >= 11 && x <= 32))
                                        : (y >= 6 && y <= 9 && x >= 10 && x <= 33);
                    }),
              "actual saved main-SC fixed/pressure Square equals independent complete integer mask literal");
        check(owner.specific == wire && owner.planes[0].specific == plane,
              "Square renderer preserves complete source wire, suffixes and child lists");
        check(r.trace_clip == VectorBounds{0, 0, 64, 32} && r.draw_clip == r.trace_clip && r.mask.block_present(0, 0),
              "Square uses original clip without Circle inflate and native materialized block");
        const auto aggregate = render_stored_line_square_mask_1x(projected, context(), {1234, 4321});
        check(aggregate.costs.storage == r.costs.storage + 1234 && aggregate.costs.work == r.costs.work + 4321,
              "previous source and projection resources remain cumulative");
    }
    for (float radius : {4.f, 8.f, 12.f, 16.f, 24.f, 32.f, std::bit_cast<float>(0x42356ad6u)}) {
        const auto r = render_stored_line_square_mask_1x(source(baseline(radius)), context());
        const int width = std::max(1, int(std::trunc(double(radius) / 8))), half = width / 2;
        check(exact(r.mask,
                    [&](int x, int y) {
                        return y >= 8 - half && y < 8 - half + width && x >= 12 - half && x < 32 - half + width;
                    }),
              "half-radius/Alt/physical F32 radius produces exact asymmetric integer Square width");
    }
}
void negative_and_clips() {
    auto span = baseline();
    span.start.x = -64;
    span.control.x = 96;
    span.end.x = 256;
    const auto r = render_stored_line_square_mask_1x(source(span), context());
    check(exact(r.mask, [](int x, int y) { return y >= 6 && y <= 9 && x <= 17; }),
          "negative raw quadratic rounding and pixel trunc preserve actual clipped full Square literal");
    span = {};
    span.model_index = 0;
    span.start = {-16, 32};
    span.control = {-8, 32};
    span.end = {0, 32};
    span.linear = true;
    span.fixed_width = false;
    span.half_width = 32;
    span.width_nodes = {{0, .5}, {1, 0}};
    auto c = context(8, 8);
    c.clip = VectorBounds{-5, -5, 8, 8};
    const auto q = render_stored_line_square_mask_1x(source(span), c);
    check(exact(q.mask, [](int x, int y) { return x == 0 && (y == 1 || y == 2); }),
          "linear pressure uses +.5/trunc raw samples then trunc pixel coordinates before zero-major pressure replay");
    check(q.draw_clip == VectorBounds{0, 0, 8, 8} && q.trace_clip == *c.clip,
          "540B90 intersects negative original trace with physical bitmap before controller binding");
    auto s = source(baseline());
    c = context();
    c.clip = VectorBounds{13, 8, 18, 9};
    const auto clipped = render_stored_line_square_mask_1x(s, c);
    check(exact(clipped.mask, [](int x, int y) { return y == 8 && x >= 13 && x < 18; }),
          "Square writes half-open original clip, never Circle expanded pixels");
    c.clip = VectorBounds{100, 100, 110, 110};
    const auto fallback = render_stored_line_square_mask_1x(s, c);
    check(exact(fallback.mask, [](int x, int y) { return y >= 6 && y <= 9 && x >= 10 && x <= 33; }) &&
              fallback.draw_clip == VectorBounds{0, 0, 64, 32},
          "disjoint trace retains physical GetRect because SDK failed intersection does not mutate destination");
    c.clip = VectorBounds{13, 8, 13, 9};
    const auto degenerate = render_stored_line_square_mask_1x(s, c);
    check(exact(degenerate.mask, [](int x, int y) { return y >= 6 && y <= 9 && x >= 10 && x <= 33; }) &&
              degenerate.draw_clip == VectorBounds{0, 0, 64, 32},
          "degenerate trace also retains physical GetRect");
}
void sampler_and_sdk_literals() {
    auto curve = baseline(8);
    curve.start = {32, 64};
    curve.control = {80, 112};
    curve.end = {128, 64};
    const auto q = render_stored_line_square_mask_1x(source(curve), context(16, 16));
    check(exact(q.mask,
                [](int x, int y) { return (y == 4 && (x == 2 || x == 7 || x == 8)) || (y == 5 && x >= 3 && x <= 6); }),
          "count3 F32 parameter/QWORD quadratic products and Bresenham tie match independent complete literal");
    auto dense = baseline(8);
    dense.start = {0, 128};
    dense.control = {8000, 128};
    dense.end = {16000, 128};
    dense.fixed_width = false;
    for (int i = 0; i < 4096; ++i)
        dense.width_nodes.push_back({double(float(double(i) / 4095)), 1});
    const auto dense_source = source(dense);
    const auto dense_context = context(8192, 16);
    const auto dense_mask = render_stored_line_square_mask_1x(dense_source, dense_context);
    check(exact(dense_mask.mask, [](int x, int y) { return y == 8 && x <= 1000; }),
          "4096-knot actual pressure cursor retains complete constant-pressure quadratic literal across 445 samples");
    bool exhausted = false;
    allocation_watch::enabled = true;
    allocation_watch::count = 0;
    try {
        (void)render_stored_line_square_mask_1x(dense_source, dense_context,
                                                {0, UINT64_MAX - dense_mask.costs.work + 1});
    } catch (const std::length_error&) {
        exhausted = true;
    }
    allocation_watch::enabled = false;
    check(exhausted && allocation_watch::count == 0,
          "dense pressure exact one-less work rejects before any large sample or bitmap allocation");
    struct Literal {
        double x, y, r;
        VectorBounds clip;
        std::array<unsigned, 8> rows;
    };
    const std::array<Literal, 8> cases{{{2.75, 3.25, .5, {0, 0, 8, 8}, {0, 0, 0, 0x20, 0, 0, 0, 0}},
                                        {2.75, 3.25, .25, {0, 0, 8, 8}, {0, 0, 0, 0x20, 0, 0, 0, 0}},
                                        {3.5, 3.5, 1.5, {0, 0, 8, 8}, {0, 0, 0x38, 0x38, 0x38, 0, 0, 0}},
                                        {3.5, 3.5, 1, {0, 0, 8, 8}, {0, 0, 0x30, 0x30, 0, 0, 0, 0}},
                                        {-.25, 1.75, .5, {0, 0, 8, 8}, {0, 0x80, 0, 0, 0, 0, 0, 0}},
                                        {-1.25, 1.75, 1.5, {0, 0, 8, 8}, {0x80, 0x80, 0x80, 0, 0, 0, 0, 0}},
                                        {3.5, 3.5, 1.5, {0, 0, 4, 8}, {0, 0, 0x30, 0x30, 0x30, 0, 0, 0}},
                                        {-1.25, 1.75, .5, {0, 0, 8, 8}, {0, 0, 0, 0, 0, 0, 0, 0}}}};
    for (const auto& literal : cases) {
        auto a = baseline(float(literal.r * 16));
        a.linear = true;
        a.start = a.control = a.end = {literal.x * 16, literal.y * 16};
        auto c = context(8, 8);
        c.clip = literal.clip;
        const auto r = render_stored_line_square_mask_1x(source(a), c);
        check(exact(r.mask, [&](int x, int y) { return (literal.rows[std::size_t(y)] & (0x80u >> x)) != 0; }),
              "independent SDK Square truncation/odd halfwidth/negative center/half-open clip full eight-row literal");
    }
}
void gates_and_cp() {
    const auto good = source(baseline());
    for (int which : {0, 1}) {
        auto s = good;
        if (which == 0)
            s.line_bounds[0] = {5000, 5000, 5001, 5001};
        else
            s.model_bounds[0] = {5000, 5000, 5001, 5001};
        const auto r = render_stored_line_square_mask_1x(s, context());
        check(exact(r.mask, [](int, int) { return false; }) && !r.mask.block_present(0, 0),
              "original saved LC/MC gate rejects actual stored SC without regeneration");
    }
    auto s = good;
    s.line_bounds[0] = {300, 100, 200, 160};
    s.model_bounds[0] = s.line_bounds[0];
    const auto r = render_stored_line_square_mask_1x(s, context());
    check(exact(r.mask, [](int x, int y) { return y >= 6 && y <= 9 && x >= 10 && x <= 33; }),
          "native LC/MC four-comparison gate can admit inverted cache inside the raw clip");
    s = good;
    VectorEndpointProfile p;
    p.first_kind = 2;
    p.second_kind = 1;
    p.point0 = {32, 16};
    p.control0 = {64, 32};
    p.middle = {96, 32};
    p.point2 = {128, 16};
    p.first_trim = p.second_trim = 1;
    s.line_profiles = {{{p}, {p}}};
    const auto with_cp = render_stored_line_square_mask_1x(s, context());
    check(exact(with_cp.mask, [](int x, int y) { return y >= 6 && y <= 9 && x >= 10 && x <= 33; }),
          "saved CP bounds remain valid gates but Square emits no CP cap polygon and applies no CP body trims");
    auto silent = baseline();
    silent.start = {10000, 10000};
    silent.control = {10010, 10000};
    silent.end = {10020, 10000};
    s = source(silent);
    const auto sc = render_stored_line_square_mask_1x(s, context());
    check(!sc.mask.block_present(0, 0), "native SC analytic bound is tested after broad saved LC/MC caches");
    auto zero = baseline(0);
    zero.linear = true;
    zero.start = zero.control = zero.end = {48, 48};
    s = source(zero);
    const auto click = render_stored_line_square_mask_1x(s, context(8, 8));
    check(exact(click.mask, [](int x, int y) { return x == 3 && y == 3; }),
          "Square scalarNULL and width clamp emit one pixel for zero radius and zero-major segment");
}
void block_ownership() {
    auto a = baseline(8);
    a.linear = true;
    a.start = a.control = a.end = {4080, 32};
    auto c = context(512, 256);
    const auto r = render_stored_line_square_mask_1x(source(a), c);
    check(exact(r.mask, [](int x, int y) { return x == 255 && y == 2; }) && r.mask.block_present(0, 0) &&
              r.mask.block_present(1, 0),
          "SDK last-pixel NextCursorX allocates untouched zero block at x256");
    c.width = 256;
    c.clip = VectorBounds{0, 0, 256, 256};
    const auto no_spill = render_stored_line_square_mask_1x(source(a), c);
    check(no_spill.mask.block_present(0, 0) && !no_spill.mask.block_present(1, 0),
          "physical width256 suppresses cursor-only neighbor allocation");
    BinaryMask mask(300, 256);
    mask.set(10, 10);
    mask.set(280, 10);
    StoredLineCacheCosts costs;
    square_mask_detail::clear_rect(mask, {0, 0, 300, 256}, costs);
    check(!mask.block_present(0, 0) && mask.block_present(1, 0) && exact(mask, [](int, int) { return false; }),
          "once ClrRect releases full padded block but retains partial logical-edge empty handle");
    square_mask_detail::clear_rect(mask, {256, 0, 512, 256}, costs);
    check(!mask.block_present(1, 0), "explicit full padded edge clear releases its remaining handle");
    mask = BinaryMask(512, 256);
    mask.set(20, 20);
    mask.set(250, 250);
    square_mask_detail::clear_rect(mask, {10, 10, 40, 40}, costs);
    check(mask.block_present(0, 0) && !mask.test(20, 20) && mask.test(250, 250) && !mask.block_present(1, 0),
          "partial clear preserves other bits and absent blocks without cursor spill");
    mask.set(0, 0);
    square_mask_detail::clear_rect(mask, {-20, -20, 1, 1}, costs);
    check(!mask.test(0, 0) && mask.block_present(0, 0),
          "negative clear clip uses bounded native truncated block enumeration");
    const auto pixels = mask;
    auto exhausted = StoredLineCacheCosts{0, UINT64_MAX};
    bool rejected{};
    try {
        square_mask_detail::clear_rect(mask, {0, 0, 512, 256}, exhausted);
    } catch (const std::length_error&) {
        rejected = true;
    }
    check(rejected && mask.test(250, 250) == pixels.test(250, 250) &&
              mask.block_present(0, 0) == pixels.block_present(0, 0),
          "clear resource failure precedes all bit/handle mutation");
}
void resources_and_stop() {
    auto s = source(baseline());
    const auto c = context(8192, 64);
    const auto valid = render_stored_line_square_mask_1x(s, c).costs;
    for (int n = 0; n < 8; ++n) {
        auto bad = c;
        StoredLineCacheCosts previous;
        if (n == 0)
            previous.storage = std::uint64_t(PTRDIFF_MAX);
        if (n == 1)
            previous.work = UINT64_MAX;
        if (n == 2)
            previous.work = UINT64_MAX - valid.work + 1;
        if (n == 3)
            previous.storage = std::uint64_t(PTRDIFF_MAX) - valid.storage + 1;
        if (n == 4)
            bad.depth = 32;
        if (n == 5)
            bad.oversample = 2;
        if (n == 6)
            bad.origin = {1, 0};
        if (n == 7)
            bad.clip.reset();
        bool rejected{};
        allocation_watch::enabled = true;
        allocation_watch::count = 0;
        try {
            (void)render_stored_line_square_mask_1x(s, bad, previous);
        } catch (const std::exception&) {
            rejected = true;
        }
        allocation_watch::enabled = false;
        check(rejected && allocation_watch::count == 0,
              "invalid context and exact one-less cumulative budgets reject before packed bitmap allocation");
    }
    const auto exact_cost =
        render_stored_line_square_mask_1x(s, c, {std::uint64_t(PTRDIFF_MAX) - valid.storage, UINT64_MAX - valid.work});
    check(exact_cost.costs.storage == std::uint64_t(PTRDIFF_MAX) && exact_cost.costs.work == UINT64_MAX,
          "exact remaining storage/work allowance succeeds through actual draw");
    std::stop_source cancelled;
    cancelled.request_stop();
    bool rejected{};
    try {
        (void)render_stored_line_square_mask_1x(s, c, {}, cancelled.get_token());
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    check(rejected, "pre-cancelled Square returns no published mask");
    std::stop_source during;
    allocation_watch::enabled = true;
    allocation_watch::count = 0;
    allocation_watch::stop = &during;
    rejected = false;
    try {
        (void)render_stored_line_square_mask_1x(s, c, {}, during.get_token());
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    allocation_watch::enabled = false;
    allocation_watch::stop = nullptr;
    check(rejected && during.stop_requested() && allocation_watch::count == 1,
          "cancellation delivered during packed bitmap allocation is observed before publication");
    auto empty = render_stored_line_square_mask_1x(StoredLinePlane{}, context());
    check(!empty.mask.block_present(0, 0) && exact(empty.mask, [](int, int) { return false; }),
          "empty validated source keeps native block absent");
}
void group4x() {
    auto span = baseline(2);
    span.start = {32, 32};
    span.control = {64, 32};
    span.end = {96, 32};
    span.linear = true;
    auto c = context(64, 64);
    c.base_scale = 4;
    c.resolution = 576;
    const auto r = render_stored_line_square_eraser_mask_4x(source(span), c);
    check(exact(r.mask, [](int x, int y) { return x >= 6 && x < 26 && y >= 6 && y < 10; }),
          "Whole Region Square actualraw4 scalar2 complete24.8 independent literal");
    check(r.draw_clip == r.trace_clip && r.mask.block_present(0, 0),
          "Whole Square keeps original clip and one native context");
    span.half_width = 1;
    span.start = {320, 320};
    span.control = {322, 320};
    span.end = {324, 320};
    span.fixed_width = false;
    span.width_nodes = {{0, .5}, {1, .5}};
    c = context(128, 128);
    c.base_scale = 4;
    c.resolution = 576;
    const auto pressured = render_stored_line_square_eraser_mask_4x(source(span), c);
    check(exact(pressured.mask, [](int x, int y) { return x >= 78 && x < 83 && y >= 78 && y < 82; }),
          "4x scalar2 clamps actual pressure product while original radius controls spacing");
    for (int n = 0; n < 5; ++n) {
        auto bad = c;
        StoredLineCacheCosts previous;
        if (n == 0)
            bad.base_scale = 0;
        if (n == 1)
            bad.width = 0;
        if (n == 2)
            bad.origin = {1, 0};
        if (n == 3)
            previous.storage = std::uint64_t(PTRDIFF_MAX);
        if (n == 4)
            previous.work = UINT64_MAX;
        bool rejected{};
        try {
            (void)render_stored_line_square_eraser_mask_4x(source(span), bad, previous);
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected, "4x Square explicit profile and cumulative limits reject without output");
    }
}

}  // namespace
int main() {
    try {
        full_baselines();
        negative_and_clips();
        sampler_and_sdk_literals();
        gates_and_cp();
        block_ownership();
        resources_and_stop();
        group4x();
        std::cout << checks << " Square stored mask checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
