#include "../src/vector/render/vector_mask_render.hpp"
#include <algorithm>
#include <bit>
#include <cstdlib>
#include <new>
#include <iostream>

namespace {
using namespace retas;
using namespace retas::vector_render_detail;
int checks{};
std::stop_source* allocation_stop{};
std::size_t cancel_allocation_size{};
bool cancellation_hit{};
void check(bool value, const char* reason) {
    ++checks;
    if (!value)
        throw std::runtime_error(reason);
}
void refs(Writer& w, const std::vector<int>& ids) {
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
}
Layer source(std::vector<std::uint64_t> colors = {0x0001000033337777ull}, int ax = 16, int bx = 48,
             bool profiles = false) {
    auto owner = make_document(20, 16, 32).layers[0];
    owner.family = 0x20000200;
    owner.planes.clear();
    VectorLineArchive a;
    a.high_water.fill(-1);
    std::vector<int> vertices, models, lines;
    for (std::size_t i = 0; i < colors.size(); ++i) {
        const int av = int(2 * i), bv = av + 1, mc = int(i);
        a.vertices.push_back({av, {ax, 32, {mc}}, {0x91}});
        a.vertices.push_back({bv, {bx, 32, {mc}}, {0x92}});
        vertices.insert(vertices.end(), {av, bv});
        a.subcurves.push_back({mc, {av, bv, (ax + bx) / 2, 32, mc, {}}, {0x93}});
        VectorModelCurve m;
        m.subcurves = {mc};
        m.flags = 3;
        m.line = mc;
        m.targets = {-1, -1};
        m.crosspoints = {-1, -1};
        m.scalars = {ax, 32, bx + 1, 33, ax - 8, 24, bx + 9, 41};
        if (profiles) {
            m.crosspoints = {0, 1};
            m.scalars[4] = 0;
        }
        a.models.push_back({mc, m, {0x94}});
        models.push_back(mc);
        VectorLine lc;
        lc.members = {{mc, 1}};
        lc.half_width_bits = 0x41000000;
        lc.color = colors[i];
        lc.archived_bounds = {profiles ? 0 : ax - 8, 24, bx + 9, 41};
        a.lines.push_back({mc, lc, {0x95}});
        lines.push_back(mc);
    }
    if (profiles) {
        VectorCrosspoint start, end;
        start.words = {2, 2, 0, 0, 32, 40, 0, 40, 0, 32, 0, 24, 32, 24};
        end.words = {0, 0, 0, 0, 64, 24, 0, 0, 0, 0, 0, 0, 64, 40};
        a.crosspoints = {{0, start, {0x96}}, {1, end, {0x97}}};
        a.high_water[4] = 1;
    }
    a.high_water[0] = int(vertices.size()) - 1;
    a.high_water[2] = a.high_water[3] = a.high_water[5] = int(colors.size()) - 1;
    Plane p;
    p.family = 0x21210001;
    p.common = owner.common;
    p.common.width = p.common.height = p.common.depth = 0;
    p.common.resolution *= 16;
    Writer top, lc, body;
    refs(top, vertices);
    refs(top, models);
    refs(lc, lines);
    body.section(top.data);
    body.section(lc.data);
    p.specific = body.data;
    owner.planes = {p};
    owner.specific = encode_vector_line_archive(a);
    return owner;
}
VectorRenderContext context(const StoredLinePlane& p, int width = 80) {
    const auto b = p.line_bounds.front();
    const auto toward = [](int v) { return int(std::trunc(double(v) / 4)); };
    return {width,
            64,
            1,
            576,
            4,
            {},
            VectorBounds{toward(b.left) - 1, toward(b.top) - 1, toward(b.right) + 1, toward(b.bottom) + 1},
            1};
}
template <class F> bool all_bits(const BinaryMask& mask, F expected) {
    for (int y = 0; y < mask.height(); ++y)
        for (int x = 0; x < mask.width(); ++x)
            if (mask.test(x, y) != expected(x, y))
                return false;
    return true;
}
bool rounded(int x, int y) {
    return y == 6 ? (x >= 3 && x <= 12) : y >= 7 && y <= 9 ? (x >= 2 && x <= 13) : y == 10 && (x >= 4 && x <= 12);
}
bool profiled(int x, int y) {
    return y == 6             ? (x >= 2 && x <= 16)
           : y == 7 || y == 8 ? (x >= 0 && x <= 16)
           : y == 9           ? (x >= 2 && x <= 16)
                              : y == 10 && (x >= 8 && x <= 16);
}
// Literal source produced by5CA790/5CCD20/5CA950 for accepted192,128→512,128,
// fixedH32, quadratic-control352,128. Saved mainLC excludes auxiliary dirty.
// This fixture records the actual native raw16 graph, not a resized4x mask.
Layer circle_source(std::vector<std::uint64_t> colors = {0xffff000000000000ull}) {
    auto owner = source(colors);
    owner.common.width = 65;
    owner.common.height = 33;
    auto a = decode_vector_line_archive(owner);
    for (auto& v : a.vertices)
        v.value.x = v.value.x == 16 ? 192 : 512, v.value.y = 128;
    for (auto& sc : a.subcurves)
        sc.value.control_x = 352, sc.value.control_y = 128;
    for (auto& m : a.models) {
        m.value.flags = 2;
        m.value.scalars = {192, 128, 513, 129, 160, 96, 545, 161};
    }
    for (auto& lc : a.lines) {
        lc.value.half_width_bits = 0x42000000;
        lc.value.archived_bounds = {160, 96, 545, 161};
    }
    owner.specific = encode_vector_line_archive(a);
    return owner;
}
VectorRenderContext circle_context() {
    return {65, 33, 1, 144, 16, {}, VectorBounds{8, 4, 35, 11}, 1};
}
bool circle_bits(int x, int y) {
    return y == 6 ? (x >= 11 && x <= 32) : y >= 7 && y <= 9 ? (x >= 10 && x <= 33) : y == 10 && (x >= 12 && x <= 32);
}
}  // namespace
void* operator new(std::size_t size) {
    if (allocation_stop && size == cancel_allocation_size) {
        cancellation_hit = true;
        allocation_stop->request_stop();
    }
    if (auto* p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        {
            StoredLinePlane fixed;
            VectorLineSpan span;
            span.start = {32, 32};
            span.end = {96, 32};
            span.control = {64, 32};
            span.linear = span.fixed_width = span.round_start = span.round_end = true;
            span.half_width = double(std::bit_cast<float>(0x4019999au));
            span.model_index = 0;
            fixed.lines.strokes = {{0, 0xffff000000000000ull, {span}}};
            fixed.line_bounds = {{0, 0, 128, 64}};
            fixed.model_bounds = {{0, {0, 0, 128, 64}}};
            VectorRenderContext c{64, 64, 1, 576, 4, {}, VectorBounds{0, 0, 64, 64}, 1};
            const auto reference = render_stored_line_circle_mask_4x(fixed, c, {});
            for (double scale : {2., 4., 8.}) {
                auto thin = fixed;
                auto& s = thin.lines.strokes[0].spans[0];
                for (auto* point : {&s.start, &s.control, &s.end}) {
                    point->x = int(point->x * scale / 4);
                    point->y = int(point->y * scale / 4);
                }
                s.half_width = .01;
                thin.line_bounds[0] = thin.model_bounds[0] = {0, 0, int(128 * scale / 4), int(64 * scale / 4)};
                auto context = c;
                context.base_scale = scale;
                const auto actual = render_stored_line_circle_mask_4x(thin, context, {true});
                check(all_bits(actual.mask, [&](int x, int y) { return reference.mask.test(x, y); }),
                      "mixed-DPI minimum keeps a constant0.6-pixel radius at raw scales2/4/8");
                check(s.half_width == .01, "minimum is transient and retains stored width");
            }
        }

        {
            const auto owner = source();
            const auto before = owner.specific;
            const auto p = decode_stored_line_planes(owner).front();
            const auto c = context(p);
            const auto r = render_stored_line_bit_mask(p, c);
            // 5A6610 radius8/scale4 gives n3. Radians use the F32 constant
            // 0x3c8efa35 (below pi/180), with sine*radius storedF32 before floor.
            // Raw floors and597670 quantization yield the complete cap polygon:
            //(4,10),(2,9),(2,7),(3,6),(12,6),(13,7),(13,9),(12,10).
            check(all_bits(r.mask, rounded),
                  "native scale4 round-cap floors and inclusive mode0 spans match every output bit");
            check(r.trace_clip == VectorBounds{1, 5, 15, 11} && r.draw_clip == VectorBounds{0, 3, 17, 13},
                  "55C020 trace inflate1 and62EFA0 draw inflate2 retain distinct native bounds");
            check(r.mask.width() == 80 && r.mask.height() == 64 && r.mask.block_present(0, 0) &&
                      !r.mask.block_present(1, 0),
                  "actual1bit mask keeps native materialized physical block ownership");
            check(owner.specific == before && encode_vector_line_archive(decode_vector_line_archive(owner)) == before,
                  "stored source graph and suffixes remain immutable through bit rendering");
            check(r.costs.storage > 0 && r.costs.work > 0,
                  "bit producer returns cumulative source/backing/executor resource costs");
            auto ordinary = c;
            ordinary.depth = 32;
            check(!can_render_vector_line_geometry(p.lines, ordinary),
                  "new bit profile does not broaden ordinary color renderer scale admission");
        }
        for (std::uint64_t alpha : {1ull, 255ull, 65535ull}) {
            const auto owner = source({(alpha << 48) | 0x00ff00ff00ffull});
            const auto p = decode_stored_line_planes(owner).front();
            const auto r = render_stored_line_bit_mask(p, context(p));
            check(all_bits(r.mask, rounded),
                  "every nonzero source alpha WORD sets identical mask bits independent of RGB and alpha magnitude");
        }
        {
            const auto owner = source({0x0000ffffffffffffull});
            const auto p = decode_stored_line_planes(owner).front();
            const auto r = render_stored_line_bit_mask(p, context(p));
            check(all_bits(r.mask, [](int, int) { return false; }) && r.mask.block_present(0, 0),
                  "source alpha WORD0 writes transmit bits while retaining allocated zero block");
        }
        {
            const auto owner = source({0xffff000000000000ull, 0x0000ffffffffffffull});
            auto p = decode_stored_line_planes(owner).front();
            const auto c = context(p);
            check(all_bits(render_stored_line_bit_mask(p, c).mask, [](int, int) { return false; }),
                  "native mode0 walks LC forward so a later transparent Line clears an earlier opaque outline");
            std::ranges::reverse(p.lines.strokes);
            std::ranges::reverse(p.line_bounds);
            check(all_bits(render_stored_line_bit_mask(p, c).mask, rounded),
                  "reversing actual LC occurrence order reverses direct set/clear overwrite outcome");
        }
        {
            const auto owner = source({0xffff123456789abcull}, 32, 64, true);
            const auto before = owner.specific;
            const auto p = decode_stored_line_planes(owner).front();
            const auto r = render_stored_line_bit_mask(p, context(p));
            // 597F60 denominator trunc(2*scale)=8. Each stored quadratic half
            // has four subdivisions. Quantized profile points are8,10;4,9;2,9;
            // 0,8;0,7;2,6;4,6;8,6, followed by flat end16,6;16,10.
            check(all_bits(r.mask, profiled),
                  "stored kind2 CP halves use scale4 sampling and exact descriptor order in full bit pattern");
            check(owner.specific == before && p.line_profiles.size() == 1 && p.line_profiles[0].start->first_kind == 2,
                  "actual decoded saved CP geometry is consumed without reconstructing or rewriting source");
        }
        {
            auto owner = source({0x000100000000ffffull});
            auto a = decode_vector_line_archive(owner);
            a.models[0].value.flags = 1;
            a.subcurves[0].value.scales = {0, 1};
            a.scales = {{0, {0x3f000000, 0}, {}}, {1, {0x3f800000, 0x3f800000}, {}}};
            a.high_water[1] = 1;
            owner.specific = encode_vector_line_archive(a);
            const auto p = decode_stored_line_planes(owner).front();
            const auto r = render_stored_line_bit_mask(p, context(p));
            // Start radius4 has n2; end radius8 has n3. No interior width
            // nodes occur. Quantized polygon4,9;3,8;3,7;12,6;13,7;13,9;12,10.
            check(all_bits(r.mask,
                           [](int x, int y) {
                               return y == 6             ? x == 12
                                      : y == 7 || y == 8 ? (x >= 3 && x <= 13)
                                                         : y == 9 && (x >= 4 && x <= 13);
                           }),
                  "variable stored width endpoints retain their native scale4 cap counts and direct1bit taper polygon");
        }
        {
            auto owner = source({0xffff123456789abcull}, 16, 48, true);
            auto a = decode_vector_line_archive(owner);
            auto& m = a.models[0].value;
            m.flags = 2;
            m.scalars = {16, 16, 49, 33, 8, 8, 57, 41};
            a.subcurves[0].value.control_x = 32;
            a.subcurves[0].value.control_y = 16;
            a.crosspoints[0].value.words = {0, 0, 0, 0, 16, 40, 0, 0, 0, 0, 0, 0, 16, 24};
            a.crosspoints[1].value.words = {0, 0, 0, 0, 48, 24, 0, 0, 0, 0, 0, 0, 48, 40};
            a.lines[0].value.archived_bounds = {8, 8, 57, 41};
            owner.specific = encode_vector_line_archive(a);
            const auto p = decode_stored_line_planes(owner).front();
            const auto r = render_stored_line_bit_mask(p, context(p));
            // Body step trunc(576*4/31.75)=72, min count2 gives t=.5.
            // Position32,24 and normal1,0 emit sides32,16 and32,32. With
            // stored flat CPs:4,10;4,6;8,4;12,6;12,10;8,8.
            check(
                all_bits(r.mask,
                         [](int x, int y) {
                             return y == 4             ? x == 8
                                    : y == 5           ? (x >= 6 && x <= 10)
                                    : y >= 6 && y <= 8 ? (x >= 4 && x <= 12)
                                                       : y == 9 && ((x >= 4 && x <= 6) || (x >= 10 && x <= 12));
                         }),
                "native quadratic body midpoint and stored endpoint overrides produce complete1bit contour without RGBA sampling");
        }
        {
            auto owner = source({0xffff000000000000ull}, 1008, 1040, true);
            auto a = decode_vector_line_archive(owner);
            a.crosspoints[0].value.words = {0, 0, 0, 0, 1008, 40, 0, 0, 0, 0, 0, 0, 1008, 24};
            a.crosspoints[1].value.words = {0, 0, 0, 0, 1040, 24, 0, 0, 0, 0, 0, 0, 1040, 40};
            a.models[0].value.scalars = {1008, 32, 1041, 33, 1000, 24, 1049, 41};
            a.lines[0].value.archived_bounds = {1000, 24, 1049, 41};
            owner.specific = encode_vector_line_archive(a);
            const auto p = decode_stored_line_planes(owner).front();
            const auto r = render_stored_line_bit_mask(p, context(p, 520));
            check(all_bits(r.mask, [](int x, int y) { return y >= 6 && y <= 10 && x >= 252 && x <= 260; }) &&
                      r.mask.block_present(0, 0) && r.mask.block_present(1, 0) && !r.mask.block_present(2, 0),
                  "native block router preserves exact inclusive1bit rectangle across the physical256-pixel seam");
            auto c = context(p, 520);
            c.clip = VectorBounds{250, 6, 254, 10};
            const auto edge = render_stored_line_bit_mask(p, c);
            check(
                edge.draw_clip == VectorBounds{248, 4, 256, 12} &&
                    all_bits(edge.mask, [](int x, int y) { return y >= 6 && y <= 10 && x >= 252 && x <= 256; }) &&
                    edge.mask.block_present(0, 0) && edge.mask.block_present(1, 0) && !edge.mask.block_present(2, 0),
                "inclusive native span at clipped physical right edge materializes the adjacent block while enumeration remains in the first block");
            c.clip = VectorBounds{249, 6, 253, 10};
            const auto cursor = render_stored_line_bit_mask(p, c);
            check(
                cursor.draw_clip == VectorBounds{247, 4, 255, 12} &&
                    all_bits(cursor.mask, [](int x, int y) { return y >= 6 && y <= 10 && x >= 252 && x <= 255; }) &&
                    cursor.mask.block_present(0, 0) && cursor.mask.block_present(1, 0) && !cursor.mask.test(256, 6),
                "native span cursor advance after covered255 materializes a zero adjacent block without adding any bit");
        }
        {
            auto owner = source({0xffff000000000000ull}, 16, 48, true);
            auto a = decode_vector_line_archive(owner);
            for (auto& v : a.vertices)
                v.value.y = 1012;
            a.subcurves[0].value.control_y = 1012;
            a.crosspoints[0].value.words = {0, 0, 0, 0, 16, 1020, 0, 0, 0, 0, 0, 0, 16, 1004};
            a.crosspoints[1].value.words = {0, 0, 0, 0, 48, 1004, 0, 0, 0, 0, 0, 0, 48, 1020};
            a.models[0].value.scalars = {16, 1012, 49, 1013, 8, 1004, 57, 1021};
            a.lines[0].value.archived_bounds = {8, 1004, 57, 1021};
            owner.specific = encode_vector_line_archive(a);
            const auto p = decode_stored_line_planes(owner).front();
            auto c = context(p);
            c.height = 520;
            const auto r = render_stored_line_bit_mask(p, c);
            check(
                all_bits(r.mask, [](int x, int y) { return y >= 251 && y <= 255 && x >= 4 && x <= 12; }) &&
                    r.mask.block_present(0, 0) && r.mask.block_present(0, 1) && !r.mask.block_present(0, 2) &&
                    !r.mask.test(4, 256),
                "native active pass visits maximum edge255 and advances into the next row block while equal-Y cleanup retains the last covered row");
        }
        {
            const auto owner = source();
            const auto p = decode_stored_line_planes(owner).front();
            auto c = context(p);
            c.clip = VectorBounds{8, 8, 9, 9};
            const auto r = render_stored_line_bit_mask(p, c);
            check(
                r.trace_clip == *c.clip && r.draw_clip == VectorBounds{6, 6, 11, 11} &&
                    all_bits(r.mask, [](int x, int y) { return rounded(x, y) && x >= 6 && x <= 11; }),
                "native draw inflation preserves inclusive right span endpoints and exclusive bottom rows independently of the narrow tracing clip");
        }
        {
            auto owner = source({0xffff000000000000ull}, 16, 48, true);
            auto a = decode_vector_line_archive(owner);
            a.crosspoints[0].value.words = {0, 0, 0, 0, 23, 39, 0, 0, 0, 0, 0, 0, 25, 20};
            a.crosspoints[1].value.words = {0, 0, 0, 0, 45, 23, 0, 0, 0, 0, 0, 0, 47, 42};
            a.models[0].value.scalars = {16, 32, 49, 33, -100, -100, 100, 100};
            a.lines[0].value.archived_bounds = {-100, -100, 100, 100};
            owner.specific = encode_vector_line_archive(a);
            const auto p = decode_stored_line_planes(owner).front();
            auto c = context(p);
            c.clip = VectorBounds{6, 8, 10, 9};
            const auto r = render_stored_line_bit_mask(p, c);
            // Native raw clip16,24,48,44 precedes quantization. Top crossings
            // floor to24,24 /45,24; the full clipped polygon is6,6;11,6;
            // 11,10;5,9. Left active slope=-256/3 truncates to-85.
            check(r.draw_clip == VectorBounds{4, 6, 12, 11} &&
                      all_bits(r.mask,
                               [](int x, int y) {
                                   return y == 6 ? (x >= 6 && x <= 11) : y >= 7 && y <= 9 && (x >= 5 && x <= 11);
                               }),
                  "native clip intersected block controls raw point routing before quantization in every output bit");
        }
        {
            auto owner = source({0xffff000000000000ull}, 16, 48, true);
            auto a = decode_vector_line_archive(owner);
            a.lines[0].value.half_width_bits = 0x42000000;
            a.crosspoints[0].value.words = {0, 0, 0, 0, 16, 64, 0, 0, 0, 0, 0, 0, 16, 0};
            a.crosspoints[1].value.words = {0, 0, 0, 0, 48, 0, 0, 0, 0, 0, 0, 0, 48, 64};
            a.models[0].value.scalars = {16, 32, 49, 33, -100, -100, 200, 200};
            a.lines[0].value.archived_bounds = {-100, -100, 200, 200};
            owner.specific = encode_vector_line_archive(a);
            const auto p = decode_stored_line_planes(owner).front();
            auto c = context(p);
            c.clip = VectorBounds{8, 8, 9, 9};
            const auto r = render_stored_line_bit_mask(p, c);
            // All raw polygon edges lie outside24,24,44,44 with no crossings.
            // 5DD880's center34,34 lies2 units from the centerline, withinH32.
            // Its5DDCF0 RectFill fallback is exclusive at right/bottom:25bits.
            check(
                r.mask.block_present(0, 0) &&
                    all_bits(r.mask, [](int x, int y) { return x >= 6 && x < 11 && y >= 6 && y < 11; }),
                "native no-point fallback fills the actual clipped rectangle with exclusive rect bounds independently of inclusive span bounds");
        }
        {
            auto owner = source();
            auto a = decode_vector_line_archive(owner);
            a.models[0].value.scalars[4] = 5000;
            a.models[0].value.scalars[6] = 5001;
            owner.specific = encode_vector_line_archive(a);
            const auto p = decode_stored_line_planes(owner).front();
            const auto r = render_stored_line_bit_mask(p, context(p));
            check(
                all_bits(r.mask, [](int, int) { return false; }) && !r.mask.block_present(0, 0),
                "saved MC stroke gate suppresses drawing and leaves unwritten blocks absent even when ideal geometry lies inside the mask");
        }
        {
            const auto owner = source();
            const auto p = decode_stored_line_planes(owner).front();
            auto c = context(p);
            c.clip = VectorBounds{8, 8, 9, 9};
            const auto r = render_stored_line_bit_mask(StoredLinePlane{}, c);
            check(
                all_bits(r.mask, [](int, int) { return false; }) && !r.mask.block_present(0, 0),
                "native block enumeration and negative constructor cursor do not materialize any block without a writer call");
        }
        {
            auto owner = source({0xffff000000000000ull}, 16, 48, true);
            auto a = decode_vector_line_archive(owner);
            a.lines[0].value.half_width_bits = 0;
            a.crosspoints[0].value.words = {0, 0, 0, 0, 16, 32, 0, 0, 0, 0, 0, 0, 16, 32};
            a.crosspoints[1].value.words = {0, 0, 0, 0, 48, 32, 0, 0, 0, 0, 0, 0, 48, 32};
            a.models[0].value.scalars = {16, 32, 49, 33, 16, 32, 49, 33};
            a.lines[0].value.archived_bounds = {16, 32, 49, 33};
            owner.specific = encode_vector_line_archive(a);
            const auto p = decode_stored_line_planes(owner).front();
            const auto r = render_stored_line_bit_mask(p, context(p));
            check(
                all_bits(r.mask, [](int, int) { return false; }) && !r.mask.block_present(0, 0),
                "native no-edge scanline bypass skips equal-Y cleanup and preserves an absent mask for zero-width collinear CPs");
        }
        {
            const auto owner = source();
            const auto p = decode_stored_line_planes(owner).front();
            auto c = context(p);
            c.clip = VectorBounds{500, 500, 501, 501};
            const auto r = render_stored_line_bit_mask(p, c);
            check(all_bits(r.mask, [](int, int) { return false; }) && !r.mask.block_present(0, 0) &&
                      r.draw_clip == VectorBounds{80, 64, 80, 64},
                  "offscreen clip intersection leaves mask blocks absent without manufacturing bits");
        }
        {
            const auto owner = source();
            const auto p = decode_stored_line_planes(owner).front();
            const auto before = owner.specific;
            std::stop_source stop;
            stop.request_stop();
            bool rejected{};
            try {
                (void)render_stored_line_bit_mask(p, context(p), {}, stop.get_token());
            } catch (const std::runtime_error&) {
                rejected = true;
            }
            check(rejected && owner.specific == before,
                  "pre-cancelled producer publishes no mask and preserves held source");
            for (int which = 0; which < 6; ++which) {
                auto c = context(p);
                StoredLineCacheCosts previous;
                if (which == 0)
                    c.base_scale = 0;
                if (which == 1)
                    c.depth = 32;
                if (which == 2)
                    c.oversample = 2;
                if (which == 3)
                    c.width = 0;
                if (which == 4)
                    previous.storage = std::uint64_t(PTRDIFF_MAX);
                if (which == 5)
                    previous.work = UINT64_MAX;
                rejected = false;
                try {
                    (void)render_stored_line_bit_mask(p, c, previous);
                } catch (const std::exception&) {
                    rejected = true;
                }
                check(
                    rejected && owner.specific == before,
                    "bit context/source resource failure rejects before publication without relaxing ordinary profile");
            }
        }
        {
            const auto owner = circle_source();
            const auto before = owner.specific;
            const auto p = decode_stored_line_planes(owner).front();
            const auto c = circle_context();
            const auto r = render_stored_line_circle_mask_1x(p, c);
            // n3 cap raw floors:192,160;164,144;164,112;191,96;
            // 512,96;539,112;539,144;512,160.1/16 quantization and inclusive
            // span/equal-Y cleanup produce the complete native pixels below.
            check(all_bits(r.mask, circle_bits),
                  "actual raw16 native1x Circle source produces every literal cap/body mask pixel");
            check(r.trace_clip == VectorBounds{8, 4, 35, 11} && r.draw_clip == VectorBounds{6, 2, 37, 13},
                  "1x rawdirty floor16 inflate1 remains independent of62E820 drawinflate2");
            check(r.mask.width() == 65 && r.mask.height() == 33 && r.mask.block_present(0, 0),
                  "1x accepts exact owner dimensions without a4x divisibility gate");
            check(owner.specific == before && encode_vector_line_archive(decode_vector_line_archive(owner)) == before,
                  "1x projection and rendering preserve actual held mainLC/MC/SC source bytes");
            const auto aggregate = render_stored_line_circle_mask_1x(p, c, {}, {1234, 4321});
            check(aggregate.costs.storage == r.costs.storage + 1234 && aggregate.costs.work == r.costs.work + 4321 &&
                      all_bits(aggregate.mask, circle_bits),
                  "1x source ledger remains exactly cumulative without changing any pixels");
        }
        {
            const auto owner = circle_source({0xffff000000000000ull, 0x0000ffffffffffffull});
            const auto p = decode_stored_line_planes(owner).front();
            check(all_bits(render_stored_line_circle_mask_1x(p, circle_context()).mask, circle_bits),
                  "actual1x ctx630 walksLC backward so original first opaqueLC overwrites the last transparentLC");
            const auto reversed = circle_source({0x0000ffffffffffffull, 0xffff000000000000ull});
            const auto q = decode_stored_line_planes(reversed).front();
            const auto r = render_stored_line_circle_mask_1x(q, circle_context());
            check(all_bits(r.mask, [](int, int) { return false; }) && r.mask.block_present(0, 0),
                  "actual reverseLC order preserves explicit alpha0 clears and an allocatedzero block");
        }
        {
            const auto p = decode_stored_line_planes(circle_source({0x00010000aaaabbbbull})).front();
            check(all_bits(render_stored_line_circle_mask_1x(p, circle_context()).mask, circle_bits),
                  "1x bit writer consumes alphaWORD nonzero independent of RGB/magnitude");
            const auto empty = render_stored_line_circle_mask_1x(StoredLinePlane{}, circle_context());
            check(all_bits(empty.mask, [](int, int) { return false; }) && !empty.mask.block_present(0, 0),
                  "actual clearRect1 skips absent fresh offscreen blocks for an empty source");
        }
        {
            auto owner = circle_source();
            auto a = decode_vector_line_archive(owner);
            auto& m = a.models[0].value;
            m.crosspoints = {0, 1};
            m.scalars = {192, 128, 513, 129, 192, 96, 513, 161};
            VectorCrosspoint start, end;
            start.words = {0, 0, 0, 0, 192, 160, 0, 0, 0, 0, 0, 0, 192, 96};
            end.words = {0, 0, 0, 0, 512, 96, 0, 0, 0, 0, 0, 0, 512, 160};
            a.crosspoints = {{0, start, {}}, {1, end, {}}};
            a.high_water[4] = 1;
            owner.specific = encode_vector_line_archive(a);
            const auto p = decode_stored_line_planes(owner).front();
            const auto r = render_stored_line_circle_mask_1x(p, circle_context());
            check(all_bits(r.mask, [](int x, int y) { return y >= 6 && y <= 10 && x >= 12 && x <= 32; }),
                  "1x actual stored flatCP descriptor overrides roundcaps with exact full native rectangle pixels");
            check(p.line_profiles[0].start && p.line_profiles[0].end &&
                      p.line_profiles[0].start->point0 == VectorPoint{192, 160},
                  "1x consumes savedCP source projection without deriving endpoint replacements");
        }
        {
            auto p = decode_stored_line_planes(circle_source()).front();
            p.model_bounds.begin()->second = {5000, 5000, 5001, 5001};
            const auto r = render_stored_line_circle_mask_1x(p, circle_context());
            check(all_bits(r.mask, [](int, int) { return false; }) && !r.mask.block_present(0, 0),
                  "1x savedMC gate suppresses ideal geometry without clearRect manufacturing blank blocks");
            p = decode_stored_line_planes(circle_source()).front();
            p.line_bounds[0] = {5000, 5000, 5001, 5001};
            const auto q = render_stored_line_circle_mask_1x(p, circle_context());
            check(all_bits(q.mask, [](int, int) { return false; }) && !q.mask.block_present(0, 0),
                  "1x savedLC gate remains active before its model and profile walker");
        }
        {
            const auto owner = circle_source();
            const auto before = owner.specific;
            const auto p = decode_stored_line_planes(owner).front();
            const auto c = circle_context();
            std::stop_source stop;
            stop.request_stop();
            bool rejected{};
            try {
                (void)render_stored_line_circle_mask_1x(p, c, {}, {}, stop.get_token());
            } catch (const std::runtime_error&) {
                rejected = true;
            }
            check(rejected && owner.specific == before,
                  "1x precancel rejects before any output while preserving held source");
            const auto base = render_stored_line_circle_mask_1x(p, c).costs;
            for (int which = 0; which < 8; ++which) {
                auto bad = c;
                StoredLineCacheCosts previous;
                BitCircleMaskOptions options;
                if (which == 0)
                    bad.base_scale = 0;
                if (which == 1)
                    bad.depth = 32;
                if (which == 2)
                    bad.oversample = 2;
                if (which == 3)
                    bad.origin = {1, 0};
                if (which == 4)
                    bad.clip.reset();
                if (which == 5)
                    bad.resolution = 0;
                if (which == 6)
                    previous.storage = std::uint64_t(PTRDIFF_MAX) - base.storage + 1;
                if (which == 7)
                    previous.work = UINT64_MAX - base.work + 1;
                rejected = false;
                try {
                    (void)render_stored_line_circle_mask_1x(p, bad, options, previous);
                } catch (const std::exception&) {
                    rejected = true;
                }
                check(
                    rejected && owner.specific == before,
                    "1x invalid profile and aggregate resources reject atomically without broadening4x orColor paths");
            }
        }
        {
            auto owner = circle_source();
            auto a = decode_vector_line_archive(owner);
            a.models[0].value.flags = 1;
            a.subcurves[0].value.scales = {0, 1};
            a.scales = {{0, {0x3f000000, 0}, {}}, {1, {0x3f800000, 0x3f800000}, {}}};
            a.high_water[1] = 1;
            owner.specific = encode_vector_line_archive(a);
            const auto p = decode_stored_line_planes(owner).front();
            const auto r = render_stored_line_circle_mask_1x(p, circle_context());
            // Raw16 startH16 n2/endH32 n3 polygon:12,9;11,8;11,7;
            // 32,6;33,7;33,9;32,10. Interior widths are genuine storedSC nodes.
            check(all_bits(r.mask,
                           [](int x, int y) {
                               return y == 6             ? x == 32
                                      : y == 7 || y == 8 ? (x >= 11 && x <= 33)
                                                         : y == 9 && (x >= 12 && x <= 33);
                           }),
                  "1x native stored pressure knots preserve distinct raw16 cap counts and full taper pixels");
        }
        {
            auto owner = circle_source();
            auto a = decode_vector_line_archive(owner);
            a.vertices[0].value.x = 4032;
            a.vertices[1].value.x = 4160;
            a.subcurves[0].value.control_x = 4096;
            auto& m = a.models[0].value;
            m.crosspoints = {0, 1};
            m.scalars = {4032, 128, 4161, 129, 4000, 96, 4193, 161};
            VectorCrosspoint start, end;
            start.words = {0, 0, 0, 0, 4032, 160, 0, 0, 0, 0, 0, 0, 4032, 96};
            end.words = {0, 0, 0, 0, 4160, 96, 0, 0, 0, 0, 0, 0, 4160, 160};
            a.crosspoints = {{0, start, {}}, {1, end, {}}};
            a.high_water[4] = 1;
            a.lines[0].value.archived_bounds = {4000, 96, 4193, 161};
            owner.specific = encode_vector_line_archive(a);
            const auto p = decode_stored_line_planes(owner).front();
            auto c = circle_context();
            c.width = 520;
            c.clip = VectorBounds{249, 5, 263, 11};
            const auto r = render_stored_line_circle_mask_1x(p, c);
            check(all_bits(r.mask, [](int x, int y) { return y >= 6 && y <= 10 && x >= 252 && x <= 260; }) &&
                      r.mask.block_present(0, 0) && r.mask.block_present(1, 0) && !r.mask.block_present(2, 0),
                  "1x native storedCP raw16 spans retain all pixels and physical blocks across256 seam");
            c.clip = VectorBounds{249, 6, 253, 10};
            const auto cursor = render_stored_line_circle_mask_1x(p, c);
            check(all_bits(cursor.mask, [](int x, int y) { return y >= 6 && y <= 10 && x >= 252 && x <= 255; }) &&
                      cursor.mask.block_present(1, 0) && !cursor.mask.test(256, 6),
                  "1x clipped inclusive edge and cursor right+1 retain native allocatedzero neighbor");
        }
        {
            auto owner = circle_source();
            auto a = decode_vector_line_archive(owner);
            a.vertices[0].value.x = -16;
            a.vertices[1].value.x = 192;
            a.subcurves[0].value.control_x = 88;
            a.models[0].value.scalars = {-16, 128, 193, 129, -48, 96, 225, 161};
            a.lines[0].value.archived_bounds = {-48, 96, 225, 161};
            owner.specific = encode_vector_line_archive(a);
            const auto p = decode_stored_line_planes(owner).front();
            auto c = circle_context();
            c.clip = VectorBounds{-5, 4, 15, 11};
            const auto r = render_stored_line_circle_mask_1x(p, c);
            check(
                r.trace_clip == *c.clip && r.draw_clip == VectorBounds{0, 2, 17, 13} &&
                    all_bits(r.mask,
                             [](int x, int y) { return y == 6 || y == 10 ? x <= 12 : y >= 7 && y <= 9 && x <= 13; }),
                "1x negative raw cap floors and caller floor16 trace survive native clip routing without truncation substitution");
        }
        {
            auto owner = circle_source();
            auto a = decode_vector_line_archive(owner);
            a.vertices[0].value.x = 4032;
            a.vertices[1].value.x = 4096;
            a.subcurves[0].value.control_x = 4064;
            auto& m = a.models[0].value;
            m.crosspoints = {0, 1};
            m.scalars = {4032, 128, 4097, 129, 4000, 96, 4096, 161};
            VectorCrosspoint start, end;
            start.words = {0, 0, 0, 0, 4032, 160, 0, 0, 0, 0, 0, 0, 4032, 96};
            end.words = {0, 0, 0, 0, 4096, 96, 0, 0, 0, 0, 0, 0, 4096, 160};
            a.crosspoints = {{0, start, {}}, {1, end, {}}};
            a.high_water[4] = 1;
            a.lines[0].value.archived_bounds = {4000, 96, 4096, 161};
            owner.specific = encode_vector_line_archive(a);
            const auto p = decode_stored_line_planes(owner).front();
            auto c = circle_context();
            c.width = 520;
            c.clip = VectorBounds{249, 5, 263, 11};
            const auto partial = render_stored_line_circle_mask_1x(p, c);
            // First block's inclusive endpoint writes256. Next block gate rejects
            // right4096 == rawleft4096, after its ctor clears that prior spill.
            check(
                all_bits(partial.mask, [](int x, int y) { return y >= 6 && y <= 10 && x >= 252 && x < 256; }) &&
                    partial.mask.block_present(1, 0),
                "later1x partial clearRect removes preceding inclusive span bits while retaining its allocatedzero handle before savedgate rejection");
            c.height = 520;
            c.clip = VectorBounds{0, 0, 520, 520};
            const auto full = render_stored_line_circle_mask_1x(p, c);
            check(
                all_bits(full.mask, [](int x, int y) { return y >= 6 && y <= 10 && x >= 252 && x < 256; }) &&
                    !full.mask.block_present(1, 0) && full.mask.block_present(0, 0),
                "later1x complete physical clearRect releases a preceding span/cursor neighbor before savedgate rejection");
        }
        {
            auto c = circle_context();
            c.clip = VectorBounds{100, 4, 101, 10};
            std::stop_source stop;
            bool cancelled{};
            // 65x33 dense mask stores99 WORDs: cancel in its396-byte allocation
            // after successful empty-clip preparation, before any result return.
            cancel_allocation_size = 3 * 33 * sizeof(std::uint32_t);
            cancellation_hit = false;
            allocation_stop = &stop;
            try {
                (void)render_stored_line_circle_mask_1x(StoredLinePlane{}, c, {}, {}, stop.get_token());
            } catch (const std::runtime_error&) {
                cancelled = true;
            } catch (...) {
                allocation_stop = nullptr;
                throw;
            }
            allocation_stop = nullptr;
            check(
                cancellation_hit && stop.stop_requested() && cancelled,
                "cancellation delivered during actual mask WORD allocation rejects an emptydrawclip result before publication");
        }
        {
            auto owner = circle_source();
            auto a = decode_vector_line_archive(owner);
            for (auto& v : a.vertices)
                v.value.y = 134;
            a.subcurves[0].value.control_y = 134;
            a.lines[0].value.half_width_bits = 0;
            a.lines[0].value.archived_bounds = {192, 134, 513, 135};
            a.models[0].value.scalars = {192, 134, 513, 135, 192, 134, 513, 135};
            owner.specific = encode_vector_line_archive(a);
            const auto held = owner.specific;
            const auto p = decode_stored_line_planes(owner).front();
            const auto off = render_stored_line_circle_mask_1x(p, circle_context());
            const auto on = render_stored_line_circle_mask_1x(p, circle_context(), {true});
            // Global constant3f19999a times16 stores4119999a. n1 cap raw
            // 192,143 /191,124 and512,124 /512,143:12,8;11,7;32,7;32,8.
            check(
                all_bits(off.mask, [](int, int) { return false; }) &&
                    all_bits(
                        on.mask,
                        [](int x, int y) { return y == 7 ? (x >= 11 && x <= 32) : y == 8 && (x >= 12 && x <= 32); }),
                "native1x minimum preference creates the complete literal raw9.6 contour from originalH0 without archive mutation");
            check(on.mask.block_present(0, 0) && !off.mask.block_present(0, 0) && owner.specific == held &&
                      p.lines.strokes[0].spans[0].half_width == 0,
                  "minimum ON preserves sourceH and differentiates absent vs genuinely written blocks");
            const auto cumulative = render_stored_line_circle_mask_1x(p, circle_context(), {true}, {1234, 4321});
            check(cumulative.costs.storage == on.costs.storage + 1234 && cumulative.costs.work == on.costs.work + 4321,
                  "minimum preparation returns actual cumulative effective-width resources");
            auto clipped = circle_context();
            clipped.clip = VectorBounds{12, 5, 13, 6};
            auto broad = p;
            broad.line_bounds[0] = {0, 0, 1000, 1000};
            broad.model_bounds.begin()->second = {0, 0, 1000, 1000};
            // draw raw160,48,240,128 cannot meet originalSC y133..136;
            // a forged9.6 archive would extend itsgate to124 and incorrectly draw.
            const auto suppressed = render_stored_line_circle_mask_1x(broad, clipped, {true});
            check(
                all_bits(suppressed.mask, [](int, int) { return false; }) && !suppressed.mask.block_present(0, 0),
                "original pre-clampSC gate still suppresses minimum-generated contours outside its original raw source box");
            std::stop_source stop;
            stop.request_stop();
            bool cancelled{};
            try {
                (void)render_stored_line_circle_mask_1x(p, circle_context(), {true}, {}, stop.get_token());
            } catch (const std::runtime_error&) {
                cancelled = true;
            }
            check(cancelled && owner.specific == held,
                  "minimum preference respects precancel without modifying source or publishing a mask");
        }
        {
            auto owner = circle_source();
            auto a = decode_vector_line_archive(owner);
            for (auto& v : a.vertices)
                v.value.y = 134;
            a.subcurves[0].value.control_y = 134;
            a.subcurves[0].value.scales = {0, 1, 2};
            a.models[0].value.flags = 1;
            a.models[0].value.scalars = {192, 134, 513, 135, 188, 130, 517, 139};
            a.lines[0].value.half_width_bits = 0x40000000;
            a.lines[0].value.archived_bounds = {188, 130, 517, 139};
            a.scales = {{0, {0x40000000, 0}, {}}, {1, {0x40000000, 0x3f000000}, {}}, {2, {0x40000000, 0x3f800000}, {}}};
            a.high_water[1] = 2;
            owner.specific = encode_vector_line_archive(a);
            const auto p = decode_stored_line_planes(owner).front();
            const auto r = render_stored_line_circle_mask_1x(p, circle_context(), {true});
            // effectivebase9.6 first, pressure2 second→19.2/n2. Literal
            // raw cap192,153;172,134;191,114 /512,114;531,134;512,153.
            check(
                all_bits(r.mask,
                         [](int x, int y) {
                             return y == 7   ? (x >= 11 && x <= 32)
                                    : y == 8 ? (x >= 10 && x <= 33)
                                             : y == 9 && (x >= 12 && x <= 32);
                         }),
                "native minimum base precedes pressure multiplication instead of merely clamping originalH times pressure");
            a.lines[0].value.half_width_bits = 0;
            for (auto& node : a.scales)
                node.value.scale_bits = 0;
            a.models[0].value.scalars = {192, 134, 513, 135, 192, 134, 513, 135};
            a.lines[0].value.archived_bounds = {192, 134, 513, 135};
            owner.specific = encode_vector_line_archive(a);
            const auto zero = decode_stored_line_planes(owner).front();
            const auto z = render_stored_line_circle_mask_1x(zero, circle_context(), {true});
            check(all_bits(z.mask,
                           [](int x, int y) { return y == 7 ? (x >= 11 && x <= 32) : y == 8 && (x >= 12 && x <= 32); }),
                  "every stored bodyknot and terminal zero pressure gets its own postF32 minimum clamp");
        }
        {
            auto owner = circle_source();
            auto a = decode_vector_line_archive(owner);
            auto& m = a.models[0].value;
            m.flags = 3;
            m.crosspoints = {0, 1};
            a.lines[0].value.half_width_bits = 0;
            VectorCrosspoint start, end;
            start.words = {0, 0, 0, 0, 192, 160, 0, 0, 0, 0, 0, 0, 192, 96};
            end.words = {0, 0, 0, 0, 512, 96, 0, 0, 0, 0, 0, 0, 512, 160};
            a.crosspoints = {{0, start, {}}, {1, end, {}}};
            a.high_water[4] = 1;
            owner.specific = encode_vector_line_archive(a);
            const auto held = owner.specific;
            const auto p = decode_stored_line_planes(owner).front();
            const auto r = render_stored_line_circle_mask_1x(p, circle_context(), {true});
            check(
                all_bits(r.mask, [](int x, int y) { return y >= 6 && y <= 10 && x >= 12 && x <= 32; }) &&
                    owner.specific == held,
                "minimum preference retains original storedCP descriptor pixels instead of rebuilding profiles with the effective width");
        }
        {
            auto owner = circle_source();
            auto a = decode_vector_line_archive(owner);
            a.vertices[0].value.x = -800;
            a.vertices[1].value.x = 800;
            for (auto& v : a.vertices)
                v.value.y = 16;
            a.subcurves[0].value.control_x = 0;
            a.subcurves[0].value.control_y = 16;
            a.subcurves[0].value.scales = {0, 1};
            auto& m = a.models[0].value;
            m.flags = 1;
            m.crosspoints = {0, 1};
            m.scalars = {-800, 16, 801, 17, -800, -32, 801, 65};
            a.lines[0].value.half_width_bits = 0;
            a.lines[0].value.archived_bounds = {-800, -32, 801, 65};
            VectorCrosspoint start, end;
            start.words = {0, 0, 0, 0, 0xfffffce0, 64, 0, 0, 0, 0, 0, 0, 0xfffffce0, 0xffffffe0};
            end.words = {0, 0, 0, 0, 800, 0xffffffe0, 0, 0, 0, 0, 0, 0, 800, 64};
            a.crosspoints = {{0, start, {}}, {1, end, {}}};
            a.high_water[4] = 1;
            a.scales = {{0, {0, 0}, {}}, {1, {0, 0x3f800000}, {}}};
            a.high_water[1] = 1;
            owner.specific = encode_vector_line_archive(a);
            auto c = circle_context();
            c.width = c.height = 1;
            c.clip = VectorBounds{0, 0, 1, 1};
            auto p = decode_stored_line_planes(owner).front();
            const auto zero = render_stored_line_circle_mask_1x(p, c, {true});
            // Saved CP bbox surrounds raw0..16 without any routed point; center
            // 8,8 lies8 from the line.5A5030 effective9.6×original scale0=0.
            check(
                !zero.mask.test(0, 0) && !zero.mask.block_present(0, 0),
                "noPoint analytic fallback preserves original zero pressure rather than applying the emitted-body minimum clamp");
            for (auto& node : a.scales)
                node.value.scale_bits = 0x3f800000;
            owner.specific = encode_vector_line_archive(a);
            p = decode_stored_line_planes(owner).front();
            const auto one = render_stored_line_circle_mask_1x(p, c, {true});
            check(one.mask.test(0, 0) && one.mask.block_present(0, 0),
                  "noPoint dimensions and analytic base use effective9.6 when original pressure is one");
        }
        {
            auto owner = circle_source();
            auto a = decode_vector_line_archive(owner);
            a.lines[0].value.half_width_bits = 0;
            owner.specific = encode_vector_line_archive(a);
            const auto held = owner.specific;
            const auto p = decode_stored_line_planes(owner).front();
            const auto c = circle_context();
            const auto off = render_stored_line_circle_mask_1x(p, c).costs,
                       on = render_stored_line_circle_mask_1x(p, c, {true}).costs;
            check(
                on.work > off.work && on.storage >= off.storage,
                "minimum emitted-width preparation and actual footprint are accounted without losing original source reservations");
            bool denied_storage{}, denied_work{};
            try {
                (void)render_stored_line_circle_mask_1x(p, c, {true}, {std::uint64_t(PTRDIFF_MAX) - on.storage + 1, 0});
            } catch (const std::length_error&) {
                denied_storage = true;
            }
            try {
                (void)render_stored_line_circle_mask_1x(p, c, {true}, {0, UINT64_MAX - on.work + 1});
            } catch (const std::length_error&) {
                denied_work = true;
            }
            check(denied_storage && denied_work && owner.specific == held,
                  "minimum ON aggregate storage/work reject before mask publication with held source unchanged");
            auto high = p;
            auto& span = high.lines.strokes[0].spans[0];
            span.fixed_width = false;
            span.linear = true;
            span.width_nodes = {{0, 65536}, {1, 65536}};
            bool denied{};
            try {
                (void)render_stored_line_circle_mask_1x(high, c, {true});
            } catch (const std::length_error&) {
                denied = true;
            }
            check(denied && owner.specific == held,
                  "effective base times original high scale is validated against emitted-coordinate and width limits");
        }
        {
            auto c = circle_context();
            c.clip = VectorBounds{100, 4, 101, 10};
            std::stop_source stop;
            bool cancelled{};
            cancel_allocation_size = 3 * 33 * sizeof(std::uint32_t);
            cancellation_hit = false;
            allocation_stop = &stop;
            try {
                (void)render_stored_line_circle_mask_1x(StoredLinePlane{}, c, {true}, {}, stop.get_token());
            } catch (const std::runtime_error&) {
                cancelled = true;
            } catch (...) {
                allocation_stop = nullptr;
                throw;
            }
            allocation_stop = nullptr;
            check(cancellation_hit && stop.stop_requested() && cancelled,
                  "minimum ON observes cancellation delivered in empty-clip mask backing allocation");
        }
        {
            auto owner = source({0xffff000000000000ull});
            auto a = decode_vector_line_archive(owner);
            for (auto& v : a.vertices)
                v.value.y = 34;
            a.subcurves[0].value.control_y = 34;
            a.lines[0].value.half_width_bits = 0;
            a.lines[0].value.archived_bounds = {16, 34, 49, 35};
            a.models[0].value.scalars = {16, 34, 49, 35, 16, 34, 49, 35};
            owner.specific = encode_vector_line_archive(a);
            const auto held = owner.specific;
            const auto p = decode_stored_line_planes(owner).front();
            const auto c = context(p);
            const auto off = render_stored_line_circle_mask_4x(p, c),
                       on = render_stored_line_circle_mask_4x(p, c, {true});
            // 5E0340 scale4 *.60000002 stores4019999A, raw2.4. n1 cap
            // floors16,36;15,31 /48,31;48,36 → q4,9;3,7;12,7;12,9.
            const auto bits = [](int x, int y) {
                return y == 7 || y == 8 ? (x >= 3 && x <= 12) : y == 9 && (x >= 4 && x <= 12);
            };
            check(all_bits(off.mask, [](int, int) { return false; }) && !off.mask.block_present(0, 0),
                  "new4x Circle defaultOFF preserves native zero-width no-edge bypass");
            check(all_bits(on.mask, bits) && on.mask.block_present(0, 0) && on.trace_clip == c.clip.value(),
                  "4x global preference uses raw2.4 and retains every literal bit and original trace clip");
            const auto legacy = render_stored_line_bit_mask(p, c);
            check(all_bits(legacy.mask, [](int, int) { return false; }) && legacy.costs.storage == off.costs.storage &&
                      legacy.costs.work == off.costs.work,
                  "legacy4x bit entry remains exactly defaultOFF in output and resource costs");
            const auto cumulative = render_stored_line_circle_mask_4x(p, c, {true}, {1234, 4321});
            check(all_bits(cumulative.mask, bits) && cumulative.costs.storage == on.costs.storage + 1234 &&
                      cumulative.costs.work == on.costs.work + 4321 && owner.specific == held,
                  "4x minimum retains source bytes and exactly cumulative ledger");
            auto clipped = c;
            clipped.clip = VectorBounds{4, 5, 5, 6};
            auto broad = p;
            broad.line_bounds[0] = {0, 0, 1000, 1000};
            broad.model_bounds.begin()->second = {0, 0, 1000, 1000};
            const auto suppressed = render_stored_line_circle_mask_4x(broad, clipped, {true});
            check(all_bits(suppressed.mask, [](int, int) { return false; }) && !suppressed.mask.block_present(0, 0),
                  "4x originalSC gate precedes raw2.4 clamp despite broadened savedLC and MC caches");
            a.models[0].value.flags = 1;
            a.subcurves[0].value.scales = {0, 1, 2};
            a.scales = {{0, {0x40000000, 0}, {}}, {1, {0x40000000, 0x3f000000}, {}}, {2, {0x40000000, 0x3f800000}, {}}};
            a.high_water[1] = 2;
            owner.specific = encode_vector_line_archive(a);
            const auto doubled = decode_stored_line_planes(owner).front();
            const auto pressure = render_stored_line_circle_mask_4x(doubled, c, {true});
            // Effective2.4×pressure2→4.8/n2: q4,9;2,8;3,7;12,7;13,8;12,9.
            check(all_bits(pressure.mask,
                           [](int x, int y) {
                               return y == 7   ? (x >= 3 && x <= 12)
                                      : y == 8 ? (x >= 2 && x <= 13)
                                               : y == 9 && (x >= 4 && x <= 12);
                           }),
                  "4x effective minimum base precedes original pressure multiplication");
            for (auto& n : a.scales)
                n.value.scale_bits = 0;
            owner.specific = encode_vector_line_archive(a);
            const auto zero = decode_stored_line_planes(owner).front();
            check(all_bits(render_stored_line_circle_mask_4x(zero, c, {true}).mask, bits),
                  "4x zero-pressure caps and body knots get storedF32 postproduct minimum clamp");
            bool storage{}, work{};
            try {
                (void)render_stored_line_circle_mask_4x(p, c, {true},
                                                        {std::uint64_t(PTRDIFF_MAX) - on.costs.storage + 1, 0});
            } catch (const std::length_error&) {
                storage = true;
            }
            try {
                (void)render_stored_line_circle_mask_4x(p, c, {true}, {0, UINT64_MAX - on.costs.work + 1});
            } catch (const std::length_error&) {
                work = true;
            }
            check(storage && work,
                  "4x minimum admission includes actual effective footprint in aggregate storage and work");
            std::stop_source stop;
            stop.request_stop();
            bool stopped{};
            try {
                (void)render_stored_line_circle_mask_4x(p, c, {true}, {}, stop.get_token());
            } catch (const std::runtime_error&) {
                stopped = true;
            }
            check(stopped, "4x minimum rejects precancel before allocating or publishing mask");
        }
        {
            const auto owner = source({0xffff000000000000ull, 0x0000ffffffffffffull});
            const auto p = decode_stored_line_planes(owner).front();
            const auto r = render_stored_line_circle_mask_4x(p, context(p), {true});
            check(all_bits(r.mask, [](int, int) { return false; }) && r.mask.block_present(0, 0),
                  "4x minimum keeps native forwardLC alpha set then clear and allocatedzero metadata");
        }
        {
            const auto owner = source({0xffff000000000000ull}, 32, 64, true);
            const auto held = owner.specific;
            const auto p = decode_stored_line_planes(owner).front();
            const auto r = render_stored_line_circle_mask_4x(p, context(p), {true});
            check(all_bits(r.mask, profiled) && owner.specific == held,
                  "4x minimum preserves actual storedCP profile samples and original source");
        }
        {
            auto c = context(decode_stored_line_planes(source()).front());
            c.clip = VectorBounds{100, 4, 101, 10};
            std::stop_source stop;
            bool stopped{};
            cancel_allocation_size = 3 * 64 * sizeof(std::uint32_t);
            cancellation_hit = false;
            allocation_stop = &stop;
            try {
                (void)render_stored_line_circle_mask_4x(StoredLinePlane{}, c, {true}, {}, stop.get_token());
            } catch (const std::runtime_error&) {
                stopped = true;
            } catch (...) {
                allocation_stop = nullptr;
                throw;
            }
            allocation_stop = nullptr;
            check(cancellation_hit && stop.stop_requested() && stopped,
                  "4x minimum observes cancellation inside empty-clip mask backing allocation");
        }
        {
            auto owner = source({0xffff000000000000ull}, 16, 48, true);
            auto a = decode_vector_line_archive(owner);
            auto& m = a.models[0].value;
            m.flags = 2;
            m.scalars = {16, 16, 49, 33, 8, 8, 57, 41};
            a.lines[0].value.half_width_bits = 0;
            a.subcurves[0].value.control_x = 32;
            a.subcurves[0].value.control_y = 16;
            a.crosspoints[0].value.words = {0, 0, 0, 0, 16, 40, 0, 0, 0, 0, 0, 0, 16, 24};
            a.crosspoints[1].value.words = {0, 0, 0, 0, 48, 24, 0, 0, 0, 0, 0, 0, 48, 40};
            a.lines[0].value.archived_bounds = {8, 8, 57, 41};
            owner.specific = encode_vector_line_archive(a);
            const auto held = owner.specific;
            const auto p = decode_stored_line_planes(owner).front();
            const auto r = render_stored_line_circle_mask_4x(p, context(p), {true});
            // Body min2.4 at t=.5 moves raw32,24 to floors32,21/32,26;
            // stored flatCPs remain16,40/16,24 and48,24/48,40. Quantized
            // polygon4,10;4,6;8,5;12,6;12,10;8,6 retains its concave arms.
            check(all_bits(r.mask,
                           [](int x, int y) {
                               return y == 5   ? x == 8
                                      : y == 6 ? (x >= 4 && x <= 12)
                                      : y == 7 ? ((x >= 4 && x <= 7) || (x >= 9 && x <= 12))
                                      : y == 8 ? ((x >= 4 && x <= 6) || (x >= 10 && x <= 12))
                                               : y == 9 && ((x >= 4 && x <= 5) || (x >= 11 && x <= 12));
                           }) &&
                      owner.specific == held,
                  "4x native quadratic body min clamp remains independent of originalCP samples");
        }
        {
            auto owner = source({0xffff000000000000ull}, -200, 200, true);
            auto a = decode_vector_line_archive(owner);
            for (auto& v : a.vertices)
                v.value.y = 4;
            a.subcurves[0].value.control_x = 0;
            a.subcurves[0].value.control_y = 4;
            a.subcurves[0].value.scales = {0, 1};
            auto& m = a.models[0].value;
            m.flags = 1;
            m.scalars = {-200, 4, 201, 5, -200, -8, 201, 17};
            a.lines[0].value.half_width_bits = 0;
            a.lines[0].value.archived_bounds = {-200, -8, 201, 17};
            a.crosspoints[0].value.words = {
                0, 0, 0, 0, std::uint32_t(-200), 16, 0, 0, 0, 0, 0, 0, std::uint32_t(-200), std::uint32_t(-8)};
            a.crosspoints[1].value.words = {0, 0, 0, 0, 200, std::uint32_t(-8), 0, 0, 0, 0, 0, 0, 200, 16};
            a.scales = {{0, {0, 0}, {}}, {1, {0, 0x3f800000}, {}}};
            a.high_water[1] = 1;
            owner.specific = encode_vector_line_archive(a);
            VectorRenderContext c{4, 4, 1, 576, 4, {}, VectorBounds{-4, -4, -1, -1}, 1};
            const auto p = decode_stored_line_planes(owner).front();
            const auto zero = render_stored_line_circle_mask_4x(p, c, {true});
            // draw clip0..1→raw0..4, center2,2 lies2 from y4. OriginalCP
            // bbox surrounds it without routed points. Analytic2.4×scale0=0.
            check(all_bits(zero.mask, [](int, int) { return false; }) && !zero.mask.block_present(0, 0),
                  "4x noPoint analytic test retains original zero pressure without second minimum clamp");
            for (auto& n : a.scales)
                n.value.scale_bits = 0x3f800000;
            owner.specific = encode_vector_line_archive(a);
            const auto one = decode_stored_line_planes(owner).front();
            const auto r = render_stored_line_circle_mask_4x(one, c, {true});
            check(all_bits(r.mask, [](int x, int y) { return x == 0 && y == 0; }) && r.mask.block_present(0, 0),
                  "4x noPoint rectangle dimensions and analytic radius use effective2.4 base with pressureone");
        }

        {
            const auto owner = source({0xffff000000000000ull}, 32, 96);
            auto p = decode_stored_line_planes(owner).front();
            p.lines.strokes[0].spans[0].half_width = 2;
            auto c = context(p, 64);
            c.clip = VectorBounds{0, 0, 64, 64};
            const auto r = render_stored_line_circle_eraser_mask_4x(p, c);
            // Rawcap32,41;23,36;23,27;31,22 /96,22;104,27;104,36;96,41.
            // Native floor(raw/4) and inclusive bottom equal-Y cleanup:123bits.
            check(all_bits(r.mask,
                           [](int x, int y) {
                               return y == 5             ? (x >= 7 && x <= 24)
                                      : y >= 6 && y <= 9 ? (x >= 5 && x <= 26)
                                                         : y == 10 && (x >= 8 && x <= 24);
                           }),
                  "Whole4x Circle forces raw9.6 independently of normal4x raw2.4 global minimum");
            check(owner.specific == encode_vector_line_archive(decode_vector_line_archive(owner)),
                  "forced minimum consumes original rawH/source graph without mutation");
            c.clip = VectorBounds{100, 100, 101, 101};
            const auto missed = render_stored_line_circle_eraser_mask_4x(p, c);
            check(all_bits(missed.mask, [](int, int) { return false; }) && !missed.mask.block_present(0, 0),
                  "forced Circle failed physical intersection exits without Square fallback");
            bool storage{}, work{};
            c.clip = VectorBounds{0, 0, 64, 64};
            try {
                (void)render_stored_line_circle_eraser_mask_4x(p, c, {std::uint64_t(PTRDIFF_MAX), 0});
            } catch (const std::length_error&) {
                storage = true;
            }
            try {
                (void)render_stored_line_circle_eraser_mask_4x(p, c, {0, UINT64_MAX});
            } catch (const std::length_error&) {
                work = true;
            }
            check(storage && work, "forced raw9.6 shares actual renderer cumulative storage/work admission");
        }
        std::cout << checks << " native1bit Line mask checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
